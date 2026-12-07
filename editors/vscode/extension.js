// Bombus for VS Code: Format Document and Format Selection for SQL in the
// Bombus code style, and bombus's findings as problems, by running the
// bombus command: the one bundled in bin/ for this platform, or bombus.path.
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

// bombus.path when set, else the bundled one, else bombus on PATH
// a path with a directory in it must be absolute: a relative one would resolve against whatever the
// host's working directory is
function command(cfg) {
	const own = cfg.get('path');
	if (own && /[\/]/.test(own) && !path.isAbsolute(own)) throw new Error('bombus.path must be an absolute path or a command name');
	return own || bundled() || 'bombus';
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
	item.tooltip = `Bombus SQL dialect${own ? ' (set for this file)' : ' (from settings)'}: click to change`;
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

// runs bombus on text; resolves { code, out, err }
const TIMEOUT_MS = 30000;
const running = new Map();   // per document: the check in flight, which a newer check replaces
function run(doc, args, text, key) {
	const cfg = vscode.workspace.getConfiguration('bombus', doc.uri);
	const dialect = cfg.get('dialect');
	const max = cfg.get('maxFileSize');
	if (max > 0 && Buffer.byteLength(text, 'utf8') > max) return Promise.resolve({ code: 2, out: '', err: `larger than bombus.maxFileSize (${max} bytes)`, skipped: true });
	const all = [...(templateOf(doc) ? ['-t'] : []), ...(dialect && dialect !== 'tsql' ? ['--dialect', dialect] : []), ...args, '-'];
	return new Promise((resolve, reject) => {
		let p;
		try { p = spawn(command(cfg), all, { windowsHide: true }); } catch (e) { reject(e); return; }
		if (key) { const old = running.get(key); if (old) old.kill(); running.set(key, p); }
		const timer = setTimeout(() => p.kill(), TIMEOUT_MS);
		const out = [], err = [];
		p.stdout.on('data', d => out.push(d));
		p.stderr.on('data', d => err.push(d));
		p.on('error', reject);
		p.on('close', code => { clearTimeout(timer); if (key && running.get(key) === p) running.delete(key); resolve({ code, out: Buffer.concat(out).toString('utf8'), err: Buffer.concat(err).toString('utf8') }); });
		p.stdin.on('error', () => {});   // bombus exited early: its status says why
		p.stdin.end(Buffer.from(text, 'utf8'));
	});
}

// one replace of the part of the document that differs from text, so the
// cursor and the rest of the document stay put
function minimalEdit(doc, text) {
	const old = doc.getText();
	if (old === text) return [];
	let a = 0, z = 0;
	while (a < old.length && a < text.length && old[a] === text[a]) a++;
	while (z < old.length - a && z < text.length - a && old[old.length - 1 - z] === text[text.length - 1 - z]) z++;
	const range = new vscode.Range(doc.positionAt(a), doc.positionAt(old.length - z));
	return [vscode.TextEdit.replace(range, text.slice(a, text.length - z))];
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
	if (r.code !== 0 && r.code !== 1) {
		vscode.window.showErrorMessage(`Bombus: ${r.err.trim() || `bombus stopped (${r.code === null ? 'killed by a signal' : 'exit ' + r.code})`}`);
		return [];
	}
	if (text.length && !r.out.length) { vscode.window.showErrorMessage('Bombus: bombus returned no text; the document is unchanged'); return []; }
	if (doc.getText() !== text) return [];   // changed while bombus ran
	if (r.code === 1) vscode.window.setStatusBarMessage('Bombus: a statement was kept as written (see Problems)', 5000);
	return minimalEdit(doc, r.out);
}

// ---- findings ----

const LINT = new Set(['long', 'caps', 'or', 'declare', 'columns', 'comment']);
const ERROR = new Set(['parse', 'unclosed', 'encoding', 'format', 'depth']);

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
	try { r = await run(doc, ['--check', ...(cfg.get('lint') ? ['--lint'] : []), '--name', '-'], doc.getText(), doc.uri.toString()); }
	catch (e) { reportOnce(e); return; }
	if (doc.isClosed || doc.version !== version || r.code === null) return;
	if (r.skipped) { diagnostics.delete(doc.uri); return; }
	const list = [];
	for (const s of r.err.split(/\r?\n/)) {
		const m = /^-:(\d+):(\d+): ([a-z]+): (.*)$/.exec(s);
		if (!m || +m[1] > doc.lineCount) continue;
		const line = doc.lineAt(+m[1] - 1), rule = m[3];
		const at = new vscode.Position(line.lineNumber, character(line.text, +m[2]));
		const range = doc.getWordRangeAtPosition(at) || new vscode.Range(at, at.translate(0, 1));
		const sev = ERROR.has(rule) ? vscode.DiagnosticSeverity.Error : LINT.has(rule) ? vscode.DiagnosticSeverity.Warning : vscode.DiagnosticSeverity.Information;
		const d = new vscode.Diagnostic(range, m[4], sev);
		d.source = 'bombus', d.code = rule;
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
function deactivate() { for (const t of timers.values()) clearTimeout(t); timers.clear(); for (const p of running.values()) p.kill(); running.clear(); }

function activate(context) {
	state = context.workspaceState;
	item = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Right, 90);
	item.command = 'bombus.selectDialect';
	const sql = languages().flatMap(language => ['file', 'untitled'].map(scheme => ({ language, scheme })));
	context.subscriptions.push(
		diagnostics, item,
		vscode.commands.registerCommand('bombus.selectDialect', pickDialect),
		vscode.commands.registerCommand('bombus.toggleTemplate', toggleTemplate),
		vscode.window.onDidChangeActiveTextEditor(showDialect),
		vscode.languages.registerDocumentFormattingEditProvider(sql, { provideDocumentFormattingEdits: doc => format(doc) }),
		vscode.languages.registerDocumentRangeFormattingEditProvider(sql, { provideDocumentRangeFormattingEdits: (doc, range) => format(doc, range) }),
		vscode.workspace.onDidOpenTextDocument(check),
		vscode.workspace.onDidSaveTextDocument(check),
		vscode.workspace.onDidChangeTextDocument(e => { if (handles(e.document)) later(e.document); }),
		vscode.workspace.onDidCloseTextDocument(forget),
		vscode.workspace.onDidChangeConfiguration(e => { if (e.affectsConfiguration('bombus')) { showDialect(); vscode.workspace.textDocuments.forEach(check); } }),
	);
	showDialect();
	vscode.workspace.textDocuments.forEach(check);
}

module.exports = { activate, deactivate };
