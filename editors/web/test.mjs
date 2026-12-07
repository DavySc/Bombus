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
