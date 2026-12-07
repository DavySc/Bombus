/* The token rules shared by the checker and the printer: the gap between two
   tokens on a line, and which capitals the style lowercases (spec/RULES.md S
   and K). */
#include <string.h>
#include "bm.h"

static int is_comment_kind(int k) { return k == T_LCOMMENT || k == T_BCOMMENT; }
static int has_upper(const char *s, size_t n) { for (size_t i = 0; i < n; i++) if (s[i] >= 'A' && s[i] <= 'Z') return 1; return 0; }
static size_t tlen(const Bm *m, size_t t) { return m->t[t].e - m->t[t].s; }
static int tkw(const Bm *m, size_t t) { return t < m->nt && m->t[t].kind == T_WORD ? m->t[t].kw : 0; }
static int is_op(const Bm *m, size_t t, const char *op) { return m->t[t].kind == T_OP && tlen(m, t) == strlen(op) && !memcmp(m->src + m->t[t].s, op, tlen(m, t)); }
/* token t is the word w (lowercase), any case */
static int is_word(const Bm *m, size_t t, const char *w)
{
	size_t n = strlen(w);
	if (t >= m->nt || m->t[t].kind != T_WORD || tlen(m, t) != n) return 0;
	for (size_t i = 0; i < n; i++) {
		char c = m->src[m->t[t].s + i];   /* fold letters only: '_' | 32 is not '_' */
		if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != w[i]) return 0;
	}
	return 1;
}

/* a `(` after a: a function call's, a type's (varchar(10)), RAISERROR's
   (18 : 3 in templates), IDENTITY(1, 1) and FOR XML PATH('') */
static int call_paren(const Bm *m, size_t a)
{
	const Tok *t = &m->t[a];
	if (t->role == R_FUNCTION || t->role == R_TYPE) return 1;
	if (t->kind != T_WORD) return 0;
	if (t->kw == K_table) return 0;   /* declare @t table (..) */
	if (t->kw == K_raiserror || t->kw == K_identity) return 1;
	if (bm_builtin_type_in(m->src + t->s, tlen(m, a), m->opts & BM_OPT_DIALECT) && !(a && m->t[a - 1].kind == T_DOT)) return 1;
	/* a word the parser left without a role (inside a definition, a hint, FOR XML) */
	return t->role == R_NONE && !bm_reserved_in(t->kw, m->opts & BM_OPT_DIALECT);
}

int bm_want_gap(const Bm *m, const Facts *f, const uint8_t *brk, size_t a, size_t b)
{
	int ka = m->t[a].kind, kb = m->t[b].kind;
	if (is_comment_kind(kb)) return 1;
	if (ka == T_BCOMMENT) return 1;
	if (kb == T_COMMA || kb == T_SEMI) return 0;
	if (ka == T_SEMI) return brk[a] ? 0 : 1;   /* ;with */
	if (kb == T_RP || ka == T_LP) return 0;
	if (ka == T_DOT || kb == T_DOT) return 0;
	if (is_op(m, a, "::") || is_op(m, b, "::")) return 0;
	if ((m->opts & BM_OPT_DIALECT) == BM_OPT_PG) {
		/* a[1], a[1:2], int[], array[1, 2]; 1..10; t.c%type; <<label>> (the parser marks the % of a type
		   and a label's brackets: a % type and 1 << 2 >> 1 keep their gaps) */
		if (ka == T_LB || kb == T_RB) return 0;
		if (kb == T_LB) return ka == T_COMMA || ka == T_OP ? 1 : 0;
		if (is_op(m, a, ":") || is_op(m, b, ":") || is_op(m, a, "..") || is_op(m, b, "..")) return 0;
		if (is_op(m, b, "%") && b + 1 < m->nt && m->t[b + 1].role == R_KEYWORD && (is_word(m, b + 1, "type") || is_word(m, b + 1, "rowtype"))) return 0;
		if (is_op(m, a, "%") && m->t[b].role == R_KEYWORD && (is_word(m, b, "type") || is_word(m, b, "rowtype"))) return 0;
		if ((is_op(m, a, "<<") && m->t[a].role == R_KEYWORD) || (is_op(m, b, ">>") && m->t[b].role == R_KEYWORD)) return 0;
	}
	if (kb == T_LP) {
		if (ka == T_LP) return 0;
		if (ka == T_PARAM) return -1;
		return call_paren(m, a) ? 0 : 1;
	}
	/* two tokens that would lex as a comment when joined: `- -1`, `/ *` */
	if (m->t[b].s > m->t[a].s && m->t[a].e > m->t[a].s) {
		char la = m->src[m->t[a].e - 1], fb = m->src[m->t[b].s];
		if ((la == '-' && fb == '-') || (la == '/' && fb == '*')) return 1;
	}
	if (f->tf[a] & TF_UNARY) return 0;
	if (is_op(m, b, ":")) return 0;   /* label: */
	return 1;
}

int bm_case_rule(const Bm *m, const Facts *f, size_t i, const char **why)
{
	const Tok *t = &m->t[i];
	int md = f->mode[i];
	if (md == MODE_SKIP) return 0;
	const char *s = m->src + t->s;
	size_t n = tlen(m, i);
	if (!has_upper(s, n)) return 0;
	int after_dot = i && m->t[i - 1].kind == T_DOT, before_dot = i + 1 < m->nt && m->t[i + 1].kind == T_DOT;
	if (t->kind == T_VAR) {
		if (n > 1 && s[1] == '@') return *why = "a @@ function in capitals", BM_CASE;
		if (md == MODE_CHECK) return *why = "capitals in a variable name", BM_CAPS;
		return 0;
	}
	if (t->kind == T_QNAME) return md == MODE_CHECK ? (*why = "capitals in a bracketed name", BM_CAPS) : 0;
	if (t->kind != T_WORD) return 0;
	int r = t->role;
	if (r == R_KEYWORD || (r == R_NONE && bm_reserved_in(t->kw, m->opts & BM_OPT_DIALECT))) return *why = "a keyword in capitals", BM_CASE;
	if (md == MODE_GENERIC) {
		/* the words of a SET option statement are keywords, except a name (the
		   table of SET IDENTITY_INSERT, a dotted name) and a value after `=`;
		   elsewhere in a generic statement (DDL) a word may be a name */
		if (!(f->tf[i] & TF_SET_OPTION) || (f->tf[i] & TF_IDENT_NEXT) || after_dot || before_dot) return 0;
		if (i && is_op(m, i - 1, "=")) return 0;
		return *why = "a SET option in capitals", BM_CASE;
	}
	if (i && tkw(m, i - 1) == K_collate) return 0;   /* a collation name keeps its case */
	if (r == R_FUNCTION && !after_dot && bm_builtin_function(s, n)) return *why = "a built-in function in capitals", BM_CASE;
	if (r == R_TYPE && !after_dot && !before_dot && bm_builtin_type_in(s, n, m->opts & BM_OPT_DIALECT)) return *why = "a built-in type in capitals", BM_CASE;
	if (r == R_NONE && bm_builtin_function(s, n) && i + 1 < m->nt && m->t[i + 1].kind == T_LP) return *why = "a built-in function in capitals", BM_CASE;
	return *why = r == R_NONE ? "capitals in a word" : "capitals in a name", BM_CAPS;
}
