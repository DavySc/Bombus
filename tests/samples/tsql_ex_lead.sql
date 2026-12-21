SELECT
    o.order_id
  , o.customer_id
  , COALESCE(c.name, 'n/a') AS customer_name
  , SUM(l.qty * l.price)    AS total
FROM dbo.orders AS o
INNER JOIN dbo.customers AS c ON c.customer_id = o.customer_id
LEFT JOIN dbo.lines AS l ON l.order_id = o.order_id
    AND l.deleted = 0
WHERE o.created_at >= @from
    AND o.status <> 'X'
    AND EXISTS (
        SELECT 1
        FROM dbo.regions AS r
        WHERE r.region_id = c.region_id
    )
GROUP BY
    o.order_id
  , o.customer_id
ORDER BY
    o.order_id DESC
  , o.customer_id;

UPDATE dbo.orders
SET status = 'S'
  , shipped_at = GETDATE()
WHERE order_id = @id;
