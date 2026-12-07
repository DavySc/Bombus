/* Bombus: format and check T-SQL in the Bombus code style.
   Bytes in, bytes out; no file I/O, no globals; memory through the caller's
   allocator (BmOptions.alloc; NULL: the C library's realloc and free).  Draft API. */
#ifndef BOMBUS_H
#define BOMBUS_H
#include <stddef.h>

/* the library's own entry points; build it with -fvisibility=hidden and only these are exported */
#ifndef BM_API
# if defined(__GNUC__) || defined(__clang__)
#  define BM_API __attribute__((visibility("default")))
# else
#  define BM_API
# endif
#endif

typedef struct {
	/* p NULL: allocate n bytes (n is never 0 then); n 0: free p (never NULL; the return value is ignored) */
	void *(*realloc)(void *ctx, void *p, size_t n);
	void *ctx;
} BmAlloc;

/* rules a finding names */
enum {
	BM_PARSE = 1,      /* a statement does not parse: it is kept as written */
	BM_UNCLOSED,       /* an unclosed string, name or comment */
	BM_ENCODING,       /* NUL bytes: the text is not UTF-8 (UTF-16?); the host should convert it */
	BM_FORMAT,         /* the formatter kept the text as written; the message names the check that failed */
	BM_DEPTH,          /* a statement nested deeper than BmOptions.max_nesting: it is kept as written */
	/* layout: the formatter changes these */
	BM_WHITESPACE,     /* a tab, whitespace at the end of a line */
	BM_SPACE,          /* the gap between two tokens on a line */
	BM_CASE,           /* a keyword, built-in function or type not in lowercase */
	BM_BLANK,          /* a blank line where none may be, or more than one in a row */
	BM_INDENT,         /* a line starting at the wrong column */
	BM_BREAK,          /* a line break missing or one too many */
	/* lint: only the author can change these */
	BM_LONG,           /* a line over 150 characters */
	BM_CAPS,           /* capitals in an identifier */
	BM_OR,             /* an OR without brackets of its own */
	BM_DECLARE,        /* a DECLARE right after a DECLARE */
	BM_COLUMNS,        /* an INSERT without a column list */
	BM_COMMENT,        /* a comment behind code (allowed to explain a value) */
	BM_VERSION,        /* T-SQL newer than the oldest SQL Server version in mainstream support */
	BM_RULE_COUNT
};
/* the rule's short name ("space", "or", ..); 1 for lint rules */
BM_API const char *bm_rule_name(int rule);
BM_API int bm_rule_is_lint(int rule);

/* Return values of the functions that return int: 0 or a negative error.  On an error nothing is
   the caller's to free (every result pointer is NULL, every count 0). */
enum {
	BM_OK = 0,
	BM_ENOMEM = -1,     /* out of memory */
	BM_EINVAL = -2,     /* the options are not valid (see BmOptions), or an argument is NULL */
	BM_ETOOBIG = -3,    /* the text is 4 GiB or more */
	BM_ECANCELED = -4   /* BmOptions.cancel asked to stop */
};

enum {
	/* BmOptions.flags: the text is a code-generator template: a piece of a procedure that may
	   start or end mid-construct (a JOIN or WHERE clause, an IF header with its
	   BEGIN, the END of a block, an ELSE).  Without it such pieces are errors. */
	BM_TEMPLATE = 1,
	/* for debugging the formatter: bm_format returns the printer's output without
	   verifying it (no fallback to the input) */
	BM_UNVERIFIED = 2
};
/* BmOptions.dialect: Db2 for i SQL PL, PostgreSQL with PL/pgSQL.  The style is the T-SQL one wherever
   the dialects share a construct; their own blocks (if .. then .. end if, loops) follow the
   begin .. end rules. */
enum { BM_TSQL = 0, BM_DB2 = 1, BM_PG = 2 };

/* Everything a call can be told.  Start from BM_OPTIONS_INIT (all defaults) and set what you need;
   a NULL BmOptions pointer is the defaults too.  Fields after `size` that a caller built against an
   older header does not have are read as 0: the default. */
typedef struct {
	size_t size;             /* sizeof(BmOptions): BM_OPTIONS_INIT sets it */
	unsigned flags;          /* BM_TEMPLATE, BM_UNVERIFIED */
	int dialect;             /* BM_TSQL (0), BM_DB2, BM_PG */
	long today;              /* YYYYMMDD the version lint judges by; 0: the system clock (bm_today) */
	unsigned max_nesting;    /* statements nested deeper are kept as written (rule BM_DEPTH); 0: 400, at most 5000.
	                            The parser recurses: about 0.5 KB of stack per level, so 400 needs about 256 KB */
	unsigned max_expansion;  /* a result more than this many times the text (plus 64 KB) is kept as written; 0: 16 */
	unsigned tab_width;      /* the columns a tab advances to the next multiple of; 0: 4, at most 16 */
	BmAlloc alloc;           /* NULL realloc: the C library's */
	int (*cancel)(void *ctx);/* polled between statements and between layout rounds: nonzero stops the call with
	                            BM_ECANCELED.  NULL: never */
	void *cancel_ctx;
} BmOptions;
#define BM_OPTIONS_INIT { .size = sizeof(BmOptions) }

/* "0.5.1": the library's version */
BM_API const char *bm_version(void);

typedef struct {
	size_t at;         /* byte offset */
	int rule;          /* BM_* */
	const char *msg;   /* static text: what is wrong (for indent: the rule that places the line) */
	const char *fix;   /* static text: what to do about it, or NULL */
	int want, have;    /* indent: the columns the line should start at and starts at;
	                      long: 150 and the line's length; else -1 */
} BmFinding;

/* Parse statistics of a text, for measuring the parser on a set of texts:
   top-level statements, those parsed fully, those parsed as generic token
   runs (constructs the layout leaves as written), those with a problem. */
typedef struct {
	size_t statements, parsed, generic, failed;
	size_t tokens, nodes;
} BmStats;

/* Parses src[0, len).  Fills *stats; with findings, *findings points to
   *nfindings findings, valid until bm_free_findings.  findings and
   nfindings may be NULL.  Returns 0 or an BM_E* error: then *findings is NULL
   and nothing is the caller's to free (as in every function here).  The
   findings are freed with bm_free_findings(&opt->alloc, ..) (NULL: the C library's). */
BM_API int bm_parse_stats(const char *src, size_t len, const BmOptions *opt, BmStats *stats,
                   BmFinding **findings, size_t *nfindings);
BM_API void bm_free_findings(const BmAlloc *al, BmFinding *findings);

/* What the checker looked at: lines, lines that start with a token, and of
   those the ones kept as written (an unparsed statement, `-- fmt: off`), the
   ones in a generic statement (DDL, SET options: whitespace and keyword case
   only), the ones starting with a template parameter (they keep their
   indentation), and of the rest the ones whose indentation a rule checks and
   the ones no rule covers. */
typedef struct {
	size_t lines, code_lines, skipped_lines, generic_lines, param_lines, checked_lines, unchecked_lines;
} BmCheckStats;

/* Checks src[0, len) against the Bombus code style: parse problems,
   layout (what the formatter changes) and lint (what only the author can
   change), in text order.  *findings as for bm_parse_stats; stats may be
   NULL, and so may findings. */
BM_API int bm_check(const char *src, size_t len, const BmOptions *opt,
             BmFinding **findings, size_t *nfindings, BmCheckStats *stats);
/* The version lint (T-SQL newer than the oldest SQL Server still in mainstream
   support) depends on the date: BmOptions.today pins it, so the same text gives the
   same findings anywhere, any day (0: the system clock, which is bm_today). */
BM_API long bm_today(void);

/* Formats src[0, len) in the Bombus code style.  *out (allocated through
   the options' allocator, free with bm_free_text) holds the formatted text.  A statement that
   cannot be formatted safely is kept as written, with a finding of rule
   BM_FORMAT at its start that says why; when that is not enough *out is a
   copy of src, with one BM_FORMAT finding.  A statement kept as written
   (one that does not parse, too) moves as a whole: its first line to the
   column the rules give it, its other lines as far (not before column 0);
   in a template a top-level one that does not parse keeps its column.
   *findings: what bm_check reports on *out (parse problems, lint, and the
   layout of what was kept as written), with the BM_FORMAT findings, in text
   order.  The result keeps every token (up to the case of keywords and
   built-ins and whitespace ending a -- comment) and the syntax tree,
   formatting it again changes nothing, and bm_check finds no layout problem
   in it outside what BM_FORMAT findings report kept.  *out is NUL-terminated
   (not counted in *outlen) and never NULL on success.  Returns 0 or an BM_E* error. */
BM_API int bm_format(const char *src, size_t len, const BmOptions *opt, char **out, size_t *outlen,
              BmFinding **findings, size_t *nfindings);
BM_API void bm_free_text(const BmAlloc *al, char *text);

/* For an editor that formats a selection: the edit that turns src into out
   (bm_format's result for src) for the tokens of src that start in bytes
   [*a, *z) (0 and len: all of it), with the gaps between them and the gap
   before the first; the gap after the last only at the end of the text.
   On return, replace src[*a, *z) by out[*oa, *oz); the edit starts and
   ends at bytes that change (*a == *z and *oa == *oz: no change).  Returns
   0 or an BM_E* error (nothing set).  A range past the end of src
   is clamped to it, one that runs backwards is empty.  When out does not hold
   the tokens of src (it is not a result of bm_format(src)), no part of it can
   be matched to src: the edit replaces all of src. */
BM_API int bm_edit(const char *src, size_t len, const char *out, size_t outlen, const BmOptions *opt,
            size_t *a, size_t *z, size_t *oa, size_t *oz);

/* The simple statements of src[0, len), outermost first: each as the bytes
   [spans[i][0], spans[i][1]) from its first token to its last, in text
   order, none inside another.  A compound statement (IF, WHILE, a block,
   TRY, a routine) is not one; the statements in it are.  *spans (through
   the options' allocator, free with bm_free_spans) holds *nspans of them.
   Returns 0 or an BM_E* error (*spans NULL). */
BM_API int bm_statements(const char *src, size_t len, const BmOptions *opt, size_t (**spans)[2], size_t *nspans);
BM_API void bm_free_spans(const BmAlloc *al, size_t (*spans)[2]);

/* Prints the syntax tree of src[0, len) through out (one line per node: depth,
   kind, its text up to 60 bytes), for tests and debugging. */
BM_API int bm_dump_tree(const char *src, size_t len, const BmOptions *opt,
                 void (*out)(void *ctx, const char *s, size_t n), void *ctx);
#endif
