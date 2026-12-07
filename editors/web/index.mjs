// bombus for the browser (and Node): the WebAssembly build of the library
// (tools/wasm.c, built to build/bombus.wasm) behind a small API in JavaScript
// strings and UTF-16 offsets, the units editors count in. No dependencies, no
// build step, no bundler assumptions: load() takes a URL, the bytes, a fetch
// Response or a compiled WebAssembly.Module.
//
//   const mf = await load('./static/wasm/bombus.wasm');
//   const { edit, kept } = mf.format(text, { template: true });
//   if (edit) text = text.slice(0, edit.start) + edit.text + text.slice(edit.end);
//   for (const f of mf.check(text, { lint: true })) console.log(f.line, f.column, f.rule, f.message);
//
// format() and check() run synchronously on the calling thread.

// wasm memory never shrinks: an instance that grew past this is dropped after
// the call (the next call makes a new one), so one huge text does not keep
// the page's memory
const MAX_MEMORY = 256 << 20;

const OPT_TEMPLATE = 1, OPT_DB2 = 0x10, OPT_PG = 0x20;
const DIALECTS = { tsql: 0, 't-sql': 0, mssql: 0, db2: OPT_DB2, pg: OPT_PG, postgresql: OPT_PG };

// the severities the VS Code extension gives (editors/vscode/extension.js)
const ERROR = new Set(['parse', 'unclosed', 'encoding', 'format', 'depth']);
const WARNING = new Set(['long', 'caps', 'or', 'declare', 'columns', 'comment']);

function options(o = {}) {
	const dialect = (o.dialect ?? 'tsql').toLowerCase();
	if (!(dialect in DIALECTS)) throw new RangeError(`bombus: dialect is tsql, db2 or pg, not ${o.dialect}`);
	return (o.template ? OPT_TEMPLATE : 0) | DIALECTS[dialect];
}

async function compile(source) {
	if (source instanceof WebAssembly.Module) return source;
	if (typeof source === 'string' || source instanceof URL) source = await fetch(source);
	if (typeof Response !== 'undefined' && source instanceof Response) {
		if (!source.ok) throw new Error(`bombus: cannot load the wasm (HTTP ${source.status} ${source.url})`);
		source = await source.arrayBuffer();
	}
	return WebAssembly.compile(source);
}

// UTF-16 offsets of the UTF-8 byte offsets bytes (ascending) in s, in one pass;
// a lone surrogate counts 3 bytes, as TextEncoder writes it (U+FFFD)
function toUtf16(s, bytes) {
	const out = new Array(bytes.length);
	let i = 0, b = 0, k = 0;
	while (k < bytes.length) {
		if (b >= bytes[k] || i >= s.length) { out[k++] = i; continue; }
		const c = s.charCodeAt(i);
		if (c < 0x80) b += 1, i += 1;
		else if (c < 0x800) b += 2, i += 1;
		else if (c >= 0xd800 && c < 0xdc00 && i + 1 < s.length && (s.charCodeAt(i + 1) & 0xfc00) === 0xdc00) b += 4, i += 2;
		else b += 3, i += 1;
	}
	return out;
}

// the UTF-8 byte offset of the UTF-16 offset u in s
function toUtf8(s, u) {
	let b = 0;
	for (let i = 0; i < u && i < s.length; i++) {
		const c = s.charCodeAt(i);
		if (c < 0x80) b += 1;
		else if (c < 0x800) b += 2;
		else if (c >= 0xd800 && c < 0xdc00 && i + 1 < s.length && (s.charCodeAt(i + 1) & 0xfc00) === 0xdc00) b += 4, i++;
		else b += 3;
	}
	return b;
}

// line and column (from 1) of each UTF-16 offset (ascending) in s; the column
// counts code points, as bombus's own messages do
function lineColumns(s, offsets) {
	const out = new Array(offsets.length);
	let i = 0, line = 1, col = 1;
	for (let k = 0; k < offsets.length; k++) {
		for (; i < offsets[k] && i < s.length; i++) {
			const c = s.charCodeAt(i);
			if (c === 10) line++, col = 1;
			else if ((c & 0xfc00) !== 0xdc00 || i === 0 || (s.charCodeAt(i - 1) & 0xfc00) !== 0xd800) col++;
		}
		out[k] = { line, column: col };
	}
	return out;
}

/**
 * Compiles and instantiates the wasm. source: its URL, its bytes, a fetch
 * Response or a WebAssembly.Module. Rejects when it cannot be fetched or
 * compiled (a Content-Security-Policy without 'wasm-unsafe-eval' refuses it).
 */
export async function load(source) {
	const module = await compile(source);
	let ex = null, utf8 = new TextEncoder(), text = new TextDecoder('utf-8');
	const strings = new Map();   // the library's static texts, by address

	function instance() {
		if (ex) return ex;
		let memory;
		const wasi = {
			// time(): the version lint's today
			clock_time_get(_id, _precision, at) {
				// BigInt(), not a 1000000n literal: bundlers targeting ES2019 reject those
				new DataView(memory.buffer).setBigUint64(at, BigInt(Date.now()) * BigInt(1000000), true);
				return 0;
			},
		};
		const inst = new WebAssembly.Instance(module, { wasi_snapshot_preview1: wasi });
		memory = inst.exports.memory;
		inst.exports._initialize();
		strings.clear();
		return (ex = inst.exports);
	}

	function cstring(p) {
		if (!p) return null;
		let s = strings.get(p);
		if (s === undefined) {
			const m = new Uint8Array(ex.memory.buffer);
			let e = p;
			while (m[e]) e++;
			strings.set(p, (s = text.decode(m.subarray(p, e))));
		}
		return s;
	}

	// runs f(exports, src, srcBytes) with s copied into wasm memory. An error
	// (a trap, out of memory) drops the instance and rethrows; so does memory
	// grown past MAX_MEMORY, after the call. Pointers are unsigned: >>> 0
	function withText(s, f) {
		const e = instance();
		const cap = s.length * 3;
		const p = e.wasm_alloc(cap) >>> 0;
		if (!p) { ex = null; throw new Error('bombus: out of memory'); }
		try {
			const { written } = utf8.encodeInto(s, new Uint8Array(e.memory.buffer, p, cap));
			return f(e, p, written);
		} catch (err) {
			ex = null;
			throw err;
		} finally {
			if (ex === e) {
				e.wasm_free(p);
				if (e.memory.buffer.byteLength > MAX_MEMORY) ex = null;
			}
		}
	}

	// the result struct of tools/wasm.c: nine 32-bit fields
	function result(e, r) {
		if (!r) throw new Error('bombus: out of memory');
		const v = new Uint32Array(e.memory.buffer, r, 9);
		return { text: v[0], textlen: v[1], a: v[2], z: v[3], oa: v[4], oz: v[5], findings: v[6], nfindings: v[7], status: v[8] };
	}

	// the findings at p (24 bytes each: at, rule, msg, fix, want, have) in
	// textString, whose UTF-8 bytes they count; lint: keep the lint ones too
	function findings(e, p, n, textString, lint) {
		const dv = new DataView(e.memory.buffer);
		const raw = [];
		for (let k = 0; k < n; k++) {
			const q = p + 24 * k, no = dv.getInt32(q + 4, true), isLint = !!e.wasm_rule_is_lint(no);
			if (isLint && !lint) continue;
			raw.push({ at: dv.getUint32(q, true), rule: cstring(e.wasm_rule_name(no) >>> 0), isLint, msg: cstring(dv.getUint32(q + 8, true)),
				fix: cstring(dv.getUint32(q + 12, true)), want: dv.getInt32(q + 16, true), have: dv.getInt32(q + 20, true) });
		}
		const offsets = toUtf16(textString, raw.map(f => f.at));
		const places = lineColumns(textString, offsets);
		return raw.map((f, k) => ({
			offset: offsets[k],
			line: places[k].line,
			column: places[k].column,
			rule: f.rule,
			severity: ERROR.has(f.rule) ? 'error' : WARNING.has(f.rule) ? 'warning' : 'info',
			lint: f.isLint,
			// worded as bombus prints it, without the fix
			message: f.rule === 'indent' && f.want >= 0 ? `indented ${f.have}, should be ${f.want}: ${f.msg}`
				: f.rule === 'long' && f.have >= 0 ? `${f.msg} (${f.have})` : f.msg,
			fix: f.fix,
		}));
	}

	return {
		/**
		 * Formats text. range: { start, end } in UTF-16 offsets formats only the
		 * tokens that start in it (a selection). Returns { edit, text, kept,
		 * findings }: edit { start, end, text } replaces text.slice(start, end)
		 * (null: no change), text is the result, kept is true when a statement
		 * was kept as written, findings are on the result (none for a range).
		 */
		format(s, o = {}) {
			const opts = options(o);
			return withText(s, (e, p, n) => {
				const range = o.range ? 1 : 0;
				const a = range ? toUtf8(s, Math.max(0, o.range.start)) : 0;
				const z = range ? toUtf8(s, Math.max(o.range.start, o.range.end)) : n;
				const rp = e.wasm_format(p, n, opts, range, a, z) >>> 0;
				try {
					const r = result(e, rp);
					const mem = new Uint8Array(e.memory.buffer);
					const replacement = text.decode(mem.subarray(r.text + r.oa, r.text + r.oz));
					const [start, end] = toUtf16(s, [r.a, r.z]);
					const edit = r.a === r.z && r.oa === r.oz ? null : { start, end, text: replacement };
					const out = edit ? s.slice(0, start) + replacement + s.slice(end) : s;
					// the findings are on the whole text formatted: the result only without a range
					const fs = range ? [] : findings(e, r.findings, r.nfindings, out, !!o.lint);
					return { edit, text: out, kept: r.status === 1, findings: fs };
				} finally {
					e.wasm_free_result(rp);
				}
			});
		},

		/**
		 * Checks text against the style: parse problems, layout (what format
		 * fixes) and, with lint, what only the author can fix. Findings are in
		 * text order, with UTF-16 offsets into text.
		 */
		check(s, o = {}) {
			const opts = options(o);
			return withText(s, (e, p, n) => {
				const rp = e.wasm_check(p, n, opts) >>> 0;
				try {
					const r = result(e, rp);
					return findings(e, r.findings, r.nfindings, s, !!o.lint);
				} finally {
					e.wasm_free_result(rp);
				}
			});
		},
	};
}
