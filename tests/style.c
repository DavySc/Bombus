/* The style options.  Each does what its doc promises (before and after pairs, read by hand against spec/RULES.md),
   and the options hold together: what is refused, the presets, the styles of tests/matrix.txt, a style from examples.

   usage: style MATRIX SAMPLE.sql ..   (the start of a sample's name is its dialect: tsql_, db2_, pg_; tpl_: a
   template in T-SQL).  Exit status 0 when all pass.

   The printer and the checker read one table, so they agree on an option that does the wrong thing: only a text
   written out by hand shows that.  An option of bm_option_info without a case here fails the test. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../tools/opts.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
enum { TODAY = 20261204 };

/* ---- helpers ---- */

static void set(BmStyle *s, const char *key, const char *value)
{
	const char *why = NULL;
	int r = bm_style_set(s, key, value, &why);
	CHECK(r == BM_OK, "%s = %s is refused: %s", key, value, why ? why : "?");
}
/* KEY=VALUE,.. */
static BmStyle style_of(const char *text)
{
	BmStyle s = BM_STYLE_INIT;
	char b[2048];
	snprintf(b, sizeof b, "%s", text);
	for (char *kv = strtok(b, ","); kv; kv = strtok(NULL, ",")) {
		char *eq = strchr(kv, '=');
		if (!eq) { CHECK(0, "%s is no KEY=VALUE", kv); continue; }
		*eq = 0;
		set(&s, kv, eq + 1);
	}
	return s;
}
static BmOptions options(unsigned bits, const BmStyle *s)
{
	BmOptions o = bm_options_from_bits(bits);
	o.today = TODAY, o.style = s;
	return o;
}
/* the text formatted; free with bm_free_text(NULL, ..) */
static char *format(const char *src, size_t len, const BmOptions *o, size_t *n)
{
	char *out = NULL;
	int r = bm_format(src, len, o, &out, n, NULL, NULL);
	if (r || !out) { printf("bm_format returned %d\n", r); exit(2); }
	return out;
}
static size_t count_rule(const char *src, size_t len, const BmOptions *o, int rule)
{
	BmFinding *f = NULL;
	size_t nf = 0, n = 0;
	int r = bm_check(src, len, o, &f, &nf, NULL);
	CHECK(r == BM_OK, "bm_check returned %d", r);
	for (size_t i = 0; i < nf; i++) n += rule ? f[i].rule == rule : !bm_rule_is_lint(f[i].rule);
	bm_free_findings(NULL, f);
	return n;
}
static uint64_t rng = 88172645463325252u;
static uint32_t rnd(uint32_t n) { rng ^= rng << 13, rng ^= rng >> 7, rng ^= rng << 17; return n ? (uint32_t)(rng % n) : 0; }

/* the values of an option a case was run for; test_covered looks at them */
enum { MAXOPT = 128, MAXVAL = 16 };
static char seen[MAXOPT][MAXVAL][16];
static void saw(const char *key, const char *value)
{
	BmOptionInfo o;
	for (size_t i = 0; i < bm_option_count() && i < MAXOPT; i++) if (!bm_option_info(i, &o) && !strcmp(o.key, key)) {
		size_t k = 0;
		while (k < MAXVAL - 1 && seen[i][k][0] && strcmp(seen[i][k], value)) k++;
		snprintf(seen[i][k], sizeof seen[i][k], "%s", value);
		return;
	}
	CHECK(0, "a case for %s, which is no option", key);
}

/* ---- the samples ---- */
typedef struct { const char *path, *name; char *b; size_t n; unsigned bits; } Sample;
static Sample samples[256];
static size_t nsamples;
static int load(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f || nsamples == sizeof samples / sizeof *samples) { printf("cannot read %s\n", path); return 0; }
	Sample *s = &samples[nsamples++];
	size_t cap = 1 << 16;
	s->b = malloc(cap);
	for (size_t k; s->b && (k = fread(s->b + s->n, 1, cap - s->n, f)) > 0; ) if ((s->n += k) == cap) s->b = realloc(s->b, cap *= 2);
	fclose(f);
	const char *name = strrchr(path, '/');
	s->path = path, s->name = name ? name + 1 : path;
	s->bits = !strncmp(s->name, "db2_", 4) ? BM_OPT_DB2 : !strncmp(s->name, "pg_", 3) ? BM_OPT_PG : !strncmp(s->name, "tpl_", 4) ? BM_OPT_TEMPLATE : 0;
	return s->b != NULL;
}
static const Sample *sample(const char *name)
{
	for (size_t i = 0; i < nsamples; i++) if (!strcmp(samples[i].name, name)) return &samples[i];
	printf("no sample %s\n", name);
	exit(2);
}

/* ---- every layout option, by example ---- */

typedef struct { const char *key, *value, *with; unsigned bits; const char *before, *after; } Case;
static const Case cases[] = {
	{ "preset", "bombus", NULL, 0,
	  "SELECT a,B\n  FROM t\n",
	  "select a, B\nfrom t\n" },
	{ "indent.style", "space", NULL, 0,
	  "begin\n\tselect 1\nend\n",
	  "begin\n    select 1\nend\n" },
	{ "indent.style", "tab", NULL, 0,
	  "create procedure p\nas\nbegin\n    if @x = 1\n        select a\n        from t\n        where a = 1\n          and b = 2\nend\n",
	  "create procedure p\nas\nbegin\n\tif @x = 1\n\t\tselect a\n\t\tfrom t\n\t\twhere a = 1\n\t\t  and b = 2\nend\n" },
	{ "indent.style", "tab", NULL, 0,
	  "declare @a int,\n        @b int\ndeclare @t table\n(\n    a int\n)\nupdate t\nset a = 1,\n    b = 2\n",
	  "declare @a int,\n\t\t@b int\ndeclare @t table\n(\n\ta int\n)\nupdate t\nset a = 1,\n\tb = 2\n" },
	{ "indent.style", "tab", NULL, BM_OPT_PG,
	  "create function f(a integer)\nreturns integer\nlanguage plpgsql\nas $$\nbegin\n    if a > 1 then\n        return 1;\n    end if;\nend;\n$$;\n",
	  "create function f(a integer)\nreturns integer\nlanguage plpgsql\nas $$\nbegin\n\tif a > 1 then\n\t\treturn 1;\n\tend if;\nend;\n$$;\n" },
	{ "indent.width", "2", NULL, 0,
	  "create procedure p\nas\nbegin\n    if @x = 1\n        select a\n        from t\n        where a = 1\n          and b = 2\nend\n",
	  "create procedure p\nas\nbegin\n  if @x = 1\n    select a\n    from t\n    where a = 1\n      and b = 2\nend\n" },
	{ "indent.width", "8", NULL, 0,
	  "begin\n    select\n        a,\n        case\n            when a = 1 then 2\n        end\n    from t\nend\n",
	  "begin\n        select\n                a,\n                case\n                        when a = 1 then 2\n                end\n        from t\nend\n" },
	{ "indent.width", "2", NULL, BM_OPT_DB2,
	  "create procedure p (in a integer)\nlanguage sql\nbegin\n    if a > 1 then\n        set a = 1;\n    end if;\nend\n",
	  "create procedure p (in a integer)\nlanguage sql\nbegin\n  if a > 1 then\n    set a = 1;\n  end if;\nend\n" },
	{ "indent.width", "8", "indent.style=tab", 0,
	  "    select a -- x\n    from t\n    join u\n      on u.id = t.id\n",
	  "select a -- x\nfrom t\njoin u\n  on u.id = t.id\n" },
	{ "keyword-case", "lower", NULL, 0,
	  "SELECT Top 1 a, Count(*) From Foo Where b Is Null Order By a\n",
	  "select top 1 a, count(*) from Foo where b is null order by a\n" },
	{ "keyword-case", "upper", NULL, 0,
	  "select top 1 a, count(*), cast(b as int) from Foo where b is null order by a\nset nocount on\nif @x = 1 return\n",
	  "SELECT TOP 1 a, count(*), cast(b AS int) FROM Foo WHERE b IS NULL ORDER BY a\nSET NOCOUNT ON\nIF @x = 1 RETURN\n" },
	{ "keyword-case", "upper", NULL, 0,
	  "select a, row_number() over (order by a rows between unbounded preceding and current row) from t with (nolock) where [select] = 1\n",
	  "SELECT a, row_number() OVER (ORDER BY a ROWS BETWEEN UNBOUNDED PRECEDING AND CURRENT ROW) FROM t WITH (nolock) WHERE [select] = 1\n" },
	{ "keyword-case", "upper", NULL, BM_OPT_PG,
	  "do $$\nbegin\n    for r in select a from t loop\n        n := n + 1;\n    end loop;\nend\n$$;\n",
	  "DO $$\nBEGIN\n    FOR r IN SELECT a FROM t LOOP\n        n := n + 1;\n    END LOOP;\nEND\n$$;\n" },
	{ "keyword-case", "upper", NULL, BM_OPT_DB2,
	  "select a from t fetch first 5 rows only\n",
	  "SELECT a FROM t FETCH FIRST 5 ROWS ONLY\n" },
	{ "keyword-case", "keep", NULL, 0,
	  "SELECT Top 1 a, Count(*) From Foo Where b Is Null Order By a\n",
	  "SELECT Top 1 a, count(*) From Foo Where b Is Null Order By a\n" },
	{ "function-case", "lower", NULL, 0,
	  "select COUNT(*), Dbo.Count(1), @@ROWCOUNT, IsNull(a, 1) from t\n",
	  "select count(*), Dbo.Count(1), @@rowcount, isnull(a, 1) from t\n" },
	{ "function-case", "upper", NULL, 0,
	  "select count(*), dbo.count(1), @@rowcount, isnull(a, 1), count from t\n",
	  "select COUNT(*), dbo.count(1), @@ROWCOUNT, ISNULL(a, 1), count from t\n" },
	{ "function-case", "upper", NULL, BM_OPT_PG,
	  "select coalesce(a, 1), my_function(a) from t\n",
	  "select COALESCE(a, 1), my_function(a) from t\n" },
	{ "function-case", "keep", NULL, 0,
	  "SELECT COUNT(*), Sum(a), @@RowCount, min(b) from t\n",
	  "select COUNT(*), Sum(a), @@RowCount, min(b) from t\n" },
	{ "type-case", "lower", NULL, 0,
	  "declare @a INT, @b VarChar(10)\n",
	  "declare @a int, @b varchar(10)\n" },
	{ "type-case", "upper", NULL, 0,
	  "declare @a int, @b varchar(10), @c dbo.MyType\nselect cast(a as int) from t\n",
	  "declare @a INT, @b VARCHAR(10), @c dbo.MyType\nselect cast(a as INT) from t\n" },
	{ "type-case", "upper", NULL, BM_OPT_PG,
	  "select a::text from t\n",
	  "select a::TEXT from t\n" },
	{ "type-case", "keep", NULL, 0,
	  "DECLARE @a INT, @b VarChar(10), @c int\n",
	  "declare @a INT, @b VarChar(10), @c int\n" },
	{ "comma", "trailing", NULL, 0,
	  "select a\n     , b,\n    c\nfrom t\norder by a,\n    b\n",
	  "select\n    a,\n    b,\n    c\nfrom t\norder by\n    a,\n    b\n" },
	{ "comma", "leading", NULL, 0,
	  "select a\n     , b,\n    c\nfrom t\norder by a,\n    b\n",
	  "select\n    a\n  , b\n  , c\nfrom t\norder by\n    a\n  , b\n" },
	{ "comma", "leading", NULL, 0,
	  "declare @a int,\n        @b int\nupdate t\nset a = 1,\n    b = 2\nwhere a in (1, 2)\nexec p\n    @a = 1,\n    @b = 2\ninsert into t\n(\n    a,\n    b\n)\nselect a, b from u\n",
	  "declare @a int\n      , @b int\nupdate t\nset a = 1\n  , b = 2\nwhere a in (1, 2)\nexec p\n    @a = 1\n  , @b = 2\ninsert into t\n(\n    a\n  , b\n)\nselect a, b from u\n" },
	{ "comma", "leading", NULL, 0,
	  "select a, -- the first\n    b,\n    -- the last\n    c\nfrom t\n",
	  "select\n    a, -- the first\n    b,\n    -- the last\n    c\nfrom t\n" },
	{ "comma", "leading", NULL, BM_OPT_PG,
	  "select a,\n    b\nfrom t\ngroup by a,\n    b\n",
	  "select\n    a\n  , b\nfrom t\ngroup by\n    a\n  , b\n" },
	{ "comma", "leading", NULL, BM_OPT_DB2,
	  "create procedure p (\n    in a integer,\n    in b integer\n)\nlanguage sql\nbegin\nend\n",
	  "create procedure p (\n   in a integer\n , in b integer\n)\nlanguage sql\nbegin\nend\n" },
	{ "lists.select", "keep", NULL, 0,
	  "select a, b from t\nselect a,\n    b from t\n",
	  "select a, b from t\nselect\n    a,\n    b\nfrom t\n" },
	{ "lists.select", "vertical", NULL, 0,
	  "select a, b from t\nselect a from t\nselect distinct a, (select b, c) from t\n",
	  "select\n    a,\n    b\nfrom t\nselect a from t\nselect distinct\n    a,\n    (select\n         b,\n         c)\nfrom t\n" },
	{ "lists.select", "vertical", NULL, BM_OPT_PG,
	  "select a, b from t\n",
	  "select\n    a,\n    b\nfrom t\n" },
	{ "lists.first-item", "own-line", NULL, 0,
	  "select a,\n       b\nfrom t\n",
	  "select\n    a,\n    b\nfrom t\n" },
	{ "lists.first-item", "same-line", NULL, 0,
	  "select distinct top 3\n    a,\n    case when b = 1 then 2\n    else 3 end,\n    (select x,\n y from u) as z\nfrom t\ngroup by\n    a,\n    b\norder by a, b\n",
	  "select distinct top 3 a,\n                      case\n                          when b = 1 then 2\n                          else 3\n                      end,\n                      (select x,\n                              y\n                       from u) as z\nfrom t\ngroup by a,\n         b\norder by a, b\n" },
	{ "lists.first-item", "same-line", "comma=leading", 0,
	  "select a,\n    b\nfrom t\norder by\n    a,\n    b\n",
	  "select a\n     , b\nfrom t\norder by a\n       , b\n" },
	{ "lists.first-item", "same-line", NULL, 0,   /* what fmt: off keeps is left alone */
	  "select   1;\nselect\n-- fmt: off\ntop 10\n    a,   b\n-- fmt: on\nfrom t;\nselect   2;\n",
	  "select 1;\nselect\n-- fmt: off\ntop 10\n    a,   b\n-- fmt: on\nfrom t;\nselect 2;\n" },
	{ "function-case", "upper", "keyword-case=upper", 0,   /* the names of objects that are also functions' */
	  "select l.id from log (nolock) join dbo.rank (nolock) on rank.id = log.id\ncreate table t (a int references rank (id), b as dbo.format(a), index checksum (b))\n",
	  "SELECT l.id FROM log(nolock) JOIN dbo.rank(nolock) ON rank.id = log.id\nCREATE TABLE t (a int REFERENCES rank(id), b AS dbo.format(a), INDEX checksum(b))\n" },
	{ "function-case", "upper", NULL, 0,   /* left and coalesce are reserved, and functions where they are called */
	  "create table t (a int, b as coalesce(a, 1), c as left(a, 1), d as isnull(a, 1))\n",
	  "create table t (a int, b as COALESCE (a, 1), c as LEFT (a, 1), d as ISNULL(a, 1))\n" },
	{ "keyword-case", "upper", NULL, 0,   /* a column named range is no window frame */
	  "create table t (range int, constraint c check (range between 1 and 2))\nselect sum(a) over (order by b rows between 1 preceding and current row) from t\n",
	  "CREATE TABLE t (range int, CONSTRAINT c CHECK (range BETWEEN 1 AND 2))\nSELECT sum(a) OVER (ORDER BY b ROWS BETWEEN 1 PRECEDING AND CURRENT ROW) FROM t\n" },
	{ "keyword-case", "upper", NULL, BM_OPT_PG,
	  "create table t (id integer primary key, k integer, foreign key (k) references u (id));\n",
	  "CREATE TABLE t (id integer PRIMARY KEY, k integer, FOREIGN KEY (k) REFERENCES u (id));\n" },
	{ "clauses.where", "same-line", NULL, 0,
	  "select a from t\nwhere\na = 1 and b = 2\n",
	  "select a\nfrom t\nwhere a = 1\n  and b = 2\n" },
	{ "clauses.where", "own-line", "align.conditions=operand", 0,
	  "select a from t where a = 1\nselect a from t\nwhere a = 1 and (b = 2 or c = 3)\ngroup by a having count(*) > 1\nupdate t\nset a = 1 where b = 2\n",
	  "select a from t where a = 1\nselect a\nfrom t\nwhere\n    a = 1\n    and (b = 2 or c = 3)\ngroup by a\nhaving\n    count(*) > 1\nupdate t\nset a = 1\nwhere\n    b = 2\n" },
	{ "clauses.set", "same-line", NULL, 0,
	  "update t set\na = 1,\nb = 2\n",
	  "update t\nset a = 1,\n    b = 2\n" },
	{ "clauses.set", "own-line", "indent.width=2", 0,
	  "update t set a = 1, b = 2\nupdate t\nset a = 1,\nb = 2\nwhere c = 3\n",
	  "update t set a = 1, b = 2\nupdate t\nset\n  a = 1,\n  b = 2\nwhere c = 3\n" },
	{ "align.join", "0", NULL, 0,
	  "select a\nfrom t\n  join u on u.a = t.a\n",
	  "select a\nfrom t\njoin u\n  on u.a = t.a\n" },
	{ "align.join", "4", NULL, 0,
	  "select a\nfrom t\njoin u on u.a = t.a\nleft join v on v.a = t.a and v.b = 1\n",
	  "select a\nfrom t\n    join u\n      on u.a = t.a\n    left join v\n      on v.a = t.a\n     and v.b = 1\n" },
	{ "align.join", "5", NULL, 0,
	  "delete t\nfrom t join u on u.a = t.a\nwhere t.b = 1\n",
	  "delete t\nfrom t\n     join u\n       on u.a = t.a\nwhere t.b = 1\n" },
	{ "align.comma-space", "space", "comma=leading", 0,
	  "select a\n,b\nfrom t\n",
	  "select\n    a\n  , b\nfrom t\n" },
	{ "align.comma-space", "none", "comma=leading", 0,
	  "select a,\nb, f(c, d)\nfrom t\nwhere x in (1, 2)\n",
	  "select\n    a\n   ,b\n   ,f(c, d)\nfrom t\nwhere x in (1, 2)\n" },
	{ "align.ctes", "first", NULL, 0,
	  "with a as (\nselect 1 as x\n),\nb as (\nselect 2 as y\n)\nselect *\nfrom a, b\n",
	  "with a as (\n    select 1 as x\n),\n     b as (\n         select 2 as y\n     )\nselect *\nfrom a, b\n" },
	{ "align.ctes", "with", NULL, 0,
	  "with a as (\nselect 1 as x\n),\nb as (\nselect 2 as y\n)\nselect *\nfrom a, b\n",
	  "with a as (\n    select 1 as x\n),\nb as (\n    select 2 as y\n)\nselect *\nfrom a, b\n" },
	{ "align.ctes", "with", "comma=leading", 0,
	  "begin\nwith a as (\nselect 1 as x\n),\nb as (\nselect 2 as y\n)\nselect *\nfrom a, b\nend\n",
	  "begin\n    with a as (\n        select 1 as x\n    )\n    , b as (\n          select 2 as y\n      )\n    select *\n    from a, b\nend\n" },
	{ "align.values", "insert", NULL, 0,
	  "insert into t (a, b)\nvalues (1, 2),\n(3, 4)\n",
	  "insert into t (a, b)\nvalues (1, 2),\n(3, 4)\n" },
	{ "align.values", "first", NULL, 0,
	  "insert into t (a, b)\nvalues (1, 2),\n(3, 4)\n",
	  "insert into t (a, b)\nvalues (1, 2),\n       (3, 4)\n" },
	{ "align.conditions", "operand", NULL, 0,
	  "select a\nfrom t\nwhere a = 1 and b = 2\ngroup by a\nhaving a > 1 and b > 2\n",
	  "select a\nfrom t\nwhere a = 1\n      and b = 2\ngroup by a\nhaving a > 1\n       and b > 2\n" },
	{ "align.join-conditions", "operand", NULL, 0,
	  "select a\nfrom t\njoin u on u.a = t.a and u.b = 1\n",
	  "select a\nfrom t\njoin u\n  on u.a = t.a\n     and u.b = 1\n" },
	{ "blank-lines.in-queries", "remove", NULL, 0,
	  "select a\n\nfrom t\n",
	  "select a\nfrom t\n" },
	{ "blank-lines.in-queries", "keep", NULL, 0,
	  "with a as (\n\nselect 1 as x\n\n)\n\n\nselect *\nfrom a\n",
	  "with a as (\n\n    select 1 as x\n\n)\n\nselect *\nfrom a\n" },
	{ "lists.group-by", "keep", NULL, 0,
	  "select a from t group by a, b\nselect a from t group by a,\nb\n",
	  "select a from t group by a, b\nselect a\nfrom t\ngroup by\n    a,\n    b\n" },
	{ "lists.group-by", "vertical", NULL, 0,
	  "select a from t group by a, b\nselect a from t group by a\n",
	  "select a\nfrom t\ngroup by\n    a,\n    b\nselect a from t group by a\n" },
	{ "lists.order-by", "keep", NULL, 0,
	  "select a from t order by a, b\nselect a from t order by a,\nb\n",
	  "select a from t order by a, b\nselect a from t\norder by\n    a,\n    b\n" },
	{ "lists.order-by", "vertical", NULL, 0,
	  "select a, sum(a) over (partition by a order by a, b) from t order by a, b desc\nselect a from t order by a\nselect 1 union select 2 order by 1, 2\n",
	  "select a, sum(a) over (partition by a order by a, b) from t\norder by\n    a,\n    b desc\nselect a from t order by a\nselect 1 union select 2\norder by\n    1,\n    2\n" },
	{ "lists.order-by", "vertical", NULL, BM_OPT_DB2,
	  "select a from t order by a, b\n",
	  "select a from t\norder by\n    a,\n    b\n" },
	{ "lists.declare", "keep", NULL, 0,
	  "declare @a int, @b int\ndeclare @a int,\n@b int\ndeclare\n@a int, @b int\n",
	  "declare @a int, @b int\ndeclare @a int,\n        @b int\ndeclare\n    @a int,\n    @b int\n" },
	{ "lists.declare", "vertical", NULL, 0,
	  "declare @a int, @b int\ndeclare @c int\ndeclare\n    @d int, @e int\n",
	  "declare @a int,\n        @b int\ndeclare @c int\ndeclare\n    @d int,\n    @e int\n" },
	{ "lists.set", "keep", NULL, 0,
	  "update t set a = 1, b = 2\nupdate t set a = 1,\nb = 2\n",
	  "update t set a = 1, b = 2\nupdate t\nset a = 1,\n    b = 2\n" },
	{ "lists.set", "vertical", NULL, 0,
	  "update t set a = 1, b = 2 where c = 3\nupdate t set a = 1 where c = 3\n",
	  "update t\nset a = 1,\n    b = 2\nwhere c = 3\nupdate t set a = 1 where c = 3\n" },
	{ "lists.set", "vertical", NULL, BM_OPT_DB2,
	  "update t set a = 1, b = 2;\n",
	  "update t\nset a = 1,\n    b = 2;\n" },
	{ "lists.set", "vertical", NULL, 0,
	  "merge t using s on s.id = t.id when matched then update set a = 1, b = 2;\n",
	  "merge t\nusing s\n   on s.id = t.id\nwhen matched then\n    update set a = 1,\n               b = 2;\n" },
	{ "lists.exec", "keep", NULL, 0,
	  "exec p @a = 1, @b = 2\nexec p @a = 1,\n@b = 2\n",
	  "exec p @a = 1, @b = 2\nexec p\n    @a = 1,\n    @b = 2\n" },
	{ "lists.exec", "vertical", NULL, 0,
	  "exec p @a = 1, @b = 2\nexec p @a = 1\n",
	  "exec p\n    @a = 1,\n    @b = 2\nexec p @a = 1\n" },
	{ "joins.on", "own-line", NULL, 0,
	  "select a\nfrom t\njoin u on u.id = t.id and u.k = 1\nleft join v join w on w.id = v.id on v.id = t.id\n",
	  "select a\nfrom t\njoin u\n  on u.id = t.id\n and u.k = 1\nleft join v\n     join w\n       on w.id = v.id\n  on v.id = t.id\n" },
	{ "joins.on", "join-line", NULL, 0,
	  "select a\nfrom t\njoin u\n  on u.id = t.id and u.k = 1\nleft join v\n     join w\n       on w.id = v.id\n  on v.id = t.id\n",
	  "select a\nfrom t\njoin u on u.id = t.id\n      and u.k = 1\nleft join v\n     join w on w.id = v.id\n  on v.id = t.id\n" },
	{ "joins.on", "join-line", NULL, 0,
	  "update t set a = 1\nfrom t\njoin u\n  on u.id = t.id\n",
	  "update t\nset a = 1\nfrom t\njoin u on u.id = t.id\n" },
	{ "joins.on", "join-line", NULL, BM_OPT_PG,
	  "select a\nfrom t\nleft join u\n  on u.id = t.id\n",
	  "select a\nfrom t\nleft join u on u.id = t.id\n" },
	{ "joins.on", "join-line", NULL, 0,
	  "select a\nfrom t\njoin (\n    select b\n    from u\n) x\n  on x.b = t.b\n",
	  "select a\nfrom t\njoin (\n    select b\n    from u\n) x on x.b = t.b\n" },
	{ "case.then", "keep", NULL, 0,
	  "select\n    case when a = 1 then 2 when a = 3\n        then 4 end,\n    case when a = 1\n        then 2 when a = 3 then 4 end\nfrom t\n",
	  "select\n    case\n        when a = 1 then 2\n        when a = 3 then 4\n    end,\n    case\n        when a = 1\n        then 2\n        when a = 3\n        then 4\n    end\nfrom t\n" },
	{ "case.then", "own-line", NULL, 0,
	  "select\n    case when a = 1 then 2 when a = 3\n        then 4 end,\n    case when a = 1\n        then 2 when a = 3 then 4 end\nfrom t\n",
	  "select\n    case\n        when a = 1\n        then 2\n        when a = 3\n        then 4\n    end,\n    case\n        when a = 1\n        then 2\n        when a = 3\n        then 4\n    end\nfrom t\n" },
	{ "case.then", "when-line", NULL, 0,
	  "select\n    case when a = 1 then 2 when a = 3\n        then 4 end,\n    case when a = 1\n        then 2 when a = 3 then 4 end\nfrom t\n",
	  "select\n    case\n        when a = 1 then 2\n        when a = 3 then 4\n    end,\n    case\n        when a = 1 then 2\n        when a = 3 then 4\n    end\nfrom t\n" },
	{ "case.then", "own-line", NULL, 0,
	  "select case when a = 1 then 2 end, case a when 1 then 2\n    when 2 then 3 end\nfrom t\n",
	  "select case when a = 1 then 2 end, case a\n                                       when 1 then 2\n                                       when 2 then 3\n                                   end\nfrom t\n" },
	{ "align.conditions", "right", NULL, 0,
	  "select a\nfrom t\njoin u on u.id = t.id and u.k = 1\nwhere a = 1 and b = 2\ngroup by a\nhaving count(*) > 1 and min(b) > 2\nselect case when a = 1\n    or b = 2 then 1 end\nif @a = 1\n    and @b = 2\n    return\n",
	  "select a\nfrom t\njoin u\n  on u.id = t.id\n and u.k = 1\nwhere a = 1\n  and b = 2\ngroup by a\nhaving count(*) > 1\n   and min(b) > 2\nselect case\n           when a = 1\n             or b = 2 then 1\n       end\nif @a = 1\nand @b = 2\n    return\n" },
	{ "align.conditions", "indent", NULL, 0,
	  "select a\nfrom t\njoin u on u.id = t.id and u.k = 1\nwhere a = 1 and b = 2\ngroup by a\nhaving count(*) > 1 and min(b) > 2\nselect case when a = 1\n    or b = 2 then 1 end\nif @a = 1\n    and @b = 2\n    return\n",
	  "select a\nfrom t\njoin u\n  on u.id = t.id\n and u.k = 1\nwhere a = 1\n    and b = 2\ngroup by a\nhaving count(*) > 1\n    and min(b) > 2\nselect case\n           when a = 1\n               or b = 2 then 1\n       end\nif @a = 1\nand @b = 2\n    return\n" },
	{ "align.conditions", "under", NULL, 0,
	  "select a\nfrom t\njoin u on u.id = t.id and u.k = 1\nwhere a = 1 and b = 2\ngroup by a\nhaving count(*) > 1 and min(b) > 2\nselect case when a = 1\n    or b = 2 then 1 end\nif @a = 1\n    and @b = 2\n    return\n",
	  "select a\nfrom t\njoin u\n  on u.id = t.id\n and u.k = 1\nwhere a = 1\nand b = 2\ngroup by a\nhaving count(*) > 1\nand min(b) > 2\nselect case\n           when a = 1\n           or b = 2 then 1\n       end\nif @a = 1\nand @b = 2\n    return\n" },
	{ "align.conditions", "indent", NULL, 0,
	  "merge t\nusing s on s.id = t.id and s.k = t.k\nwhen matched and t.a = 1\n    and t.b = 2 then delete;\n",
	  "merge t\nusing s\n   on s.id = t.id and s.k = t.k\nwhen matched and t.a = 1\n    and t.b = 2 then\n    delete;\n" },
	{ "align.conditions", "indent", NULL, BM_OPT_PG,
	  "delete from t\nwhere a = 1 and b = 2\n  and exists (\n      select 1\n  );\n",
	  "delete from t\nwhere a = 1\n    and b = 2\n    and exists (\n        select 1\n    );\n" },
	{ "align.join-conditions", "right", NULL, 0,
	  "select a\nfrom t\njoin u on u.id = t.id and u.k = 1\nwhere a = 1 and b = 2\n",
	  "select a\nfrom t\njoin u\n  on u.id = t.id\n and u.k = 1\nwhere a = 1\n  and b = 2\n" },
	{ "align.join-conditions", "indent", NULL, 0,
	  "select a\nfrom t\njoin u on u.id = t.id and u.k = 1\nwhere a = 1 and b = 2\n",
	  "select a\nfrom t\njoin u\n  on u.id = t.id\n      and u.k = 1\nwhere a = 1\n  and b = 2\n" },
	{ "align.join-conditions", "under", NULL, 0,
	  "select a\nfrom t\njoin u on u.id = t.id and u.k = 1\nwhere a = 1 and b = 2\n",
	  "select a\nfrom t\njoin u\n  on u.id = t.id\n  and u.k = 1\nwhere a = 1\n  and b = 2\n" },
	{ "align.join-conditions", "indent", NULL, 0,
	  "merge t\nusing s on s.id = t.id and s.k = t.k\nwhen matched and t.a = 1\n    and t.b = 2 then delete;\n",
	  "merge t\nusing s\n    on s.id = t.id and s.k = t.k\nwhen matched and t.a = 1\n and t.b = 2 then\n    delete;\n" },
	{ "align.join-conditions", "under", NULL, 0,
	  "merge t\nusing s on s.id = t.id and s.k = t.k\nwhen matched and t.a = 1\n    and t.b = 2 then delete;\n",
	  "merge t\nusing s\non s.id = t.id and s.k = t.k\nwhen matched and t.a = 1\n and t.b = 2 then\n    delete;\n" },
	{ "align.join-conditions", "indent", "joins.on=join-line", 0,
	  "select a\nfrom t\njoin u on u.id = t.id and u.k = 1\nwhere a = 1 and b = 2\n",
	  "select a\nfrom t\njoin u on u.id = t.id\n    and u.k = 1\nwhere a = 1\n  and b = 2\n" },
	{ "align.join-conditions", "under", NULL, BM_OPT_DB2,
	  "select a\nfrom t\njoin u on u.id = t.id and u.k = 1\nwhere a = 1 and b = 2\n",
	  "select a\nfrom t\njoin u\n  on u.id = t.id\n  and u.k = 1\nwhere a = 1\n  and b = 2\n" },
	{ "align.join-on", "0", NULL, 0,
	  "select a\nfrom t\njoin u on u.id = t.id\nleft join v join w on w.id = v.id on v.id = t.id\n",
	  "select a\nfrom t\njoin u\non u.id = t.id\nleft join v\n     join w\n     on w.id = v.id\non v.id = t.id\n" },
	{ "align.join-on", "4", NULL, 0,
	  "select a\nfrom t\njoin u on u.id = t.id\nleft join v join w on w.id = v.id on v.id = t.id\n",
	  "select a\nfrom t\njoin u\n    on u.id = t.id\nleft join v\n     join w\n         on w.id = v.id\n    on v.id = t.id\n" },
	{ "align.join-on", "12", NULL, 0,
	  "select a\nfrom t\njoin u on u.id = t.id\nleft join v join w on w.id = v.id on v.id = t.id\n",
	  "select a\nfrom t\njoin u\n            on u.id = t.id\nleft join v\n     join w\n                 on w.id = v.id\n            on v.id = t.id\n" },
	{ "align.nested-join", "0", NULL, 0,
	  "select a\nfrom t\njoin u on u.id = t.id\nleft join v join w on w.id = v.id on v.id = t.id\n",
	  "select a\nfrom t\njoin u\n  on u.id = t.id\nleft join v\njoin w\n  on w.id = v.id\n  on v.id = t.id\n" },
	{ "align.nested-join", "4", NULL, 0,
	  "select a\nfrom t\njoin u on u.id = t.id\nleft join v join w on w.id = v.id on v.id = t.id\n",
	  "select a\nfrom t\njoin u\n  on u.id = t.id\nleft join v\n    join w\n      on w.id = v.id\n  on v.id = t.id\n" },
	{ "align.routine-parameters", "0", NULL, 0,
	  "create procedure p\n(\n   @a int,\n   @b int\n)\nas\nselect 1\n",
	  "create procedure p\n(\n@a int,\n@b int\n)\nas\nselect 1\n" },
	{ "align.routine-parameters", "4", NULL, 0,
	  "create procedure p\n(\n   @a int,\n   @b int\n)\nas\nselect 1\n",
	  "create procedure p\n(\n    @a int,\n    @b int\n)\nas\nselect 1\n" },
	{ "align.routine-parameters", "2", NULL, BM_OPT_PG,
	  "create function f(\n   a integer,\n   b integer\n)\nreturns integer language sql as 'select 1';\n",
	  "create function f(\n  a integer,\n  b integer\n)\nreturns integer\nlanguage sql as 'select 1';\n" },
	{ "align.declare", "0", NULL, 0,
	  "declare @a int,\n        @b int\ndeclare\n    @c int,\n    @d int\n",
	  "declare @a int,\n@b int\ndeclare\n    @c int,\n    @d int\n" },
	{ "align.declare", "4", NULL, 0,
	  "declare @a int,\n        @b int\ndeclare\n    @c int,\n    @d int\n",
	  "declare @a int,\n    @b int\ndeclare\n    @c int,\n    @d int\n" },
	{ "align.set", "0", NULL, 0,
	  "update t\nset a = 1,\n    b = 2\n",
	  "update t\nset a = 1,\nb = 2\n" },
	{ "align.set", "8", NULL, 0,
	  "update t\nset a = 1,\n    b = 2\n",
	  "update t\nset a = 1,\n        b = 2\n" },
	{ "align.leading-comma", "hang", "comma=leading", 0,
	  "begin\n    select\n        a,\n        b\n    from t\n    declare @a int,\n            @b int\nend\n",
	  "begin\n    select\n        a\n      , b\n    from t\n    declare @a int\n          , @b int\nend\n" },
	{ "align.leading-comma", "item", "comma=leading", 0,
	  "begin\n    select\n        a,\n        b\n    from t\n    declare @a int,\n            @b int\nend\n",
	  "begin\n    select\n        a\n        , b\n    from t\n    declare @a int\n            , @b int\nend\n" },
	{ "blank-lines.max", "1", NULL, 0,
	  "select 1\n\nselect 2\n\n\nselect 3\n\n\n\nselect 4\n\n\n\n\nselect 5\n",
	  "select 1\n\nselect 2\n\nselect 3\n\nselect 4\n\nselect 5\n" },
	{ "blank-lines.max", "2", NULL, 0,
	  "select 1\n\nselect 2\n\n\nselect 3\n\n\n\nselect 4\n\n\n\n\nselect 5\n",
	  "select 1\n\nselect 2\n\n\nselect 3\n\n\nselect 4\n\n\nselect 5\n" },
	{ "blank-lines.max", "3", NULL, 0,
	  "select 1\n\nselect 2\n\n\nselect 3\n\n\n\nselect 4\n\n\n\n\nselect 5\n",
	  "select 1\n\nselect 2\n\n\nselect 3\n\n\n\nselect 4\n\n\n\nselect 5\n" },
	{ "blank-lines.in-blocks", "remove", NULL, 0,
	  "begin\n\n    select 1\n\n    select a\n\n    from t\n\nend\n",
	  "begin\n    select 1\n\n    select a\n    from t\nend\n" },
	{ "blank-lines.in-blocks", "keep", NULL, 0,
	  "begin\n\n    select 1\n\n    select a\n\n    from t\n\nend\n",
	  "begin\n\n    select 1\n\n    select a\n    from t\n\nend\n" },
	{ "blank-lines.in-blocks", "keep", NULL, BM_OPT_PG,
	  "do $$\nbegin\n\n    a := 1;\n\nend\n$$;\n",
	  "do $$\nbegin\n\n    a := 1;\n\nend\n$$;\n" },
	{ "end-of-line", "keep", NULL, 0,
	  "select 1\r\nselect 2\n",
	  "select 1\r\nselect 2\r\n" },
	{ "end-of-line", "lf", NULL, 0,
	  "select 1\r\nselect 'a\r\nb'\r\n",
	  "select 1\nselect 'a\r\nb'\n" },
	{ "end-of-line", "crlf", NULL, 0,
	  "select 1\nselect 'a\nb'\n",
	  "select 1\r\nselect 'a\nb'\r\n" },
	{ "final-newline", "keep", NULL, 0,
	  "select 1",
	  "select 1" },
	{ "final-newline", "always", NULL, 0,
	  "select 1",
	  "select 1\n" },
	{ "final-newline", "always", NULL, 0,
	  "select 1\r\nselect 2 -- x",
	  "select 1\r\nselect 2 -- x\r\n" },
	{ "final-newline", "always", NULL, 0,
	  "select 1\n\n",
	  "select 1\n\n" },
};
static char fired[sizeof cases / sizeof *cases];   /* the case shows another text than the preset's */

static void test_layout(void)
{
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		const Case *c = &cases[i];
		BmStyle with = style_of(c->with ? c->with : ""), s = with;
		set(&s, c->key, c->value);
		saw(c->key, c->value);
		BmOptions o = options(c->bits, &s), od = options(c->bits, &with);
		char *out = NULL;
		size_t n = 0, nf = 0, kept = 0;
		BmFinding *f = NULL;
		int r = bm_format(c->before, strlen(c->before), &o, &out, &n, &f, &nf);
		CHECK(r == BM_OK, "%s = %s: bm_format returned %d", c->key, c->value, r);
		if (r) continue;
		for (size_t k = 0; k < nf; k++) kept += !bm_rule_is_lint(f[k].rule);
		CHECK(!kept, "%s = %s: %zu findings that are not lint in the result of case %zu", c->key, c->value, kept, i);
		CHECK(n == strlen(c->after) && !memcmp(out, c->after, n), "%s = %s%s%s, from\n%s--- want\n%s--- got\n%s---", c->key, c->value, c->with ? " with " : "", c->with ? c->with : "", c->before, c->after, out);
		CHECK(count_rule(c->after, strlen(c->after), &o, 0) == 0, "%s = %s: the checker has a layout finding in the text of case %zu", c->key, c->value, i);
		/* the option is what did it: at the preset's value the text is another one */
		BmOptionInfo info;
		for (size_t k = 0; !bm_option_info(k, &info) && strcmp(info.key, c->key); k++) ;
		size_t dn;
		char *d = format(c->before, strlen(c->before), &od, &dn);
		int same = dn == n && !memcmp(d, out, n), preset = !strcmp(info.preset, c->value);
		CHECK(!preset || same, "%s = %s, the preset's value, is not what leaving it out gives", c->key, c->value);
		if (!preset && !same) {   /* and the checker sees the difference: in one text by the other's style, or (a value that allows more) the other way round */
			CHECK(count_rule(d, dn, &o, 0) || count_rule(out, n, &od, 0), "%s = %s: the checker sees no difference to the Bombus style (case %zu)", c->key, c->value, i);
			fired[i] = 1;
		}
		bm_free_text(NULL, d);
		bm_free_text(NULL, out);
		bm_free_findings(NULL, f);
	}
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {   /* a value that is not the preset's has a case that shows it */
		int any = 0;
		BmOptionInfo info;
		for (size_t k = 0; !bm_option_info(k, &info) && strcmp(info.key, cases[i].key); k++) ;
		if (!strcmp(info.preset, cases[i].value)) continue;
		for (size_t k = 0; k < sizeof cases / sizeof *cases; k++) any |= fired[k] && !strcmp(cases[k].key, cases[i].key) && !strcmp(cases[k].value, cases[i].value);
		CHECK(any, "%s = %s changes nothing in any of its cases", cases[i].key, cases[i].value);
	}
}

/* every option has its cases: an enum every value, a number two values at least that are not the preset's */
static void test_covered(void)
{
	CHECK(bm_option_count() <= MAXOPT, "more options than this test has room for");
	for (size_t i = 0; i < bm_option_count() && i < MAXOPT; i++) {
		BmOptionInfo o;
		CHECK(bm_option_info(i, &o) == BM_OK, "option %zu has no info", i);
		CHECK(o.doc && *o.doc && o.key && o.preset, "option %zu: key, doc or preset missing", i);
		int others = 0;
		if (o.values) for (size_t v = 0; o.values[v]; v++) {
			int any = 0;
			for (size_t k = 0; k < MAXVAL; k++) any |= !strcmp(seen[i][k], o.values[v]);
			CHECK(any, "no case for %s = %s", o.key, o.values[v]);
		} else {
			for (size_t k = 0; k < MAXVAL && seen[i][k][0]; k++) others += strcmp(seen[i][k], o.preset) != 0;
			CHECK(others >= 2, "%d cases for values of %s other than the preset's: two at least", others, o.key);
		}
	}
	BmOptionInfo o;
	CHECK(bm_option_info(bm_option_count(), &o) == BM_EINVAL, "an option past the last");
}

/* ---- the lint options ---- */

static void long_line(int limit, const char *text, unsigned tab)
{
	BmStyle s = BM_STYLE_INIT;
	if (text) set(&s, "lint.long-limit", text), saw("lint.long-limit", text);
	BmOptions o = options(0, &s);
	o.tab_width = tab;
	char *b = malloc((size_t)limit + 16);
	if (!b) exit(2);
	for (int over = 0; over < 2; over++) {
		size_t n = 0;
		n += (size_t)sprintf(b, tab ? "select 1\n\tselect '" : "select 1\nselect '");   /* a tab counts as its columns */
		int columns = (int)n - 9 + (tab ? (int)tab - 1 : 0);
		while (columns < limit - 1 + over) b[n++] = 'x', columns++;
		b[n++] = '\'', b[n++] = '\n';
		BmFinding *f = NULL;
		size_t nf = 0, found = 0;
		CHECK(bm_check(b, n, &o, &f, &nf, NULL) == BM_OK, "long: check failed");
		for (size_t i = 0; i < nf; i++) if (f[i].rule == BM_LONG) {
			found++;
			CHECK(f[i].want == limit && f[i].have == limit + 1 && f[i].at == 9, "long-limit %d: want %d, have %d at %zu for a line of %d", limit, f[i].want, f[i].have, f[i].at, limit + 1);
		}
		CHECK(found == (size_t)over, "long-limit %d: %zu findings for a line of %d columns", limit, found, limit + over);
		bm_free_findings(NULL, f);
	}
	free(b);
}

/* one finding of each rule at least */
static const char every_rule[] =
	"SELECT  Name, b\n    from t where a = 1 and b = 2 or c = 3 \n\n\n\n  select 1 -- why\ninsert into t values (1)\ndeclare @a int\ndeclare @b int\nselect unistr('x')\n"
	"select 'xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx'\n";

static void test_lint(void)
{
	long_line(150, NULL, 0), long_line(150, "150", 0), long_line(40, "40", 0), long_line(97, "97", 0), long_line(10000, "10000", 0), long_line(60, "60", 8);
	static const struct { const char *name; int sev; } sevs[] = { { "off", BMS_OFF }, { "info", BMS_INFO }, { "warning", BMS_WARNING }, { "error", BMS_ERROR } };
	size_t len = strlen(every_rule), rules = 0;
	BmOptions plain = options(0, NULL);
	size_t before[BM_RULE_COUNT];
	for (int r = 1; r < BM_RULE_COUNT; r++) before[r] = count_rule(every_rule, len, &plain, r);
	for (size_t i = 0; i < bm_option_count(); i++) {
		BmOptionInfo info;
		bm_option_info(i, &info);
		if (strncmp(info.key, "lint.", 5) || !info.values) continue;
		int rule = 0;
		for (int r = 1; r < BM_RULE_COUNT; r++) if (!strcmp(bm_rule_name(r), info.key + 5)) rule = r;
		CHECK(rule, "%s names no rule", info.key);
		if (!rule) continue;
		rules++;
		CHECK(before[rule] > 0, "the text for the severities has no %s finding", info.key + 5);
		int tsql_only = rule == BM_DECLARE || rule == BM_VERSION;
		for (size_t k = 0; k < 4; k++) {
			BmStyle s = BM_STYLE_INIT;
			if (!strcmp(sevs[k].name, "off") && !bm_rule_is_lint(rule)) {
				const char *why = NULL;
				CHECK(bm_style_set(&s, info.key, "off", &why) == BM_EINVAL && why && *why, "%s can be off", info.key);
				s.severity[rule] = BMS_OFF;
				BmOptions o = options(0, &s);
				BmOptionsError e;
				CHECK(bm_options_check(&o, &e) == BM_EINVAL && !strcmp(e.key, info.key), "%s off in the struct is not refused", info.key);
				continue;
			}
			set(&s, info.key, sevs[k].name), saw(info.key, sevs[k].name);
			BmOptions o = options(0, &s);
			CHECK(bm_rule_severity(&o, rule) == sevs[k].sev, "%s = %s: the severity is %d", info.key, sevs[k].name, bm_rule_severity(&o, rule));
			for (int r = 1; r < BM_RULE_COUNT; r++) {
				size_t n = count_rule(every_rule, len, &o, r), want = r == rule && sevs[k].sev == BMS_OFF ? 0 : before[r];
				CHECK(n == want, "%s = %s: %zu %s findings, not %zu", info.key, sevs[k].name, n, bm_rule_name(r), want);
				if (r != rule) CHECK(bm_rule_severity(&o, r) == bm_rule_severity(NULL, r), "%s changes the severity of %s", info.key, bm_rule_name(r));
			}
			/* bm_format's findings too */
			if (bm_rule_is_lint(rule)) {
				char *out;
				size_t on, nf, n = 0;
				BmFinding *f;
				CHECK(bm_format(every_rule, len, &o, &out, &on, &f, &nf) == BM_OK, "format failed");
				for (size_t j = 0; j < nf; j++) n += f[j].rule == rule;
				CHECK((n == 0) == (sevs[k].sev == BMS_OFF), "%s = %s: bm_format has %zu findings", info.key, sevs[k].name, n);
				bm_free_text(NULL, out), bm_free_findings(NULL, f);
			}
			for (unsigned d = BM_OPT_DB2; d <= BM_OPT_PG; d += BM_OPT_PG - BM_OPT_DB2) {
				BmOptions od = options(d, &s);
				CHECK(bm_rule_severity(&od, rule) == (tsql_only ? BMS_OFF : sevs[k].sev), "%s = %s in another dialect: the severity is %d", info.key, sevs[k].name, bm_rule_severity(&od, rule));
				if (tsql_only) CHECK(count_rule(every_rule, len, &od, rule) == 0, "%s: a finding in another dialect", info.key);
			}
		}
	}
	int all = 0;
	for (int r = BM_WHITESPACE; r < BM_RULE_COUNT; r++) all++;
	CHECK(rules == (size_t)all, "%zu options for the severities of %d rules", rules, all);
	for (int r = BM_PARSE; r < BM_WHITESPACE; r++) CHECK(bm_rule_severity(NULL, r) == BMS_ERROR, "%s is not an error", bm_rule_name(r));
	CHECK(bm_rule_severity(NULL, 0) == BMS_OFF && bm_rule_severity(NULL, BM_RULE_COUNT) == BMS_OFF, "a rule that is none has a severity");

	/* the target version: new in 2019, 2022 and 2025 */
	const char *sql = "select approx_count_distinct(a), greatest(1, 2), unistr('x') from t\n";
	static const struct { const char *target; long today; size_t findings; } target[] = {
		{ "2016", 0, 3 }, { "2017", 0, 3 }, { "2019", 0, 2 }, { "2022", 0, 1 }, { "2025", 0, 0 },
		{ "2016", 20400101, 3 }, { "2019", 19990101, 2 }, { "2022", 20400101, 1 }, { "2025", 19990101, 0 },   /* no day changes a pinned one */
		{ "auto", 20200101, 3 }, { "auto", 20220101, 3 }, { "auto", 20240101, 2 }, { "auto", 20260101, 1 }, { "auto", 20300101, 0 },
	};
	for (size_t i = 0; i < sizeof target / sizeof *target; i++) {
		BmStyle s = BM_STYLE_INIT;
		set(&s, "tsql.target-version", target[i].target), saw("tsql.target-version", target[i].target);
		BmOptions o = options(0, &s);
		o.today = target[i].today;
		size_t n = count_rule(sql, strlen(sql), &o, BM_VERSION);
		CHECK(n == target[i].findings, "target-version %s on %ld: %zu version findings, not %zu", target[i].target, target[i].today, n, target[i].findings);
	}
}

/* ---- what is refused ---- */

/* no function takes the options: each returns BM_EINVAL and leaves nothing */
static void refused(const BmOptions *o, const char *key, const char *what)
{
	BmOptionsError e = { NULL, NULL };
	int r = bm_options_check(o, &e);
	CHECK(r == BM_EINVAL && e.key && !strcmp(e.key, key) && e.why && *e.why, "%s: bm_options_check returned %d, key %s, not %s", what, r, e.key ? e.key : "none", key);
	CHECK(bm_options_check(o, NULL) == BM_EINVAL, "%s: without a BmOptionsError", what);
	char *out = (char *)1, buf[16];
	size_t n = 7, nf = 7, a = 0, z = 1, oa, oz, (*spans)[2] = (size_t (*)[2])1;
	BmFinding *f = (BmFinding *)1;
	BmStats st;
	CHECK(bm_format("select 1", 8, o, &out, &n, &f, &nf) == BM_EINVAL && !out && !f && !n && !nf, "%s: bm_format", what);
	f = (BmFinding *)1;
	CHECK(bm_check("select 1", 8, o, &f, &nf, NULL) == BM_EINVAL && !f && !nf, "%s: bm_check", what);
	CHECK(bm_parse_stats("select 1", 8, o, &st, NULL, NULL) == BM_EINVAL, "%s: bm_parse_stats", what);
	CHECK(bm_statements("select 1", 8, o, &spans, &n) == BM_EINVAL && !spans, "%s: bm_statements", what);
	CHECK(bm_edit("a", 1, "b", 1, o, &a, &z, &oa, &oz) == BM_EINVAL, "%s: bm_edit", what);
	CHECK(bm_style_id(o) == 0, "%s: bm_style_id", what);
	CHECK(bm_style_get(o, 0, buf, sizeof buf) == BM_EINVAL, "%s: bm_style_get", what);
	CHECK(bm_style_selftest(o) == BM_EINVAL, "%s: bm_style_selftest", what);
	CHECK(bm_rule_severity(o, BM_PARSE) == BMS_OFF, "%s: bm_rule_severity", what);
}

static void test_refused(void)
{
	BmOptionsError e = { "x", "x" };
	CHECK(bm_options_check(NULL, &e) == BM_OK && !e.key && !e.why, "NULL options are valid, and the error is cleared");
	BmOptions o = BM_OPTIONS_INIT;
	CHECK(bm_options_check(&o, &e) == BM_OK, "BM_OPTIONS_INIT is valid");
#define OPT_IS(field, value, key) do { BmOptions b = BM_OPTIONS_INIT; b.field = value; refused(&b, key, #field " = " #value); } while (0)
	OPT_IS(size, 0, "options"); OPT_IS(size, 8, "options"); OPT_IS(size, 65537, "options");
	OPT_IS(flags, 4, "flags"); OPT_IS(flags, 0x80000000u, "flags");
	OPT_IS(dialect, 3, "dialect"); OPT_IS(dialect, -1, "dialect");
	OPT_IS(tab_width, 17, "tab-width");
	OPT_IS(max_nesting, 5001, "max_nesting"); OPT_IS(max_expansion, 1001, "max_expansion");
	OPT_IS(today, 12, "today"); OPT_IS(today, -1, "today"); OPT_IS(today, 100000101, "today");
#define STYLE_IS(field, value, key) do { BmStyle s = BM_STYLE_INIT; s.field = value; BmOptions b = options(0, &s); refused(&b, key, #field " = " #value); } while (0)
	STYLE_IS(size, 0, "style"); STYLE_IS(size, sizeof(size_t), "style"); STYLE_IS(size, 65537, "style");
	STYLE_IS(preset, 2, "preset"); STYLE_IS(indent_style, 3, "indent.style"); STYLE_IS(indent_width, 9, "indent.width");
	STYLE_IS(keyword_case, 4, "keyword-case"); STYLE_IS(function_case, 4, "function-case"); STYLE_IS(type_case, 4, "type-case");
	STYLE_IS(comma, 3, "comma"); STYLE_IS(where_first, 3, "clauses.where"); STYLE_IS(set_first, 3, "clauses.set"); STYLE_IS(comma_space, 3, "align.comma-space"); STYLE_IS(align_ctes, 3, "align.ctes");
	STYLE_IS(align_values, 3, "align.values"); STYLE_IS(align_join, 14, "align.join"); STYLE_IS(blank_in_queries, 3, "blank-lines.in-queries"); STYLE_IS(first_item, 3, "lists.first-item"); STYLE_IS(leading_comma, 3, "align.leading-comma"); STYLE_IS(join_on, 3, "joins.on"); STYLE_IS(case_then, 4, "case.then");
	STYLE_IS(conditions, 5, "align.conditions"); STYLE_IS(join_conditions, 5, "align.join-conditions");
	STYLE_IS(align_on, 14, "align.join-on"); STYLE_IS(align_nested, 14, "align.nested-join"); STYLE_IS(align_params, 14, "align.routine-parameters");
	STYLE_IS(align_declare, 14, "align.declare"); STYLE_IS(align_set, 255, "align.set");
	STYLE_IS(max_blank_lines, 4, "blank-lines.max"); STYLE_IS(blank_in_blocks, 3, "blank-lines.in-blocks");
	STYLE_IS(eol, 4, "end-of-line"); STYLE_IS(final_newline, 3, "final-newline");
	STYLE_IS(list_form[BMS_L_SELECT], 3, "lists.select"); STYLE_IS(list_form[BMS_L_GROUP_BY], 3, "lists.group-by"); STYLE_IS(list_form[BMS_L_ORDER_BY], 3, "lists.order-by");
	STYLE_IS(list_form[BMS_L_DECLARE], 3, "lists.declare"); STYLE_IS(list_form[BMS_L_SET], 3, "lists.set"); STYLE_IS(list_form[BMS_L_EXEC], 3, "lists.exec");
	STYLE_IS(list_form[BMS_L_EXEC + 1], 1, "lists"); STYLE_IS(list_form[BMS_L_SLOTS - 1], 1, "lists");
	STYLE_IS(severity[0], BMS_INFO, "lint"); STYLE_IS(severity[BM_PARSE], BMS_WARNING, "lint"); STYLE_IS(severity[BM_RULE_COUNT], BMS_INFO, "lint"); STYLE_IS(severity[BMS_RULE_SLOTS - 1], BMS_INFO, "lint");
	STYLE_IS(severity[BM_OR], 5, "lint.or"); STYLE_IS(severity[BM_INDENT], BMS_OFF, "lint.indent");
	STYLE_IS(long_line, 39, "lint.long-limit"); STYLE_IS(long_line, 10001, "lint.long-limit");
	STYLE_IS(tsql_target, 1, "tsql.target-version"); STYLE_IS(tsql_target, 2018, "tsql.target-version");
	/* no byte of the struct is read without being checked */
	for (size_t at = offsetof(BmStyle, preset); at < sizeof(BmStyle); at++) {
		BmStyle s = BM_STYLE_INIT;
		((unsigned char *)&s)[at] = 0xFF;
		if (at == offsetof(BmStyle, long_line) ) continue;   /* its low byte: 255 columns */
		BmOptions b = options(0, &s);
		CHECK(bm_options_check(&b, &e) == BM_EINVAL, "0xFF at byte %zu of BmStyle is taken", at);
	}
	/* tabs and tab-width */
	BmStyle tabs = style_of("indent.style=tab,indent.width=2");
	BmOptions b = options(0, &tabs);
	b.tab_width = 4;
	refused(&b, "tab-width", "indent.style = tab, tab-width 4 beside an indent of 2");
	b.tab_width = 2;
	CHECK(bm_options_check(&b, NULL) == BM_OK, "tab-width = indent.width with tabs is valid");
	b.style = NULL, b.tab_width = 16;
	CHECK(bm_options_check(&b, NULL) == BM_OK, "tab-width 16 is valid");
}

/* a caller built against another header: a larger struct with a tail this library does not know, a smaller one */
static void test_sizes(void)
{
	const char *sql = "SELECT a,\n    b from t\n";
	struct { BmStyle s; unsigned char tail[24]; } big;
	struct { BmOptions o; unsigned char tail[24]; } bigo;
	memset(&big, 0, sizeof big), memset(&bigo, 0, sizeof bigo);
	big.s = style_of("keyword-case=upper,comma=leading"), big.s.size = sizeof big;
	BmOptions o = options(0, &big.s);
	bigo.o = o, bigo.o.size = sizeof bigo;
	size_t n;
	char *out = format(sql, strlen(sql), &bigo.o, &n);
	CHECK(!strcmp(out, "SELECT\n    a\n  , b\nFROM t\n"), "a larger style and larger options with a zero tail: got\n%s", out);
	bm_free_text(NULL, out);
	for (size_t i = sizeof(BmStyle); i < sizeof big; i++) {
		((unsigned char *)&big)[i] = 1;
		refused(&o, "style", "a style with an option of a newer header");
		((unsigned char *)&big)[i] = 0;
	}
	for (size_t i = sizeof(BmOptions); i < sizeof bigo; i++) {
		((unsigned char *)&bigo)[i] = 1;
		refused(&bigo.o, "options", "options with a field of a newer header");
		((unsigned char *)&bigo)[i] = 0;
	}
	/* an older header: the struct ends early, in memory too (under a sanitizer reading on is an error) */
	BmStyle full = style_of("keyword-case=upper,comma=leading");
	for (size_t size = offsetof(BmStyle, function_case); size < sizeof(BmStyle); size++) {
		BmStyle *old = malloc(size);
		if (!old) exit(2);
		memcpy(old, &full, size);
		memcpy(old, &size, sizeof size);
		BmOptions oo = options(0, NULL);
		oo.style = old;
		CHECK(bm_options_check(&oo, NULL) == BM_OK, "a style of %zu bytes is refused", size);
		out = format(sql, strlen(sql), &oo, &n);
		CHECK(!strcmp(out, size > offsetof(BmStyle, comma) ? "SELECT\n    a\n  , b\nFROM t\n" : "SELECT\n    a,\n    b\nFROM t\n"), "a style of %zu bytes: got\n%s", size, out);
		bm_free_text(NULL, out);
		free(old);
	}
	size_t old_size = offsetof(BmOptions, style);
	BmOptions *old = malloc(old_size);
	if (!old) exit(2);
	o = options(0, &full), o.size = old_size;
	memcpy(old, &o, old_size);
	out = format(sql, strlen(sql), old, &n);
	CHECK(!strcmp(out, "select\n    a,\n    b\nfrom t\n"), "options from before BmOptions.style: got\n%s", out);
	CHECK(bm_style_id(old) == bm_style_id(NULL), "options from before BmOptions.style have the Bombus style");
	bm_free_text(NULL, out);
	free(old);
}

/* ---- options by name ---- */

static void junk(const char *key, const char *value)
{
	BmStyle s = style_of("comma=leading,align.join-on=7,tsql.target-version=2019"), had = s;
	const char *why = NULL;
	int r = bm_style_set(&s, key, value, &why);
	CHECK(r == BM_EINVAL && why && *why, "%s = '%s' is taken", key ? key : "NULL", value ? value : "NULL");
	CHECK(bm_style_set(&s, key, value, NULL) == BM_EINVAL, "%s: without a why", key ? key : "NULL");
	CHECK(!memcmp(&s, &had, sizeof s), "%s = '%s' is refused and changes the style", key ? key : "NULL", value ? value : "NULL");
}

static void test_names(void)
{
	static const char *const no_number[] = { "", " ", "x", "-1", "+4", "04", " 4", "4 ", "4.0", "0x4", "1e1", "99999", "100000", "4294967300", "18446744073709551620", "keep" };
	static const char *const no_name[] = { "", " ", "Upper", "UPPER", "upper ", " upper", "upp", "lowerx", "1", "0", "null" };
	junk(NULL, "upper"), junk("comma", NULL), junk("", ""), junk("no-such-option", "1"), junk("Comma", "leading"), junk("comma ", "leading"), junk("keyword_case", "upper"), junk("lists", "keep"), junk("lint.parse", "off");
	const char *why;
	CHECK(bm_style_set(NULL, "comma", "leading", &why) == BM_EINVAL && why, "a NULL style");
	BmStyle none = { 0 };
	CHECK(bm_style_set(&none, "comma", "leading", &why) == BM_EINVAL && !none.comma, "a style without BM_STYLE_INIT");
	unsigned long long preset_id = bm_style_id(NULL);
	CHECK(preset_id != 0, "the Bombus style has no id");
	char buf[32];
	for (size_t i = 0; i < bm_option_count(); i++) {
		BmOptionInfo o;
		bm_option_info(i, &o);
		if (o.values) for (size_t k = 0; k < sizeof no_name / sizeof *no_name; k++) junk(o.key, no_name[k]);
		else {
			for (size_t k = 0; k < sizeof no_number / sizeof *no_number; k++) junk(o.key, no_number[k]);
			snprintf(buf, sizeof buf, "%d", o.max + 1), junk(o.key, buf);
			if (o.min) snprintf(buf, sizeof buf, "%d", o.min - 1), junk(o.key, buf);
		}
		CHECK(bm_style_get(NULL, i, buf, sizeof buf) == BM_OK && !strcmp(buf, o.preset), "%s of the Bombus style is %s, its info says %s", o.key, buf, o.preset);
		/* set, then get: the same value, the other options as they were, and an id of its own */
		unsigned long long ids[16];
		size_t nids = 0;
		for (int v = 0; v < 16 && (o.values ? o.values[v] != NULL : v < 3); v++) {
			char num[16];
			snprintf(num, sizeof num, "%d", v == 0 ? o.min : v == 1 ? o.max : atoi(o.preset));
			const char *t = o.values ? o.values[v] : num;
			BmStyle s = style_of("comma=leading"), only = BM_STYLE_INIT;
			why = "x";
			CHECK(bm_style_set(&s, o.key, t, &why) == BM_OK && !why, "%s = %s is refused", o.key, t);
			set(&only, o.key, t);
			BmOptions os = options(0, &s), oo = options(0, &only);
			for (size_t k = 0; k < bm_option_count(); k++) {
				BmOptionInfo p;
				bm_option_info(k, &p);
				CHECK(bm_style_get(&os, k, buf, sizeof buf) == BM_OK, "bm_style_get of %s", p.key);
				CHECK(!strcmp(buf, k == i ? t : !strcmp(p.key, "comma") ? "leading" : p.preset), "%s = %s: %s is %s", o.key, t, p.key, buf);
			}
			CHECK(bm_style_get(&oo, i, buf, strlen(t)) == BM_EINVAL, "%s: a buffer too short for %s and its NUL", o.key, t);
			CHECK(bm_style_get(&oo, i, buf, strlen(t) + 1) == BM_OK, "%s: a buffer just long enough for %s", o.key, t);
			unsigned long long id = bm_style_id(&oo);
			CHECK((id == preset_id) == !strcmp(t, o.preset), "%s = %s: the id is%s the Bombus style's", o.key, t, id == preset_id ? "" : " not");
			for (size_t k = 0; k < nids; k++) CHECK(ids[k] != id || !strcmp(t, o.preset), "two values of %s have the same id", o.key);
			ids[nids++] = id;
		}
	}
	CHECK(bm_style_get(NULL, bm_option_count(), buf, sizeof buf) == BM_EINVAL, "bm_style_get past the last");
	/* the id: of the values, not of how they were given */
	BmStyle a = style_of("comma=leading,indent.width=2"), b = style_of("indent.width=2,comma=trailing,comma=leading,joins.on=own-line");
	BmOptions oa = options(0, &a), ob = options(0, &b);
	CHECK(bm_style_id(&oa) == bm_style_id(&ob), "the same style in another order has another id");
	ob.tab_width = 4;
	CHECK(bm_style_id(&oa) == bm_style_id(&ob), "tab-width 4 is the default");
	ob.tab_width = 8;
	CHECK(bm_style_id(&oa) != bm_style_id(&ob), "tab-width 8 changes where a text's lines go, and not the id");
}

/* ---- the presets ---- */

static int same_result(const char *src, size_t len, const BmOptions *a, const BmOptions *b)
{
	char *oa = NULL, *ob = NULL;
	size_t na = 0, nb = 0, ca = 0, cb = 0;
	BmFinding *fa = NULL, *fb = NULL;
	int ra = bm_format(src, len, a, &oa, &na, &fa, &ca), rb = bm_format(src, len, b, &ob, &nb, &fb, &cb);
	int same = ra == BM_OK && rb == BM_OK && na == nb && !memcmp(oa, ob, na) && ca == cb;
	for (int check = 0; check < 2; check++) {
		for (size_t i = 0; same && i < ca; i++) same = fa[i].at == fb[i].at && fa[i].rule == fb[i].rule && fa[i].want == fb[i].want && fa[i].have == fb[i].have && !strcmp(fa[i].msg, fb[i].msg);
		bm_free_findings(NULL, fa), bm_free_findings(NULL, fb);
		if (check) break;
		ra = bm_check(src, len, a, &fa, &ca, NULL), rb = bm_check(src, len, b, &fb, &cb, NULL);
		same &= ra == BM_OK && rb == BM_OK && ca == cb;
	}
	bm_free_text(NULL, oa), bm_free_text(NULL, ob);
	return same;
}

/* NULL options, zero options, the zero style, and every preset value set by name are one style */
static void test_presets(void)
{
	BmStyle zero = BM_STYLE_INIT, named = BM_STYLE_INIT;
	for (size_t i = 0; i < bm_option_count(); i++) {
		BmOptionInfo o;
		bm_option_info(i, &o);
		set(&named, o.key, o.preset);
	}
	for (size_t i = 0; i < nsamples; i++) {
		const Sample *s = &samples[i];
		BmOptions none = bm_options_from_bits(s->bits), z = none, n = none, init = BM_OPTIONS_INIT;
		z.style = &zero, n.style = &named;
		CHECK(same_result(s->b, s->n, NULL, &init), "%s: NULL options are not BM_OPTIONS_INIT", s->path);
		CHECK(same_result(s->b, s->n, &none, &z), "%s: the zero style is not the Bombus style", s->path);
		CHECK(same_result(s->b, s->n, &none, &n), "%s: the preset's values set by name are not the Bombus style", s->path);
		CHECK(bm_style_id(&none) == bm_style_id(&z) && bm_style_id(&z) == bm_style_id(&n), "%s: three ids for the Bombus style", s->path);
	}
}

/* ---- laws that hold for every text, told from the bytes alone ---- */

/* what each byte of a text is: a small reader of its own, so that it cannot share a mistake with the library's.  C: code
   or a gap, S: the first byte of a quoted name, a string or a comment, I: inside one, O: a -- fmt: off region */
static unsigned char *bytes_of(const char *s, size_t n, unsigned bits)
{
	unsigned char *k = malloc(n + 1);
	if (!k) exit(2);
	memset(k, 'C', n + 1);
	size_t off = SIZE_MAX, line = 0;
	for (size_t i = 0; i < n; ) {
		if (s[i] == '\n') { line = ++i; continue; }
		size_t e = i;
		char close = s[i] == '\'' ? '\'' : s[i] == '"' ? '"' : s[i] == '[' && bits != BM_OPT_PG ? ']' : 0;
		if (close) {
			for (e = i + 1; e < n; e++) if (s[e] == close) { if (e + 1 < n && s[e + 1] == close) e++; else break; }
			e = e < n ? e + 1 : n;
		} else if (i + 1 < n && s[i] == '-' && s[i + 1] == '-') {
			while (e < n && s[e] != '\n') e++;
			if (e > i && s[e - 1] == '\r') e--;
			if (off == SIZE_MAX && e - i >= 11 && !memcmp(s + i, "-- fmt: off", 11)) off = line;
			else if (off != SIZE_MAX && e - i >= 10 && !memcmp(s + i, "-- fmt: on", 10)) { memset(k + off, 'O', e - off); off = SIZE_MAX; i = e; continue; }
		} else if (i + 1 < n && s[i] == '/' && s[i + 1] == '*') {
			int depth = 0;
			for (; e < n; e++) {
				if (e + 1 < n && s[e] == '/' && s[e + 1] == '*') depth++, e++;
				else if (e + 1 < n && s[e] == '*' && s[e + 1] == '/') { e++; if (!--depth) { e++; break; } }
			}
		}
		if (e == i) { i++; continue; }
		k[i] = 'S';
		if (e > i + 1) memset(k + i + 1, 'I', e - i - 1);
		for (size_t j = i; j < e; j++) if (s[j] == '\n') line = j + 1;
		i = e;
	}
	if (off != SIZE_MAX) memset(k + off, 'O', n - off);
	return k;
}
static int is_name_byte(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '@' || c == '#' || c == '$'; }
static char low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

static const char *const bases[] = {
	"", "indent.width=2,comma=leading,align.conditions=indent", "indent.width=8,align.join-conditions=indent,lists.select=vertical,joins.on=join-line,blank-lines.max=3",
	"indent.width=3,case.then=own-line,align.nested-join=11,align.declare=9,comma=leading,align.leading-comma=item,lists.set=vertical,blank-lines.in-blocks=keep",
};

/* with tabs: the same text, the spaces that start a line written as tabs, w columns each, and the rest */
static void tabs_law(const Sample *s, const char *base)
{
	BmStyle sp = style_of(base), tb = sp;
	set(&tb, "indent.style", "tab");
	BmOptions os = options(s->bits, &sp), ot = options(s->bits, &tb);
	unsigned w = sp.indent_width ? sp.indent_width : 4;
	os.tab_width = w;
	size_t n, tn, k = 0, changed = 0;
	char *a = format(s->b, s->n, &os, &n), *t = format(s->b, s->n, &ot, &tn), *want = malloc(n + 1);
	unsigned char *kind = bytes_of(a, n, s->bits);
	if (!want) exit(2);
	for (size_t i = 0; i < n; ) {
		if ((i == 0 || a[i - 1] == '\n') && kind[i] != 'I' && kind[i] != 'O') {
			size_t c = 0;
			while (i + c < n && a[i + c] == ' ') c++;
			for (size_t j = 0; j < c / w; j++) want[k++] = '\t', changed++;
			for (size_t j = 0; j < c % w; j++) want[k++] = ' ';
			i += c;
			if (c) continue;
		}
		want[k++] = a[i++];
	}
	CHECK(changed || !strchr(s->b, '\n') || n < 200, "%s: no line is indented", s->path);
	CHECK(k == tn && !memcmp(want, t, k), "%s in tabs (%s) is not the text in spaces with its indentation in tabs", s->path, base);
	free(want), free(kind);
	bm_free_text(NULL, a), bm_free_text(NULL, t);
}
/* in capitals and in lower case: the same text but for letters, in words that are no names by their form */
static void case_law(const Sample *s, const char *base)
{
	BmStyle lo = style_of(base), up = lo;
	set(&up, "keyword-case", "upper"), set(&up, "function-case", "upper"), set(&up, "type-case", "upper");
	BmOptions ol = options(s->bits, &lo), ou = options(s->bits, &up);
	size_t n, un, words = 0;
	char *a = format(s->b, s->n, &ol, &n), *u = format(s->b, s->n, &ou, &un);
	unsigned char *kind = bytes_of(a, n, s->bits);
	CHECK(n == un, "%s (%s): %zu bytes in lower case, %zu in capitals", s->path, base, n, un);
	for (size_t i = 0; n == un && i < n; ) {
		if (low(a[i]) != low(u[i])) { CHECK(0, "%s (%s): other bytes at %zu: %.30s", s->path, base, i, a + i); break; }
		if (kind[i] != 'C' || !is_name_byte(a[i])) { CHECK(a[i] == u[i], "%s (%s): case changed in a string, a comment or a quoted name at %zu: %.30s", s->path, base, i, a + i); i++; continue; }
		size_t e = i;
		while (e < n && kind[e] == 'C' && is_name_byte(a[e])) e++;
		if (memcmp(a + i, u + i, e - i)) {
			int len = (int)(e - i), whole = 1;
			words++;
			for (size_t j = i; j < e; j++) whole &= !(u[j] >= 'a' && u[j] <= 'z');   /* the whole word */
			CHECK(whole, "%s (%s): %.*s is half in capitals", s->path, base, len, u + i);
			CHECK(!(a[i] == '@' && !(e - i > 2 && a[i + 1] == '@')) && a[i] != '#', "%s (%s): the case of %.*s changed", s->path, base, len, a + i);
			CHECK(!(i && a[i - 1] == '.' && !(i > 1 && a[i - 2] == '.')) && !(e < n && a[e] == '.' && !(e + 1 < n && a[e + 1] == '.')), "%s (%s): the case of a part of a dotted name changed: %.*s", s->path, base, len, a + i);
		}
		i = e;
	}
	CHECK(words, "%s: no word in capitals", s->path);
	free(kind);
	bm_free_text(NULL, a), bm_free_text(NULL, u);
}
/* with CRLF: the text with LF, a CR before each line break that is in no string, name or comment */
static void crlf_law(const Sample *s, const char *base)
{
	BmStyle lf = style_of(base), cr = lf;
	set(&lf, "end-of-line", "lf"), set(&cr, "end-of-line", "crlf");
	BmOptions ol = options(s->bits, &lf), oc = options(s->bits, &cr);
	size_t n, cn, k = 0;
	char *a = format(s->b, s->n, &ol, &n), *c = format(s->b, s->n, &oc, &cn), *want = malloc(2 * n + 1);
	unsigned char *kind = bytes_of(a, n, s->bits);
	if (!want) exit(2);
	for (size_t i = 0; i < n; i++) {
		if (a[i] == '\n' && kind[i] == 'C') want[k++] = '\r';
		want[k++] = a[i];
	}
	CHECK(k == cn && !memcmp(want, c, k), "%s with CRLF (%s) is not the text with LF and a CR before each line break", s->path, base);
	free(want), free(kind);
	bm_free_text(NULL, a), bm_free_text(NULL, c);
}
static int has(const Sample *s, const char *text)
{
	size_t n = strlen(text);
	for (size_t i = 0; i + n <= s->n; i++) if (!memcmp(s->b + i, text, n)) return 1;
	return 0;
}
static size_t kept_statements(const Sample *s)
{
	BmOptions o = options(s->bits, NULL);
	char *out;
	size_t n, nf, kept = 0;
	BmFinding *f;
	if (bm_format(s->b, s->n, &o, &out, &n, &f, &nf)) exit(2);
	for (size_t i = 0; i < nf; i++) kept += f[i].rule < BM_WHITESPACE;
	bm_free_text(NULL, out), bm_free_findings(NULL, f);
	return kept;
}
static void test_laws(void)
{
	for (size_t i = 0; i < nsamples; i++) for (size_t b = 0; b < sizeof bases / sizeof *bases; b++) {
		tabs_law(&samples[i], bases[b]);
		case_law(&samples[i], bases[b]);
		if (!has(&samples[i], "fmt: off") && !kept_statements(&samples[i])) crlf_law(&samples[i], bases[b]);   /* those keep their line breaks */
	}
	/* the lint options never change the text, whatever the layout */
	for (int r = 0; r < 400; r++) {
		const Sample *s = &samples[rnd((uint32_t)nsamples)];
		opts_random(rnd);
		BmStyle plain = opts_style, lint = plain;
		for (size_t i = 0; i < bm_option_count(); i++) {
			BmOptionInfo o;
			char v[16];
			bm_option_info(i, &o);
			if (o.layout || rnd(3) == 0) continue;
			uint32_t k = 0;
			if (o.values) { while (o.values[k]) k++; snprintf(v, sizeof v, "%s", o.values[rnd(k)]); }
			else snprintf(v, sizeof v, "%d", o.min + (int)rnd((uint32_t)(rnd(2) ? 100 : o.max - o.min + 1)));
			set(&lint, o.key, v);
		}
		BmOptions a = options(s->bits, &plain), b = options(s->bits, &lint);
		size_t na, nb;
		char *ta = format(s->b, s->n, &a, &na), *tb = format(s->b, s->n, &b, &nb);
		CHECK(na == nb && !memcmp(ta, tb, na), "%s: a lint option changes the text; the layout: %s", s->path, opts_text);
		bm_free_text(NULL, ta), bm_free_text(NULL, tb);
	}
}

/* the last check of a result: a MixedCase word nobody knows is a name, though the parser reads it where only a keyword
   may stand (waitfor WORD) and the printer would write it in the case of keywords.  The statement is kept or the word
   is; its case never changes */
static void test_verifier(void)
{
	static const struct { unsigned bits; const char *sql; } texts[] = {
		{ 0, "SELECT a\nwaitfor Zork '1'\nselect b\n" },
		{ BM_OPT_DB2, "create procedure p ()\nlanguage sql\nZork\nbegin\nend\n" },
	};
	static const char *const styles[] = { "", "keyword-case=lower,function-case=upper,type-case=upper", "keyword-case=keep" };
	for (size_t i = 0; i < sizeof texts / sizeof *texts; i++) for (size_t k = 0; k < sizeof styles / sizeof *styles; k++) {
		BmStyle s = style_of(styles[k]);
		BmOptions o = options(texts[i].bits, &s);
		size_t n;
		char *out = format(texts[i].sql, strlen(texts[i].sql), &o, &n);
		CHECK(strstr(out, "Zork"), "the case of a name changed (%s):\n%s", styles[k], out);
		bm_free_text(NULL, out);
	}
}

/* ---- the samples: every one is laid out, and together they use every rule ---- */

static void test_samples(void)
{
	static unsigned char used[N_COUNT], slot[D_COUNT];
	CHECK(nsamples >= 10, "%zu samples", nsamples);
	for (size_t i = 0; i < nsamples; i++) {
		const Sample *s = &samples[i];
		BmOptions o = options(s->bits, NULL);
		char *out;
		size_t n, nf, bad = 0;
		BmFinding *f;
		CHECK(bm_format(s->b, s->n, &o, &out, &n, &f, &nf) == BM_OK, "%s: bm_format failed", s->path);
		for (size_t k = 0; k < nf; k++) bad += f[k].rule == BM_FORMAT;
		CHECK(!bad, "%s: %zu statements could not be formatted", s->path, bad);
		if (strcmp(s->name, "tsql_kept.sql")) CHECK(!kept_statements(s), "%s: a statement does not parse", s->path);
		bm_free_findings(NULL, f);
		Bm m;
		Facts facts;
		Rel rel;
		if (bm_open(&m, out, n, &o) || bm_facts(&m, &facts)) exit(2);
		uint8_t *brk = malloc(m.nt + 1);
		if (!brk) exit(2);
		for (size_t t = 0; t < m.nt; t++) brk[t] = t == 0 || memchr(out + m.t[t - 1].e, '\n', m.t[t].s - m.t[t - 1].e) != NULL;
		if (bm_relations(&m, &facts, brk, &rel)) exit(2);
		for (size_t k = 0; k < m.nn; k++) used[m.n[k].kind] = 1;
		for (size_t t = 0; t < m.nt; t++) if (brk[t]) for (int d = 0; d < D_COUNT; d++) slot[d] |= bm_rel_why(&rel, t) == bm_deltas[d].text;
		bm_relations_free(&m, &rel), bm_facts_free(&m, &facts), bm_close(&m);
		free(brk);
		bm_free_text(NULL, out);
	}
	used[N_TRUNCATE] = used[N_USE] = 1;   /* the parser reads both as generic statements */
	for (int k = N_NONE + 1; k < N_COUNT; k++) CHECK(used[k], "no sample has a node of kind %s", bm_node_name(k));
	slot[D_WHERE_ALONE] = slot[D_SET_ALONE] = 1;   /* not in the Bombus style: the cases of clauses.* */
	for (int d = 0; d < D_COUNT; d++) CHECK(slot[d], "no sample has a line placed by: %s", bm_deltas[d].text);
}

/* ---- the styles of tests/matrix.txt lay out the self-test in every dialect ---- */

static void test_matrix(const char *path)
{
	FILE *f = fopen(path, "rb");
	CHECK(f, "cannot read %s", path);
	if (!f) return;
	char line[4096];
	size_t rows = 0;
	while (fgets(line, sizeof line, f)) {
		line[strcspn(line, "\r\n")] = 0;
		char *text = strrchr(line, ' ');
		if (!*line || *line == '#' || !text) continue;
		rows++;
		opts_style = (BmStyle)BM_STYLE_INIT, opts_tab = 0;
		if (opts_set(text + 1)) { CHECK(0, "%s: row %zu is not valid", path, rows); continue; }
		static const unsigned bits[] = { 0, BM_OPT_DB2, BM_OPT_PG };
		for (int d = 0; d < 3; d++) {
			BmOptions o = options(bits[d], &opts_style);
			o.tab_width = opts_tab;
			int r = bm_style_selftest(&o);
			CHECK(r == BM_OK, "bm_style_selftest returned %d for dialect %d, --set %s", r, d, text + 1);
		}
	}
	fclose(f);
	opts_style = (BmStyle)BM_STYLE_INIT, opts_tab = 0;
	CHECK(rows > 10, "%s has %zu rows", path, rows);
}

/* ---- memory ---- */

/* an allocator that fails after `left` allocations and counts the blocks alive */
typedef struct { long left, live, nullfree; } Fail;
static void *fail_realloc(void *ctx, void *p, size_t n)
{
	Fail *f = ctx;
	if (!n) { if (p) { f->live--; free(p); } else f->nullfree++; return NULL; }
	if (f->left-- <= 0) return NULL;
	if (!p) f->live++;
	return realloc(p, n);
}
static int is_preset(const BmStyle *s)
{
	BmStyle none = BM_STYLE_INIT;
	return !memcmp(s, &none, sizeof none);
}
static void test_memory(void)
{
	static const struct { unsigned bits; const char *set, *sql; int pieces; } texts[] = {
		{ 0, "indent.style=tab,keyword-case=upper,comma=leading,lists.select=vertical,joins.on=join-line,final-newline=always", "select a, b from t join u on u.id = t.id where x = 1 and y = 2\ngo\n\n\nupdate t set a = 1,\nb = 2\ngo\nselect 2", 1 },
		{ 0, "end-of-line=crlf,blank-lines.max=3,case.then=own-line,align.conditions=indent", "begin\nselect case when a = 1 then 2\nwhen b = 2 then 3 end from t\nselect from where\nend\n", 0 },
		{ BM_OPT_PG, "indent.width=2,comma=leading,lists.order-by=vertical", "do $$\nbegin\nselect a into b from t order by a, b;\nend $$;\n", 0 },
	};
	for (size_t i = 0; i < sizeof texts / sizeof *texts; i++) {
		BmStyle s = style_of(texts[i].set);
		size_t before = bm_chunked_calls;
		int done = 0;
		if (texts[i].pieces) bm_chunk_min = 0;
		for (long budget = 0; budget < 4000 && !done; budget++) {
			Fail f = { budget, 0, 0 };
			BmOptions o = options(texts[i].bits, &s);
			o.alloc = (BmAlloc){ fail_realloc, &f };
			BmFinding *fs = (BmFinding *)1;
			size_t nf = 7, n = 7;
			char *out = (char *)1;
			int r = bm_format(texts[i].sql, strlen(texts[i].sql), &o, &out, &n, &fs, &nf);
			CHECK(!f.nullfree, "format %zu: the allocator was asked to free NULL (budget %ld)", i, budget);
			if (r) CHECK(r == BM_ENOMEM && !out && !fs && !n && !nf && !f.live, "format %zu: returned %d at budget %ld and left something (%ld blocks)", i, r, budget, f.live);
			else {
				done = f.left > 0;   /* nothing failed: a larger budget is the same */
				bm_free_findings(&o.alloc, fs), bm_free_text(&o.alloc, out);
				CHECK(!f.live, "format %zu: budget %ld leaks %ld blocks", i, budget, f.live);
			}
		}
		CHECK(done, "format %zu: never enough memory", i);
		bm_chunk_min = 262144;
		CHECK(!texts[i].pieces || bm_chunked_calls > before, "format %zu: not formatted in pieces", i);
	}
	const char *a = "SELECT\n\ta\n  , b\nFROM t\nJOIN u ON u.id = t.id\n\tAND u.k = 1\n", *b = "select from\n";
	BmText ex[] = { { a, strlen(a) }, { b, strlen(b) } };
	int done = 0, failed = 0;
	for (long budget = 0; budget < 2000000 && !done; budget += 1 + budget / 40) {   /* the search checks the texts hundreds of times: steps that grow */
		Fail f = { budget, 0, 0 };
		BmOptions o = options(0, NULL);
		o.alloc = (BmAlloc){ fail_realloc, &f };
		BmStyle s = style_of("comma=leading");
		BmShown shown[MAXOPT];
		BmInferStats st = { 7, 7, 7, 7 };
		memset(shown, 0xFF, sizeof shown);
		int r = bm_infer(ex, 2, &o, &s, shown, &st);
		CHECK(!f.live && !f.nullfree, "infer: budget %ld leaks %ld blocks, frees NULL %ld times", budget, f.live, f.nullfree);
		if (r) {
			failed++;
			CHECK(r == BM_ENOMEM && is_preset(&s) && !st.findings && !st.preset_findings && !st.skipped && !st.tokens, "infer: returned %d at budget %ld, and a style or numbers", r, budget);
			for (size_t i = 0; i < bm_option_count(); i++) CHECK(shown[i].how == BM_SHOWN_NO && !shown[i].places, "infer: a failed call shows option %zu", i);
		} else {
			done = 1;
			CHECK(s.comma == BMS_COMMA_LEADING, "infer: enough memory, and no leading commas");
		}
	}
	CHECK(done && failed > 50, "infer: %d budgets failed, and %s", failed, done ? "one was enough" : "none was enough");
}

/* ---- a style from examples ---- */

typedef struct { int calls, stop_at; } Stop;
static int stop_later(void *ctx) { Stop *s = ctx; return ++s->calls >= s->stop_at; }

static size_t index_of(const char *key)
{
	BmOptionInfo o;
	for (size_t i = 0; !bm_option_info(i, &o); i++) if (!strcmp(o.key, key)) return i;
	CHECK(0, "no option %s", key);
	return 0;
}
static void derives(const char *name, const char *want, const BmShown *shown, const BmStyle *got)
{
	char b[512], v[16];
	snprintf(b, sizeof b, "%s", want);
	BmOptions o = options(0, got);
	for (char *kv = strtok(b, ","); kv; kv = strtok(NULL, ",")) {
		char *eq = strchr(kv, '=');
		*eq = 0;
		size_t i = index_of(kv);
		bm_style_get(&o, i, v, sizeof v);
		CHECK(!strcmp(v, eq + 1), "%s: derived %s = %s, not %s", name, kv, v, eq + 1);
		CHECK((shown[i].how == BM_SHOWN_YES || shown[i].how == BM_SHOWN_MIXED) && shown[i].places, "%s: %s has no evidence", name, kv);
	}
}
static void test_infer(void)
{
	static BmShown shown[MAXOPT];
	BmInferStats st;
	BmStyle s;
	size_t n = bm_option_count();
	/* nothing to learn from: the Bombus style, and nothing shown */
	BmText none[] = { { "", 0 }, { "", 0 }, { "\n\n", 2 } };
	for (size_t k = 0; k <= 3; k++) {
		memset(shown, 0xFF, sizeof shown);
		CHECK(bm_infer(none, k, NULL, &s, shown, &st) == BM_OK && !st.findings && !st.tokens && !st.skipped, "infer: %zu empty texts", k);
		BmOptions o = options(0, &s);
		CHECK(bm_style_id(&o) == bm_style_id(NULL), "infer: %zu empty texts do not give the Bombus style", k);
		for (size_t i = 0; i < n; i++) CHECK(shown[i].how == BM_SHOWN_NO && !shown[i].places && !shown[i].against, "infer: %zu empty texts show option %zu", k, i);
	}
	CHECK(bm_infer(NULL, 0, NULL, &s, NULL, NULL) == BM_OK, "infer: no texts, shown or stats");
	/* garbage: any bytes give a valid style */
	for (int r = 0; r < 60; r++) {
		static char b[2][400];
		for (int k = 0; k < 2; k++) for (size_t i = 0; i < sizeof b[k]; i++) b[k][i] = (char)(r % 3 == 0 ? rnd(256) : r % 3 == 1 ? 32 + rnd(96) : (uint32_t)"()',;.@[]*-/\n\t \"= selct"[rnd(23)]);
		BmText t[] = { { b[0], rnd(401) }, { b[1], rnd(401) } };
		static const unsigned bits[] = { 0, BM_OPT_DB2, BM_OPT_PG, BM_OPT_TEMPLATE };
		BmOptions o = options(bits[rnd(4)], NULL);
		CHECK(bm_infer(t, 2, &o, &s, shown, &st) == BM_OK, "infer: garbage %d", r);
		o.style = &s;
		CHECK(bm_options_check(&o, NULL) == BM_OK, "infer: garbage %d gives a style that is not valid", r);
	}
	/* cancelled at any time: the Bombus style */
	const Sample *lead = sample("tsql_ex_lead.sql");
	BmText one = { lead->b, lead->n };
	for (int at = 1; at < 3000; at = at * 3 + 1) {
		Stop stop = { 0, at };
		BmOptions o = options(0, NULL);
		o.cancel = stop_later, o.cancel_ctx = &stop;
		int r = bm_infer(&one, 1, &o, &s, shown, &st);
		if (at < 200) CHECK(r == BM_ECANCELED && is_preset(&s) && !st.findings && !st.tokens, "infer: cancelled at poll %d, returned %d", at, r);
		else CHECK(r == BM_ECANCELED || r == BM_OK, "infer: cancelled at poll %d, returned %d", at, r);
	}
	/* invalid options, and a style in them that is not looked at */
	BmOptions bad = options(0, NULL);
	bad.dialect = 9;
	CHECK(bm_infer(&one, 1, &bad, &s, shown, &st) == BM_EINVAL && is_preset(&s), "infer: a dialect there is not");
	BmStyle odd = BM_STYLE_INIT;
	odd.comma = 77;
	bad = options(0, &odd);
	CHECK(bm_infer(&one, 1, &bad, &s, shown, &st) == BM_OK, "infer: looks at the style of its options");

	/* the examples */
	memset(shown, 0, sizeof shown);
	BmOptions o = options(0, NULL);
	CHECK(bm_infer(&one, 1, &o, &s, shown, &st) == BM_OK, "infer: %s", lead->name);
	derives(lead->name, "comma=leading,joins.on=join-line,align.conditions=indent,align.join-conditions=indent,keyword-case=upper,function-case=upper,indent.width=4", shown, &s);
	CHECK(st.findings < st.preset_findings / 10, "%s: %zu findings left of %zu", lead->name, st.findings, st.preset_findings);
	const Sample *tabs = sample("tsql_ex_tabs.sql"), *pg = sample("pg_ex_two.sql");
	one = (BmText){ tabs->b, tabs->n };
	CHECK(bm_infer(&one, 1, &o, &s, shown, &st) == BM_OK && !st.findings, "%s: %zu findings left", tabs->name, st.findings);
	derives(tabs->name, "indent.style=tab,keyword-case=upper,type-case=upper,align.conditions=indent", shown, &s);
	BmOptions with = options(0, &s);
	CHECK(count_rule(tabs->b, tabs->n, &with, 0) == 0, "%s: findings in the style derived from it", tabs->name);
	size_t on;
	char *out = format(tabs->b, tabs->n, &with, &on);
	CHECK(on == tabs->n && !memcmp(out, tabs->b, on), "%s: its own style changes it", tabs->name);
	bm_free_text(NULL, out);
	one = (BmText){ pg->b, pg->n };
	o = options(BM_OPT_PG, NULL);
	CHECK(bm_infer(&one, 1, &o, &s, shown, &st) == BM_OK, "infer: %s", pg->name);
	derives(pg->name, "indent.width=2,keyword-case=lower", shown, &s);
	/* a text in the Bombus style gives the Bombus style back, but for a stricter form it keeps to */
	const Sample *proc = sample("tsql_procedure.sql");
	o = options(0, NULL);
	out = format(proc->b, proc->n, &o, &on);
	one = (BmText){ out, on };
	CHECK(bm_infer(&one, 1, &o, &s, shown, &st) == BM_OK && !st.findings && !st.preset_findings, "%s in the Bombus style: %zu findings, %zu", proc->name, st.findings, st.preset_findings);
	for (size_t i = 0; i < n; i++) {
		BmOptionInfo info;
		char v[16];
		bm_option_info(i, &info);
		with = options(0, &s);
		bm_style_get(&with, i, v, sizeof v);
		if (shown[i].how != BM_SHOWN_NO && strcmp(info.preset, "keep")) CHECK(!strcmp(v, info.preset), "%s in the Bombus style: derived %s = %s", proc->name, info.key, v);
	}
	bm_free_text(NULL, out);
}

int main(int argc, char **argv)
{
	if (argc < 3) { printf("usage: style MATRIX SAMPLE.sql ..\n"); return 2; }
	for (int i = 2; i < argc; i++) if (!load(argv[i])) return 2;
	test_layout();
	test_lint();
	test_covered();
	test_refused();
	test_sizes();
	test_names();
	test_presets();
	test_laws();
	test_verifier();
	test_samples();
	test_matrix(argv[1]);
	test_memory();
	test_infer();
	if (failures) { printf("style: %d failed\n", failures); return 1; }
	printf("style: %zu options, %zu cases, %zu samples: all tests pass\n", bm_option_count(), sizeof cases / sizeof *cases, nsamples);
	return 0;
}
