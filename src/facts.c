/* Facts about a parsed text, shared by the checker and the printer: each
   token's line, column (code points) and flags, the region it is in (checked,
   generic, kept as written), and each node's parent and previous sibling.
   Facts only: no rule and no layout lives here. */
#include <string.h>
#include "bm.h"

static int is_comment_kind(int k) { return k == T_LCOMMENT || k == T_BCOMMENT; }
static int tkw(const Bm *m, size_t t) { return t < m->nt && m->t[t].kind == T_WORD ? m->t[t].kw : 0; }
/* token t is the word w (lowercase), in any case */
static int is_word_ci(const Bm *m, size_t t, const char *w)
{
	size_t n = strlen(w);
	if (m->t[t].kind != T_WORD || m->t[t].e - m->t[t].s != n) return 0;
	for (size_t i = 0; i < n; i++) {
		char ch = m->src[m->t[t].s + i];
		if ((ch >= 'A' && ch <= 'Z' ? ch + 32 : ch) != w[i]) return 0;
	}
	return 1;
}

int bm_facts(Bm *m, Facts *c)
{
	size_t nt = m->nt, nn = m->nn;
	BmAlloc *al = &m->al;
	memset(c, 0, sizeof *c);
	c->line = al->realloc(al->ctx, NULL, (nt + 1) * sizeof *c->line);
	c->col = al->realloc(al->ctx, NULL, (nt + 1) * sizeof *c->col);
	c->tf = al->realloc(al->ctx, NULL, nt + 1);
	c->mode = al->realloc(al->ctx, NULL, nt + 1);
	c->parent = al->realloc(al->ctx, NULL, (nn + 1) * sizeof *c->parent);
	c->nmode = al->realloc(al->ctx, NULL, nn + 1);
	c->prev = al->realloc(al->ctx, NULL, (nn + 1) * sizeof *c->prev);
	c->cond_up = al->realloc(al->ctx, NULL, (nn + 1) * sizeof *c->cond_up);
	c->setop_up = al->realloc(al->ctx, NULL, (nn + 1) * sizeof *c->setop_up);
	/* the stack of open nodes: as deep as the tree, not capped */
	uint32_t *stack = al->realloc(al->ctx, NULL, (nn + 1) * sizeof *stack);
	uint32_t *last_child = al->realloc(al->ctx, NULL, (nn + 1) * sizeof *last_child);
	c->kept = al->realloc(al->ctx, NULL, nt + 1);
	if (!c->line || !c->col || !c->tf || !c->mode || !c->parent || !c->nmode || !c->prev || !c->kept || !c->cond_up || !c->setop_up || !stack || !last_child) {
		al->realloc(al->ctx, stack, 0), al->realloc(al->ctx, last_child, 0);
		m->oom = 1;
		return -1;
	}
	memset(c->tf, 0, nt + 1);
	memset(c->kept, 0, nt + 1);
	memset(c->mode, MODE_CHECK, nt + 1);

	/* lines and columns (code points) */
	/* a UTF-8 byte order mark is not a column (the lexer skips it too) */
	size_t b = m->len >= 3 && !memcmp(m->src, "\xEF\xBB\xBF", 3) ? 3 : 0, line = 0, col = 0;
	for (size_t i = 0; i < nt; i++) {
		const Tok *t = &m->t[i];
		int first = i == 0;
		while (b < t->s) {
			if (m->src[b] == '\n') { line++, col = 0, first = 1; b++; continue; }
			size_t l;
			col = bm_col_step(m->src + b, t->s - b, &l, (uint32_t)col, m->st.tabw);
			b += l;
		}
		c->line[i] = (uint32_t)line, c->col[i] = (uint32_t)col;
		if (first) c->tf[i] |= TF_FIRST;
		while (b < t->e) {
			if (m->src[b] == '\n') { line++, col = 0, c->tf[i] |= TF_MULTI; b++; continue; }
			size_t l;
			col = bm_col_step(m->src + b, t->e - b, &l, (uint32_t)col, m->st.tabw);
			b += l;
		}
	}
	for (; b < m->len; b++) if (m->src[b] == '\n') line++;
	c->lines = m->len ? line + 1 : 0;

	/* parents and the mode of each node */
	size_t sp = 0;
	for (size_t i = 0; i < nn; i++) {
		while (sp && m->n[stack[sp - 1]].end <= i) sp--;
		c->parent[i] = sp ? (uint32_t)stack[sp - 1] : UINT32_MAX;
		c->prev[i] = sp ? (uint32_t)last_child[sp - 1] : UINT32_MAX;
		if (sp) last_child[sp - 1] = i;
		int k = m->n[i].kind, md = sp ? c->nmode[stack[sp - 1]] : MODE_CHECK;
		if (k == N_ERROR) md = MODE_SKIP;
		else if ((k == N_GENERIC || k == N_SET_OPTION) && md < MODE_GENERIC) md = MODE_GENERIC;
		c->nmode[i] = (uint8_t)md;
		if (sp) {
			uint32_t pa = (uint32_t)stack[sp - 1];
			int pk = m->n[pa].kind;
			c->cond_up[i] = pk == N_AND || pk == N_OR || pk == N_NOT ? c->cond_up[pa] : pa;
			c->setop_up[i] = pk == N_SETOP ? c->setop_up[pa] : pa;
		} else c->cond_up[i] = c->setop_up[i] = UINT32_MAX;
		last_child[sp] = UINT32_MAX, stack[sp++] = (uint32_t)i;
	}
	al->realloc(al->ctx, stack, 0), al->realloc(al->ctx, last_child, 0);
	int proc = (m->opts & BM_OPT_DIALECT) != 0;   /* Db2, PostgreSQL */
	for (size_t i = 0; i < nn; i++) {
		const Node *n = &m->n[i];
		if (c->nmode[i] != MODE_CHECK) for (uint32_t t = n->a; t < n->z && t < nt; t++) if (c->mode[t] < c->nmode[i]) c->mode[t] = c->nmode[i];
		if (n->kind == N_ERROR) for (uint32_t t = n->a; t < n->z && t < nt; t++) c->kept[t] = 1;
		switch (n->kind) {
		case N_UNARY:
			if (n->a < nt) c->tf[n->a] |= TF_UNARY;
			break;
		case N_BLOCK: case N_TRY: case N_CATCH: {
			/* the opener: BEGIN [TRY|CATCH] (Db2, PostgreSQL: also THEN, DO, LOOP,
			   REPEAT); the closer: the last END (the body of an if or a loop has
			   none: its END IF, END WHILE, END LOOP belongs to the if or the loop) */
			size_t o = n->a;
			while (o < n->z && is_comment_kind(m->t[o].kind)) o++;
			if (proc && o < n->z && m->t[o].kind == T_DOLLAR) {   /* PostgreSQL: a body's $$ .. $$ */
				c->tf[o] |= TF_OPENER;
				size_t e = n->z;
				while (e > o + 1 && is_comment_kind(m->t[e - 1].kind)) e--;
				if (e > o + 1 && m->t[e - 1].kind == T_DOLLAR) c->tf[e - 1] |= TF_CLOSER;
				break;
			}
			int ow = o < n->z ? tkw(m, o) : 0;
			if (ow == K_begin) {
				size_t o2 = o + 1;
				while (o2 < n->z && is_comment_kind(m->t[o2].kind)) o2++;
				if (o2 < n->z && (tkw(m, o2) == K_try || tkw(m, o2) == K_catch)) o = o2;
				c->tf[o] |= TF_OPENER;
			} else if (proc && (ow == K_then || ow == K_do || ow == K_loop || ow == K_repeat || ow == K_exception)) c->tf[o] |= TF_OPENER;
			if (proc && (ow == K_then || ow == K_do || ow == K_exception
			             || (ow == K_loop && c->parent[i] != UINT32_MAX && m->n[c->parent[i]].kind == N_WHILE))) break;
			for (size_t e = n->z; e-- > n->a; ) {
				int w = tkw(m, e), k2 = m->t[e].kind;
				if (w == K_end) { c->tf[e] |= TF_CLOSER; break; }
				/* end loop [label], end repeat, end label (a labelled begin) */
				int named = proc && e > n->a && (w == K_loop || w == K_repeat
				                                 || (k2 == T_WORD && (tkw(m, e - 1) == K_loop || tkw(m, e - 1) == K_repeat || tkw(m, e - 1) == K_end)));
				if (!(w == K_try || w == K_catch || k2 == T_SEMI || is_comment_kind(k2) || named)) break;
			}
			break;
		}
		case N_IF: case N_WHILE:
			if (proc) {   /* end if, end while, end for */
				size_t e = bm_proc_closer(m, i);
				if (e != SIZE_MAX) c->tf[e] |= TF_CLOSER;
			}
			break;
		case N_SETOP: {
			/* top level: no SUBQUERY, DERIVED or CTE between it and its statement */
			int top = 1;
			uint32_t up = c->setop_up[i];
			if (up != UINT32_MAX) {
				int pk = m->n[up].kind;
				if (pk == N_SUBQUERY || pk == N_DERIVED || pk == N_CTE || pk == N_PAREN || pk == N_ARGS) top = 0;
			}
			/* the keyword: the first token after the left operand (the first child) */
			size_t k = i + 1 < n->end ? m->n[i + 1].z : n->a;
			while (k < n->z && is_comment_kind(m->t[k].kind)) k++;
			if (top && k < n->z) {
				c->tf[k] |= TF_SETOP;
				if (tkw(m, k + 1) == K_all) c->tf[k + 1] |= TF_SETOP;
			}
			break;
		}
		case N_SET_OPTION:
			for (uint32_t t = n->a; t < n->z && t < nt; t++) c->tf[t] |= TF_SET_OPTION;
			for (uint32_t t = n->a; t + 1 < n->z; t++)
				if (is_word_ci(m, t, "identity_insert"))
					/* its table: every token up to the closing on/off */
					for (uint32_t k = t + 1; k < n->z && !is_word_ci(m, k, "on") && !is_word_ci(m, k, "off") && m->t[k].kind != T_SEMI; k++) c->tf[k] |= TF_IDENT_NEXT;
			break;
		}
	}
	/* -- fmt: off .. -- fmt: on */
	int off = 0;
	for (size_t i = 0; i < nt; i++) {
		const Tok *t = &m->t[i];
		if (t->kind == T_LCOMMENT) {
			const char *s = m->src + t->s + 2, *e = m->src + t->e;
			while (s < e && *s == ' ') s++;
			/* the directive is the whole word: `fmt: offset` is a comment */
			if (e - s >= 8 && !memcmp(s, "fmt: off", 8) && (e - s == 8 || s[8] == ' ' || s[8] == '\t')) off = 1;
			else if (e - s >= 7 && !memcmp(s, "fmt: on", 7) && (e - s == 7 || s[7] == ' ' || s[7] == '\t')) off = 0;
		}
		if (off) c->mode[i] = MODE_SKIP, c->kept[i] = 0;
		if (m->keep && m->keep[i] && c->mode[i] != MODE_SKIP) c->mode[i] = MODE_SKIP, c->kept[i] = 1;
	}
	/* a node all of whose tokens are kept as written is not checked either */
	uint32_t *run = m->al.realloc(m->al.ctx, NULL, (nt + 1) * sizeof *run);
	if (!run) { m->oom = 1; return -1; }
	run[0] = 0;
	for (size_t i = 0; i < nt; i++) run[i + 1] = run[i] + (c->mode[i] == MODE_SKIP);
	for (size_t i = 0; i < nn; i++) {
		const Node *n = &m->n[i];
		size_t a = n->a < nt ? n->a : nt, z = n->z < nt ? n->z : nt;
		if (z > a && run[z] - run[a] == z - a) c->nmode[i] = MODE_SKIP;
	}
	m->al.realloc(m->al.ctx, run, 0);
	return 0;
}

int bm_kept_start(const Bm *m, const Facts *f, size_t t)
{
	return t < m->nt && f->kept[t] && !(t && f->mode[t - 1] == MODE_SKIP);
}
int bm_kept_gap(const Bm *m, const Facts *f, size_t t)
{
	/* after a region kept as written (-- fmt: off); not after a kept range
	   (an unparsed statement, one the formatter gave up on): the line after
	   it is placed like any other */
	if (t && f->mode[t - 1] == MODE_SKIP && !f->kept[t - 1]) return 1;
	/* inside a region; not before a range the formatter kept */
	return t < m->nt && f->mode[t] == MODE_SKIP && !bm_kept_start(m, f, t);
}

void bm_facts_free(Bm *m, Facts *c)
{
	m->al.realloc(m->al.ctx, c->line, 0);
	m->al.realloc(m->al.ctx, c->col, 0);
	m->al.realloc(m->al.ctx, c->tf, 0);
	m->al.realloc(m->al.ctx, c->mode, 0);
	m->al.realloc(m->al.ctx, c->parent, 0);
	m->al.realloc(m->al.ctx, c->nmode, 0);
	m->al.realloc(m->al.ctx, c->prev, 0);
	m->al.realloc(m->al.ctx, c->cond_up, 0);
	m->al.realloc(m->al.ctx, c->setop_up, 0);
	m->al.realloc(m->al.ctx, c->kept, 0);
	memset(c, 0, sizeof *c);
}
