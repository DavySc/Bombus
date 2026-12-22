/* Monthly revenue per region, with the share of the best customers.
   Run by the reporting job at night. */
declare @from date = '20260101', @to date = '20270101', @top int = 10;

;with sales as
(
    select o.customer_id, o.region_id, eomonth(o.created_at) as month_end,
        sum(l.qty * l.price) as amount
    from dbo.orders o
    join dbo.order_lines l on l.order_id = o.order_id and l.deleted = 0
    where o.created_at >= @from and o.created_at < @to
    group by o.customer_id, o.region_id, eomonth(o.created_at)
),
ranked (customer_id, region_id, amount, place) as
(
    select s.customer_id, s.region_id, sum(s.amount), row_number() over (partition by s.region_id order by sum(s.amount) desc, s.customer_id)
    from sales s
    group by s.customer_id, s.region_id
    having sum(s.amount) > 0 and count(*) > 1
)
select r.name, c.name as customer,
    ranked.amount,
    case when ranked.amount > 1000000 then 'a' when ranked.amount > 100000 and ranked.place < 4
        or ranked.place = 1 then 'b' else 'c' end as class,
    case r.kind when 1 then 'home'
        when 2 then 'abroad' else 'unknown' end as kind,
    cast(100.0 * ranked.amount / sum(ranked.amount) over (partition by ranked.region_id) as decimal(5, 2)) as share,
    iif(c.closed_at is null, 'open', convert(varchar(10), c.closed_at, 120)) as state
from ranked
inner join dbo.regions r on r.region_id = ranked.region_id
left join dbo.customers c left join dbo.accounts a on a.account_id = c.account_id and a.active = 1 on c.customer_id = ranked.customer_id
where ranked.place <= @top
    and (c.blocked = 0 or c.blocked is null)
    and not exists (
        select 1 from dbo.exclusions e
        where e.customer_id = ranked.customer_id
    )
    and ranked.region_id in (select region_id from dbo.active_regions)
order by r.name, ranked.place
offset 0 rows fetch next 100 rows only
option (recompile, maxdop 1);

select region, [2025] as last_year, [2026] as this_year
from (select region, year(created_at) as y, amount from dbo.v_sales) s
pivot (sum(amount) for y in ([2025], [2026])) p
order by region;

select grouping(region) as is_total, region, sum(amount) as amount
from dbo.v_sales
where amount between 1 and 100 * 100 and region like 'n%' and note is not null
group by region with rollup;

select stuff((
    select ', ' + t.name
    from dbo.tags t
    where t.owner_id = 1
    order by t.name
    for xml path('')
), 1, 2, '') as tags

select a, b from dbo.x
except
select a, b
from dbo.y
intersect
select a, b from dbo.z
order by a,
    b desc

select top (5) with ties v.id, v.score, dbo.fn_label(
    v.id,
    v.score
) as label
into #best
from (values (1, 10), (2, 20)) v (id, score), dbo.other x,
    dbo.more y
where v.score > -1 and x.a + y.b * 2 <> ~x.c
order by v.score desc;

select v.id, sum(v.score) over w as running, lag(v.score) over (w rows 1 preceding) as before
from dbo.scores v
where v.score > 0
window w as (partition by v.kind order by v.id)
order by v.id;
