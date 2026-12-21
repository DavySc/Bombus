// The style page in a browser: node playground.test.cjs PAGE.html [SHOTS]. Needs Playwright and a Chromium (build.sh
// runs it when they are there); SHOTS: a directory for screenshots.
const fs = require('fs'), path = require('path'), { pathToFileURL } = require('url');
let chromium;
try { ({ chromium } = require('playwright')); } catch { console.log('page: skipped (no playwright)'); process.exit(0); }
const file = path.resolve(process.argv[2]), shots = process.argv[3];
const failed = [];
const need = (ok, what) => { if (!ok) { failed.push(what); console.log('FAIL', what); } };

(async () => {
	const browser = await chromium.launch(), errors = [], requests = [];
	const open = async (options, url = pathToFileURL(file).href, init) => {
		const p = await (await browser.newContext(options)).newPage();
		if (init) await p.addInitScript(init);
		p.on('pageerror', e => errors.push(e.message));
		p.on('console', m => m.type() === 'error' && errors.push(m.text()));
		p.on('request', r => { if (!/^(file|blob|data):/.test(r.url())) requests.push(r.url()); });
		await p.goto(url);
		await derived(p);
		return p;
	};
	const derived = p => p.waitForFunction(() => !/Working out/.test(document.querySelector('#derived').textContent) && document.querySelector('#examples button'));
	const shot = async (p, name) => { if (shots) await p.screenshot({ path: path.join(shots, name + '.png') }); };
	const config = p => p.$$eval('#config .l', e => e.map(x => x.textContent).join('\n'));
	const p = await open({ viewport: { width: 1440, height: 900 } });
	await shot(p, 'examples');

	// a first example: what is behind it is shown, and nothing is taken before the button
	const settled = async q => { await q.waitForTimeout(60); await q.waitForFunction(() => !/Working out/.test(document.querySelector('#derived').textContent)); await q.waitForTimeout(40); };
	const paste = async (q, text) => { await q.click('#add'); await q.fill('#example', text); await q.waitForTimeout(260); await settled(q); };
	const wants = q => q.$$eval('#derived .changes li', e => e.map(x => [x.querySelector('input').id.slice(5), x.querySelector('input').checked, x.textContent]));
	const rows = q => q.$$eval('#examples button', e => e.map(x => x.querySelector('.cell.no') ? 'no' : 'yes').join(' '));
	const A = 'SELECT a.id,\n       a.name\nFROM t a\nWHERE a.x = 1\n  AND a.y = 2;\n';
	await paste(p, A);
	need((await wants(p)).some(w => w[0] === 'keyword-case' && w[1]), 'the first example asks for capitals');
	need(!/^keyword-case/m.test(await config(p)), 'nothing changes before the button');
	await p.click('#update');
	await settled(p);
	need(/^keyword-case = "upper"/m.test(await config(p)) && await rows(p) === 'yes', 'the style is updated, the example is a test');
	// one that adds to it: only what is new changes, and the earlier one stays right
	await paste(p, 'SELECT a.id\nFROM t a\nINNER JOIN b\n    ON b.id = a.id;\n');
	need(JSON.stringify((await wants(p)).map(w => w.slice(0, 2))) === '[["align.join-on",true]]', 'one change: ' + JSON.stringify(await wants(p)));
	need(/not affected/.test(await p.textContent('#derived')), 'it says that the others are not affected');
	await shot(p, 'adds');
	await p.click('#update');
	await settled(p);
	need(await rows(p) === 'yes yes', 'both are right');
	// one that contradicts them: nothing goes in unasked, and it says whom it breaks when asked
	await paste(p, 'select a.id\n     , a.name\nfrom t a\nwhere a.x = 1;\n');
	const w = await wants(p);
	need(w.length > 1 && w.every(x => !x[1]) && w.some(x => /say otherwise: example-1.sql/.test(x[2])), 'contradictions are not ticked: ' + JSON.stringify(w));
	need(!await p.$('#update'), 'no button to press by mistake');
	await shot(p, 'contradicts');
	await p.click('#tick-all');
	await settled(p);
	need(/This breaks 2 earlier examples/.test(await p.textContent('#derived')) && /anyway/.test(await p.textContent('#update')), 'it says what it breaks');
	await p.click('#update');
	await settled(p);
	need(await rows(p) === 'no no yes', 'the regression shows: ' + await rows(p));
	// back to the good one, by its button; the text is waiting again after an undo; the history keeps them all
	await p.click('#undo');
	await settled(p);
	need(/a\.id\n     , a\.name/.test(await p.inputValue('#example')), 'undo gives the text back');
	await p.click('#redo');
	await settled(p);
	await p.click('#last-good');
	await settled(p);
	need(await rows(p) === 'yes yes', 'back to the last good style');
	await p.click('#tab-history');
	need(await p.$$eval('#versions li', e => e.length) === 4, 'the history has all four');
	await shot(p, 'history');
	await p.click('#tab-tests');
	// mixed case would pass if it were not checked at all: not without asking
	await paste(p, 'SELECT a.id\nfrom t a;\nselect b.id\nFROM b;\n');
	need((await wants(p)).every(x => !x[1] || !/no longer checked/.test(x[2])), 'nothing stops being checked unasked');
	await p.click('#discard');
	// tweaks by hand, and everything after a reload
	await p.click('label:has(#opt-keyword-case-lower)');
	await p.waitForFunction(() => /You set this.*disagree/.test(document.querySelector('#opt-keyword-case-why').textContent));
	need(await rows(p) === 'no no', 'a tweak shows what it breaks');
	await p.click('#advanced summary');
	await p.fill('#opt-align-join-on', '3');
	await p.waitForFunction(() => /^align\.join-on = 3 /m.test([...document.querySelectorAll('#config .l')].map(x => x.textContent).join('\n')));
	await p.click('#reset');
	await p.waitForFunction(() => !/You set/.test(document.querySelector('#options').textContent));
	await p.click('#add');
	await p.fill('#example', 'select waiting\n');
	await p.waitForTimeout(450);
	await p.reload();
	await settled(p);
	need((await rows(p)).startsWith('yes yes') && await p.inputValue('#example') === 'select waiting\n', 'a reload keeps the examples and the text that waits');
	await p.click('#discard');

	// from a file: errors with their place, what the page does not use is kept
	await p.click('#tab-file');
	await p.fill('#toml', 'version = 1\n[indent]\nstyle = "spaces"\n');
	await p.waitForFunction(() => /Line 3, column 9/.test(document.querySelector('#read').textContent));
	for (const bad of ['dialect = "constructor"', 'constructor = 1', '__proto__ = 1', 'version = 0', 'indent.width = 02']) {
		await p.fill('#toml', bad + '\n');
		await p.waitForTimeout(30);
		need(/Line 1/.test(await p.textContent('#read')), `refused: ${bad}`);
	}
	await p.fill('#toml', 'root = true\ntab-width = 8\nkeyword-case = "upper"\n[lint]\nor = "error"\n[[overrides]]\nfiles = ["b.sql"]\ncomma = "leading"\n');
	await p.waitForTimeout(100);
	let c = await config(p);
	need(/^root = true$/m.test(c) && /^tab-width = 8$/m.test(c) && /^lint.or = "error"/m.test(c) && /\[\[overrides\]\]\nfiles = /.test(c), 'the file is kept');
	await p.click('label:has(#opt-indent-style-tab)');
	await p.waitForTimeout(100);
	need(!/^tab-width/m.test(await config(p)), 'no tab-width beside tabs');

	// by picking, with the keyboard, to the end
	await p.click('#tab-pick');
	await p.waitForSelector('#card-0');
	await shot(p, 'pick');
	let k = 0;
	await p.uncheck('#from-examples');
	for (; k < 60 && await p.$('#card-0'); k++) {
		const names = await p.$$eval('.duel .name', e => e.map(x => x.textContent));
		need(names[0] !== names[1], `two names at question ${k}: ${names}`);
		await p.focus(`#card-${k % 2}`);
		await p.keyboard.press('Enter');
		await p.waitForTimeout(40);
	}
	need(k > 10 && k < 60, `the questions end (${k})`);

	// names and texts are text
	await p.click('#tab-examples');
	await p.evaluate(() => { const d = new DataTransfer(); d.items.add(new File(['select \'<img src=x onerror=boom()>\'\n'], '<b>x.sql')); document.querySelector('#example').dispatchEvent(new DragEvent('drop', { bubbles: true, cancelable: true, dataTransfer: d })); });
	await p.waitForTimeout(300);
	need(!await p.$('#examples b, #preview img'), 'nothing becomes markup');

	// narrow, dark
	const phone = await open({ viewport: { width: 390, height: 844 }, hasTouch: true, isMobile: true, colorScheme: 'dark' });
	await shot(phone, 'phone');
	for (const width of [360, 700, 1024]) for (const t of ['pick', 'file', 'examples']) {
		await phone.setViewportSize({ width, height: 800 });
		await phone.click('#tab-' + t);
		await phone.waitForTimeout(50);
		need(await phone.evaluate(() => document.documentElement.scrollWidth <= innerWidth), `no sideways scroll at ${width}, ${t}`);
	}

	// as the panel of VS Code: under its content policy, with the open file in and the bombus.toml out
	const nonce = 'abc', csp = `default-src 'none'; style-src 'unsafe-inline'; script-src 'nonce-${nonce}' 'wasm-unsafe-eval'; worker-src blob:`;
	const host = path.join(path.dirname(file), 'playground.host.html');
	fs.writeFileSync(host, fs.readFileSync(file, 'utf8').replace('<head>', () => `<head>\n<meta http-equiv="Content-Security-Policy" content="${csp}">`).replace(/<script(?=[ >])/g, `<script nonce="${nonce}"`));
	const v = await open({ viewport: { width: 1000, height: 800 } }, pathToFileURL(host).href, () => { window.said = []; window.acquireVsCodeApi = () => ({ postMessage: m => window.said.push(m) }); document.addEventListener('DOMContentLoaded', () => document.body.classList.add('vscode-dark')); });
	fs.rmSync(host);
	need(await v.evaluate(() => said.some(m => m.type === 'ready')), 'the panel says it is ready');
	await v.evaluate(() => postMessage({ type: 'open', text: 'SELECT a\n     , b\nFROM t;\n', toml: 'dialect = "pg"\nkeyword-case = "upper"\n', examples: [{ name: 'a.sql', text: 'SELECT a\nFROM t;\n' }], history: '', dialect: 'pg', template: false }, '*'));
	await v.waitForFunction(() => document.querySelector('#want-comma'));
	await v.click('#host-save');
	need(!await v.evaluate(() => said.some(m => m.type === 'save')) && /not in the style/.test(await v.textContent('#unsaved')), 'a text that waits is not left out unseen');
	await v.click('#update');
	await settled(v);
	need(/Commas/.test(await v.textContent('#unsaved')), 'what is not saved yet is listed');
	await v.waitForTimeout(6100);
	await v.click('#host-save');
	const saved = await v.evaluate(() => said.find(m => m.type === 'save'));
	need(saved && /^dialect = "pg"$/m.test(saved.toml) && /^comma = "leading"/m.test(saved.toml) && saved.examples.length === 2, 'the panel hands over the file and the examples');
	const history = await v.evaluate(() => said.filter(m => m.type === 'history').pop().json);
	await v.evaluate(version => postMessage({ type: 'saved', version }, '*'), saved.version);
	await v.waitForFunction(() => document.querySelector('#unsaved').hidden);
	// opened again after somebody changed the file: what is there counts, and the history goes on
	await v.evaluate(history => postMessage({ type: 'open', text: '', toml: 'dialect = "pg"\nkeyword-case = "lower"\n', examples: [{ name: 'a.sql', text: 'SELECT a\nFROM t;\n' }], history, dialect: 'pg', template: false }, '*'), history);
	await v.waitForFunction(() => document.querySelector('#examples .cell.no') && !document.querySelector('#last-good').hidden);
	await v.click('#last-good');
	await settled(v);
	need(/^comma = "leading"/m.test(await config(v)) && await rows(v) === 'yes yes', 'a good style from before comes back');
	need(await v.evaluate(() => document.documentElement.dataset.theme) === 'dark', 'the theme of VS Code');
	await shot(v, 'panel');

	need(!errors.length, 'no errors: ' + errors.join(' | '));
	need(!requests.length, 'no network: ' + requests.join(' '));
	await browser.close();
	console.log(failed.length ? `page: ${failed.length} failed` : 'page: all passed');
	process.exit(failed.length ? 1 : 0);
})().catch(e => { console.log(e); process.exit(1); });
