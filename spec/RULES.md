# Bombus layout rules

The rules the formatter implements and the checker reports. Columns are 0-based, in code points.
"+n" is relative to the column of the line or keyword that opens the construct. Where a rule says
"the author chooses", the formatter reads the choice from the input and keeps it.

## Basics

- Left alignment, one space around operators (no aligned `=`, no staircase layouts).
- Lowercase keywords (reserved or not: `nocount`, `tran`, `local`, ...), built-in functions and
  built-in types. Identifiers, literals (with their `N` prefix), comments, collation names and
  template parameters keep their case; an identifier with capitals is a lint finding. In a generic
  statement only the parser's keywords and the words of a SET option statement are lowercased; a
  name there (a column in DDL, a dotted name, a value after `=`) keeps its case.
- Indent 4 spaces, never tabs; no trailing whitespace (also not inside `--` comments). The file's
  line ending is kept, and so is a final line break or its absence.
- Semicolons are kept exactly as written (`;with` stays `;with`).
- Only whitespace and keyword case change. Fixes that change tokens (brackets around `or`, merging
  declares) are lint findings, not formatting.

## L. Lists

A list (select items, `group by`, `order by`, `declare` variables, `update ... set` assignments,
`fetch ... into` targets, an insert column list, a `values` row, routine parameters) is either
**inline** (all items on the keyword's line) or **vertical** (one item per line). The author
chooses; a mixed list becomes vertical. An inline list over 150 characters stays inline: a long line
is lint, not a reason to break.

| List | Vertical form |
|---|---|
| `select` at a line start | `select` (with `distinct`, `top n`) alone, items at +4 |
| `select` of a subquery, after `(` | `select` alone, items at `select` + 4 |
| `declare` | first variable on the `declare` line, the rest aligned under it (+8); or `declare` alone, every variable at +4, as written |
| `update ... set` | `set first = ...,` then the rest aligned under the first (+4) |
| `group by`, `order by` | keyword alone, items at +4 |
| `values` row | `(` alone at the statement's column, items at +4, `)` alone |
| insert column list over more lines | `(` alone on its line at the insert's column, one column per line at +4, `)` alone at the insert's column (a list written on one line stays on one line) |
| routine parameters | `(` and `)` alone at the `create`'s column, each parameter at `create` + 3, `as` at the `create`'s column |
| `exec` parameters | `exec proc` alone, each parameter at +4 |

## C. Clauses and conditions

- `select`, `from`, joins (`join`, `left join`, `cross apply`, ...), `where`, `group by`, `having`,
  `order by`, `union [all]`, `values`, `set` (of `update`), `output` start a line at the statement's
  column, inside subqueries too, where they line up under the inner `select`.
- The items of a `from` list and of a `with` list that start a line (after a comma, or with the comma
  moved to the line before) line up under the first item: `from a,` / `     b`. A leading comma is
  moved to the end of the line before, as in a select list.
- A subquery may stay on one line when the author wrote it on one line and it fits:
  `exists (select 1 from #names)`.
- `insert ... values (...)` written on one line stays on one line; otherwise `values` starts its own
  line.
- In a query over more lines, a join's `on` starts its own line at +2 under its join; each further
  `and`/`or` of the join starts a line, right-aligned with `on`, at +1.
- `where`/`having` keep their first predicate on their line; in a query over more lines each further
  `and`/`or` of the condition starts a line, `and` at +2, `or` at +3, both right-aligned with the
  clause word. A query on one line stays on one line.
- In `if` and `while`, a further `and`/`or` starts at the column of `if`/`while` itself.
- In a `when` condition, `and`/`or` may stay on the `when` line; broken onto the next line, they
  right-align with `when` (`and` at +1, `or` at +2).
- Inside brackets, `and`/`or` line up with the first character after the `(`.
- `and`/`or` inside function arguments stay where they are
  (`iif(a = b or a is null and b is null, 0, 1)`).
- A nested join (`left join b join c on ... on ...`) starts at outer join + 5, the column of the
  outer join's predicates; its own `on` and `and` follow the join rule from there.
- `create table name (...)` and `declare @t table (...)`: the `(` and `)` start their own lines at the
  statement's column when the author wrapped them, the definitions go 4 columns in, one space between
  tokens (no aligned types). A definition list is kept vertical or horizontal as the author wrote it.
- A merge over more lines: `using`, `on`, each `when` and `output` start a line at the merge's column,
  except `on`, which is right-aligned with `using` (its `and`/`or` right-aligned with `on`). A `when`'s
  action (`update`, `insert`, `delete`) starts its own line at when + 4, with its `set` list, column
  list and `values` at the same column. The `and`/`or` of a `when` condition over more lines are
  right-aligned with its `when`.
- `union [all]` sits at the statement's column on its own line, with one blank line before and
  after at the top level and none inside a subquery. A query written wholly on one line stays on one
  line.

## E. Expressions

- `case` stays where it is; `when`/`else` at `case` + 4; `end` at the `case` column.
- Simple `case x`: `when v then r` on one line. Searched `case` over more lines: every `then` on its
  own line at `case` + 4, or every `then` on its `when`'s line, the author's choice per `case`,
  following its first `then` that does not come after a line comment. A `then` after a line comment
  stays on its own line.
- A `case` written on one line stays on one line.
- A subquery or derived table starts right after its `(`, or hangs: the clause (`outer apply`,
  `from`, `join`) ends its line, `(` alone on the next line at the clause's column, the query at +4,
  `) alias` at the clause's column; or the `(` ends the clause's line (`exists (`, `outer apply (`):
  the query at that line's indentation + 4, the `)` on the query's last line or alone under that
  indentation. The author chooses. When that line starts with `and`/`or`, the query goes at the
  column of the clause that owns the `and`/`or` + 4, and a `)` alone goes under the query. A closing
  `)` otherwise stays on the last line, or, on its own line, aligns with its `(`.
- Function calls take no space before `(`; every other `(` has one (`exists (`, `in (`). No space
  inside brackets, one after each comma.
- A call whose `(` ends its line (`  and t.x = dbo.f(`): the arguments that start a line at that
  line's indentation + 4, a `)` alone under that indentation. Which arguments share a line stays the
  author's choice.
  - Like a function call: a table-valued function after `apply`, a type (`varchar(10)`),
    `identity(1, 1)`, `for xml path('')`, and `raiserror(`.
  - Like any other `(`: `over (`, `exec (@sql)`, a column alias list `) n (a, b)`.

## N. Line breaks the style does not call for

A string, name or comment that itself spans lines counts as a line break in the list it sits in: a list with such a
token is written one item per line, whatever the author did around it. (The author wrote a line break there.)

Every line break must be called for. A break is called for before a token that a rule above places
(a clause, a list item, `when`, a `)` alone, ...), before a statement, a clause or a bracketed
query, list or expression, and in the clause words the parser keeps as tokens (`returns`, a
trigger's `on`, `with (` of `openjson`, `for`, `into`, `over`'s `partition by`/`order by`, merge's
`then insert`). An author's wrap of an expression or argument list is called for too: a break next to
an arithmetic or string operator, `and`/`or`, a comma or a bracket, and after an assignment's `=`,
`return`, `then` or `else`. Not after an `and`/`or` that rule C starts a line with: the operand
joins its `and`/`or`, which starts the line.

Any other break splits a tight unit and goes: `from` / `t`, `delete` / `from`, `x` / `as c`, `a` /
`= 1`, a dotted name split at the `.`, `select` / `distinct`, a `;` alone (`;with` and a `;` before
`throw` stay), a comma at the start of a line.

A line over 150 characters stays lint: a break is not called for by length alone, but a wrap the
author made is kept.

The continuation lines of a wrap move with the line above: when the line they continue is
re-indented, they move by the same number of columns, keeping the author's offset. This is the one
place where the output keeps an author's column. "The line above" is its token with the largest
column not past the continuation's start, or else that line's first token that still starts a line
in the output: a leading comma moved to the line before does not carry the line.

## B. Blocks, blank lines, comments

- `begin`/`end`, `begin try`/`end try`, `begin catch`/`end catch` at the column of the statement that
  owns them; their body at +4. A single-statement `if`/`else`/`while` body at +4.
- No blank line after `begin` or before `end`. No blank line inside a query except around a
  top-level `union`; blank lines that group the items of a select list go. Elsewhere at most one
  blank line in a row, where the author put it. Blank lines inside a routine's parameter list stay.
- A comment on its own line is indented like the code line after it, also before an `end`, `else`
  or `)`. A comment behind code stays there, one space after the code; the checker reports comments
  behind code that do not explain a value as "check", since it cannot tell.
- `go` at column 0.
- A statement at the top level starts at column 0, in a template too, except a template's piece of a
  statement or block opened in another template.

## T. Template parameters

With `-t` the text is a code template: a piece of a statement or block that may start or end
mid-construct, holding placeholders. A line holding `[NAME]` (`[A-Z][A-Z0-9_]*`, also glued:
`[COL][COMMA]`, `@[COL]`, `[TAB]_log`) keeps its tokens and both line boundaries: nothing is joined
onto it or split off it. Its indentation follows the rules above when its construct is known; a line
the parser cannot place (one that starts with a placeholder, such as `[AND] [KEY] = @[PARAM]`) moves
as far as the line above it, like a wrap's continuation. Gaps between its other tokens become one
space. Statements holding a placeholder never get token-changing fixes.

## F. Fallback and what the formatter keeps

A statement that does not parse is kept exactly as written and reported. `-- fmt: off` up to
`-- fmt: on` (or the end of the file) is kept exactly as written. A generic statement (DDL, SET
options) keeps its line breaks and the gaps on its lines; its first line is placed like any
statement's (`set nocount on` in a block at the `begin` + 4), its other lines move with it.

The formatter also keeps:
- blank lines before the first token and after the last, and the final line break as written;
- the line ending of the text's first line, for every line break it writes (a text with a lone CR,
  not followed by LF, is kept as written);
  `--check` reports every other line end (a CRLF in an LF file, an LF in a CRLF file), a CR that is no
  line end and a form feed or vertical tab: whatever formatting would change, `--check` reports (the
  fuzzer's agreement gate);
- tabs in a gap become spaces (a gap is regenerated); tabs inside a string or comment stay;
- a `;` that starts a line before its statement is glued to it (`; with` becomes `;with`): such a
  `;` stands for the statement in the indentation rules, whatever the gap after it.

A text the formatter cannot verify (tokens, tree, a second run, the checker on its output) is kept as
written with a `format` finding naming the failed check.

## V. SQL Server versions

T-SQL newer than the oldest SQL Server version in Microsoft's mainstream support is a `version`
lint finding (information), with an older form where one exists (`||`: `+` or `concat()`). The
oldest version follows the calendar: SQL Server 2022 until 2028-01-11, then 2025. It covers
built-in functions (not one after a dot: a user function), types, `||`, `current_date`,
`substring` without a length, `is [not] distinct from`, the `window` clause and
`ignore nulls`/`respect nulls`, also in a statement kept as written. Not in a dialect.

## D. Dialects (Db2 for i, PostgreSQL)

`--dialect db2` and `--dialect pg`: the T-SQL style wherever the dialects agree. In a dialect:

- The control words of the dialect (`call`, `do`, `elseif`, `handler`, `iterate`, `leave`, `loop`,
  `repeat`, `resignal`, `signal`, `until`) are keywords: lower case, never names.
- `then`, `do`, `loop` and `repeat` open a block like `begin`: its statements at the line of the
  opener + 4 when they start a line. `then` and `do` may end the `if`/`while`/`for` line or start
  the next one under it (the author's choice); when the condition spans lines, they start a line
  under their `if`, `while` or `for`.
- `elseif` and `else` start a line under their `if`; the statements of an `else` at the `else` + 4.
- `end if`, `end while`, `end for`, `end loop`, `end repeat` (with its label) start a line under
  their opener, like `end` under `begin`; so does a `repeat`'s `until` (a `repeat` on one line
  stays, as a one-line `if` or `loop` does). An `end if` where no `if` is open is an error of
  its own; the block around it keeps its `end`.
- A `case` statement as a case expression: each `when` and its `else` at the `case` + 4 (a
  statement after `then` at the line of `then` + 4), `end case` under `case`.
- A label stays on its line: `l1: begin` / `l1: loop`, `end l1` / `end loop l1`.
- A `declare ... handler` body (`begin`) under its `declare`, its statements + 4.
- Each clause of a routine header (`language sql`, `specific`, `modifies sql data`, `set option`,
  ...) starts a line under its `create`.
- The `declare` lint (one `declare` per block) is off: Db2 declares each variable on its own.
- `call` is an `exec`, `signal`/`resignal` a `throw`, `leave`/`iterate` a `break`/`continue` for the
  rules above; statements the grammar does not read (`get diagnostics`, `prepare`, `execute
  immediate`, ...) are generic.

PostgreSQL (`--dialect pg`):

- A body in dollar quotes (`$$ ... $$`, `$tag$ ... $tag$`) after `as` or `do` is read as code when
  the statement names no `language` but `sql` or `plpgsql`. A body in another language, and a body
  in which a token (a quote, a bracketed comment) would cross its closing tag, is a string, kept as
  written. A `--` comment ends at the closing tag, as in PostgreSQL.
- The body is a block whose statements are at the column of the line that opens it (the `as $$` or
  `do $$` line). A body over more lines ends with its closing tag at the start of a line, at that
  column; what follows the tag (`language plpgsql`, `;`) stays on its line. A body on one line
  stays on it.
- Each clause of a routine header before the body (`returns`, `language`, `security definer`, ...)
  starts a line under `create`; `as` may end the last header line or start a line of its own (the
  author's choice). Clauses after the body do not start a line. The option words are keywords;
  names and values among them (`set search_path = public, MySchema`, `support MyFn`) keep their
  case. A word after the body that starts no clause (a statement after a missing `;`) is an
  error: the statement is kept as written.
- A SQL-standard body: `return x` stays on its line; `begin atomic` opens a block (its statements
  at the `begin` + 4, `end` under `begin`).
- `declare` opens the declarations: each at the `declare` + 4; `begin` under `declare`.
- `exception` under its `begin`; each `when ... then` at the `exception` + 4, its statements at the
  `when` + 4. `others` is a keyword.
- `elsif` as `elseif`. `loop` opens a block as `do` does: after a `for`, `foreach` or `while` whose
  condition or query spans lines, `loop` starts a line under its opener. `end loop` takes any label
  word (`end loop outer;`), as `exit` and `continue` do.
- A label `<<l>>` is written without gaps and starts its own line, before its loop or block. A
  shift (`1 << 2 >> 1`) keeps its gaps.
- `:=` is a `set`, `raise` and `assert` a `throw`, `execute` an `exec`, `perform` a query, `exit` a
  `break`, for the rules above. `begin;` and `begin transaction|work|isolation` start a
  transaction; elsewhere in a body `begin` opens a block.
- No gap before `[` (`a[1]`, `int[]`), except after a comma or an operator (`= array[1, 2]`), none
  after `[` or before `]`, none around `:` in a slice (`a[1:2]`), `..` (`1..10`), `::` and `%`
  in a type's `%type`/`%rowtype` (`a % type` in an expression keeps its gaps).
- PostgreSQL's built-in types (`integer`, `boolean`, `record`, `jsonb`, `timestamptz`, `uuid`, ...)
  are lower case, as SQL Server's are.
- With `-t` an upper-case `[NAME]` is a template parameter; without it `[` is a subscript. A
  template may open a body that another template closes: an unclosed tag after `as` or `do` opens
  a body, and a tag at the start of a template, after a `;` or after `end [label]` ends a body
  another template opened, with the clauses after it. An unclosed tag elsewhere is an unclosed
  string: the rest of the template is kept as written. A template may start with `exception`,
  `elsif` or `else`, whose block is in another template.
