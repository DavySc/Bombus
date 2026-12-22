/* chunkdiff: the batch-by-batch path of bm_format gives what the whole-text path gives.

   chunkdiff [-t] [--db2|--pg] [--set KEY=VALUE[,..]] < LIST

   For each path in LIST, and for texts made from it (twice and three times with a GO between, with
   assorted gaps around the GO, a GO first, and the same with CRLF line breaks), formats with the
   pieces forced (bm_chunk_min 0) and with them off (a huge minimum) and requires the same text and
   the same findings. A difference prints the path, the variant and the first line where they differ;
   the exit status is 1 then. The summary line: "files N, variants V, pieces P, failed F" (P: variants
   that really were cut apart). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "opts.h"

static char *slurp(const char *path, size_t *n)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	size_t cap = 1 << 16, len = 0;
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

typedef struct { char *b; size_t n, cap; } Buf;
static void put(Buf *o, const char *s, size_t n)
{
	if (o->n + n + 1 > o->cap) { o->cap = (o->n + n + 1) * 2; o->b = realloc(o->b, o->cap); if (!o->b) exit(2); }
	memcpy(o->b + o->n, s, n);
	o->n += n;
	o->b[o->n] = 0;
}
static void puts_(Buf *o, const char *s) { put(o, s, strlen(s)); }

static unsigned g_flags;
static int g_dialect;

/* 1 when the two paths differ */
static int differ(const char *what, const char *path, const char *in, size_t n, size_t *pieces)
{
	BmOptions o = BM_OPTIONS_INIT;
	o.flags = g_flags, o.dialect = g_dialect, o.today = 20261204, o.style = &opts_style, o.tab_width = opts_tab;
	char *wo = NULL, *co = NULL;
	size_t wn = 0, cn = 0, wf = 0, cf = 0;
	BmFinding *wfs = NULL, *cfs = NULL;
	bm_chunk_min = (size_t)-1 / 4;
	int wr = bm_format(in, n, &o, &wo, &wn, &wfs, &wf);
	bm_chunk_min = 0;
	size_t before = bm_chunked_calls;
	int cr = bm_format(in, n, &o, &co, &cn, &cfs, &cf);
	*pieces += bm_chunked_calls != before;
	bm_chunk_min = 262144;
	int bad = 0;
	if (wr != cr) bad = 1;
	else if (!wr) {
		if (wn != cn || memcmp(wo, co, wn)) bad = 1;
		else if (wf != cf) bad = 2;
		else for (size_t i = 0; i < wf; i++)
			if (wfs[i].at != cfs[i].at || wfs[i].rule != cfs[i].rule || wfs[i].want != cfs[i].want || wfs[i].have != cfs[i].have || strcmp(wfs[i].msg, cfs[i].msg)) { bad = 2; break; }
	}
	if (bad) {
		size_t i = 0, line = 1;
		if (!wr && !cr) while (i < wn && i < cn && wo[i] == co[i]) line += wo[i] == '\n', i++;
		printf("DIFFERENT %s [%s]: %s (whole %d, pieces %d; first difference at output line %zu)\n", path, what, bad == 1 ? "the text" : "the findings", wr, cr, line);
	}
	bm_free_text(NULL, wo);
	bm_free_text(NULL, co);
	bm_free_findings(NULL, wfs);
	bm_free_findings(NULL, cfs);
	return bad != 0;
}

static void crlf(Buf *o, const char *s, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		if (s[i] == '\n' && (i == 0 || s[i - 1] != '\r')) puts_(o, "\r\n");
		else put(o, s + i, 1);
	}
}

int main(int argc, char **argv)
{
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-t")) g_flags |= BM_TEMPLATE;
		else if (!strcmp(argv[i], "--db2")) g_dialect = BM_DB2;
		else if (!strcmp(argv[i], "--pg")) g_dialect = BM_PG;
		else if (!strcmp(argv[i], "--set") && i + 1 < argc) { if (opts_set(argv[++i])) return 2; }
		else { fprintf(stderr, "chunkdiff: unknown option %s\n", argv[i]); return 2; }
	}
	static const char *const gaps[] = {   /* the text between two copies of the file, GO in it */
		"\ngo\n", "\n\n\n\ngo\n\n\n", "\n  go  \n", "\n-- c\n\ngo\n-- d\n", "\ngo -- x\n", "\ngo 5\n", "\n\tgo\n\n-- c\n", "\n/* c */ go\n",
		"\ngo\n\n\n\n-- d\n\n\n", "\ngo   \n   \n\n  \n", "\ngo\n/* c\n */\n", "\ngo\n\n", "\n\n-- c\n\n\n  go\n\n\n", "\ngo\ngo\n\n\ngo\n",
	};
	char path[4096];
	size_t files = 0, variants = 0, failed = 0, cut = 0;
	while (fgets(path, sizeof path, stdin)) {
		size_t l = strlen(path);
		while (l && (path[l - 1] == '\n' || path[l - 1] == '\r')) path[--l] = 0;
		if (!l) continue;
		size_t n;
		char *in = slurp(path, &n);
		if (!in) { fprintf(stderr, "chunkdiff: cannot read %s\n", path); return 2; }
		files++;
		int bom = n >= 3 && !memcmp(in, "\xEF\xBB\xBF", 3);
		for (size_t g = 0; g < sizeof gaps / sizeof *gaps; g++) {
			for (int copies = 2; copies <= 3; copies++) {
				Buf b = { 0 };
				for (int c = 0; c < copies; c++) {
					if (c) puts_(&b, gaps[g]);
					put(&b, in + (c && bom ? 3 : 0), n - (c && bom ? 3 : 0));   /* a byte order mark belongs to the start of a file */
				}
				char what[64];
				snprintf(what, sizeof what, "gap %zu x%d", g, copies);
				variants++;
				failed += differ(what, path, b.b, b.n, &cut);
				Buf c2 = { 0 };
				crlf(&c2, b.b, b.n);
				snprintf(what, sizeof what, "gap %zu x%d crlf", g, copies);
				variants++;
				failed += differ(what, path, c2.b, c2.n, &cut);
				free(b.b), free(c2.b);
			}
		}
		Buf b = { 0 };   /* a GO first and last */
		puts_(&b, "go\n");
		put(&b, in + (bom ? 3 : 0), n - (bom ? 3 : 0));
		puts_(&b, "\ngo\n");
		variants++;
		failed += differ("go first and last", path, b.b, b.n, &cut);
		free(b.b);
		free(in);
	}
	printf("files %zu, variants %zu, pieces %zu, failed %zu\n", files, variants, cut, failed);
	return failed ? 1 : 0;
}
