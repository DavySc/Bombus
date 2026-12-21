/* The style: reads the options of a call (BmOptions, BmStyle) into the one resolved table (Style, bm.h) that
   the gaps and case (tok.c), the breaks (brk.c), the indentation (rel.c), the checker, the printer and the
   verifier all read.  Everything that is not valid is refused here, before a text is looked at.  No other file
   reads BmStyle. */
#include <stddef.h>
#include <string.h>
#include "bm.h"

static const char *const names_preset[] = { "bombus", NULL };
static const char *const names_indent[] = { "space", "tab", NULL };
static const char *const names_case[] = { "lower", "upper", "keep", NULL };
static const char *const names_comma[] = { "trailing", "leading", NULL };
static const char *const names_list[] = { "keep", "vertical", NULL };
static const char *const names_first[] = { "own-line", "same-line", NULL };
static const char *const names_on[] = { "own-line", "join-line", NULL };
static const char *const names_then[] = { "keep", "own-line", "when-line", NULL };
static const char *const names_cond[] = { "right", "indent", "under", "operand", NULL };
static const char *const names_word[] = { "same-line", "own-line", NULL };
static const char *const names_gap[] = { "space", "none", NULL };
static const char *const names_ctes[] = { "first", "with", NULL };
static const char *const names_rows[] = { "insert", "first", NULL };
static const char *const names_hang[] = { "hang", "item", NULL };
static const char *const names_blank[] = { "remove", "keep", NULL };
static const char *const names_eol[] = { "keep", "lf", "crlf", NULL };
static const char *const names_final[] = { "keep", "always", NULL };
static const char *const names_target[] = { "auto", "2016", "2017", "2019", "2022", "2025", NULL };
static const char *const names_sev[] = { "off", "info", "warning", "error", NULL };
static const char *const names_layout_sev[] = { "info", "warning", "error", NULL };   /* a layout rule is never off */

enum { ENUM, INT, INT1, YEAR, RULE_ };
typedef struct {
	const char *key;
	uint16_t at;                  /* the field's offset in BmStyle; long_line and tsql_target are two bytes */
	uint8_t kind;
	const char *const *names;
	int lo, hi, preset;           /* RULE_: lo is the rule */
	uint8_t layout, advanced;
	const char *doc;
} Opt;
#define OPTION(key, field, kind, names, lo, hi, preset, layout, advanced, doc) OPTION_##kind(key, field, names, lo, hi, preset, layout, advanced, doc)
#define OPTION_ENUM(key, field, names, lo, hi, preset, layout, advanced, doc) { key, offsetof(BmStyle, field), ENUM, names, lo, hi, preset, layout, advanced, doc },
#define OPTION_INT(key, field, names, lo, hi, preset, layout, advanced, doc) { key, offsetof(BmStyle, field), INT, names, lo, hi, preset, layout, advanced, doc },
#define OPTION_INT1(key, field, names, lo, hi, preset, layout, advanced, doc) { key, offsetof(BmStyle, field), INT1, names, lo, hi, preset, layout, advanced, doc },
#define OPTION_YEAR(key, field, names, lo, hi, preset, layout, advanced, doc) { key, offsetof(BmStyle, field), YEAR, names, lo, hi, preset, layout, advanced, doc },
#define OPTION_RULE(key, field, names, lo, hi, preset, layout, advanced, doc) { key, offsetof(BmStyle, field), RULE_, names, lo, hi, preset, layout, advanced, doc },
static const Opt opts[] = {
#include "rules.def"
};
#undef OPTION
enum { NOPTS = sizeof opts / sizeof *opts };

typedef struct { const char *name, *doc; uint8_t cls, sev, tsql; } Rule;
enum { PROBLEM, LAYOUT, LINT };
#define RULE(id, name, cls, sev, tsql, doc) [id] = { name, doc, cls, BMS_##sev, tsql },
static const Rule rules[BM_RULE_COUNT] = {
#include "rules.def"
};
#undef RULE
_Static_assert((int)BM_RULE_COUNT <= (int)BMS_RULE_SLOTS, "a severity slot for every rule");
_Static_assert(offsetof(BmStyle, reserved0) + 1 == offsetof(BmStyle, long_line) && offsetof(BmStyle, reserved) + 2 == sizeof(BmStyle), "no padding in BmStyle");

const BmDelta bm_deltas[D_COUNT] = {
#define DELTA(slot, cols, follows, text, other) [slot] = { cols, DF_##follows, text, other },
#include "rules.def"
#undef DELTA
};

const char *bm_rule_name(int r) { return r > 0 && r < BM_RULE_COUNT && rules[r].name ? rules[r].name : "?"; }
const char *bm_rule_doc(int r) { return r > 0 && r < BM_RULE_COUNT && rules[r].doc ? rules[r].doc : ""; }
int bm_rule_is_lint(int r) { return r > 0 && r < BM_RULE_COUNT && rules[r].cls == LINT; }

/* ---- fields ---- */

static int is_short(const Opt *o) { return o->at == offsetof(BmStyle, long_line) || o->at == offsetof(BmStyle, tsql_target); }
static int field(const BmStyle *s, const Opt *o)
{
	const unsigned char *p = (const unsigned char *)s + o->at;
	if (!is_short(o)) return *p;
	unsigned short v;
	memcpy(&v, p, sizeof v);
	return v;
}
static void set_field(BmStyle *s, const Opt *o, int v)
{
	unsigned char *p = (unsigned char *)s + o->at;
	unsigned short v2 = (unsigned short)v;
	if (is_short(o)) memcpy(p, &v2, sizeof v2);
	else *p = (unsigned char)v;
}
static int year(int v) { return v == 2016 || v == 2017 || v == 2019 || v == 2022 || v == 2025; }
/* a field's value is one the option takes (0, the preset's, always is) */
static int valid(const Opt *o, int v)
{
	if (!v) return 1;
	switch (o->kind) {
	case INT1: return v - 1 >= o->lo && v - 1 <= o->hi;
	case YEAR: return year(v);
	case RULE_: return v >= (rules[o->lo].cls == LINT ? BMS_OFF : BMS_INFO) && v <= BMS_ERROR;
	}
	return v >= o->lo && v <= o->hi;
}
/* the field's value, the preset's filled in (INT1: still 1 more than the columns) */
static int value(const BmStyle *s, const Opt *o)
{
	int v = field(s, o);
	if (v) return v;
	return o->kind == INT1 ? o->preset + 1 : o->kind == RULE_ ? rules[o->lo].sev : o->preset;
}
static int val(const BmStyle *s, size_t at)
{
	for (size_t i = 0; i < NOPTS; i++) if (opts[i].at == at) return value(s, &opts[i]);
	return 0;
}
#define VAL(f) val(&s, offsetof(BmStyle, f))

/* ---- resolving ---- */

/* the bytes a caller's struct has beyond the ones this library knows are all 0 */
static int zero_tail(const void *p, size_t size, size_t known)
{
	const unsigned char *b = p;
	for (size_t i = known; i < size; i++) if (b[i]) return 0;
	return 1;
}
static int refuse(BmOptionsError *err, const char *key, const char *why)
{
	if (err) err->key = key, err->why = why;
	return BM_EINVAL;
}

/* the caller's BmStyle, of whatever header, as this library's */
static int read_style(const BmStyle *from, BmStyle *s, BmOptionsError *err)
{
	*s = (BmStyle)BM_STYLE_INIT;
	if (!from) return BM_OK;
	if (from->size < sizeof(size_t) + 1 || from->size > 65536) return refuse(err, "style", "not made with BM_STYLE_INIT");
	if (!zero_tail(from, from->size, sizeof *s)) return refuse(err, "style", "an option this version of the library does not know");
	memcpy(s, from, from->size < sizeof *s ? from->size : sizeof *s);
	s->size = sizeof *s;
	for (size_t i = 0; i < NOPTS; i++) if (!valid(&opts[i], field(s, &opts[i]))) return refuse(err, opts[i].key, "not a value this option takes");
	if (s->reserved0 || s->reserved[0] || s->reserved[1]) return refuse(err, "style", "an option this version of the library does not know");
	for (size_t i = BMS_L_EXEC + 1; i < BMS_L_SLOTS; i++) if (s->list_form[i]) return refuse(err, "lists", "a list this version of the library does not know");
	for (size_t i = 0; i < BMS_RULE_SLOTS; i++)
		if (s->severity[i] && (i >= BM_RULE_COUNT || rules[i].cls == PROBLEM || !rules[i].name)) return refuse(err, "lint", "a severity for a rule that has none to set");
	return BM_OK;
}

int bm_style_resolve(const BmOptions *o, Style *st, BmOptionsError *err)
{
	BmStyle s;
	memset(st, 0, sizeof *st);
	int r = read_style(o->style, &s, err);
	if (r) return r;
	st->tabs = VAL(indent_style) == BMS_TABS;
	st->unit = (uint8_t)VAL(indent_width);
	if (st->tabs && o->tab_width && o->tab_width != st->unit) return refuse(err, "tab-width", "with indent.style = tab, a tab is indent.width columns: leave tab-width out");
	st->tabw = (uint8_t)(st->tabs ? st->unit : o->tab_width ? o->tab_width : 4);
	st->casing[WC_KEYWORD] = (uint8_t)VAL(keyword_case);
	st->casing[WC_FUNCTION] = (uint8_t)VAL(function_case);
	st->casing[WC_TYPE] = (uint8_t)VAL(type_case);
	st->lead = VAL(comma) == BMS_COMMA_LEADING;
	st->comma_w = VAL(comma_space) == BMS_COMMA_TIGHT ? 1 : 2;
	st->hang = VAL(leading_comma) == BMS_HANG ? st->comma_w : 0;
	st->where_alone = VAL(where_first) == BMS_WORD_ALONE;
	st->set_alone = VAL(set_first) == BMS_WORD_ALONE;
	st->ctes_with = VAL(align_ctes) == BMS_CTES_WITH;
	st->rows_first = VAL(align_values) == BMS_ROWS_FIRST;
	st->first_on_line = VAL(first_item) == BMS_FIRST_ON_LINE;
	st->on_join = VAL(join_on) == BMS_ON_JOIN_LINE;
	st->then = (uint8_t)VAL(case_then);
	st->cond = (uint8_t)VAL(conditions);
	st->cond_on = (uint8_t)VAL(join_conditions);
	st->max_blank = (uint8_t)VAL(max_blank_lines);
	st->blank_in_blocks = VAL(blank_in_blocks) == BMS_BLANK_KEEP;
	st->blank_in_queries = VAL(blank_in_queries) == BMS_BLANK_KEEP;
	st->eol = (uint8_t)VAL(eol);
	st->final_newline = VAL(final_newline) == BMS_FINAL_ALWAYS;
	for (size_t i = 0; i <= BMS_L_EXEC; i++) st->vertical[i] = VAL(list_form[i]) == BMS_LIST_VERTICAL;
	st->long_limit = (uint16_t)VAL(long_line);
	st->target = (uint16_t)VAL(tsql_target);
	for (size_t i = 0; i < D_COUNT; i++) {
		int d = 0;
		switch (bm_deltas[i].follows) {
		case DF_UNIT: d = st->unit; break;
		case DF_JOIN: d = VAL(align_join) - 1; break;
		case DF_ON: d = VAL(align_on) - 1; break;
		case DF_NESTED: d = VAL(align_nested) - 1; break;
		case DF_PARAM: d = VAL(align_params) - 1; break;
		case DF_DECL: d = VAL(align_declare) - 1; break;
		case DF_SETL: d = VAL(align_set) - 1; break;
		}
		st->delta[i] = (int8_t)d;
	}
	for (int k = 1; k < BM_RULE_COUNT; k++) {
		st->sev[k] = s.severity[k] ? s.severity[k] : rules[k].sev;
		if (rules[k].tsql && o->dialect != BM_TSQL) st->sev[k] = BMS_OFF;   /* another dialect declares, and is versioned, in its own way */
	}
	return BM_OK;
}

/* ---- options by name ---- */

size_t bm_option_count(void) { return NOPTS; }

static void number(char *b, int v)
{
	char t[12];
	int k = 0, n = 0;
	do t[k++] = (char)('0' + v % 10); while (v /= 10);
	while (k) b[n++] = t[--k];
	b[n] = 0;
}
/* the text of value v (as stored in the field) of an option; b: room for a number */
static const char *text_of(const Opt *o, int v, char b[12])
{
	switch (o->kind) {
	case ENUM: return o->names[v - 1];
	case RULE_: return names_sev[v - 1];
	case YEAR: if (!v) return o->names[0]; break;
	case INT1: v--; break;
	}
	number(b, v);
	return b;
}

int bm_option_info(size_t i, BmOptionInfo *info)
{
	if (i >= NOPTS) return BM_EINVAL;
	const Opt *o = &opts[i];
	static const char *const digits[] = { "0", "1", "2", "3", "4", "5", "6", "7", "8" };   /* the presets of the numbers */
	int num = o->kind == INT || o->kind == INT1;
	*info = (BmOptionInfo){ o->key, o->doc, num ? BM_KIND_INT : BM_KIND_ENUM, num ? NULL : o->names, num ? o->lo : 0, num ? o->hi : 0, NULL, o->layout, o->advanced };
	if (num) info->preset = o->preset < 9 ? digits[o->preset] : "150";
	else if (o->kind == YEAR) info->preset = o->names[0];
	else info->preset = o->kind == RULE_ ? names_sev[rules[o->lo].sev - 1] : o->names[o->preset - 1];
	return BM_OK;
}

int bm_style_set(BmStyle *s, const char *key, const char *value, const char **why)
{
	const char *w = "no such option";
	if (s && key && value && s->size == sizeof *s) for (size_t i = 0; i < NOPTS; i++) {
		const Opt *o = &opts[i];
		if (strcmp(o->key, key)) continue;
		int v = -1;
		if (o->names) {
			for (int k = 0; o->names[k]; k++) if (!strcmp(o->names[k], value)) v = k + 1;
			w = o->kind == RULE_ && rules[o->lo].cls == LAYOUT ? "one of info, warning, error (what the formatter changes is always reported)" : "not one of its values";
			if (v < 0) break;
			if (o->kind == RULE_ && rules[o->lo].cls == LAYOUT) v++;   /* its names start at info */
			if (o->kind == YEAR) v = v == 1 ? 0 : (value[0] - '0') * 1000 + (value[1] - '0') * 100 + (value[2] - '0') * 10 + (value[3] - '0');
		} else {
			w = "a whole number in its range";
			size_t n = strlen(value);
			if (!n || n > 5 || (n > 1 && value[0] == '0')) break;
			v = 0;
			for (size_t k = 0; k < n; k++) { if (value[k] < '0' || value[k] > '9') { v = -1; break; } v = v * 10 + (value[k] - '0'); }
			if (v < o->lo || v > o->hi) break;
			if (o->kind == INT1) v++;
		}
		set_field(s, o, v);
		if (why) *why = NULL;
		return BM_OK;
	} else w = "the style was not made with BM_STYLE_INIT, or an argument is NULL";
	if (why) *why = w;
	return BM_EINVAL;
}

int bm_style_get(const BmOptions *opt, size_t i, char *buf, size_t n)
{
	if (n) buf[0] = 0;
	if (i >= NOPTS || bm_options_check(opt, NULL)) return BM_EINVAL;
	BmStyle s;
	read_style(opt && opt->size >= offsetof(BmOptions, style) + sizeof opt->style ? opt->style : NULL, &s, NULL);
	const Opt *o = &opts[i];
	int v = value(&s, o);
	if (o->kind == RULE_) v = bm_rule_severity(opt, o->lo);
	char b[12];
	const char *t = text_of(o, v, b);
	size_t k = strlen(t);
	if (k + 1 > n) return BM_EINVAL;
	memcpy(buf, t, k + 1);
	return BM_OK;
}

/* FNV-1a over every option as text: the same on every machine and in every build with the same options */
unsigned long long bm_style_id(const BmOptions *opt)
{
	Style st;
	BmOptions o;
	if (bm_read_options(opt, &o, NULL) || bm_style_resolve(&o, &st, NULL)) return 0;
	unsigned long long h = 14695981039346656037ull;
	for (size_t i = 0; i < NOPTS; i++) {
		char b[16];
		bm_style_get(opt, i, b, sizeof b);
		for (const char *p = opts[i].key; *p; p++) h = (h ^ (unsigned char)*p) * 1099511628211ull;
		h = (h ^ '=') * 1099511628211ull;
		for (const char *p = b; *p; p++) h = (h ^ (unsigned char)*p) * 1099511628211ull;
		h = (h ^ '\n') * 1099511628211ull;
	}
	h = (h ^ st.tabw) * 1099511628211ull;
	return h ? h : 1;
}

int bm_rule_severity(const BmOptions *opt, int rule)
{
	Style st;
	BmOptions o;
	if (rule < 1 || rule >= BM_RULE_COUNT || bm_read_options(opt, &o, NULL) || bm_style_resolve(&o, &st, NULL)) return BMS_OFF;
	return st.sev[rule];
}

int bm_options_check(const BmOptions *opt, BmOptionsError *err)
{
	Style st;
	BmOptions o;
	if (err) err->key = err->why = NULL;
	int r = bm_read_options(opt, &o, err);
	return r ? r : bm_style_resolve(&o, &st, err);
}

/* the limits of BmOptions */
enum { MAX_NESTING = 5000, MAX_EXPANSION = 1000, MAX_TAB = 16 };
int bm_read_options(const BmOptions *from, BmOptions *o, BmOptionsError *err)
{
	*o = (BmOptions)BM_OPTIONS_INIT;
	if (!from) return BM_OK;
	if (from->size < sizeof(size_t) + sizeof(unsigned) || from->size > 65536) return refuse(err, "options", "not made with BM_OPTIONS_INIT");
	if (!zero_tail(from, from->size, sizeof *o)) return refuse(err, "options", "an option this version of the library does not know");
	memcpy(o, from, from->size < sizeof *o ? from->size : sizeof *o);
	o->size = sizeof *o;
	if (o->flags & ~(unsigned)(BM_TEMPLATE | BM_UNVERIFIED)) return refuse(err, "flags", "an unknown flag");
	if (o->dialect < BM_TSQL || o->dialect > BM_PG) return refuse(err, "dialect", "not one of its values");
	if (o->tab_width > MAX_TAB) return refuse(err, "tab-width", "at most 16");
	if (o->max_nesting > MAX_NESTING) return refuse(err, "max_nesting", "at most 5000");
	if (o->max_expansion > MAX_EXPANSION) return refuse(err, "max_expansion", "at most 1000");
	if (o->today && (o->today < 19000101 || o->today > 99991231)) return refuse(err, "today", "not a date as YYYYMMDD");
	return BM_OK;
}

/* ---- the self-test: a text that uses the constructs the style places ---- */

static const char selftest_tsql[] =
	"CREATE PROCEDURE dbo.p\n(\n   @a INT,\n   @b VARCHAR(10) = NULL\n)\nAS\nBEGIN\n\n    SET NOCOUNT ON\n    DECLARE @n INT = 0, @m INT\n    DECLARE @x INT,\n            @y INT\n"
	"    -- a comment\n    IF @a IS NULL AND @b IS NULL\n    OR @n = 1\n    BEGIN\n        RETURN\n    END\n    ELSE IF @n = 2\n        SET @n = @@ROWCOUNT\n    ELSE\n        SET @n = 4\n\n\n"
	"    SELECT DISTINCT o.id, o.total AS total,\n        CASE WHEN o.a = 1 AND o.b = 2\n            OR o.c = 3 THEN 'x' WHEN o.d = 1\n            THEN 'y' ELSE 'z' END AS c,\n        ISNULL(o.name, '') AS nm, dbo.f(\n            o.a,\n            o.b\n        ) AS fx,\n"
	"        ROW_NUMBER() OVER (PARTITION BY o.c ORDER BY o.d DESC, o.e) AS rn\n    FROM dbo.orders o\n    JOIN dbo.c c ON c.id = o.cid AND c.a = 1\n    LEFT JOIN dbo.r r JOIN dbo.k k ON k.id = r.kid ON r.id = c.rid\n"
	"    OUTER APPLY (\n        SELECT TOP 1 p.v FROM dbo.p p\n        WHERE p.id = o.id\n    ) pay\n    LEFT JOIN\n    (\n        SELECT z.id, COUNT(*) AS n\n        FROM dbo.z z\n        GROUP BY z.id, z.k\n    ) zz ON zz.id = o.id\n"
	"    WHERE o.a = 1 AND (o.b = 2 OR o.c = 3)\n      AND EXISTS (\n          SELECT 1\n          FROM dbo.q q\n          WHERE q.id = o.id\n      ) AND o.z IN (1, 2,\n          3)\n    GROUP BY o.id, o.total\n    HAVING COUNT(*) > 1 AND SUM(o.t) > 5\n    ORDER BY o.id,\n        o.total\n\n"
	"    SELECT a, b\n    FROM t\n\n    UNION ALL\n\n    SELECT a, b FROM u\n\n    UPDATE o SET o.a = 0,\n        o.b = 1\n    FROM dbo.o o JOIN dbo.c c ON c.id = o.id\n    WHERE o.id = 1\n\n    INSERT INTO dbo.t\n    (\n        a, b,\n        c\n    )\n    VALUES\n    (\n        1,\n        2,\n        3\n    )\n"
	"    ;WITH x AS\n    (\n        SELECT 1 AS a\n    ),\n    y (b) AS\n    (\n        SELECT 2\n    )\n    SELECT * FROM x, y\n    -- fmt: off\n    SELECT   1  ,2;\n    -- fmt: on\n    MERGE dbo.t AS t\n    USING dbo.s AS s ON t.id = s.id AND t.k = s.k\n"
	"    WHEN MATCHED AND t.v <> s.v THEN UPDATE SET t.v = s.v,\n        t.w = s.w\n    WHEN NOT MATCHED THEN INSERT (id, v) VALUES (s.id, s.v);\n    BEGIN TRY\n        EXEC dbo.q\n            @a = 1,\n            @b = 2\n        EXEC dbo.q @a = 1, @b = 2\n    END TRY\n    BEGIN CATCH\n        THROW\n    END CATCH\n\nEND\nGO\nSELECT 1";
static const char selftest_db2[] =
	"CREATE PROCEDURE p (IN a INTEGER, OUT n INTEGER)\nLANGUAGE SQL\nMODIFIES SQL DATA\nBEGIN\n    DECLARE v INTEGER DEFAULT 0;\n    DECLARE CONTINUE HANDLER FOR SQLEXCEPTION\n        SET v = -1;\n"
	"    IF a > 1 AND n = 2\n        OR n = 3 THEN\n        SET v = 1;\n    ELSEIF a = 0 THEN SET v = 2;\n    ELSE\n        SET v = 3;\n    END IF;\n    l1: LOOP\n        SET v = v + 1;\n        IF v > 10 THEN LEAVE l1; END IF;\n    END LOOP l1;\n"
	"    WHILE v < 20 DO SET v = v + 1; END WHILE;\n    REPEAT\n        SET v = v + 1;\n    UNTIL v > 30 END REPEAT;\n    CASE\n        WHEN v = 1 THEN SET v = 2;\n        ELSE SET v = 3;\n    END CASE;\n"
	"    SELECT COUNT(*), MAX(x)\n    INTO n, v\n    FROM t JOIN u ON u.id = t.id AND u.k = 1\n    WHERE id = a AND x = 1;\n    CALL q(v);\nEND";
static const char selftest_pg[] =
	"CREATE FUNCTION f(a integer, b text)\nRETURNS integer\nLANGUAGE plpgsql\nAS $$\nDECLARE\n    n integer := 0;\nBEGIN\n    IF a > 1 THEN n := n + 1;\n    ELSIF a = 0 AND b IS NULL\n        OR n = 1 THEN\n        n := 2;\n    ELSE\n        n := 3;\n    END IF;\n"
	"    FOR r IN SELECT x, y FROM t WHERE y = ANY(ARRAY[1, 2]) LOOP\n        n := n + r.x::integer;\n    END LOOP;\n    BEGIN\n        PERFORM g(n);\n    EXCEPTION\n        WHEN others THEN RAISE NOTICE 'x %', n;\n    END;\n    RETURN n;\nEND;\n$$;\n"
	"SELECT a[1], b[1:2], c::text,\n    row_number() OVER (PARTITION BY a ROWS BETWEEN UNBOUNDED PRECEDING AND CURRENT ROW)\nFROM t LEFT JOIN u ON u.id = t.id AND u.k = 1\nWHERE d IS NOT DISTINCT FROM e AND f ILIKE 'x%'\nORDER BY 1 NULLS LAST, 2\nLIMIT 10;\n"
	"INSERT INTO t (a, b) VALUES (1, 2)\nON CONFLICT (a) DO UPDATE SET b = 2, c = 3 RETURNING a;";

int bm_style_selftest(const BmOptions *opt)
{
	BmOptions o;
	int r = bm_read_options(opt, &o, NULL);
	if (r) return r;
	const char *src = o.dialect == BM_DB2 ? selftest_db2 : o.dialect == BM_PG ? selftest_pg : selftest_tsql;
	o.flags &= ~(unsigned)BM_UNVERIFIED;
	char *out;
	size_t n, nf;
	BmFinding *f;
	r = bm_format(src, strlen(src), &o, &out, &n, &f, &nf);
	if (r) return r;
	for (size_t i = 0; i < nf; i++) if (f[i].rule < BM_WHITESPACE || !bm_rule_is_lint(f[i].rule)) r = 1;
	bm_free_text(&o.alloc, out);
	bm_free_findings(&o.alloc, f);
	return r;
}
