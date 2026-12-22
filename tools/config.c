/* The configuration of the command (config.h).

   A setting is a slot (an option of the library by its index, or dialect, template, tab-width), a value as text
   and the place it comes from.  Files are parsed into settings once per run; for a text the settings that apply
   are laid over each other, weakest first, and the slots that are set are handed to the library, which checks
   them.  Nothing in a file is ever a command, an expression or a path that is written to; the only path that is
   opened is extends.  Messages never repeat what a file holds: it may be the wrong file. */
#ifndef _WIN32
#define _XOPEN_SOURCE 700   /* realpath */
#endif
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#endif
#include "config.h"

enum { FILE_MAX = 64 * 1024, EXTENDS_MAX = 8, GLOB_MAX = 1000, KEY_MAX = 64, MAXSLOTS = 128 };

typedef struct File File;
typedef struct Setting {
	struct Setting *next;
	const char *file, *flag;    /* the file's name as shown, or the flag */
	size_t line, col;
	int slot, layer;
	char value[16];
} Setting;

typedef struct Glob { struct Glob *next; char *pattern; } Glob;
/* the keys of a file outside [[overrides]], or of one override */
typedef struct Scope {
	struct Scope *next;
	Glob *files;
	Setting *first, **end;
	size_t at;                             /* the offset of its [[overrides]] */
	size_t seen[MAXSLOTS + 3];             /* the line that sets a slot */
	unsigned char table[MAXSLOTS + 3];     /* by the first option of a table: how the file opened it */
} Scope;
enum { BY_HEADER = 1, BY_DOTTED };

struct File {
	File *next;
	char *path, *dir, *shown;   /* absolute, its directory, the name in messages */
	char *text;
	size_t n;
	Scope top, *overrides, **last;
	File *base;                 /* extends */
	char *extends;
	size_t extends_at, line_version, line_root, line_extends, line_editorconfig;
	int depth, root, editorconfig;   /* editorconfig: -1 not said */
	int state;                  /* LOADING, LOADED, BAD */
	int checked;                /* cfg_check looked at its overrides */
	Cfg *c;                     /* the one that read it: where its mistakes are told */
};
enum { LOADING, LOADED, BAD };

/* an .editorconfig, kept as text; root: its own root = true */
typedef struct Ec { struct Ec *next; char *path, *dir, *shown, *text; size_t n; int root; } Ec;

typedef struct Block { struct Block *next; } Block;
struct Cfg {
	Block *mem;
	char *cwd, *root, *given;    /* absolute directories without a final slash ("" is /), NULL: none; --config */
	const char *given_shown;
	int no_config, editorconfig;
	Setting *defaults, **defaults_end, *flags, **flags_end;
	File *files;
	Ec *ecs;
	/* the last cfg_resolve */
	const Setting *v[MAXSLOTS + 3];
	File *used;
	Ec *used_ec[64];
	size_t nused_ec;
	int unit_tab;                /* a tab is as wide as the indent */
	char *said;                  /* cfg_errors's buffer, NULL: stderr */
	size_t nsaid;
};

/* ---- small things ---- */

static void oom(void) { fputs("bombus: out of memory\n", stderr); exit(2); }
/* a mistake: on stderr, or in the buffer cfg_errors gave (the last one) */
static void say(Cfg *c, const char *format, ...)
{
	va_list a;
	va_start(a, format);
	if (c->said) vsnprintf(c->said, c->nsaid, format, a);
	else vfprintf(stderr, format, a);
	va_end(a);
}
/* memory that lives as long as c */
static void *keep(Cfg *c, size_t n)
{
	Block *b = calloc(1, sizeof(Block) + sizeof(size_t) + n);
	if (!b) oom();
	b->next = c->mem, c->mem = b;
	return (char *)b + sizeof(Block) + sizeof(size_t);
}
static char *keep_text(Cfg *c, const char *s, size_t n)
{
	char *t = keep(c, n + 1);
	if (n) memcpy(t, s, n);
	return t;
}
static char *join(Cfg *c, const char *a, const char *b, const char *d)
{
	size_t x = strlen(a), y = strlen(b), z = strlen(d);
	char *t = keep(c, x + y + z + 1);
	memcpy(t, a, x), memcpy(t + x, b, y), memcpy(t + x + y, d, z);
	return t;
}

void json_string(FILE *o, const char *s)
{
	fputc('"', o);
	for (; *s; s++) {
		unsigned char c = (unsigned char)*s;
		if (c == '"' || c == '\\') fprintf(o, "\\%c", c);
		else if (c == '\n') fputs("\\n", o);
		else if (c == '\t') fputs("\\t", o);
		else if (c == '\r') fputs("\\r", o);
		else if (c < 0x20) fprintf(o, "\\u%04x", c);
		else fputc(c, o);
	}
	fputc('"', o);
}
/* a file name in a comment: a line break in it must not end the comment */
static void comment_text(const char *s) { for (; *s; s++) putchar((unsigned char)*s < 0x20 || *s == 0x7f ? '?' : *s); }

const char *cfg_severity_name(int s)
{
	static const char *const names[] = { "off", "info", "warning", "error" };
	return s >= BMS_OFF && s <= BMS_ERROR ? names[s - 1] : "error";
}

/* ---- files ----
   A path is UTF-8 in the whole command, as in bombus.toml.  Windows' char functions read one in the code page of the
   machine, which has no place for most names: there the wide ones are called. */

#ifdef _WIN32
wchar_t *path_wide(const char *path)
{
	int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
	wchar_t *w = n > 0 ? malloc((size_t)n * sizeof *w) : NULL;
	if (!w) { errno = n > 0 ? ENOMEM : ENOENT; return NULL; }
	MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, w, n);
	return w;
}
#endif
FILE *path_open(const char *path)
{
#ifdef _WIN32
	wchar_t *w = path_wide(path);
	FILE *f = w ? _wfopen(w, L"rb") : NULL;
	int e = errno;
	free(w);
	errno = e;
	return f;
#else
	return fopen(path, "rb");
#endif
}
/* the S_IFMT bits of what is at path, 0: nothing */
static int path_kind(const char *path)
{
#ifdef _WIN32
	struct _stat64 st;
	wchar_t *w = path_wide(path);
	int r = w ? _wstat64(w, &st) : -1;
	free(w);
#else
	struct stat st;
	int r = stat(path, &st);
#endif
	return r ? 0 : (int)(st.st_mode & S_IFMT);
}

/* ---- slots ---- */

enum { S_DIALECT, S_TEMPLATE, S_TAB_WIDTH, S_EXTRA };   /* after the library's options */
static const struct { const char *key, *values, *preset, *doc; } extra[S_EXTRA] = {
	{ "dialect", "tsql, db2, pg", "tsql", "the SQL dialect: T-SQL, Db2 for i SQL PL or PostgreSQL" },
	{ "template", "true, false", "false", "the text is a code-generator template ([PARAM] placeholders)" },
	{ "tab-width", "a whole number from 1 to 16", "4", "the columns a tab advances to the next multiple of (with indent.style = \"tab\" it is indent.width)" },
};
static const struct { const char *key, *doc; } file_keys[] = {
	{ "version", "the version of the file's format: 1" },
	{ "root", "true: nothing above this directory is looked at" },
	{ "extends", "another file, relative to this one, whose options hold where this one says nothing" },
	{ "editorconfig", "true: also read the basics of .editorconfig, under this file" },
	{ "files", "in [[overrides]]: the patterns of the files it is for (* ? **; without a slash: the name in any directory)" },
};
enum { NFILE_KEYS = sizeof file_keys / sizeof *file_keys };

static int nopts(void)
{
	size_t n = bm_option_count();
	return n < MAXSLOTS ? (int)n : MAXSLOTS;
}
static int slot_of(const char *key)
{
	BmOptionInfo o;
	int n = nopts();
	for (int i = 0; i < n; i++) if (!bm_option_info((size_t)i, &o) && !strcmp(o.key, key)) return i;
	for (int i = 0; i < S_EXTRA; i++) if (!strcmp(extra[i].key, key)) return n + i;
	return -1;
}
static const char *slot_key(int slot)
{
	BmOptionInfo o;
	if (slot >= nopts()) return extra[slot - nopts()].key;
	bm_option_info((size_t)slot, &o);
	return o.key;
}
/* the first option of the table named t (n bytes), or -1: no such table */
static int table_of(const char *t, size_t n)
{
	BmOptionInfo o;
	for (int i = 0; i < nopts(); i++) if (!bm_option_info((size_t)i, &o) && !strncmp(o.key, t, n) && o.key[n] == '.') return i;
	return -1;
}
static int whole(const char *s, int lo, int hi, int *v)
{
	int x = 0;
	size_t n = strlen(s);
	if (!n || n > 5 || (n > 1 && *s == '0')) return 0;
	for (; *s; s++) { if (*s < '0' || *s > '9') return 0; x = x * 10 + (*s - '0'); }
	if (v) *v = x;
	return x >= lo && x <= hi;
}
static int dialect_of(const char *v) { return !strcmp(v, "tsql") ? BM_TSQL : !strcmp(v, "db2") ? BM_DB2 : !strcmp(v, "pg") ? BM_PG : -1; }
static int slot_takes(int slot, const char *v)
{
	int n = nopts();
	if (slot < n) {
		BmStyle s = BM_STYLE_INIT;
		return bm_style_set(&s, slot_key(slot), v, NULL) == BM_OK;
	}
	if (slot == n + S_DIALECT) return dialect_of(v) >= 0;
	if (slot == n + S_TEMPLATE) return !strcmp(v, "true") || !strcmp(v, "false");
	return whole(v, 1, 16, NULL);
}
/* "lower, upper, keep" or "a whole number from 1 to 8" */
static const char *slot_values(int slot, char *b, size_t n)
{
	BmOptionInfo o;
	if (slot >= nopts()) return extra[slot - nopts()].values;
	bm_option_info((size_t)slot, &o);
	if (o.kind == BM_KIND_INT) { snprintf(b, n, "a whole number from %d to %d", o.min, o.max); return b; }
	size_t k = 0;
	b[0] = 0;
	for (int i = 0; o.values[i] && k < n; i++) k += (size_t)snprintf(b + k, n - k, "%s%s", i ? ", " : "", o.values[i]);
	return b;
}

/* the letters to change, add or leave out to get from a to b (both short) */
static size_t distance(const char *a, const char *b)
{
	size_t row[KEY_MAX + 1], m = strlen(b);
	if (strlen(a) >= KEY_MAX || m >= KEY_MAX) return SIZE_MAX;
	for (size_t j = 0; j <= m; j++) row[j] = j;
	for (size_t i = 1; a[i - 1]; i++) {
		size_t diag = row[0];
		row[0] = i;
		for (size_t j = 1; j <= m; j++) {
			size_t x = diag + (a[i - 1] != b[j - 1]);
			diag = row[j];
			if (row[j] + 1 < x) x = row[j] + 1;
			if (row[j - 1] + 1 < x) x = row[j - 1] + 1;
			row[j] = x;
		}
	}
	return row[m];
}
/* the name nearest to a mistyped key, or NULL; rules: rule names too */
static const char *nearest(const char *key, int file, int rules)
{
	size_t best = 3, len = strlen(key), d;   /* two letters off at most */
	const char *name = NULL, *k;
	if (len < 4) best = len < 3 ? 1 : 2;
	for (int i = 0; i < nopts() + S_EXTRA; i++) if ((d = distance(key, k = slot_key(i))) < best) best = d, name = k;
	for (int i = 0; file && i < NFILE_KEYS; i++) if ((d = distance(key, k = file_keys[i].key)) < best) best = d, name = k;
	for (int i = 1; rules && i < BM_RULE_COUNT; i++) if ((d = distance(key, k = bm_rule_name(i))) < best) best = d, name = k;
	return name;
}

/* ---- paths ----
   Inside this file a path is absolute, its directory with every link resolved, with forward slashes; a
   directory has no slash at its end, so the root of the file system is "" (or "C:"). */

static void slashes(char *s)
{
#ifdef _WIN32
	for (; *s; s++) if (*s == '\\') *s = '/';
#else
	(void)s;
#endif
}
/* an existing path with its links resolved, or NULL */
static char *resolved(Cfg *c, const char *path)
{
#ifdef _WIN32
	wchar_t *w = path_wide(path);
	HANDLE h = !w ? INVALID_HANDLE_VALUE : CreateFileW(w, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
	free(w);
	if (h == INVALID_HANDLE_VALUE) return NULL;
	wchar_t *f = keep(c, 32768 * sizeof *f);
	DWORD k = GetFinalPathNameByHandleW(h, f, 32767, 0);
	CloseHandle(h);
	int u = k && k < 32767 ? WideCharToMultiByte(CP_UTF8, 0, f, -1, NULL, 0, NULL, NULL) : 0;
	if (u <= 0) return NULL;
	char *b = keep(c, (size_t)u);
	WideCharToMultiByte(CP_UTF8, 0, f, -1, b, u, NULL, NULL);
	if (!strncmp(b, "\\\\?\\UNC\\", 8)) b += 6, b[0] = '\\';
	else if (!strncmp(b, "\\\\?\\", 4)) b += 4;
	slashes(b);
#else
	char *r = realpath(path, NULL);
	if (!r) return NULL;
	char *b = keep_text(c, r, strlen(r));
	free(r);
#endif
	size_t n = strlen(b);
	if (n && b[n - 1] == '/') b[n - 1] = 0;
	return b;
}
/* a directory that may not exist (the text of an editor that is not saved yet): the part that does, resolved,
   and the rest after it.  NULL: not even the current directory can be resolved */
static char *real_dir(Cfg *c, const char *d)
{
	size_t cut = strlen(d);
	char *w = keep_text(c, d, cut), *r;
	slashes(w);
	char *whole_dir = keep_text(c, w, cut);
	if (!cut) w = keep_text(c, ".", 1);
	while (!(r = resolved(c, w))) {
		if (!strcmp(w, ".") || !strcmp(w, "/")) return NULL;
		char *s = strrchr(w, '/');
		if (!s) cut = 0, w = keep_text(c, ".", 1);
		else if (s == w) cut = 1, w[1] = 0;
		else if (s - w == 2 && w[1] == ':' && w[3]) cut = 3, w[3] = 0;   /* C:/ is the root, C: the current directory there */
		else cut = (size_t)(s - w), *s = 0;
	}
	size_t n = strlen(r);
	char *o = keep(c, n + strlen(whole_dir) + 2);
	memcpy(o, r, n);
	for (const char *p = whole_dir + cut; *p; ) {
		size_t k = strcspn(p, "/");
		if (k == 2 && p[0] == '.' && p[1] == '.') { while (n && o[n - 1] != '/') n--; if (n) n--; }
		else if (k && !(k == 1 && *p == '.')) { o[n++] = '/'; memcpy(o + n, p, k); n += k; }
		p += k + (p[k] == '/');
	}
	o[n] = 0;
	return o;
}
/* the directory of path resolved, and its name after it; *dir too */
static char *absolute(Cfg *c, const char *path, char **dir)
{
	char *p = keep_text(c, path, strlen(path));
	slashes(p);
	char *s = strrchr(p, '/');
	const char *name = s ? s + 1 : p;
	char *d = !s ? keep_text(c, ".", 1) : keep_text(c, p, s == p ? 1 : (size_t)(s - p));
#ifdef _WIN32
	if (!s && p[0] && p[1] == ':') name = p + 2, d = keep_text(c, p, 2);             /* C:x.sql */
	else if (s && s - p == 2 && p[1] == ':') d = keep_text(c, p, 3);                 /* C:/x.sql */
#endif
	d = real_dir(c, d);
	if (!d) return NULL;
	if (dir) *dir = d;
	return join(c, d, "/", name);
}
/* path is dir or in it: what follows, without the slash; else NULL */
static const char *under(const char *dir, const char *path)
{
	size_t n = strlen(dir);
	if (strncmp(dir, path, n) || (path[n] && path[n] != '/')) return NULL;
	return path + n + (path[n] == '/');
}
static const char *shown_name(Cfg *c, const char *path)
{
	const char *r = c->cwd ? under(c->cwd, path) : NULL;
	return r && *r ? r : path;
}
/* d becomes its parent; 0: it has none */
static int go_up(char *d)
{
	char *s = strrchr(d, '/');
	if (!s) return 0;
#ifdef _WIN32
	if (d[0] == '/' && d[1] == '/') {   /* //server/share is a root */
		int k = 0;
		for (const char *p = d; *p; p++) k += *p == '/';
		if (k <= 3) return 0;
	}
#endif
	*s = 0;
	return 1;
}
static int is_file(const char *path) { return path_kind(path) == S_IFREG; }
/* a configuration file, or a link to one that is not there: that is an error to report, not a file to pass over */
static int is_config(const char *path)
{
#ifndef _WIN32
	struct stat st;
	if (stat(path, &st) && lstat(path, &st) == 0) return 1;
#endif
	return is_file(path);
}

/* ---- patterns ----
   A pattern is compiled into a small automaton and run over the name with all its states at once: time is the
   length of the name times that of the pattern, whatever the pattern. */

enum { G_CHAR, G_ANY, G_ONE, G_MORE, G_DEEP, G_CLASS, G_SPLIT, G_JUMP, G_MATCH, PROG_MAX = 4 * GLOB_MAX + 8 };
typedef struct { unsigned char op, c; unsigned short x, y; } Ins;
typedef struct { Ins p[PROG_MAX]; size_t n; const char *text; } Prog;

static void ins(Prog *g, int op, int ch, size_t x, size_t y) { g->p[g->n++] = (Ins){ (unsigned char)op, (unsigned char)ch, (unsigned short)x, (unsigned short)y }; }
/* the {a,b} that opens at s: has a comma of its own and an end */
static int alternatives(const char *s)
{
	int depth = 0, comma = 0;
	for (; *s; s++) {
		if (*s == '\\' && s[1]) s++;
		else if (*s == '{') depth++;
		else if (*s == ',' && depth == 1) comma = 1;
		else if (*s == '}' && --depth == 0) return comma;
	}
	return 0;
}
/* s: at most GLOB_MAX bytes; rich: the patterns of .editorconfig, which also have [a-z], [!a], {a,b} and \ */
static void glob_compile(Prog *g, const char *s, int rich)
{
	struct { size_t split, jumps; } open[32];
	size_t nopen = 0;
	const char *s0 = s;
	enum { NONE = 0xFFFF };
	g->n = 0, g->text = s0;
	while (*s) {
		size_t at = g->n, k = strspn(s, "*");
		if (k == 1) {
			ins(g, G_SPLIT, 0, at + 1, at + 3), ins(g, G_ANY, 0, 0, 0), ins(g, G_JUMP, 0, at, 0);
			s++;
		} else if (k && s[k] == '/' && (s == s0 || s[-1] == '/')) {   /* any number of directories, none too */
			ins(g, G_SPLIT, 0, at + 1, at + 5), ins(g, G_SPLIT, 0, at + 2, at + 4), ins(g, G_DEEP, 0, 0, 0), ins(g, G_JUMP, 0, at + 1, 0), ins(g, G_CHAR, '/', 0, 0);
			s += k + 1;
		} else if (k) {
			ins(g, G_SPLIT, 0, at + 1, at + 3), ins(g, G_DEEP, 0, 0, 0), ins(g, G_JUMP, 0, at, 0);
			s += k;
		} else if (*s == '?') {   /* one character, of however many bytes */
			ins(g, G_ONE, 0, 0, 0), ins(g, G_SPLIT, 0, at + 2, at + 4), ins(g, G_MORE, 0, 0, 0), ins(g, G_JUMP, 0, at + 1, 0);
			s++;
		} else if (rich && *s == '\\' && s[1]) {
			ins(g, G_CHAR, s[1], 0, 0);
			s += 2;
		} else if (rich && *s == '[' && s[1] && strcspn(s + 2, "]/") < strlen(s + 2) && s[2 + strcspn(s + 2, "]/")] == ']') {
			int neg = s[1] == '!' || s[1] == '^';
			size_t z = 2 + strcspn(s + 2, "]/");
			ins(g, G_CLASS, neg, (size_t)(s - s0) + 1 + (size_t)neg, (size_t)(s - s0) + z);
			s += z + 1;
		} else if (rich && *s == '{' && nopen < sizeof open / sizeof *open && alternatives(s)) {
			open[nopen].split = at, open[nopen++].jumps = NONE;
			ins(g, G_SPLIT, 0, at + 1, NONE);
			s++;
		} else if (nopen && *s == ',') {
			ins(g, G_JUMP, 0, open[nopen - 1].jumps, 0);
			open[nopen - 1].jumps = at;
			g->p[open[nopen - 1].split].y = (unsigned short)g->n;
			open[nopen - 1].split = g->n;
			ins(g, G_SPLIT, 0, g->n + 1, NONE);
			s++;
		} else if (nopen && *s == '}') {
close:
			nopen--;
			g->p[open[nopen].split] = (Ins){ G_JUMP, 0, (unsigned short)(open[nopen].split + 1), 0 };   /* the last one: no other */
			for (size_t j = open[nopen].jumps; j != NONE; ) { size_t next = g->p[j].x; g->p[j].x = (unsigned short)g->n; j = next; }
			if (*s) s++;
		} else {
			ins(g, G_CHAR, *s, 0, 0);
			s++;
		}
		if (!*s && nopen) goto close;   /* a } that was inside a [..] */
	}
	ins(g, G_MATCH, 0, 0, 0);
}

static int in_class(const Prog *g, const Ins *i, unsigned char ch)
{
	const unsigned char *t = (const unsigned char *)g->text;
	int hit = 0;
	for (size_t k = i->x; k < i->y; k++) {
		if (k + 2 < i->y && t[k + 1] == '-') { hit |= ch >= t[k] && ch <= t[k + 2]; k += 2; }
		else hit |= ch == t[k];
	}
	return hit != i->c && ch != '/';
}
static unsigned char fold(unsigned char c)
{
#ifdef _WIN32
	return c >= 'A' && c <= 'Z' ? (unsigned char)(c | 32) : c;   /* its file names do not tell capitals apart */
#else
	return c;
#endif
}
/* adds state s and the ones it leads to without a character; mark: the ones that are there already */
static size_t follow(const Prog *g, unsigned short *list, size_t n, size_t *mark, size_t step, size_t s)
{
	unsigned short todo[PROG_MAX];
	size_t k = 0;
	if (mark[s] == step) return n;
	mark[s] = step, todo[k++] = (unsigned short)s;
	while (k) {
		s = todo[--k];
		const Ins *i = &g->p[s];
		if (i->op != G_SPLIT && i->op != G_JUMP) { list[n++] = (unsigned short)s; continue; }
		if (mark[i->x] != step) mark[i->x] = step, todo[k++] = i->x;
		if (i->op == G_SPLIT && mark[i->y] != step) mark[i->y] = step, todo[k++] = i->y;
	}
	return n;
}
static int glob_run(const Prog *g, const char *name)
{
	static size_t mark[PROG_MAX];
	unsigned short a[PROG_MAX], b[PROG_MAX], *now = a, *next = b;
	size_t step = 1, n;
	memset(mark, 0, g->n * sizeof *mark);
	n = follow(g, now, 0, mark, step, 0);
	for (const unsigned char *s = (const unsigned char *)name; *s && n; s++) {
		size_t m = 0;
		step++;
		for (size_t k = 0; k < n; k++) {
			const Ins *i = &g->p[now[k]];
			int more = (*s & 0xC0) == 0x80, ok = 0;
			switch (i->op) {
			case G_CHAR: ok = fold(i->c) == fold(*s); break;
			case G_ANY: ok = *s != '/'; break;
			case G_ONE: ok = *s != '/' && !more; break;
			case G_MORE: ok = more; break;
			case G_DEEP: ok = 1; break;
			case G_CLASS: ok = in_class(g, i, *s); break;
			}
			if (ok) m = follow(g, next, m, mark, step, (size_t)now[k] + 1);
		}
		unsigned short *t = now;
		now = next, next = t, n = m;
	}
	for (size_t k = 0; k < n; k++) if (g->p[now[k]].op == G_MATCH) return 1;
	return 0;
}
/* the file at path (absolute) is one the pattern of a file in dir is for */
static int glob_match(const char *pattern, int rich, const char *dir, const char *path)
{
	static Prog g;
	const char *name;
	if (strchr(pattern, '/')) {
		name = under(dir, path);
		if (!name) return 0;
		if (pattern[0] == '.' && pattern[1] == '/') pattern++;
		if (*pattern == '/') pattern++;
	} else name = strrchr(path, '/') + 1;
	if (strlen(pattern) > GLOB_MAX) return 0;
	glob_compile(&g, pattern, rich);
	return glob_run(&g, name);
}

/* ---- the file: a subset of TOML 1.0 ---- */

/* FILE:LINE:COL: config: message, for a byte of the file */
static void where(const File *f, size_t at, size_t *line, size_t *col)
{
	size_t bol = 0;
	*line = *col = 1;
	for (size_t i = 0; i < at && i < f->n; i++) if (f->text[i] == '\n') ++*line, bol = i + 1;
	if (!bol && at >= 3 && !memcmp(f->text, "\xEF\xBB\xBF", 3)) bol = 3;   /* a byte order mark is no column */
	for (size_t i = bol; i < at && i < f->n; i++) *col += ((unsigned char)f->text[i] & 0xC0) != 0x80;
}
static int fail(const File *f, size_t at, const char *format, ...)
{
	size_t line, col;
	va_list a;
	where(f, at, &line, &col);
	char m[512];
	va_start(a, format);
	vsnprintf(m, sizeof m, format, a);
	va_end(a);
	say(f->c, "%s:%zu:%zu: config: %s\n", f->shown, line, col, m);
	return -1;
}

/* the bytes TOML allows: UTF-8 without control characters */
static int valid_text(const File *f)
{
	const unsigned char *s = (const unsigned char *)f->text;
	for (size_t i = 0, n = f->n; i < n; ) {
		unsigned char c = s[i];
		if (c < 0x80) {
			if (!c) return fail(f, i, "a NUL byte: the file is not text in UTF-8");
			if ((c < 0x20 && c != '\t' && c != '\n' && !(c == '\r' && i + 1 < n && s[i + 1] == '\n')) || c == 0x7f) return fail(f, i, "a control character");
			i++;
			continue;
		}
		size_t k = c >= 0xC2 && c <= 0xDF ? 1 : c >= 0xE0 && c <= 0xEF ? 2 : c >= 0xF0 && c <= 0xF4 ? 3 : 0, j = 0;
		if (k && i + k < n) for (j = 1; j <= k && (s[i + j] & 0xC0) == 0x80; j++) ;
		if (!k || j != k + 1 || (c == 0xE0 && s[i + 1] < 0xA0) || (c == 0xED && s[i + 1] > 0x9F) || (c == 0xF0 && s[i + 1] < 0x90) || (c == 0xF4 && s[i + 1] > 0x8F))
			return fail(f, i, "the file is not text in UTF-8");
		i += k + 1;
	}
	return 0;
}

typedef struct { Cfg *c; File *f; const char *s; size_t n, i, line, bol; } P;   /* bol: where the line starts */
enum { V_STRING, V_INT, V_BOOL, V_ARRAY };
typedef struct { int kind; size_t at; char *text; Glob *items; } Value;   /* items: of an array */

static void blanks(P *p) { while (p->i < p->n && (p->s[p->i] == ' ' || p->s[p->i] == '\t')) p->i++; }
static int is(const P *p, char c) { return p->i < p->n && p->s[p->i] == c; }
/* a comment and the line break, when they are here */
static void line_end(P *p)
{
	if (is(p, '#')) while (p->i < p->n && p->s[p->i] != '\n' && p->s[p->i] != '\r') p->i++;
	if (is(p, '\r')) p->i++;
	if (is(p, '\n')) p->i++, p->line++, p->bol = p->i;
}
static int bare(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; }

/* a dotted key, appended to b (KEY_MAX bytes) with single dots; one that does not fit is no key of ours, and
   becomes "?" */
static int key(P *p, char *b)
{
	size_t n = strlen(b);
	int fits = 1;
	for (;;) {
		if (is(p, '"') || is(p, '\'')) return fail(p->f, p->i, "a key is written without quotes");
		if (p->i >= p->n || !bare(p->s[p->i])) return fail(p->f, p->i, "a key is expected here");
		if (n && n + 1 < KEY_MAX) b[n++] = '.';
		for (; p->i < p->n && bare(p->s[p->i]); p->i++) if (n + 1 < KEY_MAX) b[n++] = p->s[p->i]; else fits = 0;
		blanks(p);
		if (!is(p, '.')) break;
		p->i++;
		blanks(p);
	}
	b[n] = 0;
	if (!fits) strcpy(b, "?");
	return 0;
}

static int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
/* a "string", decoded */
static int string(P *p, char **out)
{
	size_t at = p->i, n = 0, z;
	if (is(p, '\'')) return fail(p->f, at, "a string is written in double quotes");
	if (p->n - p->i >= 3 && !memcmp(p->s + p->i, "\"\"\"", 3)) return fail(p->f, at, "a string over more lines is not supported");
	for (z = ++p->i; z < p->n && p->s[z] != '"' && p->s[z] != '\n'; z++) if (p->s[z] == '\\') z++;
	char *b = keep(p->c, (z < p->n ? z : p->n) - p->i + 1);   /* decoded it is never longer */
	for (; !is(p, '"'); ) {
		if (p->i >= p->n || p->s[p->i] == '\n' || p->s[p->i] == '\r') return fail(p->f, at, "the string has no end on its line");
		char c = p->s[p->i++];
		if (c != '\\') { b[n++] = c; continue; }
		size_t esc = p->i - 1;
		c = p->i < p->n ? p->s[p->i++] : 0;
		const char *from = "btnfr\"\\", *k = c ? strchr(from, c) : NULL;
		if (k) { b[n++] = "\b\t\n\f\r\"\\"[k - from]; continue; }
		unsigned long u = 0;
		int digits = c == 'u' ? 4 : c == 'U' ? 8 : 0, ok = digits > 0;
		for (int j = 0; j < digits && ok; j++) {
			int h = p->i < p->n ? hex(p->s[p->i]) : -1;
			if (h < 0) ok = 0; else u = u << 4 | (unsigned long)h, p->i++;
		}
		if (!ok || !u || u > 0x10FFFF || (u >= 0xD800 && u <= 0xDFFF)) return fail(p->f, esc, "an escape that is not one of TOML's, or a NUL");
		if (u < 0x80) b[n++] = (char)u;
		else if (u < 0x800) b[n++] = (char)(0xC0 | u >> 6), b[n++] = (char)(0x80 | (u & 63));
		else if (u < 0x10000) b[n++] = (char)(0xE0 | u >> 12), b[n++] = (char)(0x80 | (u >> 6 & 63)), b[n++] = (char)(0x80 | (u & 63));
		else b[n++] = (char)(0xF0 | u >> 18), b[n++] = (char)(0x80 | (u >> 12 & 63)), b[n++] = (char)(0x80 | (u >> 6 & 63)), b[n++] = (char)(0x80 | (u & 63));
	}
	p->i++;
	b[n] = 0;
	*out = b;
	return 0;
}

/* a pattern of files = [..] that would never match, or not as its writer thinks, is refused */
static int check_pattern(const File *f, size_t at, const char *s)
{
	size_t n = strlen(s);
	if (!n) return fail(f, at, "files: an empty pattern");
	if (n > GLOB_MAX) return fail(f, at, "files: a pattern of more than %d bytes", GLOB_MAX);
	if (strpbrk(s, "{}[]")) return fail(f, at, "files: a pattern has only * ? and **: list what {a,b} or [ab] stand for, or write ? for a bracket");
	if (strchr(s, '\\')) return fail(f, at, "files: directories are separated by /");
	if (s[n - 1] == '/') return fail(f, at, "files: a directory's files are directory/**");
	for (const char *q = s; q; q = strchr(q, '/')) {
		q += *q == '/';
		if (q[0] == '.' && q[1] == '.' && (q[2] == '/' || !q[2])) return fail(f, at, "files: a pattern is for files under this file's directory, without ..");
	}
	return 0;
}

static int array(P *p, Value *v)
{
	Glob **end = &v->items;
	p->i++;
	for (int comma = 1;;) {
		for (size_t was = SIZE_MAX; was != p->i; ) was = p->i, blanks(p), line_end(p);
		if (p->i >= p->n) return fail(p->f, v->at, "the array has no end");
		if (is(p, ']')) { p->i++; return 0; }
		if (is(p, ',') && !comma) { comma = 1, p->i++; continue; }
		if (!comma) return fail(p->f, p->i, "a comma or ] is expected here");
		if (!is(p, '"') && !is(p, '\'')) return fail(p->f, p->i, "an array holds strings");
		size_t at = p->i;
		Glob *g = keep(p->c, sizeof *g);
		if (string(p, &g->pattern) || check_pattern(p->f, at, g->pattern)) return -1;
		*end = g, end = &g->next, comma = 0;
	}
}

static int value(P *p, Value *v)
{
	*v = (Value){ .at = p->i };
	if (is(p, '"') || is(p, '\'')) { v->kind = V_STRING; return string(p, &v->text); }
	if (is(p, '[')) { v->kind = V_ARRAY; return array(p, v); }
	if (is(p, '{')) return fail(p->f, p->i, "an inline table is not supported: write a [table] or key.key");
	size_t a = p->i, n = 0;
	while (p->i < p->n && (bare(p->s[p->i]) || strchr("+.:", p->s[p->i]))) p->i++;
	size_t z = p->i;
	const char *s = p->s;
	if (a == z) return fail(p->f, a, "a value is expected here");
	v->text = keep(p->c, 24);
	if ((z - a == 4 && !memcmp(s + a, "true", 4)) || (z - a == 5 && !memcmp(s + a, "false", 5))) {
		v->kind = V_BOOL;
		memcpy(v->text, s + a, z - a);
		return 0;
	}
	v->kind = V_INT;
	int neg = s[a] == '-', ok = 1;
	a += neg || s[a] == '+';
	if (a == z || (s[a] == '0' && z - a > 1) || s[z - 1] == '_' || s[a] == '_') ok = 0;
	if (neg && !(z - a == 1 && s[a] == '0')) v->text[n++] = '-';
	for (size_t k = a; k < z; k++) {
		if (s[k] == '_' && s[k - 1] != '_') continue;
		if (s[k] < '0' || s[k] > '9') { ok = 0; break; }
		if (n < 20) v->text[n++] = s[k];   /* cut short it is still out of every range */
	}
	return ok ? 0 : fail(p->f, v->at, "not a value: a \"string\", a whole number, true, false or an array of strings");
}

static int add_setting(P *p, Scope *sc, int slot, size_t key_at, size_t line, size_t bol, const Value *v)
{
	char b[256];
	const char *k = slot_key(slot);
	int boolean = slot == nopts() + S_TEMPLATE;
	if (sc->seen[slot]) return fail(p->f, key_at, "%s is set twice, first on line %zu", k, sc->seen[slot]);
	if (v->kind == V_ARRAY || (v->kind == V_BOOL) != boolean || !slot_takes(slot, v->text)) return fail(p->f, v->at, "%s: not one of its values: %s", k, slot_values(slot, b, sizeof b));
	Setting *s = keep(p->c, sizeof *s);
	s->slot = slot, s->layer = CFG_FILE, s->file = p->f->shown;
	s->line = line, s->col = key_at - bol + 1;   /* keys are ASCII, and so is what may stand before one */
	memcpy(s->value, v->text, strlen(v->text) + 1);   /* a value the slot takes is short */
	*sc->end = s, sc->end = &s->next;
	sc->seen[slot] = s->line;
	return 0;
}

static int relative(const char *s)
{
	return *s && *s != '/' && *s != '\\' && !(((s[0] | 32) >= 'a' && (s[0] | 32) <= 'z') && s[1] == ':');
}
/* a key of the file itself; -1 failed, 0 not one, 1 done */
static int file_key(P *p, Scope *sc, const char *k, size_t at, size_t line, const Value *v)
{
	File *f = p->f;
	int top = sc == &f->top;
	size_t *seen;
	if (!strcmp(k, "version")) seen = &f->line_version;
	else if (!strcmp(k, "root")) seen = &f->line_root;
	else if (!strcmp(k, "extends")) seen = &f->line_extends;
	else if (!strcmp(k, "editorconfig")) seen = &f->line_editorconfig;
	else if (!strcmp(k, "files")) {
		if (top) return fail(f, at, "files belongs in [[overrides]]");
		if (sc->files) return fail(f, at, "files is set twice");
		if (v->kind != V_ARRAY || !v->items) return fail(f, v->at, "files: an array of one or more patterns: [\"*.sql\"]");
		sc->files = v->items;
		return 1;
	} else return 0;
	if (!top) return fail(f, at, "%s is a key of the whole file, not of [[overrides]]", k);
	if (*seen) return fail(f, at, "%s is set twice, first on line %zu", k, *seen);
	*seen = line;
	if (seen == &f->line_version) {
		if (v->kind != V_INT || *v->text == '-' || !strcmp(v->text, "0")) return fail(f, v->at, "version is 1");
		if (strcmp(v->text, "1")) return fail(f, v->at, "this configuration needs a newer bombus: this one knows version 1");
	} else if (seen == &f->line_extends) {
		if (v->kind != V_STRING || !relative(v->text)) return fail(f, v->at, "extends: a path relative to this file: \"../bombus.toml\"");
		f->extends = v->text, f->extends_at = v->at;
	} else {
		if (v->kind != V_BOOL) return fail(f, v->at, "%s is true or false", k);
		*(seen == &f->line_root ? &f->root : &f->editorconfig) = *v->text == 't';
	}
	return 1;
}

static int has_files(const File *f, const Scope *sc)
{
	return !sc || sc->files ? 0 : fail(f, sc->at, "[[overrides]] needs files = [\"pattern\", ..]");
}
static int unknown(const File *f, size_t at, const char *k, const char *table)
{
	const char *n = nearest(k, 1, 0);
	if (n) return fail(f, at, "unknown key; did you mean %s?", n);
	return fail(f, at, "unknown key%s (bombus --list-options lists them)", *table ? " in this table; a key of the whole file goes before the first [table]" : "");
}

static int parse(Cfg *c, File *f)
{
	P p = { c, f, f->text, f->n, 0, 1, 0 };
	Scope *sc = &f->top, *over = NULL;
	char table[KEY_MAX] = "";
	f->top.end = &f->top.first, f->last = &f->overrides, f->editorconfig = -1;
	if (valid_text(f)) return -1;
	if (p.n >= 3 && !memcmp(p.s, "\xEF\xBB\xBF", 3)) p.i = p.bol = 3;
	while (p.i < p.n) {
		size_t at;
		char k[KEY_MAX] = "";
		blanks(&p);
		at = p.i;
		if (p.i >= p.n) break;
		if (is(&p, '#') || is(&p, '\n') || is(&p, '\r')) { line_end(&p); continue; }
		if (is(&p, '[')) {
			int two = p.i + 1 < p.n && p.s[p.i + 1] == '[';
			p.i += 1 + (size_t)two;
			blanks(&p);
			size_t name = p.i;
			if (key(&p, k)) return -1;
			if (!is(&p, ']') || (two && (p.i + 1 >= p.n || p.s[p.i + 1] != ']'))) return fail(f, p.i, two ? "]] is expected here" : "] is expected here");
			p.i += 1 + (size_t)two;
			if (!strcmp(k, "overrides")) {
				if (!two) return fail(f, at, "write [[overrides]], with two brackets");
				if (has_files(f, over)) return -1;
				sc = over = keep(c, sizeof *over);
				over->end = &over->first, over->at = at;
				*f->last = over, f->last = &over->next;
				table[0] = 0;
			} else {
				const char *t = k;
				sc = &f->top;
				if (!strncmp(k, "overrides.", 10)) {
					if (!over) return fail(f, at, "a table of [[overrides]] comes after it");
					sc = over, t = k + 10;
				}
				int g = table_of(t, strlen(t));
				if (g < 0) return fail(f, name, "unknown table (bombus --list-options lists the keys)");
				if (two) return fail(f, at, "write [%s], with one bracket", k);
				if (sc->table[g]) return fail(f, at, sc->table[g] == BY_HEADER ? "[%s] is here twice" : "[%s] after a key like %s.x: put the key in the table, or write every key of it with a dot", k, t);
				sc->table[g] = BY_HEADER;
				memmove(table, t, strlen(t) + 1);
			}
		} else {
			memcpy(k, table, sizeof k);
			size_t line = p.line, bol = p.bol;
			if (key(&p, k)) return -1;
			if (!is(&p, '=')) return fail(f, p.i, "= is expected here");
			p.i++;
			blanks(&p);
			/* whether we know the key comes first: a wrong file is told by its first key, not by its values */
			int slot = slot_of(k), own = 0;
			for (int i = 0; i < NFILE_KEYS; i++) own |= !strcmp(k, file_keys[i].key);
			if (slot < 0 && !own) return unknown(f, at, k, table);
			Value v;
			if (value(&p, &v)) return -1;
			if (own ? file_key(&p, sc, k, at, line, &v) < 0 : add_setting(&p, sc, slot, at, line, bol, &v)) return -1;
			const char *dot = strchr(k, '.');
			int g = dot ? table_of(k, (size_t)(dot - k)) : -1;
			if (g >= 0 && !sc->table[g]) sc->table[g] = BY_DOTTED;
		}
		blanks(&p);
		if (p.i < p.n && !is(&p, '#') && !is(&p, '\r') && !is(&p, '\n')) return fail(f, p.i, "the end of the line is expected here");
		line_end(&p);
	}
	return has_files(f, over);
}

/* reads at most FILE_MAX bytes of path into *text; NULL, or why it cannot be used */
static const char *slurp(Cfg *c, const char *path, char **text, size_t *n)
{
	errno = 0;
	FILE *in = path_open(path);
	if (!in) return errno ? strerror(errno) : "cannot open it";
	*text = keep(c, FILE_MAX + 2);
	*n = fread(*text, 1, FILE_MAX + 1, in);
	int bad = ferror(in), e = errno;
	fclose(in);
	if (bad) return e ? strerror(e) : "cannot read it";
	if (*n > FILE_MAX) return "it is larger than 64 KiB";
	(*text)[*n] = 0;
	return NULL;
}

/* the file at path (absolute, in dir), parsed, with what it extends; the same path is read once.  NULL: failed,
   the message is out.  from, at: the extends that names it; level: how many of those led here */
static File *load(Cfg *c, const char *path, const char *dir, const char *shown, const File *from, size_t at, int level)
{
	File *f;
	for (f = c->files; f; f = f->next) if (!strcmp(f->path, path)) break;
	if (f && f->state == LOADING) { fail(from, at, "extends: the files extend each other in a circle"); return NULL; }
	if (f && f->state == BAD) return NULL;
	if (!f) {
		f = keep(c, sizeof *f);
		f->path = keep_text(c, path, strlen(path)), f->dir = keep_text(c, dir, strlen(dir)), f->shown = keep_text(c, shown, strlen(shown));
		f->next = c->files, c->files = f;
		f->c = c;
		f->state = LOADING;
		const char *why = from && !is_file(path) ? "not a file that can be read" : slurp(c, path, &f->text, &f->n);
		if (why) {
			if (from) fail(from, at, "extends: %s", why);
			else say(c, "%s:1:1: config: cannot be read: %s\n", shown, why);
			f->state = BAD;
			return NULL;
		}
		int bad = parse(c, f);
		if (!bad && f->extends) {
			char *bdir, *b = absolute(c, join(c, f->dir, "/", f->extends), &bdir);
			char *real = b ? resolved(c, b) : NULL;
			if (level >= EXTENDS_MAX) bad = fail(f, f->extends_at, "extends: more than %d files deep", EXTENDS_MAX);
			else if (!b) bad = fail(f, f->extends_at, "extends: not a file that can be read");
			else if (c->root && (!under(c->root, bdir) || (real && !under(c->root, real)))) bad = fail(f, f->extends_at, "extends: the file is outside of --config-root");
			else if (!(f->base = load(c, b, bdir, shown_name(c, b), f, f->extends_at, level + 1))) bad = -1;
			else if ((f->depth = f->base->depth + 1) > EXTENDS_MAX) bad = fail(f, f->extends_at, "extends: more than %d files deep", EXTENDS_MAX);
		}
		f->state = bad ? BAD : LOADED;
		if (bad) return NULL;
	}
	return f;
}

/* ---- .editorconfig ---- */

enum { E_STYLE, E_SIZE, E_TAB, E_EOL, E_FINAL, E_MAX, E_COUNT };
static const char *const ec_names[E_COUNT] = { "indent_style", "indent_size", "tab_width", "end_of_line", "insert_final_newline", "max_line_length" };
typedef struct { const Ec *from; size_t line; char value[16]; } Prop;

/* the next line of an .editorconfig as [section] (*key NULL) or key = value, lower-cased but for a section; 0 at
   the end.  b: room for one line; a longer one is no line of ours */
enum { EC_LINE = 1200 };
static int ec_next(const Ec *e, size_t *i, size_t *line, char *b, char **k, char **v)
{
	while (*i < e->n) {
		const char *s = e->text + *i, *z = memchr(s, '\n', e->n - *i);
		size_t n = z ? (size_t)(z - s) : e->n - *i;
		*i += n + (z != NULL), ++*line;
		while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r')) n--;
		while (n && (*s == ' ' || *s == '\t')) s++, n--;
		if (!n || *s == '#' || *s == ';' || n >= EC_LINE) continue;
		memcpy(b, s, n), b[n] = 0;
		if (memchr(b, 0, n)) continue;
		if (*b == '[') {
			char *close = strrchr(b, ']');
			if (!close) continue;
			*close = 0, *k = NULL, *v = b + 1;
			return 1;
		}
		char *eq = strpbrk(b, "=:");
		if (!eq) continue;
		*k = b, *v = eq + 1 + strspn(eq + 1, " \t");
		while (eq > b && (eq[-1] == ' ' || eq[-1] == '\t')) eq--;
		*eq = 0;
		for (char *q = b; *q; q++) if (*q >= 'A' && *q <= 'Z') *q |= 32;
		for (char *q = *v; *q; q++) if (*q >= 'A' && *q <= 'Z') *q |= 32;
		for (char *q = *v; *q; q++) if ((*q == '#' || *q == ';') && q > *v && (q[-1] == ' ' || q[-1] == '\t')) { *q = 0; break; }
		size_t m = strlen(*v);
		while (m && ((*v)[m - 1] == ' ' || (*v)[m - 1] == '\t')) (*v)[--m] = 0;
		return 1;
	}
	return 0;
}
static int ec_load(Cfg *c, const char *dir, Ec **out)
{
	char *path = join(c, dir, "/", ".editorconfig"), b[EC_LINE], *k, *v;
	*out = NULL;
	for (Ec *e = c->ecs; e; e = e->next) if (!strcmp(e->path, path)) { *out = e; return 0; }
	if (!is_file(path)) return 0;
	Ec *e = keep(c, sizeof *e);
	e->path = path, e->dir = keep_text(c, dir, strlen(dir)), e->shown = keep_text(c, shown_name(c, path), strlen(shown_name(c, path)));
	char *real = c->root ? resolved(c, path) : NULL;
	const char *why = real && !under(c->root, real) ? "a link that leaves --config-root" : slurp(c, path, &e->text, &e->n);
	if (why) { say(c, "%s:1:1: config: cannot be read: %s\n", e->shown, why); return -1; }
	size_t i = e->n >= 3 && !memcmp(e->text, "\xEF\xBB\xBF", 3) ? 3 : 0, line = 0;
	while (ec_next(e, &i, &line, b, &k, &v) && k) if (!strcmp(k, "root")) e->root = !strcmp(v, "true");
	e->next = c->ecs, c->ecs = e;
	*out = e;
	return 0;
}
static void ec_sections(const Ec *e, const char *path, Prop *props)
{
	char b[EC_LINE], *k, *v;
	size_t i = e->n >= 3 && !memcmp(e->text, "\xEF\xBB\xBF", 3) ? 3 : 0, line = 0;
	int on = 0;
	while (ec_next(e, &i, &line, b, &k, &v)) {
		if (!k) { on = glob_match(v, 1, e->dir, path); continue; }
		for (int j = 0; on && j < E_COUNT; j++) if (!strcmp(k, ec_names[j])) {
			props[j] = (Prop){ e, line, "" };
			if (strlen(v) < sizeof props[j].value && strcmp(v, "unset")) strcpy(props[j].value, v);
		}
	}
}
static void ec_set(Cfg *c, const char *key, const char *value, const Prop *p)
{
	int slot = slot_of(key);
	if (slot < 0 || !*value || !slot_takes(slot, value)) return;   /* what Bombus has no equal for is left out */
	Setting *s = keep(c, sizeof *s);
	s->slot = slot, s->layer = CFG_EDITORCONFIG, s->file = p->from->shown, s->line = p->line, s->col = 1;
	strcpy(s->value, value);
	c->v[slot] = s;
}
/* lays the .editorconfig files above path over c->v; stop: the directory not to look above, or NULL */
static int ec_apply(Cfg *c, const char *path, const char *dir, const char *stop)
{
	Prop p[E_COUNT] = { 0 };
	char *d = keep_text(c, dir, strlen(dir));
	do {
		Ec *e;
		if (ec_load(c, d, &e)) return -1;
		if (e) c->used_ec[c->nused_ec++] = e;
		if ((e && e->root) || (c->root && !strcmp(c->root, d)) || (stop && !strcmp(stop, d)) || c->nused_ec == sizeof c->used_ec / sizeof *c->used_ec) break;
	} while (go_up(d));
	for (size_t i = c->nused_ec; i--; ) ec_sections(c->used_ec[i], path, p);
	int tabs = !strcmp(p[E_STYLE].value, "tab");
	/* indented with tabs, the width of a tab is that of the indent; indent_size = tab says the same of spaces */
	const Prop *size = (tabs && *p[E_TAB].value) || !strcmp(p[E_SIZE].value, "tab") ? &p[E_TAB] : &p[E_SIZE];
	ec_set(c, "indent.style", p[E_STYLE].value, &p[E_STYLE]);
	ec_set(c, "indent.width", size->value, size);
	if (!tabs) ec_set(c, "tab-width", p[E_TAB].value, &p[E_TAB]);
	ec_set(c, "end-of-line", !strcmp(p[E_EOL].value, "keep") ? "" : p[E_EOL].value, &p[E_EOL]);
	ec_set(c, "final-newline", !strcmp(p[E_FINAL].value, "true") ? "always" : !strcmp(p[E_FINAL].value, "false") ? "keep" : "", &p[E_FINAL]);
	ec_set(c, "lint.long-limit", p[E_MAX].value, &p[E_MAX]);
	return 0;
}

/* ---- resolving ---- */

Cfg *cfg_new(void)
{
	Cfg *c = calloc(1, sizeof *c);
	if (!c) oom();
	c->defaults_end = &c->defaults, c->flags_end = &c->flags;
	c->cwd = real_dir(c, ".");
	return c;
}
void cfg_errors(Cfg *c, char *buf, size_t n) { c->said = buf, c->nsaid = n; }
void cfg_free(Cfg *c)
{
	if (!c) return;
	for (Block *b = c->mem, *n; b; b = n) n = b->next, free(b);
	free(c);
}
void cfg_use_file(Cfg *c, const char *file)
{
	c->no_config = !file;
	c->given_shown = file;
	c->given = file ? keep_text(c, file, strlen(file)) : NULL;
}
int cfg_use_root(Cfg *c, const char *dir)
{
	c->root = path_kind(dir) == S_IFDIR ? resolved(c, dir) : NULL;
	if (c->root) return 0;
	say(c, "bombus: --config-root wants a directory that exists\n");
	return -1;
}
void cfg_use_editorconfig(Cfg *c) { c->editorconfig = 1; }

static int add_flag(Cfg *c, int layer, const char *flag, const char *k, const char *value, const char *shown)
{
	char b[256];
	int slot = slot_of(k);
	if (slot < 0) {
		const char *n = nearest(k, 0, 0);
		if (n) say(c, "bombus: %s: no option %s; did you mean %s?\n", flag, k, n);
		else say(c, "bombus: %s: no option %s (bombus --list-options lists them)\n", flag, k);
		return -1;
	}
	if (!slot_takes(slot, value)) { say(c, "bombus: %s: %s: not one of its values: %s\n", flag, k, slot_values(slot, b, sizeof b)); return -1; }
	Setting *s = keep(c, sizeof *s), ***end = layer == CFG_DEFAULT ? &c->defaults_end : &c->flags_end;
	s->slot = slot, s->layer = layer, s->flag = shown;
	strcpy(s->value, value);
	**end = s, *end = &s->next;
	return 0;
}
int cfg_assign(Cfg *c, int layer, const char *flag, const char *a)
{
	const char *eq = strchr(a, '=');
	if (!eq || eq == a) { say(c, "bombus: %s wants KEY=VALUE\n", flag); return -1; }
	return add_flag(c, layer, flag, keep_text(c, a, (size_t)(eq - a)), eq + 1, flag);
}
int cfg_flag(Cfg *c, const char *flag, const char *k, const char *value) { return add_flag(c, CFG_FLAG, flag, k, value, flag); }

static void apply(Cfg *c, const Setting *s) { for (; s; s = s->next) c->v[s->slot] = s; }
static void apply_file(Cfg *c, const File *f, const char *path, const Scope *force)
{
	if (f->base) apply_file(c, f->base, path, force);
	apply(c, f->top.first);
	for (const Scope *o = f->overrides; o; o = o->next) {
		int on = o == force;
		for (const Glob *g = o->files; g && !on && path && !force; g = g->next) on = glob_match(g->pattern, 0, f->dir, path);
		if (on) apply(c, o->first);
	}
}

/* c->v as options; what the library does not take is told where it was set */
static int finish(Cfg *c, const BmOptions *base, CfgOptions *out)
{
	int n = nopts();
	out->opt = *base;
	out->style = (BmStyle)BM_STYLE_INIT;
	const Setting *is = c->v[slot_of("indent.style")], *iw = c->v[slot_of("indent.width")], **tw = &c->v[n + S_TAB_WIDTH];
	c->unit_tab = is && !strcmp(is->value, "tab");
	/* a tab-width said of another style (an editor's setting, .editorconfig) gives way to a stronger layer's tabs */
	if (c->unit_tab && *tw && ((*tw)->layer < is->layer || (iw && (*tw)->layer < iw->layer))) *tw = NULL;
	/* and the other way round: a file's tab-width holds against a weaker layer's tabs, or its width of an indent */
	if (c->unit_tab && *tw && (*tw)->layer >= CFG_FILE) {
		if (iw && iw->layer < CFG_FILE) c->v[slot_of("indent.width")] = NULL;
		if (is->layer < CFG_FILE) c->v[slot_of("indent.style")] = NULL, c->unit_tab = 0;
	}
	for (int i = 0; i < n; i++) if (c->v[i]) bm_style_set(&out->style, slot_key(i), c->v[i]->value, NULL);
	const Setting *d = c->v[n + S_DIALECT], *t = c->v[n + S_TEMPLATE];
	if (d) out->opt.dialect = dialect_of(d->value);
	if (t) out->opt.flags = (out->opt.flags & ~(unsigned)BM_TEMPLATE) | (*t->value == 't' ? BM_TEMPLATE : 0);
	int w = 0;
	if (*tw && whole((*tw)->value, 1, 16, &w)) out->opt.tab_width = (unsigned)w;
	BmOptions o = cfg_options(out);
	BmOptionsError e;
	if (!bm_options_check(&o, &e)) return 0;
	int slot = e.key ? slot_of(e.key) : -1;
	const Setting *s = slot >= 0 ? c->v[slot] : NULL;
	const char *k = e.key ? e.key : "options", *why = e.why ? e.why : "not valid";
	if (s && s->file) say(c, "%s:%zu:%zu: config: %s: %s\n", s->file, s->line, s->col, k, why);
	else say(c, "bombus: %s: %s: %s\n", s ? s->flag : "options", k, why);
	return -1;
}

static int resolve(Cfg *c, const char *path, const BmOptions *base, CfgOptions *out, const Scope *force)
{
	char *abs = NULL, *dir = c->cwd;
	int inside = 1;
	memset(c->v, 0, sizeof c->v);
	c->used = NULL, c->nused_ec = 0;
	if (path) {   /* a link to a file: the style is that of the file -w writes */
		char *real = resolved(c, path);
		abs = absolute(c, real ? real : path, &dir);
	}
	if (!dir || (path && !abs)) inside = 0;
	else if (c->root && !under(c->root, dir)) inside = 0;
	if (c->given) {
		char *gdir, *g = absolute(c, c->given, &gdir);
		if (!g) { say(c, "%s:1:1: config: cannot be read\n", c->given_shown); return -1; }
		if (!(c->used = load(c, g, gdir, c->given_shown, NULL, 0, 0))) return -1;
	} else if (!c->no_config && inside) {
		static const char *const names[] = { "bombus.toml", ".bombus.toml" };
		char *d = keep_text(c, dir, strlen(dir)), *f = NULL;
		do {
			for (int i = 0; i < 2 && !f; i++) if (!is_config(f = join(c, d, "/", names[i]))) f = NULL;
		} while (!f && !(c->root && !strcmp(c->root, d)) && go_up(d));
		if (f) {
			char *real = c->root ? resolved(c, f) : NULL;
			if (real && !under(c->root, real)) { say(c, "%s:1:1: config: a link that leaves --config-root\n", shown_name(c, f)); return -1; }
			if (!(c->used = load(c, f, d, shown_name(c, f), NULL, 0, 0))) return -1;
		}
	}
	apply(c, c->defaults);
	int ec = c->editorconfig, said = 0;
	for (const File *f = c->used; f && !said; f = f->base) if (f->editorconfig >= 0) said = 1, ec |= f->editorconfig;
	if (ec && inside && abs && ec_apply(c, abs, dir, c->used && c->used->root ? c->used->dir : NULL)) return -1;
	if (c->used) apply_file(c, c->used, abs, force);
	apply(c, c->flags);
	return finish(c, base, out);
}
int cfg_resolve(Cfg *c, const char *path, const BmOptions *base, CfgOptions *out) { return resolve(c, path, base, out, NULL); }

int cfg_flags_only(Cfg *c, const BmOptions *base, CfgOptions *out)
{
	int d = nopts() + S_DIALECT, t = nopts() + S_TEMPLATE;
	memset(c->v, 0, sizeof c->v);
	apply(c, c->defaults), apply(c, c->flags);
	const Setting *vd = c->v[d], *vt = c->v[t];
	memset(c->v, 0, sizeof c->v);
	c->v[d] = vd, c->v[t] = vt;
	return finish(c, base, out);
}

static int selftest(const CfgOptions *o, unsigned long long *last)
{
	BmOptions opt = cfg_options(o);
	unsigned long long id = bm_style_id(&opt) * 31 + (unsigned)opt.dialect;
	if (id == *last) return 0;
	*last = id;
	int r = bm_style_selftest(&opt);
	if (r) fprintf(stderr, "bombus: config: the library cannot hold to this style (style %016llx): please report it\n", bm_style_id(&opt));
	return r ? -1 : 0;
}
int cfg_check(Cfg *c, const char *path, const BmOptions *base, const char *name, int quiet)
{
	CfgOptions o;
	unsigned long long last = 0;
	if (resolve(c, path, base, &o, NULL) || selftest(&o, &last)) return -1;
	File *used = c->used;
	/* the overrides that are not for this file: their keys go together too */
	for (File *f = used; f; f = f->base) {
		if (f->checked) continue;
		f->checked = 1;
		for (const Scope *s = f->overrides; s; s = s->next) if (resolve(c, path, base, &o, s) || selftest(&o, &last)) return -1;
	}
	if (!quiet) printf("%s: ok (%s)\n", name, used ? used->shown : "no configuration file");
	return 0;
}

/* ---- reports ---- */

static int is_number(const char *s) { return *s && !s[strspn(s, "0123456789")]; }
static void toml_value(const char *v)
{
	if (is_number(v) || !strcmp(v, "true") || !strcmp(v, "false")) fputs(v, stdout);
	else printf("\"%s\"", v);
}
static void json_value(const BmOptionInfo *o, const char *v) { if (o->kind == BM_KIND_INT) fputs(v, stdout); else json_string(stdout, v); }
static void source(const Setting *s, char *b, size_t n)
{
	if (!s) snprintf(b, n, "preset");
	else if (s->file) snprintf(b, n, "%s:%zu", s->file, s->line);
	else snprintf(b, n, "%s", s->flag);
}
static void print_line(const char *k, const char *v, const char *src)
{
	printf("%s = ", k);
	toml_value(v);
	fputs("  # ", stdout);
	comment_text(src);
}

void cfg_print(Cfg *c, const CfgOptions *co, const char *name, int json)
{
	BmOptions o = cfg_options(co);
	BmOptionInfo inf;
	int n = nopts();
	static char src[8192];
	char val[S_EXTRA][16], v[24];
	for (int i = 0; i < S_EXTRA; i++) strcpy(val[i], c->v[n + i] ? c->v[n + i]->value : extra[i].preset);
	if (c->unit_tab) bm_style_get(&o, (size_t)slot_of("indent.width"), val[S_TAB_WIDTH], sizeof val[0]);
	if (json) {
		fputs("{\"options\":{", stdout);
		for (int i = 0; i < n; i++) {
			bm_option_info((size_t)i, &inf);
			bm_style_get(&o, (size_t)i, v, sizeof v);
			source(c->v[i], src, sizeof src);
			printf("%s\"%s\":{\"value\":", i ? "," : "", inf.key);
			json_value(&inf, v);
			fputs(",\"source\":", stdout);
			json_string(stdout, src);
			putchar('}');
		}
		printf("},\"dialect\":\"%s\",\"template\":%s,\"tab-width\":%s,\"sources\":{", val[S_DIALECT], val[S_TEMPLATE], val[S_TAB_WIDTH]);
		for (int i = 0; i < S_EXTRA; i++) {
			source(c->v[n + i], src, sizeof src);
			printf("%s\"%s\":", i ? "," : "", extra[i].key);
			json_string(stdout, i == S_TAB_WIDTH && c->unit_tab ? "indent.width" : src);
		}
		fputs("},\"files\":[", stdout);
		int k = 0;
		for (const File *f = c->used; f; f = f->base) { if (k++) putchar(','); json_string(stdout, f->path); }
		for (size_t i = 0; i < c->nused_ec; i++) { if (k++) putchar(','); json_string(stdout, c->used_ec[i]->path); }
		printf("],\"style\":\"%016llx\"}\n", bm_style_id(&o));
		return;
	}
	fputs("# the options", stdout);
	if (name) fputs(" for ", stdout), comment_text(name);
	printf(" (style %016llx), each with where it comes from\n", bm_style_id(&o));
	fputs("version = 1\n", stdout);
	for (int i = 0; i < S_EXTRA; i++) {
		if (i == S_TAB_WIDTH && c->unit_tab) { puts("# tab-width: that of indent.width, with indent.style = \"tab\""); continue; }
		source(c->v[n + i], src, sizeof src);
		print_line(extra[i].key, val[i], src);
		putchar('\n');
	}
	for (int i = 0; i < n; i++) {
		bm_option_info((size_t)i, &inf);
		bm_style_get(&o, (size_t)i, v, sizeof v);
		source(c->v[i], src, sizeof src);
		print_line(inf.key, v, src);
		/* the severity of a T-SQL rule in another dialect */
		if (strcmp(v, c->v[i] ? c->v[i]->value : inf.preset)) fputs(", off in this dialect", stdout);
		putchar('\n');
	}
}

static void rule_line(int r)
{
	BmOptionInfo o;
	char b[256];
	const char *name = bm_rule_name(r);
	int sev = bm_rule_severity(NULL, r), any = 0;
	size_t n = strlen(name);
	printf("%s: a rule (%s), severity %s\n  %s\n", name, r < BM_WHITESPACE ? "a problem" : bm_rule_is_lint(r) ? "lint: only the author can change it" : "layout: the formatter changes it", cfg_severity_name(sev), bm_rule_doc(r));
	for (int i = 0; i < nopts(); i++) {   /* lint.long and lint.long-limit */
		bm_option_info((size_t)i, &o);
		if (strncmp(o.key, "lint.", 5) || strncmp(o.key + 5, name, n) || (o.key[5 + n] && o.key[5 + n] != '-')) continue;
		printf("  %s: %s (default %s)\n", o.key, slot_values(i, b, sizeof b), o.preset);
		any = 1;
	}
	if (!any) puts("  always reported");
}
int cfg_explain(const char *name)
{
	BmOptionInfo o;
	char b[256];
	int slot = slot_of(name), found = 0;
	for (int r = 1; r < BM_RULE_COUNT; r++) if (!strcmp(bm_rule_name(r), name)) rule_line(r), found = 1;
	if (slot >= nopts()) {
		const int i = slot - nopts();
		printf("%s: a key of bombus.toml\n  %s\n  values: %s\n  default: %s\n", name, extra[i].doc, extra[i].values, extra[i].preset);
		return 0;
	}
	if (slot >= 0) {
		bm_option_info((size_t)slot, &o);
		printf("%s: an option (%s%s)\n  %s\n  values: %s\n  default: %s\n", name, o.layout ? "changes the formatted text" : "changes only the findings",
		       o.advanced ? ", advanced" : "", o.doc, slot_values(slot, b, sizeof b), o.preset);
		if (!strncmp(name, "lint.", 5)) for (int r = 1; r < BM_RULE_COUNT; r++) if (!strcmp(bm_rule_name(r), name + 5)) printf("  the rule: %s\n", bm_rule_doc(r));
		return 0;
	}
	for (int i = 0; i < NFILE_KEYS; i++) if (!strcmp(file_keys[i].key, name)) { printf("%s: a key of bombus.toml\n  %s\n", name, file_keys[i].doc); return 0; }
	if (found) return 0;
	const char *n = nearest(name, 1, 1);
	if (n) fprintf(stderr, "bombus: --explain: no rule or option %s; did you mean %s?\n", name, n);
	else fprintf(stderr, "bombus: --explain: no rule or option %s (--list-options and --list-rules list them)\n", name);
	return -1;
}

void cfg_list_options(int json)
{
	BmOptionInfo o;
	char b[256];
	int n = nopts();
	if (json) {
		putchar('[');
		for (int i = 0; i < n; i++) {
			bm_option_info((size_t)i, &o);
			printf("%s\n{\"key\":\"%s\",\"doc\":", i ? "," : "", o.key);
			json_string(stdout, o.doc);
			if (o.kind == BM_KIND_INT) printf(",\"kind\":\"int\",\"min\":%d,\"max\":%d", o.min, o.max);
			else {
				fputs(",\"kind\":\"enum\",\"values\":[", stdout);
				for (int k = 0; o.values[k]; k++) printf("%s\"%s\"", k ? "," : "", o.values[k]);
				putchar(']');
			}
			fputs(",\"default\":", stdout);
			json_value(&o, o.preset);
			printf(",\"layout\":%s,\"advanced\":%s}", o.layout ? "true" : "false", o.advanced ? "true" : "false");
		}
		puts("\n]");
		return;
	}
	for (int adv = 0; adv < 2; adv++) {
		printf("%s%-26s %-10s %s\n", adv ? "\n" : "", adv ? "ADVANCED" : "OPTION", "DEFAULT", "VALUES; MEANING");
		for (int i = 0; i < S_EXTRA && !adv; i++) printf("%-26s %-10s %s\n%38s%s\n", extra[i].key, extra[i].preset, extra[i].values, "", extra[i].doc);
		for (int i = 0; i < n; i++) {
			bm_option_info((size_t)i, &o);
			if (o.advanced == adv) printf("%-26s %-10s %s\n%38s%s\n", o.key, o.preset, slot_values(i, b, sizeof b), "", o.doc);
		}
	}
}
void cfg_list_rules(int json)
{
	if (json) putchar('[');
	else printf("%-11s %-8s %-9s %s\n", "RULE", "KIND", "SEVERITY", "MEANING");
	for (int r = 1; r < BM_RULE_COUNT; r++) {
		const char *sev = cfg_severity_name(bm_rule_severity(NULL, r));
		if (json) {
			printf("%s\n{\"name\":\"%s\",\"doc\":", r > 1 ? "," : "", bm_rule_name(r));
			json_string(stdout, bm_rule_doc(r));
			printf(",\"lint\":%s,\"severity\":\"%s\"}", bm_rule_is_lint(r) ? "true" : "false", sev);
		} else printf("%-11s %-8s %-9s %s\n", bm_rule_name(r), r < BM_WHITESPACE ? "problem" : bm_rule_is_lint(r) ? "lint" : "layout", sev, bm_rule_doc(r));
	}
	if (json) puts("\n]");
}

static void evidence(const BmShown *s, char *b, size_t n)
{
	const char *p = s->places == 1 ? "place" : "places";
	switch (s->how) {
	case BM_SHOWN_YES: snprintf(b, n, "%zu %s", s->places, p); break;
	case BM_SHOWN_MIXED: snprintf(b, n, "%zu %s, %zu against", s->places, p, s->against); break;
	case BM_SHOWN_GUESSED: snprintf(b, n, "not shown, guessed from the rest"); break;
	default: snprintf(b, n, "not shown");
	}
}
void cfg_print_inferred(const CfgOptions *co, const BmShown *shown, const BmInferStats *st, size_t nfiles, const CfgPlace *left, size_t nleft, size_t wrong, size_t lines, int json)
{
	static const char *const how[] = { "no", "guessed", "shown", "mixed" };
	BmOptions o = cfg_options(co);
	BmOptionInfo inf;
	char v[24], ev[96], b[256];
	int n = nopts(), any = 0;
	if (json) {
		fputs("{\"options\":{", stdout);
		for (int i = 0; i < n; i++) {
			bm_option_info((size_t)i, &inf);
			bm_style_get(&o, (size_t)i, v, sizeof v);
			printf("%s\"%s\":{\"value\":", i ? "," : "", inf.key);
			json_value(&inf, v);
			printf(",\"how\":\"%s\",\"places\":%zu,\"against\":%zu,\"default\":%s}", how[shown[i].how & 3], shown[i].places, shown[i].against, !strcmp(v, inf.preset) ? "true" : "false");
		}
		printf("},\"findings\":%zu,\"presetFindings\":%zu,\"skipped\":%zu,\"tokens\":%zu,\"linesLeft\":%zu,\"lines\":%zu,\"left\":[", st->findings, st->preset_findings, st->skipped, st->tokens, wrong, lines);
		for (size_t i = 0; i < nleft; i++) {
			fputs(i ? ",{\"file\":" : "{\"file\":", stdout);
			json_string(stdout, left[i].file);
			printf(",\"line\":%zu,\"column\":%zu,\"rule\":\"%s\",\"message\":", left[i].line, left[i].column, bm_rule_name(left[i].rule));
			json_string(stdout, left[i].msg);
			putchar('}');
		}
		puts("]}");
		return;
	}
	printf("# bombus.toml: a style derived from %zu example%s\n", nfiles, nfiles == 1 ? "" : "s");
	/* first how well it fits: with much left the style is one Bombus cannot write */
	if (!wrong) puts("# it writes the examples just as they are");
	else printf("# with it %zu of the %zu lines of the examples still change: %zu place%s that no option explains (the Bombus style: %zu)\n",
	            wrong, lines, st->findings, st->findings == 1 ? "" : "s", st->preset_findings);
	if (st->skipped) printf("# %zu statement%s not parse and show%s nothing\n", st->skipped, st->skipped == 1 ? " does" : "s do", st->skipped == 1 ? "s" : "");
	puts("version = 1");
	if (o.dialect != BM_TSQL) printf("dialect = \"%s\"\n", o.dialect == BM_DB2 ? "db2" : "pg");
	if (o.flags & BM_TEMPLATE) puts("template = true");
	puts("\n# where the examples differ from the Bombus style");
	for (int i = 0; i < n; i++) {
		bm_option_info((size_t)i, &inf);
		bm_style_get(&o, (size_t)i, v, sizeof v);
		/* a T-SQL rule is off in another dialect: that is not from the examples */
		if (!strcmp(v, inf.preset) || !strncmp(inf.key, "lint.", 5)) continue;
		evidence(&shown[i], ev, sizeof ev);
		print_line(inf.key, v, shown[i].how == BM_SHOWN_NO ? "not the Bombus style's, but another value fits as well" : ev);
		putchar('\n');
		any = 1;
	}
	if (!any) puts("# nowhere");
	for (int adv = 0; adv < 2; adv++) {
		puts(adv ? "\n# advanced" : "\n# the other options, as in the Bombus style: remove the # before a key to change it");
		for (int i = 0; i < n; i++) {
			bm_option_info((size_t)i, &inf);
			bm_style_get(&o, (size_t)i, v, sizeof v);
			if (inf.advanced != adv || (strcmp(v, inf.preset) && strncmp(inf.key, "lint.", 5)) || !strcmp(inf.key, "preset")) continue;
			evidence(&shown[i], ev, sizeof ev);
			printf("# %s: %s\n#", slot_values(i, b, sizeof b), inf.doc);
			if (inf.layout) print_line(inf.key, inf.preset, ev);
			else printf("%s = ", inf.key), toml_value(inf.preset);   /* the examples are not asked about lint */
			putchar('\n');
		}
	}
}
