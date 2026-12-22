# Bombus

Formats SQL in the Bombus code style, or in a style derived from code you like. It runs the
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

  These are the severities of the Bombus style; `bombus.toml` or `bombus.rules` can set others.
- **Derives a style from examples** and reads it from a `bombus.toml` (see below).
- Leave a piece of code alone with `-- fmt: off` / `-- fmt: on`.

## Your own style

Run **Bombus: Configure Style**. The page opens with your file as an example, and shows which settings would have to
change for it, old value and new. Take all of them, some, or none: nothing changes before that. The first example makes
your style; each later one refines it.

- **Examples are tests.** Every example you keep is listed with whether it comes out exactly as written. A change that
  would break an earlier one is not ticked and names it.
- **Nothing gets lost.** Undo and redo, and a history of every state of the style with its examples: go back to any of
  them, or to the last one in which every example was right.
- **Tweak** any option below, advanced ones too; pick between pairs of snippets; or start from the `bombus.toml` you have.

**Save the style** writes `bombus.toml` to the workspace folder and the examples to `.bombus/examples`. It lists what
is not saved yet, and asks first when the files changed since the page read them, or when the `bombus.toml` was written
by hand (its comments are not kept). The history stays in VS Code, for this workspace. Everything runs in the page; no
SQL leaves your computer.

Without the page:

1. Open a file that is formatted the way you like and run **Bombus: Derive Style From This File**
   (with a selection: from the selection). **Bombus: Derive Style From Folder...** takes the `.sql`
   files of a folder, at most 200 and 5 MB of them.
2. The style opens as a `bombus.toml` that is not saved yet, with how many places in your code speak
   for each option. The options your code did not show are there too, commented out, the advanced ones
   under a heading of their own: change what you like.
3. **Save as bombus.toml in the workspace** writes it to the workspace folder (it asks before it
   replaces one). Bombus takes the `bombus.toml` nearest to a file, up to the workspace folder, and
   checks the open files again when one changes. Commit it, and your team and the `bombus` command
   use the same style.

**Bombus: Show Configuration For This File** shows every option in effect and where it comes from.
An error in a `bombus.toml` is shown once, and nothing is formatted until it is fixed.

What wins, from the top: a dialect or template mode picked for a single file, `bombus.toml`,
`.editorconfig` (when it is read), the settings below, the Bombus style. Without a file and without
settings the style is the Bombus style.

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
| `bombus.maxFileSize` | 5000000 | Skip a document of more bytes than this (0: no limit). |
| `bombus.path` | empty | Use another `bombus` (a path, or a name on PATH) instead of the bundled one; it must be of the extension's version. |
| `bombus.config.enable` | `true` | Use the `bombus.toml` (or `.bombus.toml`) nearest to the file. |
| `bombus.config.path` | empty | Use this configuration file and do not search. Only one inside the workspace folder; not read from a workspace you do not trust. |
| `bombus.config.useEditorConfig` | `false` | Also read indentation, line ends and the line length from `.editorconfig`. |
| `bombus.style` | `{}` | Layout options by their key in `bombus.toml`, such as `{ "indent.width": 2, "keyword-case": "upper" }`. |
| `bombus.rules` | `{}` | Severity by rule, such as `{ "or": "error", "caps": "off" }`. |
| `bombus.maxLineLength` | empty | The columns a line may have before the `long` rule reports it (150). |
| `bombus.tsql.targetVersion` | `auto` | The oldest SQL Server version the code must run on, for the `version` rule. |

**Dialect of a single file:** click the dialect in the status bar (bottom right) or run **Bombus:
Select SQL Dialect**. The choice is remembered per file for the workspace and overrides
`bombus.dialect`; pick "Use the bombus.dialect setting" to undo it.

**Template mode of a single file:** run **Bombus: Toggle Template Mode** from the
command palette. The status bar then shows "(template)"; the choice is remembered per file for the
workspace and overrides `bombus.template`.

Oracle SQL Developer opens `.sql` files as PL/SQL (`oracle-sql`), which is why that mode is in
`bombus.languages`. `"files.associations": { "*.sql": "sql" }` makes them SQL again, for mssql too.

## Limitations

- The style has the options of `bombus.toml` and no others. What your code does that no option
  explains is formatted as the Bombus style has it; deriving a style says how many places that is.
- No option wraps lines at a width: a long line is only reported.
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
