/* The indentation rules (spec/RULES.md) as a table of relations: a token that
   starts a line sits at a column derived from an anchor token before it ("its
   select + 4", "under its (", "right-aligned with where").

   The table is symbolic: bm_relations() records, per token, the kind of
   relation, its anchor and its offset; bm_rel_col() evaluates it on a column
   array. The checker evaluates it on the input's columns, the printer on the
   columns it is writing (anchors always come before the token they place, so a
   forward pass knows them). The rules depend on where lines break (`declare`
   alone, a `(` ending its line), so the table is built from a break array:
   brk[t] != 0 when token t starts a line (the input's breaks for the checker,
   the printer's decided breaks for the printer). Innermost rule wins: nodes
   are visited in pre-order and a later relation for a token replaces an
   earlier one.

   The offsets are the style's (Style.delta, by slot: rules.def); no number of
   columns is written here. */
#include <string.h>
#include "bm.h"

typedef struct {
	Bm *m;
	const Facts *f;
	const uint8_t *brk;
	Rel *r;
	struct { const char *p; uint16_t id; } tab[512];   /* the messages by address (they are string literals) */
} R;

/* the id of a message (1 + its index in rel->msgs); 0 for none, and when there are too many */
static uint16_t intern(R *r, const char *why)
{
	if (!why) return 0;
	size_t h = ((uintptr_t)why >> 3) & 511;
	for (size_t k = 0; k < 512; k++, h = (h + 1) & 511) {
		if (r->tab[h].p == why) return r->tab[h].id;
		if (!r->tab[h].p) {
			Rel *rel = r->r;
			if (rel->nmsgs == rel->cmsgs) {
				size_t c = rel->cmsgs ? rel->cmsgs * 2 : 64;
				const char **nm = r->m->al.realloc(r->m->al.ctx, (void *)rel->msgs, c * sizeof *nm);
				if (!nm) { r->m->oom = 1; return 0; }
				rel->msgs = nm, rel->cmsgs = c;
			}
			if (rel->nmsgs >= 65534) return 0;
			rel->msgs[rel->nmsgs++] = why;
			r->tab[h].p = why, r->tab[h].id = (uint16_t)rel->nmsgs;
			return r->tab[h].id;
		}
	}
	return 0;
}
const char *bm_rel_why(const Rel *r, size_t t) { return r->why[t] ? r->msgs[r->why[t] - 1] : NULL; }

static int is_comment_kind(int k) { return k == T_LCOMMENT || k == T_BCOMMENT; }
static int tkw(const Bm *m, size_t t) { return t < m->nt && m->t[t].kind == T_WORD ? m->t[t].kw : 0; }
static size_t next_sig(const Bm *m, size_t t) { while (t < m->nt && is_comment_kind(m->t[t].kind)) t++; return t; }
static size_t first_sig(const Bm *m, size_t i)
{
	size_t t = m->n[i].a;
	while (t < m->n[i].z && is_comment_kind(m->t[t].kind)) t++;
	return t;
}
/* the kind of the token before t that is not a comment, -1 at the start */
static int tkind_before(const Bm *m, size_t t)
{
	while (t-- > 0) if (!is_comment_kind(m->t[t].kind)) return m->t[t].kind;
	return -1;
}
int bm_eol(const Bm *m, size_t *lone)
{
	int crlf = -1;
	if (lone) *lone = 0;
	for (size_t t = 0; t <= m->nt; t++) {
		size_t e = t < m->nt ? m->t[t].s : m->len;
		for (size_t i = t ? m->t[t - 1].e : 0; i < e; i++) {
			if (m->src[i] == '\r' && (i + 1 >= m->len || m->src[i + 1] != '\n')) { if (lone && !*lone) *lone = i + 1; }
			else if (m->src[i] == '\n' && crlf < 0) crlf = i > 0 && m->src[i - 1] == '\r';
		}
	}
	if (m->eol) return m->eol[1] != 0;
	return crlf > 0;
}
int bm_is_stmt(int k)
{
	return (k >= N_QUERY_STMT && k <= N_ERROR && k != N_ROUTINE_PARAMS && k != N_ROUTINE_PARAM) || k == N_FRAGMENT || k == N_CLOSER;
}
/* a `;` starting a line before a statement on that line stands for it (;with; the gap
   between them goes, so this is a fact of the layout, not of the bytes) */
int bm_glued_semi(const Bm *m, const uint8_t *brk, size_t t)
{
	return t && t < m->nt && m->t[t - 1].kind == T_SEMI && brk[t - 1] && !brk[t] && !is_comment_kind(m->t[t].kind);
}
/* the first token of t's line */
size_t bm_line_first(const uint8_t *brk, size_t t)
{
	while (t > 0 && !brk[t]) t--;
	return t;
}
/* the last token of its line: the next token that is not a comment behind it starts a line */
int bm_ends_line(const Bm *m, const uint8_t *brk, size_t t)
{
	size_t n = t + 1;
	while (n < m->nt && is_comment_kind(m->t[n].kind) && !brk[n]) n++;
	return n >= m->nt || brk[n];
}
/* the `)` closing the `(` at lp, before limit; SIZE_MAX if none */
static size_t match_rp(const Bm *m, size_t lp, size_t limit)
{
	int d = 0;
	for (size_t t = lp; t < limit && t < m->nt; t++) {
		int k = m->t[t].kind;
		if (k == T_LP) d++;
		else if (k == T_RP && !--d) return t;
	}
	return SIZE_MAX;
}
#define CHILDREN(ch, i) for (size_t ch = (i) + 1; ch < m->n[i].end; ch = m->n[ch].end)

/* Db2, PostgreSQL: the END of node i's own END IF / END WHILE / END FOR / END
   LOOP (the last END among its tokens after its last child), SIZE_MAX if none */
size_t bm_proc_closer(const Bm *m, size_t i)
{
	size_t from = m->n[i].a;
	CHILDREN(ch, i) from = m->n[ch].z;
	for (size_t t = from; t < m->n[i].z; t++) if (tkw(m, t) == K_end) return t;
	return SIZE_MAX;
}

/* the text of an offset's finding: with the preset's number, or without one */
static const char *why_of(const R *r, int slot) { return r->m->st.delta[slot] == bm_deltas[slot].cols ? bm_deltas[slot].text : bm_deltas[slot].other; }
#define D(slot) r->m->st.delta[slot], why_of(r, slot)

size_t bm_lead_comma(const Bm *m, const uint8_t *brk, size_t t)
{
	if (!m->st.lead || t >= m->nt || brk[t]) return SIZE_MAX;
	while (t > 0 && is_comment_kind(m->t[t - 1].kind) && !brk[t - 1]) t--;
	return t > 0 && m->t[t - 1].kind == T_COMMA && brk[t - 1] ? t - 1 : SIZE_MAX;
}

static void set(R *r, size_t t, int kind, size_t anchor, int32_t delta, const char *why)
{
	const Bm *m = r->m;
	if (t >= m->nt) return;
	if (bm_glued_semi(m, r->brk, t)) t--;
	else {   /* a comma that starts the item's line stands for the item, to its left */
		size_t c = bm_lead_comma(m, r->brk, t);
		if (c != SIZE_MAX) t = c, delta -= m->st.hang;
	}
	r->r->kind[t] = (uint8_t)kind, r->r->anchor[t] = (uint32_t)anchor, r->r->delta[t] = delta, r->r->why[t] = intern(r, why);
}
static void set_node(R *r, size_t i, int kind, size_t anchor, int32_t delta, const char *why)
{
	if (r->m->n[i].z > r->m->n[i].a) set(r, first_sig(r->m, i), kind, anchor, delta, why);
}

/* node i holds the ( at token a, on a line that starts with and/or: the clause
   that owns that and/or (where, having, on, when, if, while: its column; the
   brackets of a PAREN: the first character inside), as a relation; 0 if none */
static int andor_clause(R *r, size_t i, size_t a, size_t *anchor, int32_t *delta)
{
	const Bm *m = r->m;
	size_t lf = bm_line_first(r->brk, a);
	int lk = tkw(m, lf);
	if (lk != K_and && lk != K_or) return 0;
	int chain = 0;
	for (uint32_t g = r->f->parent[i]; g != UINT32_MAX; g = r->f->parent[g]) {
		int gk = m->n[g].kind;
		size_t gt = first_sig(m, g);
		if (gk == N_AND || gk == N_OR) { chain |= m->n[g].a <= lf && lf < m->n[g].z; continue; }
		if (gk == N_WHERE || gk == N_HAVING || gk == N_ON || gk == N_WHEN || gk == N_WHEN_MATCHED || gk == N_IF || gk == N_WHILE) {
			if (!chain) return 0;
			if (gk != N_IF && gk != N_WHILE && (gk == N_ON ? m->st.cond_on : m->st.cond) != BMS_COND_RIGHT) return 0;   /* the and/or is not right-aligned: the query goes by its line */
			*anchor = gt, *delta = 0;
			return REL_ACOL;
		}
		if (gk == N_PAREN) {
			if (!chain) return 0;
			*anchor = gt, *delta = 1;
			return REL_COL;
		}
		if (bm_is_stmt(gk) || gk == N_SUBQUERY || gk == N_DERIVED) return 0;
	}
	return 0;
}

/* an and/or starting a line, by the word gt that owns its condition (where, having, on, when) */
static void set_cond(R *r, size_t op, size_t gt, int cond, const char *right)
{
	switch (cond) {
	case BMS_COND_INDENT: set(r, op, REL_LINE, gt, r->m->st.unit, "and/or one indent under the line of its where/having/on/when"); break;
	case BMS_COND_UNDER: set(r, op, REL_COL, gt, 0, "and/or under its where/having/on/when"); break;
	case BMS_COND_OPERAND: set(r, op, REL_COL, next_sig(r->m, gt + 1), 0, "and/or under the first condition"); break;
	default: set(r, op, REL_RIGHT, gt, 0, right);
	}
}

/* the items (children of node i) of a list whose keyword is at token a: each one indent in; when the first stands on
   the keyword's line and the style has it there, the others under it (infer.c: when the style does not, their
   columns say nothing about the indent) */
static void set_items(R *r, size_t i, int kind, size_t a, int slot)
{
	const Bm *m = r->m;
	size_t first = i + 1 < m->n[i].end ? first_sig(m, i + 1) : SIZE_MAX;
	int on_line = first != SIZE_MAX && first < m->nt && !r->brk[first] && (m->st.first_on_line || m->st.infer);
	if (on_line && !m->st.first_on_line) return;
	CHILDREN(ch, i) {
		if (!on_line) set_node(r, ch, kind, a, D(slot));
		else if (ch != i + 1) set_node(r, ch, REL_COL, first, 0, "an item of a list: under the first");
	}
}

static void relations(R *r)
{
	Bm *m = r->m;
	const Facts *f = r->f;
	int tmpl = (m->opts & BM_OPT_TEMPLATE) != 0;
	int proc = (m->opts & BM_OPT_DIALECT) != 0;   /* Db2, PostgreSQL */
	for (size_t i = 0; i < m->nn; i++) {
		const Node *n = &m->n[i];
		if (f->nmode[i] != MODE_CHECK || n->z <= n->a) continue;
		size_t a = first_sig(m, i);
		if (a >= n->z) continue;
		int k = n->kind;
		/* the node's own column: of its first token (or the glued ; before it);
		   statements that start mid-line (else if, else begin): of their line */
		int bk = (k == N_IF || k == N_WHILE || k == N_BLOCK || k == N_TRY || k == N_CATCH || k == N_ELSE) ? REL_LINE : REL_ACOL;
		switch (k) {
		case N_BATCH:
			/* in a template too, except its pieces of a statement or block
			   opened elsewhere, and what does not parse (it may be such a piece) */
			CHILDREN(ch, i) {
				int ck = m->n[ch].kind;
				if (!bm_is_stmt(ck) || (tmpl && (ck == N_FRAGMENT || ck == N_CLOSER || ck == N_ERROR))) continue;
				set_node(r, ch, REL_ABS, 0, 0, tmpl ? "a top-level statement of a template starts at column 0" : "a top-level statement starts at column 0");
			}
			break;
		case N_GO:
			set(r, a, REL_ABS, 0, 0, "go at column 0");
			break;
		case N_BLOCK: case N_TRY: case N_CATCH: {
			/* Db2, PostgreSQL: then, do, loop and repeat open a block as begin does */
			int ow = tkw(m, a);
			if (proc && m->t[a].kind == T_DOLLAR) {   /* PostgreSQL: a body, at the column of the line of its $$ (as $$, do $$) */
				CHILDREN(ch, i) if (bm_is_stmt(m->n[ch].kind)) set_node(r, ch, REL_LINE, a, 0, "a statement of a body: the line of its $$");
				for (size_t t = a + 1; t < n->z; t++) if (f->tf[t] & TF_CLOSER) set(r, t, REL_LINE, a, 0, "the closing $$ under the line of the opening one");
				break;
			}
			int in = ow == K_then ? D_THEN_BODY : ow == K_do ? D_DO_BODY : ow == K_loop ? D_LOOP_BODY : ow == K_repeat ? D_REPEAT_BODY
			       : ow == K_exception ? D_HANDLER : D_BLOCK;
			size_t after = a + 1;   /* after the last statement: a repeat's until */
			CHILDREN(ch, i) if (bm_is_stmt(m->n[ch].kind)) {
				/* PostgreSQL: begin .. exception .. end, exception under its begin */
				int exc = proc && m->n[ch].kind == N_CATCH && tkw(m, first_sig(m, ch)) == K_exception;
				if (exc) set_node(r, ch, bk, a, 0, "exception under its begin"); else set_node(r, ch, bk, a, D(in));
				after = m->n[ch].z;
			}
			if (proc && ow == K_repeat)
				for (size_t t = after; t < n->z; t++) if (tkw(m, t) == K_until) { set(r, t, bk, a, 0, "until under its repeat"); break; }
			for (size_t t = n->a; t < n->z; t++) if (f->tf[t] & TF_CLOSER)
				set(r, t, bk, a, 0, ow == K_loop ? "end loop under its loop" : ow == K_repeat ? "end repeat under its repeat" : "end under its begin");
			uint32_t p = f->prev[i];
			if (k == N_CATCH && p != UINT32_MAX && m->n[p].kind == N_TRY) set(r, a, REL_ACOL, first_sig(m, p), 0, "begin catch under begin try");
			break;
		}
		case N_IF: case N_WHILE: {
			size_t nth = 0;
			CHILDREN(ch, i) {
				int ck = m->n[ch].kind;
				if (proc && ck == N_BLOCK) {   /* Db2, PostgreSQL: the body after the condition (a for: its query) */
					int ow = tkw(m, first_sig(m, ch));
					set_node(r, ch, bk, a, 0, ow == K_then ? "then under its if" : ow == K_do ? "do under its while or for" : "loop under its while or for");
				} else if (nth == 1 && bm_is_stmt(ck)) {
					int blk = ck == N_BLOCK || ck == N_TRY;
					if (blk) set_node(r, ch, bk, a, 0, "begin under its if"); else set_node(r, ch, bk, a, D(D_IF_BODY));
				}
				if (ck == N_ELSE) {
					int ew = tkw(m, first_sig(m, ch));
					if (proc && tkw(m, a) == K_case)   /* a case statement: when and else at the case + 4, as in a case expression */
						set_node(r, ch, bk, a, D(ew == K_when ? D_CASE_STMT_WHEN : D_CASE_STMT_ELSE));
					else set_node(r, ch, bk, a, 0, ew == K_elseif || ew == K_elsif ? "elseif under its if" : "else under its if");
				}
				nth++;
			}
			if (proc) {   /* end if, end case, end while, end for under the if */
				size_t e = bm_proc_closer(m, i);
				if (e != SIZE_MAX) set(r, e, bk, a, 0, k == N_WHILE ? "end under its while or for" : tkw(m, a) == K_case ? "end case under its case" : "end if under its if");
			}
			break;
		}
		case N_ELSE:
			CHILDREN(ch, i) {
				int ck = m->n[ch].kind;
				if (!bm_is_stmt(ck)) continue;
				if (proc) {   /* elseif .. then: then under the elseif; else: each statement at the else + 4 */
					if (ck == N_BLOCK && (tkw(m, a) == K_elseif || tkw(m, a) == K_elsif || tkw(m, a) == K_when))
						set_node(r, ch, bk, a, 0, tkw(m, a) == K_when ? "then under its when" : "then under its elseif");
					else set_node(r, ch, bk, a, D(D_ELSE_STMTS));
					continue;
				}
				int blk = ck == N_BLOCK || ck == N_TRY || ck == N_IF;
				if (blk) set_node(r, ch, bk, a, 0, "begin under its else"); else set_node(r, ch, bk, a, D(D_ELSE_BODY));
				break;
			}
			break;
		case N_HANDLER:
			CHILDREN(ch, i) if (bm_is_stmt(m->n[ch].kind)) {
				int blk = m->n[ch].kind == N_BLOCK;
				if (blk) set_node(r, ch, bk, a, 0, "begin under its declare"); else set_node(r, ch, bk, a, D(D_HANDLER_BODY));
			}
			break;
		case N_ROUTINE:
			CHILDREN(ch, i) {
				int ck = m->n[ch].kind;
				if (ck == N_BLOCK) set_node(r, ch, bk, a, 0, "a routine's begin under its create");
				if (proc && ck == N_OPTION) set_node(r, ch, REL_ACOL, a, 0, "a line of a routine's header under its create");
				if (ck == N_ROUTINE_PARAMS) {
					size_t lp = first_sig(m, ch);
					if (m->t[lp].kind == T_LP) set(r, lp, REL_ACOL, a, 0, "the ( of a parameter list under its create");
					size_t rp = m->n[ch].z - 1;
					if (m->n[ch].z > m->n[ch].a && m->t[lp].kind == T_LP && m->t[rp].kind == T_RP) set(r, rp, REL_ACOL, a, 0, "the ) of a parameter list under its create");
					CHILDREN(pr, ch) if (m->n[pr].kind == N_ROUTINE_PARAM) set_node(r, pr, REL_ACOL, a, D(D_PARAM));
				}
			}
			{   /* the routine's own as (a token between its children) */
				size_t t = a + 1;
				CHILDREN(ch, i) {
					for (; t < m->n[ch].a; t++) if (tkw(m, t) == K_as) set(r, t, REL_ACOL, a, 0, "as under its create");
					if (t < m->n[ch].z) t = m->n[ch].z;
				}
			}
			break;
		case N_SELECT:
			CHILDREN(ch, i) {
				int ck = m->n[ch].kind;
				if (ck == N_LIST) set_items(r, ch, REL_COL, a, D_SELECT_ITEM);
				if (ck == N_INTO || ck == N_FROM || ck == N_WHERE || ck == N_GROUP_BY || ck == N_HAVING || ck == N_WINDOW) set_node(r, ch, REL_COL, a, 0, "a clause under its select");
			}
			break;
		case N_ORDER_BY: case N_OFFSET: case N_FOR: case N_OPTION: {
			uint32_t p = f->prev[i], par = f->parent[i];
			if (p != UINT32_MAX && (m->n[p].kind == N_SELECT || m->n[p].kind == N_SETOP)) set(r, a, REL_COL, first_sig(m, p), 0, "order by under its select");
			else if (par != UINT32_MAX && (m->n[par].kind == N_UPDATE || m->n[par].kind == N_DELETE)) set(r, a, REL_ACOL, first_sig(m, par), 0, "a clause under its statement");
			if (k == N_ORDER_BY) set_items(r, i, bk, a, D_ORDER_ITEM);
			break;
		}
		case N_GROUP_BY:
			set_items(r, i, bk, a, D_GROUP_ITEM);
			break;
		case N_SETOP: {
			size_t left = i + 1;
			if (left >= n->end) break;
			size_t op = next_sig(m, m->n[left].z);
			set(r, op, bk, a, 0, "union under its select");
			if (m->n[left].end < n->end) set_node(r, m->n[left].end, bk, a, 0, "the select after union under the first");
			break;
		}
		case N_FROM:
			CHILDREN(ch, i) {
				if (m->n[ch].kind == N_JOIN) set_node(r, ch, bk, a, D(D_JOIN));
				else if (ch != i + 1 && m->n[ch].z > m->n[ch].a && tkind_before(m, first_sig(m, ch)) == T_COMMA)
					set_node(r, ch, REL_COL, first_sig(m, i + 1), 0, "a table after a comma: under the first table");
			}
			break;
		case N_JOIN:
			CHILDREN(ch, i) {
				if (m->n[ch].kind == N_JOIN) set_node(r, ch, bk, a, D(D_NESTED_JOIN));
				if (m->n[ch].kind == N_ON) set_node(r, ch, bk, a, D(D_ON));
			}
			break;
		case N_WHERE: case N_HAVING:
			if (m->st.where_alone) set(r, next_sig(m, a + 1), bk, a, D(D_WHERE_ALONE));
			break;
		case N_AND: case N_OR: {
			size_t left = i + 1;
			if (left >= n->end) break;
			size_t op = next_sig(m, m->n[left].z);
			if (op >= n->z) break;
			uint32_t g = f->cond_up[i];
			if (g == UINT32_MAX) break;
			int gk = m->n[g].kind;
			size_t gt = first_sig(m, g);
			if (gk == N_WHERE || gk == N_HAVING) set_cond(r, op, gt, m->st.cond, "and/or right-aligned with where");
			else if (gk == N_ON) set_cond(r, op, gt, m->st.cond_on, "and/or right-aligned with on");
			else if (gk == N_WHEN || gk == N_WHEN_MATCHED) set_cond(r, op, gt, m->st.cond, "and/or right-aligned with when");
			else if (gk == N_IF || gk == N_WHILE) set(r, op, REL_ACOL, gt, 0, "and/or at the column of its if");
			else if (gk == N_PAREN) set(r, op, REL_COL, gt, 1, "and/or after the ( of its brackets");
			break;
		}
		case N_CASE: {
			CHILDREN(ch, i) if (m->n[ch].kind == N_WHEN || m->n[ch].kind == N_CASE_ELSE) set_node(r, ch, bk, a, D(D_WHEN));
			size_t e = n->z;
			while (e > n->a && is_comment_kind(m->t[e - 1].kind)) e--;
			if (e > n->a && tkw(m, e - 1) == K_end) set(r, e - 1, bk, a, 0, "end under its case");
			break;
		}
		case N_WHEN: {
			uint32_t p = f->parent[i];
			if (p == UINT32_MAX || m->n[p].kind != N_CASE) break;
			CHILDREN(ch, i) if (m->n[ch].kind == N_THEN) set_node(r, ch, REL_ACOL, first_sig(m, p), D(D_THEN));
			break;
		}
		case N_SUBQUERY: case N_DERIVED: case N_PAREN: case N_COLUMNS: case N_ROW: {
			if (m->t[a].kind != T_LP) break;
			size_t rp = match_rp(m, a, n->z);
			/* a ( ending its line (`exists (`, `outer apply (`): the content at the
			   line's indentation + 4, the ) under that indentation */
			int eol = !r->brk[a] && bm_ends_line(m, r->brk, a) && (k == N_SUBQUERY || k == N_DERIVED);
			/* on a line that starts with and/or (`  and exists (`): the query at the
			   column of the clause that owns the and/or + 4, the ) under the query */
			size_t ca = 0;
			int32_t cd = 0;
			int ck = eol ? andor_clause(r, i, a, &ca, &cd) : 0;
			if (rp != SIZE_MAX) {
				if (ck) set(r, rp, ck, ca, cd + r->m->st.delta[D_ANDOR_QUERY], "a ) starting a line after and/or ... (: under the query");
				else if (eol) set(r, rp, REL_LINE, a, 0, "a ) starting a line under the line of its (");
				else set(r, rp, REL_COL, a, 0, "a ) starting a line under its (");
			}
			if (k == N_SUBQUERY || k == N_DERIVED) {
				size_t q = next_sig(m, a + 1);
				int qk = tkw(m, q);
				if (q < n->z && (qk == K_select || qk == K_with)) {
					if (ck) set(r, q, ck, ca, cd + r->m->st.delta[D_ANDOR_QUERY], why_of(r, D_ANDOR_QUERY));
					else if (eol) set(r, q, REL_LINE, a, D(D_LINE_QUERY));
					else set(r, q, REL_COL, a, D(D_PAREN_QUERY));
				}
				/* hanging: the ( alone, under the clause that holds it */
				uint32_t t = f->parent[i];
				if (k == N_DERIVED && t != UINT32_MAX && m->n[t].kind == N_TABLE) {
					uint32_t cl = f->parent[t];
					if (cl != UINT32_MAX && (m->n[cl].kind == N_JOIN || m->n[cl].kind == N_FROM)) set(r, a, REL_COL, first_sig(m, cl), 0, "a hanging ( under its clause");
				}
			}
			if (k == N_ROW) CHILDREN(ch, i) if (first_sig(m, ch) != a) set_node(r, ch, REL_COL, a, D(D_ROW_ITEM));
			if (k == N_COLUMNS) {   /* a token run: the item after ( or a comma */
				int d = 0;
				for (size_t t = a; t < n->z && t != rp; t++) {
					int tk = m->t[t].kind;
					if (tk == T_LP) d++;
					else if (tk == T_RP) d--;
					else if (d == 1 && !is_comment_kind(tk)) {
						size_t pv = t - 1;
						while (pv > a && is_comment_kind(m->t[pv].kind)) pv--;
						if (m->t[pv].kind == T_LP || m->t[pv].kind == T_COMMA) set(r, t, REL_COL, a, D(D_COLUMN));
					}
				}
			}
			break;
		}
		case N_ARGS: {
			/* a call's ( ending its line (`dbo.f(`): the arguments at the line's
			   indentation + 4, a ) starting a line under that indentation (
			   the first argument and the ) one step in) */
			if (m->t[a].kind != T_LP || r->brk[a] || !bm_ends_line(m, r->brk, a)) break;
			size_t rp = match_rp(m, a, n->z);
			CHILDREN(ch, i) set_node(r, ch, REL_LINE, a, D(D_ARG));
			if (rp != SIZE_MAX) set(r, rp, REL_LINE, a, 0, "a ) starting a line under the line of its (");
			break;
		}
		case N_WITH: {
			/* the first cte: its column list, as and ( under with; the query after it too */
			size_t cte = i + 1;
			if (cte < n->end && m->n[cte].kind == N_CTE) {
				CHILDREN(ch, cte) if (m->n[ch].kind == N_COLUMNS || m->n[ch].kind == N_SUBQUERY) set_node(r, ch, bk, a, 0, "a cte's ( under its with");
				for (size_t t = m->n[cte].a; t < m->n[cte].z; t++) if (tkw(m, t) == K_as) { set(r, t, bk, a, 0, "a cte's as under its with"); break; }
			}
			/* the ctes after the first: under the first (a leading comma moves to the line before) */
			if (cte < n->end && m->n[cte].kind == N_CTE)
				CHILDREN(ch, i) if (ch != cte && m->n[ch].kind == N_CTE && tkind_before(m, first_sig(m, ch)) == T_COMMA)
					{
						if (m->st.ctes_with) set_node(r, ch, bk, a, m->st.lead ? m->st.hang : 0, "a cte after a comma: under its with");
						else set_node(r, ch, REL_COL, first_sig(m, cte), 0, "a cte after a comma: under the first");
					}
			uint32_t par = f->parent[i];
			if (par != UINT32_MAX && n->end < m->n[par].end) set_node(r, n->end, bk, a, 0, "the query after its ctes under with");
			break;
		}
		case N_DECLARE: {
			/* first variable on the declare line: the rest under it (+8); declare
			   alone: every variable at +4 */
			size_t nth = 0;
			int alone = 0;
			CHILDREN(ch, i) if (m->n[ch].kind == N_VAR_DECL) {
				if (!nth++) {
					alone = r->brk[first_sig(m, ch)] != 0;
					if (alone) set_node(r, ch, bk, a, D(D_DECLARE_ALONE));
				} else if (alone) set_node(r, ch, bk, a, D(D_DECLARE_ALONE));
				else set_node(r, ch, bk, a, D(D_DECLARE_UNDER));
			}
			break;
		}
		case N_UPDATE: case N_DELETE:
			CHILDREN(ch, i) {
				int ck = m->n[ch].kind;
				if (ck == N_SET_LIST || ck == N_FROM || ck == N_WHERE || ck == N_OUTPUT) set_node(r, ch, bk, a, 0, "a clause under its update/delete");
			}
			break;
		case N_SET_LIST: {
			size_t nth = 0;
			int alone = m->st.set_alone && i + 1 < n->end && r->brk[first_sig(m, i + 1)];
			CHILDREN(ch, i) if (m->n[ch].kind == N_ASSIGN && (nth++ || alone)) set_node(r, ch, bk, a, D(alone ? D_SET_ALONE : D_SET_UNDER));
			break;
		}
		case N_INSERT:
			CHILDREN(ch, i) {
				int ck = m->n[ch].kind;
				if (ck == N_COLUMNS || ck == N_VALUES || ck == N_SELECT || ck == N_SETOP || ck == N_EXEC || ck == N_OUTPUT || ck == N_WITH)
					set_node(r, ch, bk, a, 0, "a part of an insert under its insert");
			}
			break;
		case N_VALUES: {
			uint32_t par = f->parent[i];
			int ins = par != UINT32_MAX && m->n[par].kind == N_INSERT;
			size_t row = i + 1 < n->end ? first_sig(m, i + 1) : a;
			CHILDREN(ch, i) {
				if (m->st.rows_first && ch != i + 1 && !r->brk[row]) set_node(r, ch, REL_COL, row, 0, "a values row under the first");
				else set_node(r, ch, REL_ACOL, ins ? first_sig(m, par) : a, 0, "a values row under its insert");
			}
			break;
		}
		case N_DECLARE_TABLE:
			CHILDREN(ch, i) if (m->n[ch].kind == N_COLUMNS) set_node(r, ch, bk, a, 0, "a table's ( under its declare/create");
			break;
		case N_MERGE: {
			size_t us = SIZE_MAX;
			for (size_t t = n->a; t < n->z; t++) if (tkw(m, t) == K_using) { us = t; set(r, t, bk, a, 0, "using under its merge"); break; }
			CHILDREN(ch, i) {
				int ck = m->n[ch].kind;
				if (ck == N_ON && us != SIZE_MAX && m->st.cond_on == BMS_COND_INDENT) set_node(r, ch, REL_COL, us, m->st.unit, "on one indent under its merge's using");
				else if (ck == N_ON && us != SIZE_MAX && m->st.cond_on == BMS_COND_UNDER) set_node(r, ch, REL_COL, us, 0, "on under its merge's using");
				else if (ck == N_ON && us != SIZE_MAX) set_node(r, ch, REL_RIGHT, us, 0, "on right-aligned with its merge's using");
				else if (ck == N_ON || ck == N_WHEN_MATCHED || ck == N_OUTPUT) set_node(r, ch, bk, a, 0, "a part of a merge under its merge");
			}
			break;
		}
		case N_WHEN_MATCHED: {
			for (size_t t = n->a + 1; t < n->z && tkw(m, t) != K_then; t++) {
				int w = tkw(m, t);
				if (w == K_and) { set_cond(r, t, a, m->st.cond, "the and of a when: right-aligned with when"); break; }
				if (w != K_not && w != K_matched && w != K_by && w != K_target && w != K_source) break;
			}
			for (size_t t = n->a; t < n->z; t++) {
				int w = tkw(m, t);
				if ((w == K_update || w == K_delete || w == K_insert) && t > n->a && tkw(m, t - 1) == K_then) { set(r, t, REL_COL, a, D(D_MERGE_ACTION)); break; }
			}
			CHILDREN(ch, i) {
				int ck = m->n[ch].kind;
				if (ck == N_SET_LIST || ck == N_COLUMNS || ck == N_VALUES) set_node(r, ch, REL_COL, a, D(D_MERGE_PART));
			}
			break;
		}
		case N_EXEC:
			CHILDREN(ch, i) if (m->n[ch].kind == N_EXEC_ARG) set_node(r, ch, bk, a, D(D_EXEC_ARG));
			break;
		}
	}
}

int bm_relations(Bm *m, const Facts *f, const uint8_t *brk, Rel *rel)
{
	size_t nt = m->nt;
	memset(rel, 0, sizeof *rel);
	rel->kind = m->al.realloc(m->al.ctx, NULL, nt + 1);
	rel->anchor = m->al.realloc(m->al.ctx, NULL, (nt + 1) * sizeof *rel->anchor);
	rel->delta = m->al.realloc(m->al.ctx, NULL, (nt + 1) * sizeof *rel->delta);
	rel->why = m->al.realloc(m->al.ctx, NULL, (nt + 1) * sizeof *rel->why);
	rel->lfirst = m->al.realloc(m->al.ctx, NULL, (nt + 1) * sizeof *rel->lfirst);
	if (!rel->kind || !rel->anchor || !rel->delta || !rel->why || !rel->lfirst) { m->oom = 1; bm_relations_free(m, rel); return -1; }
	memset(rel->kind, REL_NONE, nt + 1);
	for (size_t t = 0; t < nt; t++) rel->lfirst[t] = (uint32_t)(t == 0 || brk[t] ? t : rel->lfirst[t - 1]);
	for (size_t t = 0; t <= nt; t++) rel->anchor[t] = 0, rel->delta[t] = 0, rel->why[t] = 0;
	R r = { m, f, brk, rel, { { NULL, 0 } } };
	relations(&r);
	return 0;
}

void bm_relations_free(Bm *m, Rel *rel)
{
	m->al.realloc(m->al.ctx, rel->kind, 0);
	m->al.realloc(m->al.ctx, rel->anchor, 0);
	m->al.realloc(m->al.ctx, rel->delta, 0);
	m->al.realloc(m->al.ctx, (void *)rel->why, 0);
	m->al.realloc(m->al.ctx, (void *)rel->msgs, 0);
	m->al.realloc(m->al.ctx, rel->lfirst, 0);
	memset(rel, 0, sizeof *rel);
}

int32_t bm_rel_col(const Bm *m, const Rel *rel, const uint8_t *brk, const int32_t *col, size_t t)
{
	if (t >= m->nt) return -1;
	size_t a = rel->anchor[t];
	int32_t d = rel->delta[t];
	switch (rel->kind[t]) {
	case REL_ABS: return d;
	case REL_COL: d += col[a]; break;
	case REL_ACOL: d += bm_glued_semi(m, brk, a) ? col[a - 1] : col[a]; break;
	case REL_LINE: {   /* a line that starts with a leading comma: the item after it */
		size_t f = rel->lfirst[a];
		d += col[f] + (m->st.lead && m->t[f].kind == T_COMMA ? m->st.comma_w : 0);
		break;
	}
	case REL_RIGHT: return col[a] + (int32_t)(m->t[a].e - m->t[a].s) - (int32_t)(m->t[t].e - m->t[t].s) + d;
	default: return -1;
	}
	return d < 0 && rel->delta[t] < 0 ? 0 : d;   /* a comma left of an item near column 0 */
}
