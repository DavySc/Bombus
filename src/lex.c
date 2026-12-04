/* The T-SQL lexer: SQL Server's tokens, plus template parameters.
   A template parameter is [NAME] with NAME in [A-Z][A-Z0-9_]*; with the name
   characters glued to it ([TAB]_log, @[COL], [COL][COMMA], x_[TAB]_y) it is one
   T_PARAM token, since the template engine replaces the parameter before SQL
   Server reads the text. */
#include <string.h>
#include "bm.h"

static int namech(int c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '@'
	    || c == '#' || c == '$' || c >= 0x80;
}
static int digit(int c) { return c >= '0' && c <= '9'; }
static int hexdigit(int c) { return digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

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

/* one name piece at i (word, [name], "name", @var, #temp, $word, or a parameter): its end and kind */
static size_t piece(const char *s, size_t len, size_t i, int *kind, int *open)
{
	size_t p = param_at(s, len, i);
	if (p) { *kind = T_PARAM; return p; }
	unsigned char c = (unsigned char)s[i];
	if (c == '[') { *kind = T_QNAME; return quoted(s, len, i + 1, ']', open); }
	if (c == '"') { *kind = T_QNAME; return quoted(s, len, i + 1, '"', open); }
	size_t j = i + 1;
	if (c == '@') {
		if (j < len && param_at(s, len, j)) { *kind = T_PARAM; return param_at(s, len, j); }
		while (j < len && namech((unsigned char)s[j])) j++;
		*kind = T_VAR;
		return j;
	}
	while (j < len && namech((unsigned char)s[j])) j++;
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
static int starts_piece(const char *s, size_t len, size_t i)
{
	if (i >= len) return 0;
	unsigned char c = (unsigned char)s[i];
	return param_at(s, len, i) || c == '@' || c == '#' || c == '_' || c >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
	    || digit(c) || c == '$';
}

static int add(Bm *m, size_t s, size_t e, int kind)
{
	if (!GROW(m, m->t, m->nt, m->ct)) return 0;
	Tok *t = &m->t[m->nt++];
	t->s = (uint32_t)s, t->e = (uint32_t)e, t->kind = (uint8_t)kind, t->role = R_NONE;
	t->kw = kind == T_WORD ? (uint16_t)bm_word(m->src + s, e - s) : 0;
	return 1;
}

int bm_lex(Bm *m)
{
	const char *s = m->src;
	size_t len = m->len, i = len >= 3 && !memcmp(s, "\xEF\xBB\xBF", 3) ? 3 : 0;
	int nul = 0;   /* NUL bytes seen: one finding for them all */
	m->nt = 0;
	while (i < len) {
		unsigned char c = (unsigned char)s[i];
		size_t e = i + 1;
		int kind, open = 0;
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
		} else if (c == '\'' || ((c == 'N' || c == 'n') && e < len && s[e] == '\'')) {
			e = quoted(s, len, c == '\'' ? e : e + 1, '\'', &open);
			kind = T_STRING;
		} else if ((m->opts & BM_OPT_DIALECT) && string_prefix(s, len, i)) {   /* x'..', ux'..', gx'..' */
			e = quoted(s, len, i + string_prefix(s, len, i) + 1, '\'', &open);
			kind = T_STRING;
		} else if (digit(c) || (c == '.' && e < len && digit(s[e])) || (c == '$' && e < len && (digit(s[e]) || s[e] == '.'))) {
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
		} else if (starts_piece(s, len, i) || c == '[' || c == '"') {
			e = piece(s, len, i, &kind, &open);
			/* glue name pieces around a template parameter */
			int has = kind == T_PARAM;
			while (!open && starts_piece(s, len, e)) {
				int k2, o2 = 0;
				size_t e2 = piece(s, len, e, &k2, &o2);
				if (!(has || k2 == T_PARAM) || o2) break;
				e = e2, has = 1;
			}
			if (has) kind = T_PARAM;
			else if (kind == T_WORD && e - i == 2 && (c | 32) == 'g' && (s[i + 1] | 32) == 'o') {
				size_t g = go_end(s, len, i, e);
				if (g) kind = T_GO, e = g;
			}
		} else if (c == ',') kind = T_COMMA;
		else if (c == '(') kind = T_LP;
		else if (c == ')') kind = T_RP;
		else if (c == ';') kind = T_SEMI;
		else if (c == '.') kind = T_DOT;
		else if (strchr("+-*/%=<>!&|^~:{}", c) && c) {
			char d = e < len ? s[e] : 0;
			if ((c == '<' && (d == '>' || d == '=')) || (c == '>' && d == '=') || (c == '!' && (d == '=' || d == '<' || d == '>'))
			    || (strchr("+-*/%&|^", c) && d == '=') || (c == ':' && d == ':') || (c == '|' && d == '|')
			    || (c == '=' && d == '>' && (m->opts & BM_OPT_DIALECT)))   /* Db2, PostgreSQL: f(name => value) */
				e++;
			kind = T_OP;
		} else {
			/* a byte SQL Server does not read: a whole UTF-8 sequence */
			while (e < len && ((unsigned char)s[e] & 0xC0) == 0x80) e++;
			kind = T_ERR;
			if (!c && !nul++) bm_finding(m, i, BM_ENCODING, "NUL bytes: the text is not UTF-8 but probably UTF-16, so nothing is checked or formatted");
		}
		if (open) {
			bm_finding_fix(m, i, BM_UNCLOSED, "a string, bracketed name or block comment that is never closed", "close it: the rest of the text is inside it", -1, -1);
			kind = T_ERR;
		}
		if (!add(m, i, e, kind)) return -1;
		i = e;
	}
	return 0;
}
