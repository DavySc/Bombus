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
	const derived = p => p.waitForFunction(() => /choices|already/.test(document.querySelector('#derived').textContent));
	const shot = async (p, name) => { if (shots) await p.screenshot({ path: path.join(shots, name + '.png') }); };
	const config = p => p.$$eval('#config .l', e => e.map(x => x.textContent).join('\n'));
	const p = await open({ viewport: { width: 1440, height: 900 } });
	await shot(p, 'examples');

	// from an example, tweaked against it
	await p.fill('#example', 'SELECT a.id,\n       a.name\nFROM t a\nWHERE a.x = 1;\n');
	await p.waitForFunction(() => /KEYWORDS in capitals/.test(document.querySelector('#words').textContent) && /First column/.test(document.querySelector('#words').textContent));
	await p.click('label:has(#opt-keyword-case-lower)');
	await p.waitForFunction(() => /You set this.*disagree/.test(document.querySelector('#opt-keyword-case-why').textContent));
	await p.click('#advanced summary');
	await p.fill('#opt-align-join-on', '3');
	await p.waitForFunction(() => /^align\.join-on = 3 /m.test([...document.querySelectorAll('#config .l')].map(x => x.textContent).join('\n')));
	await p.click('#reset');
	await p.waitForFunction(() => !/You set/.test(document.querySelector('#options').textContent));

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
	await v.evaluate(() => postMessage({ type: 'open', name: 'a.sql', text: 'SELECT a\n     , b\nFROM t;\n', toml: '', dialect: 'pg', template: false }, '*'));
	await v.waitForFunction(() => /Commas at the start/.test(document.querySelector('#words').textContent) && !/example of ours/.test(document.querySelector('#derived').textContent));
	await v.click('#host-save');
	const saved = await v.evaluate(() => said.find(m => m.type === 'save'));
	need(saved && /^dialect = "pg"$/m.test(saved.toml) && /^comma = "leading"/m.test(saved.toml), 'the panel hands over the file');
	need(await v.evaluate(() => document.documentElement.dataset.theme) === 'dark', 'the theme of VS Code');
	await shot(v, 'panel');

	need(!errors.length, 'no errors: ' + errors.join(' | '));
	need(!requests.length, 'no network: ' + requests.join(' '));
	await browser.close();
	console.log(failed.length ? `page: ${failed.length} failed` : 'page: all passed');
	process.exit(failed.length ? 1 : 0);
})().catch(e => { console.log(e); process.exit(1); });
