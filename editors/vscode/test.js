// The extension against a stub of the vscode API: node test.js BOMBUS_EXE (build.sh runs it).
const Module = require('module');
const path = require('path');
const assert = require('assert');
const EXE = process.argv[2];
const EXT = path.join(__dirname, 'extension.js');

class Position { constructor(l, c) { this.line = l; this.character = c; } translate(dl, dc) { return new Position(this.line + dl, this.character + dc); } }
class Range { constructor(a, b) { this.start = a; this.end = b; } }
const providers = {}, sets = new Map(), messages = [];
const vscode = {
	Position, Range,
	TextEdit: { replace: (range, newText) => ({ range, newText }) },
	Diagnostic: class { constructor(range, message, severity) { Object.assign(this, { range, message, severity }); } },
	DiagnosticSeverity: { Error: 0, Warning: 1, Information: 2, Hint: 3 },
	languages: {
		createDiagnosticCollection: () => ({ set: (u, l) => sets.set(u.toString(), l), delete: u => sets.delete(u.toString()), dispose() {} }),
		registerDocumentFormattingEditProvider: (s, p) => (providers.doc = p, { dispose() {} }),
		registerDocumentRangeFormattingEditProvider: (s, p) => (providers.range = p, { dispose() {} }),
	},
	workspace: {
		getConfiguration: () => ({ get: k => ({ path: EXE, template: false, diagnostics: true, lint: true })[k] }),
		onDidOpenTextDocument: () => ({ dispose() {} }), onDidSaveTextDocument: () => ({ dispose() {} }),
		onDidChangeTextDocument: () => ({ dispose() {} }), onDidCloseTextDocument: () => ({ dispose() {} }),
		onDidChangeConfiguration: () => ({ dispose() {} }), textDocuments: [],
	},
	StatusBarAlignment: { Left: 1, Right: 2 },
	commands: { registerCommand: () => ({ dispose() {} }) },
	window: { createStatusBarItem: () => ({ show() {}, hide() {}, dispose() {} }), onDidChangeActiveTextEditor: () => ({ dispose() {} }), activeTextEditor: undefined, showErrorMessage: m => messages.push(m), setStatusBarMessage: m => messages.push(m) },
};
const orig = Module._load;
Module._load = function (req, ...rest) { return req === 'vscode' ? vscode : orig.call(this, req, ...rest); };

function doc(text) {
	const starts = [0];
	for (let i = 0; i < text.length; i++) if (text[i] === '\n') starts.push(i + 1);
	return {
		uri: { toString: () => 'mem:1' }, languageId: 'sql', version: 1, isClosed: false, lineCount: starts.length,
		getText: () => text,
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
	ext2.activate({ subscriptions: [], workspaceState: { get: k => store[k], update: async () => {} } });
	await new Promise(r => setTimeout(r, 1500));
	const list = sets.get('mem:1') || [];
	const show = list.map(x => `${x.range.start.line}:${x.range.start.character} ${x.severity} ${x.code}`);
	console.log(show.join('\n'));
	assert(list.some(x => x.code === 'space' && x.range.start.line === 0 && x.range.start.character === 17 && x.severity === 2), 'space finding after the emoji');
	assert(list.some(x => x.code === 'parse' && x.severity === 0), 'parse error');
	// a program that stops with an error or an empty result (here node reading the text as a script) must not
	// replace the document by nothing
	messages.length = 0;
	vscode.workspace.getConfiguration = () => ({ get: k => ({ path: process.execPath, template: false, diagnostics: true, lint: true })[k] });
	assert.deepStrictEqual(await providers.doc.provideDocumentFormattingEdits(doc('select 1\nfrom t\n')), []);
	assert(messages.length > 0, 'a message when the program fails');
	// bombus missing: a message, no edit
	messages.length = 0;
	vscode.workspace.getConfiguration = () => ({ get: k => ({ path: 'no-such-bombus', template: false, diagnostics: true, lint: true })[k] });
	assert.deepStrictEqual(await providers.doc.provideDocumentFormattingEdits(doc('SELECT 1\n')), []);
	assert(messages.some(m => /cannot run bombus/.test(m)), 'missing bombus message');
	// a document over bombus.maxFileSize is not sent to bombus
	vscode.workspace.getConfiguration = () => ({ get: k => ({ path: EXE, template: false, diagnostics: true, lint: true, maxFileSize: 10 })[k] });
	assert.deepStrictEqual(await providers.doc.provideDocumentFormattingEdits(doc('SELECT   1   FROM t\n')), []);
	console.log('extension harness: all passed');
})().catch(e => { console.error(e); process.exit(1); });
