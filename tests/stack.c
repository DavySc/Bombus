/* The parser recurses, but never deeper than its limit: a tiny stack is enough for any nesting.
   Runs bm_format and bm_check on deeply nested input in a thread whose stack is STACK bytes. The worst
   shape needs between 128 and 256 KB (measured: 128 KB overflows, 256 KB does not), so 512 KB leaves
   a margin; the main thread of Windows has 1 MB, zig's default is 16 MB, WebAssembly toolchains
   differ (emscripten: 64 KB, build with -sSTACK_SIZE=524288). A crash is the failure. */
#define _XOPEN_SOURCE 700
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif
#include "bombus.h"

#ifndef STACK
#define STACK 524288
#endif

static const struct { const char *name, *open, *mid, *close, *tail; } shapes[] = {
	{ "parens", "select ", "(", "1", ")" }, { "subqueries", "select ", "(select ", "1", ")" },
	{ "begin", "", "begin\n", "select 1\n", "end\n" }, { "begin try", "", "begin try\n", "select 1\n", "end try begin catch end catch\n" },
	{ "case", "select ", "case when 1=1 then ", "1", " end" }, { "if", "", "if 1=1 ", "select 1", "" },
	{ "else if ladder", "if 1=1 select 1 ", "else if 1=1 select 1 ", "", "" }, { "while", "", "while 1=1 ", "select 1", "" },
	{ "not", "select ", "not ", "1=1", "" }, { "unary minus", "select ", "- ", "1", "" },
	{ "functions", "select ", "f(", "1", ")" }, { "iif", "select ", "iif(1=1,", "1", ",2)" },
	{ "exists", "select 1 where ", "exists (select 1 where ", "1=1", ")" }, { "join (", "select 1 from a ", "join (b ", "on 1=1", ") on 1=1" },
	{ "derived tables", "select 1 from ", "(select 1 from ", "t", ") x" }, { "values", "insert into t values ", "(", "1", ")" },
	{ "union", "", "(", "select 1", ") union select 2" },
};

static char *build(size_t k, size_t depth)
{
	size_t lo = strlen(shapes[k].open), lm = strlen(shapes[k].mid), lc = strlen(shapes[k].close), lt = strlen(shapes[k].tail);
	char *s = malloc(lo + depth * (lm + lt) + lc + 8), *w = s;
	memcpy(w, shapes[k].open, lo), w += lo;
	for (size_t i = 0; i < depth; i++) memcpy(w, shapes[k].mid, lm), w += lm;
	memcpy(w, shapes[k].close, lc), w += lc;
	for (size_t i = 0; i < depth; i++) memcpy(w, shapes[k].tail, lt), w += lt;
	*w = 0;
	return s;
}

static int failed;

static void run(void)
{
	static const size_t depths[] = { 300, 450, 3000 };
	for (size_t k = 0; k < sizeof shapes / sizeof *shapes; k++)
		for (size_t d = 0; d < sizeof depths / sizeof *depths; d++) {
			char *txt = build(k, depths[d]), *out = NULL;
			size_t on = 0, nf = 0;
			BmFinding *f = NULL;
			if (bm_format(txt, strlen(txt), NULL, &out, &on, &f, &nf) != 0) { printf("stack: %s x%zu: format failed\n", shapes[k].name, depths[d]); failed = 1; }
			bm_free_findings(NULL, f);
			bm_free_text(NULL, out);
			f = NULL;
			if (bm_check(txt, strlen(txt), NULL, &f, &nf, NULL) != 0) { printf("stack: %s x%zu: check failed\n", shapes[k].name, depths[d]); failed = 1; }
			bm_free_findings(NULL, f);
			free(txt);
		}
}

#ifdef _WIN32
static DWORD WINAPI entry(LPVOID arg) { (void)arg; run(); return 0; }
#else
static void *entry(void *arg) { (void)arg; run(); return NULL; }
#endif

int main(void)
{
#ifdef _WIN32
	HANDLE h = CreateThread(NULL, STACK, entry, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
	if (!h) { puts("stack: cannot start the thread"); return 2; }
	WaitForSingleObject(h, INFINITE);
#else
	pthread_attr_t a;
	pthread_t t;
	pthread_attr_init(&a);
	if (pthread_attr_setstacksize(&a, STACK) || pthread_create(&t, &a, entry, NULL)) { puts("stack: cannot start the thread"); return 2; }
	pthread_join(t, NULL);
#endif
	if (!failed) printf("stack: %zu shapes at 3 depths in a %d-byte stack, no crash\n", sizeof shapes / sizeof *shapes, STACK);
	return failed;
}
