/* bmparse: measures the parser on files.
   bmparse [-t] --tree FILE          prints the syntax tree and findings
   bmparse [-t] [--errors] < LIST    parses each path in LIST (one per line) and prints
                                     totals; --errors also prints each finding's file,
                                     line, token and line text
   bmparse [-t] --check < LIST       checks each path in LIST: every finding, then
                                     counts per message and coverage
   bmparse [-t] --format FILE        prints FILE formatted; findings on stderr
   bmparse [-t] --format-list DIR < LIST
                                     formats each path in LIST, writes each changed
                                     text to DIR (by its file name), prints totals and
                                     the reasons texts were kept as written
   -t: the texts are code-generator templates (OPT_TEMPLATE); --db2, --pg first: the dialect */
#include <stdio.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
#include <stdlib.h>
#include <string.h>
#include "bombus.h"

/* options from the bit flags this program takes on its command line (1 template, 0x10 Db2, 0x20 PostgreSQL, 0x100 unverified) */
enum { OPT_TEMPLATE = 1, OPT_DIALECT = 0x30, OPT_DB2 = 0x10, OPT_PG = 0x20, OPT_UNVERIFIED = 0x100 };
static const BmOptions *OPT(unsigned bits)
{
	static BmOptions ring[16];
	static unsigned next;
	BmOptions *o = &ring[next++ & 15];
	*o = (BmOptions)BM_OPTIONS_INIT;
	o->flags = (bits & OPT_TEMPLATE ? BM_TEMPLATE : 0) | (bits & OPT_UNVERIFIED ? BM_UNVERIFIED : 0);
	o->dialect = (bits & OPT_DIALECT) == OPT_DB2 ? BM_DB2 : (bits & OPT_DIALECT) == OPT_PG ? BM_PG : (bits & OPT_DIALECT) == 0 ? BM_TSQL : -1;
	return o;
}

static char *slurp(const char *path, size_t *n)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	size_t cap = 1 << 16, len = 0;   /* a read loop: ftell is no size for a pipe or a directory */
	char *b = malloc(cap + 1);
	while (b) {
		size_t k = fread(b + len, 1, cap - len, f);
		len += k;
		if (len < cap) break;
		char *nb = realloc(b, (cap *= 2) + 1);
		if (!nb) { free(b); b = NULL; }
		else b = nb;
	}
	if (b && ferror(f)) { free(b); b = NULL; }
	fclose(f);
	if (!b) return NULL;
	b[len] = 0;
	*n = len;
	return b;
}

static void out(void *ctx, const char *s, size_t n) { (void)ctx; fwrite(s, 1, n, stdout); }

/* prints a finding: path:line:col: rule: message | the line; *pos, *line,
   *lstart carry the scan between findings in text order */
static void print_finding(FILE *to, const char *path, const char *b, size_t n, const BmFinding *f, size_t *pos, size_t *line, size_t *lstart)
{
	if (f->at < *pos) *pos = 0, *line = 1, *lstart = 0;
	for (; *pos < f->at; ++*pos) if (b[*pos] == '\n') ++*line, *lstart = *pos + 1;
	size_t ln = *line, ls = *lstart;
	size_t col = 1;
	for (size_t j = ls; j < f->at; j++) col += ((unsigned char)b[j] & 0xC0) != 0x80;
	size_t le = ls;
	while (le < n && b[le] != '\n' && b[le] != '\r' && le - ls < 140) le++;
	fprintf(to, "%s:%zu:%zu: %s: %s | %.*s\n", path, ln, col, bm_rule_name(f->rule), f->msg, (int)(le - ls), b + ls);
}

typedef struct { const char *msg; int rule; size_t count, files, last_file; } Bucket;

/* --check: every finding, then counts per rule and message, and coverage */
static int check(unsigned opts)
{
	Bucket bucket[256];
	size_t nb = 0, files = 0, clean = 0;
	BmCheckStats tot = { 0 };
	char path[4096];
	while (fgets(path, sizeof path, stdin)) {
		path[strcspn(path, "\r\n")] = 0;
		if (!*path) continue;
		size_t n;
		char *b = slurp(path, &n);
		if (!b) { fprintf(stderr, "unreadable: %s\n", path); continue; }
		BmFinding *f = NULL;
		size_t nf = 0;
		BmCheckStats st;
		if (bm_check(b, n, OPT(opts), &f, &nf, &st) < 0) { fprintf(stderr, "out of memory: %s\n", path); return 2; }
		files++;
		size_t layout = 0;
		tot.lines += st.lines, tot.code_lines += st.code_lines, tot.skipped_lines += st.skipped_lines, tot.generic_lines += st.generic_lines;
		tot.param_lines += st.param_lines, tot.checked_lines += st.checked_lines, tot.unchecked_lines += st.unchecked_lines;
		size_t pos = 0, line = 1, lstart = 0;
		for (size_t i = 0; i < nf; i++) {
			print_finding(stdout, path, b, n, &f[i], &pos, &line, &lstart);
			layout += !bm_rule_is_lint(f[i].rule);
			size_t k = 0;
			while (k < nb && bucket[k].msg != f[i].msg) k++;
			if (k == nb && nb < 256) bucket[nb++] = (Bucket){ f[i].msg, f[i].rule, 0, 0, 0 };
			if (k < nb) {
				bucket[k].count++;
				if (bucket[k].last_file != files) bucket[k].files++, bucket[k].last_file = files;
			}
		}
		clean += layout == 0;
		bm_free_findings(NULL, f);
		free(b);
	}
	for (size_t i = 1; i < nb; i++)   /* by count, descending */
		for (size_t j = i; j > 0 && bucket[j].count > bucket[j - 1].count; j--) {
			Bucket t = bucket[j]; bucket[j] = bucket[j - 1]; bucket[j - 1] = t;
		}
	fprintf(stderr, "files %zu, without a layout finding %zu (%.1f%%)\n", files, clean, files ? 100.0 * clean / files : 0);
	fprintf(stderr, "lines %zu, with code %zu: kept as written %zu (%.1f%%), generic %zu (%.1f%%)\n", tot.lines, tot.code_lines,
	        tot.skipped_lines, tot.code_lines ? 100.0 * tot.skipped_lines / tot.code_lines : 0, tot.generic_lines,
	        tot.code_lines ? 100.0 * tot.generic_lines / tot.code_lines : 0);
	fprintf(stderr, "indentation: checked %zu (%.1f%% of lines with code), no rule %zu (%.1f%%), template-parameter lines %zu\n",
	        tot.checked_lines, tot.code_lines ? 100.0 * tot.checked_lines / tot.code_lines : 0, tot.unchecked_lines,
	        tot.code_lines ? 100.0 * tot.unchecked_lines / tot.code_lines : 0, tot.param_lines);
	for (size_t i = 0; i < nb; i++)
		fprintf(stderr, "%8zu in %5zu files  %-10s %s %s\n", bucket[i].count, bucket[i].files, bm_rule_name(bucket[i].rule),
		        bm_rule_is_lint(bucket[i].rule) ? "(lint)" : "      ", bucket[i].msg);
	return 0;
}

/* --format FILE */
static int format_file(const char *path, unsigned opts)
{
	size_t n;
	char *b = slurp(path, &n);
	if (!b) { perror(path); return 2; }
	char *o;
	size_t on, nf;
	BmFinding *f;
	if (bm_format(b, n, OPT(opts), &o, &on, &f, &nf) < 0) { fprintf(stderr, "out of memory\n"); return 2; }
	fwrite(o, 1, on, stdout);
	size_t pos = 0, line = 1, lstart = 0;
	fflush(stdout);
	for (size_t i = 0; i < nf; i++) print_finding(stderr, path, o, on, &f[i], &pos, &line, &lstart);
	bm_free_findings(NULL, f);
	bm_free_text(NULL, o);
	free(b);
	return 0;
}

/* --format-list DIR */
static int format_list(const char *dir, unsigned opts)
{
	Bucket bucket[256];
	size_t nb = 0, files = 0, changed = 0, kept = 0, partly = 0, statements = 0;
	char path[4096];
	while (fgets(path, sizeof path, stdin)) {
		path[strcspn(path, "\r\n")] = 0;
		if (!*path) continue;
		size_t n;
		char *b = slurp(path, &n);
		if (!b) { fprintf(stderr, "unreadable: %s\n", path); continue; }
		char *o;
		size_t on, nf;
		BmFinding *f;
		if (bm_format(b, n, OPT(opts), &o, &on, &f, &nf) < 0) { fprintf(stderr, "out of memory: %s\n", path); return 2; }
		files++;
		int failed = 0;
		size_t pos = 0, line = 1, lstart = 0, nformat = 0;
		for (size_t i = 0; i < nf; i++) {
			if (f[i].rule != BM_FORMAT) continue;
			nformat++;
			print_finding(stdout, path, o, on, &f[i], &pos, &line, &lstart);
			size_t k = 0;
			while (k < nb && strcmp(bucket[k].msg, f[i].msg)) k++;
			if (k == nb && nb < 256) bucket[nb++] = (Bucket){ f[i].msg, f[i].rule, 0, 0, 0 };
			if (k < nb) bucket[k].count++, bucket[k].files++;
		}
		/* kept whole: the text comes back as written; else statements of it */
		int same = on == n && !memcmp(o, b, n);
		if (nformat) {
			if (same) failed = 1;
			else partly++, statements += nformat;
		}
		kept += failed;
		if (!failed && !same) {
			changed++;
			const char *base = path + strlen(path);
			while (base > path && base[-1] != '/' && base[-1] != '\\') base--;
			char op[4096];
			snprintf(op, sizeof op, "%s/%s", dir, base);
			FILE *w = fopen(op, "wb");
			if (!w) { perror(op); return 2; }
			fwrite(o, 1, on, w);
			fclose(w);
		}
		bm_free_findings(NULL, f);
		bm_free_text(NULL, o);
		free(b);
	}
	for (size_t i = 1; i < nb; i++)
		for (size_t j = i; j > 0 && bucket[j].count > bucket[j - 1].count; j--) {
			Bucket x = bucket[j]; bucket[j] = bucket[j - 1]; bucket[j - 1] = x;
		}
	fprintf(stderr, "files %zu: formatted %zu (changed %zu, already in style %zu), kept as written %zu (%.1f%%); "
	        "statements kept as written %zu in %zu files\n", files,
	        files - kept, changed, files - kept - changed, kept, files ? 100.0 * kept / files : 0, statements, partly);
	for (size_t i = 0; i < nb; i++) fprintf(stderr, "%8zu  %s\n", bucket[i].count, bucket[i].msg);
	return 0;
}

int main(int argc, char **argv)
{
	unsigned opts = 0;
#ifdef _WIN32
	_setmode(_fileno(stdout), _O_BINARY);   /* --format writes the text's own line breaks */
#endif
	if (argc > 1 && !strcmp(argv[1], "--db2")) opts |= OPT_DB2, argc--, argv++;
	if (argc > 1 && !strcmp(argv[1], "--pg")) opts |= OPT_PG, argc--, argv++;
	if (argc > 1 && !strcmp(argv[1], "-t")) opts |= OPT_TEMPLATE, argc--, argv++;
	if (argc > 1 && !strcmp(argv[1], "-u")) opts |= OPT_UNVERIFIED, argc--, argv++;   /* debugging: no verification */
	if (argc == 3 && !strcmp(argv[1], "--tree")) {
		size_t n;
		char *b = slurp(argv[2], &n);
		if (!b) { perror(argv[2]); return 2; }
		int r = bm_dump_tree(b, n, OPT(opts), out, NULL);
		free(b);
		return r ? 2 : 0;
	}
	if (argc > 1 && !strcmp(argv[1], "--check")) return check(opts);
	if (argc == 3 && !strcmp(argv[1], "--format")) return format_file(argv[2], opts);
	if (argc == 3 && !strcmp(argv[1], "--format-list")) return format_list(argv[2], opts);
	int errors = argc > 1 && !strcmp(argv[1], "--errors");
	char path[4096];
	BmStats tot = { 0 };
	size_t files = 0, clean = 0, unreadable = 0;
	while (fgets(path, sizeof path, stdin)) {
		path[strcspn(path, "\r\n")] = 0;
		if (!*path) continue;
		size_t n;
		char *b = slurp(path, &n);
		if (!b) { unreadable++; continue; }
		BmStats st;
		BmFinding *f = NULL;
		size_t nf = 0;
		if (bm_parse_stats(b, n, OPT(opts), &st, &f, &nf) < 0) { fprintf(stderr, "out of memory: %s\n", path); return 2; }
		files++;
		clean += st.failed == 0;
		tot.statements += st.statements, tot.parsed += st.parsed, tot.generic += st.generic, tot.failed += st.failed;
		tot.tokens += st.tokens;
		if (errors)
			for (size_t i = 0; i < nf; i++) {
				size_t ln = 1, ls = 0;
				for (size_t j = 0; j < f[i].at; j++) if (b[j] == '\n') ln++, ls = j + 1;
				size_t le = ls;
				while (le < n && b[le] != '\n' && b[le] != '\r' && le - ls < 140) le++;
				size_t te = f[i].at;
				while (te < n && b[te] != ' ' && b[te] != '\t' && b[te] != '\n' && b[te] != '\r' && te - f[i].at < 30) te++;
				printf("%s:%zu: %s | at <%.*s> | %.*s\n", path, ln, f[i].msg, (int)(te - f[i].at), b + f[i].at,
				       (int)(le - ls), b + ls);
			}
		bm_free_findings(NULL, f);
		free(b);
	}
	fprintf(errors ? stderr : stdout,
	        "files %zu (without a failed statement %zu, %.1f%%), unreadable %zu\n"
	        "statements %zu: parsed %zu (%.1f%%), generic %zu (%.1f%%), failed %zu (%.1f%%); tokens %zu\n",
	        files, clean, files ? 100.0 * clean / files : 0, unreadable, tot.statements, tot.parsed,
	        tot.statements ? 100.0 * tot.parsed / tot.statements : 0, tot.generic,
	        tot.statements ? 100.0 * tot.generic / tot.statements : 0, tot.failed,
	        tot.statements ? 100.0 * tot.failed / tot.statements : 0, tot.tokens);
	return 0;
}
