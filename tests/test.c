/* Unit tests: the word table, and parser cases (each a regression
   case).  Exit status 0 when all pass. */
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../tools/opts.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define W(w, r, p) #w,
static const char *const words[] = { WORDS };
#undef W

static void test_words(void)
{
	size_t n = sizeof words / sizeof *words;
	for (size_t i = 0; i < n; i++) {
		if (i) CHECK(strcmp(words[i - 1], words[i]) < 0, "word table not sorted at %s, %s", words[i - 1], words[i]);
		CHECK(bm_word(words[i], strlen(words[i])) == (int)i + 1, "bm_word(%s)", words[i]);
		char up[64];
		size_t k = 0;
		for (; words[i][k] && k < sizeof up - 1; k++) up[k] = (char)(words[i][k] >= 'a' && words[i][k] <= 'z' ? words[i][k] - 32 : words[i][k]);
		CHECK(bm_word(up, k) == (int)i + 1, "bm_word(%.*s) ignores case", (int)k, up);
	}
	CHECK(bm_word("selec", 5) == 0 && bm_word("selects", 7) == 0 && bm_word("", 0) == 0, "near misses are no words");
	CHECK(bm_reserved(K_select) && !bm_reserved(K_using) && !bm_reserved(K_precision), "reserved flags");
}

/* parses sql; the statement counts must match */
static void parses(unsigned opts, const char *sql, size_t failed, const char *what)
{
	BmStats st;
	BmFinding *f = NULL;
	size_t nf = 0;
	int r = bm_parse_stats(sql, strlen(sql), OPT(opts), &st, &f, &nf);
	CHECK(r == 0, "%s: parse returned %d", what, r);
	CHECK(st.failed == failed, "%s: %zu failed statements, expected %zu", what, st.failed, failed);
	size_t parse_findings = 0;
	for (size_t i = 0; i < nf; i++) parse_findings += f[i].rule == BM_PARSE || f[i].rule == BM_DEPTH;
	CHECK(parse_findings == st.failed, "%s: %zu parse findings for %zu failed statements", what, parse_findings, st.failed);
	bm_free_findings(NULL, f);
}

static void test_parser(void)
{
	/* BB-020: valid statements that used to be kept as written */
	parses(0, "revert;\n", 0, "revert");
	parses(0, "select * from openrowset(bulk 'f', format = 'CSV') as x", 0, "openrowset(bulk ..)");
	parses(0, ";with xmlnamespaces (default 'urn:x') select 1", 0, "with xmlnamespaces");
	parses(0, ";with xmlnamespaces (default 'urn:x'), c as (select 1 a) select a from c", 0, "with xmlnamespaces and a cte");
	parses(0, "grant\nexecute on p to u", 0, "grant, the privilege on the next line");
	parses(0, "deny\nselect on t to u", 0, "deny, the privilege on the next line");
	parses(0, "grant select,\ninsert on t to u", 0, "grant, a list over two lines");
	/* a SET option ending in ON, no `;`: the next line is its own statement, formatted */
	parses(0, "set nocount on\nselect 1", 0, "set nocount on, no semicolon, a statement on the next line");
	parses(BM_OPT_PG, "create index concurrently\nif not exists ix on t (a)", 0, "create index concurrently, if not exists on the next line");
	parses(BM_OPT_PG, "select 1 from t order by 1 nulls last", 0, "order by .. nulls last");
	parses(BM_OPT_PG, "\\echo hi\nselect 1", 0, "a psql meta-command");
	parses(BM_OPT_DB2, "select a from t optimize for 5 rows", 0, "optimize for n rows");
	parses(BM_OPT_DB2, "select a from t fetch first 5 rows only for read only", 0, "fetch first .. for read only");
	parses(BM_OPT_DB2, "label on table t is 'x'", 0, "label on");
	parses(BM_OPT_TEMPLATE, "select a from t\nwhere a = 1\n[M] order by 1", 0, "a template parameter before a clause");
	parses(BM_OPT_TEMPLATE, "select a from t x [J] where 1 = 1", 0, "a template parameter after an alias");
	parses(BM_OPT_TEMPLATE, "declare @[V1] [TYPE1] = [DEF1];", 0, "a template variable name");
	/* method calls on values */
	parses(0, "select x from @input_set.nodes('/rows/row') t(c)", 0, ".nodes() on a variable");
	parses(0, "select stuff((select ', ' + c from t for xml path(''), type).value('.', 'nvarchar(max)'), 1, 2, '')", 0, ".value() on a subquery");
	parses(0, "set @x.modify('delete /a')", 0, "set @x.method()");
	/* a failed statement does not swallow the END of a block on its line */
	parses(0, "create procedure p as\nbegin\n    if @x = 1 begin bad(1) return end\n    select 1\nend\n", 1, "a bad statement in a one-line block");
	parses(0, "if @x = 1 begin bad(1) begin tran end\nselect 1\n", 1, "begin tran in the failed text opens no block");
	/* merge: USING is no alias */
	parses(0, "merge into target\nusing (select 1 a) as source on target.a = source.a\nwhen not matched then insert (a) values (source.a);", 0, "merge into target using");
	/* predicates */
	parses(0, "select 1 where a is distinct from b and c is not distinct from d", 0, "is [not] distinct from");
	parses(0, "select trim('+' from x), trim(leading 'x' from y), trim(z)", 0, "trim(.. from ..)");
	/* a bracketed subquery as an operand, and bracketed queries */
	parses(0, "select round(((select max(x) from t) / 10) * 10, 0)", 0, "((select ..) / 10)");
	parses(0, "select 1 where ((select 1) = 1)", 0, "((select ..) = 1)");
	parses(0, "(select 1) union (select 2)", 0, "bracketed set operation");
	parses(0, "select * from ((select 1 a) union (select 2)) d", 0, "bracketed set operation as a table");
	parses(0, "select iif((select 1) is null, 0, 1)", 0, "(select ..) is null as an argument");
	/* temporal tables, DROP .. IF EXISTS followed by IF */
	parses(0, "select 1 from col for system_time as of @v d join t on t.a = d.a", 0, "for system_time as of");
	parses(0, "drop table #a\ndrop table if exists #b\nif @x = 0\nbegin\n  set @y = 1\nend", 0, "drop table then if");
	/* a binary constant continued with a backslash */
	parses(0, "select 0x1f8b\\\n0000", 0, "binary constant over two lines");
	parses(0, "select 0x1f8b\\\r\n0000", 0, "binary constant over two CRLF lines");
	/* a reserved word SQL Server takes as a column name */
	parses(0, "select precision, recall from t", 0, "precision as a column");
	/* recovery: the ELSE and END of a CASE do not end the failed statement */
	parses(0, "select @a = case\n    when 1 = 1 then f(\n    else ''\nend\nselect 1", 1, "one failure inside a case");
	/* recovery: a mid-line failure takes the statement before it on the line, but
	   never an ERROR (that looped forever on a template footer) */
	parses(0, "update t set a = 1 where t.type_of table = 0\nselect 1", 1, "a statement ending early fails as a whole");
	parses(BM_OPT_TEMPLATE, "((null), (null))\n) n (a, b)\nselect 1", 3, "failures after a failure end");
	/* unclosed blocks, each failing inside the one before: each is parsed once
	   (a failed statement is not parsed again), not once per enclosing block;
	   600 is past the depth limit, where a failure is kept as well */
	{
		static char sql[600 * 32];
		size_t n = 0;
		for (int block = 0; block < 600; block++) n += (size_t)snprintf(sql + n, sizeof sql - n, "begin\n    select 1 x y;\n");
		BmStats st;
		BmFinding *f = NULL;
		size_t nf = 0;
		int r = bm_parse_stats(sql, n, OPT(0), &st, &f, &nf);
		CHECK(r == 0 && st.failed > 0, "600 unclosed blocks: parse returned %d, %zu failed", r, st.failed);
		bm_free_findings(NULL, f);
	}
	/* NUL bytes: an encoding finding */
	{
		static const char sql[] = "s\0e\0l\0";
		BmStats st;
		BmFinding *f = NULL;
		size_t nf = 0, enc = 0;
		bm_parse_stats(sql, sizeof sql - 1, OPT(0), &st, &f, &nf);
		for (size_t i = 0; i < nf; i++) enc += f[i].rule == BM_ENCODING;
		CHECK(enc == 1, "one encoding finding for NUL bytes, got %zu", enc);
		bm_free_findings(NULL, f);
	}
	/* templates: pieces are statements with BM_OPT_TEMPLATE, errors without */
	static const char *const pieces[] = {
		"join tab t on t.model_id = t1.model_id\nleft join col c on c.tab_id = t.tab_id",
		"where t1.model_id = @model_id\n  and t1.branch_id = @branch_id",
		"and t1.show = 1",
		"union\nselect 1",
		"union all",
		"cross apply (select 1 a) x",
		"if @variant_id = 'new_object'\nbegin\n    select 1",
		"if @a is not null",
		"end",
		"    end\nend",
		"end try\nbegin catch\n    throw;\nend catch",
		"begin try\n    select 1",
		"else\nbegin\n    select 2\nend",
		"order by a, b",
	};
	for (size_t i = 0; i < sizeof pieces / sizeof *pieces; i++) {
		parses(BM_OPT_TEMPLATE, pieces[i], 0, pieces[i]);
		BmStats st;
		bm_parse_stats(pieces[i], strlen(pieces[i]), OPT(0), &st, NULL, NULL);
		CHECK(st.failed > 0, "without BM_OPT_TEMPLATE, a piece fails: %s", pieces[i]);
	}
}

/* the layout findings (lint left out) of sql must be `expect`: "line:rule" items
   joined by spaces, in text order; "" for none */
static void checks(unsigned opts, const char *sql, const char *expect, const char *what)
{
	BmFinding *f = NULL;
	size_t nf = 0;
	BmCheckStats st;
	int r = bm_check(sql, strlen(sql), OPT(opts), &f, &nf, &st);
	CHECK(r == 0, "%s: check returned %d", what, r);
	char got[1024] = "", detail[4096] = "";
	size_t gl = 0, dl = 0;
	for (size_t i = 0; i < nf; i++) {
		if (bm_rule_is_lint(f[i].rule)) continue;
		size_t line = 1;
		for (size_t b = 0; b < f[i].at; b++) line += sql[b] == '\n';
		gl += snprintf(got + gl, gl < sizeof got ? sizeof got - gl : 0, "%s%zu:%s", gl ? " " : "", line, bm_rule_name(f[i].rule));
		dl += snprintf(detail + dl, dl < sizeof detail ? sizeof detail - dl : 0, "\n    %zu: %s", line, f[i].msg);
		if (gl >= sizeof got || dl >= sizeof detail) break;
	}
	CHECK(!strcmp(got, expect), "%s: findings [%s], expected [%s]%s", what, got, expect, detail);
	bm_free_findings(NULL, f);
}

/* a text in GO batches is formatted a group of batches at a time (bm_chunk_min): the same text and findings as in one piece */
static int same_findings(const BmFinding *a, size_t na, const BmFinding *b, size_t nb)
{
	if (na != nb) return 0;
	for (size_t i = 0; i < na; i++)
		if (a[i].at != b[i].at || a[i].rule != b[i].rule || a[i].want != b[i].want || a[i].have != b[i].have || strcmp(a[i].msg, b[i].msg)) return 0;
	return 1;
}
static void chunks_agree(unsigned opts, const char *sql, const char *what)
{
	static const char *const gaps[] = { "\ngo\n", "\n\n\n\ngo\n\n\n\n", "\n-- c\ngo -- d\n-- e\n" };
	size_t len = strlen(sql);
	for (size_t g = 0; g < sizeof gaps / sizeof *gaps; g++) {
		size_t gl = strlen(gaps[g]);
		char *two = malloc(2 * len + gl + 1);
		memcpy(two, sql, len), memcpy(two + len, gaps[g], gl), memcpy(two + len + gl, sql, len);
		two[2 * len + gl] = 0;
		char *wo = NULL, *co = NULL;
		size_t wn = 0, cn = 0, wf = 0, cf = 0;
		BmFinding *wfs = NULL, *cfs = NULL;
		bm_chunk_min = (size_t)-1 / 4;
		int wr = bm_format(two, 2 * len + gl, OPT(opts), &wo, &wn, &wfs, &wf);
		bm_chunk_min = 0;
		int cr = bm_format(two, 2 * len + gl, OPT(opts), &co, &cn, &cfs, &cf);
		bm_chunk_min = 262144;
		CHECK(wr == cr && (wr != 0 || (wn == cn && !memcmp(wo, co, wn) && same_findings(wfs, wf, cfs, cf))), "%s: formatted in pieces (gap %zu) is not what it is in one", what, g);
		bm_free_text(NULL, wo), bm_free_text(NULL, co);
		bm_free_findings(NULL, wfs), bm_free_findings(NULL, cfs);
		free(two);
	}
}

/* sql formats to expect, verified (no BM_FORMAT finding) */
/* BB-038: what holds for every formatted text, judged from outside: the output is formatted again to
   itself, its tokens are the input's (whitespace and case aside), and the checker finds nothing to
   change in it.  Not for a text with a statement kept as written (its findings say so). */
static size_t squeeze(const char *s, size_t n, char *to)
{
	size_t k = 0;
	for (size_t i = 0; i < n; i++) {
		unsigned char c = (unsigned char)s[i];
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
		to[k++] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
	}
	return k;
}
static void invariants(unsigned opts, const char *sql, const char *out, size_t n, const BmFinding *f, size_t nf, const char *what)
{
	for (size_t i = 0; i < nf; i++) if (f[i].rule == BM_PARSE || f[i].rule == BM_DEPTH || f[i].rule == BM_UNCLOSED || f[i].rule == BM_ENCODING || f[i].rule == BM_FORMAT) return;
	size_t len = strlen(sql);
	if (!(opts & BM_OPT_TEMPLATE)) chunks_agree(opts, sql, what);
	/* idempotent */
	char *o2 = NULL;
	size_t n2 = 0, nf2 = 0;
	BmFinding *f2 = NULL;
	if (bm_format(out, n, OPT(opts), &o2, &n2, &f2, &nf2) == 0) CHECK(n2 == n && !memcmp(o2, out, n), "%s: formatting the output again changes it", what);
	bm_free_text(NULL, o2);
	bm_free_findings(NULL, f2);
	/* tokens kept */
	char *a = malloc(len + 1), *b = malloc(n + 1);
	size_t an = squeeze(sql, len, a), bn = squeeze(out, n, b);
	CHECK(an == bn && !memcmp(a, b, an), "%s: the output's tokens are not the input's", what);
	free(a);
	free(b);
	/* checker-clean */
	BmFinding *cf = NULL;
	size_t ncf = 0;
	if (bm_check(out, n, OPTT(opts, 20261204), &cf, &ncf, NULL) == 0)
		for (size_t i = 0; i < ncf; i++) CHECK(bm_rule_is_lint(cf[i].rule), "%s: the checker finds the output not in style: %s", what, cf[i].msg);
	bm_free_findings(NULL, cf);
}

static void formats(unsigned opts, const char *sql, const char *expect, const char *what)
{
	char *out = NULL, exp[8192];
	size_t n = 0, nf = 0;
	BmFinding *f = NULL;
	snprintf(exp, sizeof exp, "%s", expect);   /* expect may be replace()'s buffer, as sql may */
	int r = bm_format(sql, strlen(sql), OPT(opts), &out, &n, &f, &nf);
	CHECK(r == 0, "%s: format returned %d", what, r);
	for (size_t i = 0; i < nf; i++) CHECK(f[i].rule != BM_FORMAT, "%s: not formatted: %s", what, f[i].msg);
	CHECK(n == strlen(exp) && !memcmp(out, exp, n), "%s: formatted\n%.*s\nexpected\n%s", what, (int)n, out, exp);
	invariants(opts, sql, out, n, f, nf, what);
	bm_free_findings(NULL, f);
	bm_free_text(NULL, out);
}

/* text with the first `from` replaced by `to` */
static const char *replace(const char *text, const char *from, const char *to)
{
	static char out[8192];
	const char *p = strstr(text, from);
	if (!p) { failures++; printf("FAIL replace: '%s' not in the base text\n", from); return text; }
	snprintf(out, sizeof out, "%.*s%s%s", (int)(p - text), text, to, p + strlen(from));
	return out;
}

static void test_checker(void)
{
	/* a clean text; every mutation below breaks exactly one rule */
	static const char base[] =
		"declare @a int = 1,\n"
		"        @b int = 2;\n"
		"declare\n"
		"    @c int,\n"
		"    @d int;\n"
		"\n"
		"select\n"
		"    t.a,\n"
		"    t.b,\n"
		"    case\n"
		"        when t.a = 1 then 'one'\n"
		"        when t.a = 2 then 'two'\n"
		"        else 'more'\n"
		"    end as c,\n"
		"    case t.b when 1 then 'x' else 'y' end as d\n"
		"from t\n"
		"join u\n"
		"  on u.a = t.a\n"
		" and u.b = 1\n"
		"where t.a = @a\n"
		"  and exists (\n"
		"    select 1\n"
		"    from v\n"
		"    where v.a = t.a\n"
		"    )\n"
		"order by t.a;\n"
		"\n"
		"if @a = 1\n"
		"begin\n"
		"    update t\n"
		"    set a = 1,\n"
		"        b = 2\n"
		"    where a = 0;\n"
		"end\n"
		"else\n"
		"    exec p\n"
		"        @x = 1,\n"
		"        @y = 2;\n";
	checks(0, base, "", "the base text");
	struct { const char *from, *to, *expect; } mutations[] = {
		{ "    from v\n", "     from v\n", "23:indent" },                              /* shift a line */
		{ "        b = 2\n", "         b = 2\n", "32:indent" },
		{ "    @d int;\n", "        @d int;\n", "5:indent" },                         /* declare alone: +4 */
		{ "        @b int", "         @b int", "2:indent" },
		{ "    )\norder", "      )\norder", "25:indent" },
		{ "    select 1\n    from v\n    where v.a = t.a\n", "      select 1\n      from v\n      where v.a = t.a\n", "22:indent" }, /* and ... (: clause + 4 */
		{ "    t.a,\n    t.b,", "    t.a, t.b,", "8:break" },                      /* join two items */
		{ "select\n    t.a,", "select t.a,", "7:break" },                          /* select not alone */
		{ "    t.a,\n    t.b,", "    t.a\n    , t.b,", "9:break" },                 /* leading comma */
		{ "when t.a = 2 then 'two'", "when t.a = 2\n        then 'two'", "13:break" }, /* then unlike the first */
		{ "case t.b when 1 then 'x' else 'y' end", "case t.b\n        when 1\n        then 'x' else 'y' end", "17:break 17:break 17:break" },
		{ "where t.a = @a", "where\n    t.a = @a", "21:break" },                    /* first condition */
		{ "from t\njoin", "from t join", "16:break 17:indent" },                     /* join on the from line; its on follows the join */
		{ "set a = 1,", "set\n        a = 1,", "32:break" },                      /* set first */
		{ "    exec p\n        @x = 1,", "    exec p @x = 1,", "36:break" },
		{ "where t.a = @a", "where t.a  = @a", "20:space" },                       /* double a gap */
		{ "exists (", "exists(", "21:space" },
		{ "from t\n", "FROM t\n", "16:case" },
		{ "    update t\n", "    update t \n", "30:whitespace" },
		{ "\nif @a", "\n\nif @a", "29:blank" },
		{ "begin\n    update", "begin\n\n    update", "31:blank" },
	};
	for (size_t i = 0; i < sizeof mutations / sizeof *mutations; i++) {
		char what[64];
		snprintf(what, sizeof what, "mutation %zu", i + 1);
		checks(0, replace(base, mutations[i].from, mutations[i].to), mutations[i].expect, what);
		/* the formatter undoes it, except where the mutation is an author's choice */
		char mutated[8192];
		snprintf(mutated, sizeof mutated, "%s", replace(base, mutations[i].from, mutations[i].to));
		if (i == 10) formats(0, mutated, replace(base, mutations[i].from, "case t.b\n        when 1 then 'x'\n        else 'y'\n    end"), what);
		else formats(0, mutated, base, what);
	}
	formats(0, base, base, "the base text");
	formats(0, "insert into t (a, b,\n   c)\nvalues (1, 2, 3)\n", "insert into t\n(\n    a,\n    b,\n    c\n)\nvalues (1, 2, 3)\n", "an insert column list over more lines: ( and ) alone, one column per line");
	formats(0, "if 1 = 1\n    insert into t (a,\n  b) select 1, 2\n", "if 1 = 1\n    insert into t\n    (\n        a,\n        b\n    )\n    select 1, 2\n", "an insert column list over more lines, indented");
	/* ALTER DATABASE .. SET .. ON, no `;`: the next statement is formatted */
	formats(0, "alter database db set auto_close on\nselect A.Foo FROM Tbl A where A.x=1\n", "alter database db set auto_close on\nselect A.Foo from Tbl A where A.x = 1\n", "alter database set on, no semicolon");
	{   /* bug hunt 2026-12-08: a statement ending in a word that dangling() once took for unfinished, no `;` */
		static const char *const ends[] = { "alter database scoped configuration set legacy_cardinality_estimation = on", "alter database current set query_store = on",
		    "alter database Db set auto_update_statistics_async on", "grant select on dbo.Tbl to Bob with grant option", "grant select on dbo.Tbl to Bob",
		    "revoke grant option for select on dbo.Tbl from Bob", "backup database db to disk = 'x' with init", "create view v as select 1 a with check option", NULL };
		for (int i = 0; ends[i]; i++) {
			char sql[256], exp[256];
			snprintf(sql, sizeof sql, "%s\nselect A.x FROM Tbl A where A.x=1\n", ends[i]);
			snprintf(exp, sizeof exp, "%s\nselect A.x from Tbl A where A.x = 1\n", ends[i]);
			formats(0, sql, exp, ends[i]);
		}
	}
	formats(BM_OPT_PG, "\\set ON_ERROR_STOP on\n\\c MyDb\n\\pset null 'NULL'\nselect Abc,B from Tbl;\n", "\\set ON_ERROR_STOP on\n\\c MyDb\n\\pset null 'NULL'\nselect Abc, B from Tbl;\n", "a psql meta-command line keeps its case");
	formats(0, "create procedure dbo.MyProc @A int, MyB int as select 1\n", "create procedure dbo.MyProc @A int, MyB int as select 1\n", "a name in a routine header is no option: kept as written");
	formats(0, "create procedure <Procedure_Name, sysname, ProcedureName> as select 1\n", "create procedure <Procedure_Name, sysname, ProcedureName> as select 1\n", "an SSMS template header: kept as written");
	formats(0, "create procedure dbo.P with execute as owner, recompile as select Abc,B from Tbl\n", "create procedure dbo.P with execute as owner, recompile as select Abc, B from Tbl\n", "with execute as owner in a header");
	formats(0, "set MyCol = 2\nselect Abc,B from Tbl\n", "set MyCol = 2\nselect Abc, B from Tbl\n", "set Name = x: kept as written");
	/* the verifier: a MixedCase word the style does not know is a name, whatever role the parser gave it */
	formats(0, "SET NOCOUNT ON MyThing\nset language Us_English\n", "set nocount on MyThing\nset language Us_English\n", "a MixedCase word in a set option keeps its case");
	formats(BM_OPT_PG, "SET statement_timeout = 0;\nset search_path = foo, Bar;\nset TimeZone = 'UTC';\nselect Abc,B from Tbl;\n", "set statement_timeout = 0;\nset search_path = foo, Bar;\nset TimeZone = 'UTC';\nselect Abc, B from Tbl;\n", "PostgreSQL set name = value parses");
	formats(BM_OPT_PG, "SET TRANSACTION ISOLATION LEVEL SERIALIZABLE;\nSET SESSION CHARACTERISTICS AS TRANSACTION READ ONLY;\nSET search_path TO Foo, BAR;\n", "set transaction isolation level serializable;\nset session characteristics as transaction read only;\nset search_path to Foo, BAR;\n", "PostgreSQL set: option words recased whole, names as typed");
	formats(BM_OPT_DB2, "SET TRANSACTION ISOLATION LEVEL SERIALIZABLE;\nSET CURRENT SCHEMA = MyLib;\n", "set transaction isolation level serializable;\nset current schema = MyLib;\n", "Db2 set: option words recased whole, names as typed");
	formats(BM_OPT_DB2, "set schema MyLib\nset path = MyLib, QSYS2\n", "set schema MyLib\nset path = MyLib, QSYS2\n", "Db2 set schema/path: names as typed");
	/* a SET option ending in ON, no `;`: the next statement is formatted, not swallowed */
	formats(0, "set nocount on\nselect A.Foo, B.Bar FROM Tbl A where A.x=1\n", "set nocount on\nselect A.Foo, B.Bar from Tbl A where A.x = 1\n", "set nocount on, no semicolon, the next statement is formatted");
	/* review regressions (2026-12-04) */
	formats(0, "create table dbo.T (Id int, constraint FK_T foreign key (Id) references dbo.Parent (Id) on delete set NULL, Name varchar(10))\n",
	        "create table dbo.T (Id int, constraint FK_T foreign key (Id) references dbo.Parent(Id) on delete set null, Name varchar(10))\n",
	        "DDL: a name after set keeps its case");
	formats(0, "SET IDENTITY_INSERT dbo.MyTable ON\nSET NOCOUNT ON\n", "set identity_insert dbo.MyTable on\nset nocount on\n", "set options: the table keeps its case");
	formats(0, "ALTER TABLE dbo.Foo SET (SYSTEM_VERSIONING = ON (HISTORY_TABLE = dbo.FooHistory))\n",
	        "alter table dbo.Foo set (SYSTEM_VERSIONING = on (HISTORY_TABLE = dbo.FooHistory))\n", "DDL options keep their case");
	formats(0, "select a\nfrom t\nwhere x = 1 and\n      y = 2 and\n   z = 3\n", "select a\nfrom t\nwhere x = 1\n  and y = 2\n  and z = 3\n", "a trailing and moves to the next line");
	formats(0, "select a\nfrom t\nwhere x = 1 and\n    (y = 2 or z = 3)\n", "select a\nfrom t\nwhere x = 1\n  and (y = 2 or z = 3)\n", "a trailing and before brackets");
	formats(0, "select a\nfrom t\nwhere x = 1\n   and y = dbo.f(\n   a,\n   b\n)\n",
	        "select a\nfrom t\nwhere x = 1\n  and y = dbo.f(\n      a,\n      b\n  )\n", "a call's ( ending its line: the arguments at the line + 4, ) under the line");
	formats(0, "select replace(\n  dbo.f(\n  a, b\n  ),\n  'x', 'y'\n  ) as c\nfrom t\n",
	        "select replace(\n    dbo.f(\n        a, b\n    ),\n    'x', 'y'\n) as c\nfrom t\n", "nested calls ending their lines");
	formats(0, "select a\nfrom t\n      ; -- note\nselect b\n", "select a\nfrom t; -- note\nselect b\n", "a ; before a comment is not glued");
	formats(0, "select - -1\n", "select - -1\n", "- -1 is not a comment");
	formats(0, "if @x = 1\tset nocount on\n", "if @x = 1 set nocount on\n", "the gap before a generic statement");
	formats(0, "select a\nfrom t\nwhere x\n/* l1\n l2 */\n= 1\n", "select a\nfrom t\nwhere x\n/* l1\n l2 */\n= 1\n", "a multi-line comment keeps its break");
	/* forms the author may choose */
	checks(0, "select a\nfrom t\nwhere exists (\n    select 1\n    from v\n)\n", "", "eol paren: ) under the line");
	checks(0, "select a\nfrom t\nwhere a = 1\n  and exists (\n    select 1\n    from v\n    )\n", "", "and ... (: ) under the query");
	checks(0, "select a\nfrom t\nwhere a = 1\n  and exists (\n    select 1\n    from v\n  )\n", "7:indent", "and ... (: ) under the and");
	checks(0, "if @a = 1\nbegin\n    select 1\n-- done\nend\n", "", "a comment before end, like the end");
	checks(0, "if @a = 1\nbegin\n    select 1\n    -- done\nend\n", "4:indent", "a comment before end, like the body");
	checks(0, "select case @a\n           when 0 -- zero\n           then 1\n       end\n", "", "then after a line comment");
	checks(0, "select a\nfrom t\nunion all select 1\n", "3:break", "union all select over more lines");
	checks(0, "select a from t union all select 1\n", "", "union on one line");
	/* tokens that span lines: line breaks inside a string count */
	checks(0, "select\n    'a\nb',\n    x\nfrom t\n", "", "a multi-line string item");
	checks(0, "select\n    'a\nb', x\nfrom t\n", "3:break", "an item after a multi-line string");
	checks(0, "select 'a\nb' from t\n", "2:break", "a select spanning lines through a string");
	/* order by: the span of its own query, not of the statement */
	checks(0, "with x as (\n    select 1 as a\n)\nselect a from x order by a\n", "", "order by after a cte, on its query's line");
	checks(0, "insert into t (a)\nselect a from s order by a\n", "", "order by of an insert's query, on its line");
	checks(0, "select a\nfrom s order by a\n", "2:break", "order by of a query over more lines");
	/* line breaks the style does not call for (wraps stay the author's choice) */
	checks(0, "select a\nfrom\nt\n", "3:break", "from, then its table on the next line");
	checks(0, "delete\nfrom t\nwhere a = 1\n", "2:break", "delete, then from on the next line");
	checks(0, "select a\nfrom t\nwhere a\n= 1\n", "4:break", "a break before a comparison");
	checks(0, "select\n    x\n    as c\nfrom t\n", "3:break", "as alone before its alias");
	checks(0, "select\n    s.\n    a\nfrom s\n", "3:break", "a dotted name split");
	checks(0, "select 1\n;\n", "2:break", "a ; alone");
	checks(0, "select\n    x\n    , y\nfrom t\n", "3:break", "a leading comma");
	checks(0, ";with x as (select 1 a)\nselect a from x\n", "", ";with");
	checks(0, "begin try\n    select 1\nend try\nbegin catch\n    ; -- rethrow\n    throw;\nend catch\n", "", "a ; before throw");
	checks(0, "set @x =\n    concat('a', 'b')\n", "", "a wrap after an assignment");
	checks(0, "select\n    'a' +\n    'b' as c,\n    f(1,\n      2) as d\nfrom t\n", "", "wraps at an operator and a comma");
	checks(0, "select\n    sum(a)\n    over (partition by b\n          order by c) as s\nfrom t\n", "3:break", "over on its own line");
	checks(0, "create procedure p\n(\n   @a int\n)\nas\nbegin\n    return\n        1\nend\n", "", "a procedure header; a value after return");
	/* template parameter lines keep their boundaries */
	checks(BM_OPT_TEMPLATE, "select a\nfrom t\nwhere\n[COND]\n", "", "where before a parameter line");
	checks(BM_OPT_TEMPLATE, "select a\nfrom t [JOIN]\nwhere a = 1\n", "", "a parameter after a clause");
	checks(BM_OPT_TEMPLATE, "select\n    t.a, [COL]\nfrom t\n", "", "a list item on a parameter line");
}

/* per-statement fallback, through the test hook: a failure at the token
   fail_me while it is formatted (sticky: also while it is kept as written) */
static int sticky;
static size_t fail_at_marker(void *ctx, const Bm *v)
{
	(void)ctx;
	for (size_t t = 0; t < v->nt; t++)
		if (v->t[t].e - v->t[t].s == 7 && !memcmp(v->src + v->t[t].s, "fail_me", 7) && (sticky || !v->keep || !v->keep[t])) return t;
	return SIZE_MAX;
}
static void falls_back(const char *sql, const char *expect, size_t kept, const char *what)
{
	char *out = NULL;
	size_t n = 0, nf = 0, nformat = 0, at = 0;
	BmFinding *f = NULL;
	BmTest test = { fail_at_marker, NULL, 0, 0, { 0 }, { 0 } };
	int r = bm_format_test(sql, strlen(sql), OPT(0), &out, &n, &f, &nf, &test);
	CHECK(r == 0, "%s: format returned %d", what, r);
	for (size_t i = 0; i < nf; i++) if (f[i].rule == BM_FORMAT) nformat++, at = f[i].at;
	CHECK(nformat == 1, "%s: %zu format findings", what, nformat);
	CHECK(n == strlen(expect) && !memcmp(out, expect, n), "%s: formatted\n%.*s\nexpected\n%s", what, (int)n, out, expect);
	CHECK(at == kept, "%s: the format finding at %zu, expected %zu", what, at, kept);
	bm_free_findings(NULL, f);
	bm_free_text(NULL, out);
}
static void test_fallback(void)
{
	const char *in = "SELECT a\nFROM t\nif @x = 1\nbegin\n  SELECT fail_me  FROM  t\n    SELECT b FROM t\nend\n";
	const char *kept = "select a\nfrom t\nif @x = 1\nbegin\n    SELECT fail_me  FROM  t\n    select b from t\nend\n";
	falls_back(in, kept, (size_t)(strstr(kept, "SELECT fail_me") - kept), "a failing statement is kept as written, moved as a whole");
	sticky = 1;
	falls_back(in, in, (size_t)(strstr(in, "fail_me") - in), "a failure inside every statement keeps the text");
	sticky = 0;
	formats(0, "begin\nselect  1;\nraiseerror('x', 16,\n  1)\n      select  2\nend\n",
	        "begin\n    select 1;\n    raiseerror('x', 16,\n      1)\n    select 2\nend\n", "an unparsed statement moves as a whole, the next is placed");
	formats(0, "begin\nif @a = 1 begin raiseerror('x',\n  16) end\nend\n",
	        "begin\n    if @a = 1 begin raiseerror('x',\n      16) end\nend\n", "a kept range starting mid-line moves with its line");
	formats(0, "select 1;\n        raiseerror('x',\n  16)\n", "select 1;\nraiseerror('x',\n16)\n", "no line moves before column 0");
	{
		/* kept statements that do not settle keep the whole text after verify() passed, which had freed the
		   input's tokens: the checker then read them through NULL (found by fuzzing) */
		const char *sqls[] = { "select \x99\r\n \xb8 end  \n where  \n go ", "select \xc3\xa9\r\n \xc3\xa9 end  \n where  \n go " };
		for (size_t k = 0; k < 2; k++) {
			const char *sql = sqls[k];
			char *out = NULL;
			size_t n = 0, nf = 0, nformat = 0;
			BmFinding *f = NULL;
			CHECK(bm_format(sql, strlen(sql), NULL, &out, &n, &f, &nf) == 0, "kept statements that do not settle: format failed");
			for (size_t i = 0; i < nf; i++) nformat += f[i].rule == BM_FORMAT;
			CHECK(nformat >= 1 && n == strlen(sql) && !memcmp(out, sql, n), "kept statements that do not settle: the text is not kept as written");
			bm_free_findings(NULL, f);
			bm_free_text(NULL, out);
		}
	}
}

/* the edit for the tokens starting in [a, z) of sql: sql with it applied */
static void edits(const char *sql, size_t a, size_t z, const char *expect, const char *what)
{
	size_t len = strlen(sql), n, nf, oa, oz;
	char *out, got[512];
	BmFinding *f;
	CHECK(bm_format(sql, len, OPT(0), &out, &n, &f, &nf) == 0, "%s: format", what);
	bm_free_findings(NULL, f);
	CHECK(bm_edit(sql, len, out, n, OPT(0), &a, &z, &oa, &oz) == 0, "%s: edit", what);
	snprintf(got, sizeof got, "%.*s%.*s%s", (int)a, sql, (int)(oz - oa), out + oa, sql + z);
	CHECK(!strcmp(got, expect), "%s: got\n%s\nexpected\n%s", what, got, expect);
	bm_free_text(NULL, out);
}

static void spans(const char *sql, const char *expect, const char *what)
{
	size_t (*s)[2], n;
	char got[512] = "";
	CHECK(bm_statements(sql, strlen(sql), OPT(0), &s, &n) == 0, "%s: statements", what);
	for (size_t i = 0; i < n; i++)
		snprintf(got + strlen(got), sizeof got - strlen(got), "%s%.*s", i ? "|" : "", (int)(s[i][1] - s[i][0]), sql + s[i][0]);
	CHECK(!strcmp(got, expect), "%s: got [%s], expected [%s]", what, got, expect);
	bm_free_spans(NULL, s);
}

static void test_editor(void)
{
	const char *two = "SELECT a  FROM t\nSELECT  b FROM u\n";
	edits(two, 0, strlen(two), "select a from t\nselect b from u\n", "all of it");
	edits(two, 17, 18, "SELECT a  FROM t\nselect  b FROM u\n", "one token: its word");
	edits(two, 17, strlen(two), "SELECT a  FROM t\nselect b from u\n", "the second statement");
	edits(two, 0, 16, "select a from t\nSELECT  b FROM u\n", "the first statement");
	edits(two, 5, 7, "SELECT a  FROM t\nSELECT  b FROM u\n", "no token starts in the range");
	edits("select 1  ", 0, 10, "select 1", "the tail with the range at the end");
	edits("select 1  ", 0, 8, "select 1  ", "no tail before the end");
	spans("if @a = 1\nbegin\n    select 1\n    update t set a = 1\nend\nelse\n    print 'x'\ndeclare c cursor for select 1 from t\n",
	      "select 1|update t set a = 1|print 'x'|declare c cursor for select 1 from t", "leaves of the compound statements, a cursor whole");
	spans("", "", "no statements");
}

/* Db2 for i (BM_OPT_DB2): the T-SQL style read in SQL PL */
static void test_dialects(void)
{
	const char *messy =
		"CREATE PROCEDURE p (IN a INT)\n"
		"LANGUAGE SQL SPECIFIC p1\n"
		"BEGIN\n"
		"DECLARE x INT DEFAULT 0;\n"
		"DECLARE CONTINUE HANDLER FOR SQLEXCEPTION\n"
		"BEGIN\n"
		"SET x = -1;\n"
		"END;\n"
		"IF a = 1\n"
		"   AND x = 0 THEN\n"
		"SET x = 1;\n"
		"ELSEIF a = 2 THEN\n"
		"SET x = 2;\n"
		"ELSE\n"
		"SET x = 3;\n"
		"END IF;\n"
		"FOR r AS c1 CURSOR FOR SELECT a FROM t DO\n"
		"CALL q(r.a);\n"
		"END FOR;\n"
		"l1: LOOP\n"
		"LEAVE l1;\n"
		"END LOOP l1;\n"
		"REPEAT\n"
		"SET x = x + 1;\n"
		"UNTIL x > 10\n"
		"END REPEAT;\n"
		"SELECT a INTO x FROM t FETCH FIRST 1 ROW ONLY WITH UR;\n"
		"END\n";
	const char *tidy =
		"create procedure p (in a int)\n"
		"language sql\n"
		"specific p1\n"
		"begin\n"
		"    declare x int default 0;\n"
		"    declare continue handler for sqlexception\n"
		"    begin\n"
		"        set x = -1;\n"
		"    end;\n"
		"    if a = 1\n"
		"    and x = 0\n"
		"    then\n"
		"        set x = 1;\n"
		"    elseif a = 2 then\n"
		"        set x = 2;\n"
		"    else\n"
		"        set x = 3;\n"
		"    end if;\n"
		"    for r as c1 cursor for select a from t do\n"
		"        call q(r.a);\n"
		"    end for;\n"
		"    l1: loop\n"
		"        leave l1;\n"
		"    end loop l1;\n"
		"    repeat\n"
		"        set x = x + 1;\n"
		"    until x > 10\n"
		"    end repeat;\n"
		"    select a into x from t fetch first 1 row only with ur;\n"
		"end\n";
	formats(BM_OPT_DB2, messy, tidy, "a Db2 procedure");
	formats(BM_OPT_DB2, tidy, tidy, "a Db2 procedure in style");
	static const char *const db2[] = {
		"while x < 10 do\n    set x = x + 1;\nend while;\n",
		"for v as select a from t do\n    call q(v.a);\nend for;\n",
		"signal sqlstate '75001' set message_text = 'no';\n",
		"declare c1 cursor with hold for select a from t;\n",
		"set (a, b) = (select a, b from t);\n",
		"select a from final table (insert into t (a) values (1));\n",
		"select a from t where d > current date - 3 days;\n",
		"select a concat b, x'00' from t;\n",
		"begin not atomic\n    iterate l1;\nend;\n",
		"get diagnostics x = row_count;\n",
	};
	for (size_t i = 0; i < sizeof db2 / sizeof *db2; i++) parses(BM_OPT_DB2, db2[i], 0, db2[i]);
	parses(BM_OPT_DB2,
		"begin\n"
		"  if x = = 1 then\n"
		"    set y = 1;\n"
		"    set z = 2;\n"
		"  else\n"
		"    set y = 3;\n"
		"  end if;\n"
		"  set w = 4;\n"
		"end\n",
		1, "a bad if condition: the if alone fails, its block stays");
	parses(BM_OPT_DB2,
		"l1: begin\n"
		"  declare c cursor for select a from t;\n"
		"  set y = 1;\n"
		"end l1;\n",
		0, "a labelled begin .. end label");
	parses(BM_OPT_DB2,
		"begin\n"
		"  case v\n"
		"    when 1 then set a = 1;\n"
		"    else set a = 2;\n"
		"  end case;\n"
		"  set b = 1;\n"
		"end\n",
		0, "a simple case statement");
	parses(BM_OPT_DB2,
		"begin\n"
		"  set v = 1;\n"
		"  case\n"
		"    when v = 1 then set a = 1;\n"
		"    else set a = 2;\n"
		"  end case;\n"
		"  set b = 1;\n"
		"end;\n",
		0, "a searched case statement");
	parses(BM_OPT_DB2,
		"create procedure lib.p (in a int)\n"
		"language rpgle\n"
		"external name 'LIB/PGM'\n"
		"parameter style general;\n"
		"create procedure lib.q ()\n"
		"language sql\n"
		"begin\n"
		"  set x = 1;\n"
		"end;\n",
		0, "an external procedure ends at its ;");
	parses(BM_OPT_DB2,
		"create trigger lib.trg after insert on lib.t\n"
		"referencing new as n\n"
		"for each row mode db2sql\n"
		"insert into lib.LOG_T values (n.a);\n",
		0, "a trigger whose body is one statement");
	parses(BM_OPT_DB2,
		"begin\n"
		"  set x = coalesce(a,, b);\n"
		"  set y = upper(a b);\n"
		"  call p(a => 1);\n"
		"end\n",
		2, "typos in arguments fail; name => value does not");
	parses(BM_OPT_DB2,
		"begin\n"
		"    set x = 1;\n"
		"    end if;\n"
		"    set y = 2;\n"
		"end\n",
		1, "an end if with no if open: an error of its own");
	formats(BM_OPT_DB2,
		"BEGIN\n"
		"CASE\n"
		"WHEN v = 1 THEN\n"
		"SET a = 1;\n"
		"WHEN v = 2 THEN SET a = 2;\n"
		"ELSE\n"
		"SET a = 3;\n"
		"END CASE;\n"
		"l1: BEGIN\n"
		"SET b = 1;\n"
		"END l1;\n"
		"REPEAT SET i = i + 1; UNTIL i > 5 END REPEAT;\n"
		"END\n",
		"begin\n"
		"    case\n"
		"        when v = 1 then\n"
		"            set a = 1;\n"
		"        when v = 2 then set a = 2;\n"
		"        else\n"
		"            set a = 3;\n"
		"    end case;\n"
		"    l1: begin\n"
		"        set b = 1;\n"
		"    end l1;\n"
		"    repeat set i = i + 1; until i > 5 end repeat;\n"
		"end\n",
		"case: when and else at the case + 4; a labelled begin; a repeat on one line");
	/* in T-SQL the Db2 control words are names */
	parses(0, "select loop, repeat, until, leave from t\n", 0, "Db2 words as T-SQL names");
	checks(BM_OPT_DB2, "if a = 1\nand b = 2 then\n    set x = 1;\nend if;\n", "2:break", "then after a condition over more lines");
}

/* the kinds of sql's tokens, one letter each: w word, s string, q quoted name,
   p template parameter, < a dollar quote that opens a body, > one that closes it, . other */
static const char *token_kinds(unsigned opts, const char *sql)
{
	static char out[256];
	Bm m;
	size_t n = 0;
	bm_open(&m, sql, strlen(sql), OPT(opts));
	for (size_t i = 0; i < m.nt && n + 1 < sizeof out; i++) {
		int k = m.t[i].kind;
		out[n++] = k == T_WORD ? 'w' : k == T_STRING ? 's' : k == T_QNAME ? 'q' : k == T_PARAM ? 'p' : k == T_DOLLAR ? (m.t[i].kw == 1 ? '<' : '>') : '.';
	}
	out[n] = 0;
	bm_close(&m);
	return out;
}

/* PostgreSQL (BM_OPT_PG): the T-SQL style read in PL/pgSQL */
static void test_postgresql(void)
{
	/* a body after AS or DO is code; a body in another language, or one a token
	   would cross, is a string */
	static const struct { const char *sql; unsigned opts; const char *kinds; } lexed[] = {
		{ "do $$ begin null; end; $$;", 0, "w<ww.w.>." },
		{ "create function f() returns int as $f$ select 1 $f$ language sql;", 0, "www..www<w.>ww." },
		{ "create function f() returns int as $f$ return 1 $f$ language plpython3u;", 0, "www..wwwsww." },
		{ "select $a$it's$a$, $$x$$;", 0, "ws.s." },
		{ "do $$ select 'x$$' $$;", 0, "ws." },   /* the quote would cross the closing $$: a string, then an unclosed one */
		{ "do $$ select 1 -- $$\n;", 0, "w<w..>." },   /* a comment ends at the closing $$ */
		{ "select a[1], [X] from t;", 0, "ww.....w.ww." },
		{ "select a[1], [X] from t;", BM_OPT_TEMPLATE, "ww....pww." },
		{ "create function f() returns int as $$\nbegin\n", BM_OPT_TEMPLATE, "www..www<w" },
		{ "return 1;\nend;\n$$ language plpgsql;", BM_OPT_TEMPLATE, "w..w.>ww." },
		/* a template: a tag where no body starts or ends is an unclosed string, not code */
		{ "v := $q$\nselect MyCol\n", BM_OPT_TEMPLATE, "w.." },   /* an unclosed string: an error token */
		{ "execute $q$ select a", BM_OPT_TEMPLATE, "w." },
		/* a template that ends one body and opens the next */
		{ "end;\n$$ language plpgsql;\ncreate function g() returns int as $$\nbegin\n", BM_OPT_TEMPLATE, "w.>ww.www..www<w" },
		/* a parameter named language is no LANGUAGE clause */
		{ "create function f(language text) returns int as $$ begin return 1; end; $$ language plpgsql;", 0, "www.ww.www<ww..w.>ww." },
		{ "do $$ begin /* $$ */ end; $$;", 0, "ws.w.." },   /* as PostgreSQL: the string ends at the first $$ */
		{ "select E'\\'', x=-1, a@-b;", 0, "ws.w....w.w." },
	};
	for (size_t i = 0; i < sizeof lexed / sizeof *lexed; i++) {
		const char *got = token_kinds(BM_OPT_PG | lexed[i].opts, lexed[i].sql);
		CHECK(!strcmp(got, lexed[i].kinds), "%s: tokens [%s], expected [%s]", lexed[i].sql, got, lexed[i].kinds);
	}
	/* T-SQL and Db2: [x] is a quoted name */
	CHECK(!strcmp(token_kinds(0, "select [x] from t"), "wqww"), "T-SQL [x]: %s", token_kinds(0, "select [x] from t"));
	CHECK(!strcmp(token_kinds(BM_OPT_DB2, "select [x] from t"), "wqww"), "Db2 [x]: %s", token_kinds(BM_OPT_DB2, "select [x] from t"));
	const char *messy =
		"CREATE OR REPLACE FUNCTION f(a INT, b TEXT DEFAULT 'x')\n"
		"RETURNS INT LANGUAGE plpgsql\n"
		"AS $$\n"
		"DECLARE\n"
		"x INT := 0;\n"
		"r RECORD;\n"
		"c t.col % TYPE;\n"
		"BEGIN\n"
		"<< outer >>\n"
		"FOR r IN SELECT id FROM t WHERE id > a LOOP\n"
		"x := x + r.id;\n"
		"EXIT outer WHEN x > 100;\n"
		"END LOOP outer;\n"
		"IF a = 1 THEN\n"
		"x := 1;\n"
		"ELSIF a = 2 THEN\n"
		"x := 2;\n"
		"ELSE\n"
		"x := 3;\n"
		"END IF;\n"
		"FOR i IN 1 .. 10 LOOP\n"
		"x := x + b [i];\n"
		"END LOOP;\n"
		"RAISE NOTICE 'x is %', x::TEXT;\n"
		"RETURN x;\n"
		"EXCEPTION\n"
		"WHEN unique_violation THEN\n"
		"RETURN -1;\n"
		"WHEN OTHERS THEN\n"
		"RAISE;\n"
		"END;\n"
		"$$;\n";
	const char *tidy =
		"create or replace function f(a int, b text default 'x')\n"
		"returns int\n"
		"language plpgsql\n"
		"as $$\n"
		"declare\n"
		"    x int := 0;\n"
		"    r record;\n"
		"    c t.col%type;\n"
		"begin\n"
		"    <<outer>>\n"
		"    for r in select id from t where id > a loop\n"
		"        x := x + r.id;\n"
		"        exit outer when x > 100;\n"
		"    end loop outer;\n"
		"    if a = 1 then\n"
		"        x := 1;\n"
		"    elsif a = 2 then\n"
		"        x := 2;\n"
		"    else\n"
		"        x := 3;\n"
		"    end if;\n"
		"    for i in 1..10 loop\n"
		"        x := x + b[i];\n"
		"    end loop;\n"
		"    raise notice 'x is %', x::text;\n"
		"    return x;\n"
		"exception\n"
		"    when unique_violation then\n"
		"        return -1;\n"
		"    when others then\n"
		"        raise;\n"
		"end;\n"
		"$$;\n";
	formats(BM_OPT_PG, messy, tidy, "a PL/pgSQL function");
	formats(BM_OPT_PG, tidy, tidy, "a PL/pgSQL function in style");
	formats(BM_OPT_PG,
		"DO $$\n"
		"BEGIN\n"
		"INSERT INTO t (a, b) VALUES (1, 2) ON CONFLICT (a) DO UPDATE SET b = excluded.b RETURNING a INTO x;\n"
		"SELECT a[1:2], cast(b AS CHARACTER VARYING(10)) FROM t ORDER BY a LIMIT 10 OFFSET 5 FOR UPDATE;\n"
		"FOREACH c IN ARRAY ARRAY[1, 2] LOOP\n"
		"PERFORM g(c);\n"
		"END LOOP;\n"
		"END;\n"
		"$$;\n",
		"do $$\n"
		"begin\n"
		"    insert into t (a, b) values (1, 2) on conflict (a) do update set b = excluded.b returning a into x;\n"
		"    select a[1:2], cast(b as character varying(10)) from t order by a limit 10 offset 5 for update;\n"
		"    foreach c in array array[1, 2] loop\n"
		"        perform g(c);\n"
		"    end loop;\n"
		"end;\n"
		"$$;\n",
		"a do block: upsert, slices, casts, foreach");
	/* a body on one line stays on it; one over more lines ends with $$ on a line */
	formats(BM_OPT_PG,
		"create function g() returns text as $f$ select 'a' $f$ language sql;\n"
		"create function h() returns int as 'return 1' language plpython3u;\n"
		"create function k() returns int as $$ begin\nreturn 1; end; $$ language plpgsql;\n",
		"create function g()\nreturns text as $f$ select 'a' $f$ language sql;\n"
		"create function h()\nreturns int as 'return 1' language plpython3u;\n"
		"create function k()\nreturns int as $$ begin\n    return 1; end;\n$$ language plpgsql;\n",
		"routine bodies on one line and over more");
	/* templates: a body opened in one template and closed in another */
	formats(BM_OPT_PG | BM_OPT_TEMPLATE, "CREATE FUNCTION f() RETURNS INT AS $$\nBEGIN\n",
		"create function f()\nreturns int as $$\nbegin\n", "a template that opens a body");
	formats(BM_OPT_PG | BM_OPT_TEMPLATE, "RETURN [X];\nEND;\n$$ LANGUAGE plpgsql;\n",
		"return [X];\nend;\n$$ language plpgsql;\n", "a template that closes a body");
	formats(BM_OPT_PG | BM_OPT_TEMPLATE, "EXCEPTION\nWHEN OTHERS THEN\nRETURN 0;\n",
		"exception\n    when others then\n        return 0;\n", "a template with the exception part of a block");
	static const char *const pg[] = {
		"begin;\nselect 1;\ncommit;\n",
		"select a::numeric(10, 2), b::text[] from t;\n",
		"select interval '1 day', date '2024-01-31' from t;\n",
		"select a from unnest(b) with ordinality as u (a, n);\n",
		"do $$\nbegin\n    execute format('drop table %I', t) using a;\nend;\n$$;\n",
		"do $$\n#variable_conflict use_column\nbegin\n    assert x > 0, 'x';\nend;\n$$;\n",
		"do $$\nbegin\n    loop\n        exit when x > 1;\n    end loop;\nend;\n$$;\n",
	};
	for (size_t i = 0; i < sizeof pg / sizeof *pg; i++) parses(BM_OPT_PG, pg[i], 0, pg[i]);
	parses(BM_OPT_PG, "do $$\nbegin\n    x := 1;\n    end if;\nend;\n$$;\n", 1, "an end if with no if open");
	/* option words are keywords; names and values among them keep their case */
	formats(BM_OPT_PG,
		"CREATE FUNCTION g() RETURNS INT SECURITY DEFINER SET search_path = public, MySchema SUPPORT MyFn CALLED ON NULL INPUT AS $$ select 1 $$ LANGUAGE sql;\n",
		"create function g()\nreturns int\nsecurity definer\nset search_path = public, MySchema\nsupport MyFn\ncalled on null input as $$ select 1 $$ language sql;\n",
		"routine options");
	formats(BM_OPT_PG, "create function g() returns null on null input language sql as $$ select 1 $$;\n",
		"create function g()\nreturns null on null input\nlanguage sql as $$ select 1 $$;\n", "returns null on null input");
	/* a statement after a body with no `;` between: an error, kept as written */
	parses(BM_OPT_PG, "create function g() returns int as $$ select 1 $$ language sql\nselect MyCol from T;\n", 1, "a missing ; after a routine");
	formats(BM_OPT_PG | BM_OPT_TEMPLATE, "RETURN 1;\nEND;\n$$ LANGUAGE plpgsql\nSELECT MyCol FROM T;\n",
		"return 1;\nend;\n$$ language plpgsql\nselect MyCol from T;\n", "a template closer: only option words after it");
	/* SQL-standard bodies */
	formats(BM_OPT_PG,
		"CREATE FUNCTION f(a INT) RETURNS INT LANGUAGE sql IMMUTABLE RETURN a + 1;\n"
		"CREATE FUNCTION g() RETURNS INT LANGUAGE sql\nBEGIN ATOMIC\nSELECT 1;\nSELECT 2;\nEND;\n",
		"create function f(a int)\nreturns int\nlanguage sql\nimmutable return a + 1;\n"
		"create function g()\nreturns int\nlanguage sql\nbegin atomic\n    select 1;\n    select 2;\nend;\n",
		"return and begin atomic bodies");
	/* shifts and modulo keep their gaps; a one-line if or loop stays on its line */
	formats(BM_OPT_PG, "select 1 << 2 >> 1, a % type from t;\n", "select 1 << 2 >> 1, a % type from t;\n", "shifts, modulo");
	formats(BM_OPT_PG, "do $$\nbegin\n    if a then x := 1; end if;\n    while x < 10 loop null; end loop;\nend;\n$$;\n",
		"do $$\nbegin\n    if a then x := 1; end if;\n    while x < 10 loop null; end loop;\nend;\n$$;\n", "one-line if and loop");
	/* in T-SQL, type::method stays a call */
	parses(0, "select geography::Point(1, 2, 4326)\n", 0, "a T-SQL type::method call");
	checks(BM_OPT_PG, "do $$\nbegin\n    while a = 1\n    and b = 2 loop\n        null;\n    end loop;\nend;\n$$;\n",
		"4:break", "loop after a condition over more lines");
}

/* the SQL Server version: the oldest in mainstream support, and T-SQL newer than it */
static void test_versions(void)
{
	static const struct { long day; int oldest; } days[] = {
		{ 20250228, 2019 }, { 20250301, 2022 }, { 20261204, 2022 }, { 20280111, 2022 }, { 20280112, 2025 }, { 20990101, 2025 },
	};
	for (size_t i = 0; i < sizeof days / sizeof *days; i++)
		CHECK(bm_sql_server_oldest(days[i].day) == days[i].oldest, "oldest supported on %ld: %d, expected %d", days[i].day,
		      bm_sql_server_oldest(days[i].day), days[i].oldest);
	/* SQL Server 2025 syntax (newer than every version in mainstream support until 2028): one finding each;
	   a user function, a substring with its length and Db2 are not findings */
	static const struct { const char *sql; unsigned opts; size_t count; } cases[] = {
		{ "declare @j json;\n", 0, 1 },
		{ "select a || b from t;\n", 0, 1 },
		{ "select regexp_like(a, 'x'), REGEXP_REPLACE(a, 'x', 'y') from t;\n", 0, 2 },
		{ "select substring(a, 2), substring(a, 2, 3) from t;\n", 0, 1 },
		{ "select current_date, product(a), dbo.product(a) from t;\n", 0, 2 },
		{ "select a from t where regexp_like(a, 'x') x;\n", 0, 1 },
		{ "select a || b from t;\n", BM_OPT_DB2, 0 },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		BmFinding *f = NULL;
		size_t nf = 0, count = 0;
		BmCheckStats st;
		bm_check(cases[i].sql, strlen(cases[i].sql), OPTT(cases[i].opts, 20261204), &f, &nf, &st);
		for (size_t k = 0; k < nf; k++) count += f[k].rule == BM_VERSION;
		CHECK(count == cases[i].count, "%s: %zu version findings, expected %zu", cases[i].sql, count, cases[i].count);
		bm_free_findings(NULL, f);
	}
	/* SQL Server 2022 syntax parses */
	static const char *const syntax[] = {
		"select first_value(a) ignore nulls over (order by b) as f from t\n",
		"select sum(a) over w as s from t window w as (partition by c), w2 as (w order by b) order by a\n",
		"select sum(a) over (w rows unbounded preceding) as s from t window w as (order by b)\n",
		"select a from t where a is not distinct from b\n",
	};
	for (size_t i = 0; i < sizeof syntax / sizeof *syntax; i++) parses(0, syntax[i], 0, syntax[i]);
}

/* regressions from the audit of the public repo */
static void test_audit(void)
{
	/* an operand that is missing in a long list (the node array was one slot short): no read past it */
	char big[512] = "select ";
	for (int i = 0; i < 28; i++) strcat(big, "x,");
	strcat(big, "(::int)");
	parses(BM_OPT_PG, big, 1, "missing operand before ::");
	big[strlen(big) - 7] = 0;
	strcat(big, "(collate x)");
	parses(0, big, 1, "missing operand before collate");
	/* empty input: every API accepts it */
	formats(0, "", "", "empty text");
	checks(0, "", "", "empty text");
	/* all-caps names in brackets are names unless the text is a template */
	formats(0, "select\n  [ID],\n      [NAME]\nfrom t\n", "select\n    [ID],\n    [NAME]\nfrom t\n", "[ID] is a name");
	formats(BM_OPT_TEMPLATE, "select\n  [COLS]\nfrom t\n", "select\n  [COLS]\nfrom t\n", "[COLS] is a parameter in a template");
	/* fmt: on ends the region at once; fmt: offset is no directive */
	formats(0, "-- fmt: off\nselect  1\n-- fmt: on\n select 3\n", "-- fmt: off\nselect  1\n-- fmt: on\nselect 3\n", "text after fmt: on");
	formats(0, "-- fmt: offset\nselect  1\n", "-- fmt: offset\nselect 1\n", "fmt: offset");
	/* a ; below GO stays there (go; is no GO) */
	formats(0, "select 1\ngo\n;\nselect 2\n", "select 1\ngo\n;\nselect 2\n", "; after go");
	/* merge: on right-aligned with using, the action indented 4 under its when */
	formats(0, "merge t\nusing s\non s.a = t.a\nand s.b = t.b\nwhen matched then update set a = 1,\nb = 2\nwhen not matched then insert (a, b) values (1, 2);\n",
		"merge t\nusing s\n   on s.a = t.a\n  and s.b = t.b\nwhen matched then\n    update set a = 1,\n               b = 2\nwhen not matched then\n    insert (a, b)\n    values (1, 2);\n", "merge layout");
	formats(0, "merge t\nusing s\non s.a = t.a\nwhen matched\nand (s.b <> t.b\nor s.c <> t.c) then\ndelete;\n",
		"merge t\nusing s\n   on s.a = t.a\nwhen matched\n and (s.b <> t.b\n      or s.c <> t.c) then\n    delete;\n", "merge when condition");
	/* create table / declare table: the definitions go 4 in, one space between tokens */
	formats(0, "create table #c\n(\ntask_id   varchar(128),\nn int identity(1,1) not null default (0)\n)\ndeclare @t table (a int, b decimal(10,2))\n",
		"create table #c\n(\n    task_id varchar(128),\n    n int identity(1, 1) not null default (0)\n)\ndeclare @t table (a int, b decimal(10, 2))\n", "table definitions");
	/* a leading-comma list of tables or ctes aligns under its first item: no staircase */
	formats(0, "select a\nfrom t1\n,t2\n,t3\n", "select a\nfrom t1,\n     t2,\n     t3\n", "leading-comma from list");
	formats(0, "with a as (select 1)\n,b as (select 2)\nselect * from a\n", "with a as (select 1),\n     b as (select 2)\nselect * from a\n", "leading-comma cte list");
	/* line breaks inside a token are not the file's: an LF in a comment of a CRLF file, a CR in a string */
	formats(0, "select a\r\n= /*\n*/ 1\r\n", "select a = /*\n*/ 1\r\n", "LF inside a comment in a CRLF file");
	formats(0, "select 'a\rb'\nfrom   t\n", "select 'a\rb'\nfrom t\n", "CR inside a string");
	/* a comment line before a parameter line stays with it */
	formats(BM_OPT_TEMPLATE, "select\n-- columns\n[COLS]\nfrom t\n", "select\n-- columns\n[COLS]\nfrom t\n", "comment before a parameter line");
	/* the layout of a query does not depend on how many conditions follow it (the tree walk had a depth cap) */
	{
		const char *head = "select 1\nfrom t\nwhere exists (select 1\n    from u\n              order by x)\n  and a = 1\n";
		char *few = malloc(strlen(head) + 10 * 16 + 64), *many = malloc(strlen(head) + 700 * 16 + 64);
		strcpy(few, head), strcpy(many, head);
		for (int i = 0; i < 10; i++) strcat(few, "  and a = 1\n");
		for (int i = 0; i < 700; i++) strcat(many, "  and a = 1\n");
		char *o1 = NULL, *o2 = NULL;
		size_t n1 = 0, n2 = 0, k1 = 0, k2 = 0;
		BmFinding *f1 = NULL, *f2 = NULL;
		CHECK(bm_format(few, strlen(few), OPT(0), &o1, &n1, &f1, &k1) == 0 && bm_format(many, strlen(many), OPT(0), &o2, &n2, &f2, &k2) == 0, "and-chains: format failed");
		const char *p1 = o1 ? strstr(o1, "order by") : NULL, *p2 = o2 ? strstr(o2, "order by") : NULL;
		CHECK(p1 && p2, "and-chains: no order by in the output");
		if (p1 && p2) {
			const char *b1 = p1, *b2 = p2;
			while (b1 > o1 && b1[-1] != '\n') b1--;
			while (b2 > o2 && b2[-1] != '\n') b2--;
			CHECK(p1 - b1 == p2 - b2, "and-chains: order by at column %d with 10 conditions after, %d with 700", (int)(p1 - b1), (int)(p2 - b2));
		}
		bm_free_findings(NULL, f1), bm_free_findings(NULL, f2);
		bm_free_text(NULL, o1), bm_free_text(NULL, o2);
		free(few), free(many);
	}
	/* a long and-chain is walked, not recursed into */
	size_t n = 20000;
	char *chain = malloc(n * 12 + 64);
	strcpy(chain, "select 1\nfrom t\nwhere a = 1");
	for (size_t i = 0; i < n; i++) strcat(chain, "\nand a = 1");
	strcat(chain, "\n");
	char *out = NULL;
	size_t on = 0, nf = 0;
	BmFinding *f = NULL;
	CHECK(bm_format(chain, strlen(chain), OPT(0), &out, &on, &f, &nf) == 0, "long and-chain: format failed");
	bm_free_findings(NULL, f);
	bm_free_text(NULL, out);
	free(chain);
	/* deeply nested input is kept as written, not recursed into until the stack is gone */
	static const struct { const char *open, *mid, *close; } deep[] = {
		{ "select ", "not ", "1 = 1" }, { "select ", "- ", "1" }, { "select 1 from a ", "join (b ", "on 1 = 1) on 1 = 1" },
		{ "", "(", "select 1) union select 2" }, { "select ", "(select ", "1)" }, { "select ", "case when 1 = 1 then ", "1 end" },
	};
	for (size_t k = 0; k < sizeof deep / sizeof *deep; k++) {
		size_t d = 100000, cl = strlen(deep[k].close);
		char *txt = malloc(d * (strlen(deep[k].mid) + 4) + cl + 64);
		strcpy(txt, deep[k].open);
		for (size_t i = 0; i < d; i++) strcat(txt, deep[k].mid);
		strcat(txt, deep[k].close);
		if (deep[k].mid[0] == '(' && deep[k].mid[1] == 0) for (size_t i = 0; i < d; i++) strcat(txt, ")");
		char *o = NULL;
		size_t on2 = 0, nf2 = 0;
		BmFinding *f3 = NULL;
		CHECK(bm_format(txt, strlen(txt), OPT(0), &o, &on2, &f3, &nf2) == 0, "deep input %zu: format failed", k);
		bm_free_findings(NULL, f3);
		bm_free_text(NULL, o);
		free(txt);
	}
	/* the checker and the formatter agree: what formatting changes, --check reports (a gate must not pass a file -w rewrites) */
	{
		static const struct { const char *text; int style; const char *what; } agree[] = {
			{ "select 1\nfrom t\r", 1, "a lone CR at the end" },
			{ "select 1\nfrom t\r\n", 1, "CRLF in an LF file" },
			{ "select 1\r\nfrom t\n", 1, "LF in a CRLF file" },
			{ "select 1\r\nfrom t\r\n", 0, "CRLF throughout" },
			{ "select 1\nfrom t\n", 0, "LF throughout" },
			{ "select 1\ffrom t\n", 1, "a form feed" },
			{ "select 1\v\nfrom t\n", 1, "a vertical tab" },
			{ "with las-- x\nt_vrs\n(\nt_id,\n\t     projec   proje\n", 1, "a tab in the indentation of a generic statement's line" },
			{ "if @x = 1    set @a = 1\n", 1, "spaces before a generic statement after a condition" },
		};
		for (size_t k = 0; k < sizeof agree / sizeof *agree; k++) {
			BmFinding *fc = NULL, *ff = NULL;
			size_t nc = 0, nfm = 0, on4 = 0, style = 0;
			char *o4 = NULL;
			const char *txt = agree[k].text;
			CHECK(bm_check(txt, strlen(txt), OPT(0), &fc, &nc, NULL) == 0 && bm_format(txt, strlen(txt), OPT(0), &o4, &on4, &ff, &nfm) == 0, "agree: %s: failed", agree[k].what);
			for (size_t i = 0; i < nc; i++) style += !bm_rule_is_lint(fc[i].rule);
			int changed = on4 != strlen(txt) || memcmp(o4, txt, on4);
			CHECK(!changed || style, "agree: %s: formatting changes the text, the checker finds nothing", agree[k].what);
			CHECK((style > 0) == (agree[k].style != 0), "agree: %s: the checker %s", agree[k].what, style ? "finds something" : "finds nothing");
			bm_free_findings(NULL, fc), bm_free_findings(NULL, ff);
			bm_free_text(NULL, o4);
		}
	}
	/* a ladder of 2000 else-ifs parses (a loop, not a level per branch) and is laid out like a short one */
	{
		size_t br = 2000;
		char *lad = malloc(br * 40 + 64), *w = lad;
		w += sprintf(w, "if @x = 0%sselect 0%s", "\n    ", "\n");
		for (size_t i = 1; i < br; i++) w += sprintf(w, "else if @x = %zu%s    select %zu%s", i, "\n", i, "\n");
		char *o = NULL;
		size_t on3 = 0, nf3 = 0;
		BmFinding *f4 = NULL;
		CHECK(bm_format(lad, strlen(lad), OPT(0), &o, &on3, &f4, &nf3) == 0, "else-if ladder: format failed");
		for (size_t i = 0; i < nf3; i++) CHECK(f4[i].rule != BM_PARSE, "else-if ladder: %s", f4[i].msg);
		CHECK(on3 == strlen(lad) && !memcmp(o, lad, on3), "else-if ladder: changed");
		bm_free_findings(NULL, f4);
		bm_free_text(NULL, o);
		free(lad);
	}
	/* the nesting limit says so */
	{
		size_t d = 450;
		char *txt = malloc(d * 2 + 64);
		strcpy(txt, "select ");
		for (size_t i = 0; i < d; i++) strcat(txt, "(");
		strcat(txt, "1");
		for (size_t i = 0; i < d; i++) strcat(txt, ")");
		BmFinding *f5 = NULL;
		size_t nf5 = 0;
		CHECK(bm_check(txt, strlen(txt), OPT(0), &f5, &nf5, NULL) == 0, "nesting limit: check failed");
		int said = 0;
		for (size_t i = 0; i < nf5; i++) said |= f5[i].rule == BM_DEPTH;
		CHECK(said, "nesting limit: no finding names the limit");
		bm_free_findings(NULL, f5);
		free(txt);
	}
}

/* an allocator that fails after `left` allocations and counts the blocks alive */
typedef struct { long left, live, nullfree; } Fail;
static void *fail_realloc(void *ctx, void *p, size_t n)
{
	Fail *f = ctx;
	if (!n) { if (p) { f->live--; free(p); } else f->nullfree++; return NULL; }
	if (!p) { if (f->left-- <= 0) return NULL; f->live++; return malloc(n); }
	if (f->left-- <= 0) return NULL;
	return realloc(p, n);
}
/* BB-007: when a call fails (out of memory) nothing is left to the caller; findings are optional */
static void test_ownership(void)
{
	const char *sql = "select a,b from t where x=1\nupdate t set a = 1\n";
	size_t len = strlen(sql);
	for (long budget = 0; budget < 400; budget++) {
		for (int which = 0; which < 3; which++) {
			Fail f = { budget, 0, 0 };
			BmAlloc al = { fail_realloc, &f };
			BmFinding *fs = (BmFinding *)1;
			size_t nf = 7;
			char *out = NULL;
			size_t on = 0;
			BmStats st;
			int r = which == 0 ? bm_check(sql, len, OPTA(0, &al), &fs, &nf, NULL)
			      : which == 1 ? bm_parse_stats(sql, len, OPTA(0, &al), &st, &fs, &nf)
			                   : bm_format(sql, len, OPTA(0, &al), &out, &on, &fs, &nf);
			CHECK(f.nullfree == 0, "the allocator was asked to free NULL (call %d, budget %ld)", which, budget);
			if (r < 0) CHECK(fs == NULL && nf == 0 && f.live == 0, "ownership: call %d at budget %ld left findings or blocks (live %ld)", which, budget, f.live);
			else {
				bm_free_findings(&al, fs);
				if (out) bm_free_text(&al, out);
				CHECK(f.live == 0, "ownership: call %d at budget %ld leaks %ld blocks", which, budget, f.live);
			}
		}
	}
	/* BB-018: leading blank lines are kept, however many */
	{
		char *big = malloc(400), *fo = NULL;
		size_t fn = 0;
		memset(big, '\n', 300);
		strcpy(big + 300, "select 1\n");
		BmFinding *ff = NULL;
		size_t nff = 0;
		int fr = bm_format(big, 309, OPT(0), &fo, &fn, &ff, &nff);
		CHECK(fr == 0 && fn == 309 && !memcmp(fo, big, 309), "300 leading blank lines kept (%zu bytes out)", fn);
		bm_free_text(NULL, fo);
		bm_free_findings(NULL, ff);
		free(big);
	}
	/* BB-018: a byte order mark is no column of the 150 */
	{
		char line[200];
		memcpy(line, "\xEF\xBB\xBF", 3);
		strcpy(line + 3, "select '");
		size_t at = strlen(line);
		memset(line + at, 'a', 150 - 9);   /* 150 characters in all */
		strcpy(line + at + 150 - 9, "'");
		BmFinding *bf = NULL;
		size_t nbf = 0, longs = 0;
		CHECK(bm_check(line, strlen(line), OPTT(0, 20261204), &bf, &nbf, NULL) == 0, "bom: check failed");
		for (size_t i = 0; i < nbf; i++) longs += bf[i].rule == BM_LONG;
		CHECK(longs == 0, "a line of 150 characters behind a byte order mark is long (%zu)", longs);
		bm_free_findings(NULL, bf);
	}
	/* BB-018: deep nesting does not make the output 100 times the input: the text is kept as written */
	{
		size_t n = 4000, len = n * 6 + 8;
		char *deep = malloc(len + 1), *fo = NULL;
		size_t fn = 0, k = 0;
		for (size_t i = 0; i < n; i++) k += (size_t)sprintf(deep + k, "begin\n");
		k += (size_t)sprintf(deep + k, "select 1\n");
		BmFinding *ff = NULL;
		size_t nff = 0;
		int fr = bm_format(deep, k, OPT(0), &fo, &fn, &ff, &nff);
		CHECK(fr == 0 && fn <= 16 * k + 65536, "deep begins: output %zu bytes for %zu in", fn, k);
		bm_free_text(NULL, fo);
		bm_free_findings(NULL, ff);
		free(deep);
	}
	/* BB-037: unknown options are refused; a result is NUL-terminated and never NULL */
	{
		char *fo = NULL;
		size_t fn = 0;
		BmFinding *ff = NULL;
		size_t nff = 0;
		CHECK(bm_format(sql, len, OPT(0x30), &fo, &fn, &ff, &nff) < 0 && !fo && !ff, "both dialect bits are refused");
		CHECK(bm_format(sql, len, OPT(0x4000), &fo, &fn, &ff, &nff) < 0 && !fo && !ff, "an unknown option bit is refused");
		CHECK(bm_format("", 0, OPT(0), &fo, &fn, &ff, &nff) == 0 && fo && fn == 0 && fo[0] == 0, "empty text: an empty string, not NULL");
		bm_free_text(NULL, fo);
		bm_free_findings(NULL, ff);
		CHECK(bm_format(sql, len, OPT(0), &fo, &fn, &ff, &nff) == 0 && fo[fn] == 0, "the result is NUL-terminated");
		bm_free_text(NULL, fo);
		bm_free_findings(NULL, ff);
	}
	/* findings are optional */
	char *out = NULL;
	size_t on = 0;
	CHECK(bm_check(sql, len, OPT(0), NULL, NULL, NULL) == 0, "bm_check without findings");
	CHECK(bm_parse_stats(sql, len, OPT(0), &(BmStats){ 0 }, NULL, NULL) == 0, "bm_parse_stats without findings");
	CHECK(bm_format(sql, len, OPT(0), &out, &on, NULL, NULL) == 0 && out, "bm_format without findings");
	bm_free_text(NULL, out);
}

static int stop_now(void *ctx) { (*(int *)ctx)++; return 1; }
/* the batch path under a failing allocator: nothing is left to the caller, whatever step fails */
static void test_chunks(void)
{
	const char *sql = "select a,b from t where x=1\ngo\n\n\nupdate t set a = 1\ngo\nselect 2\n";
	size_t len = strlen(sql);
	bm_chunk_min = 0;
	size_t before = bm_chunked_calls;
	for (long budget = 0; budget < 600; budget++) {
		Fail f = { budget, 0, 0 };
		BmAlloc al = { fail_realloc, &f };
		BmFinding *fs = (BmFinding *)1;
		size_t nf = 7;
		char *out = (char *)1;
		size_t on = 7;
		int r = bm_format(sql, len, OPTA(0, &al), &out, &on, &fs, &nf);
		CHECK(f.nullfree == 0, "chunks: the allocator was asked to free NULL (budget %ld)", budget);
		if (r < 0) CHECK(out == NULL && fs == NULL && nf == 0 && on == 0 && f.live == 0, "chunks: a failed call at budget %ld left something (live %ld)", budget, f.live);
		else {
			CHECK(out && out[on] == 0, "chunks: the result is not NUL-terminated (budget %ld)", budget);
			bm_free_findings(&al, fs);
			bm_free_text(&al, out);
			CHECK(f.live == 0, "chunks: budget %ld leaks %ld blocks", budget, f.live);
		}
	}
	CHECK(bm_chunked_calls > before, "chunks: the text was not formatted in pieces");
	/* cancel between groups */
	int polls = 0;
	BmOptions c = BM_OPTIONS_INIT;
	c.cancel = stop_now, c.cancel_ctx = &polls;
	char *out = NULL;
	size_t on = 0;
	BmFinding *fs = NULL;
	size_t nf = 0;
	CHECK(bm_format(sql, len, &c, &out, &on, &fs, &nf) == BM_ECANCELED && !out && !fs, "chunks: cancel stops the call");
	bm_chunk_min = 262144;
}

/* the option struct: limits, cancellation, errors, version */
static void test_options(void)
{
	CHECK(bm_version() && bm_version()[0], "bm_version");
	/* max_nesting: 100 brackets are fine by default and too deep for 50 (rule BM_DEPTH, kept as written) */
	char deep[512];
	size_t k = 0;
	k += (size_t)sprintf(deep + k, "select ");
	for (int i = 0; i < 100; i++) deep[k++] = '(';
	deep[k++] = '1';
	for (int i = 0; i < 100; i++) deep[k++] = ')';
	deep[k] = 0;
	BmOptions o = BM_OPTIONS_INIT;
	BmFinding *f = NULL;
	size_t nf = 0, depth = 0;
	CHECK(bm_check(deep, k, &o, &f, &nf, NULL) == 0, "default nesting: check failed");
	for (size_t i = 0; i < nf; i++) depth += f[i].rule == BM_DEPTH;
	CHECK(depth == 0, "100 brackets are no deeper than the default limit");
	bm_free_findings(NULL, f);
	o.max_nesting = 50;
	depth = 0;
	CHECK(bm_check(deep, k, &o, &f, &nf, NULL) == 0, "max_nesting 50: check failed");
	for (size_t i = 0; i < nf; i++) depth += f[i].rule == BM_DEPTH;
	CHECK(depth == 1, "100 brackets are deeper than max_nesting 50 (%zu BM_DEPTH findings)", depth);
	bm_free_findings(NULL, f);
	/* cancel: polled between statements */
	static char many[200 * 12];
	size_t mk = 0;
	for (int i = 0; i < 200; i++) mk += (size_t)sprintf(many + mk, "select 1;\n");
	int polls = 0;
	BmOptions c = BM_OPTIONS_INIT;
	c.cancel = stop_now, c.cancel_ctx = &polls;
	f = (BmFinding *)1;
	nf = 7;
	CHECK(bm_check(many, mk, &c, &f, &nf, NULL) == BM_ECANCELED && f == NULL && nf == 0 && polls > 0, "cancel: BM_ECANCELED, nothing to free");
	char *out = (char *)1;
	size_t on = 7;
	BmFinding *ff = (BmFinding *)1;
	CHECK(bm_format(many, mk, &c, &out, &on, &ff, &nf) == BM_ECANCELED && !out && !ff, "cancel: format stops too");
	/* errors */
	BmOptions bad = BM_OPTIONS_INIT;
	bad.dialect = 3;
	CHECK(bm_check("select 1", 8, &bad, &f, &nf, NULL) == BM_EINVAL, "dialect 3 is BM_EINVAL");
	bad = (BmOptions)BM_OPTIONS_INIT;
	bad.today = 12;
	CHECK(bm_check("select 1", 8, &bad, &f, &nf, NULL) == BM_EINVAL, "today 12 is BM_EINVAL");
	bad = (BmOptions)BM_OPTIONS_INIT;
	bad.max_nesting = 100000;
	CHECK(bm_check("select 1", 8, &bad, &f, &nf, NULL) == BM_EINVAL, "max_nesting 100000 is BM_EINVAL");
	BmOptions zero = { 0 };
	CHECK(bm_check("select 1", 8, &zero, &f, &nf, NULL) == BM_EINVAL, "options without BM_OPTIONS_INIT are BM_EINVAL");
	CHECK(bm_check("select 1", 8, NULL, &f, &nf, NULL) == 0, "NULL options are the defaults");
	bm_free_findings(NULL, f);
	/* width model: a wide character is 2 columns, a tab goes to the next multiple of tab_width */
	{
		char wide[512], tabs[128];
		size_t w = (size_t)sprintf(wide, "select '");
		for (int i = 0; i < 75; i++) w += (size_t)sprintf(wide + w, "%s", "ä¸­");   /* 75 characters, 150 columns */
		w += (size_t)sprintf(wide + w, "'");
		size_t t = 0;
		for (int i = 0; i < 20; i++) tabs[t++] = '	';
		t += (size_t)sprintf(tabs + t, "select 1");
		size_t longs = 0;
		BmOptions d = BM_OPTIONS_INIT;
		CHECK(bm_check(wide, w, &d, &f, &nf, NULL) == 0, "wide: check failed");
		for (size_t i = 0; i < nf; i++) longs += f[i].rule == BM_LONG;
		CHECK(longs == 1, "75 wide characters are 150 columns plus the quote: long (%zu)", longs);
		bm_free_findings(NULL, f);
		longs = 0;
		CHECK(bm_check(tabs, t, &d, &f, &nf, NULL) == 0, "tabs: check failed");
		for (size_t i = 0; i < nf; i++) longs += f[i].rule == BM_LONG;
		CHECK(longs == 0, "20 tabs of 4 and a short statement are not long (%zu)", longs);
		bm_free_findings(NULL, f);
		d.tab_width = 8;
		longs = 0;
		CHECK(bm_check(tabs, t, &d, &f, &nf, NULL) == 0, "tab_width 8: check failed");
		for (size_t i = 0; i < nf; i++) longs += f[i].rule == BM_LONG;
		CHECK(longs == 1, "20 tabs of 8 are 160 columns: long (%zu)", longs);
		bm_free_findings(NULL, f);
		d.tab_width = 17;
		CHECK(bm_check(tabs, t, &d, &f, &nf, NULL) == BM_EINVAL, "tab_width 17 is BM_EINVAL");
	}
}

int main(void)
{
	test_words();
	test_ownership();
	test_options();
	test_chunks();
	test_parser();
	test_checker();
	test_fallback();
	test_editor();
	test_dialects();
	test_postgresql();
	test_versions();
	test_audit();
	if (failures) { printf("%d failed\n", failures); return 1; }
	printf("all tests pass\n");
	return 0;
}
