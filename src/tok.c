/* The token rules shared by the checker and the printer: the gap between two
   tokens on a line, and which capitals the style lowercases (spec/RULES.md S
   and K). */
#include <string.h>
#include "bm.h"

static int is_comment_kind(int k) { return k == T_LCOMMENT || k == T_BCOMMENT; }
static int has_upper(const char *s, size_t n) { for (size_t i = 0; i < n; i++) if (s[i] >= 'A' && s[i] <= 'Z') return 1; return 0; }
static int has_lower(const char *s, size_t n) { for (size_t i = 0; i < n; i++) if (s[i] >= 'a' && s[i] <= 'z') return 1; return 0; }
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
	if (ka == T_COMMA && brk[a] && m->st.lead) return m->st.comma_w - 1;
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

/* a word of a SET option statement in a generic region is a keyword, except a name (the table of SET
   IDENTITY_INSERT, a dotted name) and a value after `=`; elsewhere in a generic statement (DDL) a word may be a name */
static int set_option_word(const Bm *m, const Facts *f, size_t i, const char *s, size_t n, int after_dot, int before_dot)
{
	if (!(f->tf[i] & TF_SET_OPTION) || (f->tf[i] & TF_IDENT_NEXT) || after_dot || before_dot) return 0;
	if (i && is_op(m, i - 1, "=")) return 0;
	/* a name as typed (set schema MyLib, a collation name): any MixedCase word the style does not know; in Db2 and
	   PostgreSQL also an unknown word after `schema`, `path`, `to` or a comma (SET PATH = a, QSYS2). The option words
	   (ISOLATION LEVEL SERIALIZABLE, SESSION CHARACTERISTICS) are recased whole. */
	int ctx = 0;
	if ((m->opts & BM_OPT_DIALECT) && i) {
		const Tok *pt = &m->t[i - 1];
		const char *ps = m->src + pt->s;
		size_t pn = pt->e - pt->s;
		ctx = pt->kind == T_COMMA || (pt->kind == T_WORD && (ieq(ps, pn, "schema") || ieq(ps, pn, "path") || ieq(ps, pn, "to")));
	}
	if (!ctx && !(has_upper(s, n) && has_lower(s, n))) return 1;
	return bm_known_in(bm_word(s, n), m->opts & BM_OPT_DIALECT) || bm_builtin_function(s, n) || bm_builtin_type_in(s, n, m->opts & BM_OPT_DIALECT);
}

int bm_frame_word(const Bm *m, size_t i)
{
	const Tok *t = &m->t[i];
	if (t->kind != T_WORD || t->role != R_NONE) return 0;
	int num = i && m->t[i - 1].kind == T_NUMBER;
	if (is_word(m, i, "rows") || is_word(m, i, "range") || is_word(m, i, "groups")) return (is_word(m, i + 1, "between") && (is_word(m, i + 2, "unbounded") || (is_word(m, i + 2, "current") && is_word(m, i + 3, "row")) || is_word(m, i + 3, "preceding") || is_word(m, i + 3, "following"))) || is_word(m, i + 1, "unbounded") || (is_word(m, i + 1, "current") && is_word(m, i + 2, "row"));
	if (is_word(m, i, "unbounded")) return is_word(m, i + 1, "preceding") || is_word(m, i + 1, "following");
	if (is_word(m, i, "preceding") || is_word(m, i, "following")) return num || (i && is_word(m, i - 1, "unbounded"));
	return i && is_word(m, i, "row") && is_word(m, i - 1, "current");
}

/* the class of word token i, whose case the style decides (WC_*), or WC_NONE: a name, whose case is the author's;
   *why: what it is.  Told from the token's role and place, not from the case it is in (but for the MixedCase word
   above). */
static int word_class(const Bm *m, const Facts *f, size_t i, const char **why)
{
	const Tok *t = &m->t[i];
	const char *s = m->src + t->s;
	size_t n = tlen(m, i);
	*why = NULL;
	if (t->kind == T_VAR) return n > 1 && s[1] == '@' ? *why = "a @@ function", WC_FUNCTION : WC_NONE;
	if (t->kind != T_WORD) return WC_NONE;
	int r = t->role, call = i + 1 < m->nt && m->t[i + 1].kind == T_LP;
	/* left, coalesce, convert: reserved, but functions where they are called; told apart only when the cases differ */
	if (call && m->st.casing[WC_KEYWORD] != m->st.casing[WC_FUNCTION] && (t->kw == K_coalesce || t->kw == K_nullif || t->kw == K_left || t->kw == K_right || t->kw == K_convert) && bm_builtin_function(s, n)) return *why = "a built-in function", WC_FUNCTION;
	if (r == R_KEYWORD || (r == R_NONE && bm_reserved_in(t->kw, m->opts & BM_OPT_DIALECT))) return *why = "a keyword", WC_KEYWORD;
	if (m->st.casing[WC_KEYWORD] == BMS_UPPER && f->mode[i] == MODE_CHECK && bm_frame_word(m, i)) return *why = "a keyword", WC_KEYWORD;   /* half in capitals else */
	if (m->st.casing[WC_KEYWORD] == BMS_UPPER && t->kw == K_key && i && (tkw(m, i - 1) == K_primary || tkw(m, i - 1) == K_foreign)) return *why = "a keyword", WC_KEYWORD;   /* PRIMARY key else, in PostgreSQL */
	int after_dot = i && m->t[i - 1].kind == T_DOT, before_dot = i + 1 < m->nt && m->t[i + 1].kind == T_DOT;
	if (f->mode[i] == MODE_GENERIC) return set_option_word(m, f, i, s, n, after_dot, before_dot) ? *why = "a SET option", WC_KEYWORD : WC_NONE;
	if (i && tkw(m, i - 1) == K_collate) return WC_NONE;   /* a collation name keeps its case */
	if (r == R_FUNCTION && !after_dot && bm_builtin_function(s, n)) return *why = "a built-in function", WC_FUNCTION;
	if (r == R_TYPE && !after_dot && !before_dot && bm_builtin_type_in(s, n, m->opts & BM_OPT_DIALECT)) return *why = "a built-in type", WC_TYPE;
	if (r == R_NONE && call && bm_builtin_function(s, n)) return *why = "a built-in function", WC_FUNCTION;
	return WC_NONE;
}

/* T-SQL: the word is the name of an object, though it is also a built-in function's: after a dot, after references or
   index, or a table with a hint of the old form behind it (from log (nolock)) */
static int names_object(const Bm *m, size_t i)
{
	static const char *const hints[] = { "nolock", "readuncommitted", "readcommitted", "readcommittedlock", "repeatableread", "serializable", "holdlock", "updlock", "xlock", "rowlock", "paglock", "tablock", "tablockx", "nowait", "readpast", "noexpand", "snapshot", "index" };
	if (i && (m->t[i - 1].kind == T_DOT || tkw(m, i - 1) == K_references || tkw(m, i - 1) == K_index)) return 1;
	if (i + 2 < m->nt && m->t[i + 1].kind == T_LP) for (size_t k = 0; k < sizeof hints / sizeof *hints; k++) if (is_word(m, i + 2, hints[k])) return 1;
	return 0;
}

/* Capitals are safe for the word: a word the parser read as a keyword only by its place may be a name in lower case,
   and a case-sensitive SQL Server database tells those apart.  So in T-SQL only words the style knows are written in
   capitals; Db2 and PostgreSQL fold the case of a plain name themselves. */
static int may_upper(const Bm *m, const Facts *f, size_t i, const char *s, size_t n, int cls)
{
	if (m->t[i].kind == T_VAR) return bm_builtin_variable(s, n);
	if (cls == WC_FUNCTION && !(m->opts & BM_OPT_DIALECT) && names_object(m, i)) return 0;
	if (cls != WC_KEYWORD || (m->opts & BM_OPT_DIALECT) || (f->mode[i] == MODE_GENERIC && (f->tf[i] & TF_SET_OPTION))) return 1;
	return bm_known_in(m->t[i].kw, m->opts & BM_OPT_DIALECT) || bm_context_word(s, n);
}

int bm_case_target(const Bm *m, const Facts *f, size_t i)
{
	const char *why;
	int c = word_class(m, f, i, &why);
	return c == WC_NONE ? BMS_AS_WRITTEN : m->st.casing[c];
}

int bm_case_rule(const Bm *m, const Facts *f, size_t i, const char **why)
{
	const Tok *t = &m->t[i];
	int md = f->mode[i];
	if (md == MODE_SKIP || (t->kind != T_VAR && t->kind != T_QNAME && t->kind != T_WORD)) return 0;
	const char *s = m->src + t->s;
	size_t n = tlen(m, i);
	int up = has_upper(s, n), all_lower = m->st.casing[WC_KEYWORD] == BMS_LOWER && m->st.casing[WC_FUNCTION] == BMS_LOWER && m->st.casing[WC_TYPE] == BMS_LOWER;
	if (!up && all_lower) return 0;   /* the common case, without a table lookup */
	const char *what;
	int c = word_class(m, f, i, &what);
	if (c != WC_NONE) {
		static const char *const in_capitals[] = { "a keyword in capitals", "a built-in function in capitals", "a built-in type in capitals" };
		static const char *const in_lower[] = { "a keyword not in capitals", "a built-in function not in capitals", "a built-in type not in capitals" };
		switch (m->st.casing[c]) {
		case BMS_LOWER:
			if (!up) return 0;
			*why = what[2] == '@' ? "a @@ function in capitals" : what[2] == 'S' ? "a SET option in capitals" : in_capitals[c];
			return BM_CASE;
		case BMS_UPPER:
			if (!has_lower(s, n) || !may_upper(m, f, i, s, n, c)) return 0;
			*why = in_lower[c];
			return BM_CASE;
		}
		return 0;
	}
	if (!up || md != MODE_CHECK) return 0;
	if (t->kind == T_VAR) return *why = "capitals in a variable name", BM_CAPS;
	if (t->kind == T_QNAME) return *why = "capitals in a bracketed name", BM_CAPS;
	if (i && tkw(m, i - 1) == K_collate) return 0;
	if (t->role == R_NONE && m->st.casing[WC_KEYWORD] != BMS_LOWER && !has_lower(s, n)) return 0;   /* a hint's or an option's word (nolock), in capitals like the keywords */
	return *why = t->role == R_NONE ? "capitals in a word" : "capitals in a name", BM_CAPS;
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

int32_t bm_indent(const Style *st, int32_t col, int32_t *tabs)
{
	*tabs = st->tabs && col > 0 ? col / st->tabw : 0;
	return col - *tabs * st->tabw;
}
int bm_indent_ok(const Style *st, const char *s, size_t n)
{
	size_t t = 0, sp = 0;
	if (st->tabs) while (t < n && s[t] == '\t') t++;
	while (t + sp < n && s[t + sp] == ' ') sp++;
	return t + sp == n && (!st->tabs || sp < st->tabw);
}
int bm_needs_final_eol(const Bm *m, const Facts *f)
{
	/* not after a region kept as written, and not after a string or comment that is never closed: the line break would be in it */
	if (!m->st.final_newline || !m->nt || bm_kept_gap(m, f, m->nt) || m->t[m->nt - 1].kind == T_ERR) return 0;
	char last = m->src[m->t[m->nt - 1].e - 1];
	if (last == '\\' || last == '\r') return 0;   /* a binary constant that a line break would continue */
	for (size_t j = m->t[m->nt - 1].e; j < m->len; j++) if (m->src[j] == '\n') return 0;
	return 1;
}
