#include <string.h>
#include "bm.h"

#define W(w, r, p) #w,
static const char *const names[] = { WORDS };
#undef W
#define R 1
#define N 0
#define D 2
#define X 3
#define W(w, r, p) r,
static const unsigned char reserved[] = { WORDS };
#undef W
#define P 1
#define _ 0
#define W(w, r, p) p,
static const unsigned char reserved_pg[] = { WORDS };   /* PostgreSQL */
#undef W
#undef P
#undef _
#undef R
#undef N
#undef D
#undef X

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

int bm_word(const char *s, size_t n)
{
	size_t lo = 0, hi = sizeof names / sizeof *names;
	while (lo < hi) {
		size_t mid = lo + (hi - lo) / 2, i = 0;
		const char *w = names[mid];
		int c = 0;
		for (; i < n && w[i]; i++)
			if ((c = lower((unsigned char)s[i]) - (unsigned char)w[i])) break;
		if (!c) c = i < n ? 1 : w[i] ? -1 : 0;
		if (!c) return (int)mid + 1;
		if (c < 0) hi = mid;
		else lo = mid + 1;
	}
	return 0;
}

/* the word k is one of the dialect's (opts & BM_OPT_DIALECT): X words are PostgreSQL's only */
int bm_known_in(int k, unsigned dialect) { return k > 0 && k < K_COUNT && (reserved[k - 1] != 3 || dialect == BM_OPT_PG); }
int bm_reserved(int k) { return k > 0 && k < K_COUNT && reserved[k - 1] == 1; }
/* T-SQL: R; Db2: R and D; PostgreSQL: its own column */
int bm_reserved_in(int k, unsigned dialect)
{
	if (k <= 0 || k >= K_COUNT) return 0;
	if (dialect == BM_OPT_PG) return reserved_pg[k - 1];
	return reserved[k - 1] == 1 || (dialect && reserved[k - 1] == 2);
}
