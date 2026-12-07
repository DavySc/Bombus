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

/* the release; build.sh checks it against the extension's package.json */
#define BM_VERSION "0.5.0"
static const char version_text[] = "bombus " BM_VERSION "\n";

static const char usage_text[] =
	"bombus: formats T-SQL in the Bombus code style, and checks it.\n"
	"\n"
	"usage: bombus [-t] [--dialect D] [-w | --check] [--lint | --lint-error] [--json | --sarif] [-q] [--name NAME]\n"
	"               [--range A:Z | --lines A:Z] [FILE... | -]\n"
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
	"               offset (with --check; bytes in the input), rule, lint, message, fix,\n"
	"               have/want (indent)\n"
	"  --sarif      with --check: the findings as one SARIF 2.1.0 document on stdout (GitHub code\n"
	"               scanning, Azure DevOps); problems are errors, style findings warnings, lint notes\n"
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
	"not in the style, or a statement was kept as written; 2 usage or file error.\n"
	"\n"
	"examples:\n"
	"  bombus proc.sql > proc.formatted.sql\n"
	"  bombus -w *.sql\n"
	"  bombus --check --lint proc.sql\n"
	"  cat template.sql | bombus -t - \n";

static int too_big;
static const char **g_files;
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

typedef struct {
	BmOptions opt;          /* flags, dialect, --today */
	int check, lint, lint_error, json, sarif, quiet, status, range;
	size_t ra, rz;          /* --range: bytes */
	size_t la, lz;          /* --lines: from, to (1-based, inclusive); 0 = not given */
	size_t base;            /* the offset of the piece being checked in its file (Markdown) */
	const char *name;
} Run;

/* a JSON string: the quotes, and the escapes the text needs */
static void json_string(FILE *o, const char *s)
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
static void sarif_result(const char *name, size_t line, size_t col, const BmFinding *f)
{
	char t[160];
	sput(g_sarif_n++ ? ",\n" : "\n");
	snprintf(t, sizeof t, "{\"ruleId\":\"%s\",\"level\":\"%s\",\"message\":{\"text\":", bm_rule_name(f->rule), sarif_level(f->rule));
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
	suri(name);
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

/* path:line:col: rule: message, the line counted from line0 (a piece of a
   larger text); *pos, *line, *lstart carry the scan between findings in
   text order. With --json one JSON object per line instead */
static void print_finding(const Run *r, const char *b, size_t line0, const BmFinding *f, size_t *pos, size_t *line, size_t *lstart)
{
	const char *name = r->name;
	if (f->at < *pos || *pos == 0) *pos = 0, *line = line0, *lstart = 0;
	for (; *pos < f->at; ++*pos) if (b[*pos] == '\n') ++*line, *lstart = *pos + 1;
	size_t col = 1;
	size_t j0 = *lstart == 0 && r->base == 0 && f->at >= 3 && !memcmp(b, "\xEF\xBB\xBF", 3) ? 3 : *lstart;   /* a byte order mark is no column */
	for (size_t j = j0; j < f->at; j++) col += ((unsigned char)b[j] & 0xC0) != 0x80;
	if (r->sarif) { sarif_result(name, *line, col, f); return; }
	if (r->json) {
		fputs("{\"file\":", stderr);
		json_string(stderr, name);
		fprintf(stderr, ",\"line\":%zu,\"column\":%zu", *line, col);
		if (r->check) fprintf(stderr, ",\"offset\":%zu", r->base + f->at);
		fprintf(stderr, ",\"rule\":\"%s\",\"lint\":%s,\"message\":", bm_rule_name(f->rule), bm_rule_is_lint(f->rule) ? "true" : "false");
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

/* the findings worth showing: problems always, lint with --lint */
static int shown(const BmFinding *f, int lint) { return lint || !bm_rule_is_lint(f->rule); }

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
	for (int tries = 0; tries < 100 && fd < 0; tries++) {
#ifdef _WIN32
		unsigned pid = (unsigned)GetCurrentProcessId();
#else
		unsigned pid = (unsigned)getpid();
#endif
		snprintf(tmp, pl + 48, "%s.bombus-%u-%u.tmp", path, pid, seq++);
#ifdef _WIN32
		fd = _open(tmp, _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE);
#else
		fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, have_st ? (st.st_mode & 0777) : 0666);
#endif
		if (fd < 0 && errno != EEXIST) break;
	}
	if (fd < 0) { free(tmp); free(real); return -1; }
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
	ok = ok && MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
#else
	if (ok && have_st) (void)fchmod(fd, st.st_mode & 07777);
	ok = ok && fsync(fd) == 0;
	ok = (close(fd) == 0) && ok;
	ok = ok && rename(tmp, path) == 0;
#endif
	int e = errno;
	if (!ok) remove(tmp);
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

/* formats (into out) or checks one piece of SQL; line0: its first line's
   number in the whole text (the output's when formatting); -1 out of memory */
static int piece(Run *r, const char *src, size_t n, size_t line0, Buf *out)
{
	BmFinding *fs;
	size_t nf, pos = 0, line = line0, lstart = 0;
	if (r->check) {
		if (bm_check(src, n, &r->opt, &fs, &nf, NULL) < 0) return -1;
		for (size_t k = 0; k < nf; k++) {
			if ((!bm_rule_is_lint(fs[k].rule) || (r->lint_error && shown(&fs[k], 1))) && r->status < 1) r->status = 1;
			if (!r->quiet && shown(&fs[k], r->lint)) print_finding(r, src, line0, &fs[k], &pos, &line, &lstart);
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
			if (!r->quiet && !r->range && shown(&fs[k], r->lint)) print_finding(r, o, line0, &fs[k], &pos, &line, &lstart);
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
	int options = 1;   /* up to `--`: after it every argument is a file */
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (options && !strcmp(a, "--")) { options = 0; continue; }
		if (options && i + 1 >= argc && (!strcmp(a, "--dialect") || !strcmp(a, "--name") || !strcmp(a, "--range") || !strcmp(a, "--lines")
		                                  || !strcmp(a, "--max-bytes") || !strcmp(a, "--today") || !strcmp(a, "--tab-width") || !strcmp(a, "--max-nesting"))) {
			fprintf(stderr, "bombus: %s needs a value\n", a);
			return 2;
		}
		if (!options) { files[nfiles++] = a; continue; }
		if (!strcmp(a, "-t") || !strcmp(a, "--template")) r.opt.flags |= BM_TEMPLATE;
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
			r.opt.dialect = BM_TSQL;
			if (!strcmp(d, "db2")) r.opt.dialect = BM_DB2;
			else if (!strcmp(d, "pg") || !strcmp(d, "postgresql")) r.opt.dialect = BM_PG;
			else if (strcmp(d, "tsql") && strcmp(d, "t-sql") && strcmp(d, "mssql")) { fprintf(stderr, "bombus: --dialect is tsql, db2 or pg\n"); return 2; }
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
			if (tw) r.opt.tab_width = (unsigned)v; else r.opt.max_nesting = (unsigned)v;
		}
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
	if (!nfiles) files[nfiles++] = "-";
	if (r.la && r.range) { fprintf(stderr, "bombus: --range and --lines do not go together\n"); return 2; }
	if (r.la) r.range = 1;
	if (r.range && (r.check || nfiles > 1)) { fprintf(stderr, "bombus: --range and --lines format one text, without --check\n"); return 2; }
	if (r.sarif && (!r.check || r.json)) { fprintf(stderr, "bombus: --sarif goes with --check, and not with --json\n"); return 2; }
	if (in_place && r.check) { fprintf(stderr, "bombus: -w and --check do not go together\n"); return 2; }
	if (!in_place && !r.check && nfiles > 1) { fprintf(stderr, "bombus: several files: use -w to write each back, or --check\n"); return 2; }
	int status = 0;
	for (int i = 0; i < nfiles; i++) {
		const char *path = files[i];
		int from_stdin = !strcmp(path, "-");
		if (from_stdin && in_place) { fprintf(stderr, "bombus: -w needs a FILE, not stdin\n"); status = 2; continue; }
		r.name = from_stdin ? stdin_name : path;
		FILE *f = from_stdin ? stdin : fopen(path, "rb");
		if (!f) { perror(path); status = 2; continue; }
		size_t n;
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
	if (r.sarif) {
		if (g_sarif_oom) { fprintf(stderr, "bombus: out of memory\n"); return 2; }
		if (sarif_write()) { fprintf(stderr, "bombus: cannot write the result\n"); return 2; }
	}
	return status;
}

int main(int argc, char **argv)
{
	int r = cli(argc, argv);
	free(g_files);   /* every return of cli: no leak */
	free(g_sarif.b);
	return r;
}
