create procedure [SCHEMA].[TABLE]_save
(
    @id int,
    @name nvarchar(100) = null
)
as
begin
    set nocount on

    update [SCHEMA].[TABLE] set
        [COL] = @name,
        changed_at = getdate()
    where [KEY] = @id
        and deleted = 0

    if @@rowcount = 0
    begin
        insert into [SCHEMA].[TABLE] ([KEY], changed_at) values (@id, getdate())
    end

    select t.[KEY], t.[COL], t.changed_at
    from [SCHEMA].[TABLE] t
    [JOINS]
    where t.[KEY] = @id and t.deleted = 0
end
