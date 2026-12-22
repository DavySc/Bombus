<!-- written by tools/gendoc.c from src/rules.def: do not edit -->
# Options

Every option of the style, by the key it has in `bombus.toml`, in `--set KEY=VALUE` and in `bm_style_set`.
A dot in a key is a table in the file: `indent.width = 2` and `[indent]` with `width = 2` are the same.
What the rules do with them is in `spec/RULES.md`; `bombus --explain KEY` prints one.

The examples are made by the formatter: one text, with the option's default and with other values.

Nobody needs to go through this list: `bombus --infer FILE...` reads the options off texts that look as they
should. The basic options are the ones worth knowing; the advanced ones are details to tweak afterwards.

## Basic options

### preset

The named style the other options change.

Values: `"bombus"`. Default: `"bombus"`.

### indent.style

Indent with spaces or with tabs (and fewer spaces than a tab where the column needs them).

Values: `"space"`, `"tab"`. Default: `"space"`.

`indent.style = "space"` (the default):

```text
begin<LF>
    select<LF>
        a,<LF>
        b<LF>
    from t<LF>
    where a = 1<LF>
      and b = 2<LF>
end<LF>
```

`indent.style = "tab"`:

```text
begin<LF>
>---select<LF>
>--->---a,<LF>
>--->---b<LF>
>---from t<LF>
>---where a = 1<LF>
>---  and b = 2<LF>
end<LF>
```

### indent.width

The columns of one indent, and of a tab when indenting with tabs.

Values: `1` to `8`. Default: `4`.

`indent.width = 4` (the default):

```sql
begin
    select
        a,
        b
    from t
    where a = 1
end
```

`indent.width = 2`:

```sql
begin
  select
    a,
    b
  from t
  where a = 1
end
```

### keyword-case

The case of keywords.

Values: `"lower"`, `"upper"`, `"keep"`. Default: `"lower"`.

`keyword-case = "lower"` (the default):

```sql
select isnull(a, 0) from t where b is not null
```

`keyword-case = "upper"`:

```sql
SELECT isnull(a, 0) FROM t WHERE b IS NOT NULL
```

`keyword-case = "keep"`:

```sql
Select isnull(a, 0) from t where b is not null
```

### function-case

The case of built-in functions and @@ functions.

Values: `"lower"`, `"upper"`, `"keep"`. Default: `"lower"`.

`function-case = "lower"` (the default):

```sql
select isnull(a, 0), dbo.MyFunction(b), @@rowcount from t
```

`function-case = "upper"`:

```sql
select ISNULL(a, 0), dbo.MyFunction(b), @@ROWCOUNT from t
```

`function-case = "keep"`:

```sql
select IsNull(a, 0), dbo.MyFunction(b), @@rowcount from t
```

### type-case

The case of built-in types.

Values: `"lower"`, `"upper"`, `"keep"`. Default: `"lower"`.

`type-case = "lower"` (the default):

```sql
declare @a int, @b varchar(10), @c dbo.MyType
```

`type-case = "upper"`:

```sql
declare @a INT, @b VARCHAR(10), @c dbo.MyType
```

`type-case = "keep"`:

```sql
declare @a Int, @b varchar(10), @c dbo.MyType
```

### comma

In a list over more lines: the comma at the end of a line or at the start of the next.

Values: `"trailing"`, `"leading"`. Default: `"trailing"`.

`comma = "trailing"` (the default):

```sql
select
    a,
    b,
    f(c, d)
from t
```

`comma = "leading"`:

```sql
select
    a
  , b
  , f(c, d)
from t
```

### lists.select

A select list of two or more items: as the author wrote it, or always one item per line.

Values: `"keep"`, `"vertical"`. Default: `"keep"`.

`lists.select = "keep"` (the default):

```sql
select a, b from t
select count(*) from t
```

`lists.select = "vertical"`:

```sql
select
    a,
    b
from t
select count(*) from t
```

### lists.first-item

The first item of a select, group by or order by list over more lines: on a line of its own, or on the line of the keyword with the others under it.

Values: `"own-line"`, `"same-line"`. Default: `"own-line"`.

`lists.first-item = "own-line"` (the default):

```sql
select
    a,
    b
from t
group by a, b
order by
    a,
    b
```

`lists.first-item = "same-line"`:

```sql
select a,
       b
from t
group by a, b
order by a,
         b
```

### joins.on

In a query over more lines: a join's on on a line of its own, or on the line of its join.

Values: `"own-line"`, `"join-line"`. Default: `"own-line"`.

`joins.on = "own-line"` (the default):

```sql
select a
from t
join u
  on u.a = t.a
 and u.b = 1
left join v
     join w
       on w.i = v.i
  on v.x = t.x
```

`joins.on = "join-line"`:

```sql
select a
from t
join u on u.a = t.a
      and u.b = 1
left join v
     join w on w.i = v.i
  on v.x = t.x
```

### lint.long-limit

The columns a line may have before the long lint.

Values: `40` to `10000`. Default: `150`.

```sql
select first_column, second_column, third_column from t
```

`lint.long-limit = 150` (the default):

```text
(no finding)
```

`lint.long-limit = 40`:

```text
1:1: warning: long: a line longer than the style allows
```

### tsql.target-version

The oldest SQL Server version the code must run on (the version lint); auto: the oldest in mainstream support.

Values: `"auto"`, `2016`, `2017`, `2019`, `2022`, `2025`. Default: `"auto"`.

```sql
select greatest(a, b) from t
```

`tsql.target-version = "auto"` (the default):

```text
(no finding)
```

`tsql.target-version = 2019`:

```text
1:8: info: version: greatest is new in SQL Server 2022: not every supported SQL Server version has it
```

### lint.long

Severity of the long lint.

Values: `"off"`, `"info"`, `"warning"`, `"error"`. Default: `"warning"`.

With `lint.long-limit = 40`:

```sql
select first_column, second_column, third_column from t
```

`lint.long = "warning"` (the default):

```text
1:1: warning: long: a line longer than the style allows
```

`lint.long = "error"`:

```text
1:1: error: long: a line longer than the style allows
```

### lint.caps

Severity of the caps lint.

Values: `"off"`, `"info"`, `"warning"`, `"error"`. Default: `"warning"`.

```sql
select MyColumn from t
```

`lint.caps = "warning"` (the default):

```text
1:8: warning: caps: capitals in a name
```

`lint.caps = "off"`:

```text
(no finding)
```

`lint.caps = "error"`:

```text
1:8: error: caps: capitals in a name
```

### lint.or

Severity of the or lint.

Values: `"off"`, `"info"`, `"warning"`, `"error"`. Default: `"warning"`.

```sql
select a from t where a = 1 and b = 2 or c = 3
```

`lint.or = "warning"` (the default):

```text
1:23: warning: or: an or without brackets of its own
```

`lint.or = "off"`:

```text
(no finding)
```

`lint.or = "error"`:

```text
1:23: error: or: an or without brackets of its own
```

### lint.declare

Severity of the declare lint (T-SQL only).

Values: `"off"`, `"info"`, `"warning"`, `"error"`. Default: `"warning"`.

```sql
declare @a int
declare @b int
```

`lint.declare = "warning"` (the default):

```text
2:1: warning: declare: a declare right after a declare
```

`lint.declare = "off"`:

```text
(no finding)
```

`lint.declare = "error"`:

```text
2:1: error: declare: a declare right after a declare
```

### lint.columns

Severity of the columns lint.

Values: `"off"`, `"info"`, `"warning"`, `"error"`. Default: `"warning"`.

```sql
insert into t values (1, 2)
```

`lint.columns = "warning"` (the default):

```text
1:1: warning: columns: an insert without a column list
```

`lint.columns = "off"`:

```text
(no finding)
```

`lint.columns = "error"`:

```text
1:1: error: columns: an insert without a column list
```

### lint.comment

Severity of the comment lint.

Values: `"off"`, `"info"`, `"warning"`, `"error"`. Default: `"warning"`.

```sql
select 1 -- one
```

`lint.comment = "warning"` (the default):

```text
1:10: warning: comment: a comment behind code
```

`lint.comment = "off"`:

```text
(no finding)
```

`lint.comment = "error"`:

```text
1:10: error: comment: a comment behind code
```

### lint.version

Severity of the version lint (T-SQL only).

Values: `"off"`, `"info"`, `"warning"`, `"error"`. Default: `"info"`.

With `tsql.target-version = 2019`:

```sql
select greatest(a, b) from t
```

`lint.version = "info"` (the default):

```text
1:8: info: version: greatest is new in SQL Server 2022: not every supported SQL Server version has it
```

`lint.version = "off"`:

```text
(no finding)
```

`lint.version = "error"`:

```text
1:8: error: version: greatest is new in SQL Server 2022: not every supported SQL Server version has it
```

## Advanced options

### lists.group-by

A group by list, as lists.select.

Values: `"keep"`, `"vertical"`. Default: `"keep"`.

`lists.group-by = "keep"` (the default):

```sql
select count(*)
from t
group by a, b
```

`lists.group-by = "vertical"`:

```sql
select count(*)
from t
group by
    a,
    b
```

### lists.order-by

A query's order by list, as lists.select.

Values: `"keep"`, `"vertical"`. Default: `"keep"`.

`lists.order-by = "keep"` (the default):

```sql
select row_number() over (order by a, b) as n
from t
order by a, b
```

`lists.order-by = "vertical"`:

```sql
select row_number() over (order by a, b) as n
from t
order by
    a,
    b
```

### lists.declare

The variables of a declare, as lists.select.

Values: `"keep"`, `"vertical"`. Default: `"keep"`.

`lists.declare = "keep"` (the default):

```sql
declare @a int, @b int
declare @c int
```

`lists.declare = "vertical"`:

```sql
declare @a int,
        @b int
declare @c int
```

### lists.set

The assignments of an update, as lists.select.

Values: `"keep"`, `"vertical"`. Default: `"keep"`.

`lists.set = "keep"` (the default):

```sql
update t
set a = 1, b = 2
where c = 3
```

`lists.set = "vertical"`:

```sql
update t
set a = 1,
    b = 2
where c = 3
```

### lists.exec

The parameters of an exec, as lists.select.

Values: `"keep"`, `"vertical"`. Default: `"keep"`.

`lists.exec = "keep"` (the default):

```sql
exec dbo.p @a = 1, @b = 2
```

`lists.exec = "vertical"`:

```sql
exec dbo.p
    @a = 1,
    @b = 2
```

### case.then

In a searched case over more lines: then as the author wrote the first, on its own line, or on its when's line.

Values: `"keep"`, `"own-line"`, `"when-line"`. Default: `"keep"`.

`case.then = "keep"` (the default):

```sql
select
    case
        when a = 1 then 'x'
        when a = 2 then 'y'
    end,
    case
        when b = 1
        then 'x'
        when b = 2
        then 'y'
    end
from t
```

`case.then = "own-line"`:

```sql
select
    case
        when a = 1
        then 'x'
        when a = 2
        then 'y'
    end,
    case
        when b = 1
        then 'x'
        when b = 2
        then 'y'
    end
from t
```

`case.then = "when-line"`:

```sql
select
    case
        when a = 1 then 'x'
        when a = 2 then 'y'
    end,
    case
        when b = 1 then 'x'
        when b = 2 then 'y'
    end
from t
```

### align.conditions

And/or starting a line: right-aligned with its where/having/when, one indent in from that line, under that word, or under the first condition.

Values: `"right"`, `"indent"`, `"under"`, `"operand"`. Default: `"right"`.

`align.conditions = "right"` (the default):

```sql
select a
from t
where a = 1
  and b = 2
   or c = 3
```

`align.conditions = "indent"`:

```sql
select a
from t
where a = 1
    and b = 2
    or c = 3
```

`align.conditions = "under"`:

```sql
select a
from t
where a = 1
and b = 2
or c = 3
```

### align.join-conditions

And/or of a join's on starting a line, as align.conditions.

Values: `"right"`, `"indent"`, `"under"`, `"operand"`. Default: `"right"`.

`align.join-conditions = "right"` (the default):

```sql
select a
from t
join u
  on u.a = t.a
 and u.b = 1
```

`align.join-conditions = "indent"`:

```sql
select a
from t
join u
  on u.a = t.a
      and u.b = 1
```

`align.join-conditions = "under"`:

```sql
select a
from t
join u
  on u.a = t.a
  and u.b = 1
```

### clauses.where

In a query over more lines: the first condition on the line of its where or having, or that word alone on its line.

Values: `"same-line"`, `"own-line"`. Default: `"same-line"`.

With `align.conditions = "operand"`:

`clauses.where = "same-line"` (the default):

```sql
select a
from t
where a = 1
      and b = 2
```

`clauses.where = "own-line"`:

```sql
select a
from t
where
    a = 1
    and b = 2
```

### clauses.set

In a list of assignments over more lines: the first on the line of its set, or set alone on its line.

Values: `"same-line"`, `"own-line"`. Default: `"same-line"`.

`clauses.set = "same-line"` (the default):

```sql
update t
set a = 1,
    b = 2
where c = 3
```

`clauses.set = "own-line"`:

```sql
update t
set
    a = 1,
    b = 2
where c = 3
```

### align.join

The columns a join is indented from its from.

Values: `0` to `12`. Default: `0`.

`align.join = 0` (the default):

```sql
select a
from t
join u
  on u.a = t.a
```

`align.join = 4`:

```sql
select a
from t
    join u
      on u.a = t.a
```

### align.join-on

The columns an on starting a line is indented from its join.

Values: `0` to `12`. Default: `2`.

`align.join-on = 2` (the default):

```sql
select a
from t
join u
  on u.a = t.a
 and u.b = 1
```

`align.join-on = 4`:

```sql
select a
from t
join u
    on u.a = t.a
   and u.b = 1
```

### align.nested-join

The columns a nested join is indented from its outer join.

Values: `0` to `12`. Default: `5`.

`align.nested-join = 5` (the default):

```sql
select a
from t
left join u
     join v
       on v.i = u.i
  on u.a = t.a
```

`align.nested-join = 4`:

```sql
select a
from t
left join u
    join v
      on v.i = u.i
  on u.a = t.a
```

### align.routine-parameters

The columns a parameter is indented from its create.

Values: `0` to `12`. Default: `3`.

`align.routine-parameters = 3` (the default):

```sql
create procedure p
(
   @a int,
   @b int
)
as
select 1
```

`align.routine-parameters = 4`:

```sql
create procedure p
(
    @a int,
    @b int
)
as
select 1
```

### align.declare

The columns the variables after the first are indented from their declare.

Values: `0` to `12`. Default: `8`.

`align.declare = 8` (the default):

```sql
declare @a int,
        @b int
```

`align.declare = 4`:

```sql
declare @a int,
    @b int
```

### align.set

The columns the assignments after the first are indented from their set.

Values: `0` to `12`. Default: `4`.

`align.set = 4` (the default):

```sql
update t
set a = 1,
    b = 2
where c = 3
```

`align.set = 8`:

```sql
update t
set a = 1,
        b = 2
where c = 3
```

### align.leading-comma

With comma = leading: the comma left of the items' column, or at it.

Values: `"hang"`, `"item"`. Default: `"hang"`.

With `comma = "leading"`:

`align.leading-comma = "hang"` (the default):

```sql
select
    a
  , b
from t
```

`align.leading-comma = "item"`:

```sql
select
    a
    , b
from t
```

### align.comma-space

After a comma that starts a line: a space, or none.

Values: `"space"`, `"none"`. Default: `"space"`.

With `comma = "leading"`:

`align.comma-space = "space"` (the default):

```sql
select
    a
  , b
from t
```

`align.comma-space = "none"`:

```sql
select
    a
   ,b
from t
```

### align.ctes

The ctes after the first: under the first, or under their with.

Values: `"first"`, `"with"`. Default: `"first"`.

`align.ctes = "first"` (the default):

```sql
with a as (
    select 1 as x
),
     b as (
         select 2 as x
     )
select *
from a, b
```

`align.ctes = "with"`:

```sql
with a as (
    select 1 as x
),
b as (
    select 2 as x
)
select *
from a, b
```

### align.values

The rows after the first of a values with its first row on its line: under the insert, or under the first row.

Values: `"insert"`, `"first"`. Default: `"insert"`.

`align.values = "insert"` (the default):

```sql
insert into t (a, b)
values (1, 2),
(3, 4)
```

`align.values = "first"`:

```sql
insert into t (a, b)
values (1, 2),
       (3, 4)
```

### blank-lines.max

The blank lines that may stand in a row.

Values: `1` to `3`. Default: `1`.

`blank-lines.max = 1` (the default):

```sql
select 1

select 2
```

`blank-lines.max = 2`:

```sql
select 1


select 2
```

### blank-lines.in-blocks

Blank lines after begin and before end.

Values: `"remove"`, `"keep"`. Default: `"remove"`.

`blank-lines.in-blocks = "remove"` (the default):

```sql
begin
    select 1
end
```

`blank-lines.in-blocks = "keep"`:

```sql
begin

    select 1

end
```

### blank-lines.in-queries

Blank lines inside a query (around a top-level union they always stay).

Values: `"remove"`, `"keep"`. Default: `"remove"`.

`blank-lines.in-queries = "remove"` (the default):

```sql
select a
from t
where a = 1
```

`blank-lines.in-queries = "keep"`:

```sql
select a
from t

where a = 1
```

### end-of-line

The line end: that of the text's first line, LF or CRLF.

Values: `"keep"`, `"lf"`, `"crlf"`. Default: `"keep"`.

`end-of-line = "keep"` (the default):

```text
select 1<CR><LF>
select 2<CR><LF>
```

`end-of-line = "lf"`:

```text
select 1<LF>
select 2<LF>
```

### final-newline

A line break at the end of the text: as written, or always.

Values: `"keep"`, `"always"`. Default: `"keep"`.

`final-newline = "keep"` (the default):

```text
select 1
```

`final-newline = "always"`:

```text
select 1<LF>
```

### lint.whitespace

Severity of the whitespace findings.

Values: `"info"`, `"warning"`, `"error"`. Default: `"info"`.

```sql
select 1  
```

`lint.whitespace = "info"` (the default):

```text
1:10: info: whitespace: whitespace at the end of the line
```

`lint.whitespace = "error"`:

```text
1:10: error: whitespace: whitespace at the end of the line
```

### lint.space

Severity of the space findings.

Values: `"info"`, `"warning"`, `"error"`. Default: `"info"`.

```sql
select  1
```

`lint.space = "info"` (the default):

```text
1:9: info: space: more than one space between tokens: the style does not align
```

`lint.space = "error"`:

```text
1:9: error: space: more than one space between tokens: the style does not align
```

### lint.case

Severity of the case findings.

Values: `"info"`, `"warning"`, `"error"`. Default: `"info"`.

```sql
SELECT 1
```

`lint.case = "info"` (the default):

```text
1:1: info: case: a keyword in capitals
```

`lint.case = "error"`:

```text
1:1: error: case: a keyword in capitals
```

### lint.blank

Severity of the blank findings.

Values: `"info"`, `"warning"`, `"error"`. Default: `"info"`.

```sql
select 1


select 2
```

`lint.blank = "info"` (the default):

```text
4:1: info: blank: more than one blank line
```

`lint.blank = "error"`:

```text
4:1: error: blank: more than one blank line
```

### lint.indent

Severity of the indent findings.

Values: `"info"`, `"warning"`, `"error"`. Default: `"info"`.

```sql
select a
  from t
```

`lint.indent = "info"` (the default):

```text
2:3: info: indent: a clause under its select
```

`lint.indent = "error"`:

```text
2:3: error: indent: a clause under its select
```

### lint.break

Severity of the break findings.

Values: `"info"`, `"warning"`, `"error"`. Default: `"info"`.

```sql
select a from t
where b = 1
```

`lint.break = "info"` (the default):

```text
1:10: info: break: a clause of a select over more lines: starts a line
```

`lint.break = "error"`:

```text
1:10: error: break: a clause of a select over more lines: starts a line
```

## Keys that are not style

| Key | Values | What it says |
|---|---|---|
| `version` | `1` | the version of the file's format |
| `root` | `true`, `false` | the search for a configuration stops here |
| `extends` | a path, from this file | the file whose keys these ones change |
| `dialect` | `"tsql"`, `"db2"`, `"pg"` | the SQL dialect (`--dialect`) |
| `template` | `true`, `false` | the text is a code-generator template (`-t`) |
| `tab-width` | `1` to `16` | the columns a tab in the text counts; with `indent.style = "tab"` it is `indent.width`: leave it out |
| `editorconfig` | `true`, `false` | also read the basics of `.editorconfig` |
| `[[overrides]]` | `files = ["glob", ..]` and keys | the keys for the files that match: any option, `dialect`, `template`, `tab-width` |

## Which option an indentation follows

| The line | Columns by default | Option |
|---|---|---|
| a statement after then: one indent under the line of then | 4 | `indent.width` |
| a statement after do: one indent under the line of do | 4 | `indent.width` |
| a statement in a loop: one indent under the line of loop | 4 | `indent.width` |
| a statement in a repeat: one indent under the line of repeat | 4 | `indent.width` |
| a handler: one indent under its exception | 4 | `indent.width` |
| a statement in a block: one indent under its begin | 4 | `indent.width` |
| the statement of an if: one indent under the if | 4 | `indent.width` |
| a when of a case: one indent under its case | 4 | `indent.width` |
| the else of a case: one indent under its case | 4 | `indent.width` |
| a statement of an else: one indent under the else | 4 | `indent.width` |
| the statement of an else: one indent under the else | 4 | `indent.width` |
| the statement of a handler: one indent under its declare | 4 | `indent.width` |
| a select item: one indent under its select | 4 | `indent.width` |
| an order by item: one indent under its order by | 4 | `indent.width` |
| a group by item: one indent under its group by | 4 | `indent.width` |
| when/else: one indent under its case | 4 | `indent.width` |
| then: one indent under its case | 4 | `indent.width` |
| a query after and/or ... (: one indent under its clause | 4 | `indent.width` |
| a query after a ( ending its line: one indent under the line | 4 | `indent.width` |
| a query after its ( alone: one indent under the ( | 4 | `indent.width` |
| a value in brackets: one indent under the ( | 4 | `indent.width` |
| a column in brackets: one indent under the ( | 4 | `indent.width` |
| an argument after a ( ending its line: one indent under the line | 4 | `indent.width` |
| a declared variable after declare alone: one indent under declare | 4 | `indent.width` |
| the action of a when: one indent under its when | 4 | `indent.width` |
| a part of a when's action: one indent under its when | 4 | `indent.width` |
| an exec parameter: one indent under its exec | 4 | `indent.width` |
| on: indented under its join | 2 | `align.join-on` |
| a join: indented under its from | 0 | `(null)` |
| the first condition after a where or having alone: one indent in | 4 | `indent.width` |
| an assignment after a set alone: one indent under the set | 4 | `indent.width` |
| a nested join: indented under its outer join | 5 | `align.nested-join` |
| a routine parameter: indented under its create | 3 | `align.routine-parameters` |
| a declared variable after the first: indented under declare | 8 | `align.declare` |
| an assignment after the first: indented under set | 4 | `align.set` |

The version lint's examples are made as of 2026-01-01.
