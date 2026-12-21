/* The WebAssembly build of bombus: a flat ABI over the library for
   editors/web/index.mjs, so JavaScript never sees an allocator or a struct
   but the ones asserted below. Built as a WASI reactor (no main):

     zig cc -target wasm32-wasi -mexec-model=reactor -std=c17 -O2 -s -Iinclude -Isrc \
            -o build/bombus.wasm tools/wasm.c src/...

   A style is a BmStyle made with wasm_style_new and wasm_style_set, 0 for the
   Bombus style; what takes one only reads it.  wasm_format and wasm_check
   return a WasmResult (NULL: out of memory) that the caller frees with
   wasm_free_result. Offsets are UTF-8 byte offsets; the JavaScript side
   converts them. The only imports are WASI's clock (time(), for the version
   lint) and, with some versions of its C library, random_get. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "bombus.h"

/* options from the bit flags this program takes on its command line (1 template, 0x10 Db2, 0x20 PostgreSQL, 0x100 unverified) */
enum { OPT_TEMPLATE = 1, OPT_DIALECT = 0x30, OPT_DB2 = 0x10, OPT_PG = 0x20, OPT_UNVERIFIED = 0x100 };
static const BmOptions *OPT(unsigned bits, const BmStyle *style)
{
	static BmOptions ring[16];
	static unsigned next;
	BmOptions *o = &ring[next++ & 15];
	*o = (BmOptions)BM_OPTIONS_INIT;
	o->flags = (bits & OPT_TEMPLATE ? BM_TEMPLATE : 0) | (bits & OPT_UNVERIFIED ? BM_UNVERIFIED : 0);
	o->dialect = (bits & OPT_DIALECT) == OPT_DB2 ? BM_DB2 : (bits & OPT_DIALECT) == OPT_PG ? BM_PG : (bits & OPT_DIALECT) == 0 ? BM_TSQL : -1;
	o->style = style;
	return o;
}

#ifdef __wasm32__
#define EXPORT(name) __attribute__((export_name(name)))
#else   /* a host build (an editor's language server): plain functions */
#define EXPORT(name)
#endif

/* the layouts index.mjs reads: 32-bit fields, in this order */
typedef struct {
	char *text;            /* format: the formatted text (NULL for check) */
	uint32_t textlen;
	uint32_t a, z, oa, oz; /* format: replace src[a, z) by text[oa, oz) */
	BmFinding *findings;   /* format: on the formatted text; check: on the input */
	uint32_t nfindings;
	int32_t status;        /* 0, or 1: a statement was kept as written (format) or a
	                          layout or parse problem was found (check) */
} WasmResult;

typedef struct {
	BmStyle *style;        /* the style found, for wasm_style_free */
	BmShown *shown;        /* one per option */
	uint32_t findings, preset_findings, skipped, tokens;
} WasmInfer;

#ifdef __wasm32__
_Static_assert(sizeof(BmFinding) == 24, "BmFinding: at, rule, msg, fix, want, have");
_Static_assert(sizeof(WasmResult) == 36, "WasmResult: nine 32-bit fields");
_Static_assert(sizeof(WasmInfer) == 24, "WasmInfer: six 32-bit fields");
_Static_assert(sizeof(BmShown) == 12, "BmShown: how, places, against");
_Static_assert(sizeof(BmText) == 8, "BmText: src, len");
_Static_assert(sizeof(BmOptionInfo) == 36, "BmOptionInfo: key, doc, kind, values, min, max, preset, layout, advanced");
_Static_assert(BM_SHOWN_NO == 0 && BM_SHOWN_GUESSED == 1 && BM_SHOWN_YES == 2 && BM_SHOWN_MIXED == 3, "HOW of index.mjs");
_Static_assert(BMS_OFF == 1 && BMS_INFO == 2 && BMS_WARNING == 3 && BMS_ERROR == 4, "SEVERITY of index.mjs");
_Static_assert(BM_KIND_ENUM == 0 && BM_KIND_INT == 1, "the kinds of index.mjs");
#endif

EXPORT("wasm_alloc") void *wasm_alloc(size_t n) { return malloc(n ? n : 1); }
EXPORT("wasm_free") void wasm_free(void *p) { free(p); }

EXPORT("wasm_free_result") void wasm_free_result(WasmResult *r)
{
	if (!r) return;
	bm_free_text(NULL, r->text);
	bm_free_findings(NULL, r->findings);
	free(r);
}

/* formats src[0, len); range: only the tokens that start in bytes [a, z), else
   all of it. The result's a, z, oa, oz are bm_edit's: the smallest edit that
   turns src into the formatted text (for the range) */
EXPORT("wasm_format") WasmResult *wasm_format(const char *src, size_t len, unsigned opts, const BmStyle *style, int range, size_t a, size_t z)
{
	WasmResult *r = calloc(1, sizeof *r);
	if (!r) return NULL;
	char *o;
	size_t on, nf;
	BmFinding *fs;
	if (bm_format(src, len, OPT(opts, style), &o, &on, &fs, &nf) < 0) { free(r); return NULL; }
	r->text = o, r->textlen = (uint32_t)on, r->findings = fs, r->nfindings = (uint32_t)nf;
	for (size_t k = 0; k < nf; k++) if (fs[k].rule < BM_WHITESPACE) r->status = 1;
	if (!range) a = 0, z = len;
	if (a > len) a = len;
	if (z > len) z = len;
	if (z < a) z = a;
	size_t oa, oz;
	if (bm_edit(src, len, o, on, OPT(opts, style), &a, &z, &oa, &oz) < 0) { wasm_free_result(r); return NULL; }
	r->a = (uint32_t)a, r->z = (uint32_t)z, r->oa = (uint32_t)oa, r->oz = (uint32_t)oz;
	return r;
}

/* checks src[0, len): every finding, lint included (the caller filters) */
EXPORT("wasm_check") WasmResult *wasm_check(const char *src, size_t len, unsigned opts, const BmStyle *style)
{
	WasmResult *r = calloc(1, sizeof *r);
	if (!r) return NULL;
	BmFinding *fs;
	size_t nf;
	if (bm_check(src, len, OPT(opts, style), &fs, &nf, NULL) < 0) { free(r); return NULL; }
	r->findings = fs, r->nfindings = (uint32_t)nf;
	for (size_t k = 0; k < nf; k++) if (!bm_rule_is_lint(fs[k].rule)) r->status = 1;
	return r;
}

/* the style: made, changed (NULL: done, else why not, static text), read (option i as text, static until the next
   call) and freed */
EXPORT("wasm_style_new") BmStyle *wasm_style_new(void)
{
	BmStyle *s = malloc(sizeof *s);
	if (s) *s = (BmStyle)BM_STYLE_INIT;
	return s;
}
EXPORT("wasm_style_set") const char *wasm_style_set(BmStyle *s, const char *key, const char *value)
{
	const char *why = NULL;
	return bm_style_set(s, key, value, &why) ? why : NULL;
}
EXPORT("wasm_style_get") const char *wasm_style_get(const BmStyle *s, size_t i)
{
	static char buf[16];
	return bm_style_get(OPT(0, s), i, buf, sizeof buf) ? NULL : buf;
}
EXPORT("wasm_style_free") void wasm_style_free(BmStyle *s) { free(s); }

/* option i's BmOptionInfo, static until the next call; NULL past the last */
EXPORT("wasm_option") const BmOptionInfo *wasm_option(size_t i)
{
	static BmOptionInfo info;
	return bm_option_info(i, &info) ? NULL : &info;
}

EXPORT("wasm_free_infer") void wasm_free_infer(WasmInfer *r)
{
	if (!r) return;
	free(r->style);
	free(r->shown);
	free(r);
}

/* the style of n example texts, which lie one after another at src: text k is lens[k] bytes */
EXPORT("wasm_infer") WasmInfer *wasm_infer(const char *src, const uint32_t *lens, size_t n, unsigned opts)
{
	WasmInfer *r = calloc(1, sizeof *r);
	BmText *t = malloc((n + 1) * sizeof *t);
	BmInferStats st;
	if (r && t) {
		r->style = wasm_style_new();
		r->shown = calloc(bm_option_count(), sizeof *r->shown);
		for (size_t k = 0; k < n; k++) t[k] = (BmText){ src, lens[k] }, src += lens[k];
		if (r->style && r->shown && !bm_infer(t, n, OPT(opts, NULL), r->style, r->shown, &st)) {
			r->findings = (uint32_t)st.findings, r->preset_findings = (uint32_t)st.preset_findings;
			r->skipped = (uint32_t)st.skipped, r->tokens = (uint32_t)st.tokens;
			free(t);
			return r;
		}
	}
	free(t);
	wasm_free_infer(r);
	return NULL;
}

EXPORT("wasm_rule_severity") int wasm_rule_severity(int rule, unsigned opts, const BmStyle *style) { return bm_rule_severity(OPT(opts, style), rule); }
EXPORT("wasm_rule_name") const char *wasm_rule_name(int rule) { return bm_rule_name(rule); }
EXPORT("wasm_rule_is_lint") int wasm_rule_is_lint(int rule) { return bm_rule_is_lint(rule); }
EXPORT("wasm_rule_count") int wasm_rule_count(void) { return BM_RULE_COUNT; }
