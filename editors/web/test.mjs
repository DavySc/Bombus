// The WebAssembly build against the bombus command: the same formatted text,
// the same findings, the same selection edits, on the golden files (when the
// repository has them) and on texts made here (non-BMP characters, CRLF,
// templates, the dialects).
//   node editors/web/test.mjs build/bombus.wasm build/bombus.exe
import { spawnSync } from 'node:child_process';
import { readFileSync, readdirSync, existsSync } from 'node:fs';
import { join, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';
import { load } from './index.mjs';

const root = join(dirname(fileURLToPath(import.meta.url)), '..', '..');
const [wasm = join(root, 'build/bombus.wasm'), exe = join(root, 'build/bombus.exe')] = process.argv.slice(2);
const mf = await load(readFileSync(wasm));

let cases = 0, failed = 0;
function same(what, want, have) {
	cases++;
	if (want === have) return;
	failed++;
	let i = 0;
	while (i < want.length && want[i] === have[i]) i++;
	console.log(`FAIL ${what}: differ at ${i}\n  command: ${JSON.stringify(want.slice(Math.max(0, i - 40), i + 60))}\n  wasm:    ${JSON.stringify(have.slice(Math.max(0, i - 40), i + 60))}`);
}

function cli(args, input) {
	const r = spawnSync(exe, [...args, '-'], { input: Buffer.from(input, 'utf8'), maxBuffer: 1 << 28 });
	if (r.error || r.status === 2) throw new Error(`bombus ${args.join(' ')}: ${r.error ?? r.stderr}`);
	// stderr is a text stream: CRLF on Windows
	return { out: r.stdout.toString('utf8'), err: r.stderr.toString('utf8').replace(/\r\n/g, '\n') };
}

// the findings as the command prints them
const lines = fs => fs.map(f => `-:${f.line}:${f.column}: ${f.rule}: ${f.message}${f.fix ? `; fix: ${f.fix}` : ''}\n`).join('');

const utf8 = (s, u) => Buffer.byteLength(s.slice(0, u), 'utf8');

function compare(name, text, opts) {
	const flags = [...(opts.template ? ['-t'] : []), ...(opts.dialect ? ['--dialect', opts.dialect] : [])];
	const label = `${name}${flags.length ? ' ' + flags.join(' ') : ''}`;
	if (/^```/m.test(text)) return;   // Markdown: the command's own, not the library's
	// format: the text, and its findings with lint
	const f = cli([...flags, '--lint', '--name', '-'], text);
	const w = mf.format(text, { ...opts, lint: true });
	// a lone surrogate reaches the command as U+FFFD; the wasm's edit leaves it
	// as it was outside the statements it changes (toWellFormed: the same text
	// for every other input)
	same(`${label}: format`, f.out, w.text.toWellFormed());
	same(`${label}: format findings`, f.err, lines(w.findings));
	same(`${label}: format without lint`, cli([...flags, '--name', '-'], text).err, lines(mf.format(text, opts).findings));
	// the edit applies to give the text
	if (w.edit) same(`${label}: edit`, w.text, text.slice(0, w.edit.start) + w.edit.text + text.slice(w.edit.end));
	// check, with and without lint
	same(`${label}: check --lint`, cli([...flags, '--check', '--lint', '--name', '-'], text).err, lines(mf.check(text, { ...opts, lint: true })));
	same(`${label}: check`, cli([...flags, '--check', '--name', '-'], text).err, lines(mf.check(text, opts)));
	// selections: every third line, a few lines at a time
	const starts = [0];
	for (let i = text.indexOf('\n'); i >= 0; i = text.indexOf('\n', i + 1)) starts.push(i + 1);
	for (let k = 1; k < starts.length; k += 3) {
		const start = starts[k], end = starts[Math.min(k + 2, starts.length - 1)] ?? text.length;
		const want = cli([...flags, '-q', '--range', `${utf8(text, start)}:${utf8(text, end)}`], text).out;
		same(`${label}: range ${start}:${end}`, want, mf.format(text, { ...opts, range: { start, end } }).text.toWellFormed());
	}
}

// the golden files (a private repository's; the public one has none)
const golden = join(root, 'spec', 'golden');
if (existsSync(golden)) {
	for (const dir of readdirSync(golden, { withFileTypes: true }).filter(d => d.isDirectory()).map(d => d.name)) {
		for (const file of readdirSync(join(golden, dir)).filter(f => f.endsWith('.sql'))) {
			const text = readFileSync(join(golden, dir, file), 'utf8');
			compare(`${dir}/${file}`, text, {});
			compare(`${dir}/${file}`, text, { template: true });
		}
	}
}

// texts made here
const made = {
	'non-BMP': "select @a = '😀 x' -- 𝄞 note\nfrom   t\nwhere  x = 1 and y='é😀'\n",
	'CRLF': 'IF @a = 1\r\nBEGIN\r\n  SELECT 1   FROM t WHERE x=1\r\nEND\r\n',
	'empty': '',
	'unclosed': "select 'abc\nfrom t\n",
	'does not parse': 'select from where )\nselect 1\n',
	'long line, capitals': `select ${Array.from({ length: 40 }, (_, i) => `ColumnName${i}`).join(', ')} from MyTable where a = 1 or b = 2\n`,
	'template': 'left join [TAB] t2\n  on t2.id = t.id\nwhere t.x   = 1\n',
	'lone surrogate': "select '\ud800' as x,  1\n",
	'tabs and blanks': 'select\t1\n\n\n\nselect  2   \n',
};
for (const [name, text] of Object.entries(made)) {
	compare(name, text, {});
	compare(name, text, { template: true });
	compare(name, text, { dialect: 'pg' });
	compare(name, text, { dialect: 'db2' });
}
compare('pg block', 'do $$\nbegin\nif x then\nraise notice $q$hi$q$;\nend if;\nend\n$$;\n', { dialect: 'pg' });
compare('db2 block', 'begin\ndeclare x int default 0;\nif x = 1 then\nset x = 2;\nend if;\nend\n', { dialect: 'db2' });

// a trap or a bad option must not break the formatter for later calls
let threw = false;
try { mf.format('select 1', { dialect: 'oracle' }); } catch { threw = true; }
same('a bad dialect throws', 'true', String(threw));
same('still works after it', 'select 1\n', mf.format('select 1\n').text);

// ---- styles ----

const throws = (what, f, why) => { let e; try { f(); } catch (x) { e = x; } same(what, `RangeError ${why}`, e ? `${e.name} ${e.message}` : 'nothing thrown'); };
throws('a bad key throws', () => mf.format('select 1', { style: { 'keyword-cas': 'upper' } }), 'bombus: style "keyword-cas" = "upper": no such option');
throws('a bad value throws', () => mf.check('select 1', { style: { 'indent.width': 9 } }), 'bombus: style "indent.width" = "9": a whole number in its range');
throws('a boolean is no value of an option yet', () => mf.format('select 1', { style: { comma: true } }), 'bombus: style "comma" = "true": not one of its values');
throws('a NUL hides nothing', () => mf.format('select 1', { style: { comma: 'leading\0x' } }), 'bombus: style "comma" = "leading\\u0000x": a NUL character');
same('an unset key is the default', 'select 1\n', mf.format('SELECT 1\n', { style: { comma: undefined } }).text);

// the options, against the command's list
const parse = text => { try { return JSON.parse(text); } catch (e) { return `not JSON: ${e.message}`; } };
const run = (args, input = '') => spawnSync(exe, args, { input: Buffer.from(input, 'utf8'), maxBuffer: 1 << 28 });
const options = mf.options(), byKey = new Map(options.map(o => [o.key, o]));
{
	const list = parse(run(['--list-options', '--json']).stdout.toString('utf8'));
	const flat = o => JSON.stringify([o.key, o.doc, o.kind, o.values ?? null, o.min ?? null, o.max ?? null, String(o.default), !!o.layout, !!o.advanced]);
	same('options()', Array.isArray(list) ? list.map(flat).join('\n') : String(list), options.map(flat).join('\n'));
}

// every value of every option, and a few whole styles, against --set
const text = `CREATE PROCEDURE dbo.p
  @id INT, @n INT = 0
AS
BEGIN

  DECLARE @a INT = 1, @b VARCHAR(10);
  SELECT t.id, COUNT(*) AS n, CASE
      WHEN t.x = 1 THEN 'a' ELSE 'b' END AS c
  FROM t INNER JOIN u ON u.id = t.id
      AND u.x = 1
  WHERE t.a = 1
    OR t.b = 2
  GROUP BY t.id, t.x
  ORDER BY t.id, n;


  UPDATE t SET a = 1, B = 2 WHERE id = @id;
END
`;
const set = style => Object.entries(style).flatMap(([k, v]) => ['--set', `${k}=${v}`]);
function styled(name, style, input = text) {
	const s = JSON.stringify(style), of = args => cli(['--no-config', ...set(style), ...args, '--name', '-'], input);
	const w = mf.format(input, { style, lint: true });
	same(`${name} ${s}: format`, of(['-q']).out, w.text);
	same(`${name} ${s}: findings`, of(['--lint']).err, lines(w.findings));
	same(`${name} ${s}: check`, of(['--check']).err, lines(mf.check(input, { style })));
	// the severities
	const json = of(['--check', '--lint', '--json']).err.split('\n').filter(Boolean).map(l => { const f = JSON.parse(l); return `${f.line}:${f.column} ${f.rule} ${f.severity} ${f.lint}`; });
	same(`${name} ${s}: severities`, json.join('\n'), mf.check(input, { style, lint: true }).map(f => `${f.line}:${f.column} ${f.rule} ${f.severity} ${f.lint}`).join('\n'));
}
for (const o of options) for (const v of o.values ?? [o.min, Math.min(o.max, o.min + 1), o.max]) styled('option', { [o.key]: v });
const whole = [
	{ 'indent.style': 'tab', 'keyword-case': 'upper', 'lists.select': 'vertical', 'align.conditions': 'indent', 'end-of-line': 'crlf' },
	{ 'indent.width': 2, 'keyword-case': 'upper', 'function-case': 'upper', 'type-case': 'upper', comma: 'leading', 'joins.on': 'join-line', 'align.conditions': 'under' },
	{ 'lint.or': 'error', 'lint.caps': 'off', 'lint.space': 'warning', 'lint.long-limit': 40, 'tsql.target-version': 2016 },
];
for (const style of whole) styled('style', style);

// a style from examples: the one they were written in, and what the command derives
for (const style of whole.slice(0, 2)) {
	const example = mf.format(text, { style }).text, r = mf.infer([example, example]);
	same(`infer ${JSON.stringify(style)}: explains its examples`, example, mf.format(example, { style: r.style }).text);
	same('infer: nothing left', '0', String(r.findings));
	const j = parse(run(['--no-config', '--infer', '--json', '-'], example).stdout.toString('utf8')), one = mf.infer(example);
	const mine = Object.entries(one.shown).map(([k, e]) => `${k} ${one.style[k] ?? byKey.get(k).default} ${e.how} ${e.places} ${e.against}`);
	const theirs = Object.entries(j.options ?? {}).map(([k, e]) => `${k} ${e.value} ${e.how} ${e.places} ${e.against}`);
	same('infer: as the command', theirs.join('\n'), mine.filter(l => (j.options ?? {})[l.split(' ')[0]]).join('\n'));
	same('infer: the counts', `${j.findings} ${j.presetFindings} ${j.skipped} ${j.tokens}`, `${one.findings} ${one.presetFindings} ${one.skipped} ${one.tokens}`);
}
same('infer: no examples', '{} 0', (r => `${JSON.stringify(r.style)} ${r.tokens}`)(mf.infer([])));
same('infer: non-ASCII examples keep their bounds', '0 2', (r => `${r.skipped} ${r.tokens / mf.infer("select 'é😀'\n").tokens}`)(mf.infer(["select 'é😀'\n", "select 'é😀'\n"])));

// a text that grows the wasm memory past its cap (a shape the library knows to
// be slow), and one too deep for the stack: each fails or finishes, and the
// next call works on a fresh instance (the synthetic texts are in build/syn)
for (const name of ['ctes4000.sql', 'where_and16000.sql']) {
	const file = join(root, 'build', 'syn', name);
	if (!existsSync(file)) continue;
	try { mf.format(readFileSync(file, 'utf8')); } catch { /* the stack: reported, not fatal */ }
	same(`works after ${name}`, 'select 1\n', mf.format('SELECT 1\n').text);
}

console.log(`web: ${cases} comparisons with the command, ${failed} failed`);
process.exit(failed ? 1 : 0);
