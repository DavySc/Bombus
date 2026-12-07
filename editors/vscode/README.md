# Bombus

Formats SQL in the Bombus code style. It runs the
`bombus` command, which the extension carries for Windows (x64; Windows on Arm runs it too),
Linux and macOS (x64 and arm64), so nothing else needs installing.

## What it does

- **Formats** the whole document or a selection (**Format Document**, **Format Selection**). Only
  whitespace, line breaks and the case of keywords and built-in names change. Every result is
  verified: same tokens, same syntax tree, and formatting it again changes nothing. Bombus makes
  itself the default SQL formatter; for format on save add

      "[sql]": { "editor.formatOnSave": true }

- **Shows findings as Problems** while you edit:
  - error: a statement that does not parse;
  - information: what formatting would fix, and T-SQL that the oldest SQL Server version in
    mainstream support lacks (`version`);
  - warning: what only you can fix (lines over 150 characters, capitals in names, an `OR` without
    brackets, ...).
- Leave a piece of code alone with `-- fmt: off` / `-- fmt: on`.

## Settings

Change them in Settings (search "Bombus") or in `settings.json`. Resource settings can be set per
folder or workspace.

| Setting | Default | Effect |
|---|---|---|
| `bombus.dialect` | `tsql` | `tsql` (SQL Server), `db2` (Db2 for i SQL PL) or `pg` (PostgreSQL and PL/pgSQL). The style is the T-SQL one wherever the dialects agree. |
| `bombus.template` | `false` | The files are code-generator templates (`[PARAM]` placeholders, pieces of statements). |
| `bombus.diagnostics` | `true` | Show the findings as Problems. |
| `bombus.lint` | `true` | Also show what the formatter leaves to you (the warnings above). |
| `bombus.languages` | `sql`, `oracle-sql` | The language modes Bombus works in (reload the window after a change). |
| `bombus.path` | empty | Use another `bombus` (a path, or a name on PATH) instead of the bundled one. |

**Dialect of a single file:** click the dialect in the status bar (bottom right) or run **Bombus:
Select SQL Dialect**. The choice is remembered per file for the workspace and overrides
`bombus.dialect`; pick "Use the bombus.dialect setting" to undo it.

**Template mode of a single file:** run **Bombus: Toggle Template Mode** from the
command palette. The status bar then shows "(template)"; the choice is remembered per file for the
workspace and overrides `bombus.template`.

Oracle SQL Developer opens `.sql` files as PL/SQL (`oracle-sql`), which is why that mode is in
`bombus.languages`. `"files.associations": { "*.sql": "sql" }` makes them SQL again, for mssql too.

## Limitations

- The style is not configurable: no options for indentation,
  casing or line width.
- Dialects: T-SQL, Db2 for i and PostgreSQL only. There is no Oracle support.
- A statement that does not parse, or whose formatted result fails verification, is kept as
  written. It is reported in Problems (and the status bar says so); the rest of the file is still
  formatted.
- Selection formatting works on whole statements' tokens, and it reports no findings.
- Formatting changes layout only: it never renames, reorders or rewrites code. What it cannot
  change (long lines, capitals in names, missing brackets around `OR`) is only a warning.
- The dialect is not detected from the file; set it yourself.
- A per-file dialect is stored in the workspace state, not in a file, so it is not shared with
  your team (use `bombus.dialect` in `.vscode/settings.json` for that).
