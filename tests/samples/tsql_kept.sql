create procedure dbo.half_written
as
begin
  if @x = 1
  begin
      select a, b from t
      select from where
          and   more
      select c, d, e
      from t where a = 1 and b = 2
  end
  update t set a = 1, b = 2 where id = 3
end
go
select a, b,
  c from t
