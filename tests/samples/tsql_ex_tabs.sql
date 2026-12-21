CREATE PROCEDURE dbo.usp_GetThing
	@Id INT,
	@Name NVARCHAR(100) = NULL
AS
BEGIN
	SET NOCOUNT ON;

	IF @Id IS NULL
	BEGIN
		RAISERROR('Missing id', 16, 1);
		RETURN;
	END

	SELECT
		t.Id,
		t.Name,
		CASE
			WHEN t.Kind = 1 THEN 'a'
			ELSE 'b'
		END AS Kind
	FROM dbo.Thing t
	JOIN dbo.Other o
		ON o.Id = t.OtherId
		AND o.Active = 1
	WHERE t.Id = @Id
		AND t.Deleted = 0;
END
