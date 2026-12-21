CREATE PROCEDURE dbo.GetOrders
(
   @CustomerId INT,
   @From DATETIME = NULL
)
AS
BEGIN
    SET NOCOUNT ON;
    DECLARE @n INT = 0,
            @m VARCHAR(10) = 'x',
            @k INT;
    DECLARE
        @a INT,
        @b INT;
    -- a comment
    IF @CustomerId IS NULL AND @From IS NULL
       OR @n = 1
    BEGIN
        RAISERROR('no', 16, 1);
        RETURN;
    END
    ELSE IF @n = 2
        SET @n = 3;
    ELSE
    BEGIN
        SET @n = 4;
    END

    SELECT DISTINCT TOP 10
        o.Id,
        o.Total AS total,
        CASE WHEN o.Total > 10 THEN 'big' ELSE 'small' END AS size,
        CASE
            WHEN o.Total > 100 AND o.x = 1
             OR o.y = 2 THEN 'huge'
            WHEN o.Total > 10 THEN 'big'
            ELSE 'small'
        END AS size2,
        CASE
            WHEN o.a = 1
                THEN 'x'
            ELSE 'y'
        END,
        CASE o.k WHEN 1 THEN 'a' WHEN 2 THEN 'b' END,
        ISNULL(o.Name, N'none') + '日本語' AS nm,
        dbo.f(
            o.a,
            o.b
        ) AS fx,
        (SELECT MAX(x.v) FROM dbo.X x WHERE x.id = o.id) AS mx,
        ROW_NUMBER() OVER (PARTITION BY o.c ORDER BY o.d DESC) AS rn
    FROM dbo.Orders o
    INNER JOIN dbo.Customers c
      ON c.Id = o.CustomerId
     AND c.Active = 1
      OR c.Vip = 1
    LEFT JOIN dbo.Regions r
         JOIN dbo.Countries k
           ON k.Id = r.CountryId
      ON r.Id = c.RegionId
    CROSS APPLY dbo.tvf(o.Id) t
    OUTER APPLY (
        SELECT TOP 1 p.Amount
        FROM dbo.Payments p
        WHERE p.OrderId = o.Id
        ORDER BY p.PaidAt DESC
    ) pay
    LEFT JOIN
    (
        SELECT z.Id, COUNT(*) AS n
        FROM dbo.Z z
        GROUP BY z.Id
    ) zz
      ON zz.Id = o.Id
    WHERE o.CustomerId = @CustomerId
      AND (o.CreatedAt >= @From OR @From IS NULL)
      AND o.Total > 1 + 2 *
                    3
       OR o.Flag = 1
      AND EXISTS (
          SELECT 1
          FROM dbo.Q q
          WHERE q.Id = o.Id
      )
      AND o.Id IN (SELECT Id FROM #t)
      AND o.z IN (1, 2,
                  3, 4)
    GROUP BY
        o.Id,
        o.Total
    HAVING COUNT(*) > 1
       AND SUM(o.Total) > 5
    ORDER BY o.Id, o.Total DESC;

    SELECT a, b FROM t WHERE a = 1 AND b = 2

    UNION ALL

    SELECT a, b
    FROM u;

    UPDATE o
    SET o.Total = 0,
        o.Name = N'x',
        o.k = o.k + 1
    FROM dbo.Orders o
    JOIN dbo.C c
      ON c.Id = o.Id
    WHERE o.Id = 1;

    INSERT INTO dbo.T (a, b, c) VALUES (1, 2, 3);
    INSERT INTO dbo.T
    (
        a,
        b,
        c
    )
    VALUES
    (
        1,
        2,
        3
    );
    INSERT INTO dbo.T (a, b)
    SELECT a, b
    FROM dbo.U;

    DELETE FROM dbo.T
    WHERE a = 1;

    ;WITH cte AS
    (
        SELECT 1 AS a
    ),
    cte2 (x) AS
    (
        SELECT 2
    )
    SELECT c.a
    FROM cte c, cte2 d,
         cte e;

    MERGE dbo.Target AS t
    USING dbo.Source AS s
       ON t.Id = s.Id
      AND t.k = s.k
    WHEN MATCHED AND t.v <> s.v
              AND t.w = 1 THEN
        UPDATE
        SET t.v = s.v,
            t.w = s.w
    WHEN NOT MATCHED BY TARGET THEN
        INSERT (Id, v)
        VALUES (s.Id, s.v)
    WHEN NOT MATCHED BY SOURCE THEN
        DELETE
    OUTPUT $action, inserted.Id;

    BEGIN TRY
        EXEC dbo.Proc
            @a = 1,
            @b = 2;
        EXEC dbo.Proc @a = 1, @b = 2;
        WHILE @n < 10
        BEGIN
            SET @n += 1;
            IF @n = 5 BREAK;
        END
    END TRY
    BEGIN CATCH
        THROW;
    END CATCH
    -- fmt: off
    SELECT   1,    2
       ,3;
    -- fmt: on
    SELECT @n = COUNT(*), @m = MAX(x) FROM t;   /* behind */
    DECLARE @t TABLE
    (
        id INT NOT NULL,
        nm VARCHAR(10)
    );
    CREATE TABLE #x (id INT, nm VARCHAR(10) NULL);
END
GO
SELECT 1
GO
