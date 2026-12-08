/* The token rules shared by the checker and the printer: the gap between two
   tokens on a line, and which capitals the style lowercases (spec/RULES.md S
   and K). */
#include <string.h>
#include "bm.h"

static int is_comment_kind(int k) { return k == T_LCOMMENT || k == T_BCOMMENT; }
static int has_upper(const char *s, size_t n) { for (size_t i = 0; i < n; i++) if (s[i] >= 'A' && s[i] <= 'Z') return 1; return 0; }
static size_t tlen(const Bm *m, size_t t) { return m->t[t].e - m->t[t].s; }
static int tkw(const Bm *m, size_t t) { return t < m->nt && m->t[t].kind == T_WORD ? m->t[t].kw : 0; }
/* s[0..n) is the lowercase word w, in any case */
static int ieq(const char *s, size_t n, const char *w)
{
	if (n != strlen(w)) return 0;
	for (size_t k = 0; k < n; k++) if ((s[k] | 32) != w[k]) return 0;
	return 1;
}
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
		{   /* a name as typed (set schema MyLib, a collation name): any MixedCase word the style does not know; in Db2 and
			   PostgreSQL also an unknown word after `schema`, `path`, `to` or a comma (SET PATH = a, QSYS2). The option words
			   (ISOLATION LEVEL SERIALIZABLE, SESSION CHARACTERISTICS) are recased whole. */
			int lo = 0, ctx = 0;
			for (size_t k = 0; k < n; k++) if (s[k] >= 'a' && s[k] <= 'z') lo = 1;
			if ((m->opts & BM_OPT_DIALECT) && i) {
				const Tok *pt = &m->t[i - 1];
				const char *ps = m->src + pt->s;
				size_t pn = pt->e - pt->s;
				ctx = pt->kind == T_COMMA || (pt->kind == T_WORD && (ieq(ps, pn, "schema") || ieq(ps, pn, "path") || ieq(ps, pn, "to")));
			}
			int known = bm_known_in(bm_word(s, n), m->opts & BM_OPT_DIALECT) || bm_builtin_function(s, n) || bm_builtin_type_in(s, n, m->opts & BM_OPT_DIALECT);
			if (!known && (lo || ctx)) return 0;
		}
		return *why = "a SET option in capitals", BM_CASE;
	}
	if (i && tkw(m, i - 1) == K_collate) return 0;   /* a collation name keeps its case */
	if (r == R_FUNCTION && !after_dot && bm_builtin_function(s, n)) return *why = "a built-in function in capitals", BM_CASE;
	if (r == R_TYPE && !after_dot && !before_dot && bm_builtin_type_in(s, n, m->opts & BM_OPT_DIALECT)) return *why = "a built-in type in capitals", BM_CASE;
	if (r == R_NONE && bm_builtin_function(s, n) && i + 1 < m->nt && m->t[i + 1].kind == T_LP) return *why = "a built-in function in capitals", BM_CASE;
	return *why = r == R_NONE ? "capitals in a word" : "capitals in a name", BM_CAPS;
}

/* ---- the one width model: columns in facts, the printer and the long-line lint ---- */

/* terminal columns of a code point: 0 for combining marks and zero-width characters, 2 for East Asian wide
   characters and emoji, else 1 */
static int cp_width(uint32_t c)
{
	if (c < 0x300) return 1;
	if ((c >= 0x300 && c <= 0x36F) || (c >= 0x200B && c <= 0x200F) || (c >= 0x20D0 && c <= 0x20FF) || (c >= 0xFE00 && c <= 0xFE0F)
	    || c == 0xFEFF || (c >= 0xE0100 && c <= 0xE01EF))
		return 0;
	if ((c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0x303E) || (c >= 0x3041 && c <= 0x33FF) || (c >= 0x3400 && c <= 0x4DBF)
	    || (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xA000 && c <= 0xA4CF) || (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0xF900 && c <= 0xFAFF)
	    || (c >= 0xFE30 && c <= 0xFE6F) || (c >= 0xFF00 && c <= 0xFF60) || (c >= 0xFFE0 && c <= 0xFFE6) || (c >= 0x1F300 && c <= 0x1F64F)
	    || (c >= 0x1F900 && c <= 0x1F9FF) || (c >= 0x20000 && c <= 0x3FFFD))
		return 2;
	return 1;
}

/* the column after the one character at s[0] (not a line feed), at most avail bytes; *len: its bytes.  A tab goes
   to the next multiple of tab, a CR takes no column, a byte that starts no valid UTF-8 sequence takes one */
uint32_t bm_col_step(const char *s, size_t avail, size_t *len, uint32_t col, unsigned tab)
{
	unsigned char c = (unsigned char)s[0];
	*len = 1;
	if (c == '\t') return col + tab - col % tab;
	if (c == '\r') return col;
	if (c < 0x80) return col + 1;
	if ((c & 0xC0) == 0x80) return col;   /* a stray continuation byte */
	size_t n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
	if (c >= 0xF8 || n > avail) return col + 1;
	uint32_t cp = c & (0xFF >> (n + 1));
	for (size_t i = 1; i < n; i++) {
		if (((unsigned char)s[i] & 0xC0) != 0x80) return col + 1;
		cp = cp << 6 | ((unsigned char)s[i] & 0x3F);
	}
	*len = n;
	return col + (uint32_t)cp_width(cp);
}

/* the column after s[0, n) written from column col (a line feed starts column 0) */
uint32_t bm_col_after(const char *s, size_t n, uint32_t col, unsigned tab)
{
	for (size_t i = 0; i < n; ) {
		if (s[i] == '\n') { col = 0; i++; continue; }
		size_t l;
		col = bm_col_step(s + i, n - i, &l, col, tab);
		i += l;
	}
	return col;
}
