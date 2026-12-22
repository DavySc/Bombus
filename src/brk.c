/* The line-break and blank-line rules (spec/RULES.md N, L, C, B and the blank
   lines) as verdicts on a layout.

   A layout is where lines break: per token, the number of line breaks in the
   gap before it. The rules read it and report, per token, what the style wants
   of the gap before it: join it, move its break behind the token, cap its blank
   lines, or break it. The checker turns each verdict into a finding; the
   printer applies them to its break array until none is left. One source for
   both, so the printer's output satisfies the checker by construction (and the
   checker still verifies it).

   Verdicts come in two groups, for the printer's phases:
   - removals and moves (V_JOIN, V_MOVE, V_LEAD, V_BLANKS, V_NO_BLANK): breaks the style
     does not call for;
   - additions (V_BREAK) and the joins that follow an author's choice read on
     the same layout (V_JOIN_CHOICE: a then like the case's first then, the
     first assignment of a vertical set list on the set line).

   Template parameter lines keep their boundaries and a line comment keeps the
   break after it: no verdict is given on those gaps. */
#include <string.h>
#include "bm.h"

typedef struct {
	Bm *m;
	const Layout *l;
	const Facts *f;
	uint8_t *pl;              /* per input line: holds a template parameter */
	uint8_t *op;              /* per token: an and/or the condition rule starts a line with */
	uint32_t *cn, *cm;        /* prefix counts, index k+1: tokens <= k with a break before them / spanning lines */
	BmVerdict v;
	void *ctx;
} B;

static int is_comment_kind(int k) { return k == T_LCOMMENT || k == T_BCOMMENT; }
static size_t tlen(const Bm *m, size_t t) { return m->t[t].e - m->t[t].s; }
static int tkw(const Bm *m, size_t t) { return t < m->nt && m->t[t].kind == T_WORD ? m->t[t].kw : 0; }
static int is_op(const Bm *m, size_t t, const char *op) { return m->t[t].kind == T_OP && tlen(m, t) == strlen(op) && !memcmp(m->src + m->t[t].s, op, tlen(m, t)); }
static size_t next_sig(const Bm *m, size_t t) { while (t < m->nt && is_comment_kind(m->t[t].kind)) t++; return t; }
static size_t first_sig(const Bm *m, size_t i)
{
	size_t t = m->n[i].a;
	while (t < m->n[i].z && is_comment_kind(m->t[t].kind)) t++;
	return t;
}
static size_t prev_sig(const Bm *m, size_t t)
{
	while (t > 0 && is_comment_kind(m->t[t - 1].kind)) t--;
	return t > 0 ? t - 1 : SIZE_MAX;
}
static size_t last_sig(const Bm *m, size_t i)
{
	size_t t = m->n[i].z;
	while (t > m->n[i].a && is_comment_kind(m->t[t - 1].kind)) t--;
	return t > m->n[i].a ? t - 1 : m->n[i].a;
}
#define CHILDREN(ch, i) for (size_t ch = (i) + 1; ch < m->n[i].end; ch = m->n[ch].end)

static void verdict(B *b, size_t t, int act, const char *why) { b->v(b->ctx, t, act, why); }

/* a line break from the end of token a to the start of token z (a < z): in a
   gap after a up to z, or inside a token between them that spans lines */
static int break_after(const B *b, size_t a, size_t z)
{
	if (b->cn[z + 1] - b->cn[a + 1]) return 1;                 /* nl[k], k in (a, z] */
	return z > a + 1 && b->cm[z] - b->cm[a + 1];                /* MULTI[k], k in (a, z) */
}
/* a line break from the start of token a to the end of token z (a <= z) */
static int break_within(const B *b, size_t a, size_t z)
{
	return b->cn[z + 1] - b->cn[a + 1] || b->cm[z + 1] - b->cm[a];   /* nl[k], k in (a, z]; MULTI[k], k in [a, z] */
}
/* t comes after a line break: one lies between the token before it (comments
   skipped) and t */
static int on_new_line(const B *b, size_t t)
{
	size_t p = prev_sig(b->m, t);
	return p == SIZE_MAX || break_after(b, p, t);
}
static int spans_lines(const B *b, size_t i)
{
	const Bm *m = b->m;
	size_t f = first_sig(m, i), l = last_sig(m, i);
	return f < m->n[i].z && break_within(b, f, l);
}
/* the query an ORDER BY (OFFSET, ...) belongs to spans lines: from the query
   before it (its previous sibling) to the end of the clause */
static int query_spans_lines(const B *b, size_t i)
{
	const Bm *m = b->m;
	uint32_t q = b->f->prev[i];
	size_t f = q != UINT32_MAX ? first_sig(m, q) : first_sig(m, i), l = last_sig(m, i);
	return f < m->n[i].z && break_within(b, f, l);
}
/* a break at t is out of reach when t's line or the line before the break holds a
   template parameter (rule T: those lines keep their boundaries), or a line comment
   ends the line before t (joining would comment t out). Lines are the input's:
   the printer never moves a break at a parameter line, so they stay the same. */
static int fixed_break(const B *b, size_t t)
{
	const Bm *m = b->m;
	size_t p = prev_sig(m, t);
	for (size_t k = p == SIZE_MAX ? 0 : p + 1; k < t; k++) if (m->t[k].kind == T_LCOMMENT || (b->f->tf[k] & TF_MULTI)) return 1;
	return b->pl[b->f->line[t]] || (p != SIZE_MAX && b->pl[b->f->line[p]]);
}
/* ---- leading commas (Style.lead) ---- */

/* t, the item after the comma c, can start its line with the comma: nothing between or before them has to stay a line's end */
static int can_lead(const B *b, size_t c, size_t t)
{
	const Facts *f = b->f;
	return t < b->m->nt && f->mode[c] == MODE_CHECK && f->mode[t] == MODE_CHECK && !fixed_break(b, t) && !fixed_break(b, c);
}
/* the comma c parts items the rules place (not the author's wrap of an argument list) */
static int list_comma(const B *b, size_t c, size_t t)
{
	const uint8_t *kind = b->l->rel->kind;
	return t < b->m->nt && (kind[t] != REL_NONE || kind[c] != REL_NONE);
}
/* the word at t is a name go that would stand alone on its line (or with a number): there it ends a batch */
static int lone_go(const B *b, size_t t)
{
	const Bm *m = b->m;
	const uint8_t *brk = b->l->brk;
	const char *s = m->src + m->t[t].s;
	if ((m->opts & BM_OPT_DIALECT) == BM_OPT_PG || m->t[t].kind != T_WORD || tlen(m, t) != 2 || (s[0] | 32) != 'g' || (s[1] | 32) != 'o') return 0;
	size_t n = t + 1;
	if (n < m->nt && !brk[n] && m->t[n].kind == T_NUMBER) n++;
	return n >= m->nt || brk[n] || m->t[n].kind == T_LCOMMENT;
}
/* t starts a line; with leading commas, the comma before it does */
static void need_line(B *b, size_t t, const char *why)
{
	if (t >= b->m->nt) return;
	if (b->m->st.lead) {
		size_t c = prev_sig(b->m, t);
		if (c != SIZE_MAX && b->m->t[c].kind == T_COMMA && can_lead(b, c, t)) { if (on_new_line(b, t)) return; t = c; }   /* after the comma: V_LEAD moves the break */
	}
	if (b->f->mode[t] == MODE_CHECK && !on_new_line(b, t) && !fixed_break(b, t) && !lone_go(b, t)) verdict(b, t, V_BREAK, why);
}
/* a list over more lines: the item s after the comma p starts a line */
static void need_item(B *b, size_t p, size_t s, const char *why)
{
	if (p != SIZE_MAX && b->m->t[p].kind == T_COMMA && on_new_line(b, p) && !(b->m->st.lead && can_lead(b, p, s))) return;   /* a leading comma: moved first */
	need_line(b, s, why);
}

/* ---- blank lines ---- */

void bm_blank_rules(Bm *m, const Layout *l, BmVerdict v, void *ctx)
{
	const Facts *f = l->f;
	int most = m->st.max_blank + 1;   /* line breaks in a row */
	for (size_t i = 1; i < m->nt; i++) {
		if (bm_kept_gap(m, f, i) || l->nl[i] < 2) continue;
		if (l->nl[i] > most) { v(ctx, i, V_BLANKS, most == 2 ? "more than one blank line" : "more blank lines than the style allows"); continue; }
		if (m->st.blank_in_blocks) continue;
		if (f->mode[i] == MODE_GENERIC || f->mode[i - 1] == MODE_GENERIC) continue;
		if (f->tf[i - 1] & TF_OPENER) v(ctx, i, V_NO_BLANK, "blank line after begin");
		else if (f->tf[i] & TF_CLOSER) v(ctx, i, V_NO_BLANK, "blank line before end");
	}
	/* no blank line inside a query statement, except around its top-level UNION */
	for (size_t i = 0; i < m->nn && !m->st.blank_in_queries; i++) {
		const Node *n = &m->n[i];
		int k = n->kind;
		if (k != N_QUERY_STMT && k != N_INSERT && k != N_UPDATE && k != N_DELETE && k != N_MERGE && k != N_DECLARE_CURSOR) continue;
		if (f->nmode[i] != MODE_CHECK) continue;
		/* only the outermost statement */
		int nested = 0;
		for (uint32_t p = f->parent[i]; p != UINT32_MAX; p = f->parent[p]) {
			int pk = m->n[p].kind;
			if (pk == N_QUERY_STMT || pk == N_INSERT || pk == N_UPDATE || pk == N_DELETE || pk == N_MERGE || pk == N_DECLARE_CURSOR) { nested = 1; break; }
			if (bm_is_stmt(pk)) break;   /* an if/else/block/while above: no query is above that (and a long ladder is not walked) */
		}
		if (nested) continue;
		for (uint32_t t = n->a + 1; t < n->z && t < m->nt; t++) {
			if (f->mode[t] != MODE_CHECK || bm_kept_gap(m, f, t) || (f->tf[t] & TF_SETOP) || (f->tf[t - 1] & TF_SETOP)) continue;
			if (l->nl[t] >= 2 && l->nl[t] <= most) v(ctx, t, V_NO_BLANK, "blank line inside a query");   /* more than the most: above */
		}
	}
}

/* ---- line breaks ---- */

enum { FIRST_ALONE, FIRST_ON_LINE, FIRST_EITHER };
/* rule L: the items (children of node i, of kind ik or any when 0) all start on
   the keyword's line, or each starts its own line; the first one as `first` says.
   vertical: two items or more each start their own line whatever the author did */
static void list_breaks(B *b, size_t kw, size_t i, int ik, int first, const char *first_why, int vertical)
{
	Bm *m = b->m;
	if (b->f->mode[kw] != MODE_CHECK) return;
	int n = 0, inline_ = 1;
	size_t from = kw;   /* break_after(kw, item) in steps: the item before's start was checked up to it */
	CHILDREN(ch, i) if ((!ik || m->n[ch].kind == ik) && first_sig(m, ch) < m->n[ch].z) {
		size_t s = first_sig(m, ch);
		n++;
		if (inline_ && break_after(b, from, s)) inline_ = 0;
		from = s - 1;
	}
	if (vertical == 2) {   /* infer.c counts the vertical lists */
		if (!inline_ && n > 1) verdict(b, kw, V_JOIN, "a vertical list");
		vertical = 0;
	}
	if (!n || (inline_ && !(vertical && n > 1))) return;
	int nth = 0;
	CHILDREN(ch, i) if ((!ik || m->n[ch].kind == ik) && first_sig(m, ch) < m->n[ch].z) {
		size_t s = first_sig(m, ch);
		if (nth++ == 0) {
			if (fixed_break(b, s)) continue;
			if (first == FIRST_ALONE && !on_new_line(b, s)) verdict(b, s, V_BREAK, first_why);
			if (first == FIRST_ON_LINE && b->f->mode[s] == MODE_CHECK && !bm_kept_gap(m, b->f, s) && on_new_line(b, s)) verdict(b, s, V_JOIN_CHOICE, first_why);
			continue;
		}
		need_item(b, prev_sig(m, s), s, inline_ ? "a list of two items or more: one item per line" : "a list over more lines: one item per line");
	}
}

/* a node kind whose start may begin a line: a statement, a clause, a list item,
   a case part, a bracketed query or expression */
static int may_start_line(int k)
{
	if (bm_is_stmt(k)) return 1;
	switch (k) {
	case N_GO: case N_WITH: case N_CTE: case N_SETOP: case N_SELECT: case N_ITEM: case N_INTO: case N_FROM:
	case N_JOIN: case N_ON: case N_WHERE: case N_GROUP_BY: case N_HAVING: case N_ORDER_BY: case N_OFFSET:
	case N_OPTION: case N_FOR: case N_PIVOT: case N_SET_LIST: case N_ASSIGN: case N_VALUES: case N_ROW:
	case N_COLUMNS: case N_OUTPUT: case N_EXEC_ARG: case N_VAR_DECL: case N_WHEN_MATCHED: case N_CASE:
	case N_WHEN: case N_THEN: case N_CASE_ELSE: case N_SUBQUERY: case N_DERIVED: case N_PAREN: case N_TPARAM:
		return 1;
	}
	return 0;
}
/* a comparison or assignment operator: a break next to it splits a tight unit */
static int is_compare(const Bm *m, size_t t)
{
	static const char *const ops[] = { "=", "<>", "!=", "<", ">", "<=", ">=", "!<", "!>", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=" };
	if (m->t[t].kind != T_OP) return 0;
	for (size_t i = 0; i < sizeof ops / sizeof *ops; i++) if (is_op(m, t, ops[i])) return 1;
	return 0;
}
static int is_assign_op(const Bm *m, size_t t)
{
	static const char *const ops[] = { "=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=" };
	if (m->t[t].kind != T_OP) return 0;
	for (size_t i = 0; i < sizeof ops / sizeof *ops; i++) if (is_op(m, t, ops[i])) return 1;
	return 0;
}
/* a break the author may make inside an expression or an argument list: next to
   an arithmetic or string operator, and/or, a comma or a bracket */
static int is_wrap(const Bm *m, size_t p, size_t t)
{
	int pk = m->t[p].kind, tk = m->t[t].kind, pw = tkw(m, p), tw = tkw(m, t);
	if (pk == T_COMMA || pk == T_LP || (pk == T_OP && !is_compare(m, p))) return 1;
	if (tk == T_RP || (tk == T_OP && !is_compare(m, t))) return 1;
	return pw == K_and || pw == K_or || pw == K_not || tw == K_and || tw == K_or;
}
/* every line break must be called for: a rule places the token after it, it
   starts a statement, clause, item or bracket, or it wraps an expression */
static void uncalled_breaks(B *b)
{
	Bm *m = b->m;
	const Facts *f = b->f;
	const uint8_t *brk = b->l->brk;
	uint8_t *ok = m->al.realloc(m->al.ctx, NULL, m->nt + 1);
	if (!ok) { m->oom = 1; return; }
	memset(ok, 0, m->nt + 1);
	/* ok[t] bit 1: t may start a line; bit 2: t is the `=` of an assignment */
	for (size_t i = 0; i < m->nn; i++) {
		int k = m->n[i].kind;
		size_t s = first_sig(m, i);
		if (s >= m->n[i].z) continue;
		if (may_start_line(k)) ok[s] |= 1;
		if (k == N_ASSIGN || k == N_SET)
			for (size_t t = s; t < m->n[i].z; t++) if (is_assign_op(m, t)) { ok[t] |= 2; break; }
	}
	for (size_t t = 1; t < m->nt; t++) {
		if (is_comment_kind(m->t[t].kind) || f->mode[t] != MODE_CHECK || !on_new_line(b, t)) continue;
		size_t p = prev_sig(m, t);
		if (p == SIZE_MAX || f->mode[p] != MODE_CHECK || fixed_break(b, t)) continue;
		int tw = tkw(m, t), pw = tkw(m, p);
		if (m->t[t].kind == T_COMMA) {
			size_t s = next_sig(m, t + 1);
			if (m->st.lead && can_lead(b, t, s)) continue;   /* its place, or in a wrap the author's */
			verdict(b, t, V_MOVE, "a comma starting a line: at the end of the item before");
			continue;
		}
		if (m->st.lead && m->t[p].kind == T_COMMA && can_lead(b, p, t) && list_comma(b, p, t)) { verdict(b, t, V_LEAD, "a line break after a list's comma: the comma starts the line"); continue; }
		if (m->t[t].kind == T_SEMI) {
			if (m->t[p].kind == T_GO) continue;   /* `go;` is not GO alone on its line: the ; stays below it */
			int nw = tkw(m, next_sig(m, t + 1));   /* `;with`, `;throw`: the ; may stand before its statement */
			if (!bm_glued_semi(m, brk, t + 1) && nw != K_with && nw != K_throw) verdict(b, t, V_MOVE, "a ; starting a line: at the end of its statement");
			continue;
		}
		/* a break after an and/or that starts its own line: the operand joins it */
		if ((pw == K_and || pw == K_or) && b->op[p]) { verdict(b, t, V_JOIN, "a line break after and/or of a where/on: the and/or starts the line"); continue; }
		if (lone_go(b, t)) { verdict(b, t, V_JOIN, "a name go alone on a line would end the batch: join the lines"); continue; }
		if ((ok[t] & 1) || b->l->rel->kind[t] != REL_NONE) continue;
		/* clause words the tree keeps inside a token run, and what follows then */
		if (tw == K_then || tw == K_else || tw == K_end || tw == K_begin || tw == K_with || tw == K_for || tw == K_into) continue;
		if (tw == K_order || tw == K_partition) continue;                             /* the clauses of over (...) */
		if (pw == K_where || pw == K_having || pw == K_on) continue;                  /* the first condition: its own check */
		if (pw == K_then || pw == K_else || pw == K_return) continue;                 /* a value or statement after them */
		if (pw == K_into || pw == K_by) continue;                                     /* fetch ... into, partition by: a vertical list */
		if (tw == K_returns || tw == K_on || tw == K_after || tw == K_instead) continue;   /* routine and trigger headers */
		if (m->t[t].kind == T_LP && (pw == K_pivot || pw == K_unpivot)) continue;
		if (m->t[t].kind == T_LP && (pw == K_in || pw == K_exists || pw == K_over || pw == K_values)) continue;
		if (m->t[t].kind == T_LP && bm_ends_line(m, brk, t)) continue;               /* a ( opening a vertical list */
		if (tw == K_as && bm_ends_line(m, brk, t)) continue;                         /* create procedure ... as */
		/* after an assignment's = (set, update ... set, select @x =) */
		if ((ok[p] & 2) || (is_assign_op(m, p) && prev_sig(m, p) != SIZE_MAX && m->t[prev_sig(m, p)].kind == T_VAR)) continue;
		if (is_wrap(m, p, t)) continue;
		if (is_compare(m, p) || is_compare(m, t)) verdict(b, t, V_JOIN, "a line break next to a comparison: keep it on one line");
		else if (m->t[p].kind == T_DOT || m->t[t].kind == T_DOT) verdict(b, t, V_JOIN, "a line break inside a dotted name: keep it on one line");
		else if (tw == K_as) verdict(b, t, V_JOIN, "a line break before as: on the line of what it names");
		else verdict(b, t, V_JOIN, "a line break the style does not call for: join the lines");
	}
	m->al.realloc(m->al.ctx, ok, 0);
}

/* every and/or of a condition's top-level chain starts a line (not inside brackets) */
static void cond_breaks(B *b, size_t i)
{
	Bm *m = b->m;
	/* the chain is left-deep: walk down its spine instead of recursing (200k terms must not exhaust the stack) */
	for (;;) {
		int k = m->n[i].kind;
		if (k != N_AND && k != N_OR) return;
		int nth = 0;
		size_t spine = SIZE_MAX;
		CHILDREN(ch, i) {
			if (nth++) {
				size_t s = first_sig(m, ch), op = prev_sig(m, s);
				if (op != SIZE_MAX && (tkw(m, op) == K_and || tkw(m, op) == K_or)) {
					b->op[op] = 1;
					need_line(b, op, "and/or of a where/on in a query over more lines: starts a line");
				}
				cond_breaks(b, ch);
			} else spine = ch;
		}
		if (spine == SIZE_MAX) return;
		i = spine;
	}
}
/* the query a where/having/on belongs to spans lines: its select, update or delete */
static int clause_query_spans(const B *b, size_t i)
{
	const Bm *m = b->m;
	for (uint32_t p = b->f->parent[i]; p != UINT32_MAX; p = b->f->parent[p]) {
		int k = m->n[p].kind;
		if (k == N_SELECT || k == N_UPDATE || k == N_DELETE) return spans_lines(b, p);
		if (k == N_MERGE || bm_is_stmt(k)) return 0;
	}
	return 0;
}
/* the joins of a from (nested ones too): each join's on starts a line, or stands on its join's line (not after a
   nested join, whose own on comes first) */
static void join_ons(B *b, size_t i)
{
	Bm *m = b->m;
	int nested = 0;
	CHILDREN(ch, i) {
		int ck = m->n[ch].kind;
		nested |= ck == N_JOIN;
		if (ck == N_ON && m->n[i].kind == N_JOIN) {
			size_t s = first_sig(m, ch);
			if (!m->st.on_join || nested) need_line(b, s, "on of a join in a query over more lines: starts a line");
			else if (b->f->mode[s] == MODE_CHECK && on_new_line(b, s) && !fixed_break(b, s)) verdict(b, s, V_JOIN_CHOICE, "on of a join: on the line of its join");
		}
		if (ck == N_JOIN) join_ons(b, ch);
	}
}

void bm_break_rules(Bm *m, const Layout *l, BmVerdict v, void *ctx)
{
	const Facts *f = l->f;
	int same = m->st.first_on_line, one = same ? FIRST_ON_LINE : FIRST_ALONE;   /* where the first item of a select, group by or order by list goes */
	B b = { m, l, f, NULL, NULL, NULL, NULL, v, ctx };
	size_t lines = m->nt ? f->line[m->nt - 1] + 1 : 1;
	b.pl = m->al.realloc(m->al.ctx, NULL, lines);
	b.op = m->al.realloc(m->al.ctx, NULL, m->nt + 1);
	b.cn = m->al.realloc(m->al.ctx, NULL, (m->nt + 2) * sizeof *b.cn);
	b.cm = m->al.realloc(m->al.ctx, NULL, (m->nt + 2) * sizeof *b.cm);
	if (!b.pl || !b.op || !b.cn || !b.cm) { m->oom = 1; m->al.realloc(m->al.ctx, b.pl, 0); m->al.realloc(m->al.ctx, b.op, 0); m->al.realloc(m->al.ctx, b.cn, 0); m->al.realloc(m->al.ctx, b.cm, 0); return; }
	b.cn[0] = b.cm[0] = 0;
	for (size_t t = 0; t < m->nt; t++) b.cn[t + 1] = b.cn[t] + (l->nl[t] != 0), b.cm[t + 1] = b.cm[t] + ((f->tf[t] & TF_MULTI) != 0);
	memset(b.pl, 0, lines);
	memset(b.op, 0, m->nt + 1);
	for (size_t t = 0; t < m->nt; t++) if (m->t[t].kind == T_PARAM) b.pl[f->line[t]] = 1;
	for (size_t i = 0; i < m->nn; i++) {
		Node *n = &m->n[i];
		if (f->nmode[i] != MODE_CHECK || n->z <= n->a) continue;
		size_t kw = first_sig(m, i);
		switch (n->kind) {
		case N_SELECT: {
			int multi = spans_lines(&b, i);
			CHILDREN(ch, i) {
				int ck = m->n[ch].kind;
				if (ck == N_LIST) list_breaks(&b, kw, ch, N_ITEM, one, same ? "a vertical select list: the first item on the select line" : "a vertical select list: select alone on its line", m->st.vertical[BMS_L_SELECT]);
				if (multi && (ck == N_INTO || ck == N_FROM || ck == N_WHERE || ck == N_GROUP_BY || ck == N_HAVING || ck == N_WINDOW))
					need_line(&b, first_sig(m, ch), "a clause of a select over more lines: starts a line");
				if (multi && ck == N_FROM) CHILDREN(j, ch) if (m->n[j].kind == N_JOIN) need_line(&b, first_sig(m, j), "a join of a select over more lines: starts a line");
				if (multi && ck == N_FROM) join_ons(&b, ch);
			}
			break;
		}
		case N_JOIN:   /* a nested join */
			if (spans_lines(&b, i)) CHILDREN(j, i) if (m->n[j].kind == N_JOIN) need_line(&b, first_sig(m, j), "a nested join over more lines: starts a line");
			break;
		case N_GROUP_BY: list_breaks(&b, kw, i, 0, one, same ? "a vertical group by: the first item on the group by line" : "a vertical group by: group by alone on its line", m->st.vertical[BMS_L_GROUP_BY]); break;
		case N_ORDER_BY: {
			uint32_t q = f->prev[i];   /* a query's, not that of over (..) or within group (..) */
			int own = q != UINT32_MAX && (m->n[q].kind == N_SELECT || m->n[q].kind == N_SETOP);
			list_breaks(&b, kw, i, 0, one, same ? "a vertical order by: the first item on the order by line" : "a vertical order by: order by alone on its line", own && m->st.vertical[BMS_L_ORDER_BY]);
			if (query_spans_lines(&b, i)) need_line(&b, kw, "order by of a query over more lines: starts a line");
			break;
		}
		case N_DECLARE: list_breaks(&b, kw, i, N_VAR_DECL, FIRST_EITHER, NULL, m->st.vertical[BMS_L_DECLARE]); break;
		case N_SET_LIST: list_breaks(&b, kw, i, N_ASSIGN, m->st.set_alone ? FIRST_ALONE : FIRST_ON_LINE, m->st.set_alone ? "a vertical set list: set alone on its line" : "a vertical set list: the first assignment on the set line", m->st.vertical[BMS_L_SET]); break;
		case N_EXEC: list_breaks(&b, kw, i, N_EXEC_ARG, FIRST_ALONE, "vertical exec parameters: the first on its own line", m->st.vertical[BMS_L_EXEC]); break;
		case N_SETOP: {
			if (!spans_lines(&b, i)) break;
			size_t left = i + 1;
			if (left >= n->end) break;
			size_t op = next_sig(m, m->n[left].z);
			need_line(&b, op, "union/except/intersect of a query over more lines: starts a line");
			size_t right = m->n[left].end;
			if (right < n->end) need_line(&b, first_sig(m, right), "the query after union: starts a line");
			break;
		}
		case N_MERGE:
			if (!spans_lines(&b, i)) break;
			for (size_t t = n->a; t < n->z; t++) if (tkw(m, t) == K_using) { need_line(&b, t, "using of a merge over more lines: starts a line"); break; }
			CHILDREN(ch, i) {
				int ck = m->n[ch].kind;
				if (ck == N_ON || ck == N_WHEN_MATCHED || ck == N_OUTPUT) need_line(&b, first_sig(m, ch), "a part of a merge over more lines: starts a line");
				if (ck != N_WHEN_MATCHED) continue;
				for (size_t t = m->n[ch].a; t < m->n[ch].z; t++) {
					int w = tkw(m, t);
					if ((w == K_update || w == K_delete || w == K_insert) && t > m->n[ch].a && tkw(m, t - 1) == K_then) { need_line(&b, t, "the action of a when in a merge over more lines: starts a line"); break; }
				}
				CHILDREN(gc, ch) if (m->n[gc].kind == N_VALUES) need_line(&b, first_sig(m, gc), "values of a merge's insert: starts a line");
			}
			break;
		case N_UPDATE: case N_DELETE:
			if (spans_lines(&b, i)) CHILDREN(ch, i) {
				int ck = m->n[ch].kind;
				if (ck == N_SET_LIST || ck == N_FROM || ck == N_WHERE || ck == N_OUTPUT) need_line(&b, first_sig(m, ch), "a clause of an update/delete over more lines: starts a line");
				if (ck == N_FROM) {
					CHILDREN(j, ch) if (m->n[j].kind == N_JOIN) need_line(&b, first_sig(m, j), "a join of an update/delete over more lines: starts a line");
					join_ons(&b, ch);
				}
			}
			break;
		case N_INSERT:
			if (spans_lines(&b, i)) CHILDREN(ch, i) {
				int ck = m->n[ch].kind;
				if (ck == N_VALUES || ck == N_SELECT || ck == N_SETOP || ck == N_QUERY_STMT || ck == N_EXEC || ck == N_OUTPUT || ck == N_WITH)
					need_line(&b, first_sig(m, ch), "a part of an insert over more lines: starts a line");
				if (ck == N_COLUMNS && m->t[first_sig(m, ch)].kind == T_LP && spans_lines(&b, ch)) {   /* the column list over more lines: one column per line */
					int d = 0;
					size_t lp = first_sig(m, ch), rp = SIZE_MAX;
					need_line(&b, lp, "the ( of an insert's column list over more lines: alone on its line");
					for (size_t t = lp; t < m->n[ch].z; t++) {
						int tk = m->t[t].kind;
						if (tk == T_LP) d++;
						else if (tk == T_RP && --d == 0) { rp = t; break; }
					}
					if (rp != SIZE_MAX) need_line(&b, rp, "the ) of an insert's column list over more lines: alone on its line");
					d = 0;
					size_t f1 = next_sig(m, first_sig(m, ch) + 1);
					if (f1 < m->n[ch].z && m->t[f1].kind != T_RP) need_line(&b, f1, "the first column of an insert's list over more lines: starts a line");
					for (size_t t = first_sig(m, ch); t < m->n[ch].z; t++) {
						int tk = m->t[t].kind;
						if (tk == T_LP) d++;
						else if (tk == T_RP) d--;
						else if (tk == T_COMMA && d == 1) {
							size_t s = next_sig(m, t + 1);
							if (s < m->n[ch].z && m->t[s].kind != T_RP) need_item(&b, t, s, "a column of an insert's list over more lines: one per line");
						}
					}
				}
			}
			break;
		case N_WHERE: case N_HAVING: case N_ON: {
			size_t s = next_sig(m, kw + 1);
			if (m->st.where_alone && n->kind != N_ON) { if (s < n->z && clause_query_spans(&b, i)) need_line(&b, s, "the first condition of a query over more lines: where or having alone on its line"); }
			else if (s < n->z && on_new_line(&b, s) && !fixed_break(&b, s)) verdict(&b, s, V_JOIN, "the first condition on the line of its where/having/on");
			if (clause_query_spans(&b, i)) CHILDREN(ch, i) cond_breaks(&b, ch);
			break;
		}
		case N_BLOCK:   /* Db2: a repeat over more lines: its until starts a line, as its end repeat does */
			if ((m->opts & BM_OPT_DIALECT) && m->t[kw].kind == T_DOLLAR && spans_lines(&b, i)) {   /* PostgreSQL: a body */
				for (size_t t = kw + 1; t < m->n[i].z; t++) if ((f->tf[t] & TF_CLOSER) && m->t[t].kind == T_DOLLAR) need_line(&b, t, "the closing $$ of a body over more lines: starts a line");
			}
			if ((m->opts & BM_OPT_DIALECT) && tkw(m, first_sig(m, i)) == K_repeat && spans_lines(&b, i)) {
				size_t after = first_sig(m, i) + 1;
				CHILDREN(ch, i) if (bm_is_stmt(m->n[ch].kind)) after = m->n[ch].z;
				for (size_t t = after; t < m->n[i].z; t++) if (tkw(m, t) == K_until) { need_line(&b, t, "until after a repeat's statements: starts a line"); break; }
			}
			break;
		case N_ROUTINE:   /* Db2, PostgreSQL: each line of the header starts a line (not what follows a body: $$ language sql, as 'x' language c) */
			if (m->opts & BM_OPT_DIALECT) {
				size_t own = m->n[i].a;   /* the routine's own tokens before child ch */
				CHILDREN(ch, i) {
					int body = m->n[ch].kind == N_BLOCK;
					for (size_t t = own; t < m->n[ch].a && !body; t++) body = tkw(m, t) == K_as;
					if (body) break;
					if (m->n[ch].kind == N_OPTION && tkw(m, kw) != K_do) need_line(&b, first_sig(m, ch), "a routine's header after its parameters: starts a line");
					own = m->n[ch].z;
				}
			}
			break;
		case N_IF: case N_WHILE: case N_ELSE: {
			/* Db2, PostgreSQL: a condition (a for's query) over more lines: its
			   then or do starts a line, as begin does */
			if (!(m->opts & BM_OPT_DIALECT)) break;
			size_t from = SIZE_MAX;
			CHILDREN(ch, i) {
				if (m->n[ch].kind == N_BLOCK) {
					size_t o = first_sig(m, ch);
					int ow = tkw(m, o);
					if (from != SIZE_MAX && (ow == K_then || ow == K_do || ow == K_loop) && break_within(&b, from, prev_sig(m, o)))
						need_line(&b, o, ow == K_then ? "then after a condition over more lines: starts a line"
						                 : ow == K_do ? "do after a query or condition over more lines: starts a line"
						                 : "loop after a query or condition over more lines: starts a line");
					break;
				}
				if (from == SIZE_MAX) from = first_sig(m, ch);
			}
			break;
		}
		case N_CASE: {
			if (!spans_lines(&b, i)) break;
			int searched = i + 1 < n->end && m->n[i + 1].kind == N_WHEN;
			/* searched: every then on its own line or every then on its when's line,
			   as the first then of the case, or as the style says */
			int own = m->st.then == BMS_THEN_OWN_LINE ? 1 : m->st.then == BMS_THEN_WHEN_LINE ? 0 : -1, set = own >= 0;
			CHILDREN(ch, i) {
				int ck = m->n[ch].kind;
				if (ck == N_WHEN || ck == N_CASE_ELSE) need_line(&b, first_sig(m, ch), "when/else of a case over more lines: starts a line");
				if (ck == N_WHEN) CHILDREN(th, ch) if (m->n[th].kind == N_THEN) {
					size_t tt = first_sig(m, th);
					int nl = on_new_line(&b, tt);
					if (fixed_break(&b, tt)) continue;
					if (!searched) { if (nl) verdict(&b, tt, V_JOIN, "then of a simple case: on its when's line"); continue; }
					if (own < 0) own = nl;
					else if (nl != own && f->mode[tt] == MODE_CHECK && !bm_kept_gap(m, f, tt)) verdict(&b, tt, own ? V_BREAK : V_JOIN_CHOICE, set ? (own ? "then of a searched case: on its own line" : "then of a searched case: on its when's line") : own ? "then of a searched case: on its own line, as the first then of the case" : "then of a searched case: on its when's line, as the first then of the case");
				}
			}
			size_t e = last_sig(m, i);
			if (tkw(m, e) == K_end) need_line(&b, e, "end of a case over more lines: starts a line");
			break;
		}
		}
	}
	uncalled_breaks(&b);
	m->al.realloc(m->al.ctx, b.pl, 0);
	m->al.realloc(m->al.ctx, b.op, 0);
	m->al.realloc(m->al.ctx, b.cn, 0);
	m->al.realloc(m->al.ctx, b.cm, 0);
}
