// Types for index.mjs (.d.mts: TypeScript looks for it beside an .mjs): bombus in the browser through WebAssembly.

export type Dialect = 'tsql' | 'db2' | 'pg';

export interface Options {
  /** the text is a code-generator template ([PARAM] placeholders, pieces of a procedure) */
  template?: boolean;
  /** default tsql */
  dialect?: Dialect;
  /** check, and format's findings: also what only the author can fix (long lines, capitals, ...) */
  lint?: boolean;
}

export interface Finding {
  /** UTF-16 offset into the text the finding is on */
  offset: number;
  /** from 1 */
  line: number;
  /** from 1, in code points */
  column: number;
  /** parse, unclosed, encoding, format, whitespace, space, case, blank, indent, break, long, caps, or, declare, columns, comment, version */
  rule: string;
  /** error: kept as written (does not parse, or not formatted safely); warning: lint the author must fix; info: layout format fixes, and version */
  severity: 'error' | 'warning' | 'info';
  /** a rule only the author can satisfy (reported with lint only) */
  lint: boolean;
  /** what is wrong, worded as the bombus command prints it */
  message: string;
  /** what to do about it, or null */
  fix: string | null;
}

export interface Edit {
  /** replace text.slice(start, end) (UTF-16 offsets into the input) by text */
  start: number;
  end: number;
  text: string;
}

export interface FormatResult {
  /** the smallest edit that formats the text (or the range); null when nothing changes */
  edit: Edit | null;
  /** the input with the edit applied */
  text: string;
  /** a statement was kept as written: it does not parse, or could not be formatted safely */
  kept: boolean;
  /** findings on text, for a whole-text format; none for a range */
  findings: Finding[];
}

export interface Formatter {
  /** range: format only the tokens that start in [start, end) (UTF-16 offsets), an editor's selection */
  format(text: string, options?: Options & { range?: { start: number; end: number } }): FormatResult;
  /** findings in text order */
  check(text: string, options?: Options): Finding[];
}

/** compiles and instantiates the wasm; rejects when it cannot be fetched or compiled (CSP without 'wasm-unsafe-eval') */
export function load(source: string | URL | Response | ArrayBuffer | ArrayBufferView | WebAssembly.Module): Promise<Formatter>;
