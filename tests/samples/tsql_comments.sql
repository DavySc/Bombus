-- a comment first, then a blank line

-- and another before the statement
create procedure dbo.commented   -- behind a header
    @a int,   -- behind a parameter
    /* before a parameter */ @b int
as
-- between as and begin
begin   -- behind begin
    -- the first line of a block

    select /* after select */ a,   -- behind an item
        -- a line of its own between two items
        b /* before a comma */ , c,
        /* two
           lines */
        d
        -- before from
    from t -- behind from
    /* before a join */
    join u /* inside a join */ on u.id = t.id   -- behind on
        -- before an and
        and u.k = 1
    where t.x = 1 /* before and */ and t.y = 2   -- behind the last condition
        -- before the order by
    order by a, -- the first
        b   /* the second */

    if @a = 1   -- behind a condition
        -- before the statement of an if
        set @b = 2
    -- before an else
    else
        /* after an else */
        set @b = 3   -- behind the statement

    declare @x int, -- behind a variable
        -- before a variable
        @y int
    update t   -- behind update
    set a = 1, -- behind an assignment
        -- before an assignment
        b = case   -- behind case
            -- before when
            when c = 1 then 2   -- behind then
            else 3 -- behind else
            -- before the end of a case
        end
    where id = 1
    exec dbo.p   -- behind exec
        @a = 1, -- behind an argument
        -- before an argument
        @b = 2
    -- the last line of a block
end   -- behind end
-- before go
go -- behind go
-- after go
select 1   -- the last statement
-- the end of the text
