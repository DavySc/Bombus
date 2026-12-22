/* A style from examples (bm_infer).

   The checker says how many places of a text are not in a style, so the style of an example is the one it has
   the fewest findings in.  The tokens and the tree do not depend on the style: each example is parsed once and
   checked again per candidate.  The indentation findings compare a line with the column its anchor really has, so
   one wrong option does not drown the others: every option can be judged almost by itself.

   Fewest findings is not enough for the options with a value that allows everything (keyword-case = keep, a list
   as written): that value never has a finding.  Those take the strict value when the examples keep to it, but for
   a few places (permissive()). */
#include <string.h>
#include "bm.h"

typedef struct {
	Bm *m;                /* the examples, parsed */
	size_t n;
	BmOptions opt;        /* with .style = &s */
	BmStyle s;            /* the candidate */
	const BmAlloc *al;    /* the call's */
	int err;
	size_t nopt;
	int look;             /* Style.infer: 1; 2: the same, and only the breaks count, for the options that say where a line breaks; 0: as a check */
} I;

/* the layout findings of the examples in the candidate style; vertical: the list kind (BMS_L_*) whose vertical
   lists are counted instead, or -1 */
static size_t cost(I *in, int vertical)
{
	Style st;
	size_t c = 0;
	if (in->err) return 0;
	if (bm_style_resolve(&in->opt, &st, NULL)) return SIZE_MAX / 2;
	st.infer = in->look != 0;
	if (vertical >= 0) st.vertical[vertical] = 2;
	for (int k = BM_LONG; k < BM_RULE_COUNT; k++) st.sev[k] = BMS_OFF;
	for (size_t i = 0; i < in->n; i++) {
		Bm *m = &in->m[i];
		m->st = st;
		m->eol = NULL;
		m->nf = 0;
		if (bm_check_run(m, &(BmCheckStats){ 0 })) { in->err = BM_ENOMEM; return 0; }
		for (size_t k = 0; k < m->nf; k++) c += m->f[k].rule >= (in->look == 2 ? BM_BREAK : BM_WHITESPACE) && m->f[k].rule <= BM_BREAK;
		if (m->cancel && m->cancel(m->cancel_ctx)) { in->err = BM_ECANCELED; return 0; }
	}
	return c;
}

static size_t find(const I *in, const char *key)
{
	BmOptionInfo o;
	for (size_t i = 0; i < in->nopt; i++) { bm_option_info(i, &o); if (!strcmp(o.key, key)) return i; }
	return SIZE_MAX;
}
/* the k-th value of an option as text, 0 past the last */
static int nth(const BmOptionInfo *o, size_t k, char v[8])
{
	if (o->values) {
		for (size_t i = 0; i <= k; i++) if (!o->values[i]) return 0;
		return 1;
	}
	int x = o->min + (int)k;
	if (x > o->max) return 0;
	size_t n = 0;
	if (x >= 10) v[n++] = (char)('0' + x / 10);
	v[n++] = (char)('0' + x % 10), v[n] = 0;
	return 1;
}
static const char *text(const BmOptionInfo *o, size_t k, char v[8]) { return !nth(o, k, v) ? NULL : o->values ? o->values[k] : v; }

static int is_break_option(const char *key) { return !strcmp(key, "comma") || !strcmp(key, "lists.first-item") || !strcmp(key, "joins.on") || !strncmp(key, "clauses.", 8); }
/* tries every value of option i and keeps the best; the preset's value, then the one it had, on a tie.  Returns the cost */
static size_t best_of(I *in, size_t i)
{
	BmOptionInfo o;
	bm_option_info(i, &o);
	BmStyle had = in->s, top = in->s;
	in->look = 1 + is_break_option(o.key);
	size_t c = cost(in, -1), k;
	char v[8];
	const char *t;
	bm_style_set(&in->s, o.key, o.preset, NULL);
	size_t p = cost(in, -1);
	if (p <= c) c = p, top = in->s;
	for (k = 0; (t = text(&o, k, v)) != NULL && !in->err; k++) {
		in->s = had;
		if (bm_style_set(&in->s, o.key, t, NULL)) continue;
		size_t x = cost(in, -1);
		if (x < c) c = x, top = in->s;
	}
	in->s = top, in->look = 1;
	return c;
}

/* the options judged by their findings, in the order they are tried */
static const char *const plain[] = {
	"lists.first-item", "comma", "joins.on", "align.conditions", "align.join-conditions", "align.join-on", "align.nested-join", "align.routine-parameters", "align.declare",
	"align.set", "align.comma-space", "align.leading-comma", "clauses.where", "clauses.set", "align.join", "align.ctes", "align.values", "blank-lines.max", NULL
};

/* tabs or spaces: what more lines are indented with (not those a column of spaces may align: and, or, on, a comma) */
static void indent_style(I *in, BmShown *shown)
{
	size_t n[2] = { 0, 0 };
	for (size_t i = 0; i < in->n; i++) {
		const Bm *m = &in->m[i];
		for (size_t t = 1; t < m->nt; t++) {
			size_t p = m->t[t].s, w = m->t[t].kind == T_WORD ? m->t[t].kw : 0;
			while (p > m->t[t - 1].e && (m->src[p - 1] == ' ' || m->src[p - 1] == '\t')) p--;
			if (p == m->t[t].s || p <= m->t[t - 1].e || m->src[p - 1] != '\n') continue;
			if (m->src[p] == '\t') n[1]++;
			else if (m->t[t].kind != T_COMMA && w != K_and && w != K_or && w != K_on) n[0]++;
		}
	}
	int tab = n[1] > n[0];
	bm_style_set(&in->s, "indent.style", tab ? "tab" : "space", NULL);
	if (n[0] + n[1]) shown[find(in, "indent.style")] = (BmShown){ n[!tab] ? BM_SHOWN_MIXED : BM_SHOWN_YES, n[0] + n[1], n[!tab] };
}

/* an option with a value that allows everything: strict[] are its other values, from the one to prefer on.  The
   findings each strict value adds are the places against it; it wins when those are at most a fifth of what the
   others add (for a list: of the vertical lists there are), and there are at least `least` of those: a strict
   value changes what the author writes, so a place or two is not enough */
static void permissive(I *in, const char *key, const char *allow, const char *const *strict, size_t least, int list, BmShown *shown)
{
	BmStyle had = in->s;
	size_t i = find(in, key), add[2] = { 0, 0 }, n = 0;
	bm_style_set(&in->s, key, allow, NULL);
	size_t base = cost(in, -1);
	for (; n < 2 && strict[n]; n++) {
		bm_style_set(&in->s, key, strict[n], NULL);
		size_t c = cost(in, -1);
		add[n] = c > base ? c - base : 0;
	}
	if (list >= 0) {
		bm_style_set(&in->s, key, allow, NULL);
		size_t c = cost(in, list);
		add[1] = c > base ? c - base : 0;   /* the vertical lists speak for vertical */
	}
	in->s = had;
	size_t w = add[1] < add[0] && n > 1, lose = add[w], win = add[!w];   /* add[w] is what is against strict[w] */
	const char *v = allow;
	int how = BM_SHOWN_NO;
	if (win >= least && lose * 5 <= win) v = strict[w], how = lose ? BM_SHOWN_MIXED : BM_SHOWN_YES;
	else if (lose) how = BM_SHOWN_MIXED;   /* both forms are there: as the author writes */
	if (how != BM_SHOWN_NO) bm_style_set(&in->s, key, v, NULL);
	if (shown) shown[i] = (BmShown){ how, win + lose, how == BM_SHOWN_MIXED ? lose : 0 };
}

/* the layout findings the last cost() saw, by place and rule, a SIZE_MAX after each example's */
typedef struct { size_t *k, n; } Places;
static size_t place_key(const BmFinding *f) { return f->at * BM_RULE_COUNT + (size_t)f->rule; }
static int is_layout(const BmFinding *f) { return f->rule >= BM_WHITESPACE && f->rule <= BM_BREAK; }
static Places places(I *in)
{
	Places p = { NULL, 0 };
	size_t n = in->n;
	for (size_t i = 0; i < in->n; i++) n += in->m[i].nf;
	p.k = in->al->realloc(in->al->ctx, NULL, (n + 1) * sizeof *p.k);
	if (!p.k) { in->err = BM_ENOMEM; return p; }
	for (size_t i = 0; i < in->n; i++) {
		for (size_t k = 0; k < in->m[i].nf; k++) if (is_layout(&in->m[i].f[k]) && (in->look != 2 || in->m[i].f[k].rule == BM_BREAK)) p.k[p.n++] = place_key(&in->m[i].f[k]);
		p.k[p.n++] = SIZE_MAX;
	}
	return p;
}
static size_t only_in(const Places *a, const Places *b)
{
	size_t c = 0;
	for (size_t i = 0, j = 0; i < a->n; ) {
		if (j >= b->n || a->k[i] < b->k[j]) c++, i++;
		else if (a->k[i] > b->k[j]) j++;
		else i++, j++;
	}
	return c;
}
/* what the examples say of option i at the value it has: against the value that comes closest, the places that are
   findings only there are for it, those that are findings only here are against it */
static BmShown evidence(I *in, size_t i)
{
	BmOptionInfo o;
	bm_option_info(i, &o);
	char v[8], cur[16];
	const char *t, *best = NULL;
	char bv[8];
	bm_style_get(&in->opt, i, cur, sizeof cur);
	in->look = 1 + is_break_option(o.key);
	BmStyle had = in->s;
	size_t c = cost(in, -1), next = SIZE_MAX, preset = c;
	Places here = places(in), there;
	for (size_t k = 0; (t = text(&o, k, v)) != NULL && !in->err; k++) {
		if (!strcmp(t, cur)) continue;
		in->s = had;
		if (bm_style_set(&in->s, o.key, t, NULL)) continue;
		size_t x = cost(in, -1);
		if (x < next) { next = x; if (o.values) best = t; else memcpy(bv, v, sizeof bv), best = bv; }
		if (!strcmp(t, o.preset)) preset = x;
	}
	if (next <= c && preset > c) next = preset, best = o.preset;   /* another value fits as well, but the preset's does not */
	BmShown r = { BM_SHOWN_NO, 0, 0 };
	if (next > c && best && !in->err) {
		in->s = had;
		bm_style_set(&in->s, o.key, best, NULL);
		cost(in, -1);
		there = places(in);
		if (!in->err) {
			size_t pro = only_in(&there, &here), con = only_in(&here, &there);
			r = (BmShown){ con ? BM_SHOWN_MIXED : BM_SHOWN_YES, pro + con, con };
		}
		in->al->realloc(in->al->ctx, there.k, 0);
	}
	in->al->realloc(in->al->ctx, here.k, 0);
	in->s = had, in->look = 1;
	return r;
}

static const char *get(I *in, const char *key, char v[16]) { bm_style_get(&in->opt, find(in, key), v, 16); return v; }
/* the examples do not show an option: a value that goes with what they do show, when that is not the preset's */
static void guess(I *in, const char *key, const char *value, BmShown *shown)
{
	size_t i = find(in, key);
	char v[16];
	if (shown[i].how != BM_SHOWN_NO || !strcmp(get(in, key, v), value) || bm_style_set(&in->s, key, value, NULL)) return;
	shown[i].how = BM_SHOWN_GUESSED;
}

/* one option after another until nothing gets better; width: indent.width too.  Returns the cost */
static size_t descend(I *in, int width)
{
	size_t last = SIZE_MAX;
	for (int round = 0; round < 4 && !in->err; round++) {
		size_t c = last;
		if (width) c = best_of(in, find(in, "indent.width"));
		for (size_t k = 0; plain[k] && !in->err; k++) c = best_of(in, find(in, plain[k]));
		if (c >= last) break;
		last = c;
	}
	return last;
}

static void search(I *in, BmShown *shown)
{
	indent_style(in, shown);
	size_t c = descend(in, 1);
	char w[16];
	if (c && !strcmp(get(in, "indent.style", w), "tab")) {
		/* the columns of a tab scale every other offset, so a wrong width settles: try each */
		BmStyle top = in->s;
		c = SIZE_MAX;
		for (const char *n = "48231567"; *n && !in->err; n++) {   /* the first of the best: the usual ones first */
			in->s = (BmStyle)BM_STYLE_INIT;
			bm_style_set(&in->s, "indent.style", "tab", NULL);
			bm_style_set(&in->s, "indent.width", (char[]){ *n, 0 }, NULL);
			size_t x = descend(in, 0);
			if (x < c) c = x, top = in->s;
		}
		in->s = top;
	}
	static const char *const cases[] = { "lower", "upper", NULL }, *const vertical[] = { "vertical", NULL }, *const then[] = { "own-line", "when-line", NULL };
	static const char *const words[] = { "keyword-case", "function-case", "type-case" };
	static const char *const lists[] = { "lists.select", "lists.group-by", "lists.order-by", "lists.declare", "lists.set", "lists.exec" };
	for (size_t k = 0; k < 3; k++) permissive(in, words[k], "keep", cases, 1, -1, shown);
	permissive(in, "case.then", "keep", then, 3, -1, shown);
	for (int k = 0; k <= BMS_L_EXEC; k++) permissive(in, lists[k], "keep", vertical, 3, k, shown);
	static const char *const blank[] = { "remove", NULL };
	permissive(in, "blank-lines.in-blocks", "keep", blank, 1, -1, shown);
	permissive(in, "blank-lines.in-queries", "keep", blank, 1, -1, shown);
	shown[find(in, "indent.width")] = evidence(in, find(in, "indent.width"));
	for (size_t k = 0; plain[k]; k++) shown[find(in, plain[k])] = evidence(in, find(in, plain[k]));

	char kw[16], unit[16], v[16];
	if (shown[find(in, "keyword-case")].how != BM_SHOWN_NO) {
		get(in, "keyword-case", kw);
		guess(in, "function-case", kw, shown);
		guess(in, "type-case", kw, shown);
	}
	/* conditions one indent in: a style of indents, not of alignment under words */
	if ((shown[find(in, "align.conditions")].how != BM_SHOWN_NO && !strcmp(get(in, "align.conditions", v), "indent"))
	    || (shown[find(in, "align.join-conditions")].how != BM_SHOWN_NO && !strcmp(get(in, "align.join-conditions", v), "indent"))) {
		guess(in, "align.conditions", "indent", shown);
		guess(in, "align.join-conditions", "indent", shown);
		get(in, "indent.width", unit);
		guess(in, "align.join-on", unit, shown);
		guess(in, "align.nested-join", unit, shown);
		guess(in, "align.routine-parameters", unit, shown);
	}
}

int bm_infer(const BmText *texts, size_t ntexts, const BmOptions *opt, BmStyle *style, BmShown *shown, BmInferStats *stats)
{
	I in = { 0 };
	BmInferStats local;
	if (!stats) stats = &local;
	memset(stats, 0, sizeof *stats);
	*style = (BmStyle)BM_STYLE_INIT;
	in.nopt = bm_option_count();
	if (shown) memset(shown, 0, in.nopt * sizeof *shown);
	int r = bm_read_options(opt, &in.opt, NULL);
	if (r) return r;
	in.s = *style, in.opt.style = &in.s, in.opt.tab_width = 0;   /* a tab is as wide as the style found says */
	Bm g;   /* the allocator of the call */
	if ((r = bm_open(&g, "", 0, &in.opt)) != 0) { bm_close(&g); return r; }
	in.al = &g.al;
	in.m = g.al.realloc(g.al.ctx, NULL, (ntexts + 1) * sizeof *in.m);
	BmShown *sh = g.al.realloc(g.al.ctx, NULL, in.nopt * sizeof *sh);
	if (!in.m || !sh) in.err = BM_ENOMEM;
	else memset(sh, 0, in.nopt * sizeof *sh);
	for (; in.n < ntexts && !in.err; in.n++) {
		Bm *m = &in.m[in.n];
		in.err = bm_open(m, texts[in.n].src, texts[in.n].len, &in.opt);
		stats->tokens += m->nt;
		for (size_t k = 0; k < m->nn; k++) stats->skipped += m->n[k].kind == N_ERROR;
	}
	if (!in.err) stats->preset_findings = cost(&in, -1);
	in.look = 1;
	if (!in.err) search(&in, sh);
	in.look = 0;   /* as bm_check says it */
	if (!in.err) stats->findings = cost(&in, -1);
	if (!in.err) {
		*style = in.s;
		if (shown) memcpy(shown, sh, in.nopt * sizeof *sh);
	} else memset(stats, 0, sizeof *stats);
	for (size_t i = 0; i < in.n; i++) bm_close(&in.m[i]);
	g.al.realloc(g.al.ctx, in.m, 0);
	g.al.realloc(g.al.ctx, sh, 0);
	bm_close(&g);
	return in.err;
}
