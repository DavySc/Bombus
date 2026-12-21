/* bench: the regression gate for correctness and speed.

   bench [-r RUNS] [-t] < LIST                  report: one line per file
   bench -c BASELINE [-r RUNS] [--time PCT] [-t] < LIST
                                                compare with a stored report
   bench [--set KEY=VALUE[,..]] --scale         complexity gate on synthetic shapes, in a style
   bench --synth SHAPE N                        write a synthetic file to stdout
   bench --shapes                               list the shapes

   report line:  path <TAB> bytes <TAB> fnv64(output) <TAB> allocs <TAB> alloc_bytes <TAB> peak <TAB> us
   The first five fields are deterministic: the compare mode fails on any change in
   the output hash (correctness) or in the allocation counts (work done), whatever
   the machine. `us` (the best of RUNS runs, CPU time) is machine dependent; compare
   mode only checks the total against the baseline's total with --time PCT (default
   off), so run it on a pinned machine.

   A report holds no source text, only file names and numbers, so a baseline can be
   kept and shared without the texts.

   --scale formats each synthetic shape at a size N and at 4N and fails when the
   time grows by more than 7x (linear is 4x, a quadratic scan is 16x). It needs no
   files, so it runs anywhere. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdint.h>
#include "opts.h"

/* ---- counting allocator: a header in front of each block holds its size ---- */
typedef struct { size_t allocs, bytes, live, peak; } Count;
typedef struct { size_t n; size_t pad; } Hdr;   /* 16 bytes: keeps the block aligned */

static void *count_realloc(void *ctx, void *p, size_t n)
{
	Count *c = ctx;
	Hdr *h = p ? (Hdr *)p - 1 : NULL;
	if (!n) {
		if (h) { c->live -= h->n; free(h); }
		return NULL;
	}
	size_t old = h ? h->n : 0;
	Hdr *q = realloc(h, n + sizeof(Hdr));
	if (!q) return NULL;
	q->n = n;
	c->allocs++;
	c->bytes += n;
	c->live += n - old;
	if (c->live > c->peak) c->peak = c->live;
	return q + 1;
}

static double cpu_us(void) { return (double)clock() * 1e6 / CLOCKS_PER_SEC; }

static uint64_t fnv(const char *s, size_t n)
{
	uint64_t h = 1469598103934665603ULL;
	for (size_t i = 0; i < n; i++) h = (h ^ (unsigned char)s[i]) * 1099511628211ULL;
	return h;
}

typedef struct { Count c; uint64_t hash; double us; size_t kept; size_t outlen; } Result;

/* format `runs` times; the counts and hash are those of the last run */
static int measure(const char *src, size_t n, unsigned opts, int runs, Result *r)
{
	memset(r, 0, sizeof *r);
	r->us = 1e30;
	for (int i = 0; i < runs; i++) {
		Count c = { 0 };
		BmAlloc al = { count_realloc, &c };
		char *out; size_t outlen; BmFinding *f; size_t nf;
		double t0 = cpu_us();
		int rc = bm_format(src, n, OPTA(opts, &al), &out, &outlen, &f, &nf);
		double t = cpu_us() - t0;
		if (rc < 0) return -1;
		size_t kept = 0;
		for (size_t k = 0; k < nf; k++) if (f[k].rule == BM_FORMAT || f[k].rule == BM_PARSE || f[k].rule == BM_DEPTH) kept++;
		r->hash = fnv(out, outlen), r->outlen = outlen, r->kept = kept;
		bm_free_text(&al, out);
		bm_free_findings(&al, f);
		r->c = c;
		if (t < r->us) r->us = t;
	}
	return 0;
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

/* ---- synthetic shapes: structures that stress the formatter ---- */
typedef struct { char *b; size_t n, cap; } Buf;
static void put(Buf *o, const char *s)
{
	size_t k = strlen(s);
	if (o->n + k + 1 > o->cap) {
		o->cap = (o->n + k + 1) * 2;
		o->b = realloc(o->b, o->cap);
		if (!o->b) { fprintf(stderr, "out of memory\n"); exit(2); }
	}
	memcpy(o->b + o->n, s, k + 1);
	o->n += k;
}
static void putf(Buf *o, const char *fmt, int a, int b)
{
	char t[256];
	snprintf(t, sizeof t, fmt, a, b);
	put(o, t);
}

static void sh_select_line(Buf *o, int n)      /* a select list written on one line */
{
	put(o, "select ");
	for (int i = 0; i < n; i++) putf(o, i ? ", c%d" : "c%d", i, 0);
	put(o, " from t\n");
}
static void sh_select_vertical(Buf *o, int n)
{
	put(o, "select\n");
	for (int i = 0; i < n; i++) putf(o, i ? "    ,c%d as a%d\n" : "    c%d as a%d\n", i, i);
	put(o, "from t\n");
}
static void sh_where_and(Buf *o, int n)
{
	put(o, "select a from t\nwhere 1 = 1\n");
	for (int i = 0; i < n; i++) putf(o, "  and c%d = %d\n", i, i);
}
static void sh_case_whens(Buf *o, int n)
{
	put(o, "select\n    case\n");
	for (int i = 0; i < n; i++) putf(o, "        when c = %d then %d\n", i, i);
	put(o, "        else 0\n    end\nfrom t\n");
}
static void sh_insert_list(Buf *o, int n)
{
	put(o, "insert into t\n    (\n");
	for (int i = 0; i < n; i++) putf(o, i ? "        ,c%d\n" : "        c%d\n", i, 0);
	put(o, "    )\nselect\n");
	for (int i = 0; i < n; i++) putf(o, i ? "    ,s.c%d\n" : "    s.c%d\n", i, 0);
	put(o, "from s\n");
}
static void sh_join_chain(Buf *o, int n)
{
	put(o, "select a.x\nfrom t0 a\n");
	for (int i = 1; i <= n; i++) { putf(o, "    join t%d j%d on ", i, i); putf(o, "j%d.id = a.id\n", i, 0); }
}
static void sh_many_statements(Buf *o, int n)   /* a patch script */
{
	for (int i = 0; i < n; i++) {
		putf(o, "update t set c = %d where id = %d\n", i, i);
		put(o, "go\n");
	}
}
static void sh_ctes(Buf *o, int n)
{
	for (int i = 0; i < n; i++) putf(o, i ? ",c%d as (select %d as v from t)\n" : "with c%d as (select %d as v from t)\n", i, i);
	put(o, "select * from c0\n");
}
static void sh_from_commas(Buf *o, int n)   /* a leading-comma table list */
{
	put(o, "select 1\nfrom t0\n");
	for (int i = 1; i < n; i++) putf(o, ",t%d\n", i, 0);
}
/* shapes the audit of the public repo found quadratic */
static void sh_plus_chain(Buf *o, int n)   /* 1+1+1+... on one line */
{
	put(o, "select 1");
	for (int i = 0; i < n; i++) put(o, "+1");
	put(o, "\n");
}
static void sh_union_line(Buf *o, int n)   /* a union chain on one line */
{
	put(o, "select 1");
	for (int i = 0; i < n; i++) put(o, " union all select 1");
	put(o, "\n");
}
static void sh_else_if(Buf *o, int n)   /* a ladder of else-ifs: a loop in the parser, no walk up a deep tree */
{
	put(o, "if @x = 0\n    select 0\n");
	for (int i = 1; i < n; i++) putf(o, "else if @x = %d\n    select %d\n", i, i);
}
static void sh_comment_run(Buf *o, int n)   /* a long run of comment lines */
{
	put(o, "select a\n");
	for (int i = 0; i < n; i++) put(o, "-- note\n");
	put(o, "from t\n");
}
static void sh_substring_open(Buf *o, int n)   /* calls that never close */
{
	put(o, "select ");
	for (int i = 0; i < n; i++) put(o, "substring(");
	put(o, "\n");
}
static void sh_kept_line(Buf *o, int n)   /* many statements kept as written on one line */
{
	for (int i = 0; i < n; i++) put(o, "select 1; select from; ");
	put(o, "\n");
}
static void sh_nested_subquery(Buf *o, int n)   /* depth */
{
	put(o, "select ");
	for (int i = 0; i < n; i++) put(o, "(select ");
	put(o, "1");
	for (int i = 0; i < n; i++) put(o, ")");
	put(o, "\n");
}
static void sh_nested_brackets(Buf *o, int n)
{
	put(o, "select ");
	for (int i = 0; i < n; i++) put(o, "(");
	put(o, "1");
	for (int i = 0; i < n; i++) put(o, ")");
	put(o, " from t\n");
}
static void sh_begin_blocks(Buf *o, int n)
{
	for (int i = 0; i < n; i++) put(o, "begin\n");
	put(o, "select 1\n");
	for (int i = 0; i < n; i++) put(o, "end\n");
}
static void sh_comments(Buf *o, int n)
{
	for (int i = 0; i < n; i++) putf(o, "select %d as a -- note %d\n", i, i);
}
static void sh_procedure(Buf *o, int n)         /* a procedure with many small blocks */
{
	put(o, "create procedure p\nas\nbegin\n    set nocount on\n");
	for (int i = 0; i < n; i++) {
		putf(o, "    if exists (select 1 from t where id = %d)\n    begin\n", i, 0);
		putf(o, "        update t set c = %d where id = %d\n    end\n", i, i);
	}
	put(o, "end\n");
}

static void sh_set_options(Buf *o, int n)       /* SET options in capitals: each looks up its statement, once a search from the first one */
{
	for (int i = 0; i < n; i++) put(o, "SET XACT_ABORT ON;\n");
}

static void sh_failing_blocks(Buf *o, int n)    /* unclosed blocks around statements that do not parse */
{
	/* in groups of 40, so the nesting stays under the parser's limit however large n is: the cost is
	   then the failing statements', not the depth's */
	for (int i = 0; i < n; i++) {
		put(o, "begin\n    select 1 x y;\n");
		if (i % 40 == 39 || i == n - 1) for (int k = i % 40; k >= 0; k--) put(o, "end\n");
	}
}

/* depth: n is a nesting depth (the parser stops near 256), judged by "kept as written" only.
   failing: the statements are meant not to parse (kept as written), so only the time is judged.
   A shape that grows worse than linear fails the gate: there is no "known" list to hide behind. */
typedef struct { const char *name; void (*gen)(Buf *, int); int depth; int failing; } Shape;
static const Shape shapes[] = {
	{ "select_line", sh_select_line, 0, 0 },
	{ "select_vertical", sh_select_vertical, 0, 0 },
	{ "where_and", sh_where_and, 0, 0 },
	{ "case_whens", sh_case_whens, 0, 0 },
	{ "insert_list", sh_insert_list, 0, 0 },
	{ "join_chain", sh_join_chain, 0, 0 },
	{ "many_statements", sh_many_statements, 0, 0 },
	{ "ctes", sh_ctes, 0, 0 },
	{ "from_commas", sh_from_commas, 0, 0 },
	{ "comments", sh_comments, 0, 0 },
	{ "plus_chain", sh_plus_chain, 0, 0 },
	{ "union_line", sh_union_line, 0, 0 },
	{ "comment_run", sh_comment_run, 0, 0 },
	{ "else_if", sh_else_if, 0, 0 },
	{ "substring_open", sh_substring_open, 0, 1 },
	{ "kept_line", sh_kept_line, 0, 1 },
	{ "procedure", sh_procedure, 0, 0 },
	{ "set_options", sh_set_options, 0, 0 },
	{ "nested_subquery", sh_nested_subquery, 1, 0 },   /* depth shapes: n is a depth, kept small */
	{ "nested_brackets", sh_nested_brackets, 1, 0 },
	{ "begin_blocks", sh_begin_blocks, 1, 0 },
	{ "failing_blocks", sh_failing_blocks, 0, 1 },
};
#define NSHAPES (int)(sizeof shapes / sizeof *shapes)

static const Shape *find_shape(const char *name)
{
	for (int i = 0; i < NSHAPES; i++) if (!strcmp(shapes[i].name, name)) return &shapes[i];
	return NULL;
}

/* bm_check alone, the best of three */
static double check_us(const char *src, size_t n, unsigned opts)
{
	double best = 1e30;
	for (int i = 0; i < 3; i++) {
		BmFinding *f = NULL;
		size_t nf = 0;
		double t0 = cpu_us();
		int rc = bm_check(src, n, OPTT(opts, 20261204), &f, &nf, NULL);
		double t = cpu_us() - t0;
		bm_free_findings(NULL, f);
		if (rc < 0) return -1;
		if (t < best) best = t;
	}
	return best;
}

/* a shape's text of size n: formatted and checked.  Times are the best of three; the allocation
   counts and the output size are exact, so they cannot flake */
typedef struct { Result r; double check; } Point;
static int point(unsigned opts, const Shape *s, int n, Point *pt)
{
	Buf b = { 0 };
	s->gen(&b, n);
	int rc = measure(b.b, b.n, opts, 3, &pt->r);
	pt->check = rc < 0 ? -1 : check_us(b.b, b.n, opts);
	free(b.b);
	return rc < 0 || pt->check < 0 ? -1 : 0;
}

/* t(4n) / t(n): 4 is linear, 16 quadratic; more than 7 (an exponent of 1.4) fails */
static double slope(double a, double z) { return (z > 1 ? z : 1) / (a > 1 ? a : 1); }

static int scale(unsigned opts)
{
	int bad = 0;
	printf("%-18s %8s %10s %10s %7s %7s %7s %7s\n", "shape", "n", "t(n) ms", "t(4n) ms", "format", "check", "bytes", "output");
	for (int i = 0; i < NSHAPES; i++) {
		const Shape *s = &shapes[i];
		Point p1, p4;
		if (s->depth) {   /* one deep text: it must format, not be kept as written */
			if (point(opts, s, 100, &p1) < 0) return 2;
			double t1 = p1.r.us;
			printf("%-18s %8d %10.1f %10s %7s%s\n", s->name, 100, t1 / 1000, "-", "-", p1.r.kept && !s->failing ? "  FAIL (kept as written)" : t1 > 1e6 ? "  FAIL (over 1 s)" : "");
			bad += (p1.r.kept != 0 && !s->failing) || t1 > 1e6;
			continue;
		}
		int n = 250;
		/* grow n until the small run takes 20 ms, so the ratio is not noise */
		for (;;) {
			if (point(opts, s, n, &p1) < 0) return 2;
			if (p1.r.us >= 20000 || n * 2 > 4000000) break;
			n *= 2;
		}
		if (point(opts, s, n * 4, &p4) < 0) return 2;
		double f1 = p1.r.us, f4 = p4.r.us, c1 = p1.check, c4 = p4.check;
		for (int again = 0; again < 3 && (slope(f1, f4) > 7.0 || slope(c1, c4) > 7.0); again++) {   /* again, keeping the better time of each: a busy machine is not a quadratic */
			Point q1, q4;
			if (point(opts, s, n, &q1) < 0 || point(opts, s, n * 4, &q4) < 0) return 2;
			if (q1.r.us < f1) f1 = q1.r.us;
			if (q4.r.us < f4) f4 = q4.r.us;
			if (q1.check < c1) c1 = q1.check;
			if (q4.check < c4) c4 = q4.check;
		}
		double sf = slope(f1, f4), sc = slope(c1, c4);
		/* exact: 4 times the text must not need more than 5 times the memory or the output (a quadratic
		   growth shows here without any clock) */
		double rb = (double)p4.r.c.bytes / (p1.r.c.bytes ? (double)p1.r.c.bytes : 1), ro = (double)p4.r.outlen / (p1.r.outlen ? (double)p1.r.outlen : 1);
		int over = sf > 7.0 || sc > 7.0 || rb > 5.0 || ro > 5.0;
		printf("%-18s %8d %10.1f %10.1f %7.2f %7.2f %7.1f %7.1f%s%s\n", s->name, n, f1 / 1000, f4 / 1000, sf, sc, rb, ro,
		       over ? "  FAIL" : "", p1.r.kept && !s->failing ? "  (kept as written: the shape does not exercise the printer)" : "");
		bad += over || (p1.r.kept != 0 && !s->failing);
	}
	printf("scale: %d shapes, %d failing (each column is the ratio for 4x the text: the times at most 7, bytes and output at most 5)\n", NSHAPES, bad);
	return bad != 0;
}

/* ---- report and compare ---- */
typedef struct { char *path; size_t bytes; uint64_t hash; size_t allocs, abytes, peak; double us; } Line;

static int parse_line(char *s, Line *l)
{
	char *tab = strchr(s, '\t');
	if (!tab) return 0;
	*tab = 0;
	l->path = s;
	unsigned long long h;
	double us;
	if (sscanf(tab + 1, "%zu\t%llx\t%zu\t%zu\t%zu\t%lf", &l->bytes, &h, &l->allocs, &l->abytes, &l->peak, &us) != 6) return 0;
	l->hash = h, l->us = us;
	return 1;
}

int main(int argc, char **argv)
{
	unsigned opts = 0;
	int runs = 3;
	double tpct = -1;
	const char *base = NULL;
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (!strcmp(a, "-t")) opts |= BM_OPT_TEMPLATE;
		else if (!strcmp(a, "--no-chunks")) bm_chunk_min = (size_t)-1 / 4;   /* the whole-text path, for comparing */
		else if (!strcmp(a, "--set") && i + 1 < argc) { if (opts_set(argv[++i])) return 2; }
		else if (!strcmp(a, "-r") && i + 1 < argc) runs = atoi(argv[++i]);
		else if (!strcmp(a, "-c") && i + 1 < argc) base = argv[++i];
		else if (!strcmp(a, "--time") && i + 1 < argc) tpct = atof(argv[++i]);
		else if (!strcmp(a, "--scale")) return scale(opts);
		else if (!strcmp(a, "--shapes")) { for (int k = 0; k < NSHAPES; k++) puts(shapes[k].name); return 0; }
		else if (!strcmp(a, "--synth") && i + 2 < argc) {
			const Shape *s = find_shape(argv[i + 1]);
			if (!s) { fprintf(stderr, "bench: no shape %s (see --shapes)\n", argv[i + 1]); return 2; }
			Buf b = { 0 };
			s->gen(&b, atoi(argv[i + 2]));
			fwrite(b.b, 1, b.n, stdout);
			return 0;
		}
		else { fprintf(stderr, "bench: unknown option %s\n", a); return 2; }
	}
	if (runs < 1) runs = 1;
	/* baseline: path -> line */
	Line *bl = NULL;
	size_t nbl = 0;
	if (base) {
		size_t n;
		char *txt = slurp(base, &n);
		if (!txt) { perror(base); return 2; }
		for (char *p = strtok(txt, "\n"); p; p = strtok(NULL, "\n")) {
			size_t len = strlen(p);
			if (len && p[len - 1] == '\r') p[len - 1] = 0;
			if (!*p || *p == '#') continue;
			bl = realloc(bl, (nbl + 1) * sizeof *bl);
			if (!parse_line(p, &bl[nbl])) { fprintf(stderr, "bench: bad baseline line: %s\n", p); return 2; }
			nbl++;
		}
	}
	char path[4096];
	size_t files = 0, diffs = 0, missing = 0;
	double tot = 0, btot = 0;
	if (!base) printf("# bench report: path, bytes, fnv64 of output, allocs, alloc bytes, peak bytes, best cpu us\n");
	while (fgets(path, sizeof path, stdin)) {
		size_t pl = strlen(path);
		while (pl && (path[pl - 1] == '\n' || path[pl - 1] == '\r')) path[--pl] = 0;
		if (!pl) continue;
		size_t n;
		char *src = slurp(path, &n);
		if (!src) { fprintf(stderr, "bench: cannot read %s\n", path); return 2; }
		Result r;
		if (measure(src, n, opts, runs, &r) < 0) { fprintf(stderr, "bench: out of memory on %s\n", path); return 2; }
		free(src);
		files++;
		tot += r.us;
		if (!base) {
			printf("%s\t%zu\t%016llx\t%zu\t%zu\t%zu\t%.0f\n", path, n, (unsigned long long)r.hash, r.c.allocs, r.c.bytes, r.c.peak, r.us);
			continue;
		}
		Line *b = NULL;
		for (size_t k = 0; k < nbl; k++) if (!strcmp(bl[k].path, path)) { b = &bl[k]; break; }
		if (!b) { printf("NEW      %s (not in the baseline)\n", path); missing++; continue; }
		btot += b->us;
		if (b->hash != r.hash || b->bytes != n) { printf("OUTPUT   %s: formatted text changed\n", path); diffs++; }
		else if (r.c.allocs > b->allocs || r.c.bytes > b->abytes || r.c.peak > b->peak) {
			printf("WORK     %s: allocs %zu -> %zu, bytes %zu -> %zu, peak %zu -> %zu\n", path, b->allocs, r.c.allocs, b->abytes, r.c.bytes, b->peak, r.c.peak);
			diffs++;
		}
	}
	if (!base) return 0;
	int slow = 0;
	if (tpct >= 0 && btot > 0 && tot > btot * (1 + tpct / 100)) {
		printf("TIME     total %.0f ms against %.0f ms baseline (+%.1f%%, budget %.0f%%)\n", tot / 1000, btot / 1000, (tot / btot - 1) * 100, tpct);
		slow = 1;
	}
	printf("files %zu, changed %zu, new %zu, total %.0f ms (baseline %.0f ms)\n", files, diffs, missing, tot / 1000, btot / 1000);
	return diffs || missing || slow;
}
