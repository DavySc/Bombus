select a, b,
       c
from t
where x = 1 and y = 2
or z = 3
select f(a,
         b), g(1,
  2)
from t join u on t.a = u.a and t.b = u.b
where t.c in (select c from v where v.d = 1
              and v.e = 2)
if exists (select 1 from t) and @a = 1
or @b = 2
begin
select 1
end
select *
from (select a from t) x
where a = (
    select max(a)
    from t
)
and b = 1
select a
     , b
     , c
from t
insert t values (1, 2)
set @x = case when @a = 1 then 2 else 3 end
set @y =
    @a + @b
select case when a = 1 then 'x'
            when a = 2 then 'y' end
from t
