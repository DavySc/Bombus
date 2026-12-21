left join [TABLE] t on t.[KEY] = s.[KEY] and t.deleted = 0
inner join dbo.kinds k
on k.id = t.kind_id
where t.active = 1 and (k.id = @kind or @kind is null)
