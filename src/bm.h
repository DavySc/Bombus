/* Bombus internals: tokens, the syntax tree, and the context that owns them.
   One Bm per call: no globals, so the library is reentrant and builds for wasm. */
#ifndef BM_INTERNAL_H
#define BM_INTERNAL_H
#include <stddef.h>
#include <stdint.h>
#include "bombus.h"

/* the option bits of the internals (Bm.opts), and the conversion the tools and tests use (tools/opts.h) */
enum { BM_OPT_TEMPLATE = 1, BM_OPT_DB2 = 0x10, BM_OPT_PG = 0x20, BM_OPT_DIALECT = 0x30, BM_OPT_UNVERIFIED = 0x100 };
BmOptions bm_options_from_bits(unsigned bits);

/* ---- the style ---- */
/* the indentation offsets of rel.c, by slot (rules.def) */
enum {
#define DELTA(slot, cols, follows, text, other) slot,
#include "rules.def"
#undef DELTA
	D_COUNT
};
enum { DF_UNIT, DF_JOIN, DF_ON, DF_NESTED, DF_PARAM, DF_DECL, DF_SETL };
typedef struct { int8_t cols; uint8_t follows; const char *text, *other; } BmDelta;   /* the finding's text at cols, at others */
extern const BmDelta bm_deltas[D_COUNT];
enum { WC_NONE = -1, WC_KEYWORD, WC_FUNCTION, WC_TYPE, WC_COUNT };   /* the classes of words the style gives a case */
/* the options of a call, resolved once (style.c): what the printer, the checker and the verifier read, so they
   cannot read it differently */
typedef struct {
	uint8_t tabs, unit, tabw;         /* indent with tabs; the columns of an indent, of a tab */
	uint8_t eol, final_newline;       /* BMS_EOL_*; 1: the text ends with a line break */
	uint8_t casing[WC_COUNT];         /* BMS_LOWER, BMS_UPPER, BMS_AS_WRITTEN */
	uint8_t lead, hang, comma_w;      /* leading commas; how many columns left of the item they start; the columns of one and its gap */
	uint8_t where_alone, set_alone;   /* a where or having, a set alone on its line */
	uint8_t ctes_with, rows_first;    /* later ctes under with; later values rows under the first */
	uint8_t on_join, then;            /* on on its join's line; BMS_THEN_* */
	uint8_t cond, cond_on;            /* BMS_COND_*: the and/or of a where, having or when; of an on */
	uint8_t max_blank, blank_in_blocks, blank_in_queries;
	uint8_t first_on_line;            /* a vertical list's first item on its keyword's line */
	uint8_t infer;                    /* infer.c is asking: see there */
	uint8_t vertical[BMS_L_EXEC + 1]; /* by BMS_L_*: 1: a list of two or more is always vertical; 2 (infer.c): report those that are */
	int8_t delta[D_COUNT];
	uint8_t sev[BM_RULE_COUNT];       /* BMS_OFF .. BMS_ERROR */
	uint16_t long_limit, target;
} Style;
/* the caller's options as this library's struct, defaults not filled in; the style they ask for.  BM_OK or BM_EINVAL */
int bm_read_options(const BmOptions *from, BmOptions *o, BmOptionsError *err);
int bm_style_resolve(const BmOptions *o, Style *st, BmOptionsError *err);

/* ---- tokens ---- */
enum {
	T_WORD,      /* identifier or keyword, unquoted (also #temp and $action) */
	T_QNAME,     /* [name] or "name" */
	T_VAR,       /* @x, @@x; PostgreSQL: $1 */
	T_PARAM,     /* a run of name characters holding a template parameter: [COL], @[COL], [TAB]_log */
	T_STRING,    /* '..', N'..' */
	T_NUMBER,    /* 1, 1.5, .5, 1e3, 0x1F, $12 */
	T_OP,        /* operators, one or two bytes as SQL Server reads them */
	T_COMMA, T_LP, T_RP, T_SEMI, T_DOT,
	T_LCOMMENT,  /* -- to the end of the line */
	T_BCOMMENT,  /* slash-star, nested as in SQL Server */
	T_GO,        /* GO [count] alone on its line */
	T_LB, T_RB,  /* PostgreSQL: the [ ] of a subscript or an array */
	T_DOLLAR,    /* PostgreSQL: the $$ or $tag$ around a routine body read as code (Tok.kw:
	                1 the opening tag, 2 the closing one) */
	T_ERR,       /* a byte SQL Server rejects, or an unclosed string, name or comment */
};

/* the role the parser gave a word (Tok.role): what may be recased */
enum { R_NONE, R_KEYWORD, R_FUNCTION, R_TYPE, R_NAME };

typedef struct {
	uint32_t s, e;     /* bytes [s, e) */
	uint8_t kind;
	uint8_t role;
	uint16_t kw;       /* K_* for a T_WORD in the word table, else 0 */
} Tok;

/* ---- the syntax tree: nodes in pre-order, each with the end of its subtree ---- */
#define NODES \
	X(FILE) X(BATCH) X(GO) \
	/* statements */ \
	X(QUERY_STMT) X(INSERT) X(UPDATE) X(DELETE) X(MERGE) X(DECLARE) X(DECLARE_CURSOR) X(DECLARE_TABLE) X(HANDLER) \
	X(SET) X(SET_OPTION) X(IF) X(ELSE) X(WHILE) X(BLOCK) X(TRY) X(CATCH) X(EXEC) X(RETURN) X(THROW) X(RAISERROR) \
	X(PRINT) X(TRAN) X(CURSOR_OP) X(GOTO) X(LABEL) X(BREAK) X(CONTINUE) X(ROUTINE) X(ROUTINE_PARAMS) \
	X(ROUTINE_PARAM) X(TRUNCATE) X(WAITFOR) X(USE) X(EMPTY) X(GENERIC) X(ERROR) \
	/* template pieces: a run of clauses, the END of a block opened elsewhere */ \
	X(FRAGMENT) X(CLOSER) \
	/* queries */ \
	X(WITH) X(CTE) X(SETOP) X(SELECT) X(TOP) X(ITEM) X(INTO) X(FROM) X(TABLE) X(DERIVED) X(JOIN) X(ON) \
	X(WHERE) X(GROUP_BY) X(HAVING) X(WINDOW) X(ORDER_BY) X(OFFSET) X(OPTION) X(FOR) X(HINTS) X(PIVOT) \
	X(SET_LIST) X(ASSIGN) X(VALUES) X(ROW) X(COLUMNS) X(OUTPUT) X(EXEC_ARG) X(VAR_DECL) X(WHEN_MATCHED) \
	/* expressions */ \
	X(OR) X(AND) X(NOT) X(CMP) X(BETWEEN) X(IN) X(LIKE) X(IS) X(EXISTS) X(BIN) X(UNARY) X(CALL) X(ARGS) \
	X(CASE) X(WHEN) X(THEN) X(CASE_ELSE) X(PAREN) X(SUBQUERY) X(NAME) X(LIT) X(VARREF) X(CAST) X(COLLATE) \
	X(OVER) X(TYPE) X(STAR) X(LIST) \
	/* a template parameter the grammar cannot place: a line, a prefix or a suffix */ \
	X(TPARAM)
#define X(n) N_##n,
enum { N_NONE, NODES N_COUNT };
#undef X

typedef struct {
	uint32_t a, z;     /* tokens [a, z) */
	uint32_t end;      /* index after the last node of the subtree */
	uint16_t kind;
	uint16_t flags;
} Node;
enum { NF_ERROR = 1, NF_TEMPLATE = 2 };   /* subtree has a parse problem / holds a template parameter */

typedef struct {
	BmAlloc al;        /* what the library allocates with: the caller's, minus the free of NULL */
	BmAlloc user;      /* the caller's */
	const char *src;
	size_t len;
	Tok *t;    size_t nt, ct;
	Node *n;   size_t nn, cn;
	BmFinding *f; size_t nf, cf;
	int oom;
	unsigned opts;     /* BM_OPT_*: from BmOptions.flags and .dialect */
	long today;         /* YYYYMMDD the version lint judges by; 0: the system clock (bm_today) */
	int maxdepth;      /* BmOptions.max_nesting, max_expansion, with the defaults filled in */
	unsigned maxexp;
	Style st;
	int (*cancel)(void *ctx);
	void *cancel_ctx;
	unsigned polls;    /* statements parsed, for polling cancel every 64th */
	int bad, toobig, canceled;   /* why a call stopped: invalid options, a text of 4 GiB, BmOptions.cancel */
	const char *eol;       /* the line break to write (LF or CRLF; the style's, or a larger text's), or NULL: that of the first line break in the text */
	const uint8_t *keep;   /* per token, or NULL: kept as written (a statement the formatter gave up on) */
} Bm;

/* makes room for n + 1 elements in *pp (capacity *cap); 0 and *pp unchanged when out of memory */
int bm_grow(Bm *m, void **pp, size_t *cap, size_t need, size_t size);
#define GROW(m, p, n, cap) ((n) < (cap) || bm_grow((m), (void **)&(p), &(cap), (n) + 1, sizeof *(p)))
void bm_finding(Bm *m, size_t at, int rule, const char *msg);
/* a finding with a fix and numbers (BmFinding) */
void bm_finding_fix(Bm *m, size_t at, int rule, const char *msg, const char *fix, int want, int have);
/* bm.c: lexes and parses src into m (for tools and tests); bm_close frees it */
int bm_open(Bm *m, const char *src, size_t len, const BmOptions *opt);
void bm_close(Bm *m);

/* lex.c */
int bm_lex(Bm *m);
/* words.c: the K_* id of a word, any case, 0 if not in the table; kw_reserved: SQL Server reserves it */
int bm_word(const char *s, size_t n);
int bm_reserved(int k);
/* reserved in the dialect (opts & BM_OPT_DIALECT): SQL Server's words, and in
   Db2 and PostgreSQL their statement words (D) too */
/* the oldest SQL Server version in Microsoft's mainstream support on a day
   (YYYYMMDD); the version lint flags T-SQL newer than it */
int bm_sql_server_oldest(long day);
int bm_reserved_in(int k, unsigned dialect);
/* builtins.c: SQL Server's built-in function and type names, any case */
int bm_builtin_function(const char *s, size_t n);
int bm_builtin_type(const char *s, size_t n);
int bm_builtin_variable(const char *s, size_t n);   /* @@rowcount, .. */
int bm_context_word(const char *s, size_t n);       /* a keyword only by its place, not in the word table: rows, preceding, .. */
int bm_known_in(int k, unsigned dialect);
int bm_builtin_type_in(const char *s, size_t n, unsigned dialect);   /* and the dialect's own (opts & BM_OPT_DIALECT) */
int bm_builtins_sorted(void);
/* check.c: the checks on a parsed text (findings appended to m->f) */
enum { MODE_CHECK, MODE_GENERIC, MODE_SKIP };
enum {   /* token flags */
	TF_FIRST = 1,      /* first token of its line */
	TF_MULTI = 2,      /* spans lines (a string, a block comment, a name) */
	TF_UNARY = 4,      /* a unary operator */
	TF_OPENER = 8,     /* ends a block opener: BEGIN, BEGIN TRY, BEGIN CATCH */
	TF_CLOSER = 16,    /* the END of a block */
	TF_SETOP = 32,     /* UNION/EXCEPT/INTERSECT (and its ALL) at a statement's top level */
	TF_IDENT_NEXT = 64,   /* the table name of SET IDENTITY_INSERT (each of its tokens) */
	TF_SET_OPTION = 128   /* in a SET option statement */
};

/* facts.c: per token line, column (code points), flags and region; per node
   parent, previous sibling and region */
typedef struct {
	uint32_t *line, *col;     /* per token */
	uint8_t *tf, *mode;       /* per token: TF_* flags, MODE_* */
	uint32_t *parent;         /* per node, UINT32_MAX for a root */
	uint32_t *prev;           /* per node: the sibling before it, UINT32_MAX if none */
	uint32_t *cond_up;        /* per node: its nearest ancestor that is not an and, or or not (UINT32_MAX if none) */
	uint32_t *setop_up;       /* per node: its nearest ancestor that is not a set operation (UINT32_MAX if none) */
	uint8_t *nmode;           /* per node */
	uint8_t *kept;            /* per token: in a kept range, an unparsed statement or one the fallback keeps (m->keep), not -- fmt: off */
	size_t lines;             /* lines in the text */
} Facts;
int bm_facts(Bm *m, Facts *f);
/* the gap before token t (t == nt: after the last token) is kept as written */
int bm_kept_gap(const Bm *m, const Facts *f, size_t t);
/* t starts a kept range: the line breaks before it are formatted, and the
   range is placed as a whole (print.c) */
int bm_kept_start(const Bm *m, const Facts *f, size_t t);
void bm_facts_free(Bm *m, Facts *f);

/* rel.c: the indentation rules as relations to an anchor token, evaluated on
   a column array (see rel.c) */
enum { REL_NONE, REL_ABS, REL_COL, REL_ACOL, REL_LINE, REL_RIGHT };
typedef struct {
	uint8_t *kind;            /* per token: REL_* */
	uint32_t *anchor;         /* the token whose column it derives from */
	int32_t *delta;
	uint16_t *why;            /* per token: the rule's message, 1 + its index in msgs (0: none) */
	const char **msgs;        /* the distinct messages */
	size_t nmsgs, cmsgs;
	uint32_t *lfirst;         /* per token: the first token of its line (for the brk the table was built on) */
} Rel;
int bm_relations(Bm *m, const Facts *f, const uint8_t *brk, Rel *r);
void bm_relations_free(Bm *m, Rel *r);
const char *bm_rel_why(const Rel *r, size_t t);   /* the message of token t's relation, or NULL */
int32_t bm_rel_col(const Bm *m, const Rel *r, const uint8_t *brk, const int32_t *col, size_t t);
int bm_is_stmt(int kind);
/* tok.c: the width model: tabs go to the next multiple of Style.tabw, wide characters take 2 columns, combining 0 */
uint32_t bm_col_step(const char *s, size_t avail, size_t *len, uint32_t col, unsigned tab);
uint32_t bm_col_after(const char *s, size_t n, uint32_t col, unsigned tab);
/* the file's line end: 1 CRLF, 0 LF (the first line break between tokens decides); *lone: the offset+1 of a CR that is no part of a CRLF between tokens, else 0 */
int bm_eol(const Bm *m, size_t *lone);
extern size_t bm_chunked_calls;
extern size_t bm_chunk_min;   /* bm.c: the smallest group of batches formatted apart; tests set 0 or a huge value */
int bm_glued_semi(const Bm *m, const uint8_t *brk, size_t t);
size_t bm_line_first(const uint8_t *brk, size_t t);
int bm_ends_line(const Bm *m, const uint8_t *brk, size_t t);
/* Db2, PostgreSQL: the END of node i's END IF / END WHILE / END FOR (after its
   last child), SIZE_MAX if none */
size_t bm_proc_closer(const Bm *m, size_t i);

/* tok.c: the gap the rules want between tokens a and b = a + 1 on one line
   (0 or 1, -1 when either is fine; brk: the layout's line starts); the case
   rule of token i: BM_CASE (lowercased by the printer), BM_CAPS (lint) or 0 */
int bm_want_gap(const Bm *m, const Facts *f, const uint8_t *brk, size_t a, size_t b);
int bm_case_rule(const Bm *m, const Facts *f, size_t i, const char **why);
/* token i is a word of a window frame, which the parser leaves without a role: rows between unbounded preceding and current row */
int bm_frame_word(const Bm *m, size_t i);
/* the case BM_CASE wants: BMS_LOWER or BMS_UPPER (as *why says it) */
int bm_case_target(const Bm *m, const Facts *f, size_t i);
/* c in the case to (BMS_LOWER, BMS_UPPER; ASCII letters only) */
static inline char bm_recase(char c, int to) { return to == BMS_LOWER ? (c >= 'A' && c <= 'Z' ? (char)(c + 32) : c) : to == BMS_UPPER ? (c >= 'a' && c <= 'z' ? (char)(c - 32) : c) : c; }
/* a line's indentation to column col: *tabs tabs, then the returned spaces; and whether s[0, n), whitespace, is written so */
int32_t bm_indent(const Style *st, int32_t col, int32_t *tabs);
int bm_indent_ok(const Style *st, const char *s, size_t n);
/* the end of the text needs the line break the style wants (final_newline) and does not have */
int bm_needs_final_eol(const Bm *m, const Facts *f);
/* leading commas: the comma before item t (comments between them skipped) that starts t's line, SIZE_MAX if none */
size_t bm_lead_comma(const Bm *m, const uint8_t *brk, size_t t);

/* brk.c: the line-break and blank-line rules as verdicts on a layout (see brk.c) */
typedef struct {
	const Facts *f;           /* of the input: regions, flags, input lines */
	const uint8_t *nl;        /* per token: line breaks in the gap before it, at most 255 */
	const uint8_t *brk;       /* per token: starts a line (t == 0 or nl[t]) */
	const Rel *rel;           /* the relations built on brk */
} Layout;
enum {
	V_JOIN,                   /* no break before t */
	V_MOVE,                   /* the break before t goes after it (a leading comma or ;) */
	V_BLANKS,                 /* at most one blank line before t */
	V_NO_BLANK,               /* no blank line before t */
	V_BREAK,                  /* t starts a line */
	V_JOIN_CHOICE,            /* no break before t, following a choice read on the same layout */
	V_LEAD                    /* the break before t goes before the comma before t */
};
typedef void (*BmVerdict)(void *ctx, size_t t, int act, const char *why);
void bm_blank_rules(Bm *m, const Layout *l, BmVerdict v, void *ctx);
void bm_break_rules(Bm *m, const Layout *l, BmVerdict v, void *ctx);

int bm_check_run(Bm *m, BmCheckStats *st);
/* print.c: formats the parsed text in m; 1 when it cannot (*fail says why) */
int bm_print(Bm *m, char **out, size_t *outlen, const char **fail);
/* bm.c: bm_format with a test hook (tests and tools): fail makes the
   verification fail at a token of the output (SIZE_MAX: not at all); the
   out fields say what was kept as written */
enum { BM_MAX_KEPT = 32 };
typedef struct {
	size_t (*fail)(void *ctx, const Bm *v);
	void *ctx;
	int whole;                                       /* out: the whole text */
	size_t nkept, a[BM_MAX_KEPT], z[BM_MAX_KEPT];    /* out: token ranges [a, z) */
} BmTest;
int bm_format_test(const char *src, size_t len, const BmOptions *opt, char **out, size_t *outlen,
                   BmFinding **findings, size_t *nfindings, BmTest *test);
/* check.c: findings in text order (stable) */
void bm_sort_findings(Bm *m);
/* parse.c */
int bm_parse(Bm *m);
const char *bm_node_name(int kind);

#include "words.h"
#endif
