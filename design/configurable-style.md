# Bombus: making the enforced style configurable

The design, written before the code; "As implemented" says where the code differs.
Based on HEAD `fde8bb0` (version 0.5.4). Everything stated about current behaviour was read in the
sources or run against a build of HEAD; the experiments are in section 0.3 (their patch and samples are gone: the
code and `tests/samples` replace them).

Contents

- As implemented: where the code differs from this design
- 0. What is true at HEAD (corrections to the brief, new findings, prototype results)
- A. Inventory of hard-coded style decisions, classified
- B. The configuration model
- C. Config file, discovery, CLI and VS Code
- D. Implementation architecture and migration plan
- E. Verification strategy and acceptance criteria
- F. Risks, alternatives, recommendation, the first week

---

## As implemented

The rest of this document is the design as it was written, before the code. Where the two differ the code
is right: `include/bombus.h`, `src/rules.def`, `spec/RULES.md` (section O) and `spec/OPTIONS.md`.

### The way in: examples, not options

The design starts from a file somebody writes. What was built starts from code that looks as it should:
`bm_infer` (`src/infer.c`, `bombus --infer good/*.sql > bombus.toml`) derives the style from example texts,
says for each option what the examples show of it (shown, shown with some places against it, not shown, or
guessed from what they do show), and the options are what one tweaks afterwards. Each option in the table is
marked `advanced` or not, for that purpose.

It works because the checker already counts how far a text is from a style, and the tokens and the tree do
not depend on the style: each example is parsed once and checked again per candidate. The ways to derive
were compared over 60 rounds, each with 12 example files written in a random hidden style, by the lines of
other files that come out the same in the derived style as in the hidden one:

| How the style is derived | Held-out lines right | Time a round |
|---|---|---|
| the preset, nothing derived | 46.2% | |
| each option alone, the others at the preset | 89.4% | 61 ms |
| coordinate descent: one option after another until nothing gets better | 92.3% | 86 ms |
| the same, with the options that only make sense together tried as pairs (built) | 92.5% | 97 ms |
| as objective, format the examples and diff, instead of counting findings | 92.1% | 438 ms |

Counting findings is not enough for the options with a value that allows everything (`keep`): it never has a
finding. Those take the strict value when the places against it are at most a fifth of those for it.

### Refining it: easy to get right, hard to ruin

The style page (`editors/web/playground.html`; in VS Code **Bombus: Configure Style**) never changes the style from
a pasted text by itself. The text is shown against the style there is, with the settings it asks for, old value and
new; taking them is a separate step, and the text stays as a test. What a user may count on, in every order of
pasting, updating, tweaking, undoing, going back, reloading and saving, and what keeps it so:

| What holds | What would break it | What keeps it so |
|---|---|---|
| The offered button breaks no example that was right | An example in another style, or with a slip in it | A change that lays out an earlier example differently is not ticked, and names the example. One that contradicts them in several settings has nothing ticked |
| It stops no setting from being checked | With `keep` every example "agrees", so a mixed one would switch a setting off for good | A change to `keep` is tried last and not ticked; a setting that is at `keep` while the examples agree is pointed out |
| Examples that agree with each other all come out right, in any order | A new text alone allows several values, and one of them breaks an earlier example | All examples are derived from together first, the new one alone only for what is left |
| A change is no larger than the text needs | Guesses that come along | Each setting goes back to its old value where that costs nothing |
| Every state can be had again | Undo that forgets what came after going back | Going back adds to the history instead of cutting it; undo gives back the text too; the last state in which every example was right has a button |
| A pasted text is there until it is discarded | Looking at another example, or a reload | Drafts are kept by example, and stored |
| Saving replaces nothing unseen | A `git pull` while the page is open; a text that waits in the box | The files are compared with what the page read, and it asks; a waiting text is pointed out before the save |

`playground.walk.cjs` checks these on the real page with random sequences (all but the last, which `test.js` of
the extension and `playground.test.cjs` check). It found one: over the only example, a mixed text counted as a first one.

How fast it gets there: a hidden style of 8 to 17 random options, its examples pasted one by one, always taking what
the page offers; the lines of 19 other files that come out right (7 styles a row, not the same 7 in the second):

| Examples pasted | 0 | 1 | 2 | 3 | 6 |
|---|---|---|---|---|---|
| clean | 78.5% | 93.8% | 98.0% | 99.7% | 99.7% |
| half of the later ones with a slip in a line | 75.9% | 96.4% | 98.5% | 99.2% | 100.0% |
| the fourth in somebody else's style | 78.5% | 93.8% | 98.0% | 99.7% | 99.7% |

### Differences

| Design | Built |
|---|---|
| B.2: a short list; structure only through presets | More options, because examples show such styles and a derived style has to be able to say them: `comma`, `joins.on`, `align.conditions`, `align.join-conditions`, `align.join-on`, `align.nested-join`, `align.routine-parameters`, `align.declare`, `align.set`, `align.leading-comma`, `lists.first-item`, `clauses.where`, `clauses.set`, `align.join`, `align.comma-space`, `align.ctes`, `align.values`, `blank-lines.in-queries`. All but `comma`, `lists.first-item` and `joins.on` are advanced. |
| B.2, A.3 row 31, D.6 step 6: `comma = "leading"` and `conditions = "indent"` are reserved and rejected | Both exist (the second as `align.conditions = "indent"`, beside `"right"`, `"under"` and `"operand"`). The verdict for a leading comma is `V_LEAD`; the comma is the anchor of its item's line (`bm_lead_comma`). |
| A.4: a second preset, `block` | Not built. The `align.*` options say what it would have said. One preset, `bombus`. |
| A.4: alignment columns are fixed | Options of 0 to 12 columns, kept apart from `indent.width`: they do not scale with it. |
| `lint.long.limit`, and `lint.long` as a severity or a table | `lint.long-limit`, so that `lint.long` is always a severity and no key is both a value and a table. `lint.long.level` does not exist. |
| B.8, D.3: an overlay per dialect in the preset | One flag per rule, T-SQL only: `declare` and `version` are off in the other dialects, whatever the file says. |
| D.2, D.3: `legacy_text`, the historic message texts when the whole style is the untouched preset | Per row: a finding has the text with the number when that offset is the preset's, and the text without one otherwise. The `long` lint does the same with 150. |
| D.1: `bm_option_info` returns a pointer; `BmOptionsError` has the field's offset; `BM_KIND_SEVERITY` | It fills a struct of the caller's, which also has `advanced`; the error has `key` and `why`; a severity is an enum. |
| D.1: 0 in a `BmStyle` field is the preset's value | The same; so an `align.*` column is stored as 1 + the columns, since 0 columns is a value. |
| D.5: `rel.c` has no layout number | The same, but for the 1 after a `(` and the 2 of a leading comma and its space. |
| D.6: steps 0 to 6 shipped one by one, 6 after 1.0 | One change: the table, all options, `bm_infer`. |
| B.5: `-- fmt: on` belongs to the kept region | Built so. |
| B.6: `upper` writes only words in a table in capitals | Built so in T-SQL, with a table of the words that are keywords by their place (`bm_context_word`) and one of the `@@` functions. Db2 and PostgreSQL fold plain names, so there every keyword goes to capitals; so do the words of a SET option statement. |
| D.4: `same_token` gets a bit per token for SET option statements | A cursor that moves along with the tokens: linear too. |

### Still open

- The staircase of 0.2 finding 4 (leading commas in a wrap, in the default style) is not changed: the fix changes
  what the default style writes, and needs its corpus diff read first. With `comma = "leading"` such a wrap
  stays as written.
- The version lint of the default style still reads the clock (B.7). `tsql.target-version` avoids it.

The three example files of C.2 work with `long.limit` written as `long-limit`. In "Worked example", names such as
`D_ITEM`, `bm_indent_put` and `WHY` are not those of the code (`D_SELECT_ITEM`, `bm_indent`, the table's
texts).

---

## 0. What is true at HEAD

### 0.1 Open issues from the brief that are already closed

| Brief says | HEAD 0.5.4 |
|---|---|
| "an options struct carrying `today`, max nesting, max expansion, dialect" is wanted | Exists: `BmOptions { size, flags, dialect, today, max_nesting, max_expansion, tab_width, alloc, cancel, cancel_ctx }` with `BM_OPTIONS_INIT`, size-prefixed, zero = default (`include/bombus.h`, `init()` in `src/bm.c`). The CLI has `--today`, `--tab-width`, `--max-nesting`. The design below extends this struct; it does not introduce a second one. |
| tabs and wide characters count as one column | Fixed in the library: `bm_col_step`/`bm_col_after` (`src/tok.c`) are one width model (tab to the next multiple of `tab_width`, East Asian wide = 2, combining = 0) used by `facts.c`, `print.c` and the long-line lint. Two leftovers: `spec/RULES.md` still says "in code points", and `tools/perturb.c` still counts a tab as one column (0.2, finding 2). |
| an all-caps `[BRACKET]` name is a template parameter without `-t` | Fixed: `param_at` is only consulted when `BM_OPT_TEMPLATE` is set (`piece`, `starts_piece` in `src/lex.c`). Verified: `select [NAME] from [TABLE]` without `-t` gives `T_QNAME` and a `caps` lint. |
| `bombus.path` has no machine scope | Fixed: `"scope": "machine"` and `untrustedWorkspaces: limited` in `editors/vscode/package.json`. |

Still open, and designed around below:

- **150 is hard-coded** (`lint()` in `src/check.c`, the message text, `BmFinding.want`, README, CLI usage, extension README).
- **Version lint**: the date is injectable (`BmOptions.today`) but the default is still the wall clock (`bm_today()`), and there is no way to say "we target SQL Server 2019".
- **Leading comma in a wrap** produces a staircase (reproduced; analysis and fix in 0.2, finding 4). In a *list* (select items) a leading comma is already handled.

### 0.2 New findings (all reproduced on unmodified HEAD)

These matter because they are exactly the failure class constraint 1 warns about, and a
non-default configuration would turn each from "rare" into "every file".

1. **`-- fmt: on` line: printer and checker disagree.** The gap before the `-- fmt: on` comment is a
   kept gap (the printer writes it as written), but the comment itself is `MODE_CHECK`, so the checker
   wants it at the column of the code line after it.

   ```
   begin
       -- fmt: off
       select   1;
     -- fmt: on        <- written at column 2
       select 2;
   end
   ```
   `bombus -` exits 1: `indent: indented 2, should be 4 ...` and `format: ... the formatter could
   not change it safely`. With `indent.width = 2` every correctly formatted file that holds a fmt
   region hits this (the prototype did, immediately).

2. **`tools/perturb.c` assumes a tab is one column** (`put(o, "\t", 1), cur += 1`, and `advance(..., 4)`
   with a literal 4). With a wrapped expression below a line that got a tab perturbation, the
   harness computes the wrong continuation column and reports a false normal-form failure at the
   default configuration. One-line fix; after it 4,312 perturbations pass.

3. **Quadratic time in the verifier.** `same_token` (`src/bm.c`) scans all nodes for an
   `N_SET_OPTION` for every recased word that is not in a word table. `SET XACT_ABORT ON;` × N in
   capitals: 16k lines 0.17 s, 32k 0.77 s, 64k 2.64 s (the lower-case text: 0.05, 0.13, 0.18 s).
   The speed gate does not have this shape. An upper-case policy would hit it on lower-case input.

4. **Leading-comma staircase.** `where x in (1` / `, 2` / `, 3)` formats to `2` at column 15 and `3`
   at column 18. Cause: `shift_col` (`src/print.c`) looks for "the line above" starting from the
   previous significant token, which is the moved comma, a token of the *same* input line; the item
   is then placed relative to where the comma landed. The result is stable and checker-clean, so
   nothing reports it.

5. **Three copies of the severity table** outside the library (`extension.js` `LINT`/`ERROR` sets,
   `sarif_level` in `tools/bombus.c`, `ERROR`/`WARNING` in `editors/web/index.mjs`) and three copies
   of "bits to options" (`bm_opts_ring`, `OPT` in `tools/bmparse.c`, `OPT` in `tools/wasm.c`). The
   first becomes wrong as soon as severities are configurable.

### 0.3 Prototype: does the guarantee survive configuration?

A scratch copy of `src/` was patched (380-line diff, `design/prototype.patch`, driven by environment
variables, not meant to ship) with:

- `BM_IW`: the 26 indentation deltas of `rel.c` that are "one indent" replaced by a variable (the
  alignment constants +2, +3, +5, +8 and `set` + 4 left alone);
- `BM_UPPER`: keywords and built-ins upper-cased instead of lower-cased, `same_token` accepting the
  change in that direction;
- `BM_TABS`: a line's indentation written as `col / w` tabs and `col % w` spaces, columns read with
  tab width `w`, the checker accepting exactly that form;
- `BM_WRAPFIX`: the one-line fix for finding 4.

Run through the repository's own `perturb` (normal form) and `fuzz` (idempotence, check/format
agreement) on 24 files (the 21 synthetic shapes of `bench --synth` plus hand-written T-SQL,
PL/pgSQL and Db2 samples in `design/prototype-corpus/`; the private golden corpus was not
available):

| Configuration | perturbations, failed | fuzz iterations, problems |
|---|---|---|
| default (indent 4, lower, spaces) | 4,312, 0 | 6,000, 0 |
| indent 2 | 4,120, 0 | 6,000, 0 |
| indent 2, upper | 4,120, 0 | 6,000, 0 |
| indent 3, tabs | 4,112, 0 | 6,000, 0 |
| indent 8, tabs, upper | 4,116, 0 | 6,000, 0 |
| indent 1 / 3 / 8, spaces | 4,124 / 4,112 / 4,116, 0 | 4,000 each, 0 |
| PostgreSQL and Db2 samples × {default; indent 2 upper; tabs upper} | 200 each, 0 | 4,000 each, 0 |
| wrap fix × {default; indent 2 upper; indent 8 tabs} | ~4,300 each, 0 | 8,000 each, 0 |

(With the harness fix of finding 2. The file holding a `-- fmt: off` region is kept as written at
every indent other than 4: finding 1. The prototype upper-cases built-in functions together with
keywords; the design separates the two.)

What this shows, and what it does not:

- Indent width, keyword case and tab serialization touch only `rel.c` deltas, `tok.c`'s case rule,
  the printer's indentation writer, the checker's tab check and `same_token`. The break rules
  (`brk.c`) do not read any of them. That is why these three are safe to expose.
- It is a small corpus. It is evidence that the approach is sound, not a substitute for section E.
- Formatting with configuration B and then with A equals formatting with A directly for every
  placed line, but **not** for wrap continuation lines (they keep an author's offset, are clamped
  at column 0, and a tab-indented continuation is read with the reader's tab width). So "switching
  style is lossless" must not be promised, and must not be a test gate (E.3).

---

## A. Inventory of hard-coded style decisions

Classes: **(i)** stays fixed, load-bearing for the guarantee or the dialect grammar;
**(ii)** safe as a simple option; **(iii)** only as part of a named preset; **(iv)** lint only
(severity or threshold, no effect on the formatted bytes).

The test for (ii) is concrete: the decision is a *parameter* that printer, checker and verifier all
read from one place, and changing it does not change which line breaks the rules call for, or it
changes them through the existing verdict machinery (`V_BREAK`, `V_JOIN_CHOICE`, `V_BLANKS`,
`V_NO_BLANK`). Anything that needs new control flow in `brk.c` or `rel.c` is (iii) at best.

### A.1 Tokens: gaps and case (`src/tok.c`, `same_token` in `src/bm.c`)

| # | Decision today | Where | Class | Why |
|---|---|---|---|---|
| 1 | Exactly one space between tokens on a line; no alignment | `bm_want_gap` returns 0/1 | (i) | A gap is regenerated from the token pair alone; that is what makes the output a function of the tokens (guarantee 4). Wider gaps would need a column model for alignment. |
| 2 | No gap before `,` `;`, after `(`, before `)`, around `.` and `::` | `bm_want_gap` | (i) | Nobody asks for the opposite; each variant is a new row in every test matrix. |
| 3 | A gap where joining would lex differently (`- -1`, `/ *`) | `bm_want_gap` | (i) | Token preservation. |
| 4 | No space before a call's `(`, one before any other `(` (`exists (`, `in (`, `over (`) | `call_paren` | (ii), deferred | One source for printer and checker, so it is safe; low demand, and `call_paren` has heuristics for words without a role. Not in v1. |
| 5 | `;` at a line start is glued to its statement (`;with`), else one space after `;` | `bm_want_gap` reads `brk[]`, `bm_glued_semi` | (i) | The gap depends on the layout; `rel.c` anchors on the glued `;`. |
| 6 | One space before a comment behind code | `bm_want_gap` | (ii), deferred | Safe, low demand. |
| 7 | No gap after a unary operator, before a label's `:` | `TF_UNARY`, `is_op(":")` | (i) | Grammar. |
| 8 | PostgreSQL: `a[1]`, `a[1:2]`, `1..10`, `t.c%type`, `<<label>>` without gaps | `bm_want_gap` (pg) | (i) | Dialect idiom tied to the parser's marks. |
| 9 | Template parameter before `(`: the gap as written, at most one space | `return -1` | (i) | Rule T: the parameter line keeps its tokens; the engine replaces the placeholder. |
| 10 | Keywords lower case (reserved or not) | `bm_case_rule`, `token()` in `print.c`, `same_token` | (ii) `keyword-case` | Prototype passes. Needs the verifier change of B.6. |
| 11 | Built-in functions and `@@` functions lower case | same | (ii) `function-case` | Same mechanism, different word class. |
| 12 | Built-in types lower case (and PostgreSQL's) | same | (ii) `type-case` | Same. |
| 13 | Words of a SET option statement lower case, with the "MixedCase word the style does not know is a name" heuristic | `bm_case_rule` generic branch, `same_token` | follows #10, heuristic (i) | The heuristic is what protects names; it must be stated once and shared (B.6). |
| 14 | Identifiers, literals, the `N` prefix, collation names, template parameters keep their case | `bm_case_rule`, `same_token` | (i) | Token preservation; identifier case is semantic under a case-sensitive collation. |
| 15 | Capitals in an identifier are lint (`caps`) | `bm_case_rule` returns `BM_CAPS` | (iv) | Severity only. |
| 16 | Width model: tab to the next multiple of 4, wide = 2, combining = 0 | `bm_col_step`, `cp_width`; `DEFAULT_TAB` in `bm.c` | tab width (ii), exists as `tab_width`; the width table (i) | The table is data shared by facts, printer and lint; an "ambiguous width" option would double the matrix for no user. |

### A.2 Whitespace and serialization (`whitespace()` in `src/check.c`, `write_text()` in `src/print.c`)

| # | Decision today | Class | Why |
|---|---|---|---|
| 17 | Indentation in spaces; any tab in a gap is a finding | (ii) `indent.style` | A pure re-serialization of a line's leading column (`col / w` tabs, `col % w` spaces). The column model is unchanged, so `rel.c` and `brk.c` do not notice. Prototype passes. |
| 18 | One indent = 4 columns | (ii) `indent.width` | 26 deltas in `rel.c` (list in A.4). Prototype passes for 1, 2, 3, 8. |
| 19 | No trailing whitespace, also inside `--` comments | (i) | Part of guarantee 1's wording. |
| 20 | Line ending: the first line break's, applied to all; a lone CR keeps the text as written | (ii) `end-of-line` = keep/lf/crlf; lone CR (i) | The printer already takes `Bm.eol` (the chunked path sets it); the checker reads the same through `bm_eol`. |
| 21 | Final line break and blank lines at the start and end kept as written | (ii) `final-newline` = keep/always; the rest (i) | One site in `write_text`, one check in `whitespace()`. |
| 22 | BOM kept, not a column | (i) | Encoding, not style. |
| 23 | Form feed, vertical tab in a gap: reported, removed by regenerating the gap | (i) | |
| 24 | A generic statement (DDL, SET options) keeps its breaks and gaps; only its first line is placed | (i) | Rule F: the grammar does not read them. |

### A.3 Line breaks and blank lines (`src/brk.c`, `settle()` in `src/print.c`)

| # | Decision today | Class | Why |
|---|---|---|---|
| 25 | A list is inline or vertical as the author wrote it; mixed becomes vertical | (ii) per list kind: keep / vertical | Forcing vertical is `V_BREAK` on existing sites (`list_breaks`: skip the `inline_` early return). It removes a choice, so the normal form gets stronger. "Force inline" is **not** offered: a line comment or a multi-line token inside the list makes it impossible (`fixed_break`), and a forced-inline rule with exceptions is a new rule. |
| 26 | First item: alone for select / group by / order by / exec, on the keyword line for `set`, either for `declare` | (iii) | Tied to the alignment deltas (`declare` + 8 only exists because the first variable is on the `declare` line). |
| 27 | A line is never broken because it is long | (i) | Foundational: the output depends on tokens and choices, not on widths. A reflowing `max-line-length` is a different engine (F.2). The limit is lint (iv). |
| 28 | Clauses start a line in a query over more lines; a query on one line stays on one line | (i) for the rule, the one-line choice (iii) | "Never on one line" is safe in principle but changes every short subquery; preset material. |
| 29 | A join's `on` on its own line; `where`/`having` keep the first predicate; every further `and`/`or` of the top-level chain starts a line | (iii) | "`on` on the join line", "trailing `and`" are different rule sets in `uncalled_breaks` and `cond_breaks`, not parameters. |
| 30 | `case`: `when`/`else`/`end` on their own lines when over more lines; simple case keeps `then` on the `when` line; searched case follows its first `then` | (ii) `case.then` = keep / own-line / when-line | The two forms and the verdicts exist; the option replaces "read from the first `then`" by a constant. A `then` after a line comment stays on its own line in every setting (already coded). |
| 31 | A leading comma moves to the end of the line before (`V_MOVE`) | (iii), reserved | Leading-comma *output* needs spec work first (0.2 finding 4, D.6). |
| 32 | A `;` alone moves to its statement, except `;with`, `;throw`, `go;` | (i) | Grammar-adjacent. |
| 33 | Every other break must be called for; tight units are joined (`from`/`t`, `x`/`as c`, a dotted name, next to a comparison) | (i) | The core of the normal form. |
| 34 | The author may wrap next to an operator, `and`/`or`, a comma, a bracket, after `=`, `return`, `then`, `else` | (i) | The enumerated choice sites of guarantee 4. |
| 35 | Insert column list, `values` row, `create table (...)`, merge, routine header layouts | (iii) | Structural. |
| 36 | A token spanning lines makes its list vertical | (i) | Rule N. |
| 37 | At most one blank line in a row | (ii) `blank-lines.max` 1..3 | **Three sites must agree**: `l->nl[i] > 2` in `bm_blank_rules`, `p->nl[t] = 2` in `settle()`, and `chunk_cuts()` in `bm.c` ("blank lines after a GO beyond one are dropped"). The third is easy to miss; with the option the chunked path must use the same cap or be skipped. |
| 38 | No blank line after `begin` / before `end` | (ii) `blank-lines.in-blocks` = remove / keep | Skips two verdicts. |
| 39 | No blank line inside a query except around a top-level `union` | (iii) | Interacts with "blank lines that group select items go". |
| 40 | Dialects: `then`/`do`/`loop` may end the line or start the next; header clauses one per line; `$$` closing tag on its own line | (i) / choice | Dialect grammar and idiom (rule D). |

### A.4 Indentation (`src/rel.c`)

"Unit" deltas (become `indent.width`, class (ii)): statement in a block; single-statement
`if`/`else`/handler body; select item; group by / order by item; `when`/`else`/`then` of a case;
query after a hanging or line-ending `(` (three variants); `values` row item; insert column;
argument after a `(` ending its line; variable after `declare` alone; merge action and its parts;
exec parameter; the dialect block bodies (`then`, `do`, `loop`, `repeat`, `exception`, else).

Alignment constants (not multiples of the indent; they come from keyword lengths):

| Delta | Rule | Origin | Class |
|---|---|---|---|
| +8 | declared variable under the first | `len("declare ")` | (iii) |
| +4 | assignment under the first (`set` list) | `len("set ")`, a coincidence with the indent | (iii); **must not scale** with `indent.width` (the prototype leaves it) |
| +2 | `on` under its join | house style | (iii) |
| +5 | nested join | `on` offset + `len("on ")` | (iii), derived from the previous |
| +3 | routine parameter under `create` | house style | (iii) |
| +1 | `and`/`or` after the `(` of its brackets | first character inside | (i) |
| `REL_RIGHT` | `and`/`or` right-aligned with `where`/`having`/`on`/`when`; merge `on` with `using` | "river" | (iii) |
| 0 | `go`, a top-level statement at column 0 | | (i) |
| 0 | clauses under `select`; `end` under `begin`/`case`; `)` under its `(` or its line | | (i) |
| — | a comment line at the column of the code line after it | `line_col`, `indentation()` | (i) |
| — | a wrap continuation moves as far as the line above | `shift_col` | (i) |

The alignment group is one coherent look ("river"). The alternative look ("block": `and`/`or` and
`on` one indent in, parameters one indent in, `declare` always alone) is a second **preset**, not
five options: half of the 32 combinations are ugly and all would have to be tested. Note the
interaction with tabs: river columns are generally not multiples of the tab width, so a river
style in tabs is tabs plus up to `w - 1` spaces on those lines. That is well defined and passes,
but it is what a "block" preset would be for.

### A.5 Lint and limits (`lint()`, `versions()` in `src/check.c`; `src/bm.c`)

| # | Decision today | Class | Note |
|---|---|---|---|
| 41 | A line over 150 columns | (iv) `lint.long.limit` | The number is also in the static message; `BmFinding.want` already carries it. |
| 42 | `caps`, `or`, `declare`, `columns`, `comment` are reported, at a severity chosen by each front end | (iv) per-rule severity, in the library | Removes the three copies of 0.2 finding 5. |
| 43 | `declare` lint off in Db2 and PostgreSQL; version lint T-SQL only | (iv), per-dialect default | Today an `if` on the dialect bit; becomes data in the preset's dialect overlay. |
| 44 | Version lint: "newer than the oldest SQL Server in mainstream support on `today`", `today` 0 = wall clock | (iv) `tsql.target-version` | Pinning it removes the clock (B.7). The support-end table is data (i). |
| 45 | Layout rules (`whitespace`..`break`) are information in the editor | (iv) severity, never off | Turning one off would let `--check` pass a file that `-w` rewrites (the fuzzer's agreement gate). |
| 46 | Problem rules (`parse`, `unclosed`, `encoding`, `format`, `depth`) | (i) | Always errors. |
| 47 | Engine limits: nesting 400, expansion 16, 48 retries, 32 kept ranges, 64 × 8 settle rounds, 256 KiB chunks | (i), two already options | Not style. |
| 48 | `-- fmt: off` / `-- fmt: on` spelling and meaning | (i) | B.5. |
| 49 | Template placeholder syntax `[A-Z][A-Z0-9_]*` | (i) for now | Lexer-level; another syntax is a dialect feature, not a style option. |

---

## B. The configuration model

### B.1 Shape: one preset, a short list of orthogonal options, per-glob overrides

- **A preset** is a complete, named, hand-reviewed style with its own golden files. v1 has one:
  `bombus` (today's style, byte for byte). A second (`block`) is post-1.0 material.
- **Options** are flat keys that override the preset. Only classes (ii) and (iv) get one.
- **No rule DSL, no cascading merge of several files, no "profile inherits profile".** `extends`
  names one base (a preset or a file); the result is always "base, then my keys".

Why flat over layered profiles: every option that exists is a dimension of the verification
matrix (E.1). A flat list of small enumerations has a covering array of about 20 rows; layered
profiles hide the dimension count and invite "one more knob". Why a preset at all: the class (iii)
decisions are only coherent in bundles, and a bundle can be reviewed and given golden files; an
arbitrary combination cannot.

### B.2 Options (v1)

File keys are kebab-case; the struct field is in D.1. "keep" always means "as the author wrote
it", which is today's behaviour wherever it appears.

| Key | Type | Default | Values | Notes |
|---|---|---|---|---|
| `preset` | enum | `bombus` | `bombus` | |
| `indent.style` | enum | `space` | `space`, `tab` | |
| `indent.width` | int | 4 | 1..8 | |
| `tab-width` | int | 4 | 1..16 | Exists (`BmOptions.tab_width`): how tabs in the *input* are measured. With `indent.style = tab` it must equal `indent.width` (or be left out, then it is). |
| `end-of-line` | enum | `keep` | `keep`, `lf`, `crlf` | |
| `final-newline` | enum | `keep` | `keep`, `always` | |
| `keyword-case` | enum | `lower` | `lower`, `upper`, `keep` | |
| `function-case` | enum | `lower` | `lower`, `upper`, `keep` | Built-in functions and `@@` functions. |
| `type-case` | enum | `lower` | `lower`, `upper`, `keep` | Built-in types. |
| `blank-lines.max` | int | 1 | 1..3 | |
| `blank-lines.in-blocks` | enum | `remove` | `remove`, `keep` | After `begin`, before `end`. |
| `lists.select`, `.group-by`, `.order-by`, `.declare`, `.set`, `.exec` | enum | `keep` | `keep`, `vertical` | `vertical`: a list of two or more items is one per line. |
| `case.then` | enum | `keep` | `keep`, `own-line`, `when-line` | Searched `case` over more lines only. |
| `lint.long.limit` | int | 150 | 40..10000 | Columns in the width model. |
| `lint.<rule>` | enum | per rule | `off`, `info`, `warning`, `error` | `<rule>` in `long`, `caps`, `or`, `declare`, `columns`, `comment`, `version`. Layout rules: `info`, `warning`, `error` only. |
| `tsql.target-version` | enum | `auto` | `auto`, 2016, 2017, 2019, 2022, 2025 | `auto`: by date, as today. |

Not style, but settable in the file because they are per-file facts: `dialect`, `template`.

Reserved names, rejected as "not available in this version" until specified:
`comma = "leading"`, `conditions = "indent"`.

### B.3 Interactions and how conflicts are rejected up front

There is one function, `bm_style_resolve()` (D.2), that every entry point calls before lexing. It
either produces the resolved style or fails the call with `BM_EINVAL`; `bm_options_check()` gives
the field and the reason. There is no third outcome such as "a style the checker and printer read
differently", because nothing but the resolved table is ever read.

| Combination | Verdict |
|---|---|
| `indent.style = tab` and `tab-width` set and different from `indent.width` | Error. (Mixed "tab = 8, indent = 4" is well defined but doubles the matrix for a style nobody should start.) |
| An enum value out of range, a number out of range, a reserved value | Error, naming the key. |
| Bytes after the last field this library knows that are not zero (a newer caller) | Error: never ignore a style request silently (D.1). |
| `lint.<layout rule> = off`, any change to a problem rule | Error. |
| `tsql.target-version` with `dialect` db2 or pg | Accepted and unused, so one file can carry overrides per dialect; `--print-config` marks it "not used for this dialect". |
| `case.then = when-line` and a line comment before a `then` | Not a conflict: that `then` stays on its own line (existing rule), documented. |
| `lists.* = vertical` and a template-parameter line in the list | Not a conflict: parameter lines keep their boundaries (rule T), as today. |
| `blank-lines.max` other than 1 | Accepted; the batch-at-a-time path uses the same cap (D.4). |
| `keyword-case = keep` | Accepted; the case perturbation is then a "choice" the harness must not make (E.2). |

Second line of defence, because (constraint 1) a mistake here degrades silently: a **style
self-test**. `bm_style_selftest(opt)` formats an embedded text of about 2 KB that exercises every
slot of the rule table in the caller's dialect and reports whether any statement was kept as
written. The CLI runs it once per resolved configuration when `--config-check` is given, CI runs
it for every matrix row, and the extension runs it when the configuration changes. With only
enumerated options it should never fail; it is there to catch the day someone adds an option
without doing section E.

### B.4 "The author chooses" sites

Keep them as the default, and give each site that can be forced *safely* a tri-state whose default
is `keep`. Defence:

- `keep` is today's behaviour and is what guarantee 4 is written around.
- Forcing one form is safe exactly when both forms already exist as verdicts, because then the
  option only replaces "read on the layout" by a constant in `brk.c`. That holds for vertical
  lists and for `then` placement. It does not hold for "inline", "one-line query", "hanging `(`"
  (each has cases where the form is impossible), so those stay choices.
- Forcing never weakens the guarantee: fewer choices means more perturbations must normalize
  (`perturb` may then also join a forced-vertical list and expect it back).

### B.5 Ignore regions

- `-- fmt: off` / `-- fmt: on` stay exactly as they are: the region's bytes are kept and no layout
  rule looks inside, in every configuration. Consequence to document: a region may hold tabs in a
  spaces style (and the reverse); that is what "kept as written" means.
- The `-- fmt: on` line itself must be defined once for printer and checker (0.2 finding 1).
  Proposed rule: the `fmt: on` comment line belongs to the kept region (it is written as written
  and not checked); layout starts with the next token.
- No in-text style directives (`-- bombus: indent=2`). The output would depend on a comment, the
  chunked path would need to scan for them, and the same file would format differently in a tool
  that does not read them.
- Lint suppression is a separate, later, lint-only feature: `-- lint: off RULE[, RULE]` /
  `-- lint: on`. It cannot affect layout, so it carries no guarantee risk. It needs one new
  finding (an unknown rule name in the directive).

### B.6 Case policy and the verifier

Today `same_token` allows an output token to differ from the input token only by lower-casing, and
only where it judges, *independently of `bm_case_rule`*, that the word may be recased ("a known
word, a built-in, an `@@` function, a SET option word; a MixedCase word the style does not know is
never changed"). That independence is valuable: a bug in the case rule cannot silently rename an
identifier. Keep it.

New rule for `same_token`, parameterized by the policy but not by the rule:

1. Classify the *input* token without the parser's help where possible: keyword (word table for
   the dialect), built-in function, built-in type, `@@` function, SET option word. A word in more
   than one table (`left`, `char`, `table`) has the union of its classes.
2. For each class the policy gives the allowed target: `lower` → ASCII-lower of the input,
   `upper` → ASCII-upper, `keep` → the input bytes.
3. The output token must equal the input or one of the allowed targets, byte for byte. Under
   `keep` for all classes this is plain equality, stricter than today.

Word classes and what each policy does (one table, read by `bm_case_rule`, the printer and the
harness):

| Word | `lower` (today) | `upper` | `keep` |
|---|---|---|---|
| In the word table, or role keyword and not MixedCase | lower | upper **only if in a table**; role-only words keep their case | as written |
| Built-in function / type with that role, `@@` function | lower | upper | as written |
| SET option word, unknown, all one case | lower | upper | as written |
| SET option word, unknown, MixedCase; a name after `=`, `schema`, `path`, `to`; a collation name | as written | as written | as written |
| Identifier | as written; capitals are lint | as written; `caps` lint unchanged | as written |

The asymmetry in the first row is deliberate. Today the residual risk is "an ALL-CAPS identifier
the parser took for a keyword is lower-cased"; mirrored naively it becomes "an all-lower-case
identifier the parser took for a keyword is upper-cased", and all-lower-case identifiers are the
common case. Under a case-sensitive collation that is a semantic change. So upper-casing requires
table membership; the price is that a keyword known only by its grammar position keeps its case in
an upper-case style. (This is a judgement call; the alternative is symmetric behaviour plus a
documented warning. I recommend the conservative version.)

Only ASCII letters are folded, as today. `keep` produces no `case` findings.

Identifier case policy: there is none for formatting, ever (token preservation). The `caps` lint
is a severity (`lint.caps = "off"` for teams with PascalCase names). A naming-convention linter
(`snake_case` etc.) is out of scope.

### B.7 Version lint without the clock

- `tsql.target-version = 2019` (or any listed version): features newer than 2019 are findings; the
  clock is never read; the WebAssembly build stops importing WASI's clock for this.
- `auto` (the zero value) keeps today's behaviour, including `today` 0 = system clock, because the
  zero struct must behave as today.
- The CLI resolves `auto` + no `--today` to today's date once per run and shows it in
  `--print-config`, so one run is at least self-consistent.
- Recommendation for 1.0 (a default change, so the owner's call): make `auto` mean "the oldest
  version in mainstream support on this *release's* date", compiled in. Output then depends on the
  tool version, not on the day.

### B.8 Per-dialect defaults

A preset is a base table plus an overlay per dialect. Resolution order inside the library:

    preset base  →  preset's overlay for the call's dialect  →  the caller's non-zero fields

Today's two dialect conditions in lint (`declare` off, `version` T-SQL only) move into the
`bombus` preset's overlays as data. The library sees one dialect per call, so `BmStyle` has no
dialect sections; the *file* may have `[[overrides]]` per glob that set `dialect` and any keys, and
the CLI flattens them before the call.

---

## C. Config file, discovery, CLI, VS Code

### C.1 Format

`bombus.toml` (also found as `.bombus.toml`), a strict subset of TOML 1.0: tables, `[[overrides]]`
array tables, bare and dotted keys, basic strings, integers, booleans, arrays of strings, `#`
comments. No inline tables, multi-line strings, dates, floats. Reasons: comments (JSON has none);
the subset parses in about 250 lines of C17 in `tools/` (the library never sees it); any TOML
library reads the same file; JSON Schema tooling works on TOML (Taplo).

`.editorconfig` is read **only when asked** (`editorconfig = true` in `bombus.toml`, or
`--editorconfig`), for `indent_style`, `indent_size`, `tab_width`, `end_of_line`,
`insert_final_newline`, and `max_line_length` (as `lint.long.limit`: lint, never reflow).
`trim_trailing_whitespace = false` gets a note that Bombus always trims. Off by default because
many repositories already have an `.editorconfig` with `indent_size = 2` for `*`, and an upgrade
of Bombus must not reformat them (constraint 3 at the level of the command).

### C.2 Three example files

Close to today's style (a team that only wants a longer line, a pinned SQL Server and PascalCase
names):

```toml
version = 1
preset = "bombus"

[lint]
long.limit = 180
caps = "off"
comment = "info"

[tsql]
target-version = 2019
```

Tabs and upper-case keywords:

```toml
version = 1
preset = "bombus"
keyword-case = "upper"
function-case = "upper"
type-case = "upper"
end-of-line = "crlf"
final-newline = "always"

[indent]
style = "tab"
width = 4            # tab-width follows it

[lists]
select = "vertical"

[case]
then = "when-line"

[lint]
long.limit = 200
caps = "off"
or = "error"
```

PostgreSQL-flavoured, with a T-SQL corner and templates:

```toml
version = 1
preset = "bombus"
dialect = "pg"
keyword-case = "lower"
type-case = "lower"
function-case = "keep"       # user functions and built-ins look alike in this code base

[indent]
width = 2

[blank-lines]
max = 2
in-blocks = "keep"

[lint]
long.limit = 100
columns = "error"

[[overrides]]
files = ["legacy/mssql/**/*.sql"]
dialect = "tsql"
tsql.target-version = 2022

[[overrides]]
files = ["templates/**/*.sql.tpl"]
template = true
```

### C.3 Discovery and precedence

For each FILE the CLI formats:

1. `--config PATH` given: that file, no search.
2. Else walk up from the file's directory; the first `bombus.toml` or `.bombus.toml` wins. Stop at
   the file system root, at `--config-root DIR`, or after a file with `root = true`. No merging of
   several files up the tree: the nearest file is the configuration (per-directory override =
   a file in that directory, usually `extends = "../bombus.toml"` plus two keys).
3. `extends = "preset:bombus"` or a relative path. Depth at most 8, cycles are an error, no
   absolute paths, no `~`, no environment expansion, no URLs. Resolved against the extending
   file, and (after `realpath`) required to stay inside the configuration root.
4. `[[overrides]]` whose `files` globs match the path relative to the configuration file, in
   file order, later wins. The glob matcher is linear-time (`*`, `**`, `?`, no regex).
5. For stdin, `--stdin-filepath PATH` names the path used for 2 and 4 (`--name` stays display
   only).

Precedence, highest first:

    --set KEY=VALUE, and the dedicated flags (--dialect, -t, --tab-width, --today)
    the configuration file (with extends and overrides)
    .editorconfig basics, when enabled
    --default KEY=VALUE        (what an editor passes from its settings)
    the preset

That is "flags > file > editor settings > defaults" with the editor's settings arriving as
`--default`, so a repository's file beats a developer's personal editor settings and CI and editor
agree.

### C.4 Debuggability

- `bombus --print-config [FILE]`: the resolved configuration for FILE as TOML, every key present,
  each with its source (`# preset`, `# bombus.toml:12`, `# --set`, `# .editorconfig:4`,
  `# --default`), plus the resolved dialect, target version and a short style id (a hash of the
  resolved table, for bug reports and caches). `--json` for tools.
- `bombus --explain NAME`: for a rule (`break`, `long`, ...): layout or lint, default severity, the
  options that affect it, the paragraph of `spec/RULES.md`, a before/after example. For an option
  key: type, default, values, the rules it changes, an example. Generated from the rule table.
- `bombus --list-options --json`, `--list-rules --json`: for the extension and the docs.
- `bombus --config-check [FILE...]`: parse, resolve, run the style self-test; exit 2 on a problem.
- Configuration errors: `bombus.toml:12:9: config: indent.style = "tab" needs tab-width equal to
  indent.width (4), found 8`, exit 2, nothing formatted. With `--json`/`--sarif` they are a
  result with rule id `config`, level error. Messages name keys and positions; they never echo
  file contents (an `extends` pointed at the wrong file must not leak it into diagnostics).

### C.5 Schema and versioning

- `version = 1` is the schema version of the file. Missing: read as 1. Higher than this binary
  knows: error "this configuration needs a newer bombus".
- **Unknown keys are errors**, in the CLI and in the editor. A formatter that applies a
  half-understood style rewrites files into the wrong style; the diff is the damage. An older
  binary meeting a newer file must stop, not guess. `--config-unknown=warn` exists for bisecting,
  and is never the editor's mode.
- Within a schema version only additions with a default of "today's behaviour" are allowed.
  Renames keep the old key as a deprecated alias for one minor version, reported by
  `--config-check`.
- The library mirrors this: `BmStyle.size`, zero = default, unknown non-zero tail = `BM_EINVAL`.

JSON Schema (for Taplo and for `--print-config --json`):

```json
{
  "$schema": "http://json-schema.org/draft-07/schema#",
  "$id": "https://example.invalid/bombus.schema.json",
  "title": "bombus.toml",
  "type": "object",
  "additionalProperties": false,
  "definitions": {
    "case":   { "enum": ["lower", "upper", "keep"] },
    "list":   { "enum": ["keep", "vertical"] },
    "lint":   { "enum": ["off", "info", "warning", "error"] },
    "layout": { "enum": ["info", "warning", "error"] },
    "style": {
      "type": "object",
      "additionalProperties": false,
      "properties": {
        "preset": { "enum": ["bombus"] },
        "dialect": { "enum": ["tsql", "db2", "pg"] },
        "template": { "type": "boolean" },
        "editorconfig": { "type": "boolean" },
        "tab-width": { "type": "integer", "minimum": 1, "maximum": 16 },
        "end-of-line": { "enum": ["keep", "lf", "crlf"] },
        "final-newline": { "enum": ["keep", "always"] },
        "keyword-case": { "$ref": "#/definitions/case" },
        "function-case": { "$ref": "#/definitions/case" },
        "type-case": { "$ref": "#/definitions/case" },
        "indent": {
          "type": "object", "additionalProperties": false,
          "properties": {
            "style": { "enum": ["space", "tab"] },
            "width": { "type": "integer", "minimum": 1, "maximum": 8 }
          }
        },
        "blank-lines": {
          "type": "object", "additionalProperties": false,
          "properties": {
            "max": { "type": "integer", "minimum": 1, "maximum": 3 },
            "in-blocks": { "enum": ["remove", "keep"] }
          }
        },
        "lists": {
          "type": "object", "additionalProperties": false,
          "properties": {
            "select": { "$ref": "#/definitions/list" }, "group-by": { "$ref": "#/definitions/list" },
            "order-by": { "$ref": "#/definitions/list" }, "declare": { "$ref": "#/definitions/list" },
            "set": { "$ref": "#/definitions/list" }, "exec": { "$ref": "#/definitions/list" }
          }
        },
        "case": {
          "type": "object", "additionalProperties": false,
          "properties": { "then": { "enum": ["keep", "own-line", "when-line"] } }
        },
        "lint": {
          "type": "object", "additionalProperties": false,
          "properties": {
            "long": {
              "oneOf": [
                { "$ref": "#/definitions/lint" },
                { "type": "object", "additionalProperties": false,
                  "properties": { "level": { "$ref": "#/definitions/lint" },
                                  "limit": { "type": "integer", "minimum": 40, "maximum": 10000 } } }
              ]
            },
            "caps": { "$ref": "#/definitions/lint" }, "or": { "$ref": "#/definitions/lint" },
            "declare": { "$ref": "#/definitions/lint" }, "columns": { "$ref": "#/definitions/lint" },
            "comment": { "$ref": "#/definitions/lint" }, "version": { "$ref": "#/definitions/lint" },
            "whitespace": { "$ref": "#/definitions/layout" }, "space": { "$ref": "#/definitions/layout" },
            "case": { "$ref": "#/definitions/layout" }, "blank": { "$ref": "#/definitions/layout" },
            "indent": { "$ref": "#/definitions/layout" }, "break": { "$ref": "#/definitions/layout" }
          }
        },
        "tsql": {
          "type": "object", "additionalProperties": false,
          "properties": { "target-version": { "enum": ["auto", 2016, 2017, 2019, 2022, 2025] } }
        }
      }
    }
  },
  "allOf": [{ "$ref": "#/definitions/style" }],
  "properties": {
    "version": { "const": 1 },
    "root": { "type": "boolean" },
    "extends": { "type": "string", "pattern": "^(preset:[a-z-]+|\\.{1,2}/.*)$" },
    "overrides": {
      "type": "array",
      "items": {
        "allOf": [{ "$ref": "#/definitions/style" }],
        "required": ["files"],
        "properties": { "files": { "type": "array", "items": { "type": "string" }, "minItems": 1 } }
      }
    }
  }
}
```

(With draft-07 `additionalProperties: false` and `allOf` do not compose; the generated schema
inlines the `style` properties at both places. The form above is for reading.)

### C.6 VS Code

How the extension passes configuration: it does not parse anything. It runs the bundled command
with `--stdin-filepath <the document's path> --config-root <its workspace folder>` and one
`--default KEY=VALUE` per style setting the user changed. The command does the discovery, so the
editor and CI resolve the same file by the same code.

Settings contribution (all `"scope": "resource"` unless noted):

| Setting | Type, default | Becomes |
|---|---|---|
| `bombus.config.enable` | boolean, `true` | off: `--no-config` |
| `bombus.config.path` | string, `""` | `--config`, only when inside the workspace folder (below) |
| `bombus.config.useEditorConfig` | boolean, `false` | `--editorconfig` |
| `bombus.style.indentStyle` | `"default"`, `"space"`, `"tab"` | `--default indent.style=` |
| `bombus.style.indentWidth` | `null` or 1..8 | `--default indent.width=` |
| `bombus.style.followEditor` | boolean, `false` | use the `FormattingOptions` VS Code passes (`tabSize`, `insertSpaces`) as the two defaults above |
| `bombus.style.keywordCase`, `.functionCase`, `.typeCase` | `"default"`, `"lower"`, `"upper"`, `"keep"` | `--default *-case=` |
| `bombus.lint.maxLineLength` | `null` or 40..10000 | `--default lint.long.limit=` |
| `bombus.lint.rules` | object: rule → `off`/`info`/`warning`/`error` | `--default lint.<rule>=` |
| `bombus.tsql.targetVersion` | `"auto"`, 2016..2025 | `--default tsql.target-version=` |

Every default is "say nothing", so an installation without settings and without a file behaves as
today. A command "Bombus: Show Configuration For This File" runs `--print-config`; the status bar
item gains the style id's tooltip. Diagnostics take the severity from the command's `--json`
output (a new `severity` field), not from the hard-coded sets.

Safety:

- The configuration is data: enumerations and bounded integers. No key holds a command, a path to
  execute, a plugin, a regular expression or a format string. `extends` and `files` are the only
  path-like values; `extends` is confined to the configuration root after `realpath`, `files` are
  patterns matched against a path, never opened. File size is capped (64 KiB), `extends` depth is
  capped, the glob matcher is linear.
- Because of that, a workspace's `bombus.toml` is read in Restricted Mode too. Not reading it would
  make format-on-save rewrite a repository in the wrong style, which is worse than reading an
  enumeration.
- `bombus.path` stays `machine` scope (it is at HEAD). `bombus.config.path` is listed under
  `capabilities.untrustedWorkspaces.restrictedConfigurations`, and is ignored unless it resolves
  inside the document's workspace folder.
- The extension never builds a shell string: `spawn(command, args)` as today; every `KEY=VALUE` is
  checked against the keys of `--list-options` before it is passed.
- A configuration error is shown once per change of the configuration, formatting is refused (the
  document is not touched), diagnostics show the `config` error at line 1.

Browser (`editors/web`): `Options.style?: Record<string, string | number | boolean>`; the wrapper
calls `wasm_style_set` per key. No discovery there; the host supplies the values.

---

## D. Implementation architecture

### D.1 Public API (`include/bombus.h`)

```c
/* Values of BmStyle fields.  0 is always "the preset's value"; that makes the zero struct
   today's style and lets a caller set only what it wants to change. */
enum { BMS_PRESET_BOMBUS = 1 };
enum { BMS_SPACES = 1, BMS_TABS = 2 };                                /* indent_style */
enum { BMS_LOWER = 1, BMS_UPPER = 2, BMS_AS_WRITTEN = 3 };            /* *_case */
enum { BMS_EOL_KEEP = 1, BMS_EOL_LF = 2, BMS_EOL_CRLF = 3 };          /* eol */
enum { BMS_KEEP = 1, BMS_ALWAYS = 2 };                                /* final_newline */
enum { BMS_REMOVE = 1, BMS_ALLOW = 2 };                               /* blank_in_blocks */
enum { BMS_LIST_KEEP = 1, BMS_LIST_VERTICAL = 2 };                    /* list_form[] */
enum { BMS_THEN_KEEP = 1, BMS_THEN_OWN_LINE = 2, BMS_THEN_WHEN_LINE = 3 };
enum { BMS_OFF = 1, BMS_INFO = 2, BMS_WARNING = 3, BMS_ERROR = 4 };   /* severity[] */
enum { BMS_L_SELECT, BMS_L_GROUP_BY, BMS_L_ORDER_BY, BMS_L_DECLARE, BMS_L_SET, BMS_L_EXEC,
       BMS_L_SLOTS = 12 };                                            /* room to grow without moving fields */
enum { BMS_RULE_SLOTS = 48 };

typedef struct {
	size_t size;                    /* sizeof(BmStyle): BM_STYLE_INIT sets it */
	unsigned char preset;           /* BMS_PRESET_* */
	unsigned char indent_style;     /* BMS_SPACES, BMS_TABS */
	unsigned char indent_width;     /* 1..8; 0: the preset's (4) */
	unsigned char eol;              /* BMS_EOL_* */
	unsigned char final_newline;    /* BMS_KEEP, BMS_ALWAYS */
	unsigned char keyword_case;     /* BMS_LOWER, BMS_UPPER, BMS_AS_WRITTEN */
	unsigned char function_case;
	unsigned char type_case;
	unsigned char max_blank_lines;  /* 1..3; 0: the preset's (1) */
	unsigned char blank_in_blocks;  /* BMS_REMOVE, BMS_ALLOW */
	unsigned char case_then;        /* BMS_THEN_* */
	unsigned char reserved0;        /* comma position: must be 0 */
	unsigned char reserved1;        /* condition alignment: must be 0 */
	unsigned char list_form[BMS_L_SLOTS];      /* by BMS_L_*: BMS_LIST_* */
	unsigned char severity[BMS_RULE_SLOTS];    /* by BM_* rule id: BMS_OFF..BMS_ERROR */
	unsigned short long_line;       /* 40..10000; 0: the preset's (150) */
	unsigned short tsql_target;     /* 2016, 2017, 2019, 2022, 2025; 0: by BmOptions.today */
} BmStyle;
#define BM_STYLE_INIT { .size = sizeof(BmStyle) }

/* BmOptions gains one field at its end: */
	const BmStyle *style;           /* NULL: the Bombus style, as before */

/* Why options are not valid: the field (an offset into BmOptions or BmStyle), its config key
   ("indent.width") and static text.  Returns BM_OK or BM_EINVAL; pure, no allocation. */
typedef struct { int in_style; size_t offset; const char *key; const char *why; } BmOptionsError;
BM_API int bm_options_check(const BmOptions *opt, BmOptionsError *err);

/* The options by name, for hosts that read a file or a settings store: the library is the one
   place that knows keys, values and ranges.  No I/O: strings in, struct out. */
typedef struct {
	const char *key;                /* "indent.width" */
	const char *doc;                /* one line */
	int kind;                       /* BM_KIND_ENUM, BM_KIND_INT, BM_KIND_SEVERITY */
	int min, max, preset;           /* an int's range and its value in the bombus preset */
	const char *const *values;      /* an enum's names, NULL-terminated; values[preset - 1] is the default */
	unsigned layout;                /* 1: changes the formatted text; 0: lint only */
} BmOptionInfo;
BM_API size_t bm_option_count(void);
BM_API const BmOptionInfo *bm_option_info(size_t i);
BM_API int bm_style_set(BmStyle *s, const char *key, const char *value, const char **why);
/* writes the value of option i in the resolved style of opt into buf ("upper", "4") */
BM_API int bm_style_get(const BmOptions *opt, size_t i, char *buf, size_t n);
/* a stable id of the resolved style of opt (same id: same formatting and findings) */
BM_API unsigned long long bm_style_id(const BmOptions *opt);
/* the severity a finding of this rule has under opt: BMS_OFF..BMS_ERROR */
BM_API int bm_rule_severity(const BmOptions *opt, int rule);
/* formats a built-in text covering the rules in opt's dialect: 0 when nothing was kept as written */
BM_API int bm_style_selftest(const BmOptions *opt);
```

ABI and versioning story:

- Both structs are size-prefixed; fields are only ever appended; 0 always means "default".
- A caller built against an **older** header passes a smaller `size`: the missing fields are 0
  (today's rule for `BmOptions`).
- A caller built against a **newer** header passes a larger `size`: today the tail is silently
  cut off (`memcpy` of `min(size)`). Change: if any byte beyond what the library knows is not
  zero, `BM_EINVAL`. A style request is never ignored.
- `style` is a pointer, not an embedded struct, so `BmOptions` does not change size whenever a
  style field is added, a style can be shared between calls, and "no style" is `NULL`. It is read
  during the call only.
- The fixed slot arrays (`BMS_L_SLOTS`, `BMS_RULE_SLOTS`) leave room so that a new list kind or
  rule does not move later fields.
- `BmFinding` does not change (the WebAssembly wrapper asserts its 24 bytes). Severity is a
  function of the rule and the options (`bm_rule_severity`); a rule set to `off` produces no
  finding.
- No new rule ids are needed in v1. Configuration problems are not findings on SQL text: the
  library reports `BM_EINVAL` plus `bm_options_check`; the command reports `config` (a pseudo rule
  in its text, JSON and SARIF output). New ids, when they come (`lint-directive` for B.5), are
  appended before `BM_RULE_COUNT`.

Defaults: `BmOptions` zero-initialised (or `NULL`), `style == NULL`, and `style` pointing at a
zero `BmStyle` all resolve to the same table, which holds today's constants. Test P7 (E.3) pins
that byte for byte.

### D.2 The resolved style (`src/bm.h`, new `src/style.c`)

```c
/* the indentation offsets of rel.c, by slot */
enum {
	D_BLOCK, D_BODY, D_ITEM, D_CASE_PART, D_PAREN_QUERY, D_PAREN_ITEM, D_ARG, D_DECLARE_ALONE,
	D_MERGE_ACTION, D_EXEC_ARG,                    /* one indent */
	D_DECLARE_UNDER, D_SET_UNDER, D_JOIN_ON, D_NESTED_JOIN, D_ROUTINE_PARAM, D_PAREN_ANDOR,   /* alignment */
	D_COUNT
};
enum { WC_KEYWORD, WC_FUNCTION, WC_TYPE, WC_COUNT };   /* word classes for case */

typedef struct {
	/* serialization */
	uint8_t tabs, unit, tabw, eol, final_newline;
	/* case, by word class: BMS_LOWER / BMS_UPPER / BMS_AS_WRITTEN */
	uint8_t casing[WC_COUNT];
	/* breaks */
	uint8_t max_blank, blank_in_blocks, then;
	uint8_t list_form[BMS_L_SLOTS];
	/* indentation */
	int8_t delta[D_COUNT];
	/* lint */
	uint8_t sev[BM_RULE_COUNT];
	uint16_t long_limit, target;
	uint8_t legacy_text;      /* the resolved style is the bombus preset untouched: findings keep their historic wording */
	uint64_t id;
} Style;

int bm_style_resolve(const BmOptions *o, Style *out, BmOptionsError *err);
```

- `Bm` gets `Style st` **by value** (about 100 bytes). No allocation: the allocation counts that
  `bench -c` compares stay identical. Lookups in hot loops are array reads (`m->st.delta[D_ITEM]`),
  O(1), no function pointers, no string compares.
- `init()` calls `bm_style_resolve` in place of today's range checks; failure sets `m->bad`, which
  already ends every entry point with `BM_EINVAL` before lexing.
- `format_run` resolves once; `verify()` copies the same `Style` into the second `Bm` (`v.st =
  m.st`) instead of resolving again. Printer, checker and verifier therefore read one object.
- Nothing outside `style.c` reads `BmStyle` or `BmOptions.style`. A build check enforces it (D.5).

### D.3 One table for the rules' parameters

`src/rules.def`, an X-macro file included by `style.c`, `rel.c`, `check.c`, by the doc generator
and by the tests:

```c
/*        slot             bombus  scales  text at the default                         text otherwise */
DELTA(    D_BLOCK,         4,      UNIT,   "a statement in a block: its begin + 4",    "a statement in a block: one indent under its begin")
DELTA(    D_ITEM,          4,      UNIT,   "a select item: its select + 4",            "a select item: one indent under its select")
DELTA(    D_DECLARE_UNDER, 8,      FIXED,  "a declared variable under the first: declare + 8", NULL)
DELTA(    D_SET_UNDER,     4,      FIXED,  "an assignment under the first: set + 4",   NULL)
...
/*        key                 field            kind      min max preset  layout  doc */
OPTION(   "indent.width",     indent_width,    INT,      1,  8,  4,      1,      "columns of one indent")
OPTION(   "keyword-case",     keyword_case,    ENUM(case), 0, 0, BMS_LOWER, 1,   "case of keywords")
OPTION(   "lint.long.limit",  long_line,       INT,      40, 10000, 150, 0,      "columns a line may have before the long lint")
...
/*        rule         name          class    bombus sev   db2 sev      pg sev */
RULE(     BM_LONG,     "long",       LINT,    BMS_WARNING, BMS_WARNING, BMS_WARNING)
RULE(     BM_DECLARE,  "declare",    LINT,    BMS_WARNING, BMS_OFF,     BMS_OFF)
RULE(     BM_VERSION,  "version",    LINT,    BMS_INFO,    BMS_OFF,     BMS_OFF)
RULE(     BM_INDENT,   "indent",     LAYOUT,  BMS_INFO,    BMS_INFO,    BMS_INFO)
...
```

What the table is and is not:

- It holds every **parameter**: offsets, option names, ranges, defaults, severities per dialect,
  rule names, message texts. From it come `bm_rule_name`, `bm_option_info`, the preset tables,
  `--explain`, `--list-options`, the JSON Schema, the `configuration` block of `package.json`, the
  option and rule tables inside `spec/RULES.md` and both READMEs. `tools/gendoc.c` includes the
  same file and writes them; `build.sh` regenerates and fails when a committed file differs.
- It does **not** hold the rules' logic (the tree walk in `rel.c`, the verdicts in `brk.c`). That
  stays code, described by the prose of `spec/RULES.md`. Claiming more would be a rule DSL (F.2).
- Keeping `RULES.md` the single source of truth for prose: its numbers become generated spans
  (`<!-- gen:delta D_ITEM -->4<!-- /gen -->`), its option tables generated blocks, and a test
  checks that every slot and every option key is mentioned in it and that every finding message
  in the code belongs to a table row.

Message texts: `BmFinding.msg` is static text and several messages contain a number ("+ 4",
"150"). Each row has the historic text, used when the resolved style is the untouched preset
(`legacy_text`), and a number-free text otherwise; the numbers travel in `want`/`have` as they do
now. Findings at the default stay byte-identical; `tools/perturb.c` (which matches some messages
by text) and message-bucketed tuning keep working. Drop the historic texts at 1.0.

### D.4 How each file consumes the style

| File | Reads | Change |
|---|---|---|
| `tok.c` | `st.casing[]`, `st.tabw`, `st.tabs`, `st.unit` | `bm_case_rule` gets the target case from `casing[class]`. New shared primitives: `bm_recase(st, class, in, n, out)`; `bm_indent_put(st, col, buf)` (the bytes of a line's indentation) and `bm_indent_ok(st, bytes, n)` (are these bytes that form), so the printer and the checker cannot differ on what an indentation looks like; `bm_col_step` takes `st.tabw` as today's `m->tab`. `bm_want_gap` is unchanged in v1. |
| `brk.c` | `st.max_blank`, `st.blank_in_blocks`, `st.list_form[]`, `st.then` | `bm_blank_rules`: `nl > max_blank + 1`; skip the opener/closer verdicts when blanks in blocks are allowed. `list_breaks` takes the list slot: `if (!n \|\| (inline_ && form == KEEP)) return`. `N_CASE`: `own` starts from the option instead of -1. Nothing else. `brk.c` never reads the indent or the case. |
| `rel.c` | `st.delta[]` | Each literal offset becomes `D(slot)`, each message `WHY(slot)`. No control-flow change. |
| `check.c` | `st.sev[]`, `st.long_limit`, `st.target`, and the primitives | `whitespace()`: tabs via `bm_indent_ok`; line end against `st.eol`; final newline. `cases()`: fix text by target case. `lint()`: `long_limit`; dialect conditions replaced by `sev[rule] == BMS_OFF`. `versions()`: `st.target ? st.target : bm_sql_server_oldest(today)`. Findings of an `off` rule are not emitted; **the verifier's layout check does not go through severities** (it looks at rule ids `BM_WHITESPACE..BM_BREAK`, which can never be off). |
| `print.c` | `st.max_blank`, primitives | `settle()`: the cap from `st.max_blank`. `write_text()`: `bm_indent_put` at the three places that write an indentation (a placed line, a kept range's first line, a moved line inside a kept range); `p.eol` from `st.eol`; final newline. `token()`: `bm_recase`. |
| `facts.c` | `st.tabw` | Columns, as today. The `-- fmt: on` line joins the kept region (B.5). |
| `bm.c` | everything through `init()` | `same_token` per B.6, with a per-token "inside a SET option statement" bit computed once in O(tokens + nodes) (fixes 0.2 finding 3). `verify()` shares the `Style`. `chunk_cuts()`: the blank-line cap from the style; forced `eol` passes through; the path is still skipped for templates, dialects and `fmt:` directives. |
| `lex.c`, `parse.c`, `words.c`, `builtins.c` | nothing | The style never changes tokens or the tree. |

Entry points:

- `bm_format`: resolve once; the style id is part of nothing persistent, so no cache issues.
- `bm_check`: findings are relative to the configured style; `off` rules are absent; `want` of a
  `long` finding is the configured limit.
- `bm_edit`: unchanged logic (tokens are matched by index); validates options like the others.
- `bm_statements`, `bm_parse_stats`, `bm_dump_tree`: style-independent; they still fail with
  `BM_EINVAL` on an invalid style, so a host finds out at its first call, whichever it is.
- `bm_today`: unchanged; not called when `tsql_target` is set.

### D.5 Guard rails in the build

- `rel.c`, `brk.c`, `print.c`, `check.c`, `tok.c` contain no bare layout number: a script in
  `build.sh` greps `set(`/`set_node(` calls for integer literals other than 0 and fails.
- Only `style.c` mentions `BmStyle` or `->style`.
- `static_assert(BM_RULE_COUNT <= BMS_RULE_SLOTS)`, and on the wasm target the field offsets of
  `BmStyle`.
- The one helper for tools and tests that turns bits and `KEY=VALUE` pairs into `BmOptions`
  replaces the three copies (`bm_opts_ring`, two `OPT`s).

### D.6 Migration plan

Each step ships alone. "Output-identical" means: with no configuration, every formatted byte and
every finding (rule, position, text) is what 0.5.4 gives.

| Step | Content | Output at the default |
|---|---|---|
| **0** | Pure refactor. `Style` in `Bm`, `style.c` with the one preset, `rules.def`, every constant of A.1–A.5 read from the table, shared primitives `bm_indent_put`/`bm_indent_ok`/`bm_recase`, `verify()` sharing the `Style`. No public API change, no new behaviour. | Identical, including allocation counts. |
| **1** | Harness and the pre-existing bugs: `perturb`, `fuzz`, `bench`, `chunkdiff`, `bmparse` take `--set KEY=VALUE` through an internal entry; the matrix runner; the perturb tab fix; the `same_token` quadratic; the `-- fmt: on` rule; the leading-comma wrap fix (below). | Identical except: texts that today end in a `format` fallback because of a `fmt: on` line are now formatted; wraps written with leading commas lose the staircase. Both need a corpus diff reviewed by the owner. |
| **2** | Public API (`BmStyle`, `BmOptions.style`, `bm_options_check`, option introspection, `bm_rule_severity`). Lint-only options: `lint.long.limit`, per-rule severities, `tsql.target-version`. CLI: `bombus.toml`, discovery, `--set`, `--default`, `--print-config`, `--explain`, `--config-check`; `--json` gains `severity`. Extension: lint settings, severities from the command. | Identical. No layout option exists yet, so the guarantee cannot be affected. |
| **3** | Serialization: `end-of-line`, `final-newline`, `indent.width`, `indent.style` (+ the tab-width rule). | Identical. |
| **4** | Case: `keyword-case`, `function-case`, `type-case`, verifier per B.6. | Identical. |
| **5** | Breaks: `blank-lines.max`, `blank-lines.in-blocks`, `lists.*`, `case.then`; chunked path honours the cap. | Identical. |
| **6** (after 1.0, each needs a spec change first) | `comma = "leading"`; a `block` preset (`conditions = "indent"`); space-before-paren. | — |

The leading-comma fix (step 1), as specified for `spec/RULES.md` section N: *"The line above" of a
continuation is searched from the last token on an earlier input line: tokens of the
continuation's own input line that moved to the line before (a leading comma) are not the line
above.* In `shift_col`: step `q` back while it is on `t`'s own input line. Effect:

```
select f(a                 select f(a,
       , b         ->               b,
       , c)                         c)
```

The item keeps its own column and moves with the real line above. The prototype shows no other
output change on its corpus and passes `perturb`/`fuzz` in three configurations. It also extends
the normal form: "comma at the end of the line or at the start of the next" stops being
observable in wraps, as it already is in lists.

Leading-comma *output* (step 6) is then a real style with three spec decisions to make first:
the item's relation anchors on the comma token (the `bm_glued_semi` pattern already does this for
`;with`), the gap rule gains "one space after a line-leading comma", and `V_MOVE` inverts (a
trailing comma moves to the next line). It is preset-level work with its own golden files.

---

## E. Verification

### E.1 The matrix

Layout dimensions in v1 and their test values:

    dialect {tsql, db2, pg} × template {off, on} × indent.style {space, tab} × indent.width {2, 3, 4, 8}
    × keyword-case {lower, upper, keep} × function-case {3} × type-case {3} × end-of-line {keep, lf, crlf}
    × final-newline {keep, always} × blank-lines.max {1, 2, 3} × blank-lines.in-blocks {2}
    × lists.{select, group-by, order-by, declare, set, exec} {keep, vertical} × case.then {3}

About 20 million combinations. A pairwise covering array needs at least 12 rows (the two largest
domains) and comes out around 20–25 with a greedy generator. `tools/matrix.c` (deterministic, no
dependency, fixed seed) writes `tests/matrix.txt`, one `KEY=VALUE` list per row; the file is
committed and CI fails when regenerating changes it. Row 1 is always the default. Rows that are
invalid by B.3 (tab width) are repaired by the generator, not skipped.

Lint options are not in the layout matrix. That is justified by a property, not by assumption:
P6 below.

Nightly: 3-wise coverage (a few hundred rows) and random valid configurations with rotating seeds.

### E.2 The existing properties, per row

For every row, on the golden corpus (when present), the synthetic shapes and the samples:

| Property | Tool | Change needed |
|---|---|---|
| Tokens and tree preserved, fmt(fmt(x)) = fmt(x), checker clean | built into `bm_format`; `fuzz` from outside | none beyond `--set` |
| Checker and formatter agree | `fuzz` | none |
| Normal form: fmt(p(O)) = O | `perturb` | The perturbations must read the style: tab width from it; the *case* perturbation flips toward the non-canonical case and is skipped for classes set to `keep`; the *indent* perturbation writes arbitrary mixes of tabs and spaces; the *eol* perturbation is skipped for `keep` only when it would change the first line break; forced-vertical lists and forced `then` get a new perturbation (join them; expect them back). |
| Per-statement fallback | `perturb -k` | none |
| Batches = whole text | `chunkdiff` | none |
| Linear time and memory | `bench --scale` | run for the default and the two rows with the most non-default values; add the "SET option in the wrong case × N" shape |
| **No new fallback** | new gate | On the corpus, the number of `format` findings in each row equals the default's. This is the gate for "a configuration must not degrade into giving up". |

### E.3 New properties

- **P6, lint independence.** For random pairs of configurations that differ only in fields marked
  `layout = 0` in the option table, `bm_format` output is byte-identical. This is what keeps lint
  options out of the matrix, and it checks the `layout` flag of every option.
- **P7, default equivalence.** `NULL` options, zero `BmOptions`, zero `BmStyle`, and a `BmStyle`
  with every field set to its preset value explicitly: identical output and findings on the whole
  corpus.
- **P8, commuting squares.** Three options are pure re-serializations, so the default output is an
  oracle for them:
  - `fmt[tabs](x) = retab(fmt[spaces](x))`, where `retab` rewrites each line's leading spaces;
  - `fmt[upper](x) = recase(fmt[lower](x))` on the tokens `bm_case_rule` names;
  - `fmt[crlf](x) = unix2dos(fmt[lf](x))`.
  `retab`, `recase` and the eol conversion live in the test tool, written independently of the
  library's primitives. These catch a wrong serialization even when it is self-consistent.
- **P9, width scaling.** For texts without unplaced lines, every line's column under
  `indent.width = w` is determined by its column under 4 and its relation chain; checked by
  recomputing the columns from `bm_relations` on the output (the checker already does this) with
  an independent evaluation in the test.
- **P10, self-test totality.** `bm_style_selftest` passes for every matrix row and every random
  valid configuration.
- **Not a gate:** fmt[A](fmt[B](x)) = fmt[A](x). It fails on wrap continuations (0.3). Report the
  rate as a metric; it tells users what "switching style" costs.

### E.4 Configuration fuzzers

- **Struct fuzzer** (in `tools/fuzz.c`, a mode): random bytes as `BmStyle` and as the tail of
  `BmOptions`, random `size`, including values out of range and non-zero bytes past the known
  size. Required: `BM_EINVAL`, or a result that satisfies the four fuzz properties; never a crash;
  `bm_options_check` agrees with `bm_format` on validity.
- **Valid-configuration fuzzer**: a random valid configuration per iteration on top of the text
  mutations that exist. Replaces "seed × file" by "seed × file × configuration".
- **File fuzzer** for the TOML subset parser and discovery in the command (sanitizer build):
  malformed files, deep `extends`, cycles, paths that leave the root, huge files: exit 2 with a
  `config` message, no crash, no read outside the root.

### E.5 Golden files

- One directory per **preset** with hand-reviewed outputs for the shared inputs
  (`spec/golden/<preset>/NAME.out.sql`). Today's directory is the `bombus` preset, unchanged.
- No hand-kept golden files per option. Options are covered by P8 (derived from the default
  golden), by the matrix properties, and by a small table-driven unit test per option (three or
  four literal before/after pairs each in `tests/test.c`, which also feed `--explain`).

### E.6 CI matrix

    compiler {zig cc, clang, gcc*}  ×  SAN {0, 1}            : unit tests, default row, speed gate
    matrix row (pairwise, ~22)      ×  dialect corpus         : perturb, fuzz (short), keep-stress, chunkdiff, no-new-fallback
    wasm                                                     : web test with a style object
    extension                                                : stub test with a bombus.toml and with --default settings
    docs                                                     : gendoc output equals the committed files
    nightly                                                  : 3-wise rows, long fuzz, config fuzzers, bench -c against the stored baseline

(*) gcc 13 currently stops on `-Werror=unused-value` in `src/parse.c`; fix that or leave gcc out,
but decide, since a third compiler is cheap coverage.

### E.7 Acceptance criteria per step

| Step | Done when |
|---|---|
| 0 | `bench -c BASELINE` over the private corpus: every output hash **and every allocation count** equal to 0.5.4. `bmparse --check` message buckets equal. Golden, perturbation, fallback, fuzz, scale, batches, stack, CLI, extension and web gates pass unchanged. The grep guard of D.5 passes. `sizeof(Bm)` growth under 256 bytes. Public header diff is empty. |
| 1 | The four findings each have a regression test that fails on 0.5.4. `perturb` passes on the corpus with the tab fix (it reports false failures before). The new scale shape is under 7×. The corpus diff against step 0 consists only of (a) texts that had a `format` finding at a `fmt: on` line and (b) lines after a moved leading comma; the owner has read the diff. The matrix runner runs row 1 and gives the same numbers as the old gates. |
| 2 | P6 and P7 pass. Golden outputs identical with and without a `bombus.toml` that sets only lint keys. `--print-config` round-trips (its output, used as the file, prints itself). Unknown key, out-of-range value, `extends` cycle and escape each exit 2 with file, line and key. Config file fuzzer clean under sanitizers. With `tsql.target-version` set, a build with `time()` stubbed to abort passes the suite. The three severity tables outside the library are gone. A library built at this step accepts a 0.5.4 caller's `BmOptions` (size test) and rejects a non-zero unknown tail. |
| 3 | Every matrix row over the step's dimensions passes E.2 including no-new-fallback. P8 (tabs, eol) and P9 pass. The tab-width conflict is rejected by library and command with the same key. Struct fuzzer clean. Default row: step 0's criteria again. |
| 4 | Matrix rows including the case dimensions pass. P8 (case) passes. A dedicated test: for each case policy, no token that is not in a word or built-in table changes under `upper`; MixedCase unknown words never change under any policy. `same_token` unit tests cover each class × policy, and the "wrong direction" (an output upper-cased under `lower`) is rejected. Scale gate on the SET-option shape. |
| 5 | Full pairwise matrix passes. The new perturbations (join a forced-vertical list, move a forced `then`) are exercised: perturbation count per row within 20% of the default's. `chunkdiff` passes for `blank-lines.max` 1, 2, 3. |
| every step | Default-row golden corpus unchanged (or, in step 1 only, changed exactly as reviewed); `spec/RULES.md`, READMEs, schema and `package.json` regenerate without a diff; version bumped in the three places `build.sh` compares. |

---

## F. Risks, alternatives, recommendation

### F.1 Risks

1. **Verification debt grows with every option.** Each layout option is a matrix dimension
   forever. Mitigation: the bar for class (ii) in section A; lint options kept out by P6;
   commuting squares; the reserved-but-rejected values so that "almost supported" does not exist.
2. **Printer-only logic.** Finding 1 shows the printer has behaviour the checker does not mirror
   (kept gaps, kept ranges and their shift, generic statements, the blank cap written as a literal
   in two files plus the chunker). Step 0 must list every such site and route it through a shared
   primitive or the table. Sites found so far: `-- fmt: on`; `p->nl[t] = 2`; `chunk_cuts`' blank
   handling; `spaces()` for indentation vs the checker's tab test; `p.eol` vs `bm_eol`; the final
   line breaks.
3. **Wrap continuations keep an author's column.** After a change of indent width or of
   tab/space, hand-aligned continuation lines keep their offset to the line above, which may no
   longer be what the author aligned to. Not a guarantee violation; a documentation and
   expectations issue ("reformatting to a new style keeps your wraps, it does not redo them").
4. **Upper-case and case-sensitive collations** (B.6). Mitigated by requiring table membership;
   residual risk equals today's for words in the tables.
5. **Tabs with a river style** give tabs plus alignment spaces on `and`/`or`/`on` lines. Correct
   only at the configured tab width. Documented; the real answer is a block preset later.
6. **Product identity.** "The Bombus style" becomes "a Bombus style". The preset stays the
   default, `--print-config` shows every deviation, the style id goes into bug reports.
7. **Surprise from files that already exist** (`.editorconfig`): opt-in only.
8. **Message texts with numbers** changing under a non-default style: handled by the two-text
   rows; anything that buckets findings by text must be told.
9. **ABI**: `BmOptions` grows by a pointer; the wasm wrapper's layout assertions and the
   JavaScript API change together with it in one release.
10. **Default version lint still reads the clock** until the owner decides B.7's 1.0 change.

### F.2 Alternatives considered

- **Do not make the style configurable; ship two or three blessed presets.** Cheapest to verify
  (three rows), keeps the identity. But it does not answer the three things teams are actually
  blocked on, which the extension's own README lists as its first limitation: indentation, casing,
  line width. Two of those are serializations and one is lint; none needs a second style. And
  150, the target version and severities are not style at all. **Verdict: adopt the principle for
  everything structural (class iii is preset-only), reject it as the whole answer.**
- **A rule DSL** (relations and break rules as data in the configuration). The space of styles
  becomes unbounded; a file can describe layouts that do not settle (the printer's round limit
  then turns into fallback) or that the checker cannot express; nothing can be tested ahead of
  time. The X-macro table is a closed, compile-time version of the same idea, and that is as far
  as it should go. **Rejected.**
- **Lua or WebAssembly plugins.** Against constraint 2 on every count (dependency, reentrancy,
  allocator), and it is precisely workspace-supplied code execution. **Rejected.**
- **A post-processor** (format in the one style, then retab / recase / convert line ends as a
  separate pass). Attractive for the serialization options, and P8 shows it is equivalent. But
  `bm_check` must judge a user's file in the configured style anyway, so the checker needs the
  shared configuration regardless; a separate pass would be a second implementation of what the
  checker verifies. **Used as the test oracle (P8), not as the architecture.**
- **A reflowing `max-line-length`.** Changes what the output depends on (widths, not only tokens
  and choices); needs a different layout engine and a different proof. **Out of scope; the limit
  stays lint.**
- **In-file directives for style.** Rejected in B.5.

### F.3 Recommendation

Make it configurable, narrowly:

1. Options only for serialization (indent width and character, line ends, final newline, case of
   keywords / built-in functions / types), for the few choice sites that can be forced with the
   existing verdicts (vertical lists, `then`), blank-line caps, and lint (limit, severities,
   target version).
2. Everything structural through presets with golden files; one preset in 1.0.
3. One resolved table inside the library that printer, checker, relations and verifier all read;
   one validation function; unknown or conflicting input is an error before any text is touched.
4. The command owns files and discovery; the extension passes settings as defaults to the command
   and trusts nothing from the workspace but enumerated data.

### F.4 If there were one week

In this order; each item is useful if the week ends after it.

1. **Step 0** (2–3 days): the refactor, with `bench -c` proving byte and allocation identity. It
   is the precondition for everything and it flushes out printer-only logic.
2. **Step 1's fixes** (1 day): the `fmt: on` disagreement, the perturb tab width, the `same_token`
   quadratic, each with a regression test. These are bugs today, independent of configuration.
   (The leading-comma fix only if the corpus diff can be reviewed in the week.)
3. **The matrix runner** with `--set` in `perturb` and `fuzz` (half a day): from then on every
   later option is tested the day it is written.
4. **Lint-only options end to end** (1–2 days): `lint.long.limit`, severities in the library,
   `tsql.target-version`, `bombus.toml` with discovery and `--print-config`. This closes two of
   the open issues (150, wall clock) with zero risk to the guarantee, and puts the whole plumbing
   (struct, validation, file, CLI, extension) in place, so that `indent.width` and
   `keyword-case` in the following week are each a table entry, a primitive and a matrix
   dimension rather than a project.

---

## Worked example: `indent.width = 2` and `keyword-case = "upper"`, end to end

`bombus.toml` next to `proc.sql`:

```toml
version = 1
keyword-case = "upper"
[indent]
width = 2
```

1. **Command** (`tools/bombus.c` + new `tools/config.c`): finds the file by walking up from
   `proc.sql`, parses it, and for each key calls `bm_style_set(&style, "keyword-case", "upper",
   &why)` and `bm_style_set(&style, "indent.width", "2", &why)`. An unknown key or value stops
   here with `bombus.toml:2:1: config: ...`, exit 2. Then `opt.style = &style` and
   `bm_options_check(&opt, &err)` once, before any file is read.
2. **`bm.c` `init()`**: `bm_style_resolve(opt, &m->st, NULL)`. Preset `bombus`, dialect overlay
   tsql, then the two fields: `st.unit = 2`; every `DELTA(..., UNIT, ...)` slot becomes 2
   (`delta[D_BLOCK] = delta[D_ITEM] = delta[D_CASE_PART] = ... = 2`); the `FIXED` slots keep
   8, 4, 2, 5, 3, 1; `st.casing[WC_KEYWORD] = BMS_UPPER`, the other two classes stay lower;
   `st.legacy_text = 0`; `st.id` is the hash.
3. **`lex.c`, `parse.c`**: untouched. Same tokens, same tree as with any style.
4. **`facts.c`**: columns of the input with `st.tabw` (4, unchanged).
5. **`tok.c`**: `bm_case_rule(m, f, i, &why)` classifies `select` as a keyword, reads
   `st.casing[WC_KEYWORD]`, sees lower-case letters, returns `BM_CASE` ("a keyword not in upper
   case"). For `isnull` (class function, policy lower) it returns 0. `bm_want_gap` does not look
   at the style.
6. **`brk.c`**: `bm_break_rules` and `bm_blank_rules` run exactly as at the default. They read
   neither `unit` nor `casing`. The set of line breaks in the output is the same as with indent 4.
7. **`rel.c`**: `case N_SELECT: ... set_node(r, it, REL_COL, a, D(D_ITEM), WHY(D_ITEM))` records
   "its select + 2" for each item; `N_JOIN` still records `D(D_JOIN_ON)` = 2 and
   `D(D_NESTED_JOIN)` = 5; `and`/`or` stay `REL_RIGHT`.
8. **`print.c`**: `settle()` as always. `write_text()`: for each line start,
   `bm_rel_col(...)` evaluates the relation on the columns already written, then
   `bm_indent_put(&m->st, col, ...)` writes `col` spaces (style is spaces). `token()`:
   `bm_case_rule` says `BM_CASE`, `bm_recase(&m->st, WC_KEYWORD, ...)` writes `SELECT`.
9. **`bm.c` `verify()`**: the output is lexed and parsed into `v`, with `v.st = m.st`.
   - `same_token`: `select` vs `SELECT`: the input word is in the word table, class keyword, the
     policy's target is ASCII-upper of the input, the output equals it: accepted. An identifier
     that came out changed would match neither the input nor any allowed target: "the tokens
     would change", and that statement is kept as written.
   - same tree; `bm_print(v)` again gives the same bytes;
   - `bm_check_run(v)` with the same `Style`: **`check.c`** `indentation()` evaluates the same
     relation table on the output's columns and finds every line where "+ 2" puts it;
     `cases()` finds no keyword that is not upper case; `whitespace()` asks `bm_indent_ok` and
     gets yes. No layout finding.
10. **Result**

```sql
-- in                                     -- out
select o.id,                              SELECT
       isnull(o.name, '') as nm             o.id,
from dbo.orders o                           isnull(o.name, '') AS nm
join dbo.c c on c.id = o.cid              FROM dbo.orders o
where o.x = 1 and o.y = 2                 JOIN dbo.c c
                                            ON c.id = o.cid
                                          WHERE o.x = 1
                                            AND o.y = 2
```

(`ON` at join + 2 is the alignment constant, which here happens to equal the indent; `AND` is
right-aligned with `WHERE` as in the default style.)

`bombus --check proc.sql` on the *default-style* version of the same file now reports `indent`
findings with `want`/`have` and the number-free text ("a select item: one indent under its
select"), and `case` findings "a keyword not in upper case"; `-w` fixes all of them and a second
`--check` is silent. That is the agreement gate, in a non-default style.
