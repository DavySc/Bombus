-- the balance of an account, with its last movements
create or replace function billing.close_period(p_account bigint, p_until date default current_date, out closed integer)
returns integer
language plpgsql
security definer
as $body$
declare
    v_total numeric(12, 2) := 0;
    v_row billing.movements%rowtype;
    c_open constant text := 'open';
begin
    select sum(m.amount), count(*) into v_total, closed
    from billing.movements m left join billing.accounts a on a.id = m.account_id and a.active
    where m.account_id = p_account and m.booked_at < p_until;

    if v_total is null
        or v_total = 0 then return 0; end if;

    for v_row in select * from billing.movements where account_id = p_account order by id loop
        continue when v_row.amount = 0;
        if v_row.amount > 100 then
            perform billing.notify(v_row.id);
        elsif v_row.amount < 0 then raise notice 'negative %', v_row.id;
        else
            update billing.movements set state = 'closed', closed_at = now(), closed_by = current_user where id = v_row.id;
        end if;
    end loop;

    for i in 1..10 loop
        exit when i > closed;
    end loop;

    <<retry>>
    while closed < 5 loop
        begin
            insert into billing.periods (account_id, until, total) values (p_account, p_until, v_total)
            on conflict (account_id, until) do update set total = excluded.total, changed_at = now()
            returning id into closed;
        exception
            when unique_violation then closed := closed + 1;
            when others then
                raise exception 'cannot close %: %', p_account, sqlerrm;
        end;
        exit retry when closed > 0;
    end loop;
end;
$body$;
