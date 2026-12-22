/* fuzz: a mutation fuzzer for the lexer, parser, checker and formatter.

   fuzz [-t] [--db2|--pg] [--set KEY=VALUE[,..] | --styles] [-n ITERATIONS] [-s SEED] [-i ITERATION] [-o DIR] < LIST

   Each iteration takes a file of LIST (read once), applies 1 to 8 random
   mutations (spans deleted, duplicated or moved, bytes replaced, words and
   punctuation of T-SQL inserted, line breaks and whitespace inserted, the text
   cut short) and runs bm_check and bm_format on it (with -t as templates in
   every other iteration, else in none). It requires:
   - no crash (a signal handler writes the input to DIR/crash.sql);
   - bm_format returns 0 and its result formats to itself: fmt(fmt(x)) =
     fmt(x) (from outside, without the statements a first call kept);
   - the checker and the formatter agree: when formatting changes the text,
     bm_check reports a finding that is not lint (a --check gate must not pass
     a file that -w then rewrites);
   - in another style than the Bombus style: no statement is kept as written that the Bombus style lays out;
   With --styles each iteration has a random valid style of its own.  It reports the slowest call. An iteration is reproducible from the seed
   and its number: -i ITERATION runs that one alone and writes its input to
   DIR/input.sql. Built with -fsanitize=undefined -fsanitize-trap=undefined by
   build.sh, so undefined behaviour traps and counts as a crash. */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "opts.h"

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

static uint64_t rng;
static uint32_t rnd(uint32_t n)
{
	rng ^= rng << 13, rng ^= rng >> 7, rng ^= rng << 17;
	return n ? (uint32_t)(rng % n) : 0;
}

typedef struct { char *b; size_t n, cap; } Buf;
static void put(Buf *o, const char *s, size_t n)
{
	if (o->n + n + 1 > o->cap) {
		o->cap = (o->n + n + 1) * 2;
		o->b = realloc(o->b, o->cap);
		if (!o->b) { fprintf(stderr, "out of memory\n"); exit(2); }
	}
	memcpy(o->b + o->n, s, n);
	o->n += n;
}

static void write_file(const char *dir, const char *name, const char *s, size_t n)
{
	char p[4096];
	snprintf(p, sizeof p, "%s/%s", dir, name);
	FILE *w = fopen(p, "wb");
	if (w) fwrite(s, 1, n, w), fclose(w);
}

/* the input under test, for the crash handler */
static const char *cur_text, *cur_dir = ".";
static size_t cur_n;
static long cur_iteration;
static void on_crash(int sig)
{
	write_file(cur_dir, "crash.sql", cur_text, cur_n);
	fprintf(stderr, "\nCRASH (signal %d) in iteration %ld: input in %s/crash.sql\n", sig, cur_iteration, cur_dir);
	fflush(stderr);
	_Exit(3);
}

static const char *const pieces[] = {
	"(", ")", "((", "))", ",", ";", ".", "'", "''", "\"", "[", "]", "]]", "--", "-- x\n", "/*", "*/", "/* c */",
	"\n", "\r\n", "\r", "\t", "\f", "\v", "\n\r\n", "  ", "    ", "\n\n\n", "@", "@@", "@x", "#t", "N'", "0x", "1e", "=", "<>", "::",
	"+", "-", "*", "/", "%", "&", "|", "^", "~", "!", "<", ">", ":", "\xC3\xA9", "\xEF\xBB\xBF", "\xFF", "\0",
	" select ", " from ", " where ", " and ", " or ", " join ", " on ", " begin ", " end ", " case ", " when ",
	" then ", " else ", " if ", " while ", " union all ", " with ", " as ", " exists ", " not ", " in ", " set ",
	" declare ", " insert into ", " values ", " update ", " delete ", " merge ", " go\n", "\ngo\n", " exec ",
	" create procedure p\n", " over (", " partition by ", " order by ", " group by ", " having ", " top 1 ",
	" try ", " catch ", " return ", " throw ", " cursor ", " for ", " output ", " into ", " is null ",
	"[PARAM]", "[[", "\n[LINE]\n", " -- fmt: off\n", " -- fmt: on\n",
};

/* x mutated in place into o */
static void mutate(const char *x, size_t n, Buf *o)
{
	o->n = 0;
	put(o, x, n);
	int count = 1 + (int)rnd(8);
	Buf t = { 0 };
	for (int c = 0; c < count; c++) {
		size_t len = o->n, at = rnd((uint32_t)len + 1), span = 1 + rnd(rnd(4) ? 20 : 400);
		if (at + span > len) span = len - at;
		t.n = 0;
		switch (rnd(8)) {
		case 0:   /* delete a span */
			put(&t, o->b, at), put(&t, o->b + at + span, len - at - span);
			break;
		case 1: { /* duplicate a span elsewhere */
			size_t to = rnd((uint32_t)len + 1);
			put(&t, o->b, to), put(&t, o->b + at, span), put(&t, o->b + to, len - to);
			break;
		}
		case 2:   /* a byte replaced */
			put(&t, o->b, len);
			if (len) t.b[rnd((uint32_t)len)] = (char)rnd(256);
			break;
		case 3: case 4: case 5: {   /* a piece inserted */
			const char *p = pieces[rnd(sizeof pieces / sizeof *pieces)];
			size_t pn = p[0] ? strlen(p) : 1;
			put(&t, o->b, at), put(&t, p, pn), put(&t, o->b + at, len - at);
			break;
		}
		case 6: { /* a span moved */
			put(&t, o->b, at), put(&t, o->b + at + span, len - at - span);
			size_t to = rnd((uint32_t)t.n + 1);
			Buf u = { 0 };
			put(&u, t.b, to), put(&u, o->b + at, span), put(&u, t.b + to, t.n - to);
			free(t.b), t = u;
			break;
		}
		case 7:   /* cut short */
			put(&t, o->b, at);
			break;
		}
		Buf s = *o; *o = t; t = s;
	}
	free(t.b);
}

static double now(void) { return (double)clock() / CLOCKS_PER_SEC; }

int main(int argc, char **argv)
{
	long iterations = 10000, only = -1;
	uint64_t seed = 1;
	int templates = 0, styles = 0;
	unsigned dialect = 0;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-t")) templates = 1;
		else if (!strcmp(argv[i], "--db2")) dialect = BM_OPT_DB2;
		else if (!strcmp(argv[i], "--styles")) styles = 1;
		else if (!strcmp(argv[i], "--set") && i + 1 < argc) { if (opts_set(argv[++i])) return 2; }
		else if (!strcmp(argv[i], "--pg")) dialect = BM_OPT_PG;
		else if (!strcmp(argv[i], "-n") && i + 1 < argc) iterations = atol(argv[++i]);
		else if (!strcmp(argv[i], "-s") && i + 1 < argc) seed = strtoull(argv[++i], NULL, 10);
		else if (!strcmp(argv[i], "-i") && i + 1 < argc) only = atol(argv[++i]);
		else if (!strcmp(argv[i], "-o") && i + 1 < argc) cur_dir = argv[++i];
		else { fprintf(stderr, "usage: fuzz [-t] [--db2|--pg] [--set KEY=VALUE[,..] | --styles] [-n ITERATIONS] [-s SEED] [-i ITERATION] [-o DIR] < LIST\n"); return 2; }
	}
	signal(SIGSEGV, on_crash), signal(SIGILL, on_crash), signal(SIGFPE, on_crash), signal(SIGABRT, on_crash);
	char **text = NULL;
	size_t *len = NULL, nfiles = 0, cap = 0;
	char path[4096];
	while (fgets(path, sizeof path, stdin)) {
		path[strcspn(path, "\r\n")] = 0;
		if (!*path) continue;
		size_t n;
		char *b = slurp(path, &n);
		if (!b) continue;
		if (nfiles == cap) {
			cap = cap ? cap * 2 : 256;
			text = realloc(text, cap * sizeof *text), len = realloc(len, cap * sizeof *len);
			if (!text || !len) return 2;
		}
		text[nfiles] = b, len[nfiles++] = n;
	}
	if (!nfiles) { fprintf(stderr, "no files\n"); return 2; }
	Buf x = { 0 };
	size_t bad = 0, newkept = 0, kept = 0, partly = 0, disagree = 0;
	double slowest = 0;
	long slowest_at = -1;
	for (long it = only >= 0 ? only : 0; it < (only >= 0 ? only + 1 : iterations); it++) {
		rng = (seed * 1000003u + (uint64_t)it * 7919u) * 2654435761u + 1;
		size_t f = rnd((uint32_t)nfiles);
		mutate(text[f], len[f], &x);
		if (styles) opts_random(rnd);
		unsigned opts = (templates && (it & 1) ? BM_OPT_TEMPLATE : 0) | dialect;
		cur_text = x.b ? x.b : "", cur_n = x.n, cur_iteration = it;
		if (only >= 0) write_file(cur_dir, "input.sql", cur_text, cur_n);
		if (styles && only >= 0) printf("--set %s\n", opts_text);
		double t0 = now();
		BmFinding *fs;
		size_t nf, style = 0;
		if (bm_check(cur_text, cur_n, OPT(opts), &fs, &nf, NULL) < 0) { printf("iteration %ld: check out of memory\n", it); bad++; }
		else {
			for (size_t i = 0; i < nf; i++) style += !bm_rule_is_lint(fs[i].rule);
			bm_free_findings(NULL, fs);
		}
		char *o, *o2;
		size_t on, on2, nformat = 0;
		if (bm_format(cur_text, cur_n, OPT(opts), &o, &on, &fs, &nf) < 0) { printf("iteration %ld: format out of memory\n", it); bad++; continue; }
		for (size_t i = 0; i < nf; i++) nformat += fs[i].rule == BM_FORMAT;
		bm_free_findings(NULL, fs);
		/* no new fallback: what the Bombus style lays out, every style does (a style must not make the formatter give up) */
		if (nformat && bm_style_id(OPT(opts)) != bm_style_id(NULL)) {
			BmOptions d = *OPT(opts);
			d.style = NULL;
			char *od;
			size_t odn, dn, dformat = 0;
			BmFinding *df;
			if (bm_format(cur_text, cur_n, &d, &od, &odn, &df, &dn) == 0) {
				for (size_t i = 0; i < dn; i++) dformat += df[i].rule == BM_FORMAT;
				bm_free_findings(NULL, df);
				bm_free_text(NULL, od);
				if (!dformat) {
					bad++, newkept++;
					if (newkept <= 200 || only >= 0) printf("iteration %ld (file %zu%s): kept as written in this style, not in the Bombus style\n", it, f, (opts & BM_OPT_TEMPLATE) ? ", template" : "");
				}
			}
		}
		if (nformat) { if (on == cur_n && !memcmp(o, cur_text, on)) kept++; else partly++; }
		if (!style && (on != cur_n || (on && memcmp(o, cur_text, on)))) {
			disagree++;
			if (disagree <= 200 || only >= 0) printf("iteration %ld (file %zu%s): the formatter changes the text, the checker finds nothing\n", it, f, (opts & BM_OPT_TEMPLATE) ? ", template" : "");
		}
		/* from outside: the result formats to itself */
		if (bm_format(o, on, OPT(opts), &o2, &on2, &fs, &nf) < 0) { printf("iteration %ld: format out of memory\n", it); bad++; }
		else {
			if (on2 != on || (on && memcmp(o, o2, on))) {
				bad++;
				printf("iteration %ld (file %zu%s): fmt(fmt(x)) != fmt(x)%s\n", it, f, (opts & BM_OPT_TEMPLATE) ? ", template" : "", nformat ? " (statements kept)" : "");
			}
			bm_free_findings(NULL, fs);
			bm_free_text(NULL, o2);
		}
		bm_free_text(NULL, o);
		double dt = now() - t0;
		if (dt > slowest) slowest = dt, slowest_at = it;
		if (only < 0 && (it + 1) % 5000 == 0) fprintf(stderr, "  %ld iterations\n", it + 1);
	}
	bad += disagree;
	fprintf(stderr, "iterations %ld (files %zu, seed %llu): problems %zu (check and format disagree: %zu, kept only in this style: %zu); kept as written %zu, statements kept in %zu; slowest %.3f s (iteration %ld)\n",
	        only >= 0 ? 1 : iterations, nfiles, (unsigned long long)seed, bad, disagree, newkept, kept, partly, slowest, slowest_at);
	return bad ? 1 : 0;
}
