/* The T-SQL parser: statements, clauses and expressions, as a tree of token
   ranges in pre-order (Node.end: the index after the subtree).

   T-SQL needs no `;`, so a statement ends where its grammar ends and the next
   token starts the next one.  A statement that does not parse becomes an ERROR
   node running to the next statement keyword that starts a line (inside the
   same block), so one problem does not take its neighbours down.  Statements
   the layout does not model (DDL, permissions, options) are GENERIC token runs
   ending the same way: the printer keeps them as written. */
#include <string.h>
#include "bm.h"

/* a statement that failed, by its first token: replayed instead of parsed
   again. A failed block parsed inside a failed block runs to the same place,
   so without it each unclosed BEGIN is parsed once per enclosing one
   (exponential). A statement's parse depends only on where it starts (the
   token before it is always the last one consumed), except at the depth
   limit: a failure there is kept too, so a statement nested past the limit
   stays failed where a shallower parse might have read it (kept as written,
   with its finding), rather than the blocks around it being parsed again
   (exponential once more, past 400 unclosed blocks). */
typedef struct Link { uint32_t z, end; uint16_t kind; } Link;   /* an operator of a chain: its node, built when the chain ends */
typedef struct {
	size_t err_at;     /* where it failed, +1 (0: not failed) */
	size_t nested_at;  /* its first nested finding's offset, or SIZE_MAX */
	int deep;          /* it failed at the nesting limit */
} Memo;

typedef struct {
	Bm *m;
	size_t pos;        /* next token (may be a comment) */
	size_t last;       /* last significant token consumed, +1 (0: none) */
	int err;           /* the current statement failed */
	size_t err_at;     /* the token where it failed */
	int depth;         /* recursion depth, bounded */
	int tmpl;          /* BM_OPT_TEMPLATE: pieces of constructs are statements */
	unsigned dialect;  /* opts & BM_OPT_DIALECT: 0 T-SQL, BM_OPT_DB2, BM_OPT_PG */
	Memo *memo;        /* per token: the statement starting there failed (NULL: none yet) */
	int want_end;      /* Db2, PostgreSQL: the word after END the open construct takes (K_if
	                      for END IF), 0 for a plain END; a statement starts with 0 */
	int body;          /* PostgreSQL: inside a routine body (or a template: a piece of one),
	                      where BEGIN opens a block, not a transaction */
	struct Link *links;   /* the operators of the chains being parsed (chain_op), innermost last */
	size_t nlinks, clinks;
	int deep;          /* the current statement failed at the depth limit (its message says so) */
} P;
#define PROCEDURAL(p) ((p)->dialect != 0)   /* Db2 or PostgreSQL: if .. then .. end if, loops, ; ends statements */
#define DB2(p) ((p)->dialect == BM_OPT_DB2)
#define PG(p) ((p)->dialect == BM_OPT_PG)


/* ---- tokens ---- */

static int is_comment(const Tok *t) { return t->kind == T_LCOMMENT || t->kind == T_BCOMMENT; }
static size_t sig(P *p, int n)
{
	for (size_t i = p->pos; i < p->m->nt; i++)
		if (!is_comment(&p->m->t[i]) && !n--) return i;
	return p->m->nt;
}
static int kind(P *p, int n) { size_t i = sig(p, n); return i < p->m->nt ? p->m->t[i].kind : -1; }
static int kw(P *p, int n) { size_t i = sig(p, n); return i < p->m->nt && p->m->t[i].kind == T_WORD ? p->m->t[i].kw : 0; }
/* the end of the text, GO, or (PostgreSQL) the closing tag of the body around */
static int at_end(P *p)
{
	size_t i = sig(p, 0);
	if (i >= p->m->nt) return 1;
	const Tok *t = &p->m->t[i];
	return t->kind == T_GO || (t->kind == T_DOLLAR && t->kw == 2);
}
/* PostgreSQL: a body's opening tag at n */
static int dollar_open(P *p, int n) { size_t i = sig(p, n); return i < p->m->nt && p->m->t[i].kind == T_DOLLAR && p->m->t[i].kw == 1; }
static int op(P *p, int n, const char *s)
{
	size_t i = sig(p, n);
	if (i >= p->m->nt || p->m->t[i].kind != T_OP) return 0;
	const Tok *t = &p->m->t[i];
	return t->e - t->s == strlen(s) && !memcmp(p->m->src + t->s, s, t->e - t->s);
}
/* the word at n, compared without case to s (for words outside the table) */
static int word_is(P *p, int n, const char *s)
{
	size_t i = sig(p, n);
	if (i >= p->m->nt || p->m->t[i].kind != T_WORD) return 0;
	const Tok *t = &p->m->t[i];
	size_t len = t->e - t->s;
	if (len != strlen(s)) return 0;
	for (size_t j = 0; j < len; j++) {
		char c = p->m->src[t->s + j];
		if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != s[j]) return 0;
	}
	return 1;
}
static int reserved(P *p, int w) { return bm_reserved_in(w, p->dialect); }
/* the word of the last significant token consumed, 0 if none or not a word */
static int last_kw(P *p) { return p->last && p->m->t[p->last - 1].kind == T_WORD ? p->m->t[p->last - 1].kw : 0; }
static void fail(P *p) { if (!p->err) p->err_at = sig(p, 0); p->err = 1; }
/* the nesting limit: the statement fails, and says why */
static void deep_fail(P *p) { if (!p->err) p->deep = 1; fail(p); p->depth--; }
static size_t bump(P *p, int role)
{
	size_t i = sig(p, 0);
	if (i >= p->m->nt) { fail(p); return i; }
	p->m->t[i].role = (uint8_t)role;
	p->pos = i + 1, p->last = i + 1;
	return i;
}
static int eat_kw(P *p, int k) { if (kw(p, 0) == k) { bump(p, R_KEYWORD); return 1; } return 0; }
static int eat_kind(P *p, int k) { if (kind(p, 0) == k) { bump(p, R_NONE); return 1; } return 0; }
static int eat_op(P *p, const char *s) { if (op(p, 0, s)) { bump(p, R_NONE); return 1; } return 0; }
static void need_kw(P *p, int k) { if (!eat_kw(p, k)) fail(p); }
static void need_kind(P *p, int k) { if (!eat_kind(p, k)) fail(p); }

/* the significant token at n starts its line */
static int line_start(P *p, int n)
{
	size_t i = sig(p, n);
	if (i >= p->m->nt) return 1;
	const char *s = p->m->src;
	size_t b = i ? p->m->t[i - 1].e : 0;
	return !i || memchr(s + b, '\n', p->m->t[i].s - b) != NULL;
}

/* ---- nodes ---- */

static size_t open_(P *p, int k)
{
	Bm *m = p->m;
	if (!GROW(m, m->n, m->nn, m->cn)) { m->oom = 1; fail(p); return 0; }
	Node *n = &m->n[m->nn];
	n->a = (uint32_t)sig(p, 0), n->z = n->a, n->end = 0, n->kind = (uint16_t)k, n->flags = 0;
	return m->nn++;
}
static void close_(P *p, size_t at)
{
	Bm *m = p->m;
	if (m->oom || at >= m->nn) return;
	Node *n = &m->n[at];
	if (p->last > n->a) n->z = (uint32_t)p->last;
	n->end = (uint32_t)m->nn;
}
/* wraps the nodes from mark on (closed, a left operand) in a new node opened before them */
static size_t wrap(P *p, size_t mark, int k)
{
	Bm *m = p->m;
	if (mark >= m->nn) { fail(p); return mark; }   /* no operand: primary() emitted no node */
	if (!GROW(m, m->n, m->nn, m->cn)) { m->oom = 1; fail(p); return mark; }
	memmove(&m->n[mark + 1], &m->n[mark], (m->nn - mark) * sizeof *m->n);
	m->nn++;
	for (size_t i = mark + 1; i < m->nn; i++) m->n[i].end++;
	Node *n = &m->n[mark];
	n->a = m->n[mark + 1].a, n->z = n->a, n->end = 0, n->kind = (uint16_t)k, n->flags = 0;
	return mark;
}
/* A left-leaning chain (a + b + c, a and b and c, q union r union s): wrapping the left operand once per
   operator shifts every node after it each time (quadratic).  Instead chain_op notes each operator and
   chain_close its end; chain_end inserts all the nodes at the operand's mark in one move.  The result
   is the tree wrap() builds: the last operator outermost, the first innermost. */
static int chain_op(P *p, size_t mark, int k)
{
	Bm *m = p->m;
	if (mark >= m->nn) { fail(p); return 0; }   /* no operand: primary() emitted no node */
	if (p->nlinks == p->clinks) {
		size_t c = p->clinks ? p->clinks * 2 : 64;
		Link *l = m->al.realloc(m->al.ctx, p->links, c * sizeof *l);
		if (!l) { m->oom = 1; fail(p); return 0; }
		p->links = l, p->clinks = c;
	}
	p->links[p->nlinks++] = (Link){ 0, 0, (uint16_t)k };
	return 1;
}
/* the operand after the operator last noted is parsed */
static void chain_close(P *p, size_t mark)
{
	Bm *m = p->m;
	Link *l = &p->links[p->nlinks - 1];
	uint32_t a = m->n[mark].a;
	l->z = p->last > a ? (uint32_t)p->last : a;
	l->end = (uint32_t)m->nn;
}
/* the chain that began with the operator at links[base] ends: its nodes go in before the operand at mark */
static void chain_end(P *p, size_t mark, size_t base)
{
	Bm *m = p->m;
	size_t k = p->nlinks - base;
	if (!k) return;
	if (m->oom || mark >= m->nn || !GROW(m, m->n, m->nn + k - 1, m->cn)) { m->oom = 1; fail(p); p->nlinks = base; return; }
	memmove(&m->n[mark + k], &m->n[mark], (m->nn - mark) * sizeof *m->n);
	for (size_t i = mark + k; i < m->nn + k; i++) m->n[i].end += (uint32_t)k;
	uint32_t a = m->n[mark + k].a;
	for (size_t j = 0; j < k; j++) {   /* operator j + 1 of k: j-th from the inside, so the (k - 1 - j)-th node from the mark */
		const Link *l = &p->links[base + j];
		Node *n = &m->n[mark + k - 1 - j];
		n->a = a, n->z = l->z, n->end = l->end + (uint32_t)k, n->kind = l->kind, n->flags = 0;
	}
	m->nn += k;
	p->nlinks = base;
}
static void leaf(P *p, int k, int role) { size_t n = open_(p, k); bump(p, role); close_(p, n); }

/* ---- words that start statements ---- */

static int starter_kw(int k)
{
	switch (k) {
	case K_select: case K_insert: case K_update: case K_delete: case K_merge: case K_declare: case K_set:
	case K_if: case K_while: case K_begin: case K_exec: case K_execute: case K_return: case K_throw:
	case K_raiserror: case K_print: case K_commit: case K_rollback: case K_save: case K_open: case K_fetch:
	case K_close: case K_deallocate: case K_goto: case K_break: case K_continue: case K_create: case K_alter:
	case K_drop: case K_truncate: case K_waitfor: case K_use: case K_with: case K_grant: case K_revoke:
	case K_deny: case K_kill: case K_dbcc: case K_backup: case K_restore: case K_checkpoint:
	case K_reconfigure: case K_bulk: case K_enable: case K_disable:
		return 1;
	}
	return 0;
}
/* a statement may start at n: a starter (WITH only before a CTE), or a label */
static int cte_ahead(P *p, int n)
{
	int r = PG(p) && word_is(p, n + 1, "recursive");   /* PostgreSQL: with recursive x as */
	int k = kind(p, n + 1 + r);
	return kw(p, n) == K_with && (k == T_WORD || k == T_QNAME || k == T_PARAM)
	    && (kw(p, n + 2 + r) == K_as || kind(p, n + 2 + r) == T_LP);
}
/* Db2 and PostgreSQL: for v as (a loop over a query), get diagnostics */
static int for_loop_ahead(P *p, int n)
{
	int k = kind(p, n + 1);
	return kw(p, n) == K_for && (((k == T_WORD || k == T_QNAME) && kw(p, n + 2) == K_as) || kw(p, n + 1) == K_select || cte_ahead(p, n + 1));
}
/* Db2 statements kept as written (GENERIC) */
static int proc_generic(P *p, int n)
{
	return (word_is(p, n, "get") && word_is(p, n + 1, "diagnostics")) || word_is(p, n, "savepoint") || word_is(p, n, "prepare")
	    || (word_is(p, n, "release") && word_is(p, n + 1, "savepoint")) || word_is(p, n, "describe") || word_is(p, n, "allocate")
	    || word_is(p, n, "associate") || (kw(p, n) == K_execute && word_is(p, n + 1, "immediate"));
}
static int proc_starter(P *p, int n)
{
	int k = kw(p, n);
	return k == K_call || k == K_leave || k == K_iterate || k == K_loop || k == K_repeat || k == K_signal || k == K_resignal
	    || k == K_values || for_loop_ahead(p, n) || proc_generic(p, n);
}
static int pg_starter(P *p, int n);
/* statements kept as written whose first word is no keyword of ours: T-SQL REVERT, Db2 LABEL ON / COMMENT ON */
static int generic_word(P *p, int n)
{
	return (PG(p) && kind(p, n) == T_WORD && p->m->src[p->m->t[sig(p, n)].s] == '\\') || word_is(p, n, "revert") || (DB2(p) && word_is(p, n, "label") && kw(p, n + 1) == K_on);
}
static int stmt_start(P *p, int n)
{
	int k = kw(p, n);
	if (generic_word(p, n)) return line_start(p, n) || (p->last && p->m->t[p->last - 1].kind == T_SEMI);
	if (k == K_with) return cte_ahead(p, n);
	if (k == K_throw || k == K_enable || k == K_disable) return line_start(p, n);
	if (DB2(p) && proc_starter(p, n)) return 1;
	if (PG(p) && pg_starter(p, n)) return 1;
	return starter_kw(k) || kind(p, n) == T_SEMI;
}
/* a statement word of the dialect's own (Db2 SQL PL, PL/pgSQL) at n */
static int dialect_starter(P *p, int n) { return DB2(p) ? proc_starter(p, n) : pg_starter(p, n); }
/* PostgreSQL: a body at its opening tag, kept as written: up to its closing tag */
static void skip_body(P *p)
{
	int d = 0;
	do {
		size_t i = sig(p, 0);
		if (i >= p->m->nt) { fail(p); return; }
		if (p->m->t[i].kind == T_DOLLAR) d += p->m->t[i].kw == 1 ? 1 : -1;
		bump(p, R_NONE);
	} while (d > 0);
}
/* Db2 and PostgreSQL: the word after END that names what it closes */
static int end_word(int w) { return w == K_if || w == K_while || w == K_for || w == K_loop || w == K_repeat || w == K_case; }
/* where error recovery and generic statements stop: a statement keyword (or
   END, ELSE) at bracket depth 0 that starts its line, a `;`, or the batch's end */
/* a clause of a statement starting with `first` that is also a statement keyword:
   UPDATE .. SET, INSERT .. SELECT, MERGE .. WHEN MATCHED THEN UPDATE, a CTE's
   query, a cursor's query */
static int own_clause(int first, int w)
{
	switch (first) {
	case K_update: return w == K_set;
	case K_insert: return w == K_select || w == K_with || w == K_exec || w == K_execute || w == K_values;
	case K_merge: return w == K_update || w == K_insert || w == K_delete || w == K_set || w == K_values;
	case K_with: return w == K_select || w == K_insert || w == K_update || w == K_delete || w == K_merge || w == K_set;
	case K_declare: return w == K_select || w == K_with || w == K_for;
	}
	return 0;
}
static int word_is_tok(P *p, size_t t, const char *s);
/* the text so far cannot end a statement: it stops at a comma, or at a word that wants more (grant, create
   table, create index concurrently, ... on), so a statement word on the next line belongs to it */
static int dangling(P *p, int first)
{
	if (!p->last) return 0;
	size_t t = p->last - 1;
	if (p->m->t[t].kind == T_COMMA) return 1;
	/* a word that opens a statement (or a modifier before the object) wants what follows it */
	static const char *const lead[] = { "grant", "deny", "revoke", "create", "alter", "drop", "table", "index", "concurrently", "unique", "clustered",
	                                    "nonclustered", "global", "temporary", NULL };
	for (int i = 0; lead[i]; i++) if (word_is_tok(p, t, lead[i])) return first != K_set;   /* SET x = TABLE .. is no statement's start */
	/* a word that wants an object after it: only in a grant, a deny, a revoke, a create. At the end of another
	   statement it is a value or an option (SET NOCOUNT ON, ALTER DATABASE .. SET .. ON, BACKUP .. WITH ..) */
	static const char *const more[] = { "on", "to", "from", "with", NULL };
	if (first == K_grant || first == K_deny || first == K_revoke || first == K_create)
		for (int i = 0; more[i]; i++) if (word_is_tok(p, t, more[i])) return 1;
	return 0;   /* `option` ends WITH GRANT OPTION and WITH CHECK OPTION */
}
static void skip_rest(P *p, int stop_on_semi)
{
	int d = 0, c = 0, b = 0;   /* bracket depth, open CASEs (their ELSE and END do not stop), open BEGINs */
	int first = last_kw(p);   /* the statement's first word */
	/* Db2, PostgreSQL: open IF, CASE (a statement), WHILE, FOR, LOOP, REPEAT
	   (closed by END IF, ...), the failed statement's own among them; while one
	   is open, its statements' `;` and first words do not stop. PostgreSQL: every
	   loop has one LOOP (while .. loop, for .. loop), so LOOP counts, not WHILE or FOR */
	int ctl = PROCEDURAL(p) && (first == K_if || first == K_case || first == K_loop
	                            || (!PG(p) && (first == K_while || first == K_for || first == K_repeat)));
	while (!at_end(p)) {
		int k = kind(p, 0), w = kw(p, 0);
		if (k == T_DOLLAR) { skip_body(p); continue; }   /* PostgreSQL: a body inside, as written */
		if (PROCEDURAL(p) && !d) {
			int pw = last_kw(p);
			int at_statement = !p->last || pw == K_then || pw == K_else || pw == K_loop || pw == K_do || pw == K_begin
			                   || pw == K_repeat || p->m->t[p->last - 1].kind == T_SEMI;
			if (w == K_end && end_word(kw(p, 1)) && ctl) { ctl--; bump(p, R_KEYWORD); bump(p, R_KEYWORD); continue; }
			if (w == K_end && kw(p, 1) == K_case && c) { c--; bump(p, R_KEYWORD); bump(p, R_KEYWORD); continue; }
			if (pw != K_end && (PG(p) ? w == K_loop || ((w == K_if || w == K_case) && at_statement)
			                          : w == K_while || w == K_loop || w == K_repeat || for_loop_ahead(p, 0)
			                            || ((w == K_if || w == K_case) && at_statement))) {
				ctl++;
				if (w == K_case) { bump(p, R_KEYWORD); continue; }   /* a case statement: closed by END CASE */
			}
			if ((w == K_elseif || (PG(p) && w == K_elsif)) && ctl) { bump(p, R_KEYWORD); continue; }
			if (w == K_else && ctl && !c) { bump(p, R_KEYWORD); continue; }
		}
		int open = PROCEDURAL(p) && ctl;
		if (w == K_case) c++;
		else if (w == K_end && c) { c--; bump(p, R_KEYWORD); continue; }
		else if (w == K_else && c) { bump(p, R_KEYWORD); continue; }
		else if (w == K_begin && !d) {   /* a block inside the failed text; not BEGIN TRAN */
			int nx = kw(p, 1);
			if (nx != K_tran && nx != K_transaction && nx != K_distributed) b++;
		} else if (w == K_end && !d && b) { b--; bump(p, R_KEYWORD); continue; }
		/* an END the failed text did not open closes the block around it, also
		   mid-line (`if @x = 1 begin bad(1) return end`) */
		if (!d && w == K_end && p->last) break;
		if (!d && (w == K_end || w == K_else || (w == K_elseif && PROCEDURAL(p)) || (w == K_elsif && PG(p))
		           || (stmt_start(p, 0) && !own_clause(first, w) && !open && !dangling(p, first)))
		    && line_start(p, 0) && p->last) break;
		if (!d && k == T_SEMI && !open) { if (stop_on_semi) bump(p, R_NONE); break; }
		if (k == T_LP) d++;
		else if (k == T_RP) { if (!d) break; d--; }
		bump(p, w && reserved(p, w) ? R_KEYWORD : R_NONE);
	}
}

/* ---- names and types ---- */

static int name_kind(int k) { return k == T_WORD || k == T_QNAME || k == T_PARAM; }
/* a word that can be a name here: not reserved */
static int nameish(P *p, int n)
{
	int k = kind(p, n);
	if (k == T_QNAME || k == T_PARAM) return 1;
	return k == T_WORD && !reserved(p, kw(p, n));
}
/* a.b.c, with empty parts (a..b) and a final * */
static void dotted(P *p, int role)
{
	size_t n = open_(p, N_NAME);
	if (kind(p, 0) == T_DOT) ; else bump(p, role);
	while (kind(p, 0) == T_DOT) {
		bump(p, R_NONE);
		if (op(p, 0, "*")) { bump(p, R_NONE); break; }
		if (name_kind(kind(p, 0))) bump(p, role);
	}
	close_(p, n);
}
static void pg_type(P *p);
static int pg_type_words(P *p, int n);
static void type_(P *p)
{
	size_t n = open_(p, N_TYPE);
	if (PG(p)) { pg_type(p); close_(p, n); return; }
	if (name_kind(kind(p, 0)) || kw(p, 0)) dotted(p, R_TYPE); else fail(p);
	if (kind(p, 0) == T_LP) {   /* (max), (10), (10, 2) */
		bump(p, R_NONE);
		while (!p->err && kind(p, 0) != T_RP && !at_end(p)) bump(p, R_NONE);
		need_kind(p, T_RP);
	}
	if (DB2(p)) {   /* Db2: varchar(10) ccsid 1208, char(16) for bit data */
		if (word_is(p, 0, "ccsid") && kind(p, 1) == T_NUMBER) { bump(p, R_KEYWORD); bump(p, R_NONE); }
		if (kw(p, 0) == K_for && (word_is(p, 1, "bit") || word_is(p, 1, "sbcs") || word_is(p, 1, "mixed")) && word_is(p, 2, "data")) {
			bump(p, R_KEYWORD); bump(p, R_KEYWORD); bump(p, R_KEYWORD);
		}
	}
	close_(p, n);
}
/* balanced brackets as one token run: hints, options, definitions */
static void paren_run(P *p)
{
	int d = 0;
	do {
		int k = kind(p, 0);
		if (k < 0 || k == T_GO) { fail(p); return; }
		if (k == T_LP) d++;
		else if (k == T_RP) d--;
		int w = kw(p, 0);
		bump(p, w && reserved(p, w) ? R_KEYWORD : R_NONE);
	} while (d > 0);
}

/* ---- expressions ---- */

static void expr(P *p);
static void query(P *p);
static void statement(P *p);
static void insert_(P *p);
static void update_(P *p);
static void delete_(P *p);
static void merge_(P *p);
static void list(P *p, int stop1, int stop2);
static void stray_end(P *p);

/* a query at n, through brackets (no deeper than the parser nests) */
static int query_ahead(P *p, int n)
{
	for (int i = 0; i < p->m->maxdepth; i++, n++) {
		if (kw(p, n) == K_select || cte_ahead(p, n)) return 1;
		if (kind(p, n) != T_LP) return 0;
	}
	return 0;
}

static int word_is_tok(P *p, size_t t, const char *s);
static void args_(P *p);
static void order_items(P *p);
/* Db2 and PostgreSQL: arguments the expression grammar does not read (json_table
   .. columns (..), json_query(x format json returning clob), json_object(key ..
   value ..)) are a GENERIC token run, kept as written */
static int json_or_xml(P *p)
{
	if (!p->last) return 0;
	const Tok *k = &p->m->t[p->last - 1];
	const char *s = p->m->src + k->s;
	size_t len = k->e - k->s;
	if (k->kind != T_WORD) return 0;
	char low[6] = { 0 };
	for (size_t j = 0; j < len && j < 5; j++) low[j] = (char)(s[j] >= 'A' && s[j] <= 'Z' ? s[j] + 32 : s[j]);
	return (len > 5 && !memcmp(low, "json_", 5)) || (len > 3 && !memcmp(low, "xml", 3));
}
/* T-SQL rowset functions whose arguments are options, not expressions: openrowset(bulk 'f', format = 'CSV') */
static int rowset_fn(P *p)
{
	return p->last && (word_is_tok(p, p->last - 1, "openrowset") || word_is_tok(p, p->last - 1, "opendatasource") || word_is_tok(p, p->last - 1, "openquery"));
}
static void args(P *p)
{
	if (p->err || kind(p, 0) != T_LP || !((PROCEDURAL(p) && json_or_xml(p)) || rowset_fn(p))) { args_(p); return; }
	Bm *m = p->m;
	size_t pos = p->pos, last = p->last, nn = m->nn, nf = m->nf;
	args_(p);
	if (!p->err || m->oom) return;
	p->pos = pos, p->last = last, m->nn = nn, m->nf = nf, p->err = 0;
	size_t n = open_(p, N_GENERIC);
	paren_run(p);
	close_(p, n);
}
static void args_(P *p)
{
	size_t n = open_(p, N_ARGS);
	need_kind(p, T_LP);
	if (op(p, 0, "*")) leaf(p, N_STAR, R_NONE);
	else if (kind(p, 0) != T_RP) {
		if (!eat_kw(p, K_distinct)) eat_kw(p, K_all);
		if (word_is(p, 0, "leading") || word_is(p, 0, "trailing") || word_is(p, 0, "both")) bump(p, R_KEYWORD);   /* trim(leading ..) */
		for (;;) {
			if (PROCEDURAL(p) && name_kind(kind(p, 0)) && op(p, 1, "=>")) { bump(p, R_NAME); bump(p, R_NONE); }   /* name => value */
			if (kw(p, 0) == K_select || cte_ahead(p, 0)) query(p); else if (kw(p, 0) != K_from) expr(p);   /* (select ..) is an operand */
			if (!p->err && eat_kw(p, K_from)) expr(p);   /* trim('x' from y), trim(from y) */
			/* PostgreSQL: substring(x from 1 for 2), overlay(x placing y from 1), string_agg(x, ',' order by y) */
			while (PG(p) && !p->err && (kw(p, 0) == K_for || kw(p, 0) == K_from || word_is(p, 0, "placing"))) { bump(p, R_KEYWORD); expr(p); }
			if (PG(p) && !p->err && kw(p, 0) == K_order && kw(p, 1) == K_by) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); order_items(p); }
			if (p->err || !eat_kind(p, T_COMMA)) break;
		}
	}
	need_kind(p, T_RP);
	close_(p, n);
}
/* .method(args) calls on a value: @x.nodes('..'), (select .. for xml ..).value('.', ..) */
static void methods(P *p)
{
	while (kind(p, 0) == T_DOT && name_kind(kind(p, 1))) {
		bump(p, R_NONE); bump(p, R_FUNCTION);
		if (kind(p, 0) == T_LP) args(p);
	}
}
static void order_items(P *p)
{
	for (;;) {
		expr(p);
		if (!eat_kw(p, K_asc)) eat_kw(p, K_desc);
		if (PG(p) && word_is(p, 0, "nulls") && (word_is(p, 1, "first") || word_is(p, 1, "last"))) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); }
		if (p->err || !eat_kind(p, T_COMMA)) break;
	}
}
/* ( [window] [partition by ..] [order by ..] [frame] ): an over's, a window clause's */
static void over_spec(P *p)
{
	need_kind(p, T_LP);
	/* over (w order by ..): the named window it extends (SQL Server 2022) */
	if (nameish(p, 0) && kw(p, 0) != K_partition && kw(p, 0) != K_order && !word_is(p, 0, "rows") && !word_is(p, 0, "range")
	    && !word_is(p, 0, "groups"))
		bump(p, R_NAME);
	if (eat_kw(p, K_partition)) {
		need_kw(p, K_by);
		for (;;) { expr(p); if (p->err || !eat_kind(p, T_COMMA)) break; }
	}
	if (eat_kw(p, K_order)) { need_kw(p, K_by); order_items(p); }
	while (!p->err && kind(p, 0) != T_RP && !at_end(p)) {   /* rows / range frame */
		int w = kw(p, 0);
		bump(p, w ? R_KEYWORD : R_NONE);
	}
	need_kind(p, T_RP);
}
static void over(P *p)
{
	size_t n = open_(p, N_OVER);
	need_kw(p, K_over);
	if (kind(p, 0) != T_LP && nameish(p, 0)) bump(p, R_NAME);   /* over w: a named window */
	else over_spec(p);
	close_(p, n);
}
static void case_(P *p)
{
	size_t n = open_(p, N_CASE);
	need_kw(p, K_case);
	if (kw(p, 0) != K_when) expr(p);
	while (!p->err && kw(p, 0) == K_when) {
		size_t w = open_(p, N_WHEN);
		bump(p, R_KEYWORD);
		expr(p);
		size_t t = open_(p, N_THEN);
		need_kw(p, K_then);
		expr(p);
		close_(p, t);
		close_(p, w);
	}
	if (kw(p, 0) == K_else) {
		size_t e = open_(p, N_CASE_ELSE);
		bump(p, R_KEYWORD);
		expr(p);
		close_(p, e);
	}
	need_kw(p, K_end);
	close_(p, n);
}
/* cast(x as t), convert(t, x [, style]), parse(x as t [using c]) */
static void cast_(P *p, int conv)
{
	size_t n = open_(p, N_CAST);
	bump(p, R_FUNCTION);
	need_kind(p, T_LP);
	if (conv) { type_(p); need_kind(p, T_COMMA); expr(p); if (eat_kind(p, T_COMMA)) expr(p); }
	else {
		expr(p);
		need_kw(p, K_as);
		type_(p);
		if (word_is(p, 0, "using")) { bump(p, R_KEYWORD); expr(p); }
	}
	need_kind(p, T_RP);
	close_(p, n);
}
/* reserved words that are functions or values */
static int niladic(int k) { return k == K_current_timestamp || k == K_current_user || k == K_session_user || k == K_system_user || k == K_user || k == K_current_date || k == K_current_time; }
static int func_kw(int k) { return k == K_coalesce || k == K_nullif || k == K_left || k == K_right; }

/* a query in brackets starts at sig(p, 0), a `(`: its content is a query, and
   when that content is itself bracketed, `)`, a set operator or ORDER BY follows
   it ((select ..) union (select ..)); else it is an expression: ((select ..) / 10) */
static size_t sig_from(const Bm *m, size_t i) { while (i < m->nt && is_comment(&m->t[i])) i++; return i; }
static int kw_at(const Bm *m, size_t i) { return i < m->nt && m->t[i].kind == T_WORD ? m->t[i].kw : 0; }
static int bracketed_query(const Bm *m, size_t i)
{
	for (int levels = 0; levels < 64; levels++) {   /* i: a `(` */
		size_t j = sig_from(m, i + 1);
		int w = kw_at(m, j);
		if (w == K_select || w == K_with) return 1;
		if (j >= m->nt || m->t[j].kind != T_LP) return 0;
		/* the `)` closing j, and what follows it */
		size_t e = j + 1;
		for (int d = 1; e < m->nt; e++) {
			int k = m->t[e].kind;
			if (k == T_LP) d++;
			else if (k == T_RP && !--d) break;
		}
		size_t a = sig_from(m, e + 1);
		int aw = kw_at(m, a);
		if (!(a < m->nt && m->t[a].kind == T_RP) && aw != K_union && aw != K_except && aw != K_intersect && aw != K_order) return 0;
		i = j;
	}
	return 0;
}

static void primary(P *p)
{
	int k = kind(p, 0), w = kw(p, 0);
	if (k == T_NUMBER || k == T_STRING) { leaf(p, N_LIT, R_NONE); return; }
	if (w == K_null || w == K_default || (PG(p) && (w == K_true || w == K_false))) { leaf(p, N_LIT, R_KEYWORD); return; }
	if (PG(p) && ((w == K_array && kind(p, 1) == T_LB) || k == T_LB)) {   /* array[1, 2], array[[1, 2], [3, 4]] */
		size_t n = open_(p, N_PAREN);
		if (w == K_array) bump(p, R_KEYWORD);
		bump(p, R_NONE);
		if (kind(p, 0) != T_RB) for (;;) { expr(p); if (p->err || !eat_kind(p, T_COMMA)) break; }
		need_kind(p, T_RB);
		close_(p, n);
		return;
	}
	/* PostgreSQL: a typed literal, interval '1 day', date '2024-01-31', timestamp with time zone '..' */
	if (PG(p) && k == T_WORD && (kind(p, 1) == T_STRING || (pg_type_words(p, 0) && kind(p, 2) == T_STRING)
	                             || (word_is(p, 0, "timestamp") && kw(p, 1) == K_with && kind(p, 4) == T_STRING))
	    && (bm_builtin_type(p->m->src + p->m->t[sig(p, 0)].s, p->m->t[sig(p, 0)].e - p->m->t[sig(p, 0)].s) || word_is(p, 0, "interval")
	        || word_is(p, 0, "timestamp") || word_is(p, 0, "timestamptz") || word_is(p, 0, "date") || word_is(p, 0, "time")
	        || word_is(p, 0, "text") || word_is(p, 0, "boolean") || word_is(p, 0, "jsonb") || word_is(p, 0, "json") || pg_type_words(p, 0))) {
		size_t n = open_(p, N_CAST);
		int iv = word_is(p, 0, "interval");
		size_t t = open_(p, N_TYPE);
		pg_type(p);
		close_(p, t);
		need_kind(p, T_STRING);
		if (iv) {   /* interval '1' day, interval '1:30' hour to minute */
			static const char *const fields[] = { "year", "month", "day", "hour", "minute", "second" };
			for (int more = 1; more; ) {
				more = 0;
				for (size_t i = 0; i < sizeof fields / sizeof *fields; i++) if (word_is(p, 0, fields[i])) { bump(p, R_KEYWORD); more = eat_kw(p, K_to); break; }
			}
		}
		close_(p, n);
		return;
	}
	if (PG(p) && (w == K_localtime || w == K_localtimestamp || w == K_current_schema || w == K_current_role || w == K_current_catalog)) {
		leaf(p, N_NAME, R_FUNCTION);
		return;
	}
	if (k == T_VAR) {
		size_t n = open_(p, N_VARREF);
		bump(p, R_NONE);
		methods(p);
		close_(p, n);
		return;
	}
	if (k == T_LP) {
		if (bracketed_query(p->m, sig(p, 0))) {
			size_t n = open_(p, N_SUBQUERY);
			bump(p, R_NONE);
			query(p);
			need_kind(p, T_RP);
			methods(p);
			close_(p, n);
		} else {
			size_t n = open_(p, N_PAREN);
			bump(p, R_NONE);
			for (;;) { expr(p); if (p->err || !eat_kind(p, T_COMMA)) break; }
			need_kind(p, T_RP);
			methods(p);
			close_(p, n);
		}
		return;
	}
	if (w == K_case) { case_(p); return; }
	if ((w == K_cast || w == K_try_cast || word_is(p, 0, "parse") || word_is(p, 0, "try_parse")) && kind(p, 1) == T_LP) { cast_(p, 0); return; }
	if ((w == K_convert || w == K_try_convert) && kind(p, 1) == T_LP) { cast_(p, 1); return; }
	if (w == K_exists) {
		size_t n = open_(p, N_EXISTS);
		bump(p, R_KEYWORD);
		primary(p);
		close_(p, n);
		return;
	}
	if (niladic(w)) { leaf(p, N_NAME, R_FUNCTION); return; }
	/* Db2 special registers: current timestamp, current date, current server, .. */
	if (DB2(p) && w == K_current && kind(p, 1) == T_WORD && kw(p, 1) != K_of) {
		size_t n = open_(p, N_NAME);
		bump(p, R_FUNCTION); bump(p, R_FUNCTION);
		close_(p, n);
		return;
	}
	if (word_is(p, 0, "next") && word_is(p, 1, "value") && kw(p, 2) == K_for) {   /* next value for seq */
		size_t n = open_(p, N_CALL);
		bump(p, R_KEYWORD); bump(p, R_KEYWORD); bump(p, R_KEYWORD);
		dotted(p, R_NAME);
		close_(p, n);
		return;
	}
	if (op(p, 0, "*")) { leaf(p, N_STAR, R_NONE); return; }
	if (op(p, 0, "{")) { paren_run(p); return; }
	if ((name_kind(k) && (!reserved(p, w) || func_kw(w) || kind(p, 1) == T_LP)) || k == T_DOT) {
		size_t mark = p->m->nn;
		dotted(p, R_NAME);
		if (!PG(p) && op(p, 0, "::")) {   /* T-SQL: type::method(...) */
			bump(p, R_NONE);
			bump(p, R_FUNCTION);
		}
		if (kind(p, 0) == T_LP) {
			size_t c = wrap(p, mark, N_CALL);
			/* the last name part is the function */
			Node *nm = &p->m->n[mark + 1];
			if (nm->z > nm->a) p->m->t[nm->z - 1].role = R_FUNCTION;
			args(p);
			methods(p);   /* f(x).method(...) */
			if (kw(p, 0) == K_within) {
				bump(p, R_KEYWORD); need_kw(p, K_group); need_kind(p, T_LP); need_kw(p, K_order); need_kw(p, K_by);
				order_items(p); need_kind(p, T_RP);
			}
			/* PostgreSQL: count(*) filter (where ..) */
			if (PG(p) && word_is(p, 0, "filter") && kind(p, 1) == T_LP) {
				bump(p, R_KEYWORD); bump(p, R_NONE);
				size_t w = open_(p, N_WHERE);
				need_kw(p, K_where);
				expr(p);
				close_(p, w);
				need_kind(p, T_RP);
			}
			/* first_value(x) ignore nulls over (..) (SQL Server 2022) */
			if ((word_is(p, 0, "ignore") || word_is(p, 0, "respect")) && word_is(p, 1, "nulls")) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); }
			if (kw(p, 0) == K_over) over(p);
			close_(p, c);
		}
		return;
	}
	fail(p);
}

/* a labeled duration's unit: 5 days, x month */
static int duration_ahead(P *p)
{
	static const char *const units[] = { "year", "years", "month", "months", "day", "days", "hour", "hours", "minute", "minutes",
	                                     "second", "seconds", "microsecond", "microseconds" };
	if (kind(p, 0) != T_WORD || p->dialect != BM_OPT_DB2) return 0;
	for (size_t i = 0; i < sizeof units / sizeof *units; i++) if (word_is(p, 0, units[i])) return 1;
	return 0;
}
static void postfix(P *p)
{
	size_t mark = p->m->nn;
	primary(p);
	for (;;) {
		if (kw(p, 0) == K_collate) {
			size_t n = wrap(p, mark, N_COLLATE);
			bump(p, R_KEYWORD);
			bump(p, R_NAME);
			close_(p, n);
		} else if (duration_ahead(p)) {   /* Db2: current date + 5 days */
			size_t n = wrap(p, mark, N_BIN);
			bump(p, R_KEYWORD);
			close_(p, n);
		} else if (PG(p) && op(p, 0, "::")) {   /* x::int, x::text[] */
			size_t n = wrap(p, mark, N_CAST);
			bump(p, R_NONE);
			type_(p);
			close_(p, n);
		} else if (PG(p) && kind(p, 0) == T_LB) {   /* a[1], a[1:2], a[:2] */
			size_t n = wrap(p, mark, N_BIN);
			bump(p, R_NONE);
			if (!op(p, 0, ":")) expr(p);
			if (eat_op(p, ":") && kind(p, 0) != T_RB) expr(p);
			need_kind(p, T_RB);
			if (kind(p, 0) == T_DOT) methods(p);   /* (a[1]).f */
			close_(p, n);
		} else if (kw(p, 0) == K_at && word_is(p, 1, "time") && word_is(p, 2, "zone")) {
			size_t n = wrap(p, mark, N_BIN);
			bump(p, R_KEYWORD); bump(p, R_KEYWORD); bump(p, R_KEYWORD);
			primary(p);
			close_(p, n);
		} else break;
	}
}
static void unary(P *p)
{
	if (op(p, 0, "-") || op(p, 0, "+") || op(p, 0, "~")) {
		if (++p->depth > p->m->maxdepth) { deep_fail(p); return; }
		size_t n = open_(p, N_UNARY);
		bump(p, R_NONE);
		unary(p);
		close_(p, n);
		p->depth--;
	} else postfix(p);
}
static void mult(P *p)
{
	size_t mark = p->m->nn, base = p->nlinks;
	unary(p);
	while (!p->err && (op(p, 0, "*") || op(p, 0, "/") || op(p, 0, "%"))) {
		int ok = chain_op(p, mark, N_BIN);
		bump(p, R_NONE);
		unary(p);
		if (ok) chain_close(p, mark);
	}
	chain_end(p, mark, base);
}
static void additive(P *p)
{
	size_t mark = p->m->nn, base = p->nlinks;
	mult(p);
	while (!p->err && (op(p, 0, "+") || op(p, 0, "-") || op(p, 0, "&") || op(p, 0, "|") || op(p, 0, "^") || op(p, 0, "||")
	                   || (DB2(p) && word_is(p, 0, "concat") && kind(p, 1) != T_LP))) {
		int ok = chain_op(p, mark, N_BIN);
		bump(p, kind(p, 0) == T_WORD ? R_KEYWORD : R_NONE);
		mult(p);
		if (ok) chain_close(p, mark);
	}
	chain_end(p, mark, base);
}
/* PostgreSQL: an operator of its own (not arithmetic, comparison or a separator):
   ->>, @>, ~, &&, .. */
static int pg_other_op(P *p)
{
	static const char *const not_others[] = { "=", "<>", "!=", "<", ">", "<=", ">=", "::", ":=", "..", ":", "=>", "+", "-", "*",
	                                          "/", "%", "^", "&", "|", "||" };
	if (!PG(p) || kind(p, 0) != T_OP) return 0;
	for (size_t i = 0; i < sizeof not_others / sizeof *not_others; i++) if (op(p, 0, not_others[i])) return 0;
	return 1;
}
static void other(P *p)
{
	size_t mark = p->m->nn, base = p->nlinks;
	additive(p);
	while (!p->err && pg_other_op(p)) {
		int ok = chain_op(p, mark, N_BIN);
		bump(p, R_NONE);
		additive(p);
		if (ok) chain_close(p, mark);
	}
	chain_end(p, mark, base);
}
static int cmp_op(P *p)
{
	static const char *const ops[] = { "=", "<>", "!=", "<", ">", "<=", ">=", "!<", "!>" };
	for (size_t i = 0; i < sizeof ops / sizeof *ops; i++) if (op(p, 0, ops[i])) return 1;
	return 0;
}
static void predicate(P *p)
{
	size_t mark = p->m->nn;
	other(p);
	if (p->err) return;
	int neg = kw(p, 0) == K_not && (kw(p, 1) == K_between || kw(p, 1) == K_in || kw(p, 1) == K_like
	                                || (PG(p) && (kw(p, 1) == K_ilike || kw(p, 1) == K_similar)));
	int k = kw(p, neg);
	if (cmp_op(p)) {
		size_t n = wrap(p, mark, N_CMP);
		bump(p, R_NONE);
		if (kw(p, 0) == K_any || kw(p, 0) == K_all || kw(p, 0) == K_some) { bump(p, R_KEYWORD); primary(p); }
		else other(p);
		close_(p, n);
	} else if (PG(p) && (word_is(p, 0, "isnull") || word_is(p, 0, "notnull"))) {
		size_t n = wrap(p, mark, N_IS);
		bump(p, R_KEYWORD);
		close_(p, n);
	} else if (PG(p) && k == K_similar && kw(p, neg + 1) == K_to) {   /* [not] similar to x [escape y] */
		size_t n = wrap(p, mark, N_LIKE);
		if (neg) bump(p, R_KEYWORD);
		bump(p, R_KEYWORD); bump(p, R_KEYWORD);
		other(p);
		if (eat_kw(p, K_escape)) other(p);
		close_(p, n);
	} else if (k == K_between) {
		size_t n = wrap(p, mark, N_BETWEEN);
		if (neg) bump(p, R_KEYWORD);
		bump(p, R_KEYWORD);
		additive(p);
		need_kw(p, K_and);
		additive(p);
		close_(p, n);
	} else if (k == K_in) {
		size_t n = wrap(p, mark, N_IN);
		if (neg) bump(p, R_KEYWORD);
		bump(p, R_KEYWORD);
		primary(p);   /* a subquery or a bracketed list */
		close_(p, n);
	} else if (k == K_like || (PG(p) && k == K_ilike)) {
		size_t n = wrap(p, mark, N_LIKE);
		if (neg) bump(p, R_KEYWORD);
		bump(p, R_KEYWORD);
		additive(p);
		if (eat_kw(p, K_escape)) additive(p);
		close_(p, n);
	} else if (k == K_is) {
		size_t n = wrap(p, mark, N_IS);
		bump(p, R_KEYWORD);
		eat_kw(p, K_not);
		if (kw(p, 0) == K_distinct && kw(p, 1) == K_from) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); additive(p); }   /* is [not] distinct from x */
		else if (PROCEDURAL(p) && word_is(p, 0, "json")) {   /* is [not] json [object|array|scalar] */
			bump(p, R_KEYWORD);
			if (word_is(p, 0, "object") || word_is(p, 0, "array") || word_is(p, 0, "scalar") || word_is(p, 0, "value")) bump(p, R_KEYWORD);
		} else if (PG(p) && (kw(p, 0) == K_true || kw(p, 0) == K_false || word_is(p, 0, "unknown"))) bump(p, R_KEYWORD);   /* is [not] true */
		else need_kw(p, K_null);
		close_(p, n);
	}
}
/* token n starts an operand */
static int operand_at(P *p, int n)
{
	int k = kind(p, n), w = kw(p, n);
	return k == T_VAR || k == T_NUMBER || k == T_STRING || k == T_PARAM || k == T_QNAME || k == T_LP
	    || (k == T_WORD && (!reserved(p, w) || w == K_not || w == K_exists || w == K_case || w == K_null || niladic(w)));
}
static void not_body(P *p);
static void not_(P *p)
{
	if (++p->depth > p->m->maxdepth) { deep_fail(p); return; }
	not_body(p);
	p->depth--;
}
static void not_body(P *p)
{
	/* [AND] x = 1, [OR] @v = 2: a parameter that expands to a conjunction */
	if (kind(p, 0) == T_PARAM && kind(p, 1) != T_LP && operand_at(p, 1) && !line_start(p, 1)) {
		size_t n = open_(p, N_TPARAM);
		bump(p, R_NONE);
		not_(p);
		close_(p, n);
		return;
	}
	if (kw(p, 0) == K_not) {
		size_t n = open_(p, N_NOT);
		bump(p, R_KEYWORD);
		not_(p);
		close_(p, n);
	} else predicate(p);
}
static void and_(P *p)
{
	size_t mark = p->m->nn, base = p->nlinks;
	not_(p);
	while (!p->err && kw(p, 0) == K_and) {
		int ok = chain_op(p, mark, N_AND);
		bump(p, R_KEYWORD);
		not_(p);
		if (ok) chain_close(p, mark);
	}
	chain_end(p, mark, base);
}
static void expr(P *p)
{
	if (++p->depth > p->m->maxdepth) { deep_fail(p); return; }
	size_t mark = p->m->nn, base = p->nlinks;
	and_(p);
	while (!p->err && kw(p, 0) == K_or) {
		int ok = chain_op(p, mark, N_OR);
		bump(p, R_KEYWORD);
		and_(p);
		if (ok) chain_close(p, mark);
	}
	chain_end(p, mark, base);
	while (!p->err && kind(p, 0) == T_PARAM && !line_start(p, 0)) leaf(p, N_TPARAM, R_NONE);
	p->depth--;
}

/* ---- queries ---- */

/* a bare alias may follow: a name that is not reserved and starts no statement */
static int alias_ahead(P *p)
{
	int k = kind(p, 0), w = kw(p, 0);
	if (k == T_QNAME || k == T_PARAM) return 1;
	return k == T_WORD && !reserved(p, w) && w != K_throw && w != K_enable && w != K_disable
	    && !(w == K_output || w == K_out) && w != K_using && w != K_try && w != K_catch && !word_is(p, 0, "window")
	    && !(DB2(p) && word_is(p, 0, "optimize") && kw(p, 1) == K_for);
}
static void alias_(P *p)
{
	if (eat_kw(p, K_as)) { if (name_kind(kind(p, 0)) || kind(p, 0) == T_STRING) bump(p, R_NAME); else fail(p); }
	else if (alias_ahead(p)) bump(p, R_NAME);
}
static void select_item(P *p)
{
	size_t n = open_(p, N_ITEM);
	/* @v = x, @v += x, alias = x */
	if (!PG(p) && (kind(p, 0) == T_VAR || name_kind(kind(p, 0))) && kind(p, 1) == T_OP && !op(p, 1, "<>") && !op(p, 1, "<")
	    && !op(p, 1, ">") && !op(p, 1, "<=") && !op(p, 1, ">=") && !op(p, 1, "!=")
	    && (op(p, 1, "=") || (p->m->t[sig(p, 1)].e - p->m->t[sig(p, 1)].s == 2 && p->m->src[p->m->t[sig(p, 1)].e - 1] == '='))) {
		bump(p, kind(p, 0) == T_VAR ? R_NONE : R_NAME);
		bump(p, R_NONE);
		expr(p);
	} else {
		expr(p);
		alias_(p);
	}
	close_(p, n);
}
static void top_(P *p)
{
	size_t n = open_(p, N_TOP);
	need_kw(p, K_top);
	if (kind(p, 0) == T_LP) primary(p); else leaf(p, N_LIT, R_NONE);
	eat_kw(p, K_percent);
	if (kw(p, 0) == K_with && word_is(p, 1, "ties")) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); }
	close_(p, n);
}
static void table_source_body(P *p);
static void table_source(P *p)
{
	if (++p->depth > p->m->maxdepth) { deep_fail(p); return; }
	table_source_body(p);
	p->depth--;
}
static int join_ahead(P *p)
{
	int w = kw(p, 0);
	if (w == K_join) return 1;
	if (PG(p) && w == K_natural) return 1;
	if (w == K_inner || w == K_cross) return kw(p, 1) == K_join || kw(p, 1) == K_apply || word_is(p, 1, "hash") || word_is(p, 1, "loop") || kw(p, 1) == K_merge;
	if (w == K_left || w == K_right || w == K_full) return kw(p, 1) == K_join || kw(p, 1) == K_outer || word_is(p, 1, "hash") || word_is(p, 1, "loop") || kw(p, 1) == K_merge;
	if (w == K_outer) return kw(p, 1) == K_apply;
	return 0;
}
static void join_body(P *p);
static void join_(P *p)
{
	if (++p->depth > p->m->maxdepth) { deep_fail(p); return; }
	join_body(p);
	p->depth--;
}
static void join_body(P *p)
{
	size_t n = open_(p, N_JOIN);
	int apply = 0, cross = kw(p, 0) == K_cross || kw(p, 0) == K_natural;
	while (!p->err && kw(p, 0) != K_join && kw(p, 0) != K_apply) bump(p, R_KEYWORD);
	apply = kw(p, 0) == K_apply;
	bump(p, R_KEYWORD);
	table_source(p);
	if (!apply && !cross) {
		while (!p->err && join_ahead(p)) join_(p);   /* nested: a join b join c on .. on .. */
		size_t o = open_(p, N_ON);
		if (PG(p) && kw(p, 0) == K_using) { bump(p, R_KEYWORD); paren_run(p); }   /* join t using (a, b) */
		else { need_kw(p, K_on); expr(p); }
		close_(p, o);
	}
	close_(p, n);
}
static void hints(P *p)
{
	if (kw(p, 0) == K_with && kind(p, 1) == T_LP) {
		size_t n = open_(p, N_HINTS);
		bump(p, R_KEYWORD);
		paren_run(p);
		close_(p, n);
	}
}
static void table_source_body(P *p)
{
	size_t n = open_(p, N_TABLE);
	if (PROCEDURAL(p) && word_is(p, 0, "lateral") && kind(p, 1) == T_LP) bump(p, R_KEYWORD);   /* lateral (select ..) */
	int k = kind(p, 0);
	if (DB2(p) && (word_is(p, 0, "final") || word_is(p, 0, "new") || word_is(p, 0, "old")) && kw(p, 1) == K_table && kind(p, 2) == T_LP) {
		/* final table (insert ..): the rows a data change statement wrote */
		bump(p, R_KEYWORD); bump(p, R_KEYWORD);
		size_t d = open_(p, N_DERIVED);
		bump(p, R_NONE);
		int w = kw(p, 0);
		if (w == K_insert) insert_(p); else if (w == K_update) update_(p); else if (w == K_delete) delete_(p); else if (w == K_merge) merge_(p); else fail(p);
		need_kind(p, T_RP);
		close_(p, d);
	} else if (k == T_LP) {
		size_t d = open_(p, N_DERIVED);
		if (query_ahead(p, 1)) { bump(p, R_NONE); query(p); need_kind(p, T_RP); }
		else if (kw(p, 1) == K_values) {   /* (values (..), (..)) */
			bump(p, R_NONE);
			size_t v = open_(p, N_VALUES);
			bump(p, R_KEYWORD);
			for (;;) {
				size_t r = open_(p, N_ROW);
				primary(p);
				close_(p, r);
				if (p->err || !eat_kind(p, T_COMMA)) break;
			}
			close_(p, v);
			need_kind(p, T_RP);
		} else {   /* (a join b on ..) */
			bump(p, R_NONE);
			table_source(p);
			while (!p->err && join_ahead(p)) join_(p);
			need_kind(p, T_RP);
		}
		close_(p, d);
	} else if (k == T_VAR) {   /* @t, or @x.nodes('..') */
		bump(p, R_NONE);
		methods(p);
	} else if (name_kind(k) || (kw(p, 0) && kind(p, 1) == T_LP)) {
		size_t mark = p->m->nn;
		dotted(p, R_NAME);
		if (kind(p, 0) == T_LP) {   /* a table-valued function */
			size_t c = wrap(p, mark, N_CALL);
			Node *nm = &p->m->n[mark + 1];
			if (nm->z > nm->a) p->m->t[nm->z - 1].role = R_FUNCTION;
			args(p);
			methods(p);   /* t.c.query('..').nodes('..') */
			close_(p, c);
			if (kw(p, 0) == K_with && kind(p, 1) == T_LP) { bump(p, R_KEYWORD); paren_run(p); }   /* openjson .. with (..) */
			if (PG(p) && kw(p, 0) == K_with && word_is(p, 1, "ordinality")) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); }
		}
	} else fail(p);
	if (kw(p, 0) == K_for && word_is(p, 1, "system_time")) {   /* temporal: as of x | from x to y | between x and y | contained in (x, y) | all */
		bump(p, R_KEYWORD); bump(p, R_KEYWORD);
		if (eat_kw(p, K_as)) { if (word_is(p, 0, "of")) bump(p, R_KEYWORD); else fail(p); additive(p); }
		else if (eat_kw(p, K_from)) { additive(p); need_kw(p, K_to); additive(p); }
		else if (eat_kw(p, K_between)) { additive(p); need_kw(p, K_and); additive(p); }
		else if (word_is(p, 0, "contained")) { bump(p, R_KEYWORD); need_kw(p, K_in); paren_run(p); }
		else if (!eat_kw(p, K_all)) fail(p);
	}
	alias_(p);
	if (kind(p, 0) == T_LP && !p->err) {   /* alias(col, col) */
		size_t c = open_(p, N_COLUMNS);
		paren_run(p);
		close_(p, c);
	}
	hints(p);
	while (p->tmpl && !p->err && kind(p, 0) == T_PARAM && !line_start(p, 0)) leaf(p, N_TPARAM, R_NONE);   /* a template's join or hint after the alias */
	if (kw(p, 0) == K_pivot || kw(p, 0) == K_unpivot) {
		size_t v = open_(p, N_PIVOT);
		bump(p, R_KEYWORD);
		paren_run(p);
		alias_(p);
		close_(p, v);
	}
	if (kw(p, 0) == K_tablesample) { bump(p, R_KEYWORD); paren_run(p); }
	close_(p, n);
}
static void from_(P *p)
{
	size_t n = open_(p, N_FROM);
	need_kw(p, K_from);
	for (;;) {
		table_source(p);
		while (!p->err && join_ahead(p)) join_(p);
		if (p->err || !eat_kind(p, T_COMMA)) break;
	}
	close_(p, n);
}
static void where_(P *p, int k, int node)
{
	size_t n = open_(p, node);
	need_kw(p, k);
	if (node == N_WHERE && kw(p, 0) == K_current && kw(p, 1) == K_of) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); if (word_is(p, 0, "global")) bump(p, R_KEYWORD); bump(p, R_NAME); }
	else expr(p);
	close_(p, n);
}
static void group_by(P *p)
{
	size_t n = open_(p, N_GROUP_BY);
	need_kw(p, K_group); need_kw(p, K_by);
	eat_kw(p, K_all);
	for (;;) { expr(p); if (p->err || !eat_kind(p, T_COMMA)) break; }
	if (kw(p, 0) == K_with && (word_is(p, 1, "rollup") || word_is(p, 1, "cube"))) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); }
	close_(p, n);
}
static void select_core(P *p)
{
	size_t n = open_(p, N_SELECT);
	if (PG(p) && word_is(p, 0, "perform")) bump(p, R_KEYWORD); else need_kw(p, K_select);
	if (!eat_kw(p, K_all)) eat_kw(p, K_distinct);
	if (PG(p) && last_kw(p) == K_distinct && kw(p, 0) == K_on && kind(p, 1) == T_LP) { bump(p, R_KEYWORD); paren_run(p); }   /* distinct on (a, b) */
	if (kw(p, 0) == K_top) top_(p);
	size_t l = open_(p, N_LIST);
	for (;;) { select_item(p); if (p->err || !eat_kind(p, T_COMMA)) break; }
	close_(p, l);
	if (kw(p, 0) == K_into) {
		size_t i = open_(p, N_INTO);
		bump(p, R_KEYWORD);
		if (PG(p)) eat_kw(p, K_strict);
		dotted(p, R_NAME);
		if (PROCEDURAL(p)) while (!p->err && eat_kind(p, T_COMMA)) dotted(p, R_NAME);   /* into v, w */
		close_(p, i);
	}
	if (kw(p, 0) == K_from) from_(p);
	if (kw(p, 0) == K_where) where_(p, K_where, N_WHERE);
	if (kw(p, 0) == K_group && kw(p, 1) == K_by) group_by(p);
	if (kw(p, 0) == K_having) where_(p, K_having, N_HAVING);
	if (word_is(p, 0, "window") && nameish(p, 1) && kw(p, 2) == K_as) {   /* window w as (..), .. (SQL Server 2022) */
		size_t w = open_(p, N_WINDOW);
		bump(p, R_KEYWORD);
		for (;;) {
			bump(p, R_NAME);
			need_kw(p, K_as);
			over_spec(p);
			if (p->err || !eat_kind(p, T_COMMA)) break;
		}
		close_(p, w);
	}
	close_(p, n);
}
static void values_(P *p);
static void query_term(P *p)
{
	if (PG(p) && kw(p, 0) == K_values) { values_(p); return; }   /* return query values (..), (..) */
	if (kind(p, 0) == T_LP) {
		size_t n = open_(p, N_SUBQUERY);
		bump(p, R_NONE);
		query(p);
		need_kind(p, T_RP);
		close_(p, n);
	} else select_core(p);
}
static void with_(P *p)
{
	size_t n = open_(p, N_WITH);
	need_kw(p, K_with);
	if (PG(p) && word_is(p, 0, "recursive")) bump(p, R_KEYWORD);
	for (;;) {
		size_t c = open_(p, N_CTE);
		int xmlns = word_is(p, 0, "xmlnamespaces") && kind(p, 1) == T_LP;   /* with xmlnamespaces (..), cte as (..) */
		bump(p, R_NAME);
		if (xmlns) {
			size_t cols = open_(p, N_COLUMNS);
			paren_run(p);
			close_(p, cols);
			close_(p, c);
			if (p->err || !eat_kind(p, T_COMMA)) break;
			continue;
		}
		if (kind(p, 0) == T_LP) {
			size_t cols = open_(p, N_COLUMNS);
			paren_run(p);
			close_(p, cols);
		}
		need_kw(p, K_as);
		if (PG(p) && kw(p, 0) == K_not && word_is(p, 1, "materialized")) bump(p, R_KEYWORD);
		if (PG(p) && word_is(p, 0, "materialized")) bump(p, R_KEYWORD);
		size_t s = open_(p, N_SUBQUERY);
		need_kind(p, T_LP);
		int d = kw(p, 0);   /* PostgreSQL: with x as (insert .. returning ..) */
		if (PG(p) && d == K_insert) insert_(p);
		else if (PG(p) && d == K_update) update_(p);
		else if (PG(p) && d == K_delete) delete_(p);
		else query(p);
		need_kind(p, T_RP);
		close_(p, s);
		close_(p, c);
		if (p->err || !eat_kind(p, T_COMMA)) break;
	}
	close_(p, n);
}
static void query_tail(P *p)
{
	if (kw(p, 0) == K_order && kw(p, 1) == K_by) {
		size_t n = open_(p, N_ORDER_BY);
		bump(p, R_KEYWORD); bump(p, R_KEYWORD);
		order_items(p);
		close_(p, n);
		if (kw(p, 0) == K_offset) {
			size_t o = open_(p, N_OFFSET);
			bump(p, R_KEYWORD);
			expr(p);
			while (!p->err && (word_is(p, 0, "rows") || word_is(p, 0, "row") || kw(p, 0) == K_fetch || word_is(p, 0, "next")
			       || word_is(p, 0, "first") || word_is(p, 0, "only"))) {
				bump(p, R_KEYWORD);
				if (kind(p, 0) == T_NUMBER || kind(p, 0) == T_VAR || kind(p, 0) == T_LP) expr(p);
			}
			close_(p, o);
		}
	}
	while (PG(p) && !p->err && (kw(p, 0) == K_limit || kw(p, 0) == K_offset)) {   /* limit n|all, offset n [rows] */
		size_t o = open_(p, N_OFFSET);
		bump(p, R_KEYWORD);
		if (!eat_kw(p, K_all)) expr(p);
		if (word_is(p, 0, "row") || word_is(p, 0, "rows")) bump(p, R_KEYWORD);
		close_(p, o);
	}
	if (kw(p, 0) == K_for && (word_is(p, 1, "xml") || word_is(p, 1, "json") || word_is(p, 1, "browse"))) {
		size_t n = open_(p, N_FOR);
		bump(p, R_KEYWORD);
		while (!p->err && !at_end(p) && kind(p, 0) != T_RP && kind(p, 0) != T_SEMI && !(stmt_start(p, 0) && kw(p, 0) != K_with)
		       && kw(p, 0) != K_option && kw(p, 0) != K_end && kw(p, 0) != K_else) {
			if (kind(p, 0) == T_LP) paren_run(p);
			else bump(p, kw(p, 0) ? R_KEYWORD : R_NONE);
		}
		close_(p, n);
	}
	if (kw(p, 0) == K_option && kind(p, 1) == T_LP) {
		size_t n = open_(p, N_OPTION);
		bump(p, R_KEYWORD);
		paren_run(p);
		close_(p, n);
	}
	if (PROCEDURAL(p)) {
		/* fetch first n rows only (also without an order by) */
		if (kw(p, 0) == K_fetch && (word_is(p, 1, "first") || word_is(p, 1, "next")) && kw(p, 2) != K_from) {
			size_t o = open_(p, N_OFFSET);
			bump(p, R_KEYWORD); bump(p, R_KEYWORD);
			if (!word_is(p, 0, "row") && !word_is(p, 0, "rows")) primary(p);
			if (word_is(p, 0, "row") || word_is(p, 0, "rows")) bump(p, R_KEYWORD); else fail(p);
			if (word_is(p, 0, "only")) bump(p, R_KEYWORD); else fail(p);
			close_(p, o);
		}
		/* PostgreSQL: for update|no key update|share|key share [of t, ..] [nowait | skip locked] */
		while (PG(p) && !p->err && kw(p, 0) == K_for && (kw(p, 1) == K_update || word_is(p, 1, "share") || word_is(p, 1, "no") || word_is(p, 1, "key"))) {
			size_t f = open_(p, N_FOR);
			bump(p, R_KEYWORD);
			while (kw(p, 0) == K_update || word_is(p, 0, "share") || word_is(p, 0, "no") || word_is(p, 0, "key")) bump(p, R_KEYWORD);
			if (eat_kw(p, K_of)) for (;;) { dotted(p, R_NAME); if (p->err || !eat_kind(p, T_COMMA)) break; }
			if (word_is(p, 0, "nowait")) bump(p, R_KEYWORD);
			else if (word_is(p, 0, "skip") && word_is(p, 1, "locked")) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); }
			close_(p, f);
		}
		/* Db2: for read only | for fetch only, optimize for n rows (in any order, with the isolation clause) */
		while (DB2(p) && !p->err) {
			if (kw(p, 0) == K_for && ((word_is(p, 1, "read") && word_is(p, 2, "only")) || (kw(p, 1) == K_fetch && word_is(p, 2, "only")))) {
				bump(p, R_KEYWORD); bump(p, R_KEYWORD); bump(p, R_KEYWORD);
			} else if (word_is(p, 0, "optimize") && kw(p, 1) == K_for) {
				bump(p, R_KEYWORD); bump(p, R_KEYWORD);
				if (kind(p, 0) == T_NUMBER || kind(p, 0) == T_VAR) bump(p, R_NONE); else fail(p);
				if (word_is(p, 0, "row") || word_is(p, 0, "rows")) bump(p, R_KEYWORD); else fail(p);
			} else if (kw(p, 0) == K_with && !cte_ahead(p, 0) && (word_is(p, 1, "ur") || word_is(p, 1, "cs") || word_is(p, 1, "rs") || word_is(p, 1, "rr") || word_is(p, 1, "nc"))) {
				bump(p, R_KEYWORD); bump(p, R_KEYWORD);
			} else break;
		}
		if (0 && DB2(p) && kw(p, 0) == K_with && !cte_ahead(p, 0) && (word_is(p, 1, "ur") || word_is(p, 1, "cs") || word_is(p, 1, "rs") || word_is(p, 1, "rr") || word_is(p, 1, "nc"))) {
			bump(p, R_KEYWORD); bump(p, R_KEYWORD);
		}
	}
}
static void query(P *p)
{
	if (++p->depth > p->m->maxdepth) { deep_fail(p); return; }
	if (cte_ahead(p, 0)) with_(p);
	size_t mark = p->m->nn, base = p->nlinks;
	query_term(p);
	while (!p->err && (kw(p, 0) == K_union || kw(p, 0) == K_except || kw(p, 0) == K_intersect)) {
		int ok = chain_op(p, mark, N_SETOP);
		bump(p, R_KEYWORD);
		eat_kw(p, K_all);
		query_term(p);
		if (ok) chain_close(p, mark);
	}
	chain_end(p, mark, base);
	query_tail(p);
	p->depth--;
}

/* ---- DML ---- */

static void output_(P *p)
{
	if (!(kw(p, 0) == K_output || (PG(p) && kw(p, 0) == K_returning))) return;   /* PostgreSQL: returning */
	size_t n = open_(p, N_OUTPUT);
	bump(p, R_KEYWORD);
	for (;;) { select_item(p); if (p->err || !eat_kind(p, T_COMMA)) break; }
	if (PG(p) && kw(p, 0) == K_into) {   /* returning id into [strict] v */
		bump(p, R_KEYWORD);
		eat_kw(p, K_strict);
		for (;;) { dotted(p, R_NAME); if (p->err || !eat_kind(p, T_COMMA)) break; }
	} else if (eat_kw(p, K_into)) {
		if (kind(p, 0) == T_VAR) bump(p, R_NONE); else dotted(p, R_NAME);
		if (kind(p, 0) == T_LP) { size_t c = open_(p, N_COLUMNS); paren_run(p); close_(p, c); }
	}
	close_(p, n);
}
static void target(P *p)
{
	if (kind(p, 0) == T_VAR) bump(p, R_NONE);
	else if (name_kind(kind(p, 0))) dotted(p, R_NAME);
	else fail(p);
	hints(p);
	if (PROCEDURAL(p)) alias_(p);   /* update t a set .., delete from t a where .. */
}
static void values_(P *p)
{
	size_t n = open_(p, N_VALUES);
	need_kw(p, K_values);
	for (;;) {
		size_t r = open_(p, N_ROW);
		need_kind(p, T_LP);
		for (;;) { expr(p); if (p->err || !eat_kind(p, T_COMMA)) break; }
		need_kind(p, T_RP);
		close_(p, r);
		if (p->err || !eat_kind(p, T_COMMA)) break;
	}
	close_(p, n);
}
static void exec_(P *p);
static void set_list(P *p);
static void insert_(P *p)
{
	size_t n = open_(p, N_INSERT);
	need_kw(p, K_insert);
	if (kw(p, 0) == K_top) top_(p);
	eat_kw(p, K_into);
	target(p);
	/* a column list: a bracket not holding a query */
	if (kind(p, 0) == T_LP && !query_ahead(p, 0)) {
		size_t c = open_(p, N_COLUMNS);
		paren_run(p);
		close_(p, c);
	}
	output_(p);
	if (PROCEDURAL(p) && word_is(p, 0, "overriding") && word_is(p, 2, "value")) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); bump(p, R_KEYWORD); }
	if (kw(p, 0) == K_values) values_(p);
	else if (kw(p, 0) == K_default && kw(p, 1) == K_values) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); }
	else if (kw(p, 0) == K_exec || kw(p, 0) == K_execute) exec_(p);
	else if (query_ahead(p, 0)) query(p);
	else fail(p);
	/* PostgreSQL: on conflict [(a, b) | on constraint c] [where ..] do nothing | do update set .. [where ..] */
	if (PG(p) && !p->err && kw(p, 0) == K_on && word_is(p, 1, "conflict")) {
		size_t c = open_(p, N_WHEN_MATCHED);
		bump(p, R_KEYWORD); bump(p, R_KEYWORD);
		if (kind(p, 0) == T_LP) { size_t l = open_(p, N_COLUMNS); paren_run(p); close_(p, l); }
		else if (kw(p, 0) == K_on && kw(p, 1) == K_constraint) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); bump(p, R_NAME); }
		if (kw(p, 0) == K_where) where_(p, K_where, N_WHERE);
		need_kw(p, K_do);
		if (word_is(p, 0, "nothing")) bump(p, R_KEYWORD);
		else if (kw(p, 0) == K_update) {
			bump(p, R_KEYWORD);
			set_list(p);
			if (kw(p, 0) == K_where) where_(p, K_where, N_WHERE);
		} else fail(p);
		close_(p, c);
	}
	if (PG(p) && !p->err) output_(p);
	close_(p, n);
}
static void set_list(P *p)
{
	size_t n = open_(p, N_SET_LIST);
	need_kw(p, K_set);
	for (;;) {
		size_t a = open_(p, N_ASSIGN);
		if (kind(p, 0) == T_VAR) bump(p, R_NONE);
		else if (PROCEDURAL(p) && kind(p, 0) == T_LP) { size_t c = open_(p, N_COLUMNS); paren_run(p); close_(p, c); }   /* set (a, b) = (..) */
		else dotted(p, R_NAME);
		if (kind(p, 0) == T_OP) bump(p, R_NONE); else if (kind(p, 0) == T_DOT) { bump(p, R_NONE); bump(p, R_FUNCTION); args(p); } else fail(p);
		if (kind(p, 0) != T_DOT && !p->err) {
			/* @v = col = expr */
			if (name_kind(kind(p, 0)) && op(p, 1, "=")) { bump(p, R_NAME); bump(p, R_NONE); }
			expr(p);
		}
		close_(p, a);
		if (p->err || !eat_kind(p, T_COMMA)) break;
	}
	close_(p, n);
}
static void update_(P *p)
{
	size_t n = open_(p, N_UPDATE);
	need_kw(p, K_update);
	if (kw(p, 0) == K_top) top_(p);
	target(p);
	set_list(p);
	output_(p);
	if (kw(p, 0) == K_from) from_(p);
	if (kw(p, 0) == K_where) where_(p, K_where, N_WHERE);
	if (PG(p)) output_(p);   /* returning */
	query_tail(p);
	close_(p, n);
}
static void delete_(P *p)
{
	size_t n = open_(p, N_DELETE);
	need_kw(p, K_delete);
	if (kw(p, 0) == K_top) top_(p);
	eat_kw(p, K_from);
	target(p);
	output_(p);
	if (kw(p, 0) == K_from) from_(p);
	if (PG(p) && kw(p, 0) == K_using) {   /* delete from t using u where .. */
		size_t u = open_(p, N_FROM);
		bump(p, R_KEYWORD);
		for (;;) {
			table_source(p);
			while (!p->err && join_ahead(p)) join_(p);
			if (p->err || !eat_kind(p, T_COMMA)) break;
		}
		close_(p, u);
	}
	if (kw(p, 0) == K_where) where_(p, K_where, N_WHERE);
	if (PG(p)) output_(p);   /* returning */
	query_tail(p);
	close_(p, n);
}
/* when [not] matched [by target|source] [and x] then update set ..|delete|insert .. */
static void when_matched(P *p)
{
	size_t w = open_(p, N_WHEN_MATCHED);
	bump(p, R_KEYWORD);
	eat_kw(p, K_not);
	need_kw(p, K_matched);
	if (eat_kw(p, K_by)) { if (kw(p, 0) == K_target || kw(p, 0) == K_source) bump(p, R_KEYWORD); else fail(p); }
	if (eat_kw(p, K_and)) expr(p);
	need_kw(p, K_then);
	if (kw(p, 0) == K_update) { bump(p, R_KEYWORD); set_list(p); }
	else if (eat_kw(p, K_delete)) ;
	else if (eat_kw(p, K_insert)) {
		if (kind(p, 0) == T_LP) { size_t c = open_(p, N_COLUMNS); paren_run(p); close_(p, c); }
		if (kw(p, 0) == K_default) { bump(p, R_KEYWORD); need_kw(p, K_values); } else values_(p);
	} else fail(p);
	close_(p, w);
}
static void merge_(P *p)
{
	size_t n = open_(p, N_MERGE);
	need_kw(p, K_merge);
	if (kw(p, 0) == K_top) top_(p);
	eat_kw(p, K_into);
	target(p);
	alias_(p);
	need_kw(p, K_using);
	table_source(p);
	size_t o = open_(p, N_ON);
	need_kw(p, K_on);
	expr(p);
	close_(p, o);
	while (!p->err && kw(p, 0) == K_when) when_matched(p);
	output_(p);
	query_tail(p);
	close_(p, n);
}

/* ---- other statements ---- */

static void generic(P *p)
{
	size_t n = open_(p, N_GENERIC);
	int w = kw(p, 0);
	bump(p, PG(p) && kind(p, 0) == T_WORD && p->m->src[p->m->t[sig(p, 0)].s] == '\\' ? R_NONE : R_KEYWORD);   /* a psql meta-command line: as written (variables, database names, strings) */
	/* DROP .. IF EXISTS: IF is no statement here */
	if (w == K_drop && kw(p, 1) == K_if && kw(p, 2) == K_exists) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); bump(p, R_KEYWORD); }
	skip_rest(p, 1);
	close_(p, n);
}
static void var_decl(P *p)
{
	size_t n = open_(p, N_VAR_DECL);
	if (kind(p, 0) != T_VAR && !(p->tmpl && kind(p, 0) == T_PARAM)) fail(p); else bump(p, R_NONE);
	eat_kw(p, K_as);
	type_(p);
	if (eat_op(p, "=")) expr(p);
	close_(p, n);
}
/* create table name ( column definitions ) [on .. | with (..)]: the definitions are laid out
   as an insert's column list is */
static int create_table_ahead(P *p)
{
	if (kw(p, 0) != K_create || kw(p, 1) != K_table) return 0;
	for (int i = 2; i < 14; i++) {
		int k = kind(p, i);
		if (k == T_LP) return i > 2;
		if (k < 0 || k == T_SEMI || k == T_GO || k == T_COMMA || k == T_RP || kw(p, i) == K_as) return 0;
	}
	return 0;
}
static void create_table(P *p)
{
	size_t n = open_(p, N_DECLARE_TABLE);
	bump(p, R_KEYWORD);
	bump(p, R_KEYWORD);
	while (!p->err && kind(p, 0) != T_LP) bump(p, R_NAME);
	size_t c = open_(p, N_COLUMNS);
	paren_run(p);
	close_(p, c);
	skip_rest(p, 1);
	close_(p, n);
}
static void declare_(P *p)
{
	/* declare c cursor ..., declare @t table (...), declare @a int = 1, @b int */
	if (kind(p, 1) != T_VAR && (kw(p, 2) == K_cursor || word_is(p, 2, "insensitive") || word_is(p, 2, "scroll"))) {
		size_t n = open_(p, N_DECLARE_CURSOR);
		bump(p, R_KEYWORD);
		bump(p, R_NAME);
		while (!p->err && !at_end(p) && kw(p, 0) != K_for) bump(p, R_KEYWORD);
		need_kw(p, K_for);
		query(p);
		if (kw(p, 0) == K_for && kw(p, 1) == K_update) {
			bump(p, R_KEYWORD); bump(p, R_KEYWORD);
			if (eat_kw(p, K_of)) for (;;) { bump(p, R_NAME); if (!eat_kind(p, T_COMMA)) break; }
		}
		close_(p, n);
		return;
	}
	if (kind(p, 1) == T_VAR && (kw(p, 2) == K_table || (kw(p, 2) == K_as && kw(p, 3) == K_table))) {
		size_t n = open_(p, N_DECLARE_TABLE);
		bump(p, R_KEYWORD);
		bump(p, R_NONE);
		eat_kw(p, K_as);
		bump(p, R_KEYWORD);
		size_t c = open_(p, N_COLUMNS);
		paren_run(p);
		close_(p, c);
		close_(p, n);
		return;
	}
	size_t n = open_(p, N_DECLARE);
	need_kw(p, K_declare);
	for (;;) { var_decl(p); if (p->err || !eat_kind(p, T_COMMA)) break; }
	close_(p, n);
}
static void set_(P *p)
{
	if (kind(p, 1) == T_VAR && kind(p, 2) == T_OP) {
		size_t n = open_(p, N_SET);
		bump(p, R_KEYWORD);
		size_t a = open_(p, N_ASSIGN);
		bump(p, R_NONE);
		bump(p, R_NONE);
		if (kw(p, 0) == K_cursor) { bump(p, R_KEYWORD); while (!p->err && !at_end(p) && kw(p, 0) != K_for) bump(p, R_KEYWORD); need_kw(p, K_for); query(p); }
		else expr(p);
		close_(p, a);
		close_(p, n);
		return;
	}
	if (kind(p, 1) == T_VAR && kind(p, 2) == T_DOT) {   /* set @x.modify('..'): a method call */
		size_t n = open_(p, N_SET);
		bump(p, R_KEYWORD);
		primary(p);
		close_(p, n);
		return;
	}
	size_t n = open_(p, N_SET_OPTION);
	bump(p, R_KEYWORD);
	if (!PG(p) && !DB2(p) && kind(p, 0) == T_WORD && op(p, 1, "=")) { fail(p); close_(p, n); return; }   /* set Name = x: no option (a forgotten @), kept as written */
	skip_rest(p, 1);
	close_(p, n);
}
/* if .. [else if .. [else ..]]: a ladder of any length is a loop, not recursion (the tree is the same:
   each else holds the next if); the nodes are closed innermost first once the ladder ends */
static void if_chain(P *p)
{
	Bm *m = p->m;
	size_t cap = 32, ns = 0;
	size_t *open = m->al.realloc(m->al.ctx, NULL, cap * sizeof *open);
	if (!open) { m->oom = 1; fail(p); return; }
	for (;;) {
		if (ns + 2 > cap) {
			size_t *nb = m->al.realloc(m->al.ctx, open, (cap * 2) * sizeof *open);
			if (!nb) { m->oom = 1; fail(p); break; }
			open = nb, cap *= 2;
		}
		open[ns++] = open_(p, N_IF);
		need_kw(p, K_if);
		expr(p);
		if (!p->err && !(p->tmpl && at_end(p))) statement(p);   /* a template may hold just the header */
		if (p->err) break;
		while (kind(p, 0) == T_SEMI) bump(p, R_NONE);
		if (kw(p, 0) != K_else) break;
		open[ns++] = open_(p, N_ELSE);
		bump(p, R_KEYWORD);
		if (kw(p, 0) == K_if) continue;
		statement(p);
		break;
	}
	while (ns) close_(p, open[--ns]);
	m->al.realloc(m->al.ctx, open, 0);
}
static void cond_stmt(P *p, int node, int k)
{
	if (node == N_IF) { if_chain(p); return; }
	size_t n = open_(p, node);
	need_kw(p, k);
	expr(p);
	if (!p->err && !(p->tmpl && at_end(p))) statement(p);   /* a template may hold just the header */
	close_(p, n);
}
/* a template may end inside a block: its END is in another template */
static int open_end(P *p) { return p->tmpl && at_end(p); }
static void catch_(P *p)
{
	size_t c = open_(p, N_CATCH);
	need_kw(p, K_begin); need_kw(p, K_catch);
	list(p, K_end, 0);
	if (!open_end(p)) { need_kw(p, K_end); need_kw(p, K_catch); eat_kind(p, T_SEMI); }
	close_(p, c);
}
static void begin_(P *p)
{
	int w1 = kw(p, 1);
	if (w1 == K_try) {
		size_t t = open_(p, N_TRY);
		bump(p, R_KEYWORD); bump(p, R_KEYWORD);
		list(p, K_end, 0);
		if (open_end(p)) { close_(p, t); return; }
		need_kw(p, K_end); need_kw(p, K_try);
		close_(p, t);
		while (kind(p, 0) == T_SEMI) bump(p, R_NONE);
		if (open_end(p)) return;   /* END TRY ends the template: its CATCH is in the next */
		catch_(p);
		return;
	}
	if (w1 == K_catch && p->tmpl) { catch_(p); return; }   /* the TRY is in another template */
	if (w1 == K_tran || w1 == K_transaction || w1 == K_distributed) {
		size_t n = open_(p, N_TRAN);
		bump(p, R_KEYWORD);
		eat_kw(p, K_distributed);
		bump(p, R_KEYWORD);
		if ((kind(p, 0) == T_VAR || nameish(p, 0)) && !line_start(p, 0)) bump(p, R_NAME);
		if (kw(p, 0) == K_with && word_is(p, 1, "mark")) skip_rest(p, 0);
		eat_kind(p, T_SEMI);
		close_(p, n);
		return;
	}
	if (word_is(p, 1, "dialog") || word_is(p, 1, "conversation")) { generic(p); return; }
	size_t n = open_(p, N_BLOCK);
	need_kw(p, K_begin);
	list(p, K_end, 0);
	if (!open_end(p)) need_kw(p, K_end);
	close_(p, n);
}
static void exec_(P *p)
{
	size_t n = open_(p, N_EXEC);
	bump(p, R_KEYWORD);
	if (kind(p, 0) == T_LP) {   /* exec (@sql), exec ('..' + @x) [at server] */
		args(p);
		if (kw(p, 0) == K_as || word_is(p, 0, "at")) skip_rest(p, 0);
		close_(p, n);
		return;
	}
	if (kind(p, 0) == T_VAR && op(p, 1, "=")) { bump(p, R_NONE); bump(p, R_NONE); }   /* @ret = proc */
	if (kind(p, 0) == T_VAR) bump(p, R_NONE); else if (name_kind(kind(p, 0))) dotted(p, R_NAME); else fail(p);
	/* arguments: [@p =] value [output], up to a statement start */
	int first = 1;
	while (!p->err && !at_end(p)) {
		if (first) {
			int k = kind(p, 0), w = kw(p, 0);
			if (k == T_SEMI || k == T_RP || w == K_end || w == K_else || stmt_start(p, 0) || (w == K_with && kind(p, 1) != T_LP && word_is(p, 1, "recompile") == 0 && word_is(p, 1, "result") == 0)) break;
			if (w == K_with) break;
		} else if (!eat_kind(p, T_COMMA)) break;
		size_t a = open_(p, N_EXEC_ARG);
		if (kind(p, 0) == T_VAR && op(p, 1, "=")) { bump(p, R_NONE); bump(p, R_NONE); }
		if (kw(p, 0) == K_default) bump(p, R_KEYWORD); else expr(p);
		if (kw(p, 0) == K_output || kw(p, 0) == K_out) bump(p, R_KEYWORD);
		close_(p, a);
		first = 0;
	}
	if (kw(p, 0) == K_with && (word_is(p, 1, "recompile") || word_is(p, 1, "result"))) skip_rest(p, 0);
	close_(p, n);
}
/* RETURN, PRINT, THROW: an expression follows unless a statement or the end does */
static int expr_follows(P *p)
{
	int k = kind(p, 0), w = kw(p, 0);
	if (k < 0 || k == T_GO || k == T_SEMI || k == T_RP || w == K_end || w == K_else || (stmt_start(p, 0) && w != K_select && w != K_with)) return 0;
	return 1;
}
static void routine_params(P *p, int paren)
{
	size_t n = open_(p, N_ROUTINE_PARAMS);
	if (paren) need_kind(p, T_LP);
	while (!p->err && kind(p, 0) == T_VAR) {
		size_t r = open_(p, N_ROUTINE_PARAM);
		bump(p, R_NONE);
		eat_kw(p, K_as);
		type_(p);
		while (!p->err && (word_is(p, 0, "varying") || kw(p, 0) == K_varying || word_is(p, 0, "null") || kw(p, 0) == K_null || kw(p, 0) == K_not)) bump(p, R_KEYWORD);
		if (eat_op(p, "=")) expr(p);
		while (!p->err && (kw(p, 0) == K_out || kw(p, 0) == K_output || word_is(p, 0, "readonly"))) bump(p, R_KEYWORD);
		close_(p, r);
		if (!eat_kind(p, T_COMMA)) break;
	}
	if (paren) need_kind(p, T_RP);
	close_(p, n);
}
/* T-SQL routine header, between the name (and parameters) and AS: the option words, kept as keywords. Any other
   word is no option: the header fails (kept as written, with a finding) instead of its name being recased.
   WITH EXECUTE AS owner/caller/self/'user' takes its own AS. */
static void header_options(P *p)
{
	static const char *const ok[] = { "with", "for", "after", "instead", "of", "insert", "update", "delete", "not", "replication", "recompile", "encryption",
	                                  "append", "native_compilation", "schemabinding", "view_metadata", "result", "sets", "none", NULL };
	while (!p->err && !at_end(p) && kw(p, 0) != K_as) {
		if (kind(p, 0) == T_COMMA || kind(p, 0) == T_PARAM) { bump(p, R_NONE); continue; }
		if (kw(p, 0) == K_execute && kw(p, 1) == K_as) {
			bump(p, R_KEYWORD); bump(p, R_KEYWORD);
			if (kind(p, 0) == T_STRING) bump(p, R_NONE);
			else if (word_is(p, 0, "owner") || word_is(p, 0, "caller") || word_is(p, 0, "self")) bump(p, R_KEYWORD);
			else fail(p);
			continue;
		}
		int known = 0;
		for (int i = 0; ok[i]; i++) if (word_is(p, 0, ok[i])) known = 1;
		if (known) bump(p, R_KEYWORD); else { fail(p); break; }
	}
}
static void routine(P *p)
{
	size_t n = open_(p, N_ROUTINE);
	bump(p, R_KEYWORD);   /* create / alter */
	if (eat_kw(p, K_or)) need_kw(p, K_alter);
	int what = kw(p, 0);
	bump(p, R_KEYWORD);
	if (!name_kind(kind(p, 0)) && kind(p, 0) != T_DOT) { fail(p); close_(p, n); return; }   /* no name (an SSMS template's <Name, type, value>): kept as written */
	dotted(p, R_NAME);
	if (what == K_proc || what == K_procedure) {
		if (kind(p, 0) == T_LP) routine_params(p, 1);
		else if (kind(p, 0) == T_VAR) routine_params(p, 0);
		header_options(p);   /* with recompile, for replication, execute as */
		need_kw(p, K_as);
		list(p, 0, 0);
	} else if (what == K_function) {
		if (kind(p, 0) == T_LP) routine_params(p, 1);
		need_kw(p, K_returns);
		if (kind(p, 0) == T_VAR) { bump(p, R_NONE); need_kw(p, K_table); paren_run(p); }
		else if (kw(p, 0) == K_table) bump(p, R_KEYWORD);
		else type_(p);
		while (!p->err && kw(p, 0) != K_as && kw(p, 0) != K_begin && kw(p, 0) != K_return && !at_end(p)) {
			if (kind(p, 0) == T_LP) paren_run(p); else bump(p, R_KEYWORD);
		}
		eat_kw(p, K_as);
		statement(p);
	} else if (what == K_trigger) {
		need_kw(p, K_on);
		dotted(p, R_NAME);
		header_options(p);
		need_kw(p, K_as);
		list(p, 0, 0);
	} else if (what == K_view) {
		if (kind(p, 0) == T_LP) { size_t c = open_(p, N_COLUMNS); paren_run(p); close_(p, c); }
		header_options(p);
		need_kw(p, K_as);
		query(p);
		if (kw(p, 0) == K_with && kw(p, 1) == K_check) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); bump(p, R_KEYWORD); }
	} else fail(p);
	close_(p, n);
}

/* a template that is a run of clauses: JOIN .., WHERE .., AND .., UNION .., ORDER BY .. */
static int clause_ahead(P *p)
{
	int w = kw(p, 0);
	return join_ahead(p) || w == K_where || w == K_and || w == K_or || w == K_on || w == K_having || w == K_from
	    || w == K_union || w == K_except || w == K_intersect || ((w == K_group || w == K_order) && kw(p, 1) == K_by)
	    || (PROCEDURAL(p) && w == K_when && (kw(p, 1) == K_matched || (kw(p, 1) == K_not && kw(p, 2) == K_matched)));
}
/* a template: parameters, then a clause on the same line (`[M] order by 1`, `[M] and b = 2`) */
static int params_then_clause(P *p)
{
	if (!p->tmpl || kind(p, 0) != T_PARAM) return 0;
	int j = 1;
	while (kind(p, j) == T_PARAM && !line_start(p, j)) j++;
	if (line_start(p, j)) return 0;
	int w = kw(p, j);
	return w == K_where || w == K_and || w == K_or || w == K_on || w == K_having || w == K_from || w == K_union || w == K_except
	    || w == K_intersect || w == K_order || w == K_group || w == K_join || w == K_inner || w == K_left || w == K_right
	    || w == K_full || w == K_cross || w == K_outer;
}
static void fragment(P *p)
{
	size_t n = open_(p, N_FRAGMENT);
	while (!p->err && kind(p, 0) == T_PARAM && !line_start(p, 1)) leaf(p, N_TPARAM, R_NONE);
	while (!p->err && !at_end(p) && clause_ahead(p)) {
		int w = kw(p, 0);
		if (join_ahead(p)) join_(p);
		else if (w == K_where) where_(p, K_where, N_WHERE);
		else if (w == K_having) where_(p, K_having, N_HAVING);
		else if (w == K_on) where_(p, K_on, N_ON);
		else if (w == K_from) from_(p);
		else if (w == K_group) group_by(p);
		else if (w == K_order) query_tail(p);
		else if (w == K_when) when_matched(p);
		else if (w == K_and || w == K_or) {
			size_t c = open_(p, w == K_and ? N_AND : N_OR);
			bump(p, R_KEYWORD);
			expr(p);
			close_(p, c);
		} else {   /* UNION [ALL] [query] */
			size_t s = open_(p, N_SETOP);
			bump(p, R_KEYWORD);
			eat_kw(p, K_all);
			if (query_ahead(p, 0)) query(p);
			close_(p, s);
		}
	}
	close_(p, n);
}

/* ---- Db2 SQL PL and PL/pgSQL ---- */

/* the body of an if, elseif, loop: a BLOCK whose opener is THEN, DO, LOOP or
   REPEAT (it plays BEGIN's part) holding the statements up to its END (and
   ELSEIF, ELSE in an if; UNTIL in a repeat); a template may end inside it */
static void proc_body(P *p, int opener, int stop2)
{
	size_t b = open_(p, N_BLOCK);
	need_kw(p, opener);
	list(p, K_end, stop2);
	close_(p, b);
}
/* END IF, END WHILE, ...: the closer of a construct opened here */
static void proc_end(P *p, int what)
{
	if (open_end(p)) return;
	need_kw(p, K_end);
	need_kw(p, what);
	/* end loop l1; PostgreSQL: any word before the `;` (end loop outer;) */
	if (kind(p, 0) == T_WORD && (!reserved(p, kw(p, 0)) || (PG(p) && kind(p, 1) == T_SEMI)) && !op(p, 1, ":") && !dialect_starter(p, 0)) bump(p, R_NAME);
}
static void if_proc(P *p)
{
	p->want_end = K_if;
	size_t n = open_(p, N_IF);
	need_kw(p, K_if);
	expr(p);
	if (!p->err && !open_end(p)) proc_body(p, K_then, K_else);
	while (!p->err && (kw(p, 0) == K_elseif || (PG(p) && kw(p, 0) == K_elsif))) {   /* PostgreSQL: elsif */
		size_t e = open_(p, N_ELSE);
		bump(p, R_KEYWORD);
		expr(p);
		if (!p->err && !open_end(p)) proc_body(p, K_then, K_else);
		close_(p, e);
	}
	if (!p->err && kw(p, 0) == K_else) {
		size_t e = open_(p, N_ELSE);
		bump(p, R_KEYWORD);
		list(p, K_end, 0);
		close_(p, e);
	}
	if (!p->err) proc_end(p, K_if);
	close_(p, n);
}
/* case [v] when x then .. [when ..] [else ..] end case: an IF whose WHEN and
   ELSE parts are ELSE nodes (WHEN: its expression and a THEN block) */
static void case_proc(P *p)
{
	p->want_end = K_case;
	size_t n = open_(p, N_IF);
	need_kw(p, K_case);
	if (kw(p, 0) != K_when) expr(p);
	if (!p->err && kw(p, 0) != K_when) fail(p);
	while (!p->err && kw(p, 0) == K_when) {
		size_t e = open_(p, N_ELSE);
		bump(p, R_KEYWORD);
		expr(p);
		if (!p->err && !open_end(p)) proc_body(p, K_then, K_when);
		close_(p, e);
	}
	if (!p->err && kw(p, 0) == K_else) {
		size_t e = open_(p, N_ELSE);
		bump(p, R_KEYWORD);
		list(p, K_end, 0);
		close_(p, e);
	}
	if (!p->err) proc_end(p, K_case);
	close_(p, n);
}
static void while_proc(P *p)
{
	p->want_end = K_while;
	size_t n = open_(p, N_WHILE);
	need_kw(p, K_while);
	expr(p);
	if (!p->err && !open_end(p)) proc_body(p, K_do, 0);
	if (!p->err) proc_end(p, K_while);
	close_(p, n);
}
/* for v as [c cursor [with hold] for] query do .. end for */
static void for_proc(P *p)
{
	p->want_end = K_for;
	size_t n = open_(p, N_WHILE);
	need_kw(p, K_for);
	if (kw(p, 0) != K_select && !cte_ahead(p, 0)) { bump(p, R_NAME); need_kw(p, K_as); }
	if (kind(p, 1) == T_WORD && kw(p, 1) == K_cursor) {
		bump(p, R_NAME);
		while (!p->err && !at_end(p) && kw(p, 0) != K_for) bump(p, R_KEYWORD);
		need_kw(p, K_for);
	}
	query(p);
	if (!p->err && !open_end(p)) proc_body(p, K_do, 0);
	if (!p->err) proc_end(p, K_for);
	close_(p, n);
}
static void loop_proc(P *p)
{
	p->want_end = K_loop;
	size_t b = open_(p, N_BLOCK);
	need_kw(p, K_loop);
	list(p, K_end, 0);
	if (!p->err) proc_end(p, K_loop);
	close_(p, b);
}
static void repeat_proc(P *p)
{
	p->want_end = K_repeat;
	size_t b = open_(p, N_BLOCK);
	need_kw(p, K_repeat);
	list(p, K_until, 0);
	if (!p->err && !open_end(p)) { need_kw(p, K_until); expr(p); }
	if (!p->err) proc_end(p, K_repeat);
	close_(p, b);
}
/* declare v [, w] type [default x]; declare c cursor [with hold] for ..;
   declare continue handler for .. statement; the rest (a condition, a global
   temporary table) as written */
static void declare_proc(P *p)
{
	int w2 = kw(p, 2);
	if (kw(p, 1) == K_cursor || w2 == K_cursor || (word_is(p, 2, "no") && word_is(p, 3, "scroll")) || word_is(p, 2, "scroll")
	    || word_is(p, 2, "insensitive") || word_is(p, 2, "sensitive") || word_is(p, 2, "asensitive")) {
		size_t n = open_(p, N_DECLARE_CURSOR);
		bump(p, R_KEYWORD);
		bump(p, R_NAME);
		while (!p->err && !at_end(p) && kw(p, 0) != K_for) bump(p, R_KEYWORD);
		need_kw(p, K_for);
		if (query_ahead(p, 0)) query(p); else bump(p, R_NAME);   /* for a prepared statement */
		close_(p, n);
		return;
	}
	if (kw(p, 2) == K_handler || kw(p, 1) == K_handler) {
		size_t n = open_(p, N_HANDLER);
		bump(p, R_KEYWORD);
		if (kw(p, 0) != K_handler) bump(p, R_KEYWORD);   /* continue, exit, undo */
		need_kw(p, K_handler);
		need_kw(p, K_for);
		for (;;) {   /* sqlexception, sqlwarning, not found, sqlstate [value] '..', a condition */
			if (word_is(p, 0, "sqlstate")) { bump(p, R_KEYWORD); if (word_is(p, 0, "value")) bump(p, R_KEYWORD); primary(p); }
			else if (kw(p, 0) == K_not && word_is(p, 1, "found")) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); }
			else if (word_is(p, 0, "sqlexception") || word_is(p, 0, "sqlwarning")) bump(p, R_KEYWORD);
			else if (kind(p, 0) == T_WORD && !reserved(p, kw(p, 0))) bump(p, R_NAME);
			else fail(p);
			if (p->err || !eat_kind(p, T_COMMA)) break;
		}
		if (!p->err) statement(p);
		close_(p, n);
		return;
	}
	if (word_is(p, 1, "global") || word_is(p, 2, "condition")) { generic(p); return; }
	size_t n = open_(p, N_DECLARE);
	need_kw(p, K_declare);
	size_t v = open_(p, N_VAR_DECL);
	for (;;) { if (kind(p, 0) == T_WORD && !reserved(p, kw(p, 0))) bump(p, R_NONE); else fail(p); if (p->err || !eat_kind(p, T_COMMA)) break; }
	type_(p);
	if (kw(p, 0) == K_default) { bump(p, R_KEYWORD); expr(p); }
	close_(p, v);
	close_(p, n);
}
/* set v = x[, w = y]; set (v, w) = (..); else an option (set schema, set path, ..) */
static void set_proc(P *p)
{
	int target = kind(p, 1) == T_LP || (name_kind(kind(p, 1)) && (op(p, 2, "=") || (kind(p, 2) == T_DOT && op(p, 4, "="))));
	if (!target || word_is(p, 1, "option") || word_is(p, 1, "schema") || word_is(p, 1, "path") || kw(p, 1) == K_current) {
		size_t n = open_(p, N_SET_OPTION);
		bump(p, R_KEYWORD);
		skip_rest(p, 1);
		close_(p, n);
		return;
	}
	size_t n = open_(p, N_SET);
	bump(p, R_KEYWORD);
	for (;;) {
		size_t a = open_(p, N_ASSIGN);
		if (kind(p, 0) == T_LP) { size_t c = open_(p, N_COLUMNS); paren_run(p); close_(p, c); }
		else dotted(p, R_NAME);
		if (!eat_op(p, "=")) fail(p);
		expr(p);
		close_(p, a);
		if (p->err || !eat_kind(p, T_COMMA)) break;
	}
	close_(p, n);
}
/* call p, call p(args) */
static void call_(P *p)
{
	size_t n = open_(p, N_EXEC);
	bump(p, R_KEYWORD);
	size_t mark = p->m->nn;
	dotted(p, R_NAME);
	if (kind(p, 0) == T_LP) {
		size_t c = wrap(p, mark, N_CALL);
		Node *nm = &p->m->n[mark + 1];
		if (nm->z > nm->a) p->m->t[nm->z - 1].role = R_FUNCTION;
		args(p);
		close_(p, c);
	}
	close_(p, n);
}
/* signal sqlstate [value] '..' [set message_text = x], resignal [..] */
static void signal_(P *p)
{
	size_t n = open_(p, N_THROW);
	bump(p, R_KEYWORD);
	if (word_is(p, 0, "sqlstate")) { bump(p, R_KEYWORD); if (word_is(p, 0, "value")) bump(p, R_KEYWORD); primary(p); }
	else if (kind(p, 0) == T_WORD && !reserved(p, kw(p, 0))) bump(p, R_NAME);
	if (!p->err && eat_kw(p, K_set)) {
		for (;;) {
			size_t a = open_(p, N_ASSIGN);
			bump(p, R_KEYWORD);
			if (!eat_op(p, "=")) fail(p);
			expr(p);
			close_(p, a);
			if (p->err || !eat_kind(p, T_COMMA)) break;
		}
	}
	close_(p, n);
}

/* ( [in|out|inout] name type [default x], .. ) */
static void routine_params_proc(P *p)
{
	size_t n = open_(p, N_ROUTINE_PARAMS);
	need_kind(p, T_LP);
	while (!p->err && kind(p, 0) != T_RP && !at_end(p)) {
		if (p->tmpl && kind(p, 0) == T_PARAM && (kind(p, 1) == T_COMMA || kind(p, 1) == T_RP)) {   /* a template's parameter list piece: [COL_DEF] */
			leaf(p, N_TPARAM, R_NONE);
			if (!eat_kind(p, T_COMMA)) break;
			continue;
		}
		size_t r = open_(p, N_ROUTINE_PARAM);
		if (kw(p, 0) == K_in || kw(p, 0) == K_out || word_is(p, 0, "inout")) bump(p, R_KEYWORD);
		bump(p, R_NAME);
		type_(p);
		if (kw(p, 0) == K_default) { bump(p, R_KEYWORD); expr(p); }
		close_(p, r);
		if (!eat_kind(p, T_COMMA)) break;
	}
	need_kind(p, T_RP);
	close_(p, n);
}
/* a routine header ends at its body: begin, a function's return, a trigger's
   statement after its for each row (body: seen); or at the `;` of a routine
   without one (language rpgle external name ..;) */
static int header_end(P *p, int what, int body)
{
	if (kind(p, 0) == T_SEMI || kw(p, 0) == K_begin || (kw(p, 0) == K_return && what == K_function)) return 1;
	return body && stmt_start(p, 0) && !(kw(p, 0) == K_set && word_is(p, 1, "option"));
}
/* a clause of a routine header starts here (language sql, specific x, modifies
   sql data, set option .., referencing .., for each row, ..): each starts a line */
static int header_clause(P *p)
{
	static const char *const starts[] = { "language", "specific", "deterministic", "modifies", "reads", "contains", "called",
	                                      "returns", "external", "fenced", "parameter", "dynamic", "set", "commit", "program",
	                                      "concurrent", "referencing", "mode", "after", "before", "instead", "inherit", "allow",
	                                      "disallow", "cardinality", "statement", "no", "not", "for", "when" };
	if (kind(p, 0) != T_WORD) return 0;
	if ((word_is(p, 0, "old") || word_is(p, 0, "new")) && word_is(p, 1, "savepoint")) return 1;
	if (word_is(p, 0, "no") && !(word_is(p, 1, "sql") || word_is(p, 1, "external") || word_is(p, 1, "dbinfo"))) return 0;
	if (kw(p, 0) == K_not && !(word_is(p, 1, "deterministic") || word_is(p, 1, "fenced"))) return 0;
	if (kw(p, 0) == K_for && !word_is(p, 1, "each")) return 0;
	for (size_t i = 0; i < sizeof starts / sizeof *starts; i++) if (word_is(p, 0, starts[i])) return 1;
	return 0;
}
/* token t (consumed) is the word s, any case */
static int word_is_tok(P *p, size_t t, const char *s)
{
	const Tok *k = &p->m->t[t];
	size_t len = k->e - k->s;
	if (k->kind != T_WORD || len != strlen(s)) return 0;
	for (size_t j = 0; j < len; j++) { char c = p->m->src[k->s + j]; if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != s[j]) return 0; }
	return 1;
}
/* create [or replace] procedure|function|trigger p (..) header begin .. end,
   create [or replace] view v as query */
static void routine_proc(P *p)
{
	size_t n = open_(p, N_ROUTINE);
	bump(p, R_KEYWORD);
	if (eat_kw(p, K_or)) { if (word_is(p, 0, "replace")) bump(p, R_KEYWORD); else need_kw(p, K_alter); }
	int what = kw(p, 0);
	bump(p, R_KEYWORD);
	if (!name_kind(kind(p, 0)) && kind(p, 0) != T_DOT) { fail(p); close_(p, n); return; }   /* no name (an SSMS template's <Name, type, value>): kept as written */
	dotted(p, R_NAME);
	if (what == K_view) {
		if (kind(p, 0) == T_LP) { size_t c = open_(p, N_COLUMNS); paren_run(p); close_(p, c); }
		while (!p->err && kw(p, 0) != K_as && !at_end(p)) bump(p, R_KEYWORD);
		need_kw(p, K_as);
		if (!(PG(p) && open_end(p))) query(p);
	} else {
		if (kind(p, 0) == T_LP && what != K_trigger) routine_params_proc(p);
		/* the header up to the body (returns .., language sql, set option ..,
		   referencing ..): an OPTION per clause, each on a line under the create */
		int body = 0;   /* a trigger: after for each row, a statement is its body */
		while (!p->err && !at_end(p) && !header_end(p, what, body)) {
			size_t o = open_(p, N_OPTION);
			do {
				int k = kind(p, 0), pw = last_kw(p);
				if (k == T_LP) { size_t c = open_(p, N_COLUMNS); paren_run(p); close_(p, c); }
				else if (k == T_WORD && !(pw == K_on || pw == K_as || pw == K_of || word_is_tok(p, p->last - 1, "specific")
				                          || p->m->t[p->last - 1].kind == T_DOT)) bump(p, R_KEYWORD);
				else bump(p, k == T_WORD || k == T_QNAME ? R_NAME : R_NONE);
				if (what == K_trigger && word_is_tok(p, p->last - 1, "each")) body = 1;
			} while (!p->err && !at_end(p) && !header_clause(p) && !header_end(p, what, body));
			close_(p, o);
		}
		if (!p->err && !at_end(p) && kind(p, 0) != T_SEMI) statement(p);
	}
	close_(p, n);
}
/* the statements of Db2 and PostgreSQL; 0 when w starts none of them (the
   T-SQL grammar goes on) */
static int proc_statement(P *p, int w)
{
	switch (w) {
	case K_if: if_proc(p); return 1;
	case K_case: case_proc(p); return 1;
	case K_while: while_proc(p); return 1;
	case K_loop: loop_proc(p); return 1;
	case K_repeat: repeat_proc(p); return 1;
	case K_declare: declare_proc(p); return 1;
	case K_set: set_proc(p); return 1;
	case K_call: call_(p); return 1;
	case K_signal: case K_resignal: signal_(p); return 1;
	case K_values: generic(p); return 1;
	case K_leave: case K_iterate: {
		size_t n = open_(p, w == K_leave ? N_BREAK : N_CONTINUE);
		bump(p, R_KEYWORD);
		if (kind(p, 0) == T_WORD && !reserved(p, kw(p, 0))) bump(p, R_NAME);
		close_(p, n);
		return 1;
	}
	case K_begin: {   /* begin [not] atomic .. end */
		size_t n = open_(p, N_BLOCK);
		bump(p, R_KEYWORD);
		if (kw(p, 0) == K_not && word_is(p, 1, "atomic")) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); }
		else if (word_is(p, 0, "atomic")) bump(p, R_KEYWORD);
		list(p, K_end, 0);
		if (!open_end(p)) {
			need_kw(p, K_end);
			/* l1: begin .. end l1 */
			size_t b = p->m->n[n].a;
			if (!p->err && b >= 2 && p->m->t[b - 1].kind == T_OP && p->m->src[p->m->t[b - 1].s] == ':'
			    && kind(p, 0) == T_WORD && !reserved(p, kw(p, 0)) && !op(p, 1, ":") && !proc_starter(p, 0)) bump(p, R_NAME);
		}
		close_(p, n);
		return 1;
	}
	case K_create: case K_alter: {
		int a = kw(p, 1) == K_or ? 3 : 1, what = kw(p, a);
		if (what == K_procedure || what == K_function || what == K_trigger || what == K_view) { routine_proc(p); return 1; }
		return 0;
	}
	case K_else: case K_elseif:   /* a template: the IF is in another template */
		if (!p->tmpl) return 0;
		{
			p->want_end = K_if;
			size_t n = open_(p, N_ELSE);
			bump(p, R_KEYWORD);
			if (w == K_elseif) { expr(p); if (!p->err && !open_end(p)) proc_body(p, K_then, K_else); }
			else list(p, K_end, 0);
			close_(p, n);
		}
		return 1;
	}
	if (for_loop_ahead(p, 0)) { for_proc(p); return 1; }
	if (proc_generic(p, 0)) { generic(p); return 1; }
	return 0;
}

/* ---- PostgreSQL and PL/pgSQL ---- */

/* PostgreSQL: a statement word of its own at n (PL/pgSQL's, and SQL statements
   the T-SQL grammar lacks) */
static int pg_starter(P *p, int n)
{
	static const char *const words[] = { "perform", "raise", "assert", "vacuum", "analyze", "analyse", "reset", "show", "lock",
	                                     "copy", "explain", "refresh", "listen", "notify", "unlisten", "discard", "reindex",
	                                     "cluster", "savepoint", "release", "move", "abort", "start" };
	int k = kw(p, n), k1 = kind(p, n + 1);
	if (k == K_loop || k == K_foreach || k == K_exit || k == K_call) return 1;
	if (k == K_for) return name_kind(k1) && (kw(p, n + 2) == K_in || kind(p, n + 2) == T_COMMA);   /* for r in */
	if (k == K_do) return dollar_open(p, n + 1) || word_is(p, n + 1, "language");
	if (op(p, n, "<<") && op(p, n + 2, ">>")) return 1;
	if (word_is(p, n, "get")) return word_is(p, n + 1, "diagnostics") || word_is(p, n + 2, "diagnostics");
	if (word_is(p, n, "comment")) return kw(p, n + 1) == K_on;
	if (k1 == T_COMMA || k1 == T_RP || k1 == T_OP || k1 == T_DOT) return 0;   /* a name in a list or an expression */
	for (size_t i = 0; i < sizeof words / sizeof *words; i++) if (word_is(p, n, words[i])) return 1;
	return 0;
}
/* the statements of a body up to its closing tag (an END nothing opened: an
   error of its own) */
static void pg_statements(P *p)
{
	Bm *m = p->m;
	for (;;) {
		list(p, 0, 0);
		if (m->oom || at_end(p) || kw(p, 0) != K_end) return;
		if (end_word(kw(p, 1))) { stray_end(p); continue; }
		size_t e = open_(p, N_ERROR);
		size_t at = sig(p, 0);
		bump(p, R_KEYWORD);
		if (kind(p, 0) == T_SEMI) bump(p, R_NONE);
		close_(p, e);
		m->n[e].flags |= NF_ERROR;
		bm_finding_fix(m, m->t[at].s, BM_PARSE, "an end without a begin", "remove it, or add its begin", -1, -1);
	}
}
/* $$ .. $$: a routine's body, a BLOCK between its tags */
static void pg_body(P *p)
{
	size_t b = open_(p, N_BLOCK);
	if (!dollar_open(p, 0)) fail(p);
	bump(p, R_NONE);
	int want = p->want_end;
	p->want_end = 0, p->body++;
	pg_statements(p);
	p->want_end = want, p->body--;
	if (kind(p, 0) == T_DOLLAR) bump(p, R_NONE);
	else if (!open_end(p)) fail(p);   /* a template: the body closes in another */
	close_(p, b);
}
/* a multi-word type starts at n: double precision, character varying, .. */
static int pg_type_words(P *p, int n)
{
	return (word_is(p, n, "double") && word_is(p, n + 1, "precision")) || (word_is(p, n, "bit") && word_is(p, n + 1, "varying"))
	    || ((word_is(p, n, "character") || word_is(p, n, "char")) && word_is(p, n + 1, "varying"))
	    || (word_is(p, n, "national") && (word_is(p, n + 1, "character") || word_is(p, n + 1, "char")))
	    || ((word_is(p, n, "timestamp") || word_is(p, n, "time")) && (kw(p, n + 1) == K_with || word_is(p, n + 1, "without")));
}
/* PostgreSQL's types: int, numeric(10, 2), double precision, character varying(10),
   timestamp(3) with time zone, t.c%type, t%rowtype, int[], int[3][3], int array */
static void pg_type(P *p)
{
	if (pg_type_words(p, 0)) {
		int national = word_is(p, 0, "national");
		bump(p, R_TYPE); bump(p, R_TYPE);
		if (national && word_is(p, 0, "varying")) bump(p, R_TYPE);
	} else if (name_kind(kind(p, 0)) || kw(p, 0)) dotted(p, R_TYPE);
	else fail(p);
	if (kind(p, 0) == T_LP) {
		bump(p, R_NONE);
		while (!p->err && kind(p, 0) != T_RP && !at_end(p)) bump(p, R_NONE);
		need_kind(p, T_RP);
	}
	if ((kw(p, 0) == K_with || word_is(p, 0, "without")) && word_is(p, 1, "time") && word_is(p, 2, "zone")) {
		bump(p, R_KEYWORD); bump(p, R_KEYWORD); bump(p, R_KEYWORD);
	}
	if (op(p, 0, "%") && (word_is(p, 1, "type") || word_is(p, 1, "rowtype"))) { bump(p, R_NONE); bump(p, R_KEYWORD); }
	while (!p->err && kind(p, 0) == T_LB) {
		bump(p, R_NONE);
		if (kind(p, 0) == T_NUMBER) bump(p, R_NONE);
		need_kind(p, T_RB);
	}
	if (word_is(p, 0, "array")) {
		bump(p, R_KEYWORD);
		if (kind(p, 0) == T_LB) { bump(p, R_NONE); if (kind(p, 0) == T_NUMBER) bump(p, R_NONE); need_kind(p, T_RB); }
	}
}
/* a declaration: name [constant] type [collate c] [not null] [:= | = | default x];
   name alias for $1; name [[no] scroll] cursor [(params)] for|is query */
static void pg_var(P *p)
{
	size_t v = open_(p, N_VAR_DECL);
	if (name_kind(kind(p, 0)) && kw(p, 0) != K_begin) bump(p, R_NAME); else fail(p);
	if (word_is(p, 0, "alias") && kw(p, 1) == K_for) {
		bump(p, R_KEYWORD); bump(p, R_KEYWORD);
		expr(p);
	} else if (kw(p, 0) == K_cursor || word_is(p, 0, "scroll") || (word_is(p, 0, "no") && word_is(p, 1, "scroll"))) {
		while (!p->err && !at_end(p) && kw(p, 0) != K_cursor) bump(p, R_KEYWORD);
		need_kw(p, K_cursor);
		if (kind(p, 0) == T_LP) { size_t c = open_(p, N_COLUMNS); paren_run(p); close_(p, c); }
		if (kw(p, 0) == K_for || kw(p, 0) == K_is) bump(p, R_KEYWORD); else fail(p);
		query(p);
	} else {
		if (word_is(p, 0, "constant")) bump(p, R_KEYWORD);
		size_t t = open_(p, N_TYPE);
		pg_type(p);
		close_(p, t);
		if (kw(p, 0) == K_collate) { bump(p, R_KEYWORD); bump(p, R_NAME); }
		if (kw(p, 0) == K_not && kw(p, 1) == K_null) { bump(p, R_KEYWORD); bump(p, R_KEYWORD); }
		if (op(p, 0, ":=") || op(p, 0, "=") || kw(p, 0) == K_default) { bump(p, kw(p, 0) ? R_KEYWORD : R_NONE); expr(p); }
	}
	need_kind(p, T_SEMI);
	close_(p, v);
}
/* declare: the declarations up to the block's begin */
static void pg_declare(P *p)
{
	size_t n = open_(p, N_DECLARE);
	need_kw(p, K_declare);
	while (!p->err && !at_end(p) && kw(p, 0) != K_begin && kw(p, 0) != K_declare) {
		if (kind(p, 0) == T_PARAM && (at_end(p) || line_start(p, 1) || kind(p, 1) == T_PARAM)) {   /* a parameter line */
			size_t t = open_(p, N_TPARAM);
			while (kind(p, 0) == T_PARAM && !p->err) { bump(p, R_NONE); if (line_start(p, 0)) break; }
			close_(p, t);
		} else pg_var(p);
	}
	close_(p, n);
}
/* when division_by_zero or sqlstate '22012' then: an exception handler's conditions */
static void pg_conditions(P *p)
{
	for (;;) {
		if (word_is(p, 0, "sqlstate")) { bump(p, R_KEYWORD); primary(p); }
		else if (word_is(p, 0, "others")) bump(p, R_KEYWORD);
		else if (name_kind(kind(p, 0))) bump(p, R_NAME);
		else fail(p);
		if (p->err || !eat_kw(p, K_or)) break;
	}
}
/* begin .. [exception when .. then ..] end [label]: a BLOCK; its exception part
   a CATCH of handlers, each an ELSE (when) holding a THEN block */
static void pg_block(P *p)
{
	size_t n = open_(p, N_BLOCK);
	need_kw(p, K_begin);
	list(p, K_end, K_exception);
	if (!p->err && kw(p, 0) == K_exception) {
		size_t c = open_(p, N_CATCH);
		bump(p, R_KEYWORD);
		while (!p->err && kw(p, 0) == K_when) {
			size_t h = open_(p, N_ELSE);
			bump(p, R_KEYWORD);
			pg_conditions(p);
			if (!p->err && !open_end(p)) proc_body(p, K_then, K_when);
			close_(p, h);
		}
		if (!p->err && kw(p, 0) != K_end && !open_end(p)) fail(p);
		close_(p, c);
	}
	if (!p->err && !open_end(p)) {
		need_kw(p, K_end);
		if (!p->err && kind(p, 0) == T_WORD && (!reserved(p, kw(p, 0)) || kind(p, 1) == T_SEMI) && !pg_starter(p, 0)) bump(p, R_NAME);   /* end label */
	}
	close_(p, n);
}
/* begin [work | transaction] [isolation level ..]: a transaction outside a body */
static void pg_transaction(P *p)
{
	size_t n = open_(p, N_TRAN);
	bump(p, R_KEYWORD);
	while (!p->err && !at_end(p) && kind(p, 0) == T_WORD) bump(p, R_KEYWORD);
	close_(p, n);
}
/* while c loop .. end loop [label] */
static void pg_while(P *p)
{
	p->want_end = K_loop;
	size_t n = open_(p, N_WHILE);
	need_kw(p, K_while);
	expr(p);
	if (!p->err && !open_end(p)) proc_body(p, K_loop, 0);
	if (!p->err) proc_end(p, K_loop);
	close_(p, n);
}
/* for i in [reverse] a..b [by s] loop, for r in query loop, for r in execute x
   [using ..] loop, foreach x [slice n] in array a loop; .. end loop [label] */
static void pg_for(P *p)
{
	p->want_end = K_loop;
	size_t n = open_(p, N_WHILE);
	int each = kw(p, 0) == K_foreach;
	bump(p, R_KEYWORD);
	for (;;) { if (name_kind(kind(p, 0))) dotted(p, R_NAME); else fail(p); if (p->err || !eat_kind(p, T_COMMA)) break; }
	if (each && word_is(p, 0, "slice")) { bump(p, R_KEYWORD); primary(p); }
	need_kw(p, K_in);
	if (each) { need_kw(p, K_array); expr(p); }
	else if (word_is(p, 0, "reverse")) bump(p, R_KEYWORD);
	if (each || p->err) ;
	else if (query_ahead(p, 0)) query(p);
	else if (kw(p, 0) == K_execute) {
		bump(p, R_KEYWORD);
		expr(p);
		if (eat_kw(p, K_using)) for (;;) { expr(p); if (p->err || !eat_kind(p, T_COMMA)) break; }
	} else {
		expr(p);
		if (eat_op(p, "..")) { expr(p); if (eat_kw(p, K_by)) expr(p); }
	}
	if (!p->err && !open_end(p)) proc_body(p, K_loop, 0);
	if (!p->err) proc_end(p, K_loop);
	close_(p, n);
}
/* exit|continue [label] [when c] */
static void pg_exit(P *p, int w)
{
	size_t n = open_(p, w == K_continue ? N_CONTINUE : N_BREAK);
	bump(p, R_KEYWORD);
	/* exit l1, exit outer when ..: a label is any word but when */
	if (kind(p, 0) == T_WORD && kw(p, 0) != K_when && (!reserved(p, kw(p, 0)) || kind(p, 1) == T_SEMI || kw(p, 1) == K_when)) bump(p, R_NAME);
	if (eat_kw(p, K_when)) expr(p);
	close_(p, n);
}
/* into [strict] a, b */
static void pg_into(P *p)
{
	if (!eat_kw(p, K_into)) return;
	eat_kw(p, K_strict);
	for (;;) { if (name_kind(kind(p, 0))) dotted(p, R_NAME); else fail(p); if (p->err || !eat_kind(p, T_COMMA)) break; }
}
/* return [x], return next [x], return query q, return query execute x [using ..] */
static void pg_return(P *p)
{
	size_t n = open_(p, N_RETURN);
	bump(p, R_KEYWORD);
	if (word_is(p, 0, "next")) bump(p, R_KEYWORD);
	else if (word_is(p, 0, "query")) {
		bump(p, R_KEYWORD);
		if (kw(p, 0) == K_execute) {
			bump(p, R_KEYWORD);
			expr(p);
			if (eat_kw(p, K_using)) for (;;) { expr(p); if (p->err || !eat_kind(p, T_COMMA)) break; }
		} else query(p);
		close_(p, n);
		return;
	}
	if (!p->err && kind(p, 0) != T_SEMI && !at_end(p) && kw(p, 0) != K_end) expr(p);
	close_(p, n);
}
/* execute x [into [strict] t] [using a, b] */
static void pg_execute(P *p)
{
	size_t n = open_(p, N_EXEC);
	bump(p, R_KEYWORD);
	expr(p);
	if (!p->err) pg_into(p);
	if (!p->err && eat_kw(p, K_using)) for (;;) { expr(p); if (p->err || !eat_kind(p, T_COMMA)) break; }
	close_(p, n);
}
/* raise [level] ['format' [, x ..]] | [sqlstate '..' | condition] [using option = x, ..] */
static void pg_raise(P *p)
{
	static const char *const levels[] = { "debug", "log", "info", "notice", "warning", "exception" };
	size_t n = open_(p, N_THROW);
	bump(p, R_KEYWORD);
	for (size_t i = 0; i < sizeof levels / sizeof *levels; i++) if (word_is(p, 0, levels[i])) { bump(p, R_KEYWORD); break; }
	if (kind(p, 0) == T_STRING) {
		primary(p);
		while (!p->err && eat_kind(p, T_COMMA)) expr(p);
	} else if (word_is(p, 0, "sqlstate")) { bump(p, R_KEYWORD); primary(p); }
	else if (kind(p, 0) == T_WORD && !reserved(p, kw(p, 0))) bump(p, R_NAME);
	if (!p->err && eat_kw(p, K_using)) for (;;) {
		size_t a = open_(p, N_ASSIGN);
		bump(p, R_KEYWORD);
		if (!(eat_op(p, "=") || eat_op(p, ":="))) fail(p);
		expr(p);
		close_(p, a);
		if (p->err || !eat_kind(p, T_COMMA)) break;
	}
	close_(p, n);
}
/* PostgreSQL: an assignment starts here: a name, its fields and subscripts, then := or = */
static int assign_ahead(P *p)
{
	int n = 0;
	if (!name_kind(kind(p, 0)) || (kind(p, 0) == T_WORD && reserved(p, kw(p, 0)))) return 0;
	for (n = 1;; ) {
		if (kind(p, n) == T_DOT && name_kind(kind(p, n + 1))) n += 2;
		else if (kind(p, n) == T_LB) {
			int d = 0;
			do {
				int k = kind(p, n++);
				if (k < 0) return 0;
				if (k == T_LB) d++; else if (k == T_RB) d--;
			} while (d > 0);
		} else break;
	}
	return op(p, n, ":=") || op(p, n, "=");
}
/* x := y, r.f := y, a[i] := y */
static void pg_assign(P *p)
{
	size_t n = open_(p, N_SET);
	size_t a = open_(p, N_ASSIGN);
	dotted(p, R_NAME);
	while (!p->err && kind(p, 0) == T_LB) {
		bump(p, R_NONE);
		expr(p);
		if (eat_op(p, ":")) expr(p);
		need_kind(p, T_RB);
		if (kind(p, 0) == T_DOT) dotted(p, R_NAME);
	}
	if (!(eat_op(p, ":=") || eat_op(p, "="))) fail(p);
	expr(p);
	close_(p, a);
	close_(p, n);
}
/* the options of a routine (returns t, language l, immutable, security definer,
   set x = y, ..): an OPTION each */
static int pg_option_start(P *p)
{
	static const char *const starts[] = { "returns", "language", "immutable", "stable", "volatile", "strict", "called",
	                                      "security", "external", "leakproof", "not", "parallel", "cost", "rows", "support",
	                                      "set", "window", "transform", "reset" };
	if (kind(p, 0) != T_WORD) return 0;
	if (kw(p, 0) == K_not && !word_is(p, 1, "leakproof")) return 0;
	for (size_t i = 0; i < sizeof starts / sizeof *starts; i++) if (word_is(p, 0, starts[i])) return 1;
	return 0;
}
/* a word of a routine option (called on null input, security definer, ..) */
static int pg_option_word(P *p)
{
	static const char *const words[] = { "on", "null", "input", "definer", "invoker", "safe", "unsafe", "restricted",
	                                     "for", "type", "to", "from", "current", "all" };
	if (pg_option_start(p) || kw(p, 0) == K_not) return 1;
	for (size_t i = 0; i < sizeof words / sizeof *words; i++) if (word_is(p, 0, words[i])) return 1;
	return 0;
}
static void pg_option(P *p)
{
	size_t o = open_(p, N_OPTION);
	if (!pg_option_start(p)) fail(p);   /* no option: a missing `;`, a statement after the body */
	else if (word_is(p, 0, "returns") && kw(p, 1) == K_null && word_is(p, 2, "on") && kw(p, 3) == K_null && word_is(p, 4, "input")) {
		for (int i = 0; i < 5; i++) bump(p, R_KEYWORD);   /* returns null on null input */
	} else if (word_is(p, 0, "returns")) {
		bump(p, R_KEYWORD);
		if (word_is(p, 0, "setof")) bump(p, R_KEYWORD);
		if (kw(p, 0) == K_table && kind(p, 1) == T_LP) { bump(p, R_KEYWORD); size_t c = open_(p, N_COLUMNS); paren_run(p); close_(p, c); }
		else { size_t t = open_(p, N_TYPE); pg_type(p); close_(p, t); }
	} else if (word_is(p, 0, "language")) {
		bump(p, R_KEYWORD);
		if (name_kind(kind(p, 0)) || kind(p, 0) == T_STRING) bump(p, R_NAME); else fail(p);
	} else do {
		int k = kind(p, 0), pw = last_kw(p);
		if (k == T_LP) paren_run(p);
		else bump(p, k == T_WORD && pg_option_word(p) && !(p->last && p->m->t[p->last - 1].kind == T_OP) && pw != K_to && pw != K_set
		             ? R_KEYWORD : R_NONE);   /* set x = v, set x to v: x a setting, v a value */
	} while (!p->err && !at_end(p) && kind(p, 0) != T_SEMI && kw(p, 0) != K_as && kind(p, 0) != T_DOLLAR && !pg_option_start(p));
	close_(p, o);
}
/* ( [in|out|inout|variadic] [name] type [default x | = x], .. ) */
static void pg_params(P *p)
{
	size_t n = open_(p, N_ROUTINE_PARAMS);
	need_kind(p, T_LP);
	while (!p->err && kind(p, 0) != T_RP && !at_end(p)) {
		size_t r = open_(p, N_ROUTINE_PARAM);
		if (kw(p, 0) == K_in || kw(p, 0) == K_out || word_is(p, 0, "inout") || kw(p, 0) == K_variadic) {
			if (!(kind(p, 1) == T_COMMA || kind(p, 1) == T_RP)) bump(p, R_KEYWORD);   /* not a parameter named out */
		}
		int k1 = kind(p, 1);
		if (name_kind(kind(p, 0)) && !(k1 == T_COMMA || k1 == T_RP || k1 == T_LP || k1 == T_LB || k1 == T_DOT || op(p, 1, "=")
		                              || op(p, 1, "%") || kw(p, 1) == K_default || pg_type_words(p, 0)))
			bump(p, R_NAME);
		size_t t = open_(p, N_TYPE);
		pg_type(p);
		close_(p, t);
		if (kw(p, 0) == K_default || op(p, 0, "=")) { bump(p, kw(p, 0) ? R_KEYWORD : R_NONE); expr(p); }
		close_(p, r);
		if (!eat_kind(p, T_COMMA)) break;
	}
	need_kind(p, T_RP);
	close_(p, n);
}
static int pg_sql_body_ahead(P *p);
static void pg_sql_body(P *p);
/* create [or replace] function|procedure f(..) options as $$ .. $$ | as 'x' [, 'y'] [options] */
static void pg_routine(P *p)
{
	size_t n = open_(p, N_ROUTINE);
	bump(p, R_KEYWORD);
	if (eat_kw(p, K_or)) { if (word_is(p, 0, "replace")) bump(p, R_KEYWORD); else fail(p); }
	bump(p, R_KEYWORD);
	dotted(p, R_NAME);
	if (p->last && p->m->t[p->last - 1].kind != T_DOT) p->m->t[p->last - 1].role = R_FUNCTION;   /* f(..): no gap before its ( */
	if (kind(p, 0) == T_LP) pg_params(p); else fail(p);
	while (!p->err && !at_end(p) && kind(p, 0) != T_SEMI && kw(p, 0) != K_as && kind(p, 0) != T_DOLLAR && !pg_sql_body_ahead(p)) pg_option(p);
	if (!p->err && pg_sql_body_ahead(p)) pg_sql_body(p);
	else if (!p->err && eat_kw(p, K_as)) {
		if (kind(p, 0) == T_DOLLAR) pg_body(p);
		else if (kind(p, 0) == T_STRING) { bump(p, R_NONE); if (eat_kind(p, T_COMMA)) need_kind(p, T_STRING); }
		else fail(p);
	}
	while (!p->err && !at_end(p) && kind(p, 0) != T_SEMI) pg_option(p);
	close_(p, n);
}
/* a SQL-standard body: return x; begin atomic .. end */
static int pg_sql_body_ahead(P *p) { return kw(p, 0) == K_return || (kw(p, 0) == K_begin && word_is(p, 1, "atomic")); }
static void pg_sql_body(P *p)
{
	if (kw(p, 0) == K_return) {
		size_t r = open_(p, N_RETURN);
		bump(p, R_KEYWORD);
		expr(p);
		close_(p, r);
		return;
	}
	size_t b = open_(p, N_BLOCK);
	bump(p, R_KEYWORD); bump(p, R_KEYWORD);
	p->body++;
	list(p, K_end, 0);
	p->body--;
	need_kw(p, K_end);
	close_(p, b);
}
/* do [language l] $$ .. $$ [language l] */
static void pg_do(P *p)
{
	size_t n = open_(p, N_ROUTINE);
	bump(p, R_KEYWORD);
	if (word_is(p, 0, "language")) pg_option(p);
	if (dollar_open(p, 0)) pg_body(p);
	else if (kind(p, 0) == T_STRING) bump(p, R_NONE);
	else fail(p);
	if (!p->err && word_is(p, 0, "language")) pg_option(p);
	close_(p, n);
}
/* the statements of PostgreSQL and PL/pgSQL; 0 when w starts none of them
   (the T-SQL grammar goes on) */
static int pg_statement(P *p, int w)
{
	if (assign_ahead(p)) { pg_assign(p); return 1; }
	switch (w) {
	case K_if: if_proc(p); return 1;
	case K_case: case_proc(p); return 1;
	case K_while: pg_while(p); return 1;
	case K_loop: loop_proc(p); return 1;
	case K_for: case K_foreach: pg_for(p); return 1;
	case K_exit: case K_continue: pg_exit(p, w); return 1;
	case K_return: pg_return(p); return 1;
	case K_execute: pg_execute(p); return 1;
	case K_call: call_(p); return 1;
	case K_declare: if (p->body) pg_declare(p); else generic(p); return 1;
	case K_begin:
		if (p->body && !(kind(p, 1) == T_SEMI || kw(p, 1) == K_transaction || word_is(p, 1, "work") || word_is(p, 1, "isolation"))) pg_block(p);
		else pg_transaction(p);
		return 1;
	case K_do:
		if (!(dollar_open(p, 1) || word_is(p, 1, "language") || kind(p, 1) == T_STRING)) return 0;
		pg_do(p);
		return 1;
	case K_null: case K_open: generic(p); return 1;
	case K_create: case K_alter: {
		int a = kw(p, 1) == K_or ? 3 : 1, what = kw(p, a);
		if (w == K_create && (what == K_function || what == K_procedure)) pg_routine(p);
		else if (w == K_create && what == K_view) routine_proc(p);
		else generic(p);
		return 1;
	}
	case K_exception:   /* a template: the block is in another template */
		if (!p->tmpl) return 0;
		{
			size_t c = open_(p, N_CATCH);
			bump(p, R_KEYWORD);
			while (!p->err && kw(p, 0) == K_when) {
				size_t h = open_(p, N_ELSE);
				bump(p, R_KEYWORD);
				pg_conditions(p);
				if (!p->err && !open_end(p)) proc_body(p, K_then, K_when);
				close_(p, h);
			}
			close_(p, c);
		}
		return 1;
	case K_values: { size_t n = open_(p, N_QUERY_STMT); query(p); close_(p, n); return 1; }
	case K_else: case K_elsif:   /* a template: the IF is in another template */
		if (!p->tmpl) return 0;
		{
			p->want_end = K_if;
			size_t n = open_(p, N_ELSE);
			bump(p, R_KEYWORD);
			if (w == K_elsif) { expr(p); if (!p->err && !open_end(p)) proc_body(p, K_then, K_else); }
			else list(p, K_end, 0);
			close_(p, n);
		}
		return 1;
	}
	if (word_is(p, 0, "perform")) { size_t n = open_(p, N_QUERY_STMT); query(p); close_(p, n); return 1; }
	if (op(p, 0, "#") && kind(p, 1) == T_WORD && kind(p, 2) == T_WORD) {   /* #variable_conflict use_column */
		size_t n = open_(p, N_GENERIC);
		bump(p, R_NONE); bump(p, R_KEYWORD); bump(p, R_KEYWORD);
		close_(p, n);
		return 1;
	}
	if (word_is(p, 0, "raise")) { pg_raise(p); return 1; }
	if (word_is(p, 0, "assert")) {
		size_t n = open_(p, N_THROW);
		bump(p, R_KEYWORD);
		expr(p);
		if (!p->err && eat_kind(p, T_COMMA)) expr(p);
		close_(p, n);
		return 1;
	}
	if (pg_starter(p, 0)) { generic(p); return 1; }   /* the SQL statements kept as written */
	return 0;
}
static void statement_(P *p);
/* a statement; inside it, a plain END closes (its constructs say otherwise) */
static void statement(P *p)
{
	int want = p->want_end;
	p->want_end = 0;
	statement_(p);
	p->want_end = want;
}
static void statement_(P *p)
{
	if (++p->depth > p->m->maxdepth) { deep_fail(p); return; }
	int k = kind(p, 0), w = kw(p, 0);
	if (k == T_SEMI) { leaf(p, N_EMPTY, R_NONE); p->depth--; return; }
	if (params_then_clause(p)) { fragment(p); p->depth--; return; }
	/* a template parameter alone on its line (it may expand to a clause or a statement) */
	if (k == T_PARAM && (line_start(p, 1) || at_end(p) || kind(p, 1) == T_PARAM)) {
		size_t n = open_(p, N_TPARAM);
		while (kind(p, 0) == T_PARAM && !p->err) { bump(p, R_NONE); if (line_start(p, 0)) break; }
		close_(p, n);
		p->depth--;
		return;
	}
	/* PostgreSQL: <<name>> */
	if (PG(p) && op(p, 0, "<<") && name_kind(kind(p, 1)) && op(p, 2, ">>")) {
		size_t n = open_(p, N_LABEL);
		bump(p, R_KEYWORD); bump(p, R_NAME); bump(p, R_KEYWORD);   /* the brackets keyword: no gaps (tok.c), not shifts */
		close_(p, n);
		p->depth--;
		return;
	}
	/* label: name: */
	if ((k == T_WORD || k == T_QNAME) && op(p, 1, ":") && !reserved(p, w)) {
		size_t n = open_(p, N_LABEL);
		bump(p, R_NAME); bump(p, R_NONE);
		close_(p, n);
		p->depth--;
		return;
	}
	size_t start = p->m->nn;
	if (!((DB2(p) && proc_statement(p, w)) || (PG(p) && pg_statement(p, w)))) switch (w) {
	case K_select: { size_t n = open_(p, N_QUERY_STMT); query(p); close_(p, n); break; }
	case K_with:
		if (cte_ahead(p, 0)) {
			size_t n = open_(p, N_QUERY_STMT);
			with_(p);
			int d = kw(p, 0);
			if (d == K_insert) insert_(p);
			else if (d == K_update) update_(p);
			else if (d == K_delete) delete_(p);
			else if (d == K_merge) merge_(p);
			else query(p);
			close_(p, n);
		} else generic(p);
		break;
	case K_insert: insert_(p); break;
	case K_update: update_(p); break;
	case K_delete: delete_(p); break;
	case K_merge: merge_(p); break;
	case K_declare: declare_(p); break;
	case K_set: set_(p); break;
	case K_if: cond_stmt(p, N_IF, K_if); break;
	case K_while: cond_stmt(p, N_WHILE, K_while); break;
	case K_begin: begin_(p); break;
	case K_exec: case K_execute: exec_(p); break;
	case K_return: {
		size_t n = open_(p, N_RETURN);
		bump(p, R_KEYWORD);
		if (expr_follows(p)) { if (query_ahead(p, 0) && kind(p, 0) != T_LP) query(p); else expr(p); }
		close_(p, n);
		break;
	}
	case K_throw: {
		size_t n = open_(p, N_THROW);
		bump(p, R_KEYWORD);
		if (expr_follows(p)) for (;;) { expr(p); if (p->err || !eat_kind(p, T_COMMA)) break; }
		close_(p, n);
		break;
	}
	case K_print: { size_t n = open_(p, N_PRINT); bump(p, R_KEYWORD); expr(p); close_(p, n); break; }
	case K_raiserror: {
		size_t n = open_(p, N_RAISERROR);
		bump(p, R_KEYWORD);
		args(p);
		if (kw(p, 0) == K_with) { bump(p, R_KEYWORD); for (;;) { bump(p, R_KEYWORD); if (!eat_kind(p, T_COMMA)) break; } }
		close_(p, n);
		break;
	}
	case K_commit: case K_rollback: case K_save: {
		size_t n = open_(p, N_TRAN);
		bump(p, R_KEYWORD);
		if (kw(p, 0) == K_tran || kw(p, 0) == K_transaction || word_is(p, 0, "work")) bump(p, R_KEYWORD);
		if (PROCEDURAL(p) && kw(p, 0) == K_to) {   /* rollback to savepoint s */
			bump(p, R_KEYWORD);
			if (word_is(p, 0, "savepoint")) bump(p, R_KEYWORD); else fail(p);
		}
		if ((kind(p, 0) == T_VAR || nameish(p, 0)) && !line_start(p, 0)) bump(p, R_NAME);
		close_(p, n);
		break;
	}
	case K_open: case K_close: case K_deallocate: {
		size_t n = open_(p, N_CURSOR_OP);
		bump(p, R_KEYWORD);
		if (word_is(p, 0, "global")) bump(p, R_KEYWORD);
		if (kind(p, 0) == T_VAR || name_kind(kind(p, 0))) bump(p, R_NAME); else fail(p);
		close_(p, n);
		break;
	}
	case K_fetch: {
		size_t n = open_(p, N_CURSOR_OP);
		bump(p, R_KEYWORD);
		if (word_is(p, 0, "next") || word_is(p, 0, "prior") || word_is(p, 0, "first") || word_is(p, 0, "last")) bump(p, R_KEYWORD);
		else if (word_is(p, 0, "absolute") || word_is(p, 0, "relative")) { bump(p, R_KEYWORD); expr(p); }
		eat_kw(p, K_from);
		if (word_is(p, 0, "global")) bump(p, R_KEYWORD);
		if (kind(p, 0) == T_VAR || name_kind(kind(p, 0))) bump(p, R_NAME); else fail(p);
		if (eat_kw(p, K_into)) for (;;) {
			if (kind(p, 0) == T_VAR || (PROCEDURAL(p) && kind(p, 0) == T_WORD && !reserved(p, kw(p, 0)))) bump(p, R_NONE); else fail(p);
			if (p->err || !eat_kind(p, T_COMMA)) break;
		}
		close_(p, n);
		break;
	}
	case K_goto: { size_t n = open_(p, N_GOTO); bump(p, R_KEYWORD); bump(p, R_NAME); close_(p, n); break; }
	case K_break: leaf(p, N_BREAK, R_KEYWORD); break;
	case K_continue: leaf(p, N_CONTINUE, R_KEYWORD); break;
	case K_create: case K_alter: {
		int a = kw(p, 1) == K_or ? 3 : 1;
		int what = kw(p, a);
		if (create_table_ahead(p)) create_table(p);
		else if (what == K_proc || what == K_procedure || what == K_function || what == K_trigger || what == K_view) routine(p);
		else generic(p);
		break;
	}
	case K_waitfor: { size_t n = open_(p, N_WAITFOR); bump(p, R_KEYWORD); bump(p, R_KEYWORD); expr(p); close_(p, n); break; }
	case K_truncate: case K_use: case K_drop: case K_grant: case K_revoke: case K_deny: case K_kill: case K_dbcc:
	case K_backup: case K_restore: case K_checkpoint: case K_reconfigure: case K_bulk: case K_enable: case K_disable:
		generic(p);
		break;
	case K_else:
		if (p->tmpl) {   /* the IF is in another template */
			size_t n = open_(p, N_ELSE);
			bump(p, R_KEYWORD);
			if (!at_end(p)) statement(p);
			close_(p, n);
		} else fail(p);
		break;
	default:
		if (k == T_LP && query_ahead(p, 0)) { size_t n = open_(p, N_QUERY_STMT); query(p); close_(p, n); break; }
		if (generic_word(p, 0)) { generic(p); break; }
		if (p->tmpl && clause_ahead(p)) { fragment(p); break; }
		fail(p);
	}
	if (!p->err) while (kind(p, 0) == T_SEMI && !p->m->oom) { /* the terminator belongs to its statement */
		bump(p, R_NONE);
		if (start < p->m->nn) close_(p, start);
		break;
	}
	p->depth--;
}

/* statements up to END (stop1), stop2, or the batch's end; a failed statement
   becomes an ERROR node and parsing resumes after it */
/* Db2, PostgreSQL: END IF (END CASE, ..) where nothing it closes is open: an
   error of its own, so the block around it keeps its END */
static void stray_end(P *p)
{
	Bm *m = p->m;
	size_t at = sig(p, 0);
	size_t e = open_(p, N_ERROR);
	bump(p, R_KEYWORD);
	bump(p, R_KEYWORD);
	if (kind(p, 0) == T_WORD && !reserved(p, kw(p, 0)) && !op(p, 1, ":") && !dialect_starter(p, 0)) bump(p, R_NAME);
	if (kind(p, 0) == T_SEMI) bump(p, R_NONE);
	close_(p, e);
	m->n[e].flags |= NF_ERROR;
	bm_finding_fix(m, m->t[at].s, BM_PARSE, "an end if, end case or end of a loop where none is open",
	               "remove it, or add what it closes", -1, -1);
}
static void list(P *p, int stop1, int stop2)
{
	size_t prev_mark = SIZE_MAX, prev_before = 0, prev_fmark = 0;   /* the statement before */
	while (!at_end(p) && !p->m->oom) {
		int w = kw(p, 0);
		if (PROCEDURAL(p) && stop1 == K_end && w == K_end && end_word(kw(p, 1)) && kw(p, 1) != p->want_end) {
			stray_end(p);
			prev_mark = SIZE_MAX;
			continue;
		}
		if ((stop1 && w == stop1) || (stop2 && w == stop2) || (stop2 == K_else && (w == K_elseif || (PG(p) && w == K_elsif)))
		    || (stop2 == K_when && w == K_else)) break;
		if (!stop1 && w == K_end) break;   /* an END the caller does not expect: the caller fails */
		if (p->m->cancel && (++p->m->polls & 63) == 0 && p->m->cancel(p->m->cancel_ctx)) { p->m->canceled = 1, p->m->oom = 1; break; }
		size_t mark = p->m->nn, before = sig(p, 0), fmark = p->m->nf, nested_at = SIZE_MAX;
		int depth = p->depth;
		if (p->memo && p->memo[before].err_at) {   /* failed before: the same again */
			p->err = 1, p->err_at = p->memo[before].err_at - 1, nested_at = p->memo[before].nested_at, p->deep = p->memo[before].deep;
		} else {
			statement(p);
			if (p->err && !p->m->oom && before < p->m->nt) {
				Bm *m = p->m;
				if (!p->memo) {
					p->memo = m->al.realloc(m->al.ctx, NULL, m->nt * sizeof *p->memo);
					if (p->memo) memset(p->memo, 0, m->nt * sizeof *p->memo);
				}
				if (p->memo) p->memo[before] = (Memo){ p->err_at + 1, m->nf > fmark ? m->f[fmark].at : SIZE_MAX, p->deep };
			}
		}
		if (p->err || sig(p, 0) == before) {
			Bm *m = p->m;
			if (m->oom) return;
			/* a failure that starts mid-line, not after a `;`: the statement before
			   it on that line ended early (`.. and t.type_of table = 0`), so it
			   goes too */
			size_t q = before, failed_at = before;
			while (q > 0 && (m->t[q - 1].kind == T_LCOMMENT || m->t[q - 1].kind == T_BCOMMENT)) q--;
			if (prev_mark != SIZE_MAX && m->n[prev_mark].kind != N_ERROR && q > 0 && m->t[q - 1].kind != T_SEMI
			    && !memchr(m->src + m->t[q - 1].e, '\n', m->t[before].s - m->t[q - 1].e))
				mark = prev_mark, before = prev_before, fmark = prev_fmark;
			/* the failed statement's nodes go; one ERROR node covers its tokens */
			m->nn = mark;
			size_t err_at = p->err_at;
			/* one finding per ERROR: where its first nested failure was, else where it failed */
			size_t at = m->nf > fmark ? m->f[fmark].at : nested_at != SIZE_MAX ? nested_at
			          : m->t[err_at < m->nt ? err_at : before < m->nt ? before : m->nt - 1].s;
			m->nf = fmark;
			p->pos = before, p->err = 0, p->depth = depth;
			size_t e = open_(p, N_ERROR);
			if (dollar_open(p, 0)) skip_body(p); else bump(p, R_NONE);
			skip_rest(p, 1);
			while (sig(p, 0) <= failed_at && !at_end(p)) bump(p, R_NONE);   /* always past where it failed */
			close_(p, e);
			m->n[e].flags |= NF_ERROR;
			if (p->deep) bm_finding_fix(m, at, BM_DEPTH, "the statement is nested deeper than the nesting limit (400 levels unless BmOptions.max_nesting says otherwise), so it is kept as written",
				               "split it: put the inner part in a temporary table or a variable", -1, -1);
			else bm_finding_fix(m, at, BM_PARSE, "the statement does not parse from here, so it is kept as written",
				               "check the syntax here: a misspelled keyword, a missing comma or bracket", -1, -1);
			p->deep = 0;
		}
		prev_mark = mark, prev_before = before, prev_fmark = fmark;
	}
}

int bm_parse(Bm *m)
{
	P p = { m, 0, 0, 0, 0, 0, (m->opts & BM_OPT_TEMPLATE) != 0, m->opts & BM_OPT_DIALECT, NULL, 0,
	        (m->opts & BM_OPT_TEMPLATE) && (m->opts & BM_OPT_DIALECT) == BM_OPT_PG, NULL, 0, 0, 0 };
	m->nn = 0;
	size_t f = open_(&p, N_FILE);
	while (sig(&p, 0) < m->nt && !m->oom) {
		size_t b = open_(&p, N_BATCH);
		for (;;) {
			list(&p, 0, 0);
			if (PG(&p) && p.tmpl && kind(&p, 0) == T_DOLLAR) {   /* the end of a body another template opened */
				size_t e = open_(&p, N_CLOSER);
				bump(&p, R_NONE);
				while (!p.err && !at_end(&p) && pg_option_start(&p)) pg_option(&p);
				if (kind(&p, 0) == T_SEMI) bump(&p, R_NONE);
				close_(&p, e);
				if (p.err) p.err = 0;
				continue;
			}
			if (PG(&p) && kind(&p, 0) == T_DOLLAR) {   /* a closing tag no body is open for */
				size_t e = open_(&p, N_ERROR);
				size_t at = sig(&p, 0);
				bump(&p, R_NONE);
				close_(&p, e);
				m->n[e].flags |= NF_ERROR;
				bm_finding_fix(m, m->t[at].s, BM_PARSE, "the end of a body that does not parse", "check the syntax of the routine it closes", -1, -1);
				continue;
			}
			if (PG(&p) && !p.body && kw(&p, 0) == K_end) {   /* end [work | transaction]: a commit */
				size_t e = open_(&p, N_TRAN);
				bump(&p, R_KEYWORD);
				if (kw(&p, 0) == K_transaction || word_is(&p, 0, "work")) bump(&p, R_KEYWORD);
				if (kind(&p, 0) == T_SEMI) bump(&p, R_NONE);
				close_(&p, e);
				continue;
			}
			/* a stray END at the top: an error statement */
			if (kw(&p, 0) == K_end && p.tmpl) {   /* the END of a block a previous template opened */
				size_t e = open_(&p, N_CLOSER);
				bump(&p, R_KEYWORD);
				if (kw(&p, 0) == K_try || kw(&p, 0) == K_catch || (PROCEDURAL(&p) && end_word(kw(&p, 0)))) bump(&p, R_KEYWORD);
				while (kind(&p, 0) == T_SEMI) bump(&p, R_NONE);
				close_(&p, e);
				continue;
			}
			if (kw(&p, 0) == K_end && PROCEDURAL(&p) && end_word(kw(&p, 1))) { stray_end(&p); continue; }
			if (kw(&p, 0) == K_end) {
				size_t e = open_(&p, N_ERROR);
				size_t at = sig(&p, 0);
				bump(&p, R_KEYWORD);
				close_(&p, e);
				m->n[e].flags |= NF_ERROR;
				bm_finding_fix(m, m->t[at].s, BM_PARSE, "an end without a begin", "remove it, or add its begin", -1, -1);
				continue;
			}
			break;
		}
		close_(&p, b);
		if (kind(&p, 0) == T_GO) leaf(&p, N_GO, R_KEYWORD);
	}
	/* trailing comments belong to the file */
	p.pos = m->nt;
	close_(&p, f);
	if (m->nn) m->n[0].z = (uint32_t)m->nt, m->n[0].a = 0;
	/* flags: errors and template parameters propagate to ancestors */
	/* (a prefix count of the parameters answers "is one in [a, z)" at once: a scan per node is quadratic on a chain) */
	uint32_t *params = m->al.realloc(m->al.ctx, NULL, (m->nt + 1) * sizeof *params);
	if (!params) m->oom = 1;
	else {
		params[0] = 0;
		for (size_t t = 0; t < m->nt; t++) params[t + 1] = params[t] + (m->t[t].kind == T_PARAM);
		for (size_t i = m->nn; i-- > 0; ) {
			Node *n = &m->n[i];
			uint32_t za = n->z < m->nt ? n->z : (uint32_t)m->nt, aa = n->a < za ? n->a : za;
			if (params[za] - params[aa]) n->flags |= NF_TEMPLATE;
			for (size_t c = i + 1; c < n->end; c = m->n[c].end) n->flags |= m->n[c].flags & NF_ERROR;
		}
		m->al.realloc(m->al.ctx, params, 0);
	}
	if (p.memo) m->al.realloc(m->al.ctx, p.memo, 0);
	if (p.links) m->al.realloc(m->al.ctx, p.links, 0);
	return m->oom ? -1 : 0;
}

#define X(n) #n,
static const char *const node_names[] = { "NONE", NODES };
#undef X
const char *bm_node_name(int k) { return k >= 0 && k < N_COUNT ? node_names[k] : "?"; }
