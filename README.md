# Bombus

A T-SQL formatter and linter with a verified output, as a dependency-free C17 library, a command
line tool and a VS Code extension. The style it enforces is written down in `spec/RULES.md`.

    bombus [-t] [--dialect D] [-w | --check] [--lint] [-q] [--name NAME] [--range A:Z] [FILE... | -]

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

## The guarantee

For every input I the output O satisfies:

1. tokens(O) = tokens(I), apart from keyword case and trailing whitespace in `--` comments;
2. every template-parameter line has the same tokens and the same line boundaries;
3. fmt(O) = O;
4. the output depends only on the tokens and the author's choices, read at an enumerated list of
   choice sites (list form, `declare` form, `then` placement per `case`, a query, `case` or `union`
   on one line or not, a hanging or attached `(`), and keeps them. Tested as fmt(p(I)) = fmt(I) for
   every perturbation p of the whitespace that keeps the choices: the output is a normal form, not
   only a fixed point;
5. the checker finds no layout problem in O (a statement that does not parse and `-- fmt: off` are
   not checked; a line over 150 characters is lint).

`bm_format` verifies 1, 3 and 5 on every call by re-lexing and re-parsing the output. When a check
fails, the innermost statement holding the failure is kept as written with an `BM_FORMAT` finding
that names the failed check, and the rest is formatted and verified again; if that is not enough
the whole text is kept.

## Build and test

    sh build.sh        # builds into build/, runs the unit tests and the speed gate

Needs a C17 compiler; `CC` defaults to `zig cc` (`CC=gcc` or `CC=clang` work, `SAN=1` adds the
sanitizers). `tools/` holds `bombus` (the command), `bmparse` (parser statistics and checks on a
list of files), `perturb` (the normal-form test), `fuzz` and `bench`. The golden-file checks of
`build.sh` run when a `spec/golden` directory of `NAME.in.sql` / `NAME.out.sql` pairs is present
and are skipped otherwise.

## Speed gate

`build/bench.exe --scale` (run by `build.sh`) formats synthetic shapes at size N and 4N and fails
when the time grows by more than 7x (linear is 4x, a quadratic scan is 16x). `bench -c BASELINE <
LIST` compares a run over a list of files with a stored report: the hash of each output and the
allocation counts, which do not depend on the machine.
