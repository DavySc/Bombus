# Bombus

A T-SQL formatter and linter with a verified output, as a dependency-free C17 library, a command
line tool and a VS Code extension. The style is written down in `spec/RULES.md`; it is configurable, and
Bombus can read a configuration off code that already looks as it should.

    bombus [-t] [--dialect D] [-w | --check] [--lint] [-q] [--config FILE] [--set KEY=VALUE] [--name NAME] [--range A:Z] [FILE... | -]
    bombus --infer FILE...

It formats FILE (or stdin) to stdout; `-w` writes each FILE back, `--check` only reports. Findings
go to stderr as `FILE:LINE:COLUMN: RULE: MESSAGE; fix: WHAT TO DO`. `--lint` adds the lint findings,
among them `version`: T-SQL newer than the oldest SQL Server version in Microsoft's mainstream
support (spec/RULES.md, V). A text with Markdown fence lines has only its SQL blocks formatted.
`--range A:Z` formats only the
tokens that start in bytes [A, Z) (an editor's selection). `-t`: the text is a code-generator
template (`[PARAM]` placeholders, pieces of statements). `--dialect db2` or `--dialect pg`: the same
style, read as Db2 for i SQL PL or PostgreSQL. Exit status: 1 when a statement was kept as written
or `--check` found a problem, 2 for a usage or file error, else 0.

The library API is in `include/bombus.h`: bytes in, bytes out, no file I/O, no globals, memory
through the caller's allocator.

## Configuration

In VS Code run **Bombus: Configure Style** (`build/playground.html` is the same page for a browser). Paste SQL that is
laid out the way you like: the page shows which settings it asks for, old value and new, and nothing changes until you
take them. Every example stays as a test of the style. When you find SQL that comes out wrong, paste it the way it
should look: a change that would lay out an earlier example differently, or that stops checking something, is not
ticked, and says so. The history keeps every state of the style and its examples, so a good one is always a click away.
Saving writes `bombus.toml`, and the examples to `.bombus/examples`; commit both, and check them in your build:

    bombus --check .bombus/examples/*.sql

On the command line, give examples, get a configuration, tweak it:

    bombus --infer good/*.sql > bombus.toml

`--infer` finds the style in which the examples have the fewest layout findings, and writes it with the
evidence behind each option ("48 places", "40 places, 3 against"). What the examples do not show is left at
its default, or guessed from the rest, and says so. The other options follow, commented out, the
advanced ones last: uncomment one to tweak it.

```toml
keyword-case = "upper"
comma = "leading"
joins.on = "join-line"

[indent]
width = 2

[lint]
long-limit = 120
or = "error"
```

`spec/OPTIONS.md` lists the options with an example of each, `spec/bombus.schema.json` is for editors, and
on the command line:

    bombus --print-config proc.sql    # the options for this file, and where each one comes from
    bombus --explain joins.on         # an option or a rule: what it is, its values and default
    bombus --set indent.width=2 FILE  # try one without a file

- **Where a file is looked for:** in the directory of each FILE and then up from it, the nearest `bombus.toml`
  or `.bombus.toml`, and only that one (`root = true` stops the search, `extends = "../bombus.toml"` builds
  on another file). For stdin, from `--stdin-filepath PATH`, else from the current directory.
  `[[overrides]]` with `files = ["legacy/**"]` has keys for some files.
- **What wins:** `--set` and the flags, then the file (its overrides first), then `.editorconfig` if asked
  for (`editorconfig = true`), then `--default KEY=VALUE` (an editor's settings), then the Bombus style.
- **A mistake stops it:** an unknown key or a bad value is an error with its line, and nothing is formatted.
- **Lint:** `lint.RULE` is `off`, `info`, `warning` or `error`; `error` is reported without `--lint` and
  fails `--check`. Layout rules can be graded but not turned off.

Without a configuration the style is the Bombus style of `spec/RULES.md`.

From C, a style is a struct in the options of a call, set by the same names, or found:

```c
BmStyle style = BM_STYLE_INIT;                                 /* the Bombus style */
bm_style_set(&style, "indent.width", "2", NULL);               /* or bm_infer(texts, n, NULL, &style, NULL, NULL) */
BmOptions opt = BM_OPTIONS_INIT; opt.style = &style;           /* for bm_format, bm_check, .. */
```

## The guarantee

For every input I and every style the output O satisfies:

1. tokens(O) = tokens(I), apart from the case of keywords, built-in functions and types, and trailing
   whitespace in `--` comments;
2. every template-parameter line has the same tokens and the same line boundaries;
3. fmt(O) = O;
4. the output depends only on the tokens and the author's choices, read at an enumerated list of
   choice sites (list form, `declare` form, `then` placement per `case`, a query, `case` or `union`
   on one line or not, a hanging or attached `(`), and keeps them. Tested as fmt(p(I)) = fmt(I) for
   every perturbation p of the whitespace that keeps the choices: the output is a normal form, not
   only a fixed point. A style that settles a choice (`lists.select = "vertical"`) leaves fewer of them;
5. the checker finds no layout problem in O (a statement that does not parse and `-- fmt: off` are
   not checked; a line over `lint.long-limit`, 150 columns, is lint).

`bm_format` verifies 1, 3 and 5 on every call by re-lexing and re-parsing the output. When a check
fails, the innermost statement holding the failure is kept as written with an `BM_FORMAT` finding
that names the failed check, and the rest is formatted and verified again; if that is not enough
the whole text is kept.

The formatter, the checker and the verifier read one resolved table, so a style cannot mean one thing to
one of them and another to the next. All five are tested in many styles: `tests/matrix.txt` has every
pair of option values in some row, and `tools/perturb` and `tools/fuzz` run over it, or with `--styles`
in random ones.

## Rules

The severities are the defaults; a problem's is fixed.

<!-- gen:rules -->
| Rule | Kind | Severity | What it finds |
|---|---|---|---|
| `parse` | problem | error | A statement does not parse. It is kept as written. |
| `unclosed` | problem | error | A string, bracketed name or block comment is never closed: the rest of the text is inside it. |
| `encoding` | problem | error | NUL bytes: the text is not UTF-8, so nothing is checked or formatted. |
| `format` | problem | error | A statement could not be formatted safely and is kept as written; the message names the check that failed. |
| `depth` | problem | error | A statement is nested deeper than the limit. It is kept as written. |
| `whitespace` | layout | info | Whitespace at the end of a line, a tab (or, indenting with tabs, an indentation in spaces), a line end other than the text's. |
| `space` | layout | info | The gap between two tokens on a line: one space, or none (after a bracket, before a comma, around a dot, ...). |
| `case` | layout | info | A keyword, built-in function or type that is not in the case the style writes it in. |
| `blank` | layout | info | A blank line where none may be, or more in a row than the style allows. |
| `indent` | layout | info | A line that does not start at the column its construct gives it. |
| `break` | layout | info | A line break missing, or one the style does not call for. |
| `long` | lint | warning | A line longer than lint.long-limit. Bombus never breaks a line for its length. |
| `caps` | lint | warning | Capitals in an identifier. |
| `or` | lint | warning | An or without brackets of its own, next to which an and may be misread. |
| `declare` | lint | warning | A declare right after a declare: one declare can hold both. T-SQL only. |
| `columns` | lint | warning | An insert without a column list. |
| `comment` | lint | warning | A comment behind code (allowed to explain a value). |
| `version` | lint | info | T-SQL newer than the oldest SQL Server version the code must run on (tsql.target-version). T-SQL only. |
<!-- /gen:rules -->

## Build and test

    sh build.sh        # builds into build/, runs the unit tests and the speed gate

Needs a C17 compiler; `CC` defaults to `zig cc` (`CC=gcc` or `CC=clang` work, `SAN=1` adds the
sanitizers). `tools/` holds `bombus` (the command), `bmparse` (parser statistics and checks on a
list of files), `perturb` (the normal-form test), `fuzz`, `infercheck` (does `--infer` find a hidden style
from texts written in it), `matrix` (writes `tests/matrix.txt`), `bench` and `gendoc`, which writes
`spec/OPTIONS.md`, the schema and the table above from the option table; `gendoc --check` fails when one
is out of date. The golden-file checks of `build.sh` run when a `spec/golden` directory of `NAME.in.sql` / `NAME.out.sql` pairs is present
and are skipped otherwise.

## Speed gate

`build/bench.exe --scale` (run by `build.sh`) formats synthetic shapes at size N and 4N and fails
when the time grows by more than 7x (linear is 4x, a quadratic scan is 16x). `bench -c BASELINE <
LIST` compares a run over a list of files with a stored report: the hash of each output and the
allocation counts, which do not depend on the machine.
