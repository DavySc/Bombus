CREATE PROCEDURE dbo.Tables_by_hand
AS
BEGIN
	SELECT Id, Name,
		Kind FROM dbo.Things
	-- fmt: off
	INSERT INTO dbo.Codes (Code, Name) VALUES
		(1,   'one'  ),
		(20,  'twenty'),
		(300, 'three hundred')
	-- fmt: on
	SELECT  A,B
	FROM dbo.Things   WHERE A=1
	AND B=2
	IF @@TRANCOUNT > 0
	BEGIN
		-- fmt: off
		SELECT   1 ,
		         2
		-- fmt: on
		EXEC dbo.p @x = 1, @y = 2
	END
END
GO
-- fmt: off
SELECT   A ,   B   FROM   dbo.Things
GO
