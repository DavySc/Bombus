#include <string.h>
#include "bm.h"

#define W(w, r) #w,
static const char *const names[] = { WORDS };
#undef W
#define R 1
#define N 0
#define D 2
#define W(w, r) r,
static const unsigned char reserved[] = { WORDS };
#undef W
#undef R
#undef N
#undef D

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

int bm_reserved(int k) { return k > 0 && k < K_COUNT && reserved[k - 1] == 1; }
int bm_reserved_in(int k, unsigned dialect) { return k > 0 && k < K_COUNT && (reserved[k - 1] == 1 || (dialect && reserved[k - 1] == 2)); }
