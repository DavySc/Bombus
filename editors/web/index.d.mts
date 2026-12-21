// Types for index.mjs (.d.mts: TypeScript looks for it beside an .mjs): bombus in the browser through WebAssembly.

export type Dialect = 'tsql' | 'db2' | 'pg';

export interface Options {
  /** the text is a code-generator template ([PARAM] placeholders, pieces of a procedure) */
  template?: boolean;
  /** default tsql */
  dialect?: Dialect;
  /** check, and format's findings: also what only the author can fix (long lines, capitals, ...) */
  lint?: boolean;
  /** options over the Bombus style, with the keys of bombus.toml ('keyword-case': 'upper', 'indent.width': 2);
   * a key or value that does not exist throws a RangeError that says why. options() lists them */
  style?: Record<string, string | number | boolean>;
}

export interface OptionInfo {
  /** 'indent.width' */
  key: string;
  doc: string;
  kind: 'enum' | 'int';
  /** an enum's values */
  values?: string[];
  /** an int's range */
  min?: number;
  max?: number;
  /** the value in the Bombus style */
  default: string | number;
  /** it changes the formatted text (else only the findings) */
  layout: boolean;
  /** a detail of the look: for tweaking, or for infer() to find */
  advanced: boolean;
}

export interface Shown {
  /** no: the examples do not tell; guessed: they do not, but the value goes with what they do show;
   * shown: every place that tells is for the value; mixed: most are */
  how: 'no' | 'guessed' | 'shown' | 'mixed';
  /** the places that tell (a line, a word, a list), and how many of them are against the value */
  places: number;
  against: number;
}

export interface Inferred {
  /** the options that differ from the Bombus style, ready for Options.style */
  style: Record<string, string | number>;
  /** for every option key */
  shown: Record<string, Shown>;
  /** layout findings left in the examples under the style: what no option explains */
  findings: number;
  /** under the Bombus style, for comparison */
  presetFindings: number;
  /** statements that do not parse: they show nothing */
  skipped: number;
  tokens: number;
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
  /** error: kept as written (does not parse, or not formatted safely); warning: lint the author must fix; info: layout format fixes,
   * and version. The style's lint.* options change all but the first */
  severity: 'error' | 'warning' | 'info';
  /** a rule only the author can satisfy (reported with lint only, or when the style makes it an error) */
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
  /** the style's options, in the library's order */
  options(): readonly OptionInfo[];
  /** the style of example texts: the one with the fewest layout findings in them */
  infer(texts: string | string[], options?: Pick<Options, 'template' | 'dialect'>): Inferred;
}

/** compiles and instantiates the wasm; rejects when it cannot be fetched or compiled (CSP without 'wasm-unsafe-eval') */
export function load(source: string | URL | Response | ArrayBuffer | ArrayBufferView | WebAssembly.Module): Promise<Formatter>;
