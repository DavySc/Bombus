# Bombus for VS Code

Formats T-SQL in the Bombus code style and shows what is not in it, by running the
`bombus` command. The extension carries bombus for Windows (x64, which Windows on Arm runs too), Linux and
macOS (x64 and arm64), so nothing else needs installing; `bombus.path` runs another one.

- **Format Document** and **Format Selection** on SQL files (the selection formats only its
  statements' tokens). The extension makes itself the default SQL formatter; for format on save:

      "[sql]": { "editor.formatOnSave": true }

- **Problems**: bombus's findings while you edit: a statement that does not parse (error), what
  formatting fixes (information), what only you can fix (warning: long lines, capitals in names,
  an OR without brackets, ...; off with `bombus.lint`), and as information T-SQL that the oldest
  SQL Server version in mainstream support lacks (`version`).
- `bombus.template`: the files are code-generator templates (`bombus -t`).
- `bombus.dialect`: `tsql` (default), `db2` (Db2 for i SQL PL) or `pg` (PostgreSQL); set it per
  folder or workspace (`bombus --dialect`).
- `bombus.languages`: the language modes it works in, default `sql` and `oracle-sql` (Oracle SQL
  Developer opens `.sql` files as PL/SQL; `"files.associations": { "*.sql": "sql" }` makes them SQL
  again, for mssql too).

Install (no marketplace): `code --install-extension bombus-VERSION.vsix`, or Extensions, `...`,
Install from VSIX. A newer .vsix installs over the old one.

Build: `sh dist.sh` in the repository builds bombus for each platform and packs
`build/bombus-VERSION.vsix` (`python pack.py` alone packs whatever is in `build/dist/`).
