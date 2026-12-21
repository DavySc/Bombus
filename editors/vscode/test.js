// The extension against a stub of the vscode API: node test.js BOMBUS_EXE (build.sh runs it).
const Module = require('module');
const path = require('path');
const fs = require('fs');
const os = require('os');
const { spawnSync } = require('child_process');
const assert = require('assert');
const EXE = process.argv[2];
const EXT = path.join(__dirname, 'extension.js');

class Position { constructor(l, c) { this.line = l; this.character = c; } translate(dl, dc) { return new Position(this.line + dl, this.character + dc); } }
class Range { constructor(a, b) { this.start = a; this.end = b; } }
const providers = {}, sets = new Map(), messages = [], commands = {}, watchers = [], opened = [], answers = [], picks = [], panels = [];
let settings = {};   // what the user set, over the defaults
const base = { path: EXE, template: false, diagnostics: true, lint: true };
const uri = f => ({ scheme: 'file', fsPath: f, toString: () => 'file://' + f });
// a message with buttons: the next of answers is clicked, when it is one of them
const ask = (m, ...rest) => { messages.push(m); const items = rest.filter(x => typeof x === 'string'); return Promise.resolve(items.includes(answers[0]) ? answers.shift() : undefined); };
const vscode = {
	Position, Range,
	TextEdit: { replace: (range, newText) => ({ range, newText }), setEndOfLine: eol => ({ eol }) },
	EndOfLine: { LF: 1, CRLF: 2 }, Uri: { file: uri }, ProgressLocation: { Notification: 15 },
	Diagnostic: class { constructor(range, message, severity) { Object.assign(this, { range, message, severity }); } },
	DiagnosticSeverity: { Error: 0, Warning: 1, Information: 2, Hint: 3 },
	languages: {
		getLanguages: async () => ['sql', 'plaintext'],
		createDiagnosticCollection: () => ({ set: (u, l) => sets.set(u.toString(), l), delete: u => sets.delete(u.toString()), dispose() {} }),
		registerDocumentFormattingEditProvider: (s, p) => (providers.doc = p, { dispose() {} }),
		registerDocumentRangeFormattingEditProvider: (s, p) => (providers.range = p, { dispose() {} }),
	},
	workspace: {
		getConfiguration: () => ({ get: k => ({ ...base, ...settings })[k] }),
		workspaceFolders: undefined, getWorkspaceFolder: u => (vscode.workspace.workspaceFolders || []).find(f => u.fsPath === f.uri.fsPath || u.fsPath.startsWith(f.uri.fsPath + path.sep)),
		createFileSystemWatcher: glob => { const w = { glob, on: [], dispose() {} }; w.onDidChange = w.onDidCreate = w.onDidDelete = f => (w.on.push(f), { dispose() {} }); watchers.push(w); return w; },
		openTextDocument: async o => { const d = o.fsPath ? doc(fs.readFileSync(o.fsPath, 'utf8'), o.fsPath) : { ...doc(o.content), languageId: o.language }; opened.push(d); return d; },
		onDidOpenTextDocument: () => ({ dispose() {} }), onDidSaveTextDocument: () => ({ dispose() {} }),
		onDidChangeTextDocument: () => ({ dispose() {} }), onDidCloseTextDocument: () => ({ dispose() {} }),
		onDidChangeConfiguration: () => ({ dispose() {} }), textDocuments: [],
	},
	StatusBarAlignment: { Left: 1, Right: 2 }, ViewColumn: { Active: -1 },
	commands: { registerCommand: (id, f) => (commands[id] = f, { dispose() {} }) },
	window: { createStatusBarItem: () => ({ show() {}, hide() {}, dispose() {} }), onDidChangeActiveTextEditor: () => ({ dispose() {} }), activeTextEditor: undefined, createWebviewPanel: (id, title, column, options) => { const p = { options, sent: [], onDidDispose() {}, dispose() { p.gone = true; }, webview: { html: '', postMessage: m => p.sent.push(m), onDidReceiveMessage: f => { p.say = f; } } }; panels.push(p); return p; }, showErrorMessage: ask, showInformationMessage: ask, showWarningMessage: ask,
		withProgress: (o, f) => f({ report() {} }, { onCancellationRequested: () => ({ dispose() {} }) }), showTextDocument: async () => ({}), showOpenDialog: async () => picks.shift(),
		setStatusBarMessage: m => messages.push(m) },
};
const orig = Module._load;
Module._load = function (req, ...rest) { return req === 'vscode' ? vscode : orig.call(this, req, ...rest); };

function doc(text, file) {
	const starts = [0];
	for (let i = 0; i < text.length; i++) if (text[i] === '\n') starts.push(i + 1);
	return {
		uri: file ? uri(file) : { toString: () => 'mem:1' }, languageId: 'sql', version: 1, isClosed: false, lineCount: starts.length,
		eol: text.includes('\r\n') ? 2 : 1,
		getText: r => r ? text.slice(starts[r.start.line] + r.start.character, starts[r.end.line] + r.end.character) : text,
		offsetAt: p => starts[p.line] + p.character,
		positionAt: o => { let l = 0; while (l + 1 < starts.length && starts[l + 1] <= o) l++; return new Position(l, o - starts[l]); },
		lineAt: l => ({ lineNumber: l, text: text.slice(starts[l], l + 1 < starts.length ? starts[l + 1] - 1 : text.length).replace(/\r$/, '') }),
		getWordRangeAtPosition: () => undefined,
	};
}
function apply(d, edits) {
	let t = d.getText();
	for (const e of edits) t = t.slice(0, d.offsetAt(e.range.start)) + e.newText + t.slice(d.offsetAt(e.range.end));
	return t;
}

const ext = require(EXT);
const store = {};
ext.activate({ subscriptions: [], workspaceState: { get: k => store[k], update: async (k, v) => { store[k] = v; } } });
(async () => {
	// the whole document, CRLF kept
	let d = doc('SELECT a  FROM t\r\nSELECT  b FROM u\r\n');
	assert.strictEqual(apply(d, await providers.doc.provideDocumentFormattingEdits(d)), 'select a from t\r\nselect b from u\r\n');
	// a selection: the second statement only (UTF-16 offsets, a non-ASCII name before it)
	d = doc("SELECT 'é'  FROM t\nSELECT  b FROM u\n");
	const sel = new Range(d.positionAt(19), d.positionAt(36));
	assert.strictEqual(apply(d, await providers.range.provideDocumentRangeFormattingEdits(d, sel)), "SELECT 'é'  FROM t\nselect b from u\n");
	// one edit, as small as it can be
	d = doc('select a from t\nSELECT  b FROM u\n');
	const e = await providers.doc.provideDocumentFormattingEdits(d);
	assert.strictEqual(e.length, 1);
	assert.deepStrictEqual([d.offsetAt(e[0].range.start), e[0].newText], [16, 'select b from']);
	// already in style: no edit
	assert.deepStrictEqual(await providers.doc.provideDocumentFormattingEdits(doc('select a from t\n')), []);
	// a statement kept as written: the rest formatted, a message
	d = doc("begin\nselect  1;\nraiseerror('x', 16, 1)\nend\n");
	assert.strictEqual(apply(d, await providers.doc.provideDocumentFormattingEdits(d)), "begin\n    select 1;\n    raiseerror('x', 16, 1)\nend\n");
	assert(messages.some(m => /kept as written/.test(m)), 'kept message');
	// findings: severity and position (an emoji before the finding: 2 UTF-16 units)
	const ext2 = require(EXT);
	d = doc("select '😀', a   from T\nselect 1 raiseerror('x')\n");
	vscode.workspace.textDocuments = [d];
	ext2.activate({ subscriptions: [], workspaceState: { get: k => store[k], update: async (k, v) => { store[k] = v; } } });
	await new Promise(r => setTimeout(r, 1500));
	const list = sets.get('mem:1') || [];
	const show = list.map(x => `${x.range.start.line}:${x.range.start.character} ${x.severity} ${x.code}`);
	console.log(show.join('\n'));
	assert(list.some(x => x.code === 'space' && x.range.start.line === 0 && x.range.start.character === 17 && x.severity === 2), 'space finding after the emoji');
	assert(list.some(x => x.code === 'parse' && x.severity === 0), 'parse error');
	// ---- the style ----

	const pkg = require('./package.json'), P = pkg.contributes.configuration.properties;
	const dir = fs.realpathSync(fs.mkdtempSync(path.join(os.tmpdir(), 'bombus-ext-')));
	process.on('exit', () => fs.rmSync(dir, { recursive: true, force: true }));
	const ws = path.join(dir, 'ws'), sub = path.join(ws, 'sub');
	fs.mkdirSync(sub, { recursive: true });
	const put = (f, text) => { fs.mkdirSync(path.dirname(path.join(dir, f)), { recursive: true }); fs.writeFileSync(path.join(dir, f), text); };
	const changed = async () => { for (const w of watchers) if (/bombus/.test(w.glob)) w.on[0](); await new Promise(r => setTimeout(r, 400)); };
	const formatted = async (text, file) => { const d = doc(text, file); return apply(d, await providers.doc.provideDocumentFormattingEdits(d)); };
	vscode.workspace.textDocuments = [];

	// the settings are the library's options: package.json lists each with its values, range and default
	const known = JSON.parse(spawnSync(EXE, ['--list-options', '--json']).stdout.toString('utf8'));
	const flat = (key, s) => JSON.stringify([key, s.enum ?? [s.minimum, s.maximum], s.default]);
	const want = o => JSON.stringify([o.key, o.values ?? [o.min, o.max], o.kind === 'int' ? Number(o.default) : o.default]);
	assert.deepStrictEqual(Object.entries(P['bombus.style'].properties).map(([k, s]) => flat(k, s)), known.filter(o => o.layout).map(want), 'bombus.style lists the layout options');
	assert.deepStrictEqual(Object.entries(P['bombus.rules'].properties).map(([k, s]) => flat('lint.' + k, s)), known.filter(o => /^lint\./.test(o.key) && o.kind !== 'int').map(want), 'bombus.rules lists the severities');
	assert.deepStrictEqual(P['bombus.tsql.targetVersion'].enum, known.find(o => o.key === 'tsql.target-version').values);
	assert.deepStrictEqual(pkg.capabilities.untrustedWorkspaces.restrictedConfigurations, ['bombus.config.path']);
	// VS Code cannot hold a setting under one that has a value of its own (bombus.lint.rules under bombus.lint)
	for (const k of Object.keys(P)) assert(!Object.keys(P).some(o => o !== k && k.startsWith(o + '.')), `${k} is under another setting`);
	for (const c of pkg.contributes.commands) assert(commands[c.command], `${c.command} is registered`);

	// from the settings; a key or value no option has is not passed on, and said once
	settings = { style: { 'keyword-case': 'upper', 'indent.width': 2 } };
	assert.strictEqual(await formatted('begin\nselect 1\nend\n'), 'BEGIN\n  SELECT 1\nEND\n');
	messages.length = 0;
	settings = { style: { 'keyword-case': 'upper', 'indent.width': 9, '--check': 'x', constructor: 'y' } };
	assert.strictEqual(await formatted('select 1\n'), 'SELECT 1\n');
	await formatted('select 1\n');
	assert.deepStrictEqual(messages, ['Bombus: these settings are ignored: bombus.style: indent.width, bombus.style: --check, bombus.style: constructor']);

	// bombus.toml: the nearest to the file, over the settings; not beyond the workspace folder
	vscode.workspace.workspaceFolders = [{ uri: uri(ws), name: 'ws' }];
	settings = { style: { 'keyword-case': 'upper', 'indent.width': 2 }, dialect: 'pg' };
	put('bombus.toml', 'keyword-case = "keep"\n');
	const file = path.join(sub, 'a.sql');
	assert.strictEqual(await formatted('begin;\nselect  1;\n', file), 'BEGIN;\nSELECT 1;\n', 'a file above the workspace folder is not read');
	put('ws/bombus.toml', 'keyword-case = "lower"\ndialect = "tsql"\n');
	assert.strictEqual(await formatted('BEGIN\nselect 1\nEND\n', file), 'begin\n  select 1\nend\n', 'the file wins over the settings');
	assert.strictEqual(await formatted('BEGIN\nselect 1\nEND\n'), 'begin\n  select 1\nend\n', 'an untitled document: the one of the workspace folder');
	settings = { 'config.enable': false };
	put('ws/bombus.toml', 'keyword-case = "upper"\n');
	assert.strictEqual(await formatted('SELECT 1\n', file), 'select 1\n', 'bombus.config.enable');
	// bombus.config.path: inside the workspace folder only
	put('ws/styles/two.toml', 'indent.width = 2\n');
	put('outside.toml', 'indent.width = 3\n');
	settings = { 'config.path': 'styles/two.toml' };
	assert.strictEqual(await formatted('begin\nselect 1\nend\n', file), 'begin\n  select 1\nend\n');
	const outside = ['../outside.toml', path.join(dir, 'outside.toml')];
	try { fs.symlinkSync(path.join(dir, 'outside.toml'), path.join(ws, 'link.toml')); outside.push('link.toml'); } catch { /* Windows without the right to */ }
	for (const p of outside) {
		messages.length = 0;
		await changed();
		settings = { 'config.path': p };
		assert.strictEqual(await formatted('begin\nselect 1\nend\n', file), 'BEGIN\n    SELECT 1\nEND\n', p);
		assert(messages.some(m => /bombus.config.path \(not in the workspace folder\)/.test(m)), p);
	}
	// .editorconfig only when asked
	fs.rmSync(path.join(ws, 'bombus.toml'));
	put('ws/.editorconfig', 'root = true\n[*]\nindent_style = space\nindent_size = 3\n');
	settings = {};
	assert.strictEqual(await formatted('begin\nselect 1\nend\n', file), 'begin\n    select 1\nend\n');
	settings = { 'config.useEditorConfig': true };
	assert.strictEqual(await formatted('begin\nselect 1\nend\n', file), 'begin\n   select 1\nend\n');

	// line ends: VS Code's edit for them, the text in the document's own
	settings = { style: { 'end-of-line': 'crlf' } };
	assert.deepStrictEqual(await providers.doc.provideDocumentFormattingEdits(doc('select 1\nfrom t\n')), [{ eol: 2 }]);
	assert.deepStrictEqual(await providers.range.provideDocumentRangeFormattingEdits(doc('select 1\nfrom t\n'), new Range(new Position(0, 0), new Position(1, 0))), []);

	// severities, and a lint rule that is an error without bombus.lint
	settings = { lint: false, rules: { or: 'error', space: 'warning' } };
	d = doc('select 1  from t where a = 1 and b = 2 or c = 3\n', file);
	vscode.workspace.textDocuments = [d];
	await changed();
	assert.deepStrictEqual((sets.get(d.uri.toString()) || []).map(x => `${x.code} ${x.severity}`), ['space 1', 'or 0']);

	// an error in the configuration: said once, nothing formatted, no problems shown; fixed: checked again
	settings = {};
	messages.length = 0;
	put('ws/bombus.toml', 'keyword-case = "upper"\nindent.width = 99\n');
	await changed();
	assert.deepStrictEqual(sets.get(d.uri.toString()), undefined);
	assert.deepStrictEqual(await providers.doc.provideDocumentFormattingEdits(d), []);
	await providers.doc.provideDocumentFormattingEdits(d);
	const said = messages.filter(m => /bombus\.toml:2:\d+: config: /.test(m));
	assert.strictEqual(said.length, 1, messages.join('\n'));
	put('ws/bombus.toml', 'keyword-case = "upper"\n');
	await changed();
	assert((sets.get(d.uri.toString()) || []).some(x => x.code === 'case'), 'checked again after the file changed');
	vscode.workspace.textDocuments = [];

	// deriving: from the file, saved to the workspace; never over a file without asking
	const example = 'BEGIN\n  SELECT\n    a\n  , b\n  , c\n  FROM t;\nEND\n';
	const derive = async (text, sel) => { opened.length = messages.length = 0; vscode.window.activeTextEditor = { document: doc(text, file), selection: sel }; await commands['bombus.deriveStyle'](); vscode.window.activeTextEditor = undefined; return opened[0] && opened[0].getText(); };
	settings = {};
	const kept = fs.readFileSync(path.join(ws, 'bombus.toml'), 'utf8');
	answers.push('Save as bombus.toml in the workspace');   // and nothing at the question
	let toml = await derive(example);
	assert(/^comma = "leading"/m.test(toml) && /^(indent\.)?width = 2/m.test(toml), toml);
	assert.strictEqual(opened[0].languageId, 'plaintext');
	assert(messages.some(m => /explains (\d+) of the \1 places/.test(m)), messages.join('\n'));
	assert(messages.some(m => /exists\. Replace it\?/.test(m)));
	assert.strictEqual(fs.readFileSync(path.join(ws, 'bombus.toml'), 'utf8'), kept, 'not replaced without a yes');
	answers.push('Save as bombus.toml in the workspace', 'Replace');
	toml = await derive(example);
	assert.strictEqual(fs.readFileSync(path.join(ws, 'bombus.toml'), 'utf8'), toml);
	assert.strictEqual(await formatted('begin\nselect a,\nb\nfrom t;\nend\n', file), 'BEGIN\n  SELECT\n    a\n  , b\n  FROM t;\nEND\n', 'the saved style is used');
	fs.rmSync(path.join(ws, 'bombus.toml'));
	answers.push('Save as bombus.toml in the workspace');
	await derive(example);
	assert(fs.existsSync(path.join(ws, 'bombus.toml')) && !messages.some(m => /Replace/.test(m)), 'saved without a question where there is none');
	assert.strictEqual(answers.length, 0);
	// the selection only: the capitals are outside it
	const lower = 'select 1\nfrom t;\n';
	toml = await derive(lower + example, Object.assign(new Range(new Position(0, 0), new Position(2, 0)), { isEmpty: false }));
	assert(!/^keyword-case = "upper"/m.test(toml), toml);
	// in the dialect of the file's bombus.toml
	put('ws/bombus.toml', 'dialect = "pg"\n');
	await derive('DO $$\nBEGIN\n  IF x THEN\n    RAISE NOTICE \'a\';\n  END IF;\nEND\n$$;\n');
	assert(!messages.some(m => /not parse/.test(m)), messages.join('\n'));
	fs.rmSync(path.join(ws, 'bombus.toml'));
	// from a folder: .sql files at any depth, a name that looks like an option too
	put('ws/ex/-q.sql', example);
	put('ws/ex/deep/b.sql', example);
	put('ws/ex/node_modules/c.sql', lower);
	opened.length = messages.length = 0;
	picks.push([uri(path.join(ws, 'ex'))]);
	await commands['bombus.deriveStyleFromFolder']();
	assert(/^comma = "leading"/m.test(opened[0].getText()));
	assert(messages.some(m => /from 2 files/.test(m)), messages.join('\n'));
	for (let i = 0; i < 205; i++) put(`ws/many/${i}.sql`, 'SELECT 1;\n');
	messages.length = 0;
	picks.push([uri(path.join(ws, 'many'))]);
	await commands['bombus.deriveStyleFromFolder']();
	assert(messages.some(m => /from 200 files; the rest was left out/.test(m)), messages.join('\n'));
	picks.push(undefined);   // canceled
	await commands['bombus.deriveStyleFromFolder']();
	// the style page: the open file and the bombus.toml go in, a bombus.toml comes out, never over one without asking
	if (fs.existsSync(path.join(__dirname, '../../build/playground.html'))) {
		put('ws/bombus.toml', 'dialect = "pg"\nkeyword-case = "upper"\n');
		vscode.window.activeTextEditor = { document: doc(example, file) };
		await commands['bombus.configureStyle']();
		const page = panels.pop();
		assert(page.options.enableScripts && !page.options.localResourceRoots.length);
		const nonce = /script-src 'nonce-(\w+)' 'wasm-unsafe-eval'; worker-src blob:">/.exec(page.webview.html)[1];
		assert(!/<script(?! nonce=")/.test(page.webview.html) && page.webview.html.split(`<script nonce="${nonce}"`).length === 4, 'every script has the nonce');
		await page.say({ type: 'ready' });
		const first = 'dialect = "pg"\nkeyword-case = "upper"\n', own = '# the code style of this folder, for bombus\ncomma = "leading"\n';
		assert.deepStrictEqual(page.sent, [{ type: 'open', text: example, toml: first, examples: [], history: '', dialect: 'pg', template: false }]);
		const now = () => fs.readFileSync(path.join(ws, 'bombus.toml'), 'utf8'), eg = f => path.join(ws, '.bombus', 'examples', f);
		const save = (toml, examples, version = 1) => page.say({ type: 'save', version, toml, examples: examples.map(([name, text]) => ({ name, text })) });
		await save(own, []);
		assert(/upper/.test(now()), 'a file by hand is not replaced without a yes');
		answers.push('Replace');
		await save(own, [['a.sql', 'select 1\n'], ['b.sql', 'select 2\n']]);
		assert.strictEqual(now(), own);
		assert.strictEqual(fs.readFileSync(eg('a.sql'), 'utf8'), 'select 1\n');
		assert.deepStrictEqual(page.sent.pop(), { type: 'saved', version: 1 });
		await save(own + 'x', [['a.sql', 'select 1\n']], 2);   // its own file, unchanged on disk: no question; the example that went is gone
		assert(now().endsWith('x') && fs.existsSync(eg('a.sql')) && !fs.existsSync(eg('b.sql')));
		fs.writeFileSync(eg('a.sql'), 'select 3\n'), fs.writeFileSync(eg('theirs.sql'), 'select 4\n');   // somebody else was here
		await save(own, [['a.sql', 'select 1\n']]);
		assert(now().endsWith('x') && fs.readFileSync(eg('a.sql'), 'utf8') === 'select 3\n', 'what changed on disk is not replaced without a yes');
		await page.say({ type: 'history', json: '{"v":2}' });
		answers.push('Show what is there');
		await save(own, [['a.sql', 'select 1\n']]);
		const again = page.sent.pop();
		assert.deepStrictEqual([again.type, again.toml, again.examples.map(e => e.name), again.history, again.text], ['open', own + 'x', ['a.sql', 'theirs.sql'], '{"v":2}', '']);
		await save(own, [['a.sql', 'select 1\n'], ['theirs.sql', 'select 4\n']]);
		assert(now() === own && fs.readFileSync(eg('a.sql'), 'utf8') === 'select 1\n');
		for (const bad of ['../x.sql', 'x/y.sql', 'x.js', '.sql', 'a\\b.sql']) { await save('bad', [[bad, 'x']]); assert.strictEqual(now(), own, bad); }
		for (const bad of [null, { type: 'save' }, { type: 'save', toml: 1 }, { type: 'save', toml: 'x' }, { type: 'run', toml: 'x' }]) await page.say(bad);
		assert.strictEqual(now(), own);
		messages.length = 0;
		if (process.platform !== 'win32') {   // a link out of the folder is neither read nor written
			fs.rmSync(path.join(ws, 'bombus.toml'));
			put('victim', 'precious');
			fs.symlinkSync(path.join(ws, '..', 'victim'), path.join(ws, 'bombus.toml'));
			await commands['bombus.configureStyle']();
			const p2 = panels.pop();
			await p2.say({ type: 'ready' });
			assert.strictEqual(p2.sent[0].toml, '');
			answers.push('Replace');
			await p2.say({ type: 'save', toml: 'x', examples: [] });
			assert.strictEqual(fs.readFileSync(path.join(ws, '..', 'victim'), 'utf8'), 'precious');
			fs.rmSync(path.join(ws, 'bombus.toml')), fs.rmSync(path.join(ws, '.bombus'), { recursive: true });
			fs.mkdirSync(path.join(ws, '..', 'out')), fs.symlinkSync(path.join(ws, '..', 'out'), path.join(ws, '.bombus'));
			await p2.say({ type: 'save', toml: 'x', examples: [{ name: 'a.sql', text: 'x' }] });
			assert.deepStrictEqual(fs.readdirSync(path.join(ws, '..', 'out')), [], 'no example leaves the folder');
			fs.rmSync(path.join(ws, '.bombus'));
			fs.symlinkSync(path.join(ws, '..', 'not-there.toml'), path.join(ws, 'bombus.toml'));   // a broken link out of the folder
			await p2.say({ type: 'save', toml: 'x', examples: [] });
			assert(!fs.existsSync(path.join(ws, '..', 'not-there.toml')), 'nothing is written through a broken link');
			fs.rmSync(path.join(ws, 'bombus.toml'));
			put('ws/bombus.toml', '');
			answers.length = 0;
		}
		fs.rmSync(path.join(ws, 'bombus.toml'));
	}
	// the configuration in effect, with its sources
	put('ws/bombus.toml', 'keyword-case = "upper"\n');
	settings = { style: { 'indent.width': 2 } };
	opened.length = 0;
	vscode.window.activeTextEditor = { document: doc('select 1\n', file) };
	await commands['bombus.showConfiguration']();
	assert(/keyword-case = "upper".*bombus\.toml:1/.test(opened[0].getText()), opened[0].getText());
	assert(/width = 2.*--default/.test(opened[0].getText()), opened[0].getText());
	// a template mode and a dialect picked for the file win over it; the picked dialect reaches bombus
	store.dialects = { [uri(file).toString()]: 'pg' };
	assert.strictEqual(await formatted("raise notice  'x';\ndo $$ begin raise notice  'x'; end $$;\n", file).then(t => /RAISE NOTICE 'x';/.test(t)), true, 'the dialect picked for the file');
	delete store.dialects;
	vscode.window.activeTextEditor = undefined;
	vscode.workspace.workspaceFolders = undefined;
	settings = {};

	// a program that stops with an error or an empty result (here node reading the text as a script) must not
	// replace the document by nothing
	messages.length = 0;
	settings = { path: process.execPath };
	assert.deepStrictEqual(await providers.doc.provideDocumentFormattingEdits(doc('select 1\nfrom t\n')), []);
	assert(messages.length > 0, 'a message when the program fails');
	// bombus missing: a message, no edit
	messages.length = 0;
	settings = { path: 'no-such-bombus' };
	assert.deepStrictEqual(await providers.doc.provideDocumentFormattingEdits(doc('SELECT 1\n')), []);
	assert(messages.some(m => /cannot run bombus/.test(m)), 'missing bombus message');
	// a document over bombus.maxFileSize is not sent to bombus
	settings = { path: EXE, maxFileSize: 10 };
	assert.deepStrictEqual(await providers.doc.provideDocumentFormattingEdits(doc('SELECT   1   FROM t\n')), []);
	console.log('extension harness: all passed');
})().catch(e => { console.error(e); process.exit(1); });
