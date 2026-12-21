select u.id, u.name, u.tags[1], u.tags[2:3],
    u.data->>'city' as city, count(*) filter (where o.state = 'open') as open_orders,
    case when count(*) > 10 then 'many' when count(*) > 1 and u.vip
        or u.staff then 'some' else 'few' end as orders
from users u
left join orders o on o.user_id = u.id and o.deleted_at is null
join lateral (select max(p.at) as last_at from payments p where p.user_id = u.id) pay on true
where u.name ilike 'a%' and u.created_at > now() - interval '30 days' and (u.vip or u.staff)
group by u.id, u.name, u.tags
having count(*) > 0 and max(o.total) > 0
order by u.name nulls last, u.id
limit 10 offset 20;

with recursive tree (id, parent_id, depth) as (
    select id, parent_id, 1 from nodes where parent_id is null
    union all
    select n.id, n.parent_id, t.depth + 1 from nodes n join tree t on t.id = n.parent_id
)
select id::text || ':' || depth::text as label
from tree;

insert into users (name, email, created_at)
select name, email, now() from staging.users
on conflict (email) do nothing
returning id, name;

update users u set name = s.name, email = s.email
from staging.users s where s.id = u.id and s.valid;

do $$
begin
    if not exists (select 1 from pg_roles where rolname = 'reader') then create role reader; end if;
end
$$;

create table if not exists public.notes (id bigserial primary key, body text not null default '');
create index concurrently ix_notes on public.notes using gin (to_tsvector('simple', body));
create function add(a integer, b integer) returns integer as $$ select a + b $$ language sql immutable;
