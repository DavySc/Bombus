/* gendoc: the documents that say what the options and rules are, written from the library's own tables.

   gendoc            writes spec/OPTIONS.md, spec/bombus.schema.json and the rule table in README.md
   gendoc --check    changes nothing: names each file that is out of date; exit status 1 if any is

   Run it at the root of the repository.  An example is not written here but made: a snippet is formatted (or
   checked) with the option's default and with other values, so it cannot say what the library does not do.  An
   option without a snippet, or a snippet that its option does not change, stops it (exit status 2). */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bm.h"

static const char version_day[] = "2026-01-01";   /* the day the examples are made on: the version lint reads one */
enum { DAY = 20260101 };

static void die(const char *what, const char *which)
{
	fprintf(stderr, "gendoc: %s: %s\n", which, what);
	exit(2);
}

/* ---- a text that grows ---- */

typedef struct { char *p; size_t n, c; } Buf;
static void add(Buf *b, const char *s, size_t n)
{
	if (b->n + n + 1 > b->c) {
		b->c = (b->n + n + 1) * 2;
		b->p = realloc(b->p, b->c);
		if (!b->p) die("out of memory", "gendoc");
	}
	memcpy(b->p + b->n, s, n);
	b->n += n;
	b->p[b->n] = 0;
}
#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 2, 3)))
#endif
static void addf(Buf *b, const char *f, ...)
{
	char t[4096];
	va_list a;
	va_start(a, f);
	int n = vsnprintf(t, sizeof t, f, a);
	va_end(a);
	if (n < 0 || (size_t)n >= sizeof t) die("a text too long", f);
	add(b, t, (size_t)n);
}
/* a doc as a sentence: a capital first, a full stop last */
static void sentence(Buf *b, const char *s)
{
	size_t n = strlen(s);
	char c = s[0] >= 'a' && s[0] <= 'z' ? (char)(s[0] - 32) : s[0];
	add(b, &c, 1), add(b, s + 1, n - 1);
	if (s[n - 1] != '.') add(b, ".", 1);
}

/* ---- the examples ---- */

enum { SQL, BYTES, FINDINGS };   /* shown as the formatted text; with its line ends and tabs visible; as what bm_check reports */
typedef struct {
	const char *key;
	const char *values;   /* the values to show beside the default, with blanks between */
	const char *with;     /* KEY=VALUE set for all of them, or NULL */
	int how;
	const char *text;
} Example;
static const Example examples[] = {
	{ "indent.style", "tab", NULL, BYTES, "begin\n    select a,\n        b\n    from t\n    where a = 1\n    and b = 2\nend\n" },
	{ "indent.width", "2", NULL, SQL, "begin\n    select a,\n        b\n    from t\n    where a = 1\nend\n" },
	{ "keyword-case", "upper keep", NULL, SQL, "Select isnull(a, 0) from t where b is not null\n" },
	{ "function-case", "upper keep", NULL, SQL, "select IsNull(a, 0), dbo.MyFunction(b), @@rowcount from t\n" },
	{ "type-case", "upper keep", NULL, SQL, "declare @a Int, @b varchar(10), @c dbo.MyType\n" },
	{ "comma", "leading", NULL, SQL, "select a,\n    b,\n    f(c, d)\nfrom t\n" },
	{ "lists.select", "vertical", NULL, SQL, "select a, b from t\nselect count(*) from t\n" },
	{ "lists.first-item", "same-line", NULL, SQL, "select a,\n    b\nfrom t\ngroup by a, b\norder by\n    a,\n    b\n" },
	{ "clauses.where", "own-line", "align.conditions=operand", SQL, "select a\nfrom t\nwhere a = 1 and b = 2\n" },
	{ "clauses.set", "own-line", NULL, SQL, "update t\nset a = 1,\n    b = 2\nwhere c = 3\n" },
	{ "align.join", "4", NULL, SQL, "select a\nfrom t\njoin u on u.a = t.a\n" },
	{ "align.comma-space", "none", "comma=leading", SQL, "select\n    a,\n    b\nfrom t\n" },
	{ "align.ctes", "with", NULL, SQL, "with a as (\n    select 1 as x\n),\nb as (\n    select 2 as x\n)\nselect *\nfrom a, b\n" },
	{ "align.values", "first", NULL, SQL, "insert into t (a, b)\nvalues (1, 2),\n(3, 4)\n" },
	{ "blank-lines.in-queries", "keep", NULL, SQL, "select a\nfrom t\n\nwhere a = 1\n" },
	{ "lists.group-by", "vertical", NULL, SQL, "select count(*)\nfrom t\ngroup by a, b\n" },
	{ "lists.order-by", "vertical", NULL, SQL, "select row_number() over (order by a, b) as n\nfrom t\norder by a, b\n" },
	{ "lists.declare", "vertical", NULL, SQL, "declare @a int, @b int\ndeclare @c int\n" },
	{ "lists.set", "vertical", NULL, SQL, "update t\nset a = 1, b = 2\nwhere c = 3\n" },
	{ "lists.exec", "vertical", NULL, SQL, "exec dbo.p @a = 1, @b = 2\n" },
	{ "joins.on", "join-line", NULL, SQL, "select a\nfrom t\njoin u on u.a = t.a and u.b = 1\nleft join v join w on w.i = v.i on v.x = t.x\n" },
	{ "case.then", "own-line when-line", NULL, SQL, "select case when a = 1 then 'x'\n    when a = 2 then 'y' end,\n    case when b = 1\n    then 'x' when b = 2 then 'y' end\nfrom t\n" },
	{ "align.conditions", "indent under", NULL, SQL, "select a\nfrom t\nwhere a = 1 and b = 2 or c = 3\n" },
	{ "align.join-conditions", "indent under", NULL, SQL, "select a\nfrom t\njoin u on u.a = t.a and u.b = 1\n" },
	{ "align.join-on", "4", NULL, SQL, "select a\nfrom t\njoin u on u.a = t.a and u.b = 1\n" },
	{ "align.nested-join", "4", NULL, SQL, "select a\nfrom t\nleft join u join v on v.i = u.i on u.a = t.a\n" },
	{ "align.routine-parameters", "4", NULL, SQL, "create procedure p\n(\n@a int,\n@b int\n)\nas\nselect 1\n" },
	{ "align.declare", "4", NULL, SQL, "declare @a int,\n@b int\n" },
	{ "align.set", "8", NULL, SQL, "update t\nset a = 1,\nb = 2\nwhere c = 3\n" },
	{ "align.leading-comma", "item", "comma=leading", SQL, "select\na,\nb\nfrom t\n" },
	{ "blank-lines.max", "2", NULL, SQL, "select 1\n\n\n\nselect 2\n" },
	{ "blank-lines.in-blocks", "keep", NULL, SQL, "begin\n\n    select 1\n\nend\n" },
	{ "end-of-line", "lf", NULL, BYTES, "select 1\r\nselect 2\n" },
	{ "final-newline", "always", NULL, BYTES, "select 1" },
	{ "lint.long-limit", "40", NULL, FINDINGS, "select first_column, second_column, third_column from t\n" },
	{ "tsql.target-version", "2019", NULL, FINDINGS, "select greatest(a, b) from t\n" },
	{ "lint.whitespace", "error", NULL, FINDINGS, "select 1  \n" },
	{ "lint.space", "error", NULL, FINDINGS, "select  1\n" },
	{ "lint.case", "error", NULL, FINDINGS, "SELECT 1\n" },
	{ "lint.blank", "error", NULL, FINDINGS, "select 1\n\n\nselect 2\n" },
	{ "lint.indent", "error", NULL, FINDINGS, "select a\n  from t\n" },
	{ "lint.break", "error", NULL, FINDINGS, "select a from t\nwhere b = 1\n" },
	{ "lint.long", "error", "lint.long-limit=40", FINDINGS, "select first_column, second_column, third_column from t\n" },
	{ "lint.caps", "off error", NULL, FINDINGS, "select MyColumn from t\n" },
	{ "lint.or", "off error", NULL, FINDINGS, "select a from t where a = 1 and b = 2 or c = 3\n" },
	{ "lint.declare", "off error", NULL, FINDINGS, "declare @a int\ndeclare @b int\n" },
	{ "lint.columns", "off error", NULL, FINDINGS, "insert into t values (1, 2)\n" },
	{ "lint.comment", "off error", NULL, FINDINGS, "select 1 -- one\n" },
	{ "lint.version", "off error", "tsql.target-version=2019", FINDINGS, "select greatest(a, b) from t\n" },
};
enum { NEXAMPLES = sizeof examples / sizeof *examples };

static void set(BmStyle *s, const char *key, const char *value)
{
	const char *why;
	if (bm_style_set(s, key, value, &why)) die(why, key);
}
static void set_with(BmStyle *s, const Example *e)
{
	char k[64];
	if (!e->with) return;
	size_t n = strcspn(e->with, "=");
	if (n >= sizeof k) die("KEY=VALUE too long", e->key);
	memcpy(k, e->with, n), k[n] = 0;
	set(s, k, e->with + n + 1);
}
/* line ends and tabs as visible characters, a tab in tab columns */
static void bytes(Buf *b, const char *s, size_t n, unsigned tab)
{
	for (size_t i = 0; i < n; i++) {
		if (s[i] == '\t') { add(b, ">", 1); for (unsigned k = 1; k < tab; k++) add(b, "-", 1); }
		else if (s[i] == '\r') add(b, "<CR>", 4);
		else if (s[i] == '\n') add(b, "<LF>\n", 5);
		else add(b, s + i, 1);
	}
	if (n && s[n - 1] != '\n') add(b, "\n", 1);
}
static const char *const severities[] = { "", "off", "info", "warning", "error" };
/* the snippet of e under the option's value (NULL: its default) */
static Buf made(const Example *e, const char *value)
{
	BmStyle s = BM_STYLE_INIT;
	BmOptions o = BM_OPTIONS_INIT;
	Buf b = { 0 };
	BmFinding *f;
	size_t nf, n = strlen(e->text);
	set_with(&s, e);
	if (value) set(&s, e->key, value);
	o.style = &s, o.today = DAY;
	add(&b, "", 0);
	if (e->how == FINDINGS) {
		if (bm_check(e->text, n, &o, &f, &nf, NULL)) die("bm_check failed", e->key);
		for (size_t i = 0; i < nf; i++) {
			size_t line = 1, col = 1;
			for (size_t k = 0; k < f[i].at; k++) if (e->text[k] == '\n') line++, col = 1; else col++;
			addf(&b, "%zu:%zu: %s: %s: %s\n", line, col, severities[bm_rule_severity(&o, f[i].rule)], bm_rule_name(f[i].rule), f[i].msg);
		}
		if (!nf) addf(&b, "(no finding)\n");
	} else {
		char *out;
		size_t on;
		if (bm_format(e->text, n, &o, &out, &on, &f, &nf)) die("bm_format failed", e->key);
		for (size_t i = 0; i < nf; i++) if (!bm_rule_is_lint(f[i].rule)) die(f[i].msg, e->key);   /* nothing kept as written */
		if (e->how == BYTES) bytes(&b, out, on, 4); else add(&b, out, on);
		bm_free_text(NULL, out);
	}
	bm_free_findings(NULL, f);
	return b;
}

/* ---- options ---- */

static BmOptionInfo info(size_t i)
{
	BmOptionInfo o;
	if (bm_option_info(i, &o)) die("no such option", "gendoc");
	return o;
}
static int is_number(const char *v) { return v[0] && strspn(v, "0123456789") == strlen(v); }
/* a value as the file writes it */
static void toml(Buf *b, const char *v) { addf(b, is_number(v) ? "%s" : "\"%s\"", v); }

static void shown(Buf *b, const Example *e, const char *value, int preset, const Buf *text)
{
	addf(b, "`%s = ", e->key), toml(b, value), addf(b, "`%s:\n\n```%s\n%s```\n\n", preset ? " (the default)" : "", e->how == SQL ? "sql" : "text", text->p);
}
static void show(Buf *b, const Example *e, const BmOptionInfo *o)
{
	Buf first = made(e, NULL);
	if (e->with) {
		size_t n = strcspn(e->with, "=");
		addf(b, "With `%.*s = ", (int)n, e->with), toml(b, e->with + n + 1), addf(b, "`:\n\n");
	}
	if (e->how == FINDINGS) addf(b, "```sql\n%s```\n\n", e->text);
	char v[64];
	snprintf(v, sizeof v, "%s", o->preset);
	shown(b, e, v, 1, &first);
	for (const char *p = e->values; *p; ) {
		size_t n = strcspn(p, " ");
		if (n >= sizeof v) die("a value too long", e->key);
		memcpy(v, p, n), v[n] = 0;
		p += n + (p[n] == ' ');
		Buf out = made(e, v);
		if (!strcmp(out.p, first.p)) die("the example is the same with another value", e->key);
		shown(b, e, v, 0, &out);
		free(out.p);
	}
	free(first.p);
}

static void option(Buf *b, size_t i)
{
	BmOptionInfo o = info(i);
	addf(b, "### %s\n\n", o.key);
	sentence(b, o.doc);
	addf(b, "\n\n");
	if (o.values) {
		addf(b, "Values: ");
		for (size_t k = 0; o.values[k]; k++) addf(b, k ? ", `" : "`"), toml(b, o.values[k]), addf(b, "`");
	} else addf(b, "Values: `%d` to `%d`", o.min, o.max);
	addf(b, ". Default: `"), toml(b, o.preset), addf(b, "`.\n\n");
	if (o.values && !o.values[1]) return;   /* the preset: one value, nothing to compare */
	for (size_t k = 0; k < NEXAMPLES; k++) if (!strcmp(examples[k].key, o.key)) { show(b, &examples[k], &o); return; }
	die("no example (tools/gendoc.c)", o.key);
}

static const char *follows(int f)
{
	static const char *const key[] = { [DF_UNIT] = "indent.width", [DF_ON] = "align.join-on", [DF_NESTED] = "align.nested-join",
	                                   [DF_PARAM] = "align.routine-parameters", [DF_DECL] = "align.declare", [DF_SETL] = "align.set" };
	return key[f];
}

static Buf options_md(void)
{
	static const char head[] =
		"<!-- written by tools/gendoc.c from src/rules.def: do not edit -->\n"
		"# Options\n"
		"\n"
		"Every option of the style, by the key it has in `bombus.toml`, in `--set KEY=VALUE` and in `bm_style_set`.\n"
		"A dot in a key is a table in the file: `indent.width = 2` and `[indent]` with `width = 2` are the same.\n"
		"What the rules do with them is in `spec/RULES.md`; `bombus --explain KEY` prints one.\n"
		"\n"
		"The examples are made by the formatter: one text, with the option's default and with other values.\n"
		"\n"
		"Nobody needs to go through this list: `bombus --infer FILE...` reads the options off texts that look as they\n"
		"should. The basic options are the ones worth knowing; the advanced ones are details to tweak afterwards.\n"
		"\n";
	static const char file[] =
		"## Keys that are not style\n"
		"\n"
		"| Key | Values | What it says |\n"
		"|---|---|---|\n"
		"| `version` | `1` | the version of the file's format |\n"
		"| `root` | `true`, `false` | the search for a configuration stops here |\n"
		"| `extends` | a path, from this file | the file whose keys these ones change |\n"
		"| `dialect` | `\"tsql\"`, `\"db2\"`, `\"pg\"` | the SQL dialect (`--dialect`) |\n"
		"| `template` | `true`, `false` | the text is a code-generator template (`-t`) |\n"
		"| `tab-width` | `1` to `16` | the columns a tab in the text counts; with `indent.style = \"tab\"` it is `indent.width`: leave it out |\n"
		"| `editorconfig` | `true`, `false` | also read the basics of `.editorconfig` |\n"
		"| `[[overrides]]` | `files = [\"glob\", ..]` and keys | the keys for the files that match: any option, `dialect`, `template`, `tab-width` |\n"
		"\n";
	Buf b = { 0 };
	add(&b, head, sizeof head - 1);
	for (int adv = 0; adv < 2; adv++) {
		addf(&b, adv ? "## Advanced options\n\n" : "## Basic options\n\n");
		for (size_t i = 0; i < bm_option_count(); i++) if (info(i).advanced == adv) option(&b, i);
	}
	add(&b, file, sizeof file - 1);
	addf(&b, "## Which option an indentation follows\n\n| The line | Columns by default | Option |\n|---|---|---|\n");
	for (size_t i = 0; i < D_COUNT; i++) addf(&b, "| %s | %d | `%s` |\n", bm_deltas[i].other, bm_deltas[i].cols, follows(bm_deltas[i].follows));
	addf(&b, "\nThe version lint's examples are made as of %s.\n", version_day);
	return b;
}

/* ---- the schema ---- */

static void json(Buf *b, const char *s)
{
	add(b, "\"", 1);
	for (; *s; s++) {
		if (*s == '"' || *s == '\\') add(b, "\\", 1);
		add(b, s, 1);
	}
	add(b, "\"", 1);
}
static void tabs(Buf *b, int n) { while (n-- > 0) add(b, "\t", 1); }
/* one property; first: no comma before it */
static void prop(Buf *b, int in, int *first, const char *name)
{
	add(b, *first ? "\n" : ",\n", *first ? 1 : 2);
	*first = 0;
	tabs(b, in), json(b, name), add(b, ": ", 2);
}
/* a number, or its text: the command takes both */
static void schema_number(Buf *b, int min, int max)
{
	addf(b, "\"type\": [\"integer\", \"string\"], \"minimum\": %d, \"maximum\": %d, \"pattern\": \"^(0|[1-9][0-9]*)$\"", min, max);
}
static void schema_option(Buf *b, const BmOptionInfo *o)
{
	addf(b, "{ \"description\": "), json(b, o->doc);
	if (o->values) {
		addf(b, ", \"enum\": [");
		for (size_t k = 0; o->values[k]; k++) {
			if (k) addf(b, ", ");
			if (is_number(o->values[k])) addf(b, "%s, ", o->values[k]);   /* a year: a number or its text */
			json(b, o->values[k]);
		}
		addf(b, "], \"default\": ");
		json(b, o->preset);
	} else addf(b, ", "), schema_number(b, o->min, o->max), addf(b, ", \"default\": %s", o->preset);
	addf(b, " }");
}
/* the options as properties, a table for each part of a key before a dot; then the keys that a file and its overrides both have */
static void schema_style(Buf *b, int in, int *first)
{
	size_t n = bm_option_count();
	for (size_t i = 0; i < n; i++) {
		BmOptionInfo o = info(i);
		const char *dot = strchr(o.key, '.');
		if (!dot) { prop(b, in, first, o.key), schema_option(b, &o); continue; }
		size_t w = (size_t)(dot - o.key) + 1;
		if (strchr(dot + 1, '.')) die("a key of more than two parts: the schema has one level of tables", o.key);
		int seen = 0;
		for (size_t k = 0; k < i; k++) seen |= !strncmp(info(k).key, o.key, w);
		if (seen) continue;
		char table[64];
		snprintf(table, sizeof table, "%.*s", (int)(w - 1), o.key);
		prop(b, in, first, table);
		addf(b, "{\n"), tabs(b, in + 1), addf(b, "\"type\": \"object\", \"additionalProperties\": false,\n"), tabs(b, in + 1), addf(b, "\"properties\": {");
		int one = 1;
		for (size_t k = i; k < n; k++) {
			BmOptionInfo p = info(k);
			if (!strncmp(p.key, o.key, w)) prop(b, in + 2, &one, p.key + w), schema_option(b, &p);
		}
		addf(b, "\n"), tabs(b, in + 1), addf(b, "}\n"), tabs(b, in), addf(b, "}");
	}
	prop(b, in, first, "dialect"), addf(b, "{ \"description\": \"the SQL dialect\", \"enum\": [\"tsql\", \"db2\", \"pg\"], \"default\": \"tsql\" }");
	prop(b, in, first, "template"), addf(b, "{ \"description\": \"the text is a code-generator template ([PARAM] placeholders, pieces of statements)\", \"type\": \"boolean\", \"default\": false }");
	prop(b, in, first, "tab-width"), addf(b, "{ \"description\": \"the columns a tab in the text advances to the next multiple of; with indent.style = tab it is indent.width: leave it out\", "), schema_number(b, 1, 16), addf(b, " }");
}
static Buf schema(void)
{
	Buf b = { 0 };
	int first = 1;
	addf(&b, "{\n\t\"$schema\": \"http://json-schema.org/draft-07/schema#\",\n\t\"title\": \"bombus.toml\",\n"
	         "\t\"description\": \"The configuration of Bombus. Written by tools/gendoc.c from src/rules.def: do not edit.\",\n"
	         "\t\"type\": \"object\",\n\t\"additionalProperties\": false,\n\t\"properties\": {");
	prop(&b, 2, &first, "version"), addf(&b, "{ \"description\": \"the version of the file's format\", \"type\": \"integer\", \"enum\": [1] }");
	prop(&b, 2, &first, "root"), addf(&b, "{ \"description\": \"the search for a configuration stops here\", \"type\": \"boolean\" }");
	prop(&b, 2, &first, "extends"), addf(&b, "{ \"description\": \"the file whose keys this one changes, a path from this file\", \"type\": \"string\", \"minLength\": 1 }");
	prop(&b, 2, &first, "editorconfig"), addf(&b, "{ \"description\": \"also read the basics of .editorconfig\", \"type\": \"boolean\", \"default\": false }");
	schema_style(&b, 2, &first);
	prop(&b, 2, &first, "overrides"), addf(&b, "{\n\t\t\t\"description\": \"keys for the files that match, a later one over an earlier one\",\n\t\t\t\"type\": \"array\",\n"
	         "\t\t\t\"items\": {\n\t\t\t\t\"type\": \"object\", \"additionalProperties\": false, \"required\": [\"files\"],\n\t\t\t\t\"properties\": {");
	first = 1;
	prop(&b, 5, &first, "files"), addf(&b, "{ \"description\": \"globs, matched with the path from this file\", \"type\": \"array\", \"items\": { \"type\": \"string\" }, \"minItems\": 1 }");
	schema_style(&b, 5, &first);
	addf(&b, "\n\t\t\t\t}\n\t\t\t}\n\t\t}\n\t}\n}\n");
	return b;
}

/* ---- the rule table ---- */

static Buf rules_md(void)
{
	Buf b = { 0 };
	BmOptions t = BM_OPTIONS_INIT, d = BM_OPTIONS_INIT;
	d.dialect = BM_DB2;
	addf(&b, "| Rule | Kind | Severity | What it finds |\n|---|---|---|---|\n");
	for (int r = 1; r < BM_RULE_COUNT; r++) {
		int sev = bm_rule_severity(&t, r);
		addf(&b, "| `%s` | %s | %s | %s%s |\n", bm_rule_name(r), r < BM_WHITESPACE ? "problem" : bm_rule_is_lint(r) ? "lint" : "layout", severities[sev],
		     bm_rule_doc(r), bm_rule_severity(&d, r) == BMS_OFF && sev != BMS_OFF ? " T-SQL only." : "");
	}
	return b;
}

/* ---- files ---- */

static Buf slurp(const char *path)
{
	Buf b = { 0 };
	char t[8192];
	size_t n;
	FILE *f = fopen(path, "rb");
	if (!f) return b;
	add(&b, "", 0);
	while ((n = fread(t, 1, sizeof t, f)) > 0) add(&b, t, n);
	fclose(f);
	return b;
}
/* path's text with what is between its markers replaced */
static Buf between(const char *path, const char *name, const Buf *with)
{
	char open[64], close[64];
	snprintf(open, sizeof open, "<!-- gen:%s -->\n", name);
	snprintf(close, sizeof close, "<!-- /gen:%s -->", name);
	Buf b = slurp(path), o = { 0 };
	char *a = b.p ? strstr(b.p, open) : NULL, *z = a ? strstr(a, close) : NULL;
	if (!z) die("the markers of the generated part are missing", path);
	add(&o, b.p, (size_t)(a - b.p) + strlen(open));
	add(&o, with->p, with->n);
	add(&o, z, strlen(z));
	free(b.p);
	return o;
}
/* writes the file when it changes, or says that it would; 1 when it did */
static int settle(const char *path, const Buf *want, int check)
{
	Buf have = slurp(path);
	int same = have.p && have.n == want->n && !memcmp(have.p, want->p, want->n);
	free(have.p);
	if (same) return 0;
	if (check) { printf("gendoc: %s is out of date: run gendoc\n", path); return 1; }
	FILE *f = fopen(path, "wb");
	if (!f || fwrite(want->p, 1, want->n, f) != want->n || fclose(f)) die("cannot write it", path);
	printf("gendoc: wrote %s\n", path);
	return 1;
}

int main(int argc, char **argv)
{
	int check = argc == 2 && !strcmp(argv[1], "--check");
	if (argc > 1 && !check) { fprintf(stderr, "usage: gendoc [--check]   (at the root of the repository)\n"); return 2; }
	for (size_t k = 0; k < NEXAMPLES; k++) {
		size_t i = 0;
		while (i < bm_option_count() && strcmp(info(i).key, examples[k].key)) i++;
		if (i == bm_option_count()) die("an example of an option that does not exist", examples[k].key);
	}
	Buf o = options_md(), s = schema(), r = rules_md(), m = between("README.md", "rules", &r);
	int changed = settle("spec/OPTIONS.md", &o, check);
	changed += settle("spec/bombus.schema.json", &s, check);
	changed += settle("README.md", &m, check);
	free(o.p), free(s.p), free(r.p), free(m.p);
	return check && changed;
}
