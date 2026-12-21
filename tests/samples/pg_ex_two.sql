create or replace function add_user(p_name text, p_email text)
returns bigint
language plpgsql
as $$
declare
  v_id bigint;
begin
  insert into users (name, email)
  values (p_name, p_email)
  returning id into v_id;

  if v_id is null then
    raise exception 'failed';
  end if;

  return v_id;
end;
$$;

select
  u.id,
  u.name,
  count(*) as n
from users u
left join orders o on o.user_id = u.id
where u.active
  and u.email like '%@example.com'
group by u.id, u.name
order by n desc;
