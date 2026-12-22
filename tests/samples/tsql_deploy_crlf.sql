USE Sales;
GO
SET ANSI_NULLS ON
SET QUOTED_IDENTIFIER ON
GO



IF OBJECT_ID(N'dbo.Things', N'U') IS NULL
CREATE TABLE dbo.Things
(
	Id INT IDENTITY(1, 1) NOT NULL PRIMARY KEY,
	Name NVARCHAR(100) NOT NULL DEFAULT (N'')
)
GO
CREATE INDEX IX_Things ON dbo.Things (Name) INCLUDE (Kind)
GO
SET IDENTITY_INSERT dbo.Things ON
INSERT INTO dbo.Things (Id, Name) VALUES (1, N'x'), (2, N'y')
SET IDENTITY_INSERT dbo.Things OFF
GO

UPDATE dbo.Things SET Name = UPPER(Name), Kind = 2,
	Changed = GETDATE() WHERE Id IN (1,2) AND Kind IS NULL
GO 5
GRANT SELECT, INSERT ON dbo.Things TO Reader
EXECUTE sp_rename 'dbo.Things', 'Thing'
DROP TABLE IF EXISTS dbo.Old
GO
SELECT Id, Name FROM dbo.Things t WITH (NOLOCK) WHERE t.Name = N'a
b' COLLATE Latin1_General_CI_AS ORDER BY Id