/* For the tools and tests: options from the bit flags they take (1 template, 0x10 Db2, 0x20 PostgreSQL, 0x100
   unverified) and from `--set KEY=VALUE` arguments.  One style per process: opts_set changes it for every OPT after it. */
#ifndef BM_TOOL_OPTS_H
#define BM_TOOL_OPTS_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bm.h"

static BmStyle opts_style = BM_STYLE_INIT;
static unsigned opts_tab;   /* BmOptions.tab_width: --set tab-width=N, no part of BmStyle */

/* KEY=VALUE, or several with commas between; 0, or -1 with a message on stderr */
static inline int opts_set(const char *arg)
{
	while (*arg) {
		char k[64], v[64];
		size_t n = strcspn(arg, "=,"), m;
		if (arg[n] != '=' || n >= sizeof k) { fprintf(stderr, "--set wants KEY=VALUE, not %s\n", arg); return -1; }
		memcpy(k, arg, n), k[n] = 0, arg += n + 1;
		m = strcspn(arg, ",");
		if (m >= sizeof v) m = sizeof v - 1;
		memcpy(v, arg, m), v[m] = 0, arg += m;
		if (*arg == ',') arg++;
		if (!strcmp(k, "tab-width")) {
			char *end;
			unsigned long tab = strtoul(v, &end, 10);
			if (*end || end == v || tab > 16) { fprintf(stderr, "--set tab-width=%s: a whole number up to 16\n", v); return -1; }
			opts_tab = (unsigned)tab;
			continue;
		}
		const char *why;
		if (bm_style_set(&opts_style, k, v, &why)) { fprintf(stderr, "--set %s=%s: %s\n", k, v, why); return -1; }
	}
	return 0;
}

/* a random valid style (--styles): each option that changes the layout is the preset's in 6 of 10; the text of it
   (KEY=VALUE,.. for --set) in opts_text */
static char opts_text[2048];
static inline void opts_random(uint32_t (*rnd)(uint32_t))
{
	size_t n = 0;
	opts_style = (BmStyle)BM_STYLE_INIT;
	opts_text[0] = 0;
	for (size_t i = 0; i < bm_option_count(); i++) {
		BmOptionInfo o;
		char v[16];
		bm_option_info(i, &o);
		if (!o.layout || rnd(10) < 6) continue;
		if (o.values) {
			uint32_t k = 0;
			while (o.values[k]) k++;
			snprintf(v, sizeof v, "%s", o.values[rnd(k)]);
		} else snprintf(v, sizeof v, "%d", o.min + (int)rnd((uint32_t)(o.max - o.min + 1)));
		if (!strcmp(v, o.preset)) continue;
		if (bm_style_set(&opts_style, o.key, v, NULL)) { fprintf(stderr, "%s=%s refused\n", o.key, v); continue; }
		n += (size_t)snprintf(opts_text + n, sizeof opts_text - n, "%s%s=%s", n ? "," : "", o.key, v);
	}
}

/* a pointer to options made from the bits (the last 16 stay valid) */
static inline const BmOptions *bm_opts_ring(unsigned bits, long today, const BmAlloc *al)
{
	static BmOptions ring[16];
	static unsigned next;
	BmOptions *o = &ring[next++ & 15];
	*o = bm_options_from_bits(bits);
	o->today = today;
	o->tab_width = opts_tab;
	o->style = &opts_style;
	if (al) o->alloc = *al;
	return o;
}
#define OPT(bits) bm_opts_ring((bits), 0, NULL)
#define OPTA(bits, al) bm_opts_ring((bits), 0, (al))
#define OPTT(bits, today) bm_opts_ring((bits), (today), NULL)
#define OPTTA(bits, today, al) bm_opts_ring((bits), (today), (al))
#endif
