CREATE OR REPLACE FUNCTION public.f(a integer, b text)
RETURNS integer
LANGUAGE plpgsql
AS $$
DECLARE
    n integer := 0;
    r record;
BEGIN
    IF a > 1 THEN
        n := n + 1;
    ELSIF a = 0
          AND b IS NULL
    THEN
        n := 2;
    ELSE
        n := 3;
    END IF;
    FOR r IN SELECT x, y FROM t WHERE y = ANY(ARRAY[1, 2]) LOOP
        n := n + r.x::integer;
    END LOOP;
    <<outer>>
    WHILE n < 10 LOOP
        n := n + 1;
        EXIT outer WHEN n > 5;
    END LOOP outer;
    BEGIN
        PERFORM g(n);
    EXCEPTION
        WHEN others THEN
            RAISE NOTICE 'x %', n;
    END;
    RETURN n;
END;
$$;
SELECT a[1], b[1:2], c::text
FROM t
WHERE d IS NOT DISTINCT FROM e
  AND f ILIKE 'x%'
ORDER BY 1 NULLS LAST
LIMIT 10;
