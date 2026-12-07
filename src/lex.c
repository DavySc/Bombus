/* The T-SQL lexer: SQL Server's tokens, plus template parameters.
   A template parameter is [NAME] with NAME in [A-Z][A-Z0-9_]*; with the name
   characters glued to it ([TAB]_log, @[COL], [COL][COMMA], x_[TAB]_y) it is one
   T_PARAM token, since the template engine replaces the parameter before SQL
   Server reads the text.
   PostgreSQL (BM_OPT_PG) reads its own tokens: @ and # are operator characters,
   [ ] a subscript, an operator a run of operator characters, $1 a parameter,
   E'..' a string with backslash escapes, and a dollar quote ($$..$$, $tag$..$tag$)
   either a string or, after AS or DO, the body of a routine in SQL or PL/pgSQL:
   then its tags are T_DOLLAR tokens and its text is lexed as code, up to the
   first closing tag as PostgreSQL reads it. */
#include <string.h>
#include "bm.h"

static int namech(int c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '@'
	    || c == '#' || c == '$' || c >= 0x80;
}
static int at_line_start(const char *s, size_t i)
{
	while (i && (s[i - 1] == ' ' || s[i - 1] == '\t')) i--;
	return !i || s[i - 1] == '\n';
}
static int digit(int c) { return c >= '0' && c <= '9'; }
static int hexdigit(int c) { return digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static int letter(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c >= 0x80; }
/* PostgreSQL: a name character (a name may hold $, not start with it) */
static int pg_namech(int c) { return letter(c) || digit(c) || c == '$'; }
/* PostgreSQL: an operator character */
static int pg_opch(int c) { return c && strchr("+-*/<>=~!@#%^&|`?", c); }

/* a template parameter starts at i: its end, else 0 */
static size_t param_at(const char *s, size_t len, size_t i)
{
	if (i + 2 >= len || s[i] != '[' || !(s[i + 1] >= 'A' && s[i + 1] <= 'Z')) return 0;
	size_t j = i + 2;
	while (j < len && ((s[j] >= 'A' && s[j] <= 'Z') || digit(s[j]) || s[j] == '_')) j++;
	return j < len && s[j] == ']' ? j + 1 : 0;
}

/* the end of a quoted run closed by q (doubled q inside), or len when unclosed (*open set) */
static size_t quoted(const char *s, size_t len, size_t i, char q, int *open)
{
	for (; i < len; i++)
		if (s[i] == q) {
			if (i + 1 < len && s[i + 1] == q) { i++; continue; }
			return i + 1;
		}
	*open = 1;
	return len;
}
/* PostgreSQL E'..': the same, with a backslash escaping the next byte */
static size_t quoted_escapes(const char *s, size_t len, size_t i, int *open)
{
	for (; i < len; i++) {
		if (s[i] == '\\') { i++; continue; }
		if (s[i] == '\'') {
			if (i + 1 < len && s[i + 1] == '\'') { i++; continue; }
			return i + 1;
		}
	}
	*open = 1;
	return len;
}

/* GO [count] alone on its line (before a line break, the end or a -- comment): its end, else 0 */
static size_t go_end(const char *s, size_t len, size_t a, size_t e)
{
	for (size_t b = a; b && s[b - 1] != '\n'; b--)
		if (s[b - 1] != ' ' && s[b - 1] != '\t' && s[b - 1] != '\r') return 0;
	size_t i = e;
	while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
	size_t d = i;
	while (i < len && digit(s[i])) i++;
	size_t end = i > d ? i : e;
	while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
	if (i == len || s[i] == '\n' || s[i] == '\r' || (s[i] == '-' && i + 1 < len && s[i + 1] == '-')) return end;
	return 0;
}

/* one name piece at i (word, [name], "name", @var, #temp, $word, or a parameter;
   PostgreSQL: word, "name" or, in a template, a parameter): its end and kind.
   pg: 0 T-SQL, 1 PostgreSQL in a template, 2 PostgreSQL ([X] is a subscript) */
static size_t piece(const char *s, size_t len, size_t i, int *kind, int *open, int pg, int tm)
{
	size_t p = tm && pg != 2 ? param_at(s, len, i) : 0;
	if (p) { *kind = T_PARAM; return p; }
	unsigned char c = (unsigned char)s[i];
	if (c == '[' && !pg) { *kind = T_QNAME; return quoted(s, len, i + 1, ']', open); }
	if (c == '"') { *kind = T_QNAME; return quoted(s, len, i + 1, '"', open); }
	size_t j = i + 1;
	if (c == '@' && !pg) {
		if (tm && j < len && param_at(s, len, j)) { *kind = T_PARAM; return param_at(s, len, j); }
		while (j < len && namech((unsigned char)s[j])) j++;
		*kind = T_VAR;
		return j;
	}
	while (j < len && (pg ? pg_namech((unsigned char)s[j]) : namech((unsigned char)s[j]))) j++;
	*kind = T_WORD;
	return j;
}

/* Db2: the letters before the quote of a hex or graphic string (x'..', ux'..',
   gx'..', bx'..', g'..'), 0 if none */
static size_t string_prefix(const char *s, size_t len, size_t i)
{
	int c = s[i] | 32;
	if (i + 1 < len && s[i + 1] == '\'' && (c == 'x' || c == 'g')) return 1;
	if (i + 2 < len && s[i + 2] == '\'' && (s[i + 1] | 32) == 'x' && (c == 'u' || c == 'g' || c == 'b')) return 2;
	return 0;
}
/* PostgreSQL: the letters before the quote of E'..', B'..', X'..', N'..', U&'..', 0 if none */
static size_t pg_string_prefix(const char *s, size_t len, size_t i)
{
	int c = s[i] | 32;
	if (i + 1 < len && s[i + 1] == '\'' && (c == 'e' || c == 'b' || c == 'x' || c == 'n')) return 1;
	if (i + 2 < len && c == 'u' && s[i + 1] == '&' && s[i + 2] == '\'') return 2;
	return 0;
}
static int starts_piece(const char *s, size_t len, size_t i, int pg, int tm)
{
	if (i >= len) return 0;
	unsigned char c = (unsigned char)s[i];
	if (pg) return (pg == 1 && tm && param_at(s, len, i)) || pg_namech(c);
	return (tm && param_at(s, len, i)) || c == '@' || c == '#' || c == '_' || c >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
	    || digit(c) || c == '$';
}

/* PostgreSQL: the tag of a dollar quote at i ($$, $tag$): its end, else 0 */
static size_t dollar_tag(const char *s, size_t len, size_t i)
{
	size_t j = i + 1;
	if (j < len && letter((unsigned char)s[j])) while (j < len && (letter((unsigned char)s[j]) || digit(s[j]))) j++;
	return j < len && s[j] == '$' ? j + 1 : 0;
}
/* the first copy of tag (n bytes) in [from, len), SIZE_MAX if none */
static size_t find_tag(const char *s, size_t len, size_t from, const char *tag, size_t n)
{
	for (size_t j = from; j + n <= len; j++) if (s[j] == '$' && !memcmp(s + j, tag, n)) return j;
	return SIZE_MAX;
}
static int ci_eq(const char *s, size_t n, const char *w) { size_t k = strlen(w); if (n != k) return 0; for (size_t i = 0; i < n; i++) if ((s[i] >= 'A' && s[i] <= 'Z' ? s[i] + 32 : s[i]) != w[i]) return 0; return 1; }   /* letters only: '_' | 32 is not '_' */
/* a LANGUAGE's name (a word, 'name' or "name") is sql or plpgsql */
static int code_language(const char *s, size_t n)
{
	if (n >= 2 && (s[0] == '\'' || s[0] == '"')) s++, n -= 2;
	return ci_eq(s, n, "sql") || ci_eq(s, n, "plpgsql");
}
/* the language a statement names after a body ending at i: LANGUAGE x before the
   next ; (within 64 words and symbols); 1 sql or plpgsql, 0 another, -1 none */
static int language_after(const char *s, size_t len, size_t i)
{
	for (int items = 0; i < len && items < 64; items++) {
		while (i < len && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n' || s[i] == '\f' || s[i] == '\v')) i++;
		if (i >= len || s[i] == ';' || s[i] == '$') return -1;
		if (s[i] == '-' && i + 1 < len && s[i + 1] == '-') { while (i < len && s[i] != '\n') i++; continue; }
		if (s[i] == '/' && i + 1 < len && s[i + 1] == '*') {
			for (i += 2; i + 1 < len && !(s[i] == '*' && s[i + 1] == '/'); i++) ;
			i += 2;
			continue;
		}
		size_t a = i;
		if (s[i] == '\'' || s[i] == '"') { int open = 0; i = quoted(s, len, i + 1, s[i], &open); continue; }
		if (!letter((unsigned char)s[i])) { i++; continue; }
		while (i < len && pg_namech((unsigned char)s[i])) i++;
		if (!ci_eq(s + a, i - a, "language")) continue;
		while (i < len && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
		size_t b = i;
		if (i < len && (s[i] == '\'' || s[i] == '"')) { int open = 0; i = quoted(s, len, i + 1, s[i], &open); }
		else while (i < len && pg_namech((unsigned char)s[i])) i++;
		return code_language(s + b, i - b);
	}
	return -1;
}
/* the dollar quote at the end of the tokens so far is a body to read as code:
   after AS or DO (or DO LANGUAGE x), when the statement names no LANGUAGE but
   sql or plpgsql (before it, within 256 tokens, or after it: from close; none
   when close is SIZE_MAX) */
static int body_is_code(const Bm *m, const char *s, size_t len, size_t close)
{
	size_t t = m->nt, prev[3] = { SIZE_MAX, SIZE_MAX, SIZE_MAX };
	int np = 0;
	for (size_t u = t; u-- > 0 && np < 3; ) if (m->t[u].kind != T_LCOMMENT && m->t[u].kind != T_BCOMMENT) prev[np++] = u;
	if (prev[0] == SIZE_MAX || m->t[prev[0]].kind != T_WORD) return 0;
	int w = m->t[prev[0]].kw, do_lang = 0;
	if (w != K_as && w != K_do) {
		if (prev[2] == SIZE_MAX || m->t[prev[2]].kw != K_do || !ci_eq(s + m->t[prev[1]].s, m->t[prev[1]].e - m->t[prev[1]].s, "language")) return 0;
		do_lang = 1;
	}
	if (do_lang) return code_language(s + m->t[prev[0]].s, m->t[prev[0]].e - m->t[prev[0]].s);
	int depth = 0;   /* brackets: a parameter named language is no LANGUAGE clause */
	for (size_t u = t, n = 0; u-- > 0 && n < 256; n++) {
		int k = m->t[u].kind;
		if (k == T_SEMI || k == T_DOLLAR) break;
		if (k == T_RP) depth++;
		else if (k == T_LP && depth) depth--;
		else if (!depth && k == T_WORD && u + 1 < t && ci_eq(s + m->t[u].s, m->t[u].e - m->t[u].s, "language"))
			return code_language(s + m->t[u + 1].s, m->t[u + 1].e - m->t[u + 1].s);
	}
	return close == SIZE_MAX || language_after(s, len, close) != 0;
}

/* a template: the tokens so far end where a body another template opened may
   end: at the start, after a `;`, after end [label] */
static int closer_position(const Bm *m)
{
	size_t prev[2] = { SIZE_MAX, SIZE_MAX };
	int np = 0;
	for (size_t u = m->nt; u-- > 0 && np < 2; ) if (m->t[u].kind != T_LCOMMENT && m->t[u].kind != T_BCOMMENT) prev[np++] = u;
	if (prev[0] == SIZE_MAX || m->t[prev[0]].kind == T_SEMI) return 1;
	if (m->t[prev[0]].kind != T_WORD) return 0;
	return m->t[prev[0]].kw == K_end || (prev[1] != SIZE_MAX && m->t[prev[1]].kind == T_WORD && m->t[prev[1]].kw == K_end);
}

static int add(Bm *m, size_t s, size_t e, int kind)
{
	if (!GROW(m, m->t, m->nt, m->ct)) return 0;
	Tok *t = &m->t[m->nt++];
	t->s = (uint32_t)s, t->e = (uint32_t)e, t->kind = (uint8_t)kind, t->role = R_NONE;
	t->kw = kind == T_WORD ? (uint16_t)bm_word(m->src + s, e - s) : 0;
	return 1;
}

/* the tokens of [i, len): 0, -1 out of memory; inside a dollar-quoted body (len
   its closing tag) 1 when a string, name or comment would run past it */
static int lex(Bm *m, size_t i, size_t len, int *nul)
{
	const char *s = m->src;
	int pg = (m->opts & BM_OPT_DIALECT) == BM_OPT_PG, inner = len < m->len;
	int tmpl_on = (m->opts & BM_OPT_TEMPLATE) != 0;
	int pieces = pg ? (tmpl_on ? 1 : 2) : 0;   /* piece()'s mode */
	while (i < len) {
		unsigned char c = (unsigned char)s[i];
		size_t e = i + 1;
		int kind, open = 0, opening = 0;   /* opening: a T_DOLLAR that opens a body */
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v') { i++; continue; }
		if (c == '-' && e < len && s[e] == '-') {
			while (e < len && s[e] != '\n' && s[e] != '\r') e++;
			kind = T_LCOMMENT;
		} else if (c == '/' && e < len && s[e] == '*') {
			int depth = 1;
			for (e = i + 2; e < len && depth; e++) {
				if (s[e] == '/' && e + 1 < len && s[e + 1] == '*') depth++, e++;
				else if (s[e] == '*' && e + 1 < len && s[e + 1] == '/') depth--, e++;
			}
			if (depth) open = 1;
			kind = T_BCOMMENT;
		} else if (pg && c == '$' && e < len && digit(s[e])) {   /* $1 */
			while (e < len && digit(s[e])) e++;
			kind = T_VAR;
		} else if (pg && c == '$' && dollar_tag(s, len, i)) {
			size_t t = dollar_tag(s, len, i), n = t - i, close = find_tag(s, len, t, s + i, n);
			int tmpl = !inner && (m->opts & BM_OPT_TEMPLATE);
			if (tmpl && closer_position(m)) e = t, kind = T_DOLLAR;   /* the end of a body another template opened */
			else if (tmpl && close == SIZE_MAX && body_is_code(m, s, m->len, SIZE_MAX)) e = t, kind = T_DOLLAR, opening = 1;   /* a body that closes in another template */
			else if (close == SIZE_MAX) e = len, open = 1, kind = T_STRING;
			else if (body_is_code(m, s, m->len, close + n)) {
				size_t saved = m->nt;
				if (!add(m, i, t, T_DOLLAR)) return -1;
				m->t[m->nt - 1].kw = 1;   /* an opening tag */
				int r = lex(m, t, close, nul);
				if (r < 0) return r;
				if (r) m->nt = saved, e = close + n, kind = T_STRING;   /* a string after all */
				else i = close, e = close + n, kind = T_DOLLAR;   /* the closing tag */
			} else e = close + n, kind = T_STRING;
		} else if (pg && pg_string_prefix(s, len, i)) {   /* PostgreSQL: E'..', B'..', X'..', N'..', U&'..' */
			size_t p = pg_string_prefix(s, len, i);
			e = (c | 32) == 'e' ? quoted_escapes(s, len, i + p + 1, &open) : quoted(s, len, i + p + 1, '\'', &open);
			kind = T_STRING;
		} else if (pg && (c | 32) == 'u' && e + 1 < len && s[e] == '&' && s[e + 1] == '"') {   /* U&"name" */
			e = quoted(s, len, e + 2, '"', &open);
			kind = T_QNAME;
		} else if (c == '\'' || ((c == 'N' || c == 'n') && e < len && s[e] == '\'')) {
			e = quoted(s, len, c == '\'' ? e : e + 1, '\'', &open);
			kind = T_STRING;
		} else if ((m->opts & BM_OPT_DIALECT) == BM_OPT_DB2 && string_prefix(s, len, i)) {   /* Db2: x'..', ux'..', gx'..' */
			e = quoted(s, len, i + string_prefix(s, len, i) + 1, '\'', &open);
			kind = T_STRING;
		} else if (pg && (digit(c) || (c == '.' && e < len && digit(s[e])))) {
			/* PostgreSQL: 1..10 is 1, .., 10; 0x1F, 0o17, 0b101; 1_000 */
			if (c == '0' && e < len && strchr("xXoObB", s[e]) && s[e]) {
				for (e++; e < len && (hexdigit(s[e]) || s[e] == '_'); e++) ;
			} else {
				while (e < len && (digit(s[e]) || (s[e] == '_' && e + 1 < len && digit(s[e + 1]))
				                   || (s[e] == '.' && !(e + 1 < len && s[e + 1] == '.')))) e++;
				if (e < len && (s[e] == 'e' || s[e] == 'E') && e + 1 < len
				    && (digit(s[e + 1]) || ((s[e + 1] == '+' || s[e + 1] == '-') && e + 2 < len && digit(s[e + 2]))))
					for (e += 2; e < len && digit(s[e]); e++) ;
			}
			kind = T_NUMBER;
		} else if (!pg && (digit(c) || (c == '.' && e < len && digit(s[e])) || (c == '$' && e < len && (digit(s[e]) || s[e] == '.')))) {
			if (c == '0' && e < len && (s[e] == 'x' || s[e] == 'X')) {
				/* a backslash before a line break continues a binary constant */
				for (e++; e < len; e++) {
					if (hexdigit(s[e])) continue;
					if (s[e] == '\\' && e + 1 < len && (s[e + 1] == '\n' || s[e + 1] == '\r')) {
						e += s[e + 1] == '\r' && e + 2 < len && s[e + 2] == '\n' ? 2 : 1;
						continue;
					}
					break;
				}
			} else {
				while (e < len && (digit(s[e]) || s[e] == '.')) e++;
				if (e < len && (s[e] == 'e' || s[e] == 'E') && e + 1 < len
				    && (digit(s[e + 1]) || ((s[e + 1] == '+' || s[e + 1] == '-') && e + 2 < len && digit(s[e + 2]))))
					for (e += 2; e < len && digit(s[e]); e++) ;
			}
			kind = T_NUMBER;
		} else if (pg ? ((pieces == 1 && tmpl_on && param_at(s, len, i)) || letter(c) || c == '"') : (starts_piece(s, len, i, 0, tmpl_on) || c == '[' || c == '"')) {
			e = piece(s, len, i, &kind, &open, pieces, tmpl_on);
			/* glue name pieces around a template parameter */
			int has = kind == T_PARAM;
			while (!open && starts_piece(s, len, e, pieces, tmpl_on)) {
				int k2, o2 = 0;
				size_t e2 = piece(s, len, e, &k2, &o2, pieces, tmpl_on);
				if (!(has || k2 == T_PARAM) || o2) break;
				e = e2, has = 1;
			}
			if (has) kind = T_PARAM;
			else if (!pg && kind == T_WORD && e - i == 2 && (c | 32) == 'g' && (s[i + 1] | 32) == 'o') {
				size_t g = go_end(s, len, i, e);
				if (g) kind = T_GO, e = g;
			}
		} else if (c == ',') kind = T_COMMA;
		else if (c == '(') kind = T_LP;
		else if (c == ')') kind = T_RP;
		else if (c == ';') kind = T_SEMI;
		else if (pg && c == '.' && e < len && s[e] == '.') e++, kind = T_OP;   /* 1..10 */
		else if (c == '.') kind = T_DOT;
		else if (pg && c == '[') kind = T_LB;
		else if (pg && c == ']') kind = T_RB;
		else if (pg && c == ':') {   /* ::, :=, : */
			if (e < len && (s[e] == ':' || s[e] == '=')) e++;
			kind = T_OP;
		} else if (pg && pg_opch(c)) {
			/* a run of operator characters, up to a comment; a + or - ends it only
			   when it holds one of ~ ! @ # % ^ & | ` ? (so =-1 is = -1) */
			while (e < len && pg_opch(s[e]) && !(e + 1 < len && ((s[e] == '-' && s[e + 1] == '-') || (s[e] == '/' && s[e + 1] == '*')))) e++;
			int special = 0;
			for (size_t j = i; j < e; j++) if (strchr("~!@#%^&|`?", s[j])) special = 1;
			while (!special && e - i > 1 && (s[e - 1] == '+' || s[e - 1] == '-')) e--;
			kind = T_OP;
		} else if (!pg && strchr("+-*/%=<>!&|^~:{}", c) && c) {
			char d = e < len ? s[e] : 0;
			if ((c == '<' && (d == '>' || d == '=')) || (c == '>' && d == '=') || (c == '!' && (d == '=' || d == '<' || d == '>'))
			    || (strchr("+-*/%&|^", c) && d == '=') || (c == ':' && d == ':') || (c == '|' && d == '|')
			    || (c == '=' && d == '>' && (m->opts & BM_OPT_DIALECT)))   /* Db2: f(name => value) */
				e++;
			kind = T_OP;
		} else if (pg && c == '\\' && at_line_start(s, i)) {
			/* psql's meta-command: a word that runs to the end of the line, kept as written */
			while (e < len && s[e] != '\n' && s[e] != '\r') e++;
			while (e > i + 1 && (s[e - 1] == ' ' || s[e - 1] == '\t')) e--;
			kind = T_WORD;
		} else {
			/* a byte SQL Server does not read: a whole UTF-8 sequence */
			while (e < len && ((unsigned char)s[e] & 0xC0) == 0x80) e++;
			kind = T_ERR;
			if (!c && !(*nul)++) bm_finding(m, i, BM_ENCODING, "NUL bytes: the text is not UTF-8 but probably UTF-16, so nothing is checked or formatted");
		}
		if (open) {
			if (inner) return 1;
			bm_finding_fix(m, i, BM_UNCLOSED, "a string, bracketed name or block comment that is never closed", "close it: the rest of the text is inside it", -1, -1);
			kind = T_ERR;
		}
		if (!add(m, i, e, kind)) return -1;
		if (kind == T_DOLLAR) m->t[m->nt - 1].kw = opening ? 1 : 2;   /* an opening tag (a template's), a closing one */
		i = e;
	}
	return 0;
}

int bm_lex(Bm *m)
{
	size_t i = m->len >= 3 && !memcmp(m->src, "\xEF\xBB\xBF", 3) ? 3 : 0;
	int nul = 0;   /* NUL bytes seen: one finding for them all */
	m->nt = 0;
	return lex(m, i, m->len, &nul);
}
