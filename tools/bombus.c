/* bombus: the command-line formatter and checker, for people, editors and
   LLMs. See usage() below; it is the documentation. */
#ifndef _WIN32
#define _XOPEN_SOURCE 700   /* realpath, fchmod, fsync */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <limits.h>
#include <unistd.h>
#endif
#include "bombus.h"
#include "config.h"

/* the release; build.sh checks it against the extension's package.json */
#define BM_VERSION "0.5.4"
static const char version_text[] = "bombus " BM_VERSION "\n";

static const char usage_text[] =
	"bombus: formats T-SQL, Db2 and PostgreSQL in the Bombus code style or in yours, and checks it.\n"
	"\n"
	"usage: bombus [-t] [--dialect D] [-w | --check] [--lint | --lint-error] [--json | --sarif] [-q] [--name NAME]\n"
	"               [--range A:Z | --lines A:Z] [--set KEY=VALUE] [FILE... | -]\n"
	"       bombus --infer FILE... > bombus.toml\n"
	"       bombus --print-config [FILE] | --config-check [FILE...]\n"
	"       bombus --explain NAME | --list-options | --list-rules\n"
	"       bombus --version | --help\n"
	"\n"
	"  FILE / -     the text to format; - or no FILE reads stdin. The formatted\n"
	"               text goes to stdout (one FILE), or back into each FILE (-w).\n"
	"  -w           write the formatted text back into each FILE (only when it changes)\n"
	"  --check      change nothing: report what is not in the style; exit 1 if any\n"
	"  --lint       also report what the formatter leaves to you (a line over 150\n"
	"               characters, capitals in a name, an OR without brackets, ...)\n"
	"  --lint-error --lint, and exit 1 when it finds something\n"
	"  --json       findings as one JSON object per line on stderr: file, line, column,\n"
	"               offset (with --check; bytes in the input), rule, lint, severity, message,\n"
	"               fix, have/want (indent)\n"
	"  --sarif      with --check: the findings as one SARIF 2.1.0 document on stdout (GitHub code\n"
	"               scanning, Azure DevOps); problems are errors, style findings warnings, lint notes,\n"
	"               unless the configuration gives the rule another severity\n"
	"  -t           the text is a code-generator template ([PARAM] placeholders)\n"
	"  --dialect D  the SQL dialect: tsql (default), db2 (Db2 for i SQL PL) or pg\n"
	"               (PostgreSQL); the style is the T-SQL one wherever they agree\n"
	"  --today D    the date (YYYYMMDD) the version lint judges by (default: today), so a build or\n"
	"               a test gives the same findings on any day\n"
	"  --tab-width N  the columns a tab advances to the next multiple of (default 4, 1 to 16)\n"
	"  --max-nesting N  statements nested deeper are kept as written (default 400, at most 5000)\n"
	"  --max-bytes N  refuse a text larger than N bytes (exit 2, file unchanged)\n"
	"  -q           no findings on stderr\n"
	"  --name NAME  the name stdin's findings carry (default <stdin>)\n"
	"  --range A:Z  format only the tokens that start in bytes [A, Z) of the text (an\n"
	"               editor's selection); the rest of the text stays as it is. No\n"
	"               findings (use --check); not for Markdown\n"
	"  --lines A:Z  the same by line numbers (from 1, inclusive): format only the code on\n"
	"               lines A to Z\n"
	"\n"
	"your own style, from examples:\n"
	"  --infer      derive the style from the FILEs, texts that are formatted as you like them, and\n"
	"               print it as a bombus.toml: the options that differ from the Bombus style, with how\n"
	"               many places in the examples show each, then all the others behind a #, to tweak.\n"
	"               The first places it cannot explain go to stderr (not with -q). With --json one\n"
	"               JSON object. Reads no configuration, but honors --dialect and -t.\n"
	"\n"
	"configuration: the bombus.toml or .bombus.toml nearest to FILE, in its directory or one above\n"
	"(for stdin: the current directory):\n"
	"  --config FILE         use this file, search for none\n"
	"  --no-config           use no configuration file\n"
	"  --config-root DIR     the search and extends never leave DIR\n"
	"  --stdin-filepath PATH the path stdin's text is searched for and matched by (--name is what\n"
	"                        its findings carry)\n"
	"  --set KEY=VALUE       an option, over the file (repeat it for more): --set keyword-case=upper\n"
	"  --default KEY=VALUE   an option, under the file (for an editor's own settings)\n"
	"  --editorconfig        also read indent_style, indent_size, tab_width, end_of_line,\n"
	"                        insert_final_newline and max_line_length (as lint.long-limit) of\n"
	"                        .editorconfig, under the file; a value Bombus has no equal for is left out\n"
	"  --print-config [FILE] the options for FILE as a bombus.toml, each with where it comes from;\n"
	"                        with --json one JSON object\n"
	"  --config-check        check the configuration of each FILE (or of the current directory)\n"
	"  --list-options        every option with its values and default; with --json an array\n"
	"  --list-rules          every rule a finding can name; with --json an array\n"
	"  --explain NAME        a rule or an option\n"
	"\n"
	"bombus.toml is TOML; an option's key is that of --list-options, as indent.width = 2 or width = 2\n"
	"under [indent]. Next to the options:\n"
	"  version = 1           the version of the file's format\n"
	"  dialect, template, tab-width   as the flags: \"pg\", true, 8\n"
	"  extends = \"../bombus.toml\"     the options of another file hold where this one says nothing\n"
	"  root = true           nothing above this directory is looked at\n"
	"  editorconfig = true   as --editorconfig\n"
	"  [[overrides]]         options for some files; later ones win:\n"
	"  files = [\"old/**\", \"*.tpl.sql\"]  * and ? stay in a directory, ** does not; a pattern without\n"
	"                        a slash is for the name in any directory, one with a slash is relative\n"
	"                        to the bombus.toml\n"
	"What wins, highest first: --set and the flags; the file (its overrides over its own keys, those\n"
	"over what it extends); .editorconfig; --default; the Bombus style. A mistake in the file is told\n"
	"as FILE:LINE:COLUMN: config: MESSAGE, with exit 2 and nothing formatted. A lint rule whose\n"
	"severity is set to error is reported without --lint too, and makes --check exit 1.\n"
	"\n"
	"Markdown: when the text has fence lines (```), only the SQL inside ```sql, ```tsql,\n"
	"```t-sql, ```mssql and untagged ``` blocks is formatted or checked; the rest stays.\n"
	"\n"
	"Findings go to stderr as  FILE:LINE:COLUMN: RULE: MESSAGE; fix: WHAT TO DO  (line and column from 1,\n"
	"in the formatted text when formatting, in the input with --check). The formatter\n"
	"changes only whitespace, line breaks and the case of keywords and built-ins; it\n"
	"verifies every result (same tokens, same syntax tree, formatting it again changes\n"
	"nothing). A statement it cannot format safely is kept as written, with a finding\n"
	"of rule \"format\" that says why.\n"
	"\n"
	"exit: 0 done (formatted, or in the style with --check); 1 --check found something\n"
	"not in the style, or a statement was kept as written; 2 usage, configuration or file error.\n"
	"\n"
	"examples:\n"
	"  bombus proc.sql > proc.formatted.sql\n"
	"  bombus -w *.sql\n"
	"  bombus --check --lint proc.sql\n"
	"  bombus --infer good1.sql good2.sql > bombus.toml\n"
	"  bombus --set keyword-case=upper --set indent.width=2 proc.sql\n"
	"  cat template.sql | bombus -t - \n";

static int too_big;
static const char **g_files;
static Cfg *g_cfg;
static CfgOptions *g_options;
static char *read_all(FILE *f, size_t *n, size_t max)
{
	size_t cap = 1 << 16, len = 0;
	char *b = malloc(cap);
	if (!b) return NULL;
	for (;;) {
		if (len == cap) {
			char *nb = realloc(b, cap *= 2);
			if (!nb) { free(b); return NULL; }
			b = nb;
		}
		size_t k = fread(b + len, 1, cap - len, f);
		len += k;
		if (max && len > max) { too_big = 1; free(b); return NULL; }
		if (k == 0) break;
	}
	if (ferror(f)) { free(b); return NULL; }
	*n = len;
	return b;
}

typedef struct { char *b; size_t n, cap; } Buf;
static int put(Buf *o, const char *s, size_t n)
{
	if (o->n + n > o->cap) {
		size_t cap = (o->n + n) * 2 + 64;
		char *nb = realloc(o->b, cap);
		if (!nb) return -1;
		o->b = nb, o->cap = cap;
	}
	if (n) memcpy(o->b + o->n, s, n);
	o->n += n;
	return 0;
}

/* --infer: the SQL of the examples (a Markdown text has one per block), each a copy */
typedef struct { const char *name; char *src; size_t n, line0, base; } Example;
typedef struct { Example *e; size_t n, cap; } Examples;

typedef struct {
	BmOptions opt;          /* the options of the text at hand */
	int sev[BM_RULE_COUNT], preset_sev[BM_RULE_COUNT];   /* under them, and in the Bombus style */
	Examples *examples;     /* --infer: collect the texts here, do nothing with them */
	int check, lint, lint_error, json, sarif, quiet, status, range;
	size_t ra, rz;          /* --range: bytes */
	size_t la, lz;          /* --lines: from, to (1-based, inclusive); 0 = not given */
	size_t base;            /* the offset of the piece being checked in its file (Markdown) */
	const char *name;
} Run;

/* --sarif: the results of every file, collected as JSON text, written as one document at the end */
static Buf g_sarif;
static size_t g_sarif_n;
static int g_sarif_oom;
static void sput(const char *s) { if (put(&g_sarif, s, strlen(s))) g_sarif_oom = 1; }
static void sjson(const char *s)
{
	char t[8];
	sput("\"");
	for (; *s; s++) {
		unsigned char c = (unsigned char)*s;
		if (c == '"' || c == '\\') { t[0] = '\\', t[1] = (char)c, t[2] = 0; }
		else if (c == '\n') strcpy(t, "\\n");
		else if (c == '\t') strcpy(t, "\\t");
		else if (c == '\r') strcpy(t, "\\r");
		else if (c < 0x20) snprintf(t, sizeof t, "\\u%04x", c);
		else { t[0] = (char)c, t[1] = 0; }
		sput(t);
	}
	sput("\"");
}
/* a file name as a URI reference: forward slashes, the characters a URI does not allow percent-encoded */
static void suri(const char *s)
{
	char t[8];
	sput("\"");
	if (((s[0] | 32) >= 'a' && (s[0] | 32) <= 'z') && s[1] == ':') sput("file:///");   /* a Windows drive path */
	for (; *s; s++) {
		unsigned char c = (unsigned char)*s;
		if (c == '\\') strcpy(t, "/");
		else if (c <= 0x20 || c == 0x7f || strchr("%#?<>[]{}|^`\"", c)) snprintf(t, sizeof t, "%%%02X", c);
		else { t[0] = (char)c, t[1] = 0; }
		sput(t);
	}
	sput("\"");
}
static const char *sarif_level(int rule) { return bm_rule_is_lint(rule) ? "note" : rule < BM_WHITESPACE ? "error" : "warning"; }
/* the level of a finding: a severity the configuration changed counts */
static const char *finding_level(const Run *r, int rule)
{
	static const char *const levels[] = { "none", "note", "warning", "error" };
	return r->sev[rule] == r->preset_sev[rule] ? sarif_level(rule) : levels[(r->sev[rule] - 1) & 3];
}
static void sarif_result(const Run *r, size_t line, size_t col, const BmFinding *f)
{
	char t[160];
	sput(g_sarif_n++ ? ",\n" : "\n");
	snprintf(t, sizeof t, "{\"ruleId\":\"%s\",\"level\":\"%s\",\"message\":{\"text\":", bm_rule_name(f->rule), finding_level(r, f->rule));
	sput(t);
	size_t cap = strlen(f->msg) + (f->fix ? strlen(f->fix) : 0) + 96;
	char *m = malloc(cap);
	if (!m) { g_sarif_oom = 1; return; }
	if (f->rule == BM_INDENT && f->want >= 0) snprintf(m, cap, "indented %d, should be %d: %s", f->have, f->want, f->msg);
	else if (f->rule == BM_LONG && f->have >= 0) snprintf(m, cap, "%s (%d)", f->msg, f->have);
	else snprintf(m, cap, "%s", f->msg);
	if (f->fix) { size_t l = strlen(m); snprintf(m + l, cap - l, "; fix: %s", f->fix); }
	sjson(m);
	free(m);
	sput("},\"locations\":[{\"physicalLocation\":{\"artifactLocation\":{\"uri\":");
	suri(r->name);
	snprintf(t, sizeof t, "},\"region\":{\"startLine\":%zu,\"startColumn\":%zu}}}]}", line, col);
	sput(t);
}
/* the whole SARIF 2.1.0 document: the rules of the library, then the results */
static int sarif_write(void)
{
	char t[256];
	fputs("{\"$schema\":\"https://json.schemastore.org/sarif-2.1.0.json\",\"version\":\"2.1.0\",\"runs\":[{\"tool\":{\"driver\":{\"name\":\"Bombus\",\"version\":", stdout);
	snprintf(t, sizeof t, "\"%s\",\"rules\":[", bm_version());
	fputs(t, stdout);
	for (int k = 1; k < BM_RULE_COUNT; k++) {
		snprintf(t, sizeof t, "%s{\"id\":\"%s\",\"defaultConfiguration\":{\"level\":\"%s\"}}", k > 1 ? "," : "", bm_rule_name(k), sarif_level(k));
		fputs(t, stdout);
	}
	fputs("]}},\"columnKind\":\"unicodeCodePoints\",\"results\":[", stdout);
	if (g_sarif.n && fwrite(g_sarif.b, 1, g_sarif.n, stdout) != g_sarif.n) return -1;
	fputs("\n]}]}\n", stdout);
	return fflush(stdout) == 0 ? 0 : -1;
}

/* the column of byte at, and its line (counted from line0) in *line; *pos, *line, *lstart as in print_finding */
static size_t column(const char *b, size_t line0, size_t base, size_t at, size_t *pos, size_t *line, size_t *lstart)
{
	if (at < *pos || *pos == 0) *pos = 0, *line = line0, *lstart = 0;
	for (; *pos < at; ++*pos) if (b[*pos] == '\n') ++*line, *lstart = *pos + 1;
	size_t col = 1;
	size_t j0 = *lstart == 0 && base == 0 && at >= 3 && !memcmp(b, "\xEF\xBB\xBF", 3) ? 3 : *lstart;   /* a byte order mark is no column */
	for (size_t j = j0; j < at; j++) col += ((unsigned char)b[j] & 0xC0) != 0x80;
	return col;
}

/* path:line:col: rule: message, the line counted from line0 (a piece of a
   larger text); *pos, *line, *lstart carry the scan between findings in
   text order. With --json one JSON object per line instead */
static void print_finding(const Run *r, const char *b, size_t line0, const BmFinding *f, size_t *pos, size_t *line, size_t *lstart)
{
	const char *name = r->name;
	size_t col = column(b, line0, r->base, f->at, pos, line, lstart);
	if (r->sarif) { sarif_result(r, *line, col, f); return; }
	if (r->json) {
		fputs("{\"file\":", stderr);
		json_string(stderr, name);
		fprintf(stderr, ",\"line\":%zu,\"column\":%zu", *line, col);
		if (r->check) fprintf(stderr, ",\"offset\":%zu", r->base + f->at);
		fprintf(stderr, ",\"rule\":\"%s\",\"lint\":%s,\"severity\":\"%s\",\"message\":", bm_rule_name(f->rule), bm_rule_is_lint(f->rule) ? "true" : "false", cfg_severity_name(r->sev[f->rule]));
		json_string(stderr, f->msg);
		if (f->fix) { fputs(",\"fix\":", stderr); json_string(stderr, f->fix); }
		if (f->rule == BM_INDENT && f->want >= 0) fprintf(stderr, ",\"have\":%d,\"want\":%d", f->have, f->want);
		fputs("}\n", stderr);
		return;
	}
	fprintf(stderr, "%s:%zu:%zu: %s: ", name, *line, col, bm_rule_name(f->rule));
	if (f->rule == BM_INDENT && f->want >= 0) fprintf(stderr, "indented %d, should be %d: %s", f->have, f->want, f->msg);
	else if (f->rule == BM_LONG && f->have >= 0) fprintf(stderr, "%s (%d)", f->msg, f->have);
	else fputs(f->msg, stderr);
	if (f->fix) fprintf(stderr, "; fix: %s", f->fix);
	fputc('\n', stderr);
}

/* the findings worth showing: problems always, lint with --lint or when its severity is error */
static int shown(const Run *r, const BmFinding *f) { return r->lint || !bm_rule_is_lint(f->rule) || r->sev[f->rule] == BMS_ERROR; }

/* writes s to path through a temporary file next to it: the file is replaced only by a complete,
   flushed copy; a symbolic link is written through (POSIX), the permissions are kept, and a file
   that is already there under the temporary name is never touched */
static int write_file(const char *path, const char *s, size_t n)
{
	static unsigned seq;
	char *real = NULL;
#ifndef _WIN32
	real = realpath(path, NULL);   /* the file a link points to */
	if (real) path = real;
	struct stat st;
	int have_st = stat(path, &st) == 0;
	if (have_st && !S_ISREG(st.st_mode)) { free(real); errno = EINVAL; return -1; }
#endif
	size_t pl = strlen(path);
	char *tmp = malloc(pl + 48);
	if (!tmp) { free(real); return -1; }
	int fd = -1;
#ifdef _WIN32
	wchar_t *wtmp = NULL, *wpath = path_wide(path);
	if (!wpath) { free(tmp); return -1; }
#endif
	for (int tries = 0; tries < 100 && fd < 0; tries++) {
#ifdef _WIN32
		unsigned pid = (unsigned)GetCurrentProcessId();
#else
		unsigned pid = (unsigned)getpid();
#endif
		snprintf(tmp, pl + 48, "%s.bombus-%u-%u.tmp", path, pid, seq++);
#ifdef _WIN32
		free(wtmp);
		if (!(wtmp = path_wide(tmp))) break;
		fd = _wopen(wtmp, _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE);
#else
		fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, have_st ? (st.st_mode & 0777) : 0666);
#endif
		if (fd < 0 && errno != EEXIST) break;
	}
	if (fd < 0) {
		int e = errno;
#ifdef _WIN32
		free(wtmp), free(wpath);
#endif
		free(tmp), free(real);
		errno = e;
		return -1;
	}
	int ok = 1;
	for (size_t at = 0; ok && at < n; ) {
#ifdef _WIN32
		int k = _write(fd, s + at, (unsigned)(n - at > 1u << 20 ? 1u << 20 : n - at));
#else
		ssize_t k = write(fd, s + at, n - at);
#endif
		if (k <= 0) ok = 0; else at += (size_t)k;
	}
#ifdef _WIN32
	ok = ok && _commit(fd) == 0;
	ok = (_close(fd) == 0) && ok;
	ok = ok && MoveFileExW(wtmp, wpath, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
#else
	if (ok && have_st) (void)fchmod(fd, st.st_mode & 07777);
	ok = ok && fsync(fd) == 0;
	ok = (close(fd) == 0) && ok;
	ok = ok && rename(tmp, path) == 0;
#endif
	int e = errno;
#ifdef _WIN32
	if (!ok) _wremove(wtmp);
	free(wtmp), free(wpath);
#else
	if (!ok) remove(tmp);
#endif
	free(tmp);
	free(real);
	errno = e;
	return ok ? 0 : -1;
}


static size_t lines_in(const char *s, size_t n)
{
	size_t k = 0;
	for (size_t i = 0; i < n; i++) k += s[i] == '\n';
	return k;
}

static int add_example(const Run *r, const char *src, size_t n, size_t line0)
{
	Examples *x = r->examples;
	if (x->n == x->cap) {
		size_t cap = x->cap ? x->cap * 2 : 16;
		Example *e = realloc(x->e, cap * sizeof *e);
		if (!e) return -1;
		x->e = e, x->cap = cap;
	}
	char *s = malloc(n + 1);
	if (!s) return -1;
	if (n) memcpy(s, src, n);
	s[n] = 0;
	x->e[x->n++] = (Example){ r->name, s, n, line0, r->base };
	return 0;
}

/* formats (into out) or checks one piece of SQL; line0: its first line's
   number in the whole text (the output's when formatting); -1 out of memory */
static int piece(Run *r, const char *src, size_t n, size_t line0, Buf *out)
{
	BmFinding *fs;
	size_t nf, pos = 0, line = line0, lstart = 0;
	if (r->examples) return add_example(r, src, n, line0);
	if (r->check) {
		if (bm_check(src, n, &r->opt, &fs, &nf, NULL) < 0) return -1;
		for (size_t k = 0; k < nf; k++) {
			if ((!bm_rule_is_lint(fs[k].rule) || r->lint_error || r->sev[fs[k].rule] == BMS_ERROR) && r->status < 1) r->status = 1;
			if (!r->quiet && shown(r, &fs[k])) print_finding(r, src, line0, &fs[k], &pos, &line, &lstart);
		}
	} else {
		char *o;
		size_t on;
		if (bm_format(src, n, &r->opt, &o, &on, &fs, &nf) < 0) return -1;
		int bad = 0;
		size_t ra = 0, rz = 0, oa = 0, oz = on;   /* --range: the edit, in the input and in the formatted text */
		if (r->range) {
			ra = r->ra < n ? r->ra : n, rz = r->rz < n ? r->rz : n;
			bad = bm_edit(src, n, o, on, &r->opt, &ra, &rz, &oa, &oz);
		}
		for (size_t k = 0; k < nf && !bad; k++) {
			/* kept as written: unparsed, unclosed, or the formatter gave up; with a range only those inside it count
			   (the formatter's findings are in the output: by the edit; the parse problems below: by the input) */
			if (fs[k].rule < BM_WHITESPACE && r->status < 1 && (!r->range || (fs[k].rule == BM_FORMAT && fs[k].at >= oa && fs[k].at <= oz))) r->status = 1;
			if (!r->quiet && !r->range && shown(r, &fs[k])) print_finding(r, o, line0, &fs[k], &pos, &line, &lstart);
		}
		if (r->range && !bad && r->status < 1) {   /* a statement in the range that does not parse */
			BmFinding *cs;
			size_t cn;
			size_t qa = r->ra < n ? r->ra : n, qz = r->rz < n ? r->rz : n;
			if (bm_check(src, n, &r->opt, &cs, &cn, NULL) == 0) {
				for (size_t k = 0; k < cn; k++) if (cs[k].rule < BM_WHITESPACE && cs[k].at >= qa && cs[k].at < qz) { r->status = 1; break; }
				bm_free_findings(NULL, cs);
			}
		}
		if (r->range) bad = bad || put(out, src, ra) || put(out, o + oa, oz - oa) || put(out, src + rz, n - rz);
		else bad = put(out, o, on);
		bm_free_text(NULL, o);
		if (bad) { bm_free_findings(NULL, fs); return -1; }
	}
	bm_free_findings(NULL, fs);
	return 0;
}

/* the length of the line at s[i], with its line break */
static size_t line_len(const char *s, size_t n, size_t i)
{
	size_t e = i;
	while (e < n && s[e] != '\n') e++;
	return (e < n ? e + 1 : e) - i;
}
/* a fence line: 3 or more backticks at its start; their count, else 0 */
static size_t fence(const char *s, size_t n)
{
	size_t k = 0;
	while (k < n && s[k] == '`') k++;
	return k >= 3 ? k : 0;
}
/* the fence's info string names SQL, or nothing */
static int sql_info(const char *s, size_t n)
{
	size_t a = 0, z;
	while (a < n && (s[a] == ' ' || s[a] == '\t')) a++;
	for (z = a; z < n && s[z] != ' ' && s[z] != '\t' && s[z] != '\r' && s[z] != '\n' && s[z] != '{'; z++) ;
	if (z == a) return 1;
	static const char *const names[] = { "sql", "tsql", "t-sql", "mssql", "sqlserver" };
	for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
		size_t k = strlen(names[i]);
		if (z - a != k) continue;
		size_t j = 0;
		while (j < k && (s[a + j] | 0x20) == names[i][j]) j++;
		if (j == k) return 1;
	}
	return 0;
}

/* a text with Markdown fences: the SQL blocks as pieces, the rest as written */
static int markdown(Run *r, const char *src, size_t n, Buf *out)
{
	size_t i = 0;
	while (i < n) {
		size_t len = line_len(src, n, i), k = fence(src + i, len);
		if (!r->check && put(out, src + i, len)) return -1;
		i += len;
		if (!k) continue;
		/* a block: up to a line of at least k backticks and nothing else, or the end */
		int sql = sql_info(src + i - len + k, len - k);
		size_t a = i, z = n, after = n;
		while (i < n) {
			size_t l2 = line_len(src, n, i), k2 = fence(src + i, l2), j = k2;
			while (j < l2 && (src[i + j] == ' ' || src[i + j] == '\t' || src[i + j] == '\r' || src[i + j] == '\n')) j++;
			if (k2 >= k && j == l2) { z = i, after = i; break; }
			i += l2;
		}
		if (sql && z > a) {
			size_t line0 = 1 + lines_in(r->check ? src : out->b, r->check ? a : out->n);
			r->base = a;
			if (piece(r, src + a, z - a, line0, out)) return -1;
			r->base = 0;
		} else if (!r->check && put(out, src + a, z - a)) return -1;
		/* the closing fence, as written */
		i = after;
		if (i < n) {
			size_t l3 = line_len(src, n, i);
			if (!r->check && put(out, src + i, l3)) return -1;
			i += l3;
		}
	}
	return 0;
}

static int has_fence(const char *s, size_t n)
{
	for (size_t i = 0; i < n; i += line_len(s, n, i)) if (fence(s + i, n - i)) return 1;
	return 0;
}

/* the options of the text that comes next */
static void use_options(Run *r, const CfgOptions *o)
{
	r->opt = cfg_options(o);
	for (int k = 1; k < BM_RULE_COUNT; k++) r->sev[k] = bm_rule_severity(&r->opt, k);
}

/* --infer: the style of the examples on stdout, then what it leaves unexplained on stderr */
static int infer(Run *r, CfgOptions *o, const Examples *x, size_t nfiles)
{
	enum { LEFT = 50, SHOWN = 10 };
	CfgPlace left[LEFT];
	BmInferStats stats;
	size_t nleft = 0, count = bm_option_count();
	BmText *t = malloc((x->n + 1) * sizeof *t);
	BmShown *sh = malloc(count * sizeof *sh);
	if (!t || !sh) { free(t), free(sh); return BM_ENOMEM; }
	for (size_t i = 0; i < x->n; i++) t[i] = (BmText){ x->e[i].src, x->e[i].n };
	o->opt.tab_width = 0;   /* that is in the style, when it matters */
	int e = bm_infer(t, x->n, &o->opt, &o->style, sh, &stats);
	free(t);
	if (e || !stats.tokens) { free(sh); return e ? e : 1; }
	/* statements that do not parse show nothing: said whatever -q is, for the style then comes from the rest alone */
	if (stats.skipped) {
		size_t all = 0, failed = 0;
		for (size_t i = 0; i < x->n; i++) {
			BmStats ps;
			if (bm_parse_stats(x->e[i].src, x->e[i].n, &o->opt, &ps, NULL, NULL) == 0) all += ps.statements, failed += ps.failed;
		}
		fprintf(stderr, "bombus: %zu of the %zu statements in the examples %s not parse and show nothing; is --dialect right?\n", failed, all, all == 1 ? "does" : "do");
		if (failed >= all) { free(sh); return 2; }
	}
	use_options(r, o);
	size_t wrong = 0, lines = 0;   /* the lines with a place no option explains, of all */
	for (int say = 0; say < 1 + (!r->json && !r->quiet); say++) {   /* collect them; then, the style printed, show the first */
		size_t k = 0;
		for (size_t i = 0; i < x->n && !e; i++) {
			const Example *ex = &x->e[i];
			BmFinding *fs;
			size_t nf, pos = 0, line = ex->line0, lstart = 0;
			if ((e = bm_check(ex->src, ex->n, &r->opt, &fs, &nf, NULL)) != 0) break;
			r->name = ex->name, r->base = ex->base;
			if (!say) {
				size_t upto = 0;   /* the start of the line after the last one counted */
				lines += lines_in(ex->src, ex->n) + (ex->n && ex->src[ex->n - 1] != '\n');
				for (size_t j = 0; j < nf; j++) {
					if (fs[j].rule < BM_WHITESPACE || bm_rule_is_lint(fs[j].rule) || (upto && fs[j].at < upto)) continue;
					wrong++;
					const char *nl = memchr(ex->src + fs[j].at, '\n', ex->n - fs[j].at);
					upto = nl ? (size_t)(nl - ex->src) + 1 : ex->n + 1;
				}
			}
			for (size_t j = 0; j < nf && k < LEFT; j++) {
				if (fs[j].rule < BM_WHITESPACE || bm_rule_is_lint(fs[j].rule)) continue;
				if (say) { if (k < SHOWN) print_finding(r, ex->src, ex->line0, &fs[j], &pos, &line, &lstart); }
				else {
					size_t col = column(ex->src, ex->line0, ex->base, fs[j].at, &pos, &line, &lstart);
					left[nleft++] = (CfgPlace){ ex->name, line, col, fs[j].rule, fs[j].msg };
				}
				k++;
			}
			bm_free_findings(NULL, fs);
		}
		if (e || say) break;
		cfg_print_inferred(o, sh, &stats, nfiles, left, nleft, wrong, lines, r->json);
		fflush(stdout);
		if (!r->json && !r->quiet && stats.findings)
			fprintf(stderr, "bombus: %zu place%s in the examples, on %zu of the %zu lines, that no option explains (the Bombus style: %zu); bombus will change them%s\n", stats.findings, stats.findings == 1 ? "" : "s", wrong, lines, stats.preset_findings, stats.findings > SHOWN ? "; the first of them:" : ":");
	}
	free(sh);
	return e;
}

static int cli(int argc, char **argv)
{
#ifdef _WIN32
	_setmode(_fileno(stdout), _O_BINARY);   /* the text's own line breaks */
	_setmode(_fileno(stdin), _O_BINARY);
#endif
	Run r = { .opt = BM_OPTIONS_INIT };
	r.name = "<stdin>";
	int in_place = 0, nfiles = 0;
	size_t maxbytes = 0;
	const char *stdin_name = "<stdin>";
	const char **files = calloc((size_t)argc + 1, sizeof *files);
	if (!files) return 2;
	g_files = files;
	Cfg *cfg = g_cfg = cfg_new();
	const char *config = NULL, *stdin_path = NULL, *explain = NULL;
	int no_config = 0, print_config = 0, config_check = 0, list_options = 0, list_rules = 0, infers = 0;
	int options = 1;   /* up to `--`: after it every argument is a file */
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (options && !strcmp(a, "--")) { options = 0; continue; }
		if (options && i + 1 >= argc && (!strcmp(a, "--dialect") || !strcmp(a, "--name") || !strcmp(a, "--range") || !strcmp(a, "--lines")
		                                  || !strcmp(a, "--max-bytes") || !strcmp(a, "--today") || !strcmp(a, "--tab-width") || !strcmp(a, "--max-nesting")
		                                  || !strcmp(a, "--config") || !strcmp(a, "--config-root") || !strcmp(a, "--stdin-filepath")
		                                  || !strcmp(a, "--set") || !strcmp(a, "--default") || !strcmp(a, "--explain"))) {
			fprintf(stderr, "bombus: %s needs a value\n", a);
			return 2;
		}
		if (!options) { files[nfiles++] = a; continue; }
		if (!strcmp(a, "-t") || !strcmp(a, "--template")) { if (cfg_flag(cfg, a, "template", "true")) return 2; }
		else if (!strcmp(a, "-w")) in_place = 1;
		else if (!strcmp(a, "--check")) r.check = 1;
		else if (!strcmp(a, "--lint")) r.lint = 1;
		else if (!strcmp(a, "--lint-error")) r.lint = r.lint_error = 1;
		else if (!strcmp(a, "--json")) r.json = 1;
		else if (!strcmp(a, "--sarif")) r.sarif = 1;
		else if (!strcmp(a, "--version")) { fputs(version_text, stdout); return 0; }
		else if (!strcmp(a, "-q")) r.quiet = 1;
		else if (!strcmp(a, "--dialect") && i + 1 < argc) {
			const char *d = argv[++i];
			if (!strcmp(d, "postgresql")) d = "pg";
			else if (!strcmp(d, "t-sql") || !strcmp(d, "mssql")) d = "tsql";
			if (strcmp(d, "db2") && strcmp(d, "pg") && strcmp(d, "tsql")) { fprintf(stderr, "bombus: --dialect is tsql, db2 or pg\n"); return 2; }
			if (cfg_flag(cfg, "--dialect", "dialect", d)) return 2;
		}
		else if (!strcmp(a, "--today") && i + 1 < argc) {
			char *e;
			r.opt.today = strtol(argv[++i], &e, 10);
			if (*e || r.opt.today < 19000101 || r.opt.today > 99991231) { fprintf(stderr, "bombus: --today wants YYYYMMDD\n"); return 2; }
		}
		else if (!strcmp(a, "--max-bytes") && i + 1 < argc) {
			char *e;
			maxbytes = (size_t)strtoull(argv[++i], &e, 10);
			if (*e || !maxbytes) { fprintf(stderr, "bombus: --max-bytes wants a positive number\n"); return 2; }
		}
		else if ((!strcmp(a, "--tab-width") || !strcmp(a, "--max-nesting")) && i + 1 < argc) {
			int tw = !strcmp(a, "--tab-width");
			char *e;
			unsigned long v = strtoul(argv[++i], &e, 10);
			if (*e || v < 1 || v > (tw ? 16UL : 5000UL)) { fprintf(stderr, "bombus: %s wants a number from 1 to %d\n", a, tw ? 16 : 5000); return 2; }
			char w[8];
			snprintf(w, sizeof w, "%lu", v);
			if (tw && cfg_flag(cfg, "--tab-width", "tab-width", w)) return 2;
			if (!tw) r.opt.max_nesting = (unsigned)v;
		}
		else if (!strcmp(a, "--config")) config = argv[++i];
		else if (!strcmp(a, "--no-config")) no_config = 1;
		else if (!strcmp(a, "--config-root")) { if (cfg_use_root(cfg, argv[++i])) return 2; }
		else if (!strcmp(a, "--stdin-filepath")) stdin_path = argv[++i];
		else if (!strcmp(a, "--set")) { if (cfg_assign(cfg, CFG_FLAG, a, argv[++i])) return 2; }
		else if (!strcmp(a, "--default")) { if (cfg_assign(cfg, CFG_DEFAULT, a, argv[++i])) return 2; }
		else if (!strcmp(a, "--editorconfig")) cfg_use_editorconfig(cfg);
		else if (!strcmp(a, "--print-config")) print_config = 1;
		else if (!strcmp(a, "--config-check")) config_check = 1;
		else if (!strcmp(a, "--list-options")) list_options = 1;
		else if (!strcmp(a, "--list-rules")) list_rules = 1;
		else if (!strcmp(a, "--explain")) explain = argv[++i];
		else if (!strcmp(a, "--infer")) infers = 1;
		else if (!strcmp(a, "--name") && i + 1 < argc) stdin_name = argv[++i];
		else if (!strcmp(a, "--range") && i + 1 < argc) {
			char *e;
			r.range = 1, r.ra = strtoull(argv[++i], &e, 10);
			if (*e != ':' || e[1] < '0' || e[1] > '9') { fprintf(stderr, "bombus: --range wants A:Z, byte offsets\n"); return 2; }
			r.rz = strtoull(e + 1, &e, 10);
			if (*e || r.rz < r.ra) { fprintf(stderr, "bombus: --range wants A:Z with A <= Z\n"); return 2; }
		}
		else if (!strcmp(a, "--lines") && i + 1 < argc) {
			char *e;
			r.la = strtoull(argv[++i], &e, 10);
			if (*e != ':' || e[1] < '0' || e[1] > '9') { fprintf(stderr, "bombus: --lines wants A:Z, line numbers from 1\n"); return 2; }
			r.lz = strtoull(e + 1, &e, 10);
			if (*e || r.la < 1 || r.lz < r.la) { fprintf(stderr, "bombus: --lines wants A:Z with 1 <= A <= Z\n"); return 2; }
		}
		else if (!strcmp(a, "-h") || !strcmp(a, "--help")) { fputs(usage_text, stdout); return 0; }
		else if (a[0] == '-' && a[1]) { fprintf(stderr, "bombus: unknown option %s (bombus --help lists the options)\n", a); return 2; }
		else files[nfiles++] = a;
	}
	int reports = print_config + config_check + list_options + list_rules + infers + (explain != NULL);
	if (reports > 1) { fprintf(stderr, "bombus: one of --infer, --print-config, --config-check, --explain, --list-options and --list-rules at a time\n"); return 2; }
	if (reports && (in_place || r.check || r.range || r.la || r.sarif)) { fprintf(stderr, "bombus: -w, --check, --sarif, --range and --lines are for formatting and checking, not for a report\n"); return 2; }
	if (config && no_config) { fprintf(stderr, "bombus: --config and --no-config do not go together\n"); return 2; }
	if (config || no_config) cfg_use_file(cfg, config);
	if (explain) return cfg_explain(explain) ? 2 : 0;
	if (list_options || list_rules) { if (list_options) cfg_list_options(r.json); else cfg_list_rules(r.json); return 0; }
	if (print_config && nfiles > 1) { fprintf(stderr, "bombus: --print-config is for one FILE\n"); return 2; }
	if (!nfiles) files[nfiles++] = "-";
	if (r.la && r.range) { fprintf(stderr, "bombus: --range and --lines do not go together\n"); return 2; }
	if (r.la) r.range = 1;
	if (r.range && (r.check || nfiles > 1)) { fprintf(stderr, "bombus: --range and --lines format one text, without --check\n"); return 2; }
	if (r.sarif && (!r.check || r.json)) { fprintf(stderr, "bombus: --sarif goes with --check, and not with --json\n"); return 2; }
	if (in_place && r.check) { fprintf(stderr, "bombus: -w and --check do not go together\n"); return 2; }
	if (!in_place && !r.check && !reports && nfiles > 1) { fprintf(stderr, "bombus: several files: use -w to write each back, or --check\n"); return 2; }
	/* the options of every text first: a mistake in a configuration, and nothing is formatted */
	CfgOptions *resolved = g_options = calloc((size_t)nfiles, sizeof *resolved);
	if (!resolved) { fprintf(stderr, "bombus: out of memory\n"); return 2; }
	int status = 0;
	for (int i = 0; i < nfiles; i++) {
		const char *path = strcmp(files[i], "-") ? files[i] : stdin_path;
		if (config_check) { if (cfg_check(cfg, path, &r.opt, path ? path : ".", r.quiet)) status = 2; }
		else if (infers ? cfg_flags_only(cfg, &r.opt, &resolved[i]) : cfg_resolve(cfg, path, &r.opt, &resolved[i])) return 2;
		if (print_config) { cfg_print(cfg, &resolved[i], path, r.json); return 0; }
	}
	if (config_check) return status;
	Examples examples = { 0 };
	if (infers) r.examples = &examples, r.check = 1;
	for (int i = 0; i < nfiles; i++) {
		const char *path = files[i];
		use_options(&r, &resolved[i]);
		BmOptions preset = BM_OPTIONS_INIT;
		preset.dialect = r.opt.dialect;
		for (int k = 1; k < BM_RULE_COUNT; k++) r.preset_sev[k] = bm_rule_severity(&preset, k);
		int from_stdin = !strcmp(path, "-");
		if (from_stdin && in_place) { fprintf(stderr, "bombus: -w needs a FILE, not stdin\n"); status = 2; continue; }
		r.name = from_stdin ? stdin_name : path;
		FILE *f = from_stdin ? stdin : path_open(path);
		if (!f) { perror(path); status = 2; continue; }
		size_t n = 0;
		too_big = 0;
		char *src = read_all(f, &n, maxbytes);
		if (!from_stdin) fclose(f);
		if (!src && too_big) { fprintf(stderr, "bombus: %s is larger than --max-bytes %zu; left unchanged\n", r.name, maxbytes); status = 2; continue; }
		if (!src) { fprintf(stderr, "bombus: cannot read %s\n", r.name); status = 2; continue; }
		if (r.la) {   /* --lines: the bytes of those lines */
			size_t ln = 1, at = 0;
			r.ra = r.rz = n;
			for (size_t k = 0; k <= n; k++) {
				if (ln == r.la && at == 0 && (k == 0 || src[k - 1] == '\n')) r.ra = k, at = 1;
				if (k < n && src[k] == '\n') { if (ln == r.lz) { r.rz = k + 1; break; } ln++; }
			}
			if (r.la > ln && at == 0) r.ra = n;
		}
		Buf out = { 0 };
		r.status = 0;
		int fenced = has_fence(src, n);
		if (fenced && r.range) { fprintf(stderr, "bombus: --range does not work on Markdown (%s)\n", r.name); free(src); status = 2; continue; }
		if ((fenced ? markdown(&r, src, n, &out) : piece(&r, src, n, 1, &out)) < 0) { fprintf(stderr, "bombus: out of memory\n"); return 2; }
		if (r.status > status) status = r.status;
		if (!r.check) {
			if (in_place) {
				if (n && !out.n) { fprintf(stderr, "bombus: %s: the result is empty; the file is left as it is\n", r.name); status = 2; }
				else if ((out.n != n || memcmp(out.b, src, n)) && write_file(path, out.b, out.n)) { perror(path); status = 2; }
			} else if (out.n && fwrite(out.b, 1, out.n, stdout) != out.n) { fprintf(stderr, "bombus: cannot write the result\n"); status = 2; }
		}
		free(out.b);
		free(src);
	}
	if (infers) {
		static const char *const why[] = { "", "out of memory", "the options are not valid", "the examples are 4 GiB or more" };
		int e = status ? 0 : infer(&r, &resolved[0], &examples, (size_t)nfiles);   /* a file that could not be read: no half of a style */
		if (e) fprintf(stderr, "bombus: --infer: %s\n", e > 0 ? "the examples hold no SQL" : e >= -3 ? why[-e] : "failed"), status = 2;
		for (size_t k = 0; k < examples.n; k++) free(examples.e[k].src);
		free(examples.e);
	}
	if (r.sarif) {
		if (g_sarif_oom) { fprintf(stderr, "bombus: out of memory\n"); return 2; }
		if (sarif_write()) { fprintf(stderr, "bombus: cannot write the result\n"); return 2; }
	}
	return status;
}

#ifdef _WIN32
/* the arguments in UTF-8 (path_wide), with * and ? expanded or not as the C library's own start does; they live as long
   as the process.  NULL: out of memory */
extern int _dowildcard;
typedef struct { int newmode; } StartInfo;   /* the C library has these two without a header */
int __cdecl __wgetmainargs(int *argc, wchar_t ***argv, wchar_t ***env, int wildcards, StartInfo *info);
static char **arguments(int *argc)
{
	wchar_t **w, **env;
	StartInfo si = { 0 };
	if (__wgetmainargs(argc, &w, &env, _dowildcard, &si)) return NULL;
	char **a = calloc((size_t)*argc + 1, sizeof *a);
	for (int i = 0; a && i < *argc; i++) {
		int n = WideCharToMultiByte(CP_UTF8, 0, w[i], -1, NULL, 0, NULL, NULL);
		if (n <= 0 || !(a[i] = malloc((size_t)n))) return NULL;
		WideCharToMultiByte(CP_UTF8, 0, w[i], -1, a[i], n, NULL, NULL);
	}
	return a;
}
#endif

int main(int argc, char **argv)
{
#ifdef _WIN32
	argv = arguments(&argc);
	if (!argv) { fputs("bombus: out of memory\n", stderr); return 2; }
#endif
	int r = cli(argc, argv);
	free(g_files);   /* every return of cli: no leak */
	free(g_options);
	cfg_free(g_cfg);
	free(g_sarif.b);
	return r;
}
