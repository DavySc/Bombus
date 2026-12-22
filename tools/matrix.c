/* matrix: the styles build.sh runs the gates in (tests/matrix.txt).

   matrix FILE          writes the table
   matrix --check FILE  reads it back: exit status 1 when a row is not valid or a pair of values is in no row

   There are far too many styles to test each; a bug that needs two options at once is common, one that needs
   three is not.  So the table has every pair of values of every two factors in some row (a covering array),
   chosen greedily and without chance: the same options give the same table.  The factors are the options that
   change the layout (bm_option_info), the dialect, the template flag and tab-width.  A number is tested at its
   least, its most, the preset's and one between.

   A row: dialect, "-t" or "-", and what --set takes: only what is not the preset's (all of the preset:
   preset=bombus).  The first row is the Bombus style.  The library says which rows are valid; one that is not
   (a tab-width beside tabs of another width) is repaired in a factor the pair it is there for does not need. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "opts.h"

enum { MAXF = 64, MAXV = 8, MAXROWS = 1000 };
typedef struct { const char *key; char v[MAXV][16]; int n, preset; } Factor;
static Factor fac[MAXF];
static int nf;
enum { F_DIALECT, F_TEMPLATE, F_TAB, F_OPTIONS };
static unsigned char covered[MAXF][MAXV][MAXF][MAXV];
static int row[MAXROWS][MAXF], nrows;

static void value(Factor *f, const char *v)
{
	for (int i = 0; i < f->n; i++) if (!strcmp(f->v[i], v)) return;
	if (f->n == MAXV) { fprintf(stderr, "matrix: too many values of %s\n", f->key); exit(2); }
	snprintf(f->v[f->n++], sizeof f->v[0], "%s", v);
}
static void number(Factor *f, int v)
{
	char b[16];
	snprintf(b, sizeof b, "%d", v);
	value(f, b);
}
static void factors(void)
{
	fac[F_DIALECT] = (Factor){ "dialect", { "tsql", "db2", "pg" }, 3, 0 };
	fac[F_TEMPLATE] = (Factor){ "template", { "-", "-t" }, 2, 0 };
	fac[F_TAB] = (Factor){ "tab-width", { "0", "2", "8" }, 3, 0 };
	nf = F_OPTIONS;
	for (size_t i = 0; i < bm_option_count(); i++) {
		BmOptionInfo o;
		bm_option_info(i, &o);
		if (!o.layout) continue;
		if (nf == MAXF) { fprintf(stderr, "matrix: too many options\n"); exit(2); }
		Factor *f = &fac[nf++];
		f->key = o.key;
		if (o.values) for (int k = 0; o.values[k]; k++) value(f, o.values[k]);
		else {
			int mid = (o.min + o.max) / 2;
			number(f, o.min), number(f, o.max), value(f, o.preset);
			char b[16];
			snprintf(b, sizeof b, "%d", mid);
			number(f, !strcmp(b, o.preset) ? mid / 2 : mid);
		}
		for (int k = 0; k < f->n; k++) if (!strcmp(f->v[k], o.preset)) f->preset = k;
	}
}

static int valid(const int *r)
{
	BmStyle s = BM_STYLE_INIT;
	BmOptions o = BM_OPTIONS_INIT;
	o.dialect = r[F_DIALECT], o.flags = r[F_TEMPLATE] ? BM_TEMPLATE : 0, o.tab_width = (unsigned)atoi(fac[F_TAB].v[r[F_TAB]]), o.style = &s;
	for (int f = F_OPTIONS; f < nf; f++) if (bm_style_set(&s, fac[f].key, fac[f].v[r[f]], NULL)) { fprintf(stderr, "matrix: %s=%s refused\n", fac[f].key, fac[f].v[r[f]]); exit(2); }
	return !bm_options_check(&o, NULL);
}
static void cover(const int *r)
{
	for (int a = 0; a < nf; a++) for (int b = 0; b < nf; b++) covered[a][r[a]][b][r[b]] = 1;
}
/* the pairs value v of factor f would add to the values r has so far (-1: none yet) */
static int gain(const int *r, int f, int v)
{
	int g = 0;
	for (int k = 0; k < nf; k++) g += k != f && r[k] >= 0 && !covered[f][v][k][r[k]];
	return g;
}
/* the row for the pair a=va, b=vb: every other factor in turn at the value that adds the most pairs */
static void fill(int *r, int a, int va, int b, int vb)
{
	for (int f = 0; f < nf; f++) r[f] = -1;
	r[a] = va, r[b] = vb;
	for (int k = 0; k < nf; k++) {
		int f = (k + nrows * 7) % nf, best = 0, most = -1;   /* each row starts at another factor: the later ones have less choice */
		if (r[f] >= 0) continue;
		for (int j = 0; j < fac[f].n; j++) {
			int v = (j + nrows) % fac[f].n, g = gain(r, f, v);
			if (g > most) most = g, best = v;
		}
		r[f] = best;
	}
	if (valid(r)) return;
	int fix = -1, to = 0, most = -1;
	for (int f = 0; f < nf; f++) {
		if (f == a || f == b) continue;
		int had = r[f];
		for (int v = 0; v < fac[f].n; v++) {
			r[f] = v;
			int g = valid(r) ? gain(r, f, v) : -1;
			if (g > most) most = g, fix = f, to = v;
		}
		r[f] = had;
	}
	if (fix < 0) { fprintf(stderr, "matrix: no valid row has %s=%s and %s=%s\n", fac[a].key, fac[a].v[va], fac[b].key, fac[b].v[vb]); exit(2); }
	r[fix] = to;
}
static int uncovered(int report)
{
	int n = 0;
	for (int a = 0; a < nf; a++) for (int b = a + 1; b < nf; b++)
		for (int va = 0; va < fac[a].n; va++) for (int vb = 0; vb < fac[b].n; vb++) if (!covered[a][va][b][vb]) {
			if (report) { if (n < 20) printf("matrix: no row has %s=%s and %s=%s\n", fac[a].key, fac[a].v[va], fac[b].key, fac[b].v[vb]); }
			n++;
		}
	return n;
}

static void add(int a, int va, int b, int vb)
{
	if (nrows == MAXROWS) { fprintf(stderr, "matrix: too many rows\n"); exit(2); }
	fill(row[nrows], a, va, b, vb);
	cover(row[nrows++]);
}
static int write_table(const char *path)
{
	for (int f = 0; f < nf; f++) row[0][f] = fac[f].preset;
	cover(row[nrows++]);
	for (int a = 0; a < nf; a++) for (int b = a + 1; b < nf; b++)
		for (int va = 0; va < fac[a].n; va++) for (int vb = 0; vb < fac[b].n; vb++) if (!covered[a][va][b][vb]) add(a, va, b, vb);
	FILE *w = fopen(path, "wb");
	if (!w) { perror(path); return 2; }
	fprintf(w, "# styles that have every pair of option values in some row, for the gates of build.sh; written by tools/matrix.c\n# dialect, template, --set\n");
	for (int i = 0; i < nrows; i++) {
		int n = 0;
		fprintf(w, "%s %s ", fac[F_DIALECT].v[row[i][F_DIALECT]], fac[F_TEMPLATE].v[row[i][F_TEMPLATE]]);
		for (int f = F_TAB; f < nf; f++) if (row[i][f] != fac[f].preset) fprintf(w, "%s%s=%s", n++ ? "," : "", fac[f].key, fac[f].v[row[i][f]]);
		fprintf(w, "%s\n", n ? "" : "preset=bombus");
	}
	if (fclose(w)) { perror(path); return 2; }
	printf("matrix: %d rows, %d factors\n", nrows, nf);
	return 0;
}

static int find(const Factor *f, const char *v)
{
	for (int k = 0; k < f->n; k++) if (!strcmp(f->v[k], v)) return k;
	return -1;
}
static int check_table(const char *path)
{
	FILE *in = fopen(path, "rb");
	if (!in) { perror(path); return 2; }
	char line[4096];
	int bad = 0, ln = 0;
	while (fgets(line, sizeof line, in)) {
		ln++;
		line[strcspn(line, "\r\n")] = 0;
		if (!*line || *line == '#') continue;
		int r[MAXF], ok = 1, others = 0;
		for (int f = 0; f < nf; f++) r[f] = fac[f].preset;
		char *d = strtok(line, " "), *t = strtok(NULL, " "), *s = strtok(NULL, " ");
		if (!d || !t || !s || (r[F_DIALECT] = find(&fac[F_DIALECT], d)) < 0 || (r[F_TEMPLATE] = find(&fac[F_TEMPLATE], t)) < 0) { printf("%s:%d: not a row\n", path, ln); bad++; continue; }
		for (char *kv = strtok(s, ","); kv; kv = strtok(NULL, ",")) {
			char *eq = strchr(kv, '=');
			int f = F_TAB;
			if (eq) *eq = 0;
			while (f < nf && strcmp(fac[f].key, kv)) f++;
			if (!eq || f == nf || (r[f] = find(&fac[f], eq + 1)) < 0) { printf("%s:%d: %s is no option of the table, or has a value it does not test\n", path, ln, kv); ok = 0; break; }
		}
		if (ok && !valid(r)) { printf("%s:%d: not a valid style\n", path, ln); ok = 0; }
		for (int f = 0; f < nf; f++) others += r[f] != fac[f].preset;
		if (ok && !nrows && others) { printf("%s:%d: the first row is not the Bombus style\n", path, ln); ok = 0; }
		if (!ok) { bad++; continue; }
		cover(r), nrows++;
	}
	fclose(in);
	int un = uncovered(1);
	printf("matrix: %d rows, %d factors, pairs in no row %d, bad rows %d\n", nrows, nf, un, bad);
	if (un || bad) printf("matrix: write it again with build/matrix.exe %s\n", path);
	return un || bad;
}

int main(int argc, char **argv)
{
	factors();
	if (argc == 2 && argv[1][0] != '-') return write_table(argv[1]);
	if (argc == 3 && !strcmp(argv[1], "--check")) return check_table(argv[2]);
	fprintf(stderr, "usage: matrix FILE | matrix --check FILE\n");
	return 2;
}
