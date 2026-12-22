        set @n = @n + 1
        select a, b,
            c
        from t where a = 1
    end
    else
    begin
        exec dbo.p @a = 1, @b = 2
