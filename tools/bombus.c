/* bombus: the command-line formatter and checker, for people, editors and
   LLMs. See usage() below; it is the documentation. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#endif
#include "bombus.h"

static const char usage_text[] =
	"bombus: formats T-SQL in the Bombus code style, and checks it.\n"
	"\n"
	"usage: bombus [-t] [--dialect D] [-w | --check] [--lint] [-q] [--name NAME] [--range A:Z] [FILE... | -]\n"
	"\n"
	"  FILE / -     the text to format; - or no FILE reads stdin. The formatted\n"
	"               text goes to stdout (one FILE), or back into each FILE (-w).\n"
	"  -w           write the formatted text back into each FILE (only when it changes)\n"
	"  --check      change nothing: report what is not in the style; exit 1 if any\n"
	"  --lint       also report what the formatter leaves to you (a line over 150\n"
	"               characters, capitals in a name, an OR without brackets, ...)\n"
	"  -t           the text is a code-generator template ([PARAM] placeholders)\n"
	"  --dialect D  the SQL dialect: tsql (default), db2 (Db2 for i SQL PL) or pg\n"
	"               (PostgreSQL); the style is the T-SQL one wherever they agree\n"
	"  -q           no findings on stderr\n"
	"  --name NAME  the name stdin's findings carry (default <stdin>)\n"
	"  --range A:Z  format only the tokens that start in bytes [A, Z) of the text (an\n"
	"               editor's selection); the rest of the text stays as it is. No\n"
	"               findings (use --check); not for Markdown\n"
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

static char *read_all(FILE *f, size_t *n)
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

/* path:line:col: rule: message, the line counted from line0 (a piece of a
   larger text); *pos, *line, *lstart carry the scan between findings in
   text order */
static void print_finding(const char *name, const char *b, size_t line0, const BmFinding *f, size_t *pos, size_t *line, size_t *lstart)
{
	if (f->at < *pos || *pos == 0) *pos = 0, *line = line0, *lstart = 0;
	for (; *pos < f->at; ++*pos) if (b[*pos] == '\n') ++*line, *lstart = *pos + 1;
	size_t col = 1;
	for (size_t j = *lstart; j < f->at; j++) col += ((unsigned char)b[j] & 0xC0) != 0x80;
	fprintf(stderr, "%s:%zu:%zu: %s: ", name, *line, col, bm_rule_name(f->rule));
	if (f->rule == BM_INDENT && f->want >= 0) fprintf(stderr, "indented %d, should be %d: %s", f->have, f->want, f->msg);
	else if (f->rule == BM_LONG && f->have >= 0) fprintf(stderr, "%s (%d)", f->msg, f->have);
	else fputs(f->msg, stderr);
	if (f->fix) fprintf(stderr, "; fix: %s", f->fix);
	fputc('\n', stderr);
}

/* the findings worth showing: problems always, lint with --lint */
static int shown(const BmFinding *f, int lint) { return lint || !bm_rule_is_lint(f->rule); }

/* writes s to path through a temporary file next to it */
static int write_file(const char *path, const char *s, size_t n)
{
	size_t pl = strlen(path);
	char *tmp = malloc(pl + 16);
	if (!tmp) return -1;
	memcpy(tmp, path, pl);
	memcpy(tmp + pl, ".bombus-tmp", sizeof ".bombus-tmp");
	FILE *w = fopen(tmp, "wb");
	if (!w) { free(tmp); return -1; }
	int ok = fwrite(s, 1, n, w) == n;
	ok &= fclose(w) == 0;
#ifdef _WIN32
	ok = ok && MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
#else
	ok = ok && rename(tmp, path) == 0;
#endif
	if (!ok) remove(tmp);
	free(tmp);
	return ok ? 0 : -1;
}

typedef struct { unsigned opts; int check, lint, quiet, status, range; size_t ra, rz; const char *name; } Run;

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
		if (bm_check(src, n, NULL, r->opts, &fs, &nf, NULL) < 0) return -1;
		for (size_t k = 0; k < nf; k++) {
			if (!bm_rule_is_lint(fs[k].rule) && r->status < 1) r->status = 1;
			if (!r->quiet && shown(&fs[k], r->lint)) print_finding(r->name, src, line0, &fs[k], &pos, &line, &lstart);
		}
	} else {
		char *o;
		size_t on;
		if (bm_format(src, n, NULL, r->opts, &o, &on, &fs, &nf) < 0) return -1;
		for (size_t k = 0; k < nf; k++) {
			/* kept as written: unparsed, unclosed, or the formatter gave up */
			if (fs[k].rule < BM_WHITESPACE && r->status < 1) r->status = 1;
			if (!r->quiet && !r->range && shown(&fs[k], r->lint)) print_finding(r->name, o, line0, &fs[k], &pos, &line, &lstart);
		}
		int bad;
		if (r->range) {   /* the text with only the range's edit */
			size_t a = r->ra < n ? r->ra : n, z = r->rz < n ? r->rz : n, oa, oz;
			bad = bm_edit(src, n, o, on, NULL, r->opts, &a, &z, &oa, &oz) || put(out, src, a) || put(out, o + oa, oz - oa) || put(out, src + z, n - z);
		} else bad = put(out, o, on);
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
			if (piece(r, src + a, z - a, line0, out)) return -1;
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

int main(int argc, char **argv)
{
#ifdef _WIN32
	_setmode(_fileno(stdout), _O_BINARY);   /* the text's own line breaks */
	_setmode(_fileno(stdin), _O_BINARY);
#endif
	Run r = { 0, 0, 0, 0, 0, 0, 0, 0, "<stdin>" };
	int in_place = 0, nfiles = 0;
	const char *stdin_name = "<stdin>";
	const char **files = calloc((size_t)argc + 1, sizeof *files);
	if (!files) return 2;
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (!strcmp(a, "-t") || !strcmp(a, "--template")) r.opts |= BM_OPT_TEMPLATE;
		else if (!strcmp(a, "-w")) in_place = 1;
		else if (!strcmp(a, "--check")) r.check = 1;
		else if (!strcmp(a, "--lint")) r.lint = 1;
		else if (!strcmp(a, "-q")) r.quiet = 1;
		else if (!strcmp(a, "--dialect") && i + 1 < argc) {
			const char *d = argv[++i];
			r.opts &= ~(unsigned)BM_OPT_DIALECT;
			if (!strcmp(d, "db2")) r.opts |= BM_OPT_DB2;
			else if (!strcmp(d, "pg") || !strcmp(d, "postgresql")) r.opts |= BM_OPT_PG;
			else if (strcmp(d, "tsql") && strcmp(d, "t-sql") && strcmp(d, "mssql")) { fprintf(stderr, "bombus: --dialect is tsql, db2 or pg\n"); return 2; }
		}
		else if (!strcmp(a, "--name") && i + 1 < argc) stdin_name = argv[++i];
		else if (!strcmp(a, "--range") && i + 1 < argc) {
			char *e;
			r.range = 1, r.ra = strtoull(argv[++i], &e, 10);
			if (*e != ':' || e[1] < '0' || e[1] > '9') { fprintf(stderr, "bombus: --range wants A:Z, byte offsets\n"); return 2; }
			r.rz = strtoull(e + 1, &e, 10);
			if (*e || r.rz < r.ra) { fprintf(stderr, "bombus: --range wants A:Z with A <= Z\n"); return 2; }
		}
		else if (!strcmp(a, "-h") || !strcmp(a, "--help")) { fputs(usage_text, stdout); return 0; }
		else if (a[0] == '-' && a[1]) { fprintf(stderr, "bombus: unknown option %s\n\n%s", a, usage_text); return 2; }
		else files[nfiles++] = a;
	}
	if (!nfiles) files[nfiles++] = "-";
	if (r.range && (r.check || nfiles > 1)) { fprintf(stderr, "bombus: --range formats one text, without --check\n"); return 2; }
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
		char *src = read_all(f, &n);
		if (!from_stdin) fclose(f);
		if (!src) { fprintf(stderr, "bombus: cannot read %s\n", r.name); status = 2; continue; }
		Buf out = { 0 };
		r.status = 0;
		int fenced = has_fence(src, n);
		if (fenced && r.range) { fprintf(stderr, "bombus: --range does not work on Markdown (%s)\n", r.name); free(src); status = 2; continue; }
		if ((fenced ? markdown(&r, src, n, &out) : piece(&r, src, n, 1, &out)) < 0) { fprintf(stderr, "bombus: out of memory\n"); return 2; }
		if (r.status > status) status = r.status;
		if (!r.check) {
			if (in_place) {
				if ((out.n != n || memcmp(out.b, src, n)) && write_file(path, out.b, out.n)) { perror(path); status = 2; }
			} else if (out.n && fwrite(out.b, 1, out.n, stdout) != out.n) { fprintf(stderr, "bombus: cannot write the result\n"); status = 2; }
		}
		free(out.b);
		free(src);
	}
	free(files);
	return status;
}
