create or alter procedure sales.close_order
(
    @order_id int,
    @user_id int = null,
    @closed bit output
)
with recompile
as
begin
    set nocount on
    set xact_abort on
    declare @now datetime2(3) = sysutcdatetime(),
            @status char(1),
            @rows int = 0
    declare
        @message nvarchar(400),
        @key uniqueidentifier = newid()
    declare @done table (order_id int not null, closed_at datetime2(3) not null)
    declare orders cursor local fast_forward for
        select order_id
        from sales.orders
        where parent_id = @order_id and status <> 'C'
        order by order_id

    begin try
        begin tran
        update o set o.status = 'C', o.closed_at = @now, o.closed_by = @user_id
        output inserted.order_id, @now into @done (order_id, closed_at)
        from sales.orders o join sales.customers c on c.customer_id = o.customer_id and c.active = 1
        where o.order_id = @order_id and o.status <> 'C'
        set @rows = @@ROWCOUNT

        if @rows = 0
        begin
            select @status = status from sales.orders where order_id = @order_id
            if @status is null
                throw 50001, 'no such order', 1
            else if @status = 'C' or @status = 'X'
                print 'nothing to do'
            else
            begin
                set @message = concat(N'order ', @order_id, N' is ', @status)
                raiserror(@message, 16, 1)
            end
        end
        else set @closed = 1

        insert into sales.log (order_id, what, at_time)
        values (@order_id, 'closed', @now), (@order_id, 'notified', null)

        insert into sales.archive
        (
            order_id, status,
            closed_at
        )
        select d.order_id, 'C', d.closed_at
        from @done d

        delete q
        from sales.queue q
        inner join @done d on d.order_id = q.order_id
        where q.tries > 3 or q.failed = 1

        open orders
        fetch next from orders into @order_id
        while @@fetch_status = 0 and @rows < 1000
        begin
            exec sales.close_order @order_id = @order_id, @user_id = @user_id, @closed = @closed output
            exec sales.notify
                @order_id = @order_id,
                @text = N'closed',
                @retry = 1
            set @rows += 1
            if @rows % 100 = 0 waitfor delay '00:00:01'
            fetch next from orders into @order_id
        end
        close orders
        deallocate orders

        merge sales.totals as t
        using (
            select customer_id, count(*) as n from sales.orders group by customer_id
        ) as s on t.customer_id = s.customer_id and t.deleted = 0
        when matched and t.n <> s.n and s.n > 0 then update set t.n = s.n, t.changed_at = @now
        when not matched by target then insert (customer_id, n) values (s.customer_id, s.n)
        when not matched by source then delete
        output $action, inserted.customer_id;
        commit tran
    end try
    begin catch
        if @@trancount > 0
            rollback tran;
        throw
    end catch
    if exists (select 1 from @done) goto finish
    return 1
    finish:
    truncate table sales.scratch
    return 0
end
go
