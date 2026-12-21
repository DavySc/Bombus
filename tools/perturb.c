/* perturb: the normal-form test of the guarantee (README, guarantee 4).

   perturb [-t] [--db2|--pg] [--set KEY=VALUE[,..] | --styles] [-n ROUNDS] [-s SEED] [-o DIR] < LIST

   For each path in LIST: O = fmt(I) (skipped when the text is kept as
   written). Each round builds P, a random perturbation of O that keeps the
   author's choices, and requires fmt(P) = O. The perturbations:
   - gap:     a gap between two tokens on a line widened to 2 or 3 spaces or a tab;
   - indent:  a line a rule places moved, with the lines that continue it (they
              move as far as the line above them);
   - trail:   whitespace at the end of a line (also inside a -- comment);
   - blank:   a run of blank lines made longer, blank lines where none may be;
   - case:    keywords and built-in functions in the other case than the style's;
   - eol:     line endings other than the first line's;
   - break:   a line break the checker calls uncalled-for (one per round, in
              some rounds), a comma moved to the start of the next line.
   --styles: each file has a random valid style of its own.
   A failure prints the path, the round's seed and the first line where fmt(P)
   and O differ; -o DIR also writes P there. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "opts.h"

static char *slurp(const char *path, size_t *n)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	size_t cap = 1 << 16, len = 0;   /* a read loop: ftell is no size for a pipe or a directory */
	char *b = malloc(cap + 1);
	while (b) {
		size_t k = fread(b + len, 1, cap - len, f);
		len += k;
		if (len < cap) break;
		char *nb = realloc(b, (cap *= 2) + 1);
		if (!nb) { free(b); b = NULL; }
		else b = nb;
	}
	if (b && ferror(f)) { free(b); b = NULL; }
	fclose(f);
	if (!b) return NULL;
	b[len] = 0;
	*n = len;
	return b;
}

static uint64_t rng;
static uint32_t rnd(uint32_t n)
{
	rng ^= rng << 13, rng ^= rng >> 7, rng ^= rng << 17;
	return n ? (uint32_t)(rng % n) : 0;
}
static int chance(int percent) { return (int)rnd(100) < percent; }

typedef struct { char *b; size_t n, cap; } Buf;
static void put(Buf *o, const char *s, size_t n)
{
	if (o->n + n + 1 > o->cap) {
		o->cap = (o->n + n + 1) * 2;
		o->b = realloc(o->b, o->cap);
		if (!o->b) { fprintf(stderr, "out of memory\n"); exit(2); }
	}
	memcpy(o->b + o->n, s, n);
	o->n += n;
}
static void spaces(Buf *o, int n) { while (n-- > 0) put(o, " ", 1); }

static int is_comment_kind(int k) { return k == T_LCOMMENT || k == T_BCOMMENT; }

/* the formatted text, or NULL when it was kept as written */
static char *format(const char *s, size_t n, unsigned opts, size_t *on)
{
	char *o;
	BmFinding *f;
	size_t nf;
	if (bm_format(s, n, OPT(opts), &o, on, &f, &nf) < 0) { fprintf(stderr, "out of memory\n"); exit(2); }
	int kept = 0;
	for (size_t i = 0; i < nf; i++) kept |= f[i].rule == BM_FORMAT;
	bm_free_findings(NULL, f);
	if (kept) { bm_free_text(NULL, o); return NULL; }
	return o;
}

static void blank_sink(void *ctx, size_t t, int act, const char *why)
{
	(void)why;
	if (act == V_NO_BLANK) ((uint8_t *)ctx)[t] = 1;
}

/* a layout of O, and the facts the perturbations need */
typedef struct {
	Bm m;
	Facts f;
	Rel rel;
	uint8_t *brk, *nl;
	uint8_t *noblank;         /* per token: a blank line before it is not allowed */
	uint8_t *free_line;       /* per line-first token: its column is the rules' (a placed line, a comment before one) */
	const char *eol;
	int crlf;
} L;

static int placed(const L *l, size_t t)
{
	int md = l->f.mode[t];
	return l->m.t[t].kind != T_PARAM && l->rel.kind[t] != REL_NONE && (md == MODE_CHECK || md == MODE_GENERIC);
}

static int open_layout(L *l, const char *s, size_t n, unsigned opts)
{
	memset(l, 0, sizeof *l);
	if (bm_open(&l->m, s, n, OPT(opts)) || bm_facts(&l->m, &l->f)) return -1;
	Bm *m = &l->m;
	size_t nt = m->nt;
	l->brk = calloc(nt + 1, 1), l->nl = calloc(nt + 1, 1), l->noblank = calloc(nt + 1, 1);
	l->free_line = calloc(nt + 1, 1);
	if (!l->brk || !l->nl || !l->noblank || !l->free_line) return -1;
	for (size_t t = 0; t < nt; t++) {
		size_t k = 0;
		for (size_t b = t ? m->t[t - 1].e : 0; b < m->t[t].s; b++) k += s[b] == '\n';
		l->nl[t] = (uint8_t)(k > 255 ? 255 : k);
		l->brk[t] = t == 0 || k;
	}
	if (bm_relations(m, &l->f, l->brk, &l->rel)) return -1;
	/* where a blank line is not allowed: the blank rules on a layout with a
	   blank line in every single line break */
	uint8_t *nl2 = malloc(nt + 1);
	for (size_t t = 0; t < nt; t++) nl2[t] = l->nl[t] == 1 ? 2 : l->nl[t];
	Layout lay = { &l->f, nl2, l->brk, &l->rel };
	bm_blank_rules(m, &lay, blank_sink, l->noblank);
	free(nl2);
	/* free lines: a placed code line, a comment line placed by the code line
	   after it; any other line continues the line above */
	for (size_t t = 0; t < nt; t++) {
		l->free_line[t] = 0;
		if (!l->brk[t] || l->f.mode[t] == MODE_SKIP) continue;
		if (is_comment_kind(m->t[t].kind)) {
			size_t nx = t + 1;
			while (nx < nt && is_comment_kind(m->t[nx].kind)) nx++;
			l->free_line[t] = nx < nt && l->brk[nx] && (l->f.mode[nx] == MODE_CHECK || placed(l, nx)) && l->f.mode[t] == MODE_CHECK;
		} else l->free_line[t] = (uint8_t)placed(l, t);
	}
	const char *nlp = memchr(s, '\n', n);
	l->crlf = nlp && nlp > s && nlp[-1] == '\r';
	l->eol = l->crlf ? "\r\n" : "\n";
	return 0;
}
static void close_layout(L *l)
{
	if (l->rel.kind) bm_relations_free(&l->m, &l->rel);
	bm_facts_free(&l->m, &l->f);
	bm_close(&l->m);
	free(l->brk), free(l->nl), free(l->noblank), free(l->free_line);
}

/* the kinds a round uses */
enum { P_GAP = 1, P_INDENT = 2, P_TRAIL = 4, P_BLANK = 8, P_CASE = 16, P_EOL = 32 };

/* the output column after writing s[0, n) at column cur */
static unsigned tabw = 4;   /* the columns of a tab in the style */
static void set_tab(unsigned opts)
{
	BmOptions o;
	Style st;
	if (bm_read_options(OPT(opts), &o, NULL) || bm_style_resolve(&o, &st, NULL)) { fprintf(stderr, "perturb: the style is not valid\n"); exit(2); }
	tabw = st.tabw;
}
/* --styles: file number f has a random valid style of its own */
static void next_style(unsigned opts, uint64_t seed, size_t f)
{
	rng = (seed * 1000003u + f * 104729u) * 2654435761u + 1;
	opts_random(rnd);
	set_tab(opts);
}
static int32_t advance(int32_t cur, const char *s, size_t n) { return (int32_t)bm_col_after(s, n, (uint32_t)cur, tabw); }

/* the token a line starting with t continues, as the printer reads it: on the
   line of the code before t, the one with the largest column not past t's, or
   that line's first token */
static size_t reference(const L *l, size_t t)
{
	const Bm *m = &l->m;
	size_t q = t;
	while (q > 0 && is_comment_kind(m->t[q - 1].kind)) q--;
	if (q == 0) return SIZE_MAX;
	q--;
	uint32_t line = l->f.line[q], c = l->f.col[t];
	size_t first = q;
	for (size_t k = q + 1; k-- > 0 && l->f.line[k] == line; ) {
		first = k;
		if (l->f.col[k] <= c) return k;
	}
	return first;
}

/* P: O with the chosen kinds of change. Every line a rule does not place keeps
   its offset to the token it continues, so the author's choices stay. 1 when
   a line would start left of column 0 (the round is skipped). */
static int perturb(const L *l, const char *s, size_t n, unsigned kinds, Buf *o)
{
	const Bm *m = &l->m;
	size_t nt = m->nt;
	int32_t *nc = malloc((nt + 1) * sizeof *nc), cur = 0, kshift = 0;
	int bad = 0;
	size_t bom = n >= 3 && !memcmp(s, "\xEF\xBB\xBF", 3) ? 3 : 0;
	put(o, s, bom);
	int first_eol = 1;
	for (size_t t = 0; t < nt; t++) {
		size_t gs = t ? m->t[t - 1].e : bom, ge = m->t[t].s;
		int skip = l->f.mode[t] == MODE_SKIP || (t && l->f.mode[t - 1] == MODE_SKIP);
		if (bm_kept_start(m, &l->f, t)) {   /* a kept range moves as its line does (print.c) */
			size_t q = t;
			while (q > 0 && l->f.line[q - 1] == l->f.line[t]) q--;
			kshift = q < t ? nc[q] - (int32_t)l->f.col[q] : 0;
		}
		size_t ls = gs;   /* after the gap's last line break */
		for (size_t j = ge; j-- > gs; ) if (s[j] == '\n') { ls = j + 1; break; }
		if (skip && l->f.kept[t] && !bm_kept_start(m, &l->f, t) && ls > gs && kshift) {
			int32_t col = (int32_t)l->f.col[t] + kshift;
			if (col < 0) bad = 1, col = 0;
			put(o, s + gs, ls - gs);
			spaces(o, col);
			cur = col;
		} else if (skip) { put(o, s + gs, ge - gs); cur = advance(cur, s + gs, ge - gs); }
		else if (l->brk[t]) {
			int k = l->nl[t];
			if ((kinds & P_BLANK) && t && k == m->st.max_blank + 1 && chance(30)) k += 1 + (int)rnd(2);
			if ((kinds & P_BLANK) && t && k == 1 && l->noblank[t] && chance(30)) k += 1 + (int)rnd(2);
			for (int i = 0; i < k; i++) {
				if ((kinds & P_TRAIL) && chance(10)) put(o, rnd(2) ? " " : "\t", 1);
				if ((kinds & P_EOL) && !first_eol && chance(20)) put(o, l->crlf ? "\n" : "\r\n", l->crlf ? 1 : 2);
				else put(o, l->eol, strlen(l->eol));
				first_eol = 0;
			}
			int32_t col = (int32_t)l->f.col[t];
			if (l->free_line[t]) {
				if ((kinds & P_INDENT) && chance(30)) col += (int32_t)rnd((uint32_t)col + 7) - col;
			} else {
				size_t r = reference(l, t);
				if (r != SIZE_MAX) col += nc[r] - (int32_t)l->f.col[r];
			}
			if (col < 0) bad = 1, col = 0;
			if ((kinds & P_INDENT) && l->free_line[t] && chance(20)) {   /* the same column, with tabs */
				for (int32_t k = col / (int32_t)tabw; k > 0; k--) put(o, "\t", 1);
				spaces(o, col % (int32_t)tabw);
			} else spaces(o, col);
			cur = col;
		} else {
			int want = l->f.mode[t - 1] == MODE_CHECK && l->f.mode[t] == MODE_CHECK ? bm_want_gap(m, &l->f, l->brk, t - 1, t) : -1;
			if ((kinds & P_GAP) && want == 1 && chance(20)) {
				if (rnd(3) == 0) put(o, "\t", 1), cur = advance(cur, "\t", 1);
				else { int w = 2 + (int)rnd(2); spaces(o, w); cur += w; }
			} else { put(o, s + gs, ge - gs); cur = advance(cur, s + gs, ge - gs); }
		}
		nc[t] = cur;
		const Tok *k = &m->t[t];
		int upper = 0;
		if ((kinds & P_CASE) && l->f.mode[t] == MODE_CHECK && chance(30)) {
			if (k->kind == T_WORD && (k->role == R_KEYWORD || (k->role == R_FUNCTION && bm_builtin_function(s + k->s, k->e - k->s) && !(t && m->t[t - 1].kind == T_DOT)))) upper = 1;
			if (k->kind == T_VAR && k->e - k->s > 2 && s[k->s + 1] == '@') upper = 1;
			/* the other case than the style's, for a word the style recases (not one it leaves as written) */
			int to = upper ? bm_case_target(m, &l->f, t) : BMS_AS_WRITTEN;
			size_t wn = k->e - k->s;
			if (to == BMS_AS_WRITTEN) upper = 0;
			if (to == BMS_UPPER) {
				upper = k->kind == T_VAR ? bm_builtin_variable(s + k->s, wn) : (m->opts & BM_OPT_DIALECT) || bm_known_in(k->kw, 0) || bm_builtin_function(s + k->s, wn) || bm_context_word(s + k->s, wn);
				if (upper) upper = 2;
			}
		}
		if (upper) for (size_t b = k->s; b < k->e; b++) { char c = bm_recase(s[b], upper == 2 ? BMS_LOWER : BMS_UPPER); put(o, &c, 1); }
		else put(o, s + k->s, k->e - k->s);
		cur = advance(cur, s + k->s, k->e - k->s);
		if ((kinds & P_TRAIL) && k->kind == T_LCOMMENT && l->f.mode[t] != MODE_SKIP && chance(20)) put(o, "  ", 2);
	}
	size_t gs = nt ? m->t[nt - 1].e : bom;
	put(o, s + gs, n - gs);
	free(nc);
	return bad;
}

static const char *const join_msgs[] = {
	"a line break the style does not call for: join the lines",
	"a line break next to a comparison: keep it on one line",
	"a line break inside a dotted name: keep it on one line",
	"a line break before as: on the line of what it names",
	"the first condition on the line of its where/having/on",
	"then of a simple case: on its when's line",
	"a comma starting a line: at the end of the item before",
};

/* one line break the checker calls uncalled-for: before token t (inline) or a
   comma moved to the next line's start; 0 when the chosen site is not one */
static int break_site(const L *l, const char *s, size_t n, unsigned opts, Buf *o)
{
	const Bm *m = &l->m;
	size_t nt = m->nt;
	if (nt < 3) return 0;
	size_t t = 1 + rnd((uint32_t)(nt - 1));
	if (l->f.mode[t] != MODE_CHECK || l->f.mode[t - 1] != MODE_CHECK) return 0;
	o->n = 0;
	size_t at;   /* where the token the checker must name is in the perturbed text */
	int comma_ok = 1;
	if (!m->st.lead && m->t[t].kind == T_COMMA && t + 1 < nt && l->brk[t + 1] && l->f.col[t + 1] >= 2 && !is_comment_kind(m->t[t + 1].kind) && placed(l, t + 1)) {
		/* a, / b  ->  a / , b */
		put(o, s, m->t[t - 1].e);
		for (int k = 0; k < l->nl[t + 1]; k++) put(o, l->eol, strlen(l->eol));   /* blank lines stay */
		spaces(o, (int)l->f.col[t + 1] - 2);   /* b keeps its column */
		at = o->n;
		put(o, ", ", 2);
		put(o, s + m->t[t + 1].s, n - m->t[t + 1].s);
	} else if (!l->brk[t] && !is_comment_kind(m->t[t].kind) && !is_comment_kind(m->t[t - 1].kind)) {
		put(o, s, m->t[t - 1].e);
		put(o, l->eol, strlen(l->eol));
		/* the line starts where its token was: every token keeps its column,
		   so the lines below keep their offsets to it (their author's choice) */
		spaces(o, (int)l->f.col[t]);
		at = o->n;
		comma_ok = 0;   /* a break before a comma in an argument list is a wrap: moved, not joined */
		put(o, s + m->t[t].s, n - m->t[t].s);
	} else return 0;
	/* the checker must call it a join or a move, at that token */
	BmFinding *f;
	size_t nf;
	BmCheckStats st;
	if (bm_check(o->b, o->n, OPT(opts), &f, &nf, &st) < 0) exit(2);
	int ok = 0;
	for (size_t i = 0; i < nf; i++)
		for (size_t j = 0; j < sizeof join_msgs / sizeof *join_msgs; j++)
			if (!strcmp(f[i].msg, join_msgs[j]) && (comma_ok || j + 1 < sizeof join_msgs / sizeof *join_msgs)) ok |= f[i].at == at;
	bm_free_findings(NULL, f);
	return ok;
}

static void first_diff(const char *a, size_t an, const char *b, size_t bn)
{
	size_t i = 0, line = 1, ls = 0;
	while (i < an && i < bn && a[i] == b[i]) { if (a[i] == '\n') line++, ls = i + 1; i++; }
	size_t ae = ls, be = ls;
	while (ae < an && a[ae] != '\n' && ae - ls < 120) ae++;
	while (be < bn && b[be] != '\n' && be - ls < 120) be++;
	printf("    line %zu\n    want |%.*s\n    got  |%.*s\n", line, (int)(ae - ls), a + ls, (int)(be - ls), b + ls);
}

/* -k: the per-statement fallback. The verification is made to fail at a
   random token while it is formatted; the statement around it must be kept
   as written and the rest formatted (the result still verified). Counts how
   often more than one statement, or the whole text, is kept. */
static size_t fail_hook(void *ctx, const Bm *v)
{
	size_t t = *(const size_t *)ctx;
	return t < v->nt && !(v->keep && v->keep[t]) ? t : SIZE_MAX;
}
/* the column of byte s[at] when only whitespace is before it on its line, else -1 */
static long line_col(const char *s, size_t base, size_t at)
{
	size_t k = at;
	while (k > base && (s[k - 1] == ' ' || s[k - 1] == '\t')) k--;
	return k == base || s[k - 1] == '\n' ? (long)bm_col_after(s + k, at - k, 0, tabw) : -1;
}
/* the kept range in[is, ie) is o[os, oe) with only the whitespace that starts
   its lines changed: every line moved by the same amount d (none before
   column 0), d the move of its first line when it starts one */
static int moved_whole(const char *in, size_t is, size_t ie, const char *o, size_t os, size_t oe)
{
	long ic = line_col(in, 0, is), oc = line_col(o, 0, os), d = ic >= 0 && oc >= 0 ? oc - ic : 0;
	int have = ic >= 0 && oc >= 0;
	size_t i = is, j = os;
	while (i < ie && j < oe) {
		if (i > is && in[i - 1] == '\n' && o[j - 1] == '\n') {   /* a line in the range */
			size_t ki = 0, kj = 0;
			while (i + ki < ie && (in[i + ki] == ' ' || in[i + ki] == '\t')) ki++;
			while (j + kj < oe && (o[j + kj] == ' ' || o[j + kj] == '\t')) kj++;
			long wi = (long)bm_col_after(in + i, ki, 0, tabw), wj = (long)bm_col_after(o + j, kj, 0, tabw);   /* columns: a tab is not one */
			int blank = i + ki == ie || in[i + ki] == '\r' || in[i + ki] == '\n';   /* whitespace only: as written */
			if (blank && (ki != kj || memcmp(in + i, o + j, ki))) return 0;
			if (!have && !blank && wj > 0) d = wj - wi, have = 1;
			long want = have ? (wi + d < 0 ? 0 : wi + d) : 0;
			if ((ki != kj || memcmp(in + i, o + j, ki)) && wj != want) return 0;
			i += ki, j += kj;
			if (i == ie || j == oe) break;
		}
		if (in[i] != o[j]) return 0;
		i++, j++;
	}
	return i == ie && j == oe;
}
static int keep_stress(unsigned opts, int rounds, uint64_t seed, int styles)
{
	char path[4096];
	size_t files = 0, tried = 0, one = 0, more = 0, whole = 0, shown = 0, bad = 0, tokens = 0, kept_tokens = 0;
	while (fgets(path, sizeof path, stdin)) {
		path[strcspn(path, "\r\n")] = 0;
		if (!*path) continue;
		size_t n;
		char *in = slurp(path, &n);
		if (!in) { fprintf(stderr, "unreadable: %s\n", path); continue; }
		files++;
		if (styles) next_style(opts, seed, files);
		Bm m;
		if (bm_open(&m, in, n, OPT(opts)) || !m.nt) { bm_close(&m); free(in); continue; }
		for (int r = 0; r < rounds; r++) {
			rng = (seed * 1000003u + files * 7919u + (uint64_t)r) * 2654435761u + 1;
			size_t fail_token = rnd((uint32_t)m.nt);
			BmTest test = { fail_hook, &fail_token, 0, 0, { 0 }, { 0 } };
			char *o;
			size_t on, nf, nformat = 0;
			BmFinding *f;
			if (bm_format_test(in, n, OPT(opts), &o, &on, &f, &nf, &test) < 0) { fprintf(stderr, "out of memory: %s\n", path); return 2; }
			for (size_t i = 0; i < nf; i++) nformat += f[i].rule == BM_FORMAT;
			tried++;
			tokens += m.nt;
			if (test.whole) whole++, kept_tokens += m.nt;
			else {
				if (test.nkept == 1) one++; else more++;
				/* each kept range is in the result byte for byte, up to its lines' move */
				Bm v;
				if (bm_open(&v, o, on, OPT(opts)) || v.nt != m.nt) { bad++; printf("BAD %s: the result does not lex to the same tokens\n", path); }
				else for (size_t i = 0; i < test.nkept; i++) {
					size_t a = test.a[i], z = test.z[i], is = m.t[a].s, ie = m.t[z - 1].e, os = v.t[a].s, oe = v.t[z - 1].e;
					kept_tokens += z - a;
					if (!moved_whole(in, is, ie, o, os, oe)) {
						bad++;
						printf("BAD %s: token %zu: kept range %zu..%zu changed\n--- in\n%.*s\n--- out\n%.*s\n---\n", path, fail_token, a, z,
						       (int)(ie - is < 400 ? ie - is : 400), in + is, (int)(oe - os < 400 ? oe - os : 400), o + os);
					}
				}
				bm_close(&v);
			}
			if ((test.whole || test.nkept != 1) && shown++ < 20) {
				printf("%s %s: token %zu (round %d): %zu format findings\n", test.whole ? "WHOLE" : "MORE", path, fail_token, r, nformat);
				for (size_t i = 0; i < nf; i++) if (f[i].rule == BM_FORMAT) printf("    at %zu: %s\n", f[i].at, f[i].msg);
			}
			bm_free_findings(NULL, f);
			bm_free_text(NULL, o);
		}
		bm_close(&m);
		free(in);
	}
	fprintf(stderr, "files %zu, forced failures %zu: one range kept %zu, more %zu, the whole text %zu; tokens kept %.2f%%; bad %zu\n",
	        files, tried, one, more, whole, tokens ? 100.0 * kept_tokens / tokens : 0, bad);
	return bad ? 1 : 0;
}

int main(int argc, char **argv)
{
	unsigned opts = 0;
	int rounds = 20;
	uint64_t seed = 1;
	const char *dir = NULL;
	int keep = 0, styles = 0;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-t")) opts |= BM_OPT_TEMPLATE;
		else if (!strcmp(argv[i], "--db2")) opts |= BM_OPT_DB2;
		else if (!strcmp(argv[i], "--styles")) styles = 1;
		else if (!strcmp(argv[i], "--set") && i + 1 < argc) { if (opts_set(argv[++i])) return 2; }
		else if (!strcmp(argv[i], "--pg")) opts |= BM_OPT_PG;
		else if (!strcmp(argv[i], "-k")) keep = 1;
		else if (!strcmp(argv[i], "-n") && i + 1 < argc) rounds = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-s") && i + 1 < argc) seed = strtoull(argv[++i], NULL, 10);
		else if (!strcmp(argv[i], "-o") && i + 1 < argc) dir = argv[++i];
		else { fprintf(stderr, "usage: perturb [-t] [-k] [-n ROUNDS] [-s SEED] [-o DIR] < LIST\n"); return 2; }
	}
	set_tab(opts);
	if (keep) return keep_stress(opts, rounds, seed, styles);
	char path[4096];
	size_t files = 0, skipped = 0, tried = 0, failed = 0, breaks = 0, fails_by_kind[8] = { 0 };
	static const char *const kind_names[] = { "gap", "indent", "trail", "blank", "case", "eol", "break" };
	while (fgets(path, sizeof path, stdin)) {
		path[strcspn(path, "\r\n")] = 0;
		if (!*path) continue;
		size_t n, on;
		char *in = slurp(path, &n);
		if (!in) { fprintf(stderr, "unreadable: %s\n", path); continue; }
		files++;
		if (styles) next_style(opts, seed, files);
		char *out = format(in, n, opts, &on);
		free(in);
		if (!out) { skipped++; continue; }
		L l;
		if (open_layout(&l, out, on, opts)) { fprintf(stderr, "cannot parse the output: %s\n", path); return 2; }
		Buf p = { 0 };
		int file_failed = 0;
		for (int r = 0; r < rounds && !file_failed; r++) {
			uint64_t round_seed = seed * 1000003u + files * 7919u + (uint64_t)r;
			rng = round_seed * 2654435761u + 1;
			unsigned kinds;
			int kind_ix;
			if (r == 6 || (r > 6 && r % 3 == 0)) {   /* a break round */
				int ok = 0;
				for (int tries = 0; tries < 40 && !ok; tries++) ok = break_site(&l, out, on, opts, &p);
				if (!ok) continue;
				kinds = 0, kind_ix = 6, breaks++;
			} else {
				kind_ix = r < 6 ? r : 7;
				kinds = r < 6 ? 1u << r : 0x3F;   /* each kind alone first, then all together */
				p.n = 0;
				if (perturb(&l, out, on, kinds, &p)) continue;
			}
			tried++;
			size_t fn;
			char *f = format(p.b, p.n, opts, &fn);
			if (f && fn == on && !memcmp(f, out, on)) { bm_free_text(NULL, f); continue; }
			failed++, file_failed = 1;
			if (kind_ix < 8) fails_by_kind[kind_ix]++;
			printf("FAIL %s: round %d (seed %llu), %s%s\n", path, r, (unsigned long long)seed,
			       kind_ix < 7 ? kind_names[kind_ix] : "all kinds", f ? "" : ": kept as written");
			if (styles) printf("    --set %s\n", opts_text);
			if (f) first_diff(out, on, f, fn);
			if (dir) {
				const char *base = path + strlen(path);
				while (base > path && base[-1] != '/' && base[-1] != '\\') base--;
				char op[4096];
				snprintf(op, sizeof op, "%s/%s.r%d", dir, base, r);
				FILE *w = fopen(op, "wb");
				if (w) fwrite(p.b, 1, p.n, w), fclose(w);
			}
			bm_free_text(NULL, f);
		}
		free(p.b);
		close_layout(&l);
		bm_free_text(NULL, out);
	}
	fprintf(stderr, "files %zu (kept as written %zu), perturbations %zu (break sites %zu), failed %zu\n", files, skipped, tried, breaks, failed);
	for (int k = 0; k < 8; k++) if (fails_by_kind[k]) fprintf(stderr, "  %-10s %zu\n", k < 7 ? kind_names[k] : "all kinds", fails_by_kind[k]);
	return failed ? 1 : 0;
}
