/* The printer: writes a text in the Bombus style, keeping its tokens.

   It has no rules of its own. The line-break, blank-line, indentation, gap and
   case rules are the checker's (brk.c, rel.c, tok.c); the printer applies
   their verdicts to a layout and then verifies the result with the checker.

   A layout is the number of line breaks before each token (nl[]). In order:
   A. removals and moves until none is left: breaks the style does not call
      for, a leading comma or ;, blank lines it does not allow;
   B. additions until none is left: the breaks the style calls for (clauses,
      list items, case parts), with the joins that follow an author's choice
      read on the same layout (then like the first then of its case);
   C. one forward pass that writes the text: each line's column from its
      relation, a comment line at the column of the code line after it, a line
      without a relation (a wrap's continuation) moved as far as the line above
      it moved; one space or none between tokens on a line; keywords and
      built-ins lowercased.
   The author's choices (a list inline or vertical, then on its own line, a
   wrap) are read from the layout, so they survive; a choice is always a line
   break, and continuation columns are kept relative to the line above.

   Then the result is checked: same tokens (up to keyword case and whitespace
   ending a -- comment), same tree, formatting it again changes nothing, and the
   checker finds no layout problem. If a check fails, bm_format keeps the
   statement it fails in as written (m->keep) and formats again (bm.c).

   A kept range (an unparsed statement, one a check failed in) keeps its
   tokens and the line breaks inside it; it moves as a whole: its first line
   to the column the rules give it (else its own), the lines in it as far as
   that (none before column 0).  Its line breaks before and the line after it
   are formatted like any other.

   Kept as written: `-- fmt: off` regions, a generic statement's breaks and gaps, template-parameter
   lines' boundaries, blank lines before the first and after the last token,
   the final line break. A text with a lone CR is kept as written. */
#include <string.h>
#include "bm.h"

typedef struct { uint32_t t; uint8_t act; } Verdict;

typedef struct {
	Bm *m;
	Facts f;
	uint8_t *nl, *brk;        /* per token: line breaks before it, starts a line */
	Rel rel;
	int have_rel;
	Verdict *v; size_t nv, cv;
	int32_t *col;             /* per token: its column in the output */
	char *o; size_t no, co;   /* the output */
	const char *eol; size_t eol_n;
	const char *wrote;        /* the first line break between tokens in the output, NULL: none yet */
	int in_token;
	size_t lead;              /* the line breaks before the first token, counted without the 255 limit */
	int32_t cur;              /* the output's current column */
	int32_t shift;            /* the kept range being written: how far its lines move */
	size_t run_end;           /* the first token after the comment run line_col saw last */
	const char *fail;         /* why the text is kept as written */
} P;

static int is_comment_kind(int k) { return k == T_LCOMMENT || k == T_BCOMMENT; }
static size_t prev_sig(const Bm *m, size_t t)
{
	while (t > 0 && is_comment_kind(m->t[t - 1].kind)) t--;
	return t > 0 ? t - 1 : SIZE_MAX;
}

/* ---- the layout ---- */

static void collect(void *ctx, size_t t, int act, const char *why)
{
	P *p = ctx;
	(void)why;
	if (!GROW(p->m, p->v, p->nv, p->cv)) return;
	p->v[p->nv++] = (Verdict){ (uint32_t)t, (uint8_t)act };
}

/* the line starts and the relations of the current layout, and the rules' verdicts on it */
static int evaluate(P *p)
{
	Bm *m = p->m;
	for (size_t t = 0; t < m->nt; t++) p->brk[t] = t == 0 || p->nl[t];
	if (p->have_rel) bm_relations_free(m, &p->rel), p->have_rel = 0;
	if (bm_relations(m, &p->f, p->brk, &p->rel)) return -1;
	p->have_rel = 1;
	p->nv = 0;
	Layout l = { &p->f, p->nl, p->brk, &p->rel };
	bm_blank_rules(m, &l, collect, p);
	bm_break_rules(m, &l, collect, p);
	return m->oom ? -1 : 0;
}

/* no break between t and the code before it (comments between join too) */
static int join(P *p, size_t t)
{
	const Bm *m = p->m;
	size_t q = prev_sig(m, t);
	if (q == SIZE_MAX) return 0;
	for (size_t k = q + 1; k <= t; k++) if (p->f.mode[k] != MODE_CHECK || m->t[k - 1].kind == T_LCOMMENT) return 0;
	int changed = 0;
	for (size_t k = q + 1; k <= t; k++) if (p->nl[k]) p->nl[k] = 0, changed = 1;
	return changed;
}
/* the break before t goes after it (and a comment behind it), blank lines
   and all */
static int move(P *p, size_t t)
{
	const Bm *m = p->m;
	size_t q = prev_sig(m, t);
	uint8_t n = 0;   /* the line breaks before t, or before a comment before it */
	for (size_t k = q == SIZE_MAX ? 0 : q + 1; k <= t; k++) if (p->nl[k] > n) n = p->nl[k];
	if (!join(p, t)) return 0;
	size_t k = t + 1;
	while (k < m->nt && is_comment_kind(m->t[k].kind) && !p->nl[k]) k++;
	if (k < m->nt && !p->nl[k] && p->f.mode[k] == MODE_CHECK) p->nl[k] = n ? n : 1;
	return 1;
}

/* the break before the item t goes before its comma, blank lines and all */
static int lead(P *p, size_t t)
{
	const Bm *m = p->m;
	size_t c = prev_sig(m, t);
	uint8_t n = 0;
	if (c == SIZE_MAX) return 0;
	for (size_t k = c + 1; k <= t; k++) if (p->nl[k] > n) n = p->nl[k];
	if (!join(p, t)) return 0;
	if (!p->nl[c]) {   /* a comment before the comma may stand on a line of its own: then the comma has its break */
		size_t q = prev_sig(m, c);
		for (size_t k = q == SIZE_MAX ? 0 : q + 1; k < c; k++) if (p->nl[k]) return 1;
		p->nl[c] = n ? n : 1;
	}
	return 1;
}

/* applies the verdicts of one phase until none is left */
static int settle(P *p, int phase, int *any)
{
	*any = 0;
	int most = p->m->st.max_blank + 1;
	for (int round = 0; round < 64; round++) {
		if (evaluate(p)) return -1;
		int changed = 0;
		for (size_t i = 0; i < p->nv; i++) {
			size_t t = p->v[i].t;
			switch (p->v[i].act) {
			case V_JOIN: if (phase == 0) changed |= join(p, t); break;
			case V_MOVE: if (phase == 0) changed |= move(p, t); break;
			case V_LEAD: if (phase == 0) changed |= lead(p, t); break;
			case V_BLANKS: if (phase == 0 && p->nl[t] > most) p->nl[t] = (uint8_t)most, changed = 1; break;
			case V_NO_BLANK: if (phase == 0 && p->nl[t] > 1) p->nl[t] = 1, changed = 1; break;
			case V_BREAK: if (phase == 1 && !p->nl[t]) p->nl[t] = 1, changed = 1; break;
			case V_JOIN_CHOICE: if (phase == 1) changed |= join(p, t); break;
			}
		}
		if (!changed) return 0;
		*any = 1;
	}
	p->fail = "not formatted: the line breaks do not settle";
	return 1;
}

/* ---- writing ---- */

static void put(P *p, const char *s, size_t n)
{
	Bm *m = p->m;
	if (!n) return;
	if (!GROW(m, p->o, p->no + n, p->co)) return;
	if (!p->wrote && !p->in_token) {
		const char *nl = memchr(s, '\n', n);
		if (nl) p->wrote = nl > s && nl[-1] == '\r' ? "\r\n" : "\n";
	}
	memcpy(p->o + p->no, s, n);
	p->no += n;
	p->cur = (int32_t)bm_col_after(s, n, (uint32_t)p->cur, m->st.tabw);
}
static void spaces(P *p, int32_t n)
{
	static const char sp[] = "                                ";
	while (n > 0) { int32_t k = n < 32 ? n : 32; put(p, sp, (size_t)k); n -= k; }
}
/* a line's indentation, as bm_indent_ok checks it */
static void indent(P *p, int32_t col)
{
	int32_t tabs, sp = bm_indent(&p->m->st, col < 0 ? 0 : col, &tabs);
	for (; tabs > 0; tabs--) put(p, "\t", 1);
	spaces(p, sp);
}

/* a line that no relation places (a wrap's continuation, a template-parameter
   line, a generic statement's inner line) moves as far as the line above: by
   the move of the token on the input line above with the largest input column
   not past its own (the first token of that line when all are past it) */
static int32_t shift_col(P *p, size_t t)
{
	const Bm *m = p->m;
	size_t q = prev_sig(m, t);
	if (q == SIZE_MAX) return (int32_t)p->f.col[t];
	uint32_t line = p->f.line[q], c = p->f.col[t];
	size_t r = q, first = q;
	int found = 0;
	for (size_t k = q + 1; k-- > 0 && p->f.line[k] == line; ) {
		first = k;
		if (!found && p->f.col[k] <= c) r = k, found = 1;
	}
	/* tokens that left the start of that line for the line before it (a
	   leading comma moved behind the code before it) do not carry the line:
	   the token that now starts its output line does */
	size_t start = first;
	if (!p->brk[first])
		for (size_t k = first + 1; k <= q; k++) if (p->brk[k]) { start = k; break; }
	if (r < start) {
		r = start;
		for (size_t k = q + 1; k-- > start; ) if (p->f.col[k] <= c) { r = k; break; }
	}
	if (!found) r = start;
	int32_t col = (int32_t)c + p->col[r] - (int32_t)p->f.col[r];
	return col < 0 ? 0 : col;
}
/* a line start a relation places (as the checker checks it): in a checked
   region, or the start of a generic statement its block places */
static int placed(const P *p, size_t t)
{
	int md = p->f.mode[t];
	return p->m->t[t].kind != T_PARAM && p->rel.kind[t] != REL_NONE && (md == MODE_CHECK || md == MODE_GENERIC);
}
/* the column of a line starting with code token t */
static int32_t code_col(P *p, size_t t)
{
	const Bm *m = p->m;
	if (placed(p, t)) {
		int32_t col = bm_rel_col(m, &p->rel, p->brk, p->col, t);
		return col < 0 ? 0 : col;
	}
	return shift_col(p, t);
}
/* the column of the line starting with token t: a comment line takes the
   column of the code line after it */
static int32_t line_col(P *p, size_t t)
{
	const Bm *m = p->m;
	if (!is_comment_kind(m->t[t].kind)) return code_col(p, t);
	size_t nx = t + 1;
	if (nx < p->run_end) nx = p->run_end;
	else { while (nx < m->nt && is_comment_kind(m->t[nx].kind)) nx++; p->run_end = nx; }
	if (nx < m->nt && p->brk[nx] && (p->f.mode[nx] == MODE_CHECK || placed(p, nx)) && p->f.mode[t] == MODE_CHECK) return code_col(p, nx);
	return shift_col(p, t);
}

static void token(P *p, size_t t)
{
	Bm *m = p->m;
	const char *s = m->src + m->t[t].s;
	size_t n = m->t[t].e - m->t[t].s;
	if (p->f.mode[t] != MODE_SKIP) {
		const char *why;
		if (m->t[t].kind == T_LCOMMENT) while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) n--;
		if (bm_case_rule(m, &p->f, t, &why) == BM_CASE) {
			int to = bm_case_target(m, &p->f, t);
			char buf[128];
			for (size_t i = 0; i < n; i += sizeof buf) {
				size_t k = n - i < sizeof buf ? n - i : sizeof buf;
				for (size_t j = 0; j < k; j++) buf[j] = bm_recase(s[i + j], to);
				put(p, buf, k);
			}
			return;
		}
	}
	put(p, s, n);
}

static int blanks(const char *s, size_t n) { for (size_t i = 0; i < n; i++) if (s[i] != ' ' && s[i] != '\t') return 0; return 1; }
static void write_text(P *p)
{
	Bm *m = p->m;
	const char *s = m->src;
	size_t bom = m->len >= 3 && !memcmp(s, "\xEF\xBB\xBF", 3) ? 3 : 0;
	put(p, s, bom);
	p->cur = 0;
	size_t lf = 0;   /* the first token of the input line of t */
	for (size_t t = 0; t < m->nt; t++) {
		if (t && p->f.line[t] != p->f.line[t - 1]) lf = t;
		size_t gs = t ? m->t[t - 1].e : bom, ge = m->t[t].s;
		int skip = bm_kept_gap(m, &p->f, t), start = bm_kept_start(m, &p->f, t);
		size_t ls = gs;   /* the start of t's input line, if the gap has a line break */
		for (size_t j = ge; j-- > gs; ) if (s[j] == '\n') { ls = j + 1; break; }
		if (skip && p->f.kept[t] && ls > gs && (p->shift || (m->st.tabs && blanks(s + ls, ge - ls)))) {   /* a line in a kept range: moved with it (its indentation in the style's tabs even when it does not move) */
			put(p, s + gs, ls - gs);
			indent(p, (int32_t)p->f.col[t] + p->shift);
		} else if (skip) put(p, s + gs, ge - gs);
		else if (p->brk[t]) {
			for (size_t k = 0, nl = t == 0 && p->nl[0] == 255 ? p->lead : p->nl[t]; k < nl; k++) put(p, p->eol, p->eol_n);
			if (start) {
				int32_t c = p->rel.kind[t] != REL_NONE ? bm_rel_col(m, &p->rel, p->brk, p->col, t) : (int32_t)p->f.col[t];
				indent(p, c);
			} else indent(p, line_col(p, t));
		} else if (p->f.mode[t - 1] == MODE_CHECK || p->f.kept[t - 1]) {   /* also before a generic statement: `if @x = 1 set ...` */
			int g = bm_want_gap(m, &p->f, p->brk, t - 1, t);
			if (g < 0) {   /* either: as written, at most one space */
				g = 0;
				for (size_t j = gs; j < ge; j++) if (s[j] != '\r') g = 1;
			}
			spaces(p, g);
		} else {       /* generic: the gap as written, one space for a joined line */
			int joined = 0;
			for (size_t j = gs; j < ge; j++) joined |= s[j] == '\n';
			if (joined) spaces(p, 1);
			else put(p, s + gs, ge - gs);
		}
		p->col[t] = p->cur;
		if (start) {   /* the range moves as its first line does, or as the line it starts in */
			size_t q = lf;
			p->shift = p->col[q] - (int32_t)p->f.col[q];
		}
		p->in_token = 1;
		token(p, t);
		p->in_token = 0;
	}
	/* after the last token: its line breaks, without whitespace */
	size_t gs = m->nt ? m->t[m->nt - 1].e : bom;
	if (m->nt && bm_kept_gap(m, &p->f, m->nt)) put(p, s + gs, m->len - gs);
	else for (size_t j = gs; j < m->len; j++) if (s[j] == '\n') put(p, p->eol, p->eol_n);
	if (bm_needs_final_eol(m, &p->f)) {
		/* the line break the result has first: that of a mixed text's first line may have gone with a join */
		if (!m->eol && p->wrote) p->eol = p->wrote, p->eol_n = strlen(p->eol);
		put(p, p->eol, p->eol_n);
	}
}

/* formats the parsed text in m into *out (allocated through m's allocator).
   Returns 0, 1 when it cannot (*fail says why), -1 when out of memory. */
int bm_print(Bm *m, char **out, size_t *outlen, const char **fail)
{
	P p = { 0 };
	p.m = m;
	*out = NULL, *outlen = 0, *fail = NULL;
	/* the line breaks are those between tokens: a CR or LF inside a string or a comment is part of it.
	   A lone CR between tokens cannot be kept; the file's line break is the first LF between tokens */
	const char *nlpos = NULL;
	for (size_t t = 0; t <= m->nt; t++) {
		size_t e = t < m->nt ? m->t[t].s : m->len;
		for (size_t i = t ? m->t[t - 1].e : 0; i < e; i++) {
			if (m->src[i] == '\r' && (i + 1 >= m->len || m->src[i + 1] != '\n')) { *fail = "not formatted: a line break of a lone CR"; return 1; }
			if (m->src[i] == '\n' && !nlpos) nlpos = m->src + i;
		}
	}
	p.eol = m->eol ? m->eol : nlpos && nlpos > m->src && nlpos[-1] == '\r' ? "\r\n" : "\n";
	p.eol_n = strlen(p.eol);
	int r = -1;
	if (bm_facts(m, &p.f)) goto done;
	size_t nt = m->nt;
	p.nl = m->al.realloc(m->al.ctx, NULL, nt + 1);
	p.brk = m->al.realloc(m->al.ctx, NULL, nt + 1);
	p.col = m->al.realloc(m->al.ctx, NULL, (nt + 1) * sizeof *p.col);
	if (!p.nl || !p.brk || !p.col) { m->oom = 1; goto done; }
	for (size_t t = 0; t < nt; t++) {
		size_t n = 0;
		for (size_t b = t ? m->t[t - 1].e : 0; b < m->t[t].s; b++) n += m->src[b] == '\n';
		p.nl[t] = (uint8_t)(n > 255 ? 255 : n);
		if (!t) p.lead = n;   /* the leading blank lines are kept as many as there are, not 255 */
		p.col[t] = 0;
	}
	for (int round = 0; ; round++) {
		if (round == 8) { p.fail = "not formatted: the line breaks do not settle"; r = 1; goto done; }
		int a = 0, b = 0;
		if ((r = settle(&p, 0, &a)) != 0 || (r = settle(&p, 1, &b)) != 0) goto done;
		if (!b) break;   /* B changed nothing: A's last evaluation still holds */
	}
	if (evaluate(&p)) { r = -1; goto done; }
	write_text(&p);
	if (m->oom) { r = -1; goto done; }
	if (!p.o && !GROW(m, p.o, p.no, p.co)) { r = -1; goto done; }   /* never NULL, even for no text */
	p.o[p.no] = 0;   /* and NUL-terminated (not counted in *outlen) */
	*out = p.o, *outlen = p.no, p.o = NULL;
	r = 0;
done:
	if (r > 0) *fail = p.fail;
	if (m->oom) r = -1;
	bm_facts_free(m, &p.f);
	if (p.have_rel) bm_relations_free(m, &p.rel);
	m->al.realloc(m->al.ctx, p.nl, 0);
	m->al.realloc(m->al.ctx, p.brk, 0);
	m->al.realloc(m->al.ctx, p.col, 0);
	m->al.realloc(m->al.ctx, p.v, 0);
	m->al.realloc(m->al.ctx, p.o, 0);
	return r;
}
