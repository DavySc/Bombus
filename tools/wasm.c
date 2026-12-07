/* The WebAssembly build of bombus: a flat ABI over the library for
   editors/web/bombus.mjs, so JavaScript never sees an allocator or a struct
   but the two below. Built as a WASI reactor (no main):

     zig cc -target wasm32-wasi -mexec-model=reactor -std=c17 -O2 -s -Iinclude -Isrc \
            -o build/bombus.wasm tools/wasm.c src/...

   Every call returns a WasmResult (NULL: out of memory) that the caller frees
   with wasm_free_result. Offsets are UTF-8 byte offsets; the JavaScript side
   converts them. The only import is WASI's clock (time(), for the version
   lint). */
#include <stdint.h>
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

#ifdef __wasm32__
#define EXPORT(name) __attribute__((export_name(name)))
#else   /* a host build (an editor's language server): plain functions */
#define EXPORT(name)
#endif

/* the layout bombus.mjs reads: 32-bit fields, in this order */
typedef struct {
	char *text;            /* format: the formatted text (NULL for check) */
	uint32_t textlen;
	uint32_t a, z, oa, oz; /* format: replace src[a, z) by text[oa, oz) */
	BmFinding *findings;   /* format: on the formatted text; check: on the input */
	uint32_t nfindings;
	int32_t status;        /* 0, or 1: a statement was kept as written (format) or a
	                          layout or parse problem was found (check) */
} WasmResult;

#ifdef __wasm32__
_Static_assert(sizeof(BmFinding) == 24, "BmFinding: at, rule, msg, fix, want, have");
_Static_assert(sizeof(WasmResult) == 36, "WasmResult: nine 32-bit fields");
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
EXPORT("wasm_format") WasmResult *wasm_format(const char *src, size_t len, unsigned opts, int range, size_t a, size_t z)
{
	WasmResult *r = calloc(1, sizeof *r);
	if (!r) return NULL;
	char *o;
	size_t on, nf;
	BmFinding *fs;
	if (bm_format(src, len, OPT(opts), &o, &on, &fs, &nf) < 0) { free(r); return NULL; }
	r->text = o, r->textlen = (uint32_t)on, r->findings = fs, r->nfindings = (uint32_t)nf;
	for (size_t k = 0; k < nf; k++) if (fs[k].rule < BM_WHITESPACE) r->status = 1;
	if (!range) a = 0, z = len;
	if (a > len) a = len;
	if (z > len) z = len;
	if (z < a) z = a;
	size_t oa, oz;
	if (bm_edit(src, len, o, on, OPT(opts), &a, &z, &oa, &oz) < 0) { wasm_free_result(r); return NULL; }
	r->a = (uint32_t)a, r->z = (uint32_t)z, r->oa = (uint32_t)oa, r->oz = (uint32_t)oz;
	return r;
}

/* checks src[0, len): every finding, lint included (the caller filters) */
EXPORT("wasm_check") WasmResult *wasm_check(const char *src, size_t len, unsigned opts)
{
	WasmResult *r = calloc(1, sizeof *r);
	if (!r) return NULL;
	BmFinding *fs;
	size_t nf;
	if (bm_check(src, len, OPT(opts), &fs, &nf, NULL) < 0) { free(r); return NULL; }
	r->findings = fs, r->nfindings = (uint32_t)nf;
	for (size_t k = 0; k < nf; k++) if (!bm_rule_is_lint(fs[k].rule)) r->status = 1;
	return r;
}

EXPORT("wasm_rule_name") const char *wasm_rule_name(int rule) { return bm_rule_name(rule); }
EXPORT("wasm_rule_is_lint") int wasm_rule_is_lint(int rule) { return bm_rule_is_lint(rule); }
EXPORT("wasm_rule_count") int wasm_rule_count(void) { return BM_RULE_COUNT; }
