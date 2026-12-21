// Bombus for VS Code: Format Document and Format Selection for SQL in the
// Bombus code style, and bombus's findings as problems, by running the
// bombus command: the one bundled in bin/ for this platform, or bombus.path.
// The style comes from the bombus.toml bombus itself finds for the file; the
// settings go under it (--default).
// No dependencies, no build step.
const vscode = require('vscode');
const { spawn } = require('child_process');
const fs = require('fs');
const path = require('path');

// the bundled bombus for this platform, or undefined; Windows on Arm runs
// the x64 one (it emulates x64, so the package carries no arm64 build)
let bundledFile;   // found once: the files do not change while the extension runs
function bundled() {
	if (bundledFile !== undefined) return bundledFile || undefined;
	bundledFile = bundledOnce() || '';
	return bundledFile || undefined;
}
function bundledOnce() {
	const exe = process.platform === 'win32' ? 'bombus.exe' : 'bombus';
	const names = [`${process.platform}-${process.arch}`, ...(process.platform === 'win32' ? ['win32-x64'] : [])];
	const file = names.map(name => path.join(__dirname, 'bin', name, exe)).find(f => fs.existsSync(f));
	if (!file) return undefined;
	if (process.platform !== 'win32') { try { fs.chmodSync(file, 0o755); } catch { /* read-only install: run it as it is */ } }
	return file;
}

// a bare program name is looked up here, in the absolute directories of PATH alone: Windows looks in the working
// directory first, a relative or empty PATH entry (`.:`) means it elsewhere, and that is a workspace folder here
function onPath(name) {
	if (path.isAbsolute(name)) return name;
	for (const dir of (process.env.PATH || '').split(path.delimiter).filter(d => path.isAbsolute(d)))
		for (const ext of process.platform === 'win32' ? ['', '.exe', '.com'] : ['']) { const f = path.join(dir, name + ext); if (fs.statSync(f, { throwIfNoEntry: false })?.isFile()) return f; }
	throw new Error(`${name} is not on PATH`);
}

// bombus.path when set, else the bundled one, else bombus on PATH
// a path with a directory in it must be absolute: a relative one would resolve against whatever the
// host's working directory is
function command(cfg) {
	const own = cfg.get('path');
	if (own && /[\\/]/.test(own) && !path.isAbsolute(own)) throw new Error('bombus.path must be an absolute path or a command name');
	return onPath(own || bundled() || 'bombus');
}

// ---- dialect per file ----

const DIALECTS = { tsql: 'T-SQL', db2: 'Db2 for i', pg: 'PostgreSQL' };
let state;   // context.workspaceState: per-file dialect overrides
let item;    // status bar item

function overrides() { return state.get('dialects') || {}; }
// the dialect picked for this file, else the bombus.dialect setting
function dialectOf(doc) {
	return overrides()[doc.uri.toString()] || vscode.workspace.getConfiguration('bombus', doc.uri).get('dialect') || 'tsql';
}

// template mode of this file: the picked one, else the bombus.template setting
function templateOf(doc) {
	const own = (state.get('templates') || {})[doc.uri.toString()];
	return own !== undefined ? own : !!vscode.workspace.getConfiguration('bombus', doc.uri).get('template');
}

async function toggleTemplate() {
	const ed = vscode.window.activeTextEditor;
	if (!ed) return;
	const doc = ed.document, all = { ...(state.get('templates') || {}) };
	all[doc.uri.toString()] = !templateOf(doc);
	await state.update('templates', all);
	vscode.window.setStatusBarMessage(`Bombus: template mode ${all[doc.uri.toString()] ? 'on' : 'off'} for this file`, 4000);
	showDialect();
	check(doc);
}

function showDialect() {
	const ed = vscode.window.activeTextEditor;
	if (!ed || !handles(ed.document)) { item.hide(); return; }
	const own = !!overrides()[ed.document.uri.toString()];
	item.text = `$(database) ${DIALECTS[dialectOf(ed.document)]}${templateOf(ed.document) ? ' (template)' : ''}`;
	item.tooltip = `Bombus SQL dialect${own ? ' (set for this file)' : ' (from settings; a bombus.toml can set another)'}: click to change`;
	item.show();
}

async function pickDialect() {
	const ed = vscode.window.activeTextEditor;
	if (!ed) return;
	const doc = ed.document, key = doc.uri.toString(), current = dialectOf(doc);
	const items = Object.entries(DIALECTS).map(([id, label]) => ({ id, label, description: id === current ? 'current' : '' }));
	items.push({ id: '', label: 'Use the bombus.dialect setting', description: vscode.workspace.getConfiguration('bombus', doc.uri).get('dialect') });
	const pick = await vscode.window.showQuickPick(items, { placeHolder: 'SQL dialect of this file' });
	if (!pick) return;
	const all = { ...overrides() };
	if (pick.id) all[key] = pick.id; else delete all[key];
	await state.update('dialects', all);
	showDialect();
	check(doc);
}

// ---- the configuration of a file ----

const SETTINGS = require('./package.json').contributes.configuration.properties;
// value is one the setting's schema (an enum or an integer in a range) takes
function valid(schema, value) {
	return schema.enum ? schema.enum.includes(value) : Number.isInteger(value) && value >= schema.minimum && value <= schema.maximum;
}

// the style settings the user changed as KEY=VALUE of bombus.toml; what no option takes is left out and named in bad
function styleSettings(cfg, bad) {
	const out = [];
	const add = (setting, known, prefix) => {
		for (const [key, value] of Object.entries(cfg.get(setting) || {})) {
			if (Object.prototype.hasOwnProperty.call(known, key) && valid(known[key], value)) out.push(`${prefix}${key}=${value}`);
			else bad.push(`bombus.${setting}: ${key}`);
		}
	};
	add('style', SETTINGS['bombus.style'].properties, '');
	add('rules', SETTINGS['bombus.rules'].properties, 'lint.');
	const limit = cfg.get('maxLineLength'), version = cfg.get('tsql.targetVersion');
	if (limit !== undefined && limit !== null) { if (valid(SETTINGS['bombus.maxLineLength'], limit)) out.push(`lint.long-limit=${limit}`); else bad.push('bombus.maxLineLength'); }
	if (version && version !== 'auto') { if (valid(SETTINGS['bombus.tsql.targetVersion'], version)) out.push(`tsql.target-version=${version}`); else bad.push('bombus.tsql.targetVersion'); }
	return out;
}

// where f is once links are followed; of what is not there yet: from the nearest folder that is, or where a broken link points
function real(f, depth = 0) {
	f = path.resolve(f);
	try { return fs.realpathSync(f); } catch { /* not there, or a broken link */ }
	const up = path.dirname(f);
	if (up === f || depth > 40) return f;
	let to;
	try { to = fs.readlinkSync(f); } catch { /* no link */ }
	return to === undefined ? path.join(real(up, depth + 1), path.basename(f)) : real(path.resolve(real(up, depth + 1), to), depth + 1);
}
function inside(file, folder) {
	const rel = path.relative(real(folder), real(file));
	return !!rel && rel !== '..' && !rel.startsWith('..' + path.sep) && !path.isAbsolute(rel);
}

// the folder on disk the document belongs to; an untitled one: the first of the workspace
function folderOf(doc) {
	const all = (vscode.workspace.workspaceFolders || []).filter(f => f.uri.scheme === 'file');
	const own = doc && doc.uri.scheme === 'file' && vscode.workspace.getWorkspaceFolder(doc.uri);
	if (own) return own.uri.scheme === 'file' ? own.uri.fsPath : undefined;
	return (!doc || doc.uri.scheme !== 'file') && all.length ? all[0].uri.fsPath : undefined;
}

// the dialect and template mode: picked for this file: over bombus.toml; from the settings: under it
function modeArgs(doc) {
	const cfg = vscode.workspace.getConfiguration('bombus', doc.uri), key = doc.uri.toString();
	const dialect = overrides()[key], template = (state.get('templates') || {})[key], args = [];
	if (dialect in DIALECTS) args.push('--dialect', dialect);
	else if (cfg.get('dialect') in DIALECTS && cfg.get('dialect') !== 'tsql') args.push('--default', `dialect=${cfg.get('dialect')}`);
	if (template !== undefined) args.push(...(template ? ['-t'] : ['--set', 'template=false']));
	else if (cfg.get('template')) args.push('--default', 'template=true');
	return args;
}

// what bombus is told about the document: { args, cwd }
function configArgs(doc) {
	const cfg = vscode.workspace.getConfiguration('bombus', doc.uri), folder = folderOf(doc), file = doc.uri.scheme === 'file' ? doc.uri.fsPath : undefined;
	const args = modeArgs(doc), bad = [];
	for (const s of styleSettings(cfg, bad)) args.push('--default', s);
	// an untitled document outside any folder has no place to search from
	if (cfg.get('config.enable') === false || (!folder && !file)) args.push('--no-config');
	else {
		const own = cfg.get('config.path');
		if (own) {
			const f = folder && path.resolve(folder, own);
			if (f && inside(f, folder)) args.push('--config', f); else bad.push('bombus.config.path (not in the workspace folder)');
		}
		if (folder) args.push('--config-root', folder);
	}
	if (file) args.push('--stdin-filepath', file);
	if (cfg.get('config.useEditorConfig') && (folder || file)) args.push('--editorconfig');
	if (bad.length) configProblem(`these settings are ignored: ${bad.join(', ')}`);
	return { args, cwd: file ? undefined : folder };
}

// an error in the configuration is said once, until the configuration changes
let saidProblems = new Set();
function configProblem(message) {
	if (saidProblems.has(message)) return;
	saidProblems.add(message);
	const at = /^(.+?):(\d+):(\d+): config: /.exec(message);
	const said = at && path.isAbsolute(at[1]) ? vscode.window.showErrorMessage(`Bombus: ${message}`, 'Open the file') : vscode.window.showErrorMessage(`Bombus: ${message}`);
	if (at) Promise.resolve(said).then(async pick => {
		if (!pick) return;
		const p = new vscode.Position(+at[2] - 1, Math.max(0, +at[3] - 1));
		await vscode.window.showTextDocument(await vscode.workspace.openTextDocument(vscode.Uri.file(at[1])), { selection: new vscode.Range(p, p) });
	}).catch(() => {});
}
// the line of bombus's messages that says the configuration is wrong (exit 2), or undefined
function configError(r) { return r.code === 2 && !r.skipped ? r.err.split(/\r?\n/).find(s => /(^|[ :])config: /.test(s)) : undefined; }

let recheck;
function configChanged() {
	saidProblems = new Set();
	clearTimeout(recheck);
	recheck = setTimeout(() => vscode.workspace.textDocuments.forEach(check), 100);
}

// runs bombus with args (an array: no shell sees them) and text on stdin; resolves { code, out, err }
const TIMEOUT_MS = 30000, INFER_TIMEOUT_MS = 300000;
const running = new Map();   // per document: the check in flight, which a newer check replaces
function start(cfg, args, text, { key, cwd, timeout = TIMEOUT_MS, token } = {}) {
	return new Promise((resolve, reject) => {
		let p;
		try { p = spawn(command(cfg), args, { windowsHide: true, cwd }); } catch (e) { reject(e); return; }
		if (key) { const old = running.get(key); if (old) old.kill(); running.set(key, p); }
		const timer = setTimeout(() => p.kill(), timeout);
		if (token) token.onCancellationRequested(() => p.kill());
		const out = [], err = [];
		p.stdout.on('data', d => out.push(d));
		p.stderr.on('data', d => err.push(d));
		p.on('error', e => { clearTimeout(timer); reject(e); });
		p.on('close', code => { clearTimeout(timer); if (key && running.get(key) === p) running.delete(key); resolve({ code, out: Buffer.concat(out).toString('utf8'), err: Buffer.concat(err).toString('utf8') }); });
		p.stdin.on('error', () => {});   // bombus exited early: its status says why
		p.stdin.end(Buffer.from(text, 'utf8'));
	});
}
// runs bombus on the document's text
async function run(doc, args, text, key) {
	const cfg = vscode.workspace.getConfiguration('bombus', doc.uri), max = cfg.get('maxFileSize');
	if (max > 0 && Buffer.byteLength(text, 'utf8') > max) return { code: 2, out: '', err: `larger than bombus.maxFileSize (${max} bytes)`, skipped: true };
	const c = configArgs(doc);
	return start(cfg, [...c.args, ...args, '-'], text, { key, cwd: c.cwd });
}

// one replace of the part of the document that differs from text, so the
// cursor and the rest of the document stay put. VS Code writes every line end
// of a document alike: another one (end-of-line) is an edit of its own
function minimalEdit(doc, text, whole) {
	const old = doc.getText(), edits = [];
	const crlf = doc.eol === vscode.EndOfLine.CRLF, wants = text.includes('\n') ? text.includes('\r\n') : crlf;
	if (wants !== crlf && whole) edits.push(vscode.TextEdit.setEndOfLine(wants ? vscode.EndOfLine.CRLF : vscode.EndOfLine.LF));
	if (wants !== crlf) text = crlf ? text.replace(/\r?\n/g, '\r\n') : text.replace(/\r\n/g, '\n');
	if (old === text) return edits;
	let a = 0, z = 0;
	while (a < old.length && a < text.length && old[a] === text[a]) a++;
	while (z < old.length - a && z < text.length - a && old[old.length - 1 - z] === text[text.length - 1 - z]) z++;
	const range = new vscode.Range(doc.positionAt(a), doc.positionAt(old.length - z));
	return [...edits, vscode.TextEdit.replace(range, text.slice(a, text.length - z))];
}

async function format(doc, range) {
	const text = doc.getText(), args = ['-q'];
	if (range) {
		const a = Buffer.byteLength(text.slice(0, doc.offsetAt(range.start)), 'utf8');
		const z = Buffer.byteLength(text.slice(0, doc.offsetAt(range.end)), 'utf8');
		args.push('--range', `${a}:${z}`);
	}
	let r;
	try { r = await run(doc, args, text); }
	catch (e) { vscode.window.showErrorMessage(`Bombus: cannot run bombus (${e.message}); set bombus.path`); return []; }
	// only 0 (formatted) and 1 (formatted, a statement kept) carry a result; a signal (null), 2, 3 or an
	// empty result for a non-empty text must never replace the document
	if (r.skipped) { vscode.window.setStatusBarMessage(`Bombus: ${r.err}; not formatted`, 5000); return []; }
	const wrong = configError(r);
	if (wrong) { configProblem(wrong); vscode.window.setStatusBarMessage('Bombus: not formatted: the configuration has an error', 5000); return []; }
	if (r.code !== 0 && r.code !== 1) {
		vscode.window.showErrorMessage(`Bombus: ${r.err.trim() || `bombus stopped (${r.code === null ? 'killed by a signal' : 'exit ' + r.code})`}`);
		return [];
	}
	if (text.length && !r.out.length) { vscode.window.showErrorMessage('Bombus: bombus returned no text; the document is unchanged'); return []; }
	if (doc.getText() !== text) return [];   // changed while bombus ran
	if (r.code === 1) vscode.window.setStatusBarMessage('Bombus: a statement was kept as written (see Problems)', 5000);
	return minimalEdit(doc, r.out, !range);
}

// ---- findings ----

// a finding of --json without a severity is information
function severity(name) {
	const S = vscode.DiagnosticSeverity;
	return name === 'error' ? S.Error : name === 'warning' ? S.Warning : S.Information;
}
// worded as bombus prints it
function wording(f) {
	const m = f.rule === 'indent' && f.want >= 0 ? `indented ${f.have}, should be ${f.want}: ${f.message}` : f.rule === 'long' && f.have >= 0 ? `${f.message} (${f.have})` : f.message;
	return f.fix ? `${m}; fix: ${f.fix}` : m;
}

// bombus's column counts code points; VS Code's counts UTF-16 units
function character(line, col) {
	let i = 0;
	for (let k = 1; k < col && i < line.length; k++) i += line.codePointAt(i) > 0xffff ? 2 : 1;
	return i;
}

const diagnostics = vscode.languages.createDiagnosticCollection('bombus');
const timers = new Map();

// a failure to run bombus is said once, not at every keystroke
let reported = false;
function reportOnce(e) {
	if (reported) return;
	reported = true;
	vscode.window.showErrorMessage(`Bombus: cannot run bombus (${e.message}); set bombus.path`);
}

// the documents Bombus handles: bombus.languages (Oracle SQL Developer
// claims .sql files as oracle-sql, so the default has it too)
function languages() { return vscode.workspace.getConfiguration('bombus').get('languages') || ['sql']; }
// files and untitled documents: not the git: or output: views of them
function handles(doc) { return languages().includes(doc.languageId) && (!doc.uri.scheme || doc.uri.scheme === 'file' || doc.uri.scheme === 'untitled'); }

async function check(doc) {
	const cfg = vscode.workspace.getConfiguration('bombus', doc.uri);
	if (!handles(doc) || !cfg.get('diagnostics')) { diagnostics.delete(doc.uri); return; }
	const version = doc.version;
	let r;
	try { r = await run(doc, ['--check', '--json', ...(cfg.get('lint') ? ['--lint'] : []), '--name', '-'], doc.getText(), doc.uri.toString()); }
	catch (e) { reportOnce(e); return; }
	if (doc.isClosed || doc.version !== version || r.code === null) return;
	const wrong = configError(r);
	if (wrong) configProblem(wrong);
	if (wrong || r.skipped) { diagnostics.delete(doc.uri); return; }
	const list = [];
	for (const s of r.err.split(/\r?\n/)) {
		if (!s.startsWith('{')) continue;
		let f;
		try { f = JSON.parse(s); } catch { continue; }
		if (!(f.line >= 1 && f.line <= doc.lineCount)) continue;
		const line = doc.lineAt(f.line - 1);
		const at = new vscode.Position(line.lineNumber, character(line.text, f.column));
		const range = doc.getWordRangeAtPosition(at) || new vscode.Range(at, at.translate(0, 1));
		const d = new vscode.Diagnostic(range, wording(f), severity(f.severity));
		d.source = 'bombus', d.code = f.rule;
		list.push(d);
	}
	diagnostics.set(doc.uri, list);
}

function later(doc) {
	const key = doc.uri.toString();
	clearTimeout(timers.get(key));
	timers.set(key, setTimeout(() => { timers.delete(key); if (!doc.isClosed) check(doc); }, 400));
}
function forget(doc) {
	const key = doc.uri.toString();
	clearTimeout(timers.get(key));
	timers.delete(key);
	const p = running.get(key);
	if (p) p.kill();
	running.delete(key);
	diagnostics.delete(doc.uri);
}

// ---- commands: a style from examples, the configuration in effect ----

const SAVE = 'Save as bombus.toml in the workspace';
const plural = (n, one) => `${n} ${one}${n === 1 ? '' : 's'}`;

async function openText(content) {
	const toml = (await vscode.languages.getLanguages()).includes('toml');
	const doc = await vscode.workspace.openTextDocument({ language: toml ? 'toml' : 'plaintext', content });
	await vscode.window.showTextDocument(doc);
	return doc;
}

// never over a file that is there without asking; the text as it is by then, tweaks included
async function save(doc, folder) {
	const file = path.join(folder, 'bombus.toml');
	let flag = 'wx';
	if (fs.existsSync(file)) {
		if (!inside(file, folder)) { vscode.window.showErrorMessage(`Bombus: ${file} is a link that leaves the folder; not replaced`); return; }
		if (await vscode.window.showWarningMessage(`${file} exists. Replace it?`, { modal: true }, 'Replace') !== 'Replace') return;
		flag = 'w';
	}
	try { await fs.promises.writeFile(file, doc.getText(), { flag }); }
	catch (e) { vscode.window.showErrorMessage(`Bombus: cannot write ${file} (${e.message})`); return; }
	configChanged();
	await vscode.window.showTextDocument(await vscode.workspace.openTextDocument(vscode.Uri.file(file)));
}

// runs --infer on text (or on files, relative to cwd) and shows what it finds; folder: where to offer to save it
async function derive(cfg, mode, { text = '', files, cwd, folder, note = '' }) {
	const args = [...mode, '--infer', '-q'], names = files || ['-'];
	let toml, json;
	try {
		await vscode.window.withProgress({ location: vscode.ProgressLocation.Notification, title: 'Bombus: deriving the style', cancellable: true }, async (_p, token) => {
			const o = { cwd, timeout: INFER_TIMEOUT_MS, token };
			toml = await start(cfg, [...args, ...names], text, o);
			if (toml.code === 0) json = await start(cfg, [...args, '--json', ...names], text, o);
		});
	} catch (e) { vscode.window.showErrorMessage(`Bombus: cannot run bombus (${e.message}); set bombus.path`); return; }
	if (toml.code === null || (json && json.code === null)) return;   // canceled
	let stats;
	try { stats = JSON.parse(json.out); } catch { /* below */ }
	if (!stats) { const why = (json || toml).err.trim(); vscode.window.showErrorMessage(`Bombus: no style derived${why ? `: ${why}` : ''}`); return; }
	const doc = await openText(toml.out);
	const all = stats.presetFindings, left = stats.findings;
	const said = !stats.tokens ? 'there is no SQL to derive a style from'
		: !all ? 'the examples are in the Bombus style already'
		: `the style explains ${Math.max(0, all - left)} of the ${plural(all, 'place')} where the examples differ from the Bombus style`;
	const skipped = stats.skipped ? `; ${plural(stats.skipped, 'statement')} that ${stats.skipped === 1 ? 'does' : 'do'} not parse ${stats.skipped === 1 ? 'was' : 'were'} left out` : '';
	const message = `Bombus: ${said}${skipped}${note}.`;
	const pick = await (folder ? vscode.window.showInformationMessage(message, SAVE) : vscode.window.showInformationMessage(message));
	if (pick === SAVE) await save(doc, folder);
}

async function deriveFromFile() {
	const ed = vscode.window.activeTextEditor;
	if (!ed) return;
	const doc = ed.document, text = ed.selection && !ed.selection.isEmpty ? doc.getText(ed.selection) : doc.getText();
	await derive(vscode.workspace.getConfiguration('bombus', doc.uri), await modeFor(doc), { text, folder: folderOf(doc) });
}

// the dialect and template mode bombus itself would take for the document, so that a style is not derived in the wrong one
async function modeFor(doc) {
	const c = configArgs(doc);
	try {
		const r = await start(vscode.workspace.getConfiguration('bombus', doc.uri), [...c.args, '--print-config', '--json'], '', { cwd: c.cwd });
		const o = JSON.parse(r.out);
		if (o.dialect in DIALECTS) return ['--no-config', '--dialect', o.dialect, ...(o.template ? ['-t'] : [])];
	} catch { /* a wrong configuration: the editor's own */ }
	return ['--no-config', '--dialect', dialectOf(doc), ...(templateOf(doc) ? ['-t'] : [])];
}

// the .sql files under dir, relative to it: at most 200 and 5 MB, and no longer a command line than Windows takes
const MAX_FILES = 200, MAX_BYTES = 5e6, MAX_LINE = 24000;
function sqlFiles(dir) {
	const files = [];
	let bytes = 0, length = 0, more = false;
	const walk = rel => {
		let entries;
		try { entries = fs.readdirSync(path.join(dir, rel), { withFileTypes: true }); } catch { return; }
		entries.sort((a, b) => a.name < b.name ? -1 : 1);
		for (const e of entries) {
			const name = path.join(rel, e.name);
			if (e.isDirectory()) { if (!e.name.startsWith('.') && e.name !== 'node_modules') walk(name); }
			else if (e.isFile() && /\.sql$/i.test(e.name)) {
				let size;
				try { size = fs.statSync(path.join(dir, name)).size; } catch { continue; }
				if (files.length >= MAX_FILES || bytes + size > MAX_BYTES || length + name.length + 5 > MAX_LINE) { more = true; continue; }
				bytes += size, length += name.length + 5;
				files.push(`.${path.sep}${name}`);   // ./: a name that starts with - is no option
			}
			if (files.length >= MAX_FILES && more) return;
		}
	};
	walk('');
	return { files, more };
}

async function deriveFromFolder() {
	const picked = await vscode.window.showOpenDialog({ canSelectFolders: true, canSelectFiles: false, canSelectMany: false, openLabel: 'Derive style', title: 'A folder of well formatted SQL' });
	if (!picked || !picked.length) return;
	const uri = picked[0], dir = uri.fsPath, { files, more } = sqlFiles(dir);
	if (!files.length) { vscode.window.showInformationMessage(`Bombus: no .sql files in ${dir}`); return; }
	// a document of that folder, for its settings and its bombus.toml's dialect
	const doc = { uri: vscode.Uri.file(path.join(dir, files[0])) }, own = vscode.workspace.getWorkspaceFolder(uri);
	await derive(vscode.workspace.getConfiguration('bombus', uri), await modeFor(doc),
		{ files, cwd: dir, folder: own && own.uri.scheme === 'file' ? own.uri.fsPath : folderOf(), note: more ? ` (from ${plural(files.length, 'file')}; the rest was left out)` : ` (from ${plural(files.length, 'file')})` });
}

// ---- the style page (editors/web/playground.html, built into one file) in a panel ----

let panel;
function stylePage() {
	const file = [path.join(__dirname, 'playground.html'), path.join(__dirname, '../../build/playground.html')].find(f => fs.existsSync(f));
	if (!file) throw new Error('playground.html is not in this package');
	const nonce = require('crypto').randomBytes(16).toString('hex');
	// the page's own scripts and its wasm, a worker made of them, and nothing from anywhere else
	const csp = `default-src 'none'; style-src 'unsafe-inline'; script-src 'nonce-${nonce}' 'wasm-unsafe-eval'; worker-src blob:`;
	return fs.readFileSync(file, 'utf8').replace('<head>', () => `<head>\n<meta http-equiv="Content-Security-Policy" content="${csp}">`).replace(/<script(?=[ >])/g, `<script nonce="${nonce}"`);
}
// the open file as the example and the workspace's bombus.toml, when there are any; the page writes the file, on asking
// ---- the style page: bombus.toml, and the examples that are its tests, in .bombus/examples ----

const EXAMPLES = path.join('.bombus', 'examples'), EXAMPLE = /^[\w-][\w .-]{0,95}\.sql$/i, HEAD = '# the code style of this folder, for bombus';
const lf = s => s.replace(/\r\n/g, '\n');

// what is on disk, links out of the folder left out: { name, toml, examples: Map }
function styleOnDisk(folder) {
	const out = { name: ['bombus.toml', '.bombus.toml'].find(f => fs.existsSync(path.join(folder, f))) || 'bombus.toml', toml: '', examples: new Map() };
	const file = path.join(folder, out.name), dir = path.join(folder, EXAMPLES);
	try { if (inside(file, folder) && fs.statSync(file).size <= 65536) out.toml = fs.readFileSync(file, 'utf8'); } catch { /* there is none */ }
	let names = [];
	try { if (inside(dir, folder)) names = fs.readdirSync(dir).filter(f => EXAMPLE.test(f)).sort().slice(0, MAX_FILES); } catch { /* there are none */ }
	for (const f of names) try {
		const st = fs.lstatSync(path.join(dir, f));
		if (st.isFile() && st.size <= 1e6) out.examples.set(f, lf(fs.readFileSync(path.join(dir, f), 'utf8')));
	} catch { /* gone, or not readable */ }
	return out;
}
const sameOnDisk = (a, b) => a.name === b.name && a.toml === b.toml && a.examples.size === b.examples.size && [...a.examples].every(([f, t]) => b.examples.get(f) === t);

// writes what the page has.  seen: what the page knows of the disk; returns what is there afterwards, 'load' to show the page what is there, or nothing
async function saveStyle(folder, seen, m) {
	const examples = new Map(m.examples.map(e => [e.name, lf(e.text)])), now = styleOnDisk(folder);
	const file = path.join(folder, now.name), dir = path.join(folder, EXAMPLES);
	const no = why => { vscode.window.showErrorMessage(`Bombus: ${why}`); };
	if (fs.lstatSync(file, { throwIfNoEntry: false }) && !inside(file, folder)) return no(`${file} is a link that leaves the folder; not replaced`);
	if (!inside(dir, folder)) return no(`${dir} is a link that leaves the folder; not used`);
	const dropped = [...now.examples.keys()].filter(f => !examples.has(f) && seen.examples.has(f));
	if (!sameOnDisk(now, seen)) {
		const pick = await vscode.window.showWarningMessage(`${now.name} or its examples changed since this page read them. Replace them with what the page has?`, { modal: true }, 'Replace', 'Show what is there');
		if (pick === 'Show what is there') return 'load';
		if (pick !== 'Replace') return;
	} else if (now.toml && !now.toml.startsWith(HEAD) && await vscode.window.showWarningMessage(`${file} was not written by this page: its comments and its order are not kept. Replace it?`, { modal: true }, 'Replace') !== 'Replace') return;
	try {
		if (examples.size) await fs.promises.mkdir(dir, { recursive: true });
		for (const [f, text] of examples) {
			if (now.examples.get(f) === text) continue;
			const to = path.join(dir, f), st = fs.lstatSync(to, { throwIfNoEntry: false });
			if (st && !st.isFile()) return no(`${to} is not a plain file; not replaced`);
			await fs.promises.writeFile(to, text);
		}
		await fs.promises.writeFile(file, m.toml);
		for (const f of dropped) await fs.promises.unlink(path.join(dir, f));
	} catch (e) { return no(`cannot write the style (${e.message})`); }
	configChanged();
	return styleOnDisk(folder);
}

async function configureStyle() {
	const ed = vscode.window.activeTextEditor, doc = ed && handles(ed.document) ? ed.document : undefined;
	const folder = folderOf(doc), key = `style:${folder}`;
	let html;
	try { html = stylePage(); } catch (e) { vscode.window.showErrorMessage(`Bombus: ${e.message}`); return; }
	const open = { type: 'open', text: '', toml: '', examples: [], history: '', dialect: 'tsql', template: false };
	if (doc) {
		const mode = await modeFor(doc), text = doc.getText();
		open.dialect = mode[mode.indexOf('--dialect') + 1], open.template = mode.includes('-t');
		if (text.trim() && text.length <= 1e6) open.text = text;
	}
	let seen;
	const load = () => {
		if (!folder) return open;
		seen = styleOnDisk(folder);
		return { ...open, toml: seen.toml, examples: [...seen.examples].map(([name, text]) => ({ name, text })), history: state.get(key) || '' };
	};
	if (panel) panel.dispose();
	const own = panel = vscode.window.createWebviewPanel('bombus.style', 'Bombus style', vscode.ViewColumn.Active, { enableScripts: true, retainContextWhenHidden: true, localResourceRoots: [] });
	own.onDidDispose(() => { if (panel === own) panel = undefined; });
	own.webview.onDidReceiveMessage(async m => {
		if (!m) return;
		if (m.type === 'ready') own.webview.postMessage(load());
		else if (m.type === 'history' && typeof m.json === 'string' && m.json.length <= 1e6) { if (folder) await state.update(key, m.json); }
		else if (m.type === 'save' && typeof m.toml === 'string' && m.toml.length <= 65536) {
			if (!folder) { await openText(m.toml); return; }
			if (!Array.isArray(m.examples) || m.examples.length > MAX_FILES || !m.examples.every(e => e && EXAMPLE.test(e.name) && typeof e.text === 'string' && e.text.length <= 1e6)) { vscode.window.showErrorMessage(`Bombus: these examples cannot be saved (at most ${MAX_FILES}, named *.sql, 1 MB each)`); return; }
			const r = await saveStyle(folder, seen, m);
			if (r === 'load') own.webview.postMessage({ ...load(), text: '' });
			else if (r) {
				seen = r;
				own.webview.postMessage({ type: 'saved', version: m.version });
				if (await vscode.window.showInformationMessage(`Bombus: saved ${r.name}${r.examples.size ? ` and ${plural(r.examples.size, 'example')}` : ''}.`, `Open ${r.name}`) === `Open ${r.name}`) await vscode.window.showTextDocument(await vscode.workspace.openTextDocument(vscode.Uri.file(path.join(folder, r.name))));
			}
		}
	});
	own.webview.html = html;
}

async function showConfig() {
	const ed = vscode.window.activeTextEditor;
	if (!ed) return;
	const doc = ed.document, c = configArgs(doc);
	let r;
	try { r = await start(vscode.workspace.getConfiguration('bombus', doc.uri), [...c.args, '--print-config'], '', { cwd: c.cwd }); }
	catch (e) { vscode.window.showErrorMessage(`Bombus: cannot run bombus (${e.message}); set bombus.path`); return; }
	if (r.code !== 0) { vscode.window.showErrorMessage(`Bombus: ${r.err.trim() || 'bombus stopped'}`); return; }
	await openText(r.out);
}

function deactivate() { clearTimeout(recheck); for (const t of timers.values()) clearTimeout(t); timers.clear(); for (const p of running.values()) p.kill(); running.clear(); }

function activate(context) {
	state = context.workspaceState;
	item = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Right, 90);
	item.command = 'bombus.selectDialect';
	const watchers = ['**/{bombus,.bombus}.toml', '**/.editorconfig'].map(g => vscode.workspace.createFileSystemWatcher(g));
	for (const w of watchers) context.subscriptions.push(w, w.onDidChange(configChanged), w.onDidCreate(configChanged), w.onDidDelete(configChanged));
	const sql = languages().flatMap(language => ['file', 'untitled'].map(scheme => ({ language, scheme })));
	context.subscriptions.push(
		diagnostics, item,
		vscode.commands.registerCommand('bombus.selectDialect', pickDialect),
		vscode.commands.registerCommand('bombus.toggleTemplate', toggleTemplate),
		vscode.commands.registerCommand('bombus.deriveStyle', deriveFromFile),
		vscode.commands.registerCommand('bombus.deriveStyleFromFolder', deriveFromFolder),
		vscode.commands.registerCommand('bombus.showConfiguration', showConfig),
		vscode.commands.registerCommand('bombus.configureStyle', configureStyle),
		vscode.window.onDidChangeActiveTextEditor(showDialect),
		vscode.languages.registerDocumentFormattingEditProvider(sql, { provideDocumentFormattingEdits: doc => format(doc) }),
		vscode.languages.registerDocumentRangeFormattingEditProvider(sql, { provideDocumentRangeFormattingEdits: (doc, range) => format(doc, range) }),
		vscode.workspace.onDidOpenTextDocument(check),
		vscode.workspace.onDidSaveTextDocument(check),
		// a configuration of another name (extends, bombus.config.path), or one outside the workspace folders
		vscode.workspace.onDidSaveTextDocument(d => { if (/\.toml$/.test(d.uri.fsPath || '')) configChanged(); }),
		vscode.workspace.onDidChangeTextDocument(e => { if (handles(e.document)) later(e.document); }),
		vscode.workspace.onDidCloseTextDocument(forget),
		vscode.workspace.onDidChangeConfiguration(e => { if (e.affectsConfiguration('bombus')) { showDialect(); configChanged(); } }),
	);
	showDialect();
	vscode.workspace.textDocuments.forEach(check);
}

module.exports = { activate, deactivate };
