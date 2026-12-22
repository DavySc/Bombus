/* The context, memory and the parse entry points. */
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "bm.h"

static void *std_realloc(void *ctx, void *p, size_t n)
{
	(void)ctx;
	if (!n) { free(p); return NULL; }
	return realloc(p, n);
}

/* the caller's allocator, without the free of NULL (p NULL, n 0): which is also what "allocate" with no size
   would read as */
static void *guard_realloc(void *ctx, void *p, size_t n)
{
	const BmAlloc *u = ctx;
	if (!p && !n) return NULL;
	return u->realloc(u->ctx, p, n);
}

/* the legacy option bits the internals still use (Bm.opts) from BmOptions: flags and dialect; for the
   tools and tests that pass bits, the other way round */
BmOptions bm_options_from_bits(unsigned bits)
{
	BmOptions o = BM_OPTIONS_INIT;
	o.flags = (bits & BM_OPT_TEMPLATE ? BM_TEMPLATE : 0) | (bits & BM_OPT_UNVERIFIED ? BM_UNVERIFIED : 0);
	unsigned d = bits & BM_OPT_DIALECT;
	o.dialect = d == BM_OPT_DB2 ? BM_DB2 : d == BM_OPT_PG ? BM_PG : d == 0 ? BM_TSQL : -1;
	if (bits & ~(unsigned)(BM_OPT_TEMPLATE | BM_OPT_DIALECT | BM_OPT_UNVERIFIED)) o.flags |= 0x8000;   /* an unknown bit: refused */
	return o;
}

enum { DEFAULT_NESTING = 400, DEFAULT_EXPANSION = 16 };

/* reads the options (NULL: the defaults) into m; m->bad when they are not valid */
static void init(Bm *m, const char *src, size_t len, const BmOptions *opt)
{
	memset(m, 0, sizeof *m);
	BmOptions lo;
	if (bm_read_options(opt, &lo, NULL) || bm_style_resolve(&lo, &m->st, NULL)) m->bad = 1;
	m->opts = (lo.flags & BM_TEMPLATE ? BM_OPT_TEMPLATE : 0) | (lo.flags & BM_UNVERIFIED ? BM_OPT_UNVERIFIED : 0)
	        | (lo.dialect == BM_DB2 ? BM_OPT_DB2 : lo.dialect == BM_PG ? BM_OPT_PG : 0);
	m->today = lo.today;
	m->maxdepth = (int)(lo.max_nesting ? lo.max_nesting : DEFAULT_NESTING);
	m->maxexp = lo.max_expansion ? lo.max_expansion : DEFAULT_EXPANSION;
	m->eol = m->st.eol == BMS_EOL_LF ? "\n" : m->st.eol == BMS_EOL_CRLF ? "\r\n" : NULL;
	m->cancel = lo.cancel, m->cancel_ctx = lo.cancel_ctx;
	m->user = lo.alloc.realloc ? lo.alloc : (BmAlloc){ std_realloc, NULL };
	m->al = (BmAlloc){ guard_realloc, &m->user };
	m->src = src, m->len = len;
}
/* the error a failed call reports */
static int code(const Bm *m) { return m->bad ? BM_EINVAL : m->toobig ? BM_ETOOBIG : m->canceled ? BM_ECANCELED : BM_ENOMEM; }

const char *bm_version(void) { return "0.5.4"; }

static void release(Bm *m, int keep_findings)
{
	m->al.realloc(m->al.ctx, m->t, 0);
	m->al.realloc(m->al.ctx, m->n, 0);
	if (!keep_findings) m->al.realloc(m->al.ctx, m->f, 0);
}

int bm_grow(Bm *m, void **pp, size_t *cap, size_t need, size_t size)
{
	size_t c = *cap ? *cap : 64;
	while (c < need) c *= 2;
	void *q = m->al.realloc(m->al.ctx, *pp, c * size);
	if (!q) { m->oom = 1; return 0; }
	*pp = q, *cap = c;
	return 1;
}

void bm_finding_fix(Bm *m, size_t at, int rule, const char *msg, const char *fix, int want, int have)
{
	if (m->st.sev[rule] == BMS_OFF) return;
	if (!GROW(m, m->f, m->nf, m->cf)) return;
	m->f[m->nf++] = (BmFinding){ at, rule, msg, fix, want, have };
}
void bm_finding(Bm *m, size_t at, int rule, const char *msg) { bm_finding_fix(m, at, rule, msg, NULL, -1, -1); }

/* lexes and parses; GROW leaves p NULL on failure, so the arrays are kept
   through temporaries */
/* the arrays grew by doubling: give back what the tokens and nodes do not use (a quarter of them, on average) */
static void trim(Bm *m)
{
	if (m->ct > m->nt && m->nt) { Tok *q = m->al.realloc(m->al.ctx, m->t, m->nt * sizeof *m->t); if (q) m->t = q, m->ct = m->nt; }
	if (m->cn > m->nn && m->nn) { Node *q = m->al.realloc(m->al.ctx, m->n, m->nn * sizeof *m->n); if (q) m->n = q, m->cn = m->nn; }
}
static int run(Bm *m)
{
	if (m->bad) return -1;
	if (m->len > UINT32_MAX - 1) { m->toobig = 1; return -1; }
	if (bm_lex(m) < 0 || m->oom) return -1;
	int r = bm_parse(m);
	trim(m);
	return r;
}
/* verify() frees the input's tokens and tree while it checks the output (the output's take their place in
   memory); they are lexed and parsed again, the same, when a failure needs them: 0 when they are there */
static int rebuild(Bm *m)
{
	if (m->t) return 0;
	size_t nt = m->nt, nn = m->nn, nf = m->nf;
	m->nt = m->nn = 0, m->ct = m->cn = 0;
	if (run(m)) return -1;
	m->nf = nf;   /* its findings are the ones it has */
	return m->nt == nt && m->nn == nn ? 0 : -1;
}

int bm_open(Bm *m, const char *src, size_t len, const BmOptions *opt)
{
	init(m, src, len, opt);
	return run(m) ? code(m) : 0;
}
void bm_close(Bm *m) { release(m, 0); }

static int statement_kind(int k)
{
	switch (k) {
	case N_QUERY_STMT: case N_INSERT: case N_UPDATE: case N_DELETE: case N_MERGE: case N_DECLARE:
	case N_DECLARE_CURSOR: case N_DECLARE_TABLE: case N_SET: case N_SET_OPTION: case N_EXEC: case N_RETURN:
	case N_THROW: case N_RAISERROR: case N_PRINT: case N_TRAN: case N_CURSOR_OP: case N_GOTO: case N_LABEL:
	case N_BREAK: case N_CONTINUE: case N_TRUNCATE: case N_WAITFOR: case N_USE: case N_GENERIC: case N_ERROR: case N_TPARAM:
	case N_FRAGMENT: case N_CLOSER:
		return 1;
	}
	return 0;
}

int bm_parse_stats(const char *src, size_t len, const BmOptions *opt, BmStats *st, BmFinding **findings, size_t *nfindings)
{
	Bm m;
	BmStats local;
	init(&m, src, len, opt);
	if (!st) st = &local;
	memset(st, 0, sizeof *st);
	int r = run(&m);
	if (!r) {
		for (size_t i = 0; i < m.nn; i++) {
			int k = m.n[i].kind;
			if (!statement_kind(k)) continue;
			st->statements++;
			if (k == N_ERROR) st->failed++;
			else if (k == N_GENERIC || k == N_SET_OPTION || k == N_TPARAM) st->generic++;
			else st->parsed++;
		}
		st->tokens = m.nt, st->nodes = m.nn;
	}
	/* on -1 nothing is the caller's: no findings come back (the same for every function here) */
	int keep = findings && nfindings && !r;
	if (findings) *findings = keep ? m.f : NULL;
	if (nfindings) *nfindings = keep ? m.nf : 0;
	int c = r ? code(&m) : 0;
	release(&m, keep);
	return c;
}

/* today as YYYYMMDD (UTC: a day early or late at a boundary does not matter) */
long bm_today(void)
{
	long long days = (long long)time(NULL) / 86400 + 719468;   /* civil_from_days (H. Hinnant) */
	long long era = days / 146097, doe = days - era * 146097;
	long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	long long doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
	long long d = doy - (153 * mp + 2) / 5 + 1, mo = mp < 10 ? mp + 3 : mp - 9, y = yoe + era * 400 + (mo <= 2);
	return (long)(y * 10000 + mo * 100 + d);
}

int bm_check(const char *src, size_t len, const BmOptions *opt, BmFinding **findings, size_t *nfindings, BmCheckStats *stats)
{
	Bm m;
	BmCheckStats local;
	init(&m, src, len, opt);
	if (!stats) stats = &local;
	memset(stats, 0, sizeof *stats);
	int r = run(&m);
	if (!r) r = bm_check_run(&m, stats);
	int keep = findings && nfindings && !r;
	if (findings) *findings = keep ? m.f : NULL;
	if (nfindings) *nfindings = keep ? m.nf : 0;
	int c = r ? code(&m) : 0;
	release(&m, keep);
	return c;
}

/* ---- formatting ---- */

/* b[0, n) is a[0, n) in the case the style gives class c (as written: a itself, compared before) */
static int recased(const Bm *m, int c, const char *a, const char *b, size_t n)
{
	int to = m->st.casing[c];
	if (to == BMS_AS_WRITTEN) return 0;
	for (size_t k = 0; k < n; k++) if (b[k] != bm_recase(a[k], to)) return 0;
	return 1;
}
/* the output token o is the input token i, up to the case the style gives words and whitespace ending a -- comment.
   i goes up from call to call; *set is the first SET option statement that does not end before it */
static int same_token(const Bm *m, size_t i, const Bm *v, size_t o, size_t *set)
{
	const Tok *a = &m->t[i], *b = &v->t[o];
	if (a->kind != b->kind) return 0;
	size_t an = a->e - a->s, bn = b->e - b->s;
	const char *as = m->src + a->s, *bs = v->src + b->s;
	if (a->kind == T_LCOMMENT) while (an > bn && (as[an - 1] == ' ' || as[an - 1] == '\t')) an--;
	if (an != bn) return 0;
	if (!memcmp(as, bs, an)) return 1;
	/* a case change only to the case the style gives a class of words, and only where the word is of that class,
	   judged without the case rule (tok.c): a known word, a built-in or @@ function, a word of a SET option
	   statement that is not part of a dotted name */
	unsigned dialect = m->opts & BM_OPT_DIALECT;
	if (a->kind == T_VAR)
		return an > 1 && as[1] == '@' && (m->st.casing[WC_FUNCTION] != BMS_UPPER || bm_builtin_variable(as, an)) && recased(m, WC_FUNCTION, as, bs, an);
	if (a->kind != T_WORD) return 0;
	if (bm_builtin_function(as, an) && recased(m, WC_FUNCTION, as, bs, an)) return 1;
	if (bm_builtin_type_in(as, an, dialect) && recased(m, WC_TYPE, as, bs, an)) return 1;
	if (!recased(m, WC_KEYWORD, as, bs, an)) return 0;
	if (bm_known_in(bm_word(as, an), dialect) || bm_builtin_function(as, an) || bm_builtin_type_in(as, an, dialect)) return 1;
	/* a MixedCase word is a name unless it is a word the style knows: the parser's role alone (a name it labelled a
	   keyword) does not allow changing it; all lower case or all capitals does, but to capitals (where a wrong label
	   would change the common lower-case name) only in the dialects that fold the case of names */
	int up = 0, lo = 0;
	for (size_t k = 0; k < an; k++) { if (as[k] >= 'A' && as[k] <= 'Z') up = 1; else if (as[k] >= 'a' && as[k] <= 'z') lo = 1; }
	if (up && lo) return 0;
	if (m->st.casing[WC_KEYWORD] == BMS_UPPER && bm_frame_word(m, i)) return 1;
	if (a->role == R_KEYWORD && (m->st.casing[WC_KEYWORD] != BMS_UPPER || dialect || bm_context_word(as, an))) return 1;
	if ((i && m->t[i - 1].kind == T_DOT) || (i + 1 < m->nt && m->t[i + 1].kind == T_DOT)) return 0;
	while (*set < m->nn && !(m->n[*set].kind == N_SET_OPTION && m->n[*set].z > i)) ++*set;
	return *set < m->nn && m->n[*set].a <= i;
}

/* the input byte of the output token at output byte b (the tokens are the same) */
static size_t input_at(const Bm *m, const Bm *v, size_t b)
{
	size_t t = 0;
	while (t < v->nt && v->t[t].e <= b) t++;
	return t < m->nt ? m->t[t].s : SIZE_MAX;
}

/* checks the output in v against the input in m; NULL when it passes, else
   why not, with *at the input byte the problem is at (SIZE_MAX: nowhere in
   particular) */
static const char *verify(Bm *m, Bm *v, const char *out, size_t outlen, size_t *at, int *oom, BmTest *test)
{
	*at = SIZE_MAX;
	if (run(v)) { *oom = v->oom; return "not formatted: the result does not lex"; }
	size_t n = m->nt < v->nt ? m->nt : v->nt, set = 0;
	for (size_t i = 0; i < n; i++)
		if (!same_token(m, i, v, i, &set)) { *at = m->t[i].s; return "not formatted: the tokens would change"; }
	if (m->nt != v->nt) { *at = n < m->nt ? m->t[n].s : SIZE_MAX; return "not formatted: the tokens would change"; }
	v->keep = m->keep;   /* the same tokens: the same ranges are kept as written */
	n = m->nn < v->nn ? m->nn : v->nn;
	for (size_t i = 0; i < n; i++) {
		const Node *a = &m->n[i], *b = &v->n[i];
		if (a->kind != b->kind || a->a != b->a || a->z != b->z || a->end != b->end) {
			*at = a->a < m->nt ? m->t[a->a].s : SIZE_MAX;
			return "not formatted: the syntax tree would change";
		}
	}
	if (m->nn != v->nn) return "not formatted: the syntax tree would change";
	/* the input's tokens and tree are not needed until something fails */
	m->al.realloc(m->al.ctx, m->t, 0), m->al.realloc(m->al.ctx, m->n, 0);
	m->t = NULL, m->n = NULL;
	/* formatting the result again gives the result */
	char *again = NULL;
	size_t again_n = 0;
	const char *fail = NULL;
	int r = bm_print(v, &again, &again_n, &fail);
	if (r < 0) { *oom = 1; return "out of memory"; }
	int same = r == 0 && again_n == outlen && (outlen == 0 || !memcmp(again, out, outlen));
	if (!same && r == 0) {
		size_t b = 0;
		while (b < again_n && b < outlen && again[b] == out[b]) b++;
		if (rebuild(m)) { v->al.realloc(v->al.ctx, again, 0); *oom = 1; return "out of memory"; }
		*at = input_at(m, v, b);
	}
	v->al.realloc(v->al.ctx, again, 0);
	if (!same) return "not formatted: formatting twice gives another text";
	/* the checker: no layout finding */
	BmCheckStats st;
	if (bm_check_run(v, &st)) { *oom = 1; return "out of memory"; }
	for (size_t i = 0; i < v->nf; i++) {
		int rule = v->f[i].rule;
		if (rule < BM_WHITESPACE || rule > BM_BREAK) continue;
		if (rebuild(m)) { *oom = 1; return "out of memory"; }
		*at = input_at(m, v, v->f[i].at);
		return v->f[i].msg;
	}
	if (test && test->fail) {
		size_t t = test->fail(test->ctx, v);
		if (t != SIZE_MAX) {
			if (rebuild(m)) { *oom = 1; return "out of memory"; }
			*at = t < m->nt ? m->t[t].s : SIZE_MAX;
			return "not formatted: a test failure";
		}
	}
	return NULL;
}

/* a node the formatter may keep as written: a statement */
static int keepable(int k)
{
	return (k >= N_QUERY_STMT && k <= N_ERROR && k != N_ROUTINE_PARAMS && k != N_ROUTINE_PARAM && k != N_EMPTY)
	    || k == N_FRAGMENT || k == N_CLOSER || k == N_TPARAM;
}
enum { MAX_TRIES = 48 };
typedef struct { size_t a, z; const char *why; } Kept;   /* tokens [a, z) kept as written */

/* token t is inside a statement below node i */
static int in_child(const Bm *m, size_t i, size_t t)
{
	for (size_t j = i + 1; j < m->n[i].end; j++)
		if (keepable(m->n[j].kind) && m->n[j].a <= t && t < m->n[j].z) return 1;
	return 0;
}

/* what to keep as written for a failure at token t: when t is one of a
   compound statement's own tokens (its header, begin, end), the run of them
   around t; then (t kept already) the innermost statement around it that is
   not kept whole; t alone when no statement holds it (a comment between
   statements). 0 when nothing is left to keep. */
static int keep_range(const Bm *m, const uint8_t *keep, size_t t, Kept *k)
{
	size_t inner = SIZE_MAX, outer_free = SIZE_MAX;
	for (size_t i = 0; i < m->nn; i++) {
		const Node *n = &m->n[i];
		if (t < n->a || t >= n->z) { if (n->end > i + 1) i = n->end - 1; continue; }
		if (!keepable(n->kind)) continue;
		inner = i;
		int all = 1;
		for (uint32_t j = n->a; j < n->z && all; j++) all = keep[j];
		if (!all) outer_free = i;   /* ends as the innermost one not kept whole */
	}
	if (inner == SIZE_MAX) {
		if (keep[t]) return 0;
		k->a = t, k->z = t + 1;
		return 1;
	}
	if (!keep[t]) {
		const Node *n = &m->n[inner];
		int compound = 0;
		for (size_t j = inner + 1; j < n->end && !compound; j++) compound = keepable(m->n[j].kind);
		if (compound) {
			size_t lo = t, hi = t + 1;
			while (lo > n->a && !keep[lo - 1] && !in_child(m, inner, lo - 1)) lo--;
			while (hi < n->z && !keep[hi] && !in_child(m, inner, hi)) hi++;
			k->a = lo, k->z = hi;
			return 1;
		}
	}
	if (outer_free == SIZE_MAX) return 0;
	k->a = m->n[outer_free].a, k->z = m->n[outer_free].z;
	return 1;
}

/* Formats; when the verification fails at a token, the range there is kept
   as written (keep_range, with an BM_FORMAT finding at its start) and the rest
   is formatted again. A failure that is nowhere in particular, too many, or a
   result that does not format to itself without the kept ranges (as a second
   call starts) keep the whole text. outer: check that last. */
static int format_run(const char *src, size_t len, const BmOptions *opt, char **out, size_t *outlen,
                      BmFinding **findings, size_t *nfindings, BmTest *test, int outer, const char *eol)
{
	Bm m;
	init(&m, src, len, opt);
	if (eol) m.eol = eol;
	unsigned opts = m.opts;
	*out = NULL, *outlen = 0, *findings = NULL, *nfindings = 0;
	int r = run(&m), oom = 0, tries = 0;
	const char *fail = NULL;
	size_t at = SIZE_MAX;
	char *o = NULL;
	size_t on = 0;
	uint8_t *keep = NULL;
	Kept kept[BM_MAX_KEPT];
	size_t nkept = 0;
	if (!r) for (size_t i = 0; i < m.nf; i++) if (m.f[i].rule == BM_ENCODING) fail = "not formatted: the text is not UTF-8";
	while (!r && !fail) {
		if (m.cancel && m.cancel(m.cancel_ctx)) { m.canceled = 1; r = -1; break; }
		int pr = bm_print(&m, &o, &on, &fail);
		if (pr < 0) { r = -1; break; }
		if (pr > 0) break;
		/* deep nesting indents every line: past 16 times the input (and a floor for small texts) the text is kept as written */
		if (on / (m.st.unit > 4 ? (size_t)(m.st.unit + 3) / 4 : 1) > (size_t)m.maxexp * len + 65536) { fail = "not formatted: the output would be more times the input than BmOptions.max_expansion allows"; break; }
		Bm v;
		init(&v, o, on, opt);
		if (eol) v.eol = eol;
		if (opts & BM_OPT_UNVERIFIED) { int vr = run(&v); if (!vr) bm_check_run(&v, &(BmCheckStats){ 0 }); oom = v.oom; }
		else fail = verify(&m, &v, o, on, &at, &oom, test);
		if (fail && !oom && rebuild(&m)) oom = 1;   /* a failure goes on with the input: its tokens and tree are back */
		if (oom) { release(&v, 0); r = -1; break; }
		if (!fail && nkept && outer) {
			/* a second call starts without the kept ranges: it must give the
			   result again (fmt is deterministic, so then fmt(fmt(x)) = fmt(x)) */
			char *o2;
			size_t on2, nf2;
			BmFinding *f2;
			if (format_run(o, on, opt, &o2, &on2, &f2, &nf2, test, 0, eol) < 0) { release(&v, 0); r = -1; break; }
			int same = on2 == on && !memcmp(o2, o, on);
			bm_free_text(&m.al, o2);
			bm_free_findings(&m.al, f2);
			if (!same) { release(&v, 0); fail = "not formatted: the statements kept as written do not settle"; at = SIZE_MAX; break; }
			/* the findings bm_check reports on the result, the kept ranges' too */
			release(&v, 0);
			init(&v, o, on, opt);
			if (eol) v.eol = eol;
			if (run(&v) || bm_check_run(&v, &(BmCheckStats){ 0 })) { release(&v, 0); r = -1; break; }
		}
		if (!fail) {
			/* the ranges kept as written, at their start in the output */
			for (size_t i = 0; i < nkept; i++) bm_finding_fix(&v, kept[i].a < v.nt ? v.t[kept[i].a].s : 0, BM_FORMAT, kept[i].why, "lay it out by hand: the formatter could not change it safely", -1, -1);
			bm_sort_findings(&v);
			if (v.oom) { release(&v, 0); r = -1; break; }
			*out = o, *outlen = on, *findings = v.f, *nfindings = v.nf;
			o = NULL;
			if (test && outer) {
				test->whole = 0, test->nkept = nkept;
				for (size_t i = 0; i < nkept; i++) test->a[i] = kept[i].a, test->z[i] = kept[i].z;
			}
			release(&v, 1);
			m.al.realloc(m.al.ctx, keep, 0);
			release(&m, 0);
			return 0;
		}
		release(&v, 0);
		m.al.realloc(m.al.ctx, o, 0), o = NULL;
		/* keep the range where it failed, and try again */
		if (at == SIZE_MAX) break;
		if (nkept == BM_MAX_KEPT || ++tries == MAX_TRIES) { fail = "not formatted: too many statements fail"; at = SIZE_MAX; break; }
		if (!keep) {
			keep = m.al.realloc(m.al.ctx, NULL, m.nt + 1);
			if (!keep) { r = -1; break; }
			memset(keep, 0, m.nt + 1);
			m.keep = keep;
		}
		size_t t = 0;
		while (t < m.nt && m.t[t].e <= at) t++;
		Kept k = { 0, 0, fail };
		if (t >= m.nt || !keep_range(&m, keep, t, &k)) break;
		/* what was kept inside it before: this one replaces it */
		size_t w = 0;
		for (size_t i = 0; i < nkept; i++)
			if (!(kept[i].a >= k.a && kept[i].z <= k.z)) kept[w++] = kept[i];
		nkept = w;
		kept[nkept++] = k;
		for (size_t j = k.a; j < k.z; j++) keep[j] = 1;
		fail = NULL, at = SIZE_MAX;
	}
	/* the text is kept as written, so the input's tokens and tree are needed again: a way out of the loop
	   after verify() passed (the kept statements that do not settle) left them freed */
	if (!r && rebuild(&m)) r = -1;
	m.al.realloc(m.al.ctx, o, 0);
	m.al.realloc(m.al.ctx, keep, 0);
	m.keep = NULL;
	if (r) { int c = code(&m); release(&m, 0); return c; }
	/* kept as written: the input's findings, and why */
	if (test && outer) test->whole = 1, test->nkept = 0;
	bm_finding_fix(&m, at == SIZE_MAX ? 0 : at, BM_FORMAT, fail, "lay it out by hand: the formatter could not change it safely", -1, -1);
	BmCheckStats st;
	r = bm_check_run(&m, &st);
	char *copy = m.al.realloc(m.al.ctx, NULL, len + 1);
	if (!copy || r) { int c = code(&m); m.al.realloc(m.al.ctx, copy, 0); release(&m, 0); return c; }
	if (len) memcpy(copy, src, len);
	copy[len] = 0;   /* NUL-terminated, like every result */
	*out = copy, *outlen = len, *findings = m.f, *nfindings = m.nf;
	release(&m, 1);
	return 0;
}

/* ---- formatting a large T-SQL text batch by batch ----
   A text of GO-separated batches is formatted a group of batches at a time, each with its own tokens, tree
   and verification, so the memory is that of the largest group and not of the text. GO is a hard stop of the
   parser (a statement never crosses it) and a top-level statement starts at column 0. A group ends with the
   line of its last GO (what stands before a GO is placed by what follows it); blank lines after a GO are
   one blank line at most, so the next group starts with at most one. Anything unusual (a template, another
   dialect, a `fmt:` directive, a lone CR or mixed line breaks, a group with a problem or kept as written)
   takes the whole-text path, which gives the same result by construction; tools/chunkdiff.c compares the
   two. */
size_t bm_chunked_calls;   /* the calls done in pieces: tests count them */
size_t bm_chunk_min = 262144;   /* a group has at least this many bytes (tests lower it); a text under twice that: whole */

typedef size_t Cut[2];   /* a group ends at [0]; the next one starts at [1] (the blank lines after a GO beyond one are dropped) */

/* the cuts of the text, after the line of a GO. 1 when the text is not for pieces, < 0 an error (*err) */
static int chunk_cuts(const char *src, size_t len, const BmOptions *opt, Cut **cuts, size_t *ncuts, const char **eol, int *err)
{
	*cuts = NULL, *ncuts = 0, *err = 0;
	if (opt && (opt->flags & BM_TEMPLATE)) return 1;
	if (opt && opt->dialect != BM_TSQL) return 1;
	if (len < 2 * bm_chunk_min || len < 2) return 1;
	size_t crlf = 0, lf = 0;
	for (size_t i = 0; i < len; i++) {
		if (src[i] == '\r') { if (i + 1 >= len || src[i + 1] != '\n') return 1; }
		else if (src[i] == '\n') { if (i && src[i - 1] == '\r') crlf++; else lf++; }
		else if (src[i] == 'f' && i + 4 <= len && !memcmp(src + i, "fmt:", 4)) return 1;
	}
	if (crlf && lf) return 1;
	*eol = crlf ? "\r\n" : "\n";
	Bm g;
	init(&g, src, len, opt);
	if (g.bad || len > UINT32_MAX - 1) return 1;
	if (g.eol) *eol = g.eol;
	if (bm_lex(&g) < 0 || g.oom) { *err = g.oom ? BM_ENOMEM : code(&g); release(&g, 0); return -1; }
	size_t cap = 0, start = 0;
	for (size_t t = 0; t < g.nt; t++) {
		if (g.t[t].kind != T_GO) continue;
		/* the end of the GO's line: the tokens on it (a comment) are in the group; one that goes on is not cut */
		size_t u = t + 1, e = g.t[t].e;
		int whole = 1;
		for (;; u++) {
			size_t next = u < g.nt ? g.t[u].s : len;
			size_t k = e;
			while (k < next && src[k] != '\n') k++;
			if (k < next) { e = k + 1; break; }   /* the line ends before the next token */
			if (u >= g.nt) { whole = 0; break; }   /* no line break after the GO */
			for (k = g.t[u].s; k < g.t[u].e; k++) if (src[k] == '\n') { whole = 0; break; }   /* a token over the line's end */
			if (!whole) break;
			e = g.t[u].e;
		}
		if (!whole || e <= start || e - start < bm_chunk_min || e >= len) continue;
		/* the next group starts at the last blank line before its first token (the last ones, as many as the style allows) */
		size_t p = e, line = e, blank[3] = { e, e, e }, nb = 0;   /* line: the start of the line p is on; blank: the starts of the last blank lines, the latest first */
		while (p < len && (src[p] == ' ' || src[p] == '\t' || src[p] == '\r' || src[p] == '\n')) {
			if (src[p] == '\n') blank[2] = blank[1], blank[1] = blank[0], blank[0] = line, nb++, line = p + 1;
			p++;
		}
		size_t a = nb ? blank[(nb < g.st.max_blank ? nb : g.st.max_blank) - 1] : e;
		if (p >= len) continue;   /* nothing after the GO but blank lines: they stay with the end of the text */
		if (!GROW(&g, *cuts, *ncuts, cap)) { *err = BM_ENOMEM; g.al.realloc(g.al.ctx, *cuts, 0); *cuts = NULL; *ncuts = 0; release(&g, 0); return -1; }
		(*cuts)[*ncuts][0] = e, (*cuts)[*ncuts][1] = a;
		(*ncuts)++;
		start = e;
	}
	release(&g, 0);
	return *ncuts ? 0 : 1;
}

/* 0: done (*out, *findings); 1: not for pieces or something unusual, nothing allocated: the whole-text path;
   < 0: an error code */
static int format_chunked(const char *src, size_t len, const BmOptions *opt, char **out, size_t *outlen,
                          BmFinding **findings, size_t *nfindings)
{
	Cut *cuts;
	size_t ncuts;
	const char *eol = "\n";
	int err;
	int r = chunk_cuts(src, len, opt, &cuts, &ncuts, &eol, &err);
	if (r) return r < 0 ? err : 1;
	Bm g;   /* the allocator and the limits of the call */
	init(&g, src, len, opt);
	char *buf = NULL;
	size_t bn = 0, bc = 0;
	BmFinding *fs = NULL;
	size_t nf = 0, cf = 0;
	int res = 0;
	for (size_t k = 0; k <= ncuts && !res; k++) {
		size_t a = k ? cuts[k - 1][1] : 0, z = k < ncuts ? cuts[k][0] : len;
		char *o = NULL;
		size_t on = 0, pn = 0;
		BmFinding *pf = NULL;
		int pr = format_run(src + a, z - a, opt, &o, &on, &pf, &pn, NULL, 1, eol);
		if (pr < 0) { res = pr; break; }
		for (size_t i = 0; i < pn && !res; i++) if (pf[i].rule < BM_WHITESPACE) res = 1;   /* a problem: the whole text decides */
		if (!res && bn + on + 1 > bc && !bm_grow(&g, (void **)&buf, &bc, bn + on + 1, 1)) res = BM_ENOMEM;   /* room for the NUL too */
		if (!res) {
			memcpy(buf + bn, o, on);
			for (size_t i = 0; i < pn && !res; i++) {
				if (!GROW(&g, fs, nf, cf)) { res = BM_ENOMEM; break; }
				fs[nf] = pf[i], fs[nf].at += bn, nf++;
			}
			bn += on;
		}
		g.al.realloc(g.al.ctx, o, 0);
		bm_free_findings(&g.al, pf);
		if (k < ncuts && !res && g.cancel && g.cancel(g.cancel_ctx)) { g.canceled = 1; res = BM_ECANCELED; }
	}
	g.al.realloc(g.al.ctx, cuts, 0);
	if (res) {
		g.al.realloc(g.al.ctx, buf, 0);
		g.al.realloc(g.al.ctx, fs, 0);
		return res;
	}
	buf[bn] = 0;
	bm_chunked_calls++;
	*out = buf, *outlen = bn, *findings = fs, *nfindings = nf;
	return 0;
}

/* the findings are optional: a caller that passes none gets none to free */
static int format_findings(const char *src, size_t len, const BmOptions *opt, char **out, size_t *outlen,
                           BmFinding **findings, size_t *nfindings, BmTest *test)
{
	BmFinding *lf = NULL;
	size_t ln = 0;
	char *lo = NULL;
	size_t lon = 0;
	if (!out) out = &lo;
	if (!outlen) outlen = &lon;
	*out = NULL, *outlen = 0;
	int r = test ? 1 : format_chunked(src, len, opt, out, outlen, &lf, &ln);
	if (r == 1) r = format_run(src, len, opt, out, outlen, &lf, &ln, test, 1, NULL);
	if (findings && nfindings) *findings = lf, *nfindings = ln;
	else {
		bm_free_findings(opt ? &opt->alloc : NULL, lf);
		if (findings) *findings = NULL;
		if (nfindings) *nfindings = 0;
	}
	return r;
}
int bm_format(const char *src, size_t len, const BmOptions *opt, char **out, size_t *outlen,
              BmFinding **findings, size_t *nfindings)
{
	return format_findings(src, len, opt, out, outlen, findings, nfindings, NULL);
}
int bm_format_test(const char *src, size_t len, const BmOptions *opt, char **out, size_t *outlen,
                   BmFinding **findings, size_t *nfindings, BmTest *test)
{
	return format_findings(src, len, opt, out, outlen, findings, nfindings, test);
}

void bm_free_text(const BmAlloc *al, char *text)
{
	if (al && al->realloc) al->realloc(al->ctx, text, 0);
	else free(text);
}

void bm_free_findings(const BmAlloc *al, BmFinding *f)
{
	if (!f) return;
	if (al && al->realloc) al->realloc(al->ctx, f, 0);
	else free(f);
}

int bm_dump_tree(const char *src, size_t len, const BmOptions *opt, void (*out)(void *, const char *, size_t), void *ctx)
{
	Bm m;
	init(&m, src, len, opt);
	int r = run(&m);
	if (!r) {
		/* depth from the subtree ends */
		size_t stack[512], sp = 0;
		for (size_t i = 0; i < m.nn; i++) {
			while (sp && stack[sp - 1] <= i) sp--;
			const Node *n = &m.n[i];
			char line[160];
			size_t k = 0;
			for (size_t d = 0; d < sp && k < 40; d++) line[k++] = ' ', line[k++] = ' ';
			const char *nm = bm_node_name(n->kind);
			size_t nl = strlen(nm);
			memcpy(line + k, nm, nl), k += nl;
			if (n->flags & NF_ERROR) memcpy(line + k, " !", 2), k += 2;
			if (n->flags & NF_TEMPLATE) memcpy(line + k, " T", 2), k += 2;
			line[k++] = ' ', line[k++] = '|', line[k++] = ' ';
			if (n->z > n->a) {
				size_t s = m.t[n->a].s, e = m.t[n->z - 1].e;
				for (size_t j = s; j < e && k < sizeof line - 2; j++) line[k++] = src[j] == '\n' || src[j] == '\r' || src[j] == '\t' ? ' ' : src[j];
			}
			line[k++] = '\n';
			out(ctx, line, k);
			if (sp < 512) stack[sp++] = n->end;
		}
		for (size_t i = 0; i < m.nf; i++) {
			char line[160];
			size_t at = m.f[i].at, ln = 1;
			for (size_t j = 0; j < at; j++) ln += src[j] == '\n';
			int k = 0;
			const char *msg = m.f[i].msg;
			k = (int)strlen("finding line ");
			memcpy(line, "finding line ", (size_t)k);
			char num[24]; int nn = 0;
			do num[nn++] = (char)('0' + ln % 10); while (ln /= 10);
			while (nn) line[k++] = num[--nn];
			line[k++] = ':', line[k++] = ' ';
			size_t ml = strlen(msg);
			if (ml > 120) ml = 120;
			memcpy(line + k, msg, ml), k += (int)ml;
			line[k++] = '\n';
			out(ctx, line, (size_t)k);
		}
	}
	int c = r ? code(&m) : 0;
	release(&m, 0);
	return c;
}

/* ---- for editors ---- */

int bm_edit(const char *src, size_t len, const char *out, size_t outlen, const BmOptions *opt,
            size_t *a, size_t *z, size_t *oa, size_t *oz)
{
	Bm m, v;
	init(&m, src, len, opt);
	init(&v, out, outlen, opt);
	int toobig = len > UINT32_MAX - 1 || outlen > UINT32_MAX - 1;
	int r = m.bad || toobig || bm_lex(&m) < 0 || m.oom || bm_lex(&v) < 0 || v.oom ? -1 : 0;
	size_t ia = 0, ib = len, ja = 0, jb = outlen;
	if (*a > len) *a = len;   /* a range past the text is the end of it; a backwards one is empty */
	if (*z > len) *z = len;
	if (*z < *a) *z = *a;
	if (!r && m.nt == v.nt) {
		/* tokens starting in [*a, *z): from the end of the token before
		   the first of them to the end of the last, or to the end of the
		   text when they run to it */
		size_t i0 = 0, i1;
		while (i0 < m.nt && m.t[i0].s < *a) i0++;
		for (i1 = i0; i1 < m.nt && m.t[i1].s < *z; i1++) ;
		if (i0) ia = m.t[i0 - 1].e, ja = v.t[i0 - 1].e;
		if (i1 < m.nt || *z < len) {
			if (i1 > i0) ib = m.t[i1 - 1].e, jb = v.t[i1 - 1].e;
			else ib = ia, jb = ja;
		}
	}
	/* the smallest edit: drop the bytes both ends share */
	while (ia < ib && ja < jb && src[ia] == out[ja]) ia++, ja++;
	while (ib > ia && jb > ja && src[ib - 1] == out[jb - 1]) ib--, jb--;
	if (!r) *a = ia, *z = ib, *oa = ja, *oz = jb;
	int c = r ? (m.bad ? BM_EINVAL : toobig ? BM_ETOOBIG : BM_ENOMEM) : 0;
	release(&m, 0);
	release(&v, 0);
	return c;
}

int bm_statements(const char *src, size_t len, const BmOptions *opt, size_t (**spans)[2], size_t *nspans)
{
	Bm m;
	init(&m, src, len, opt);
	size_t (*s)[2] = NULL, n = 0, cap = 0;
	int r = run(&m);
	for (size_t i = 0; !r && i < m.nn; i++) {
		const Node *nd = &m.n[i];
		if (!statement_kind(nd->kind) || nd->z <= nd->a) continue;
		if (!GROW(&m, s, n, cap)) { r = -1; break; }
		s[n][0] = m.t[nd->a].s, s[n][1] = m.t[nd->z - 1].e, n++;
		i = nd->end - 1;   /* none inside another */
	}
	if (r) m.al.realloc(m.al.ctx, s, 0), s = NULL, n = 0;
	*spans = s, *nspans = n;
	int c = r ? code(&m) : 0;
	release(&m, 0);
	return c;
}

void bm_free_spans(const BmAlloc *al, size_t (*spans)[2])
{
	if (al && al->realloc) al->realloc(al->ctx, spans, 0);
	else free(spans);
}
