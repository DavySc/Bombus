/* The checker: the rules of spec/RULES.md as checks on a parse of the text.

   It is VS Code's diagnostics and the last check on the formatter's output.
   The rules themselves are shared with the printer (rel.c: indentation,
   brk.c: line breaks and blank lines, tok.c: gaps and case); the checker
   evaluates them on the input's layout and reports each verdict as a finding.
   Each check is a local relation ("one space between these tokens", "no
   blank line after this BEGIN").

   Regions:
   - kept as written (an ERROR statement, `-- fmt: off` .. `-- fmt: on`):
     nothing is checked;
   - generic (DDL, SET options): only whitespace at line ends, blank-line runs
     and the case of words the parser knows are keywords;
   - everything else: all checks.

   Each check site has its own message: findings are bucketed by message when
   the checker is tuned. */
#include <string.h>
#include <time.h>
#include "bm.h"

typedef struct {
	Bm *m;
	Facts f;                  /* shared with the printer; the pointers below alias it */
	uint32_t *line, *col;     /* per token */
	uint8_t *tf, *mode;       /* per token */
	uint32_t *parent;         /* per node */
	uint32_t *prev;           /* per node: the sibling before it, UINT32_MAX if none */
	uint8_t *nmode;           /* per node */
	int32_t *want;            /* per token: the column it must start at when it starts a line, -1: no rule */
	uint8_t *nl, *brk;        /* per token: line breaks before it, starts a line */
	Rel rel;                  /* the relations on the input's breaks */
	int have_rel;
	BmCheckStats *st;
} C;

static int is_comment_kind(int k) { return k == T_LCOMMENT || k == T_BCOMMENT; }
static int tkw(C *c, size_t t) { return t < c->m->nt && c->m->t[t].kind == T_WORD ? c->m->t[t].kw : 0; }

static void find_fix(C *c, size_t t, int rule, const char *msg, const char *fix) { bm_finding_fix(c->m, c->m->t[t].s, rule, msg, fix, -1, -1); }

/* ---- tables ---- */

static int tables(C *c)
{
	Bm *m = c->m;
	if (bm_facts(m, &c->f)) return -1;
	c->line = c->f.line, c->col = c->f.col, c->tf = c->f.tf, c->mode = c->f.mode;
	c->parent = c->f.parent, c->prev = c->f.prev, c->nmode = c->f.nmode;
	c->st->lines = c->f.lines;
	size_t nt = m->nt;
	c->want = m->al.realloc(m->al.ctx, NULL, (nt + 1) * sizeof *c->want);
	c->nl = m->al.realloc(m->al.ctx, NULL, nt + 1);
	c->brk = m->al.realloc(m->al.ctx, NULL, nt + 1);
	if (!c->want || !c->nl || !c->brk) { m->oom = 1; return -1; }
	for (size_t i = 0; i <= nt; i++) c->want[i] = -1;
	for (size_t i = 0; i < nt; i++) {
		size_t n = 0;
		for (size_t b = i ? m->t[i - 1].e : 0; b < m->t[i].s; b++) n += m->src[b] == '\n';
		c->nl[i] = (uint8_t)(n > 255 ? 255 : n);
		c->brk[i] = (c->tf[i] & TF_FIRST) != 0;
	}
	return 0;
}

/* ---- whitespace: tabs, line ends ---- */

static void whitespace(C *c)
{
	Bm *m = c->m;
	const char *s = m->src;
	int crlf = bm_eol(m, NULL), forced = m->st.eol != BMS_EOL_KEEP;
	/* gaps between tokens (and before the first, after the last) */
	for (size_t i = 0; i <= m->nt; i++) {
		size_t gs = i ? m->t[i - 1].e : 0, ge = i < m->nt ? m->t[i].s : m->len;
		int skip = bm_kept_gap(m, &c->f, i);
		int generic = i && c->mode[i - 1] == MODE_GENERIC;   /* the printer keeps the gap after its tokens (before the first: `if @x = 1 set ..` it writes) */
		if (skip) continue;
		/* a line comment's own trailing whitespace */
		if (i && m->t[i - 1].kind == T_LCOMMENT && c->mode[i - 1] != MODE_SKIP) {   /* not a kept comment */
			size_t e = m->t[i - 1].e;
			if (e > m->t[i - 1].s && (s[e - 1] == ' ' || s[e - 1] == '\t'))
				bm_finding_fix(m, e - 1, BM_WHITESPACE, "whitespace at the end of a comment", "remove it", -1, -1);
		}
		/* before a range the formatter kept: its line's indentation is as written */
		size_t end = ge;
		if (bm_kept_start(m, &c->f, i)) for (size_t j = ge; j-- > gs; ) if (s[j] == '\n') { end = j + 1; break; }
		size_t lastnl = SIZE_MAX;   /* the last line break of the gap: what follows it is a line's indentation */
		for (size_t j = end; j-- > gs; ) if (s[j] == '\n') { lastnl = j; break; }
		size_t ls = lastnl != SIZE_MAX ? lastnl + 1 : i ? SIZE_MAX : gs;   /* where that indentation starts; SIZE_MAX: token i does not start a line */
		if (!i && ls == 0 && m->len >= 3 && !memcmp(s, "\xEF\xBB\xBF", 3)) ls = 3;
		for (size_t j = gs; j < end; j++) {
			if (s[j] == '\r' && (j + 1 >= m->len || s[j + 1] != '\n')) bm_finding_fix(m, j, BM_WHITESPACE, "a CR that is no line end", "use LF or CRLF line ends", -1, -1);
			else if (s[j] == '\f' || s[j] == '\v') bm_finding_fix(m, j, BM_WHITESPACE, "a form feed or vertical tab", "remove it", -1, -1);
			if (s[j] == '\n') {
				if ((j > gs && s[j - 1] == '\r') != (crlf != 0)) bm_finding_fix(m, j, BM_WHITESPACE, forced ? (crlf ? "an LF line end: the style's is CRLF" : "a CRLF line end: the style's is LF") : crlf ? "an LF line end in a file of CRLF line ends" : "a CRLF line end in a file of LF line ends",
				                                                                    forced ? "use the style's line end throughout" : "use the line end of the file's first line break throughout", -1, -1);
				size_t k = j;
				if (k > gs && s[k - 1] == '\r') k--;
				if (k > gs && (s[k - 1] == ' ' || s[k - 1] == '\t')) bm_finding_fix(m, k - 1, BM_WHITESPACE, "whitespace at the end of the line", "remove it", -1, -1);
			} else if (s[j] == '\t' && (!generic || j > lastnl) && !(m->st.tabs && i < m->nt && j >= ls)) bm_finding_fix(m, j, BM_WHITESPACE, "a tab", "indent and separate with spaces", -1, -1);   /* a generic statement keeps its gaps, not the indentation of its lines */
		}
		if (m->st.tabs && ls < ge && i < m->nt && end == ge && !bm_indent_ok(&m->st, s + ls, ge - ls))
			bm_finding_fix(m, ls, BM_WHITESPACE, "an indentation not in tabs", "indent with tabs, and with fewer spaces than a tab after them", -1, -1);
		if (i == m->nt && bm_needs_final_eol(m, &c->f)) bm_finding_fix(m, m->t[i - 1].e, BM_WHITESPACE, "no line break at the end of the text", "end the last line with one", -1, -1);
		if (i == m->nt) {   /* the end of the text without a line break after it */
			size_t k = ge;
			while (k > gs && (s[k - 1] == ' ' || s[k - 1] == '\t')) k--;
			if (k < ge) bm_finding_fix(m, k, BM_WHITESPACE, "whitespace after the last line", "remove it", -1, -1);
		}
	}
}

/* blank lines (brk.c) */
static void blank_verdict(void *ctx, size_t t, int act, const char *why)
{
	find_fix(ctx, t, BM_BLANK, why, act == V_BLANKS ? (((C *)ctx)->m->st.max_blank == 1 ? "keep one blank line" : "remove the blank lines too many") : "remove the blank line");
}
static void blanks(C *c)
{
	Layout l = { &c->f, c->nl, c->brk, NULL };
	bm_blank_rules(c->m, &l, blank_verdict, c);
}

/* ---- the gap between two tokens on a line ---- */

static void gaps(C *c)
{
	Bm *m = c->m;
	for (size_t b = 1; b < m->nt; b++) {
		size_t a = b - 1;
		if (c->tf[b] & TF_FIRST) continue;
		/* as the printer writes a gap: not in a region kept as written, and after a checked token or a kept range (also before a generic statement: `if @x = 1 set ..`) */
		if (bm_kept_gap(m, &c->f, b) || (c->mode[a] != MODE_CHECK && !c->f.kept[a])) continue;
		size_t gs = m->t[a].e, ge = m->t[b].s;
		int tabs = 0;
		for (size_t j = gs; j < ge; j++) tabs |= m->src[j] == '\t';
		if (tabs) continue;   /* reported as a tab */
		int want = bm_want_gap(m, &c->f, c->brk, a, b);
		size_t have = ge - gs;
		if (want < 0) {   /* either, as written, but at most one space (as the printer writes it) */
			want = 0;
			for (size_t j = gs; j < ge; j++) if (m->src[j] != '\r') want = 1;
		}
		if ((size_t)want == have) continue;
		if (is_comment_kind(m->t[b].kind)) find_fix(c, b, BM_SPACE, "the gap before a comment behind code", "one space");
		else if (m->t[a].kind == T_LP) find_fix(c, b, BM_SPACE, "a space after (", "remove it");
		else if (m->t[b].kind == T_RP) find_fix(c, b, BM_SPACE, "a space before )", "remove it");
		else if (m->t[b].kind == T_COMMA) find_fix(c, b, BM_SPACE, "a space before a comma", "remove it");
		else if (want == 0 && m->t[b].kind == T_LP) find_fix(c, b, BM_SPACE, "a space between a function and its (", "remove it");
		else if (want == 0) find_fix(c, b, BM_SPACE, "a space where none goes, as around . or after a sign", "remove it");
		else if (have == 0) find_fix(c, b, BM_SPACE, m->t[b].kind == T_LP ? "no space before a ( that is not a function call's" : m->t[a].kind == T_COMMA ? "no space after a comma" : "no space between these tokens: one goes around an operator and after a keyword", "one space");
		else find_fix(c, b, BM_SPACE, "more than one space between tokens: the style does not align", "one space");
	}
}

/* ---- case ---- */

static void cases(C *c)
{
	for (size_t i = 0; i < c->m->nt; i++) {
		const char *why;
		int rule = bm_case_rule(c->m, &c->f, i, &why);
		if (rule) find_fix(c, i, rule, why, rule == BM_CASE ? (bm_case_target(c->m, &c->f, i) == BMS_UPPER ? "write it in capitals" : "write it in lowercase") : "write the name in lowercase, where it is defined too");
	}
}

/* ---- the SQL Server version ----

   The tool supports the SQL Server versions in Microsoft's mainstream support
  : T-SQL newer than the oldest of them is an information
   finding. The oldest moves on with the calendar; a version's mainstream
   support ends at the end of its day (Pacific time, as Microsoft lists it). */

static const struct { int version; long end; } mainstream[] = {
	{ 2016, 20210713 }, { 2017, 20221011 }, { 2019, 20250228 }, { 2022, 20280111 }, { 2025, 20310106 },
};

int bm_sql_server_oldest(long day)
{
	size_t n = sizeof mainstream / sizeof *mainstream;
	for (size_t i = 0; i < n; i++) if (day <= mainstream[i].end) return mainstream[i].version;
	return mainstream[n - 1].version;
}

typedef struct { const char *name; int version; const char *msg, *fix; } Feature;
#define F(name, version, fix) { name, version, name " is new in SQL Server " #version ": not every supported SQL Server version has it", fix }

/* built-in functions (a call, not after a dot), lowercase */
static const Feature functions_new[] = {
	F("approx_count_distinct", 2019, "use count(distinct ..)"),
	F("greatest", 2022, "use a case expression or iif"),
	F("least", 2022, "use a case expression or iif"),
	F("datetrunc", 2022, "use dateadd(unit, datediff(unit, 0, d), 0)"),
	F("date_bucket", 2022, "compute the bucket with dateadd and datediff"),
	F("generate_series", 2022, "use a numbers table or a recursive cte"),
	F("json_object", 2022, "build the json with for json path"),
	F("json_array", 2022, "build the json with for json path"),
	F("json_path_exists", 2022, "use json_value or json_query, or openjson"),
	F("approx_percentile_cont", 2022, "use percentile_cont"),
	F("approx_percentile_disc", 2022, "use percentile_disc"),
	F("left_shift", 2022, "multiply by power(2, n)"),
	F("right_shift", 2022, "divide by power(2, n)"),
	F("bit_count", 2022, "count the bits with & and power(2, n)"),
	F("get_bit", 2022, "use & power(2, n)"),
	F("set_bit", 2022, "use | power(2, n) or & ~power(2, n)"),
	F("unistr", 2025, "use nchar() for the code points"),
	F("product", 2025, "use exp(sum(log(x))) for positive values"),
	F("base64_encode", 2025, "convert through xml (for xml path, binary base64)"),
	F("base64_decode", 2025, "convert through xml (xs:base64Binary)"),
	F("regexp_like", 2025, "use like or patindex where they do"),
	F("regexp_replace", 2025, "use replace or translate where they do"),
	F("regexp_substr", 2025, "use substring with patindex where they do"),
	F("regexp_instr", 2025, "use patindex where it does"),
	F("regexp_count", 2025, "count with patindex or replace where they do"),
	F("regexp_matches", 2025, "use patindex where it does"),
	F("regexp_split_to_table", 2025, "use string_split where it does"),
	F("json_objectagg", 2025, "use for json path"),
	F("json_arrayagg", 2025, "use for json path or string_agg"),
	F("vector_distance", 2025, "older versions have no vector support"),
	F("vector_norm", 2025, "older versions have no vector support"),
	F("vector_normalize", 2025, "older versions have no vector support"),
	F("vectorproperty", 2025, "older versions have no vector support"),
	F("vector_search", 2025, "older versions have no vector support"),
	F("edit_distance", 2025, "older versions have no fuzzy string matching"),
	F("edit_distance_similarity", 2025, "older versions have no fuzzy string matching"),
	F("jaro_winkler_distance", 2025, "older versions have no fuzzy string matching"),
	F("jaro_winkler_similarity", 2025, "older versions have no fuzzy string matching"),
	F("ai_generate_chunks", 2025, "older versions have no AI functions"),
	F("ai_generate_embeddings", 2025, "older versions have no AI functions"),
};
static const Feature types_new[] = {
	F("json", 2025, "store json in nvarchar(max)"),
	F("vector", 2025, "older versions have no vector type"),
};
static const Feature current_date = F("current_date", 2025, "use cast(getdate() as date)");
static const Feature substring_two = { "substring", 2025, "substring without a length is new in SQL Server 2025: not every supported SQL Server version has it",
                                       "give the length, as in substring(s, start, len(s))" };
static const Feature concat_op = { "||", 2025, "|| is new in SQL Server 2025: not every supported SQL Server version has it", "use + or concat()" };
static const Feature distinct_from = { "is distinct from", 2022, "is [not] distinct from is new in SQL Server 2022: not every supported SQL Server version has it",
                                       "compare with = or <> and is null" };
static const Feature window_clause = { "window", 2022, "the window clause is new in SQL Server 2022: not every supported SQL Server version has it",
                                       "write the window in each over (..)" };
static const Feature nulls_option = { "ignore nulls", 2022, "ignore nulls and respect nulls are new in SQL Server 2022: not every supported SQL Server version has it",
                                      "leave it out (respect nulls is the default), or filter the nulls first" };
#undef F

/* token t is the word s (lowercase), any case */
static int word_eq(const Bm *m, size_t t, const char *s)
{
	if (t >= m->nt || m->t[t].kind != T_WORD) return 0;
	size_t n = m->t[t].e - m->t[t].s, i = 0;
	const char *w = m->src + m->t[t].s;
	for (; i < n && s[i]; i++) if ((w[i] >= 'A' && w[i] <= 'Z' ? w[i] + 32 : w[i]) != s[i]) return 0;
	return i == n && !s[i];
}
static const Feature *lookup(const Bm *m, size_t t, const Feature *list, size_t n)
{
	for (size_t k = 0; k < n; k++) if (word_eq(m, t, list[k].name)) return &list[k];
	return NULL;
}
/* the next significant token after t */
static size_t next_code(const Bm *m, size_t t)
{
	for (t++; t < m->nt && is_comment_kind(m->t[t].kind); t++) ;
	return t;
}
/* the arguments of every call whose ( is at t: how many (0: none, -1: unclosed), all in one pass over the
   brackets (a scan per call is quadratic on a text of unclosed calls). NULL when out of memory */
static int *argument_counts(Bm *m)
{
	size_t nt = m->nt;
	int *ac = m->al.realloc(m->al.ctx, NULL, 2 * (nt + 1) * sizeof *ac);
	size_t *stack = m->al.realloc(m->al.ctx, NULL, (nt + 1) * sizeof *stack), sp = 0;
	if (!ac || !stack) { m->al.realloc(m->al.ctx, ac, 0); m->al.realloc(m->al.ctx, stack, 0); m->oom = 1; return NULL; }
	int *cnt = ac + nt + 1;   /* the commas so far, per open ( */
	for (size_t u = 0; u < nt; u++) {
		int k = m->t[u].kind;
		ac[u] = -1;
		if (k == T_LP) {
			size_t nx = next_code(m, u);
			cnt[u] = nx < nt && m->t[nx].kind != T_RP;
			stack[sp++] = u;
		} else if (k == T_RP && sp) { size_t o = stack[--sp]; ac[o] = cnt[o]; }
		else if (k == T_COMMA && sp) cnt[stack[sp - 1]]++;
	}
	m->al.realloc(m->al.ctx, stack, 0);
	return ac;
}

static void versions(C *c)
{
	Bm *m = c->m;
	int oldest = m->st.target ? m->st.target : bm_sql_server_oldest(m->today ? m->today : bm_today());
	int *ac = NULL;   /* argument counts of the calls, built when the first substring( needs them */
	/* every token, also in text kept as written: this is about the tokens, not the layout */
	for (size_t i = 0; i < m->nt; i++) {
		const Tok *t = &m->t[i];
		const Feature *f = NULL;
		if (t->kind == T_OP && t->e - t->s == 2 && m->src[t->s] == '|' && m->src[t->s + 1] == '|') f = &concat_op;
		if (t->kind == T_WORD) {
			int after_dot = i && m->t[i - 1].kind == T_DOT;
			size_t nx = next_code(m, i);
			int before_dot = nx < m->nt && m->t[nx].kind == T_DOT, call = nx < m->nt && m->t[nx].kind == T_LP;
			if (after_dot || before_dot) continue;
			if (call && (t->role == R_FUNCTION || t->role == R_NONE)) {
				f = lookup(m, i, functions_new, sizeof functions_new / sizeof *functions_new);
				if (!f && word_eq(m, i, "substring") && (ac || (ac = argument_counts(m))) && ac[nx] == 2) f = &substring_two;
			} else if (t->role == R_TYPE) f = lookup(m, i, types_new, sizeof types_new / sizeof *types_new);
			else if (word_eq(m, i, "current_date")) f = &current_date;
			else if (t->kw == K_is) {   /* is [not] distinct from */
				size_t d = nx < m->nt && m->t[nx].kw == K_not ? next_code(m, nx) : nx;
				if (d < m->nt && m->t[d].kw == K_distinct && next_code(m, d) < m->nt && m->t[next_code(m, d)].kw == K_from) f = &distinct_from;
			} else if (word_eq(m, i, "window")) {   /* window w as (..) */
				size_t a = next_code(m, nx);
				if (nx < m->nt && (m->t[nx].kind == T_WORD || m->t[nx].kind == T_QNAME) && a < m->nt && m->t[a].kw == K_as
				    && next_code(m, a) < m->nt && m->t[next_code(m, a)].kind == T_LP) f = &window_clause;
			} else if ((word_eq(m, i, "ignore") || word_eq(m, i, "respect")) && word_eq(m, nx, "nulls")) f = &nulls_option;
		}
		if (f && f->version > oldest) find_fix(c, i, BM_VERSION, f->msg, f->fix);
	}
	m->al.realloc(m->al.ctx, ac, 0);
}

/* ---- lint ---- */

static void lint(C *c)
{
	Bm *m = c->m;
	/* lines wider than the limit (the width model of bm_col_after: a tab is up to tab_width, a wide character 2) */
	{
		size_t bom = m->len >= 3 && !memcmp(m->src, "\xEF\xBB\xBF", 3) ? 3 : 0, ls = bom;   /* a byte order mark is no column */
		uint32_t cp = 0, limit = m->st.long_limit;
		for (size_t b = bom; b <= m->len; ) {
			if (b == m->len || m->src[b] == '\n') {
				if (cp > limit) bm_finding_fix(m, ls, BM_LONG, limit == 150 ? "a line over 150 characters" : "a line longer than the style allows", "break it before a clause, after a comma, or before and/or or an operator", (int)limit, (int)cp);
				ls = b + 1, cp = 0;
				b++;
			} else {
				size_t l;
				cp = bm_col_step(m->src + b, m->len - b, &l, cp, m->st.tabw);
				b += l;
			}
		}
	}
	/* comments behind code */
	for (size_t i = 0; i < m->nt; i++)
		if (is_comment_kind(m->t[i].kind) && !(c->tf[i] & TF_FIRST) && c->mode[i] == MODE_CHECK)
			find_fix(c, i, BM_COMMENT, "a comment behind code", "put it on a line of its own above the code; behind code a comment only explains a value");
	/* nodes */
	for (size_t i = 0; i < m->nn; i++) {
		const Node *n = &m->n[i];
		if (c->nmode[i] != MODE_CHECK) continue;
		uint32_t p = c->parent[i];
		int pk = p != UINT32_MAX ? m->n[p].kind : N_NONE;
		switch (n->kind) {
		case N_OR:
			/* the top of an OR chain, not alone in brackets */
			if (pk == N_OR) break;
			if (pk == N_PAREN && p + 1 == i && n->end == m->n[p].end) break;
			bm_finding_fix(m, m->t[n->a].s, BM_OR, "an or without brackets of its own", "put brackets around the or, as in (a or b), so the and/or precedence shows", -1, -1);
			break;
		case N_DECLARE: {
			/* the statement before it in the same list is a DECLARE too (T-SQL:
			   Db2 and PostgreSQL declare one type per declare) */
			uint32_t prev = c->prev[i];
			if (prev != UINT32_MAX && m->n[prev].kind == N_DECLARE)
				bm_finding_fix(m, m->t[n->a].s, BM_DECLARE, "a declare right after a declare", "declare the variables in one declare, separated by commas", -1, -1);
			break;
		}
		case N_INSERT: {
			int cols = 0;
			for (size_t s = i + 1; s < n->end; s = m->n[s].end) if (m->n[s].kind == N_COLUMNS) cols = 1;
			if (!cols) bm_finding_fix(m, m->t[n->a].s, BM_COLUMNS, "an insert without a column list", "name the columns, as in insert into t (a, b)", -1, -1);
			break;
		}
		}
	}
	/* T-SQL newer than the oldest supported SQL Server (off in Db2 and PostgreSQL, which have their own) */
	if (m->st.sev[BM_VERSION] != BMS_OFF) versions(c);
}

/* ---- indentation ----

   Each relation says where a token must start when it starts its line,
   relative to the actual column of an anchor token: a statement in a block at
   the BEGIN's column + 4, a clause at its SELECT's column, ... (spec/RULES.md
   L, C, E, B).  A relation is set on the token it governs (want[t]); the
   innermost node's relation wins, as nodes are visited in pre-order.  A line
   whose first token has no relation is counted as unchecked. */


/* the shared indentation relations (rel.c), evaluated on the input's columns */
static void relations(C *c)
{
	Bm *m = c->m;
	size_t nt = m->nt;
	int32_t *col = m->al.realloc(m->al.ctx, NULL, (nt + 1) * sizeof *col);
	if (!col) { m->oom = 1; return; }
	for (size_t i = 0; i < nt; i++) col[i] = (int32_t)c->col[i];
	if (!bm_relations(m, &c->f, c->brk, &c->rel)) {
		c->have_rel = 1;
		for (size_t i = 0; i < nt; i++) if (c->rel.kind[i] != REL_NONE) c->want[i] = bm_rel_col(m, &c->rel, c->brk, col, i);
	}
	m->al.realloc(m->al.ctx, col, 0);
}

/* checks each line's first token against its relation; a comment line goes
   with the code line after it (or that line's body, before an END or `)`) */
/* a line start the indentation rules place: in a checked region, or the
   start of a generic statement (DDL, SET options) its block places */
static int placed(C *c, size_t t)
{
	return c->mode[t] == MODE_CHECK || (c->mode[t] == MODE_GENERIC && c->want[t] >= 0);
}
static void indentation(C *c)
{
	Bm *m = c->m;
	relations(c);
	size_t run_end = 0;   /* the first token after the comment run seen last */
	for (size_t t = 0; t < m->nt; t++) {
		if (!(c->tf[t] & TF_FIRST) || !placed(c, t)) continue;
		if (m->t[t].kind == T_PARAM) { c->st->param_lines++; continue; }
		if (bm_kept_gap(m, &c->f, t)) { c->st->unchecked_lines++; continue; }   /* the line of a `-- fmt: on`: the gap before it is kept as written */
		int32_t col = (int32_t)c->col[t];
		if (is_comment_kind(m->t[t].kind)) {
			size_t nx = t + 1;
			if (nx < run_end) nx = run_end;
			else { while (nx < m->nt && is_comment_kind(m->t[nx].kind)) nx++; run_end = nx; }
			/* a template-parameter line stays where it was written: the comment before it goes there */
			if (nx >= m->nt || !placed(c, nx) || c->mode[t] != MODE_CHECK || !(c->tf[nx] & TF_FIRST)) { c->st->unchecked_lines++; continue; }
			int32_t w = m->t[nx].kind != T_PARAM && c->want[nx] >= 0 ? c->want[nx] : (int32_t)c->col[nx];   /* a parameter line keeps its column */
			int closer = (c->tf[nx] & TF_CLOSER) || m->t[nx].kind == T_RP || tkw(c, nx) == K_else || tkw(c, nx) == K_end;
			c->st->checked_lines++;
			if (col != w) bm_finding_fix(m, m->t[t].s, BM_INDENT, closer ? "a comment line before an end, else or ) goes at that line's column" : "a comment line goes at the column of the code line after it", NULL, w, col);
			continue;
		}
		if (c->want[t] < 0) { c->st->unchecked_lines++; continue; }
		c->st->checked_lines++;
		if (col != c->want[t]) bm_finding_fix(m, m->t[t].s, BM_INDENT, bm_rel_why(&c->rel, t), NULL, c->want[t], col);
	}
}

/* ---- line breaks (BM_BREAK, brk.c) ---- */

static void break_verdict(void *ctx, size_t t, int act, const char *why)
{
	find_fix(ctx, t, BM_BREAK, why, act == V_BREAK ? "start a new line here" : act == V_MOVE ? "move it to the end of the line before" : act == V_LEAD ? "start the line with the comma" : "join it to the line before");
}
static void breaks(C *c)
{
	if (!c->have_rel) return;
	Layout l = { &c->f, c->nl, c->brk, &c->rel };
	bm_break_rules(c->m, &l, break_verdict, c);
}

/* ---- findings in text order ---- */

void bm_sort_findings(Bm *m)
{
	if (m->nf < 2) return;
	BmFinding *tmp = m->al.realloc(m->al.ctx, NULL, m->nf * sizeof *tmp);
	if (!tmp) { m->oom = 1; return; }
	for (size_t w = 1; w < m->nf; w *= 2) {   /* bottom-up merge sort: stable */
		for (size_t lo = 0; lo < m->nf; lo += 2 * w) {
			size_t mid = lo + w < m->nf ? lo + w : m->nf, hi = lo + 2 * w < m->nf ? lo + 2 * w : m->nf;
			size_t i = lo, j = mid, k = lo;
			while (i < mid && j < hi) tmp[k++] = m->f[j].at < m->f[i].at ? m->f[j++] : m->f[i++];
			while (i < mid) tmp[k++] = m->f[i++];
			while (j < hi) tmp[k++] = m->f[j++];
		}
		memcpy(m->f, tmp, m->nf * sizeof *tmp);
	}
	m->al.realloc(m->al.ctx, tmp, 0);
}

int bm_check_run(Bm *m, BmCheckStats *st)
{
	C c = { 0 };
	c.m = m, c.st = st;
	int r = tables(&c);
	if (!r) {
		whitespace(&c);
		blanks(&c);
		gaps(&c);
		cases(&c);
		lint(&c);
		indentation(&c);
		breaks(&c);
		/* coverage: lines whose first token is kept as written or generic */
		size_t last = SIZE_MAX;
		for (size_t i = 0; i < m->nt; i++) {
			if (!(c.tf[i] & TF_FIRST) || c.line[i] == last) continue;
			last = c.line[i];
			st->code_lines++;
			if (c.mode[i] == MODE_SKIP) st->skipped_lines++;
			else if (c.mode[i] == MODE_GENERIC) st->generic_lines++;
		}
		bm_sort_findings(m);
	}
	bm_facts_free(m, &c.f);
	m->al.realloc(m->al.ctx, c.want, 0);
	m->al.realloc(m->al.ctx, c.nl, 0);
	m->al.realloc(m->al.ctx, c.brk, 0);
	if (c.have_rel) bm_relations_free(m, &c.rel);
	return m->oom ? -1 : r;
}
