/* infercheck: does bm_infer find a style from texts written in it?

   infercheck [--db2|--pg] [-n ROUNDS] [-s SEED] [-e EXAMPLES] [--noise PERCENT] [-v] < LIST

   Each round draws a random valid style, writes EXAMPLES texts of LIST in it (with --noise, that share of their
   lines gets a wrong indentation, or a word in the wrong case), derives a style from them, and writes other texts
   of LIST in both styles.  Every option the examples show must be the hidden style's, or a stricter one where that
   leaves the choice to the author (the examples may keep to one form by chance), or the style found must write the
   examples just the same (a file indented with tabs does not say how wide they are): else the exit status is 1.  With
   noise a wrong one is only counted.  Also printed: the share of the other texts' lines that are the same in both
   styles, and in the Bombus style, which is what guessing nothing gets. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "opts.h"

static uint64_t rng;
static uint32_t rnd(uint32_t n) { rng ^= rng << 13, rng ^= rng >> 7, rng ^= rng << 17; return n ? (uint32_t)(rng % n) : 0; }

static char *slurp(const char *path, size_t *n)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	size_t cap = 1 << 16;
	char *b = malloc(cap + 1);
	*n = 0;
	for (size_t k; b && (k = fread(b + *n, 1, cap - *n, f)) > 0; ) if ((*n += k) == cap) b = realloc(b, (cap *= 2) + 1);
	fclose(f);
	return b;
}
static char *format(const char *s, size_t n, unsigned opts, const BmStyle *st, size_t *on)
{
	BmOptions o = bm_options_from_bits(opts);
	o.style = st;
	char *out;
	if (bm_format(s, n, &o, &out, on, NULL, NULL)) { fprintf(stderr, "infercheck: format failed\n"); exit(2); }
	return out;
}
static size_t layout_findings(const BmText *t, size_t n, const BmOptions *opt, const BmStyle *st)
{
	BmOptions o = *opt;
	o.style = st;
	size_t c = 0;
	for (size_t i = 0; i < n; i++) {
		BmFinding *f;
		size_t nf;
		if (bm_check(t[i].src, t[i].len, &o, &f, &nf, NULL)) { fprintf(stderr, "infercheck: check failed\n"); exit(2); }
		for (size_t k = 0; k < nf; k++) c += f[k].rule >= BM_WHITESPACE && f[k].rule <= BM_BREAK;
		bm_free_findings(NULL, f);
	}
	return c;
}
/* lines that are the same, walking both; *all: the lines of a */
static size_t same_lines(const char *a, size_t an, const char *b, size_t bn, size_t *all)
{
	size_t same = 0;
	const char *ae = a + an, *be = b + bn;
	while (a < ae) {
		const char *x = memchr(a, '\n', (size_t)(ae - a));
		x = x ? x + 1 : ae;
		++*all;
		/* the same line in the next few of b (a line more or less in one text does not spoil the rest) */
		const char *p = b;
		for (int k = 0; k < 4 && p < be; k++) {
			const char *y = memchr(p, '\n', (size_t)(be - p));
			y = y ? y + 1 : be;
			if (y - p == x - a && !memcmp(p, a, (size_t)(x - a))) { same++, b = y; break; }
			p = y;
		}
		a = x;
	}
	return same;
}
static char *noisy(const char *s, size_t n, unsigned percent, size_t *on)
{
	char *o = malloc(n * 2 + 64);
	size_t k = 0, i = 0;
	while (i < n) {
		size_t e = i;
		while (e < n && s[e] != '\n') e++;
		int hit = e > i && rnd(100) < percent, flip = hit && rnd(2);
		if (hit && !flip) { for (uint32_t w = 1 + rnd(3); w; w--) o[k++] = ' '; }
		for (; i < e; i++) o[k++] = flip && ((s[i] | 32) >= 'a' && (s[i] | 32) <= 'z') ? (char)(s[i] ^ 32) : s[i];
		if (i < n) o[k++] = s[i++];
	}
	*on = k;
	return o;
}

int main(int argc, char **argv)
{
	unsigned opts = 0, noise = 0;
	int rounds = 100, verbose = 0;
	size_t examples = 3;
	uint64_t seed = 1;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--db2")) opts = BM_OPT_DB2;
		else if (!strcmp(argv[i], "--pg")) opts = BM_OPT_PG;
		else if (!strcmp(argv[i], "-v")) verbose = 1;
		else if (!strcmp(argv[i], "-n") && i + 1 < argc) rounds = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-s") && i + 1 < argc) seed = strtoull(argv[++i], NULL, 10);
		else if (!strcmp(argv[i], "-e") && i + 1 < argc) examples = (size_t)atoi(argv[++i]);
		else if (!strcmp(argv[i], "--noise") && i + 1 < argc) noise = (unsigned)atoi(argv[++i]);
		else { fprintf(stderr, "usage: infercheck [--db2|--pg] [-n ROUNDS] [-s SEED] [-e EXAMPLES] [--noise PERCENT] [-v] < LIST\n"); return 2; }
	}
	static char *text[4096];
	static size_t len[4096];
	size_t n = 0;
	char path[4096];
	while (n < 4096 && fgets(path, sizeof path, stdin)) {
		path[strcspn(path, "\r\n")] = 0;
		if (!*path || !(text[n] = slurp(path, &len[n]))) continue;
		/* a text with a statement kept as written shows that statement's own style: not one to learn from */
		char *o;
		size_t on, nf, kept = 0;
		BmFinding *f;
		if (bm_format(text[n], len[n], OPT(opts), &o, &on, &f, &nf)) return 2;
		for (size_t i = 0; i < nf; i++) kept += f[i].rule < BM_WHITESPACE;
		bm_free_text(NULL, o), bm_free_findings(NULL, f);
		if (kept) free(text[n]); else n++;
	}
	if (n < 2) { fprintf(stderr, "infercheck: at least two files\n"); return 2; }
	size_t same[2] = { 0 }, lines[2] = { 0 }, exact = 0, claimed = 0, stricter = 0, same_text = 0, wrong = 0;
	double secs = 0;
	for (int r = 0; r < rounds; r++) {
		rng = (seed * 1000003u + (uint64_t)r * 7919u) * 2654435761u + 1;
		opts_random(rnd);
		BmStyle hidden = opts_style;
		BmText ex[64];
		size_t ne = examples < 64 ? examples : 64;
		size_t pick[64];
		for (size_t i = 0; i < ne; i++) {
			pick[i] = rnd((uint32_t)n);
			size_t on;
			char *o = format(text[pick[i]], len[pick[i]], opts, &hidden, &on);
			if (noise) { char *z = noisy(o, on, noise, &on); bm_free_text(NULL, o); o = z; }
			ex[i] = (BmText){ o, on };
		}
		size_t held[8];
		for (int k = 0; k < 8; k++) held[k] = rnd((uint32_t)n);
		BmOptions o = bm_options_from_bits(opts);
		BmStyle got, none = BM_STYLE_INIT;
		BmShown sh[128];
		clock_t t0 = clock();
		if (bm_option_count() > 128 || bm_infer(ex, ne, &o, &got, sh, NULL)) { fprintf(stderr, "infercheck: bm_infer failed\n"); return 2; }
		secs += (double)(clock() - t0) / CLOCKS_PER_SEC;
		for (int m = 0; m < 2; m++) {
			size_t s = 0, l = 0;
			for (int k = 0; k < 8; k++) {
				size_t an, bn;
				char *a = format(text[held[k]], len[held[k]], opts, &hidden, &an), *b = format(a, an, opts, m ? &none : &got, &bn);
				s += same_lines(a, an, b, bn, &l);
				bm_free_text(NULL, a), bm_free_text(NULL, b);
			}
			same[m] += s, lines[m] += l;
			if (!m) exact += s == l;
			if (!m && verbose && s != l) printf("round %d: %zu of %zu held-out lines; --set %s\n", r, s, l, opts_text);
		}
		BmOptions h = o, g = o;
		h.style = &hidden, g.style = &got;
		for (size_t i = 0; i < bm_option_count(); i++) {
			char a[16], b[16];
			BmOptionInfo inf;
			bm_option_info(i, &inf);
			if (sh[i].how != BM_SHOWN_YES && sh[i].how != BM_SHOWN_MIXED) continue;
			bm_style_get(&h, i, a, sizeof a), bm_style_get(&g, i, b, sizeof b);
			claimed++;
			if (!strcmp(a, b)) continue;
			if (!strcmp(a, "keep")) { stricter++; continue; }
			/* the examples do not tell the two apart (tabs of 4 or 5; and/or one indent in or under the first condition of a where alone on its line) */
			BmStyle as = got;
			bm_style_set(&as, inf.key, a, NULL);
			if (!noise && layout_findings(ex, ne, &o, &got) <= layout_findings(ex, ne, &o, &as)) { same_text++; continue; }
			wrong++;
			if (verbose || !noise) printf("WRONG round %d (seed %llu): %s is %s, derived %s (places %zu, against %zu); --set %s\n", r, (unsigned long long)seed, inf.key, a, b, sh[i].places, sh[i].against, opts_text);
		}
		for (size_t i = 0; i < ne; i++) if (noise) free((char *)ex[i].src); else bm_free_text(NULL, (char *)ex[i].src);
	}
	printf("infer: rounds %d, options shown %zu, stricter %zu, another that writes the examples the same %zu, wrong %zu; other texts: lines right %.2f%% (the Bombus style: %.2f%%), all right in %zu rounds; %.0f ms a round\n",
	       rounds, claimed, stricter, same_text, wrong, 100.0 * same[0] / lines[0], 100.0 * same[1] / lines[1], exact, 1000 * secs / rounds);
	return wrong && !noise;
}
