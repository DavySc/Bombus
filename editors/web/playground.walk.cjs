// The style page under random use: node playground.walk.cjs PAGE.html [SEED [WALKS [STEPS]]].  What somebody who refines
// a style may count on, whatever the order of pasting, updating, tweaking, undoing, going back and reloading:
// - pasting changes nothing in the style
// - the button that is offered breaks no example that was right, and stops no setting from being checked
// - undo gives back the style, the examples and the text; redo the state before the undo
// - every version stays in the history and can be had again
// - a text that is neither a test nor discarded is still there, after a reload too
const path = require('path'), { pathToFileURL } = require('url');
let chromium;
try { ({ chromium } = require('playwright')); } catch { console.log('page walk: skipped (no playwright)'); process.exit(0); }
const [page, seed = '1', walks = '4', steps = '25'] = process.argv.slice(2), url = pathToFileURL(path.resolve(page)).href;
let state = Number(seed) * 7919 + 1;
const pick = list => { state = (state * 1103515245 + 12345) % 2147483648; return list[Math.floor(state / 256) % list.length]; };

const TEXTS = [
	'SELECT a.id,\n       a.name\nFROM t a\nWHERE a.x = 1\n  AND a.y = 2;\n',
	'select a.id\n     , a.name\nfrom t a\ninner join b\n    on b.id = a.id\nwhere a.x = 1;\n',
	'select\n    a.id,\n    count(*)\nfrom t a\nleft join b on b.id = a.id\nwhere a.x = 1\n    and a.y = 2\ngroup by\n    a.id;\n',
	"SELECT c.id,\n       CASE\n           WHEN c.x = 1 THEN 'one'\n           ELSE 'other'\n       END AS kind\nFROM c\nLEFT JOIN d\n    ON d.id = c.id;\n",
	'Select a.id from t a;\nselect b.id FROM b;\n', 'update t\nset a = 1,\n    b = 2\nwhere id = 3;\n', 'UPDATE t\nSET a = 1,\n  b = 2\nWHERE id = 3;\n', 'select 1 +;\n', '',
];
const TWEAKS = ['keyword-case-lower', 'keyword-case-upper', 'comma-leading', 'comma-trailing', 'lists-select-vertical'];
const BUTTONS = { update: '#update', keep: '#add-test', discard: '#discard', refit: '#refit', accept: '#accept', undo: '#undo', redo: '#redo', remove: '#remove', add: '#add', follow: '#tick-all' };
const ACTS = [...Object.keys(BUTTONS), 'update', 'update', 'paste', 'paste', 'paste', 'tweak', 'tick', 'row', 'reload', 'version'];
const same = (a, b) => JSON.stringify([a.style, a.examples]) === JSON.stringify([b.style, b.examples]);

(async () => {
	const browser = await chromium.launch();
	let failed = 0, done = 0;
	for (let w = 0; w < Number(walks); w++) {
		const p = await (await browser.newContext()).newPage(), log = [];
		const need = (ok, what) => { if (!ok) { failed++; console.log(`FAIL ${what} (seed ${seed}, walk ${w}): ${log.join(', ')}`); } };
		p.setDefaultTimeout(5000);
		p.on('pageerror', e => need(false, e.message));
		// longer than the page waits before it derives (250 ms) and stores a text (400 ms)
		const settle = async (typed = false) => { await p.waitForTimeout(typed ? 420 : 25); await p.waitForFunction(() => !/Working out/.test(document.querySelector('#derived').textContent)); await p.waitForTimeout(25); };
		const look = () => p.evaluate(() => {
			const m = JSON.parse(localStorage.getItem('bombus-style') || 'null') || { versions: [], trail: [], texts: [], drafts: [] }, v = m.versions.find(x => x.id === m.trail[m.pos]);
			return { style: v ? v.style : {}, examples: v ? v.examples.map(([name, t]) => [name, m.texts[t]]) : [], version: v && v.id, versions: m.versions, texts: m.texts, drafts: m.drafts.map(d => d[1]), box: document.querySelector('#example').value,
				right: [...document.querySelectorAll('#examples button')].filter(b => !b.querySelector('.cell.no') && !/then/.test(b.textContent)).map(b => b.querySelector('.name').textContent),
				wrong: [...document.querySelectorAll('#examples button')].filter(b => b.querySelector('.cell.no')).map(b => b.querySelector('.name').textContent) };
		});
		const kept = (z, text) => !text.trim() || [z.box, ...z.drafts, ...z.texts].some(t => t.trim() === text.trim());
		const press = async id => { log.push(id); await p.click(id); await settle(); return look(); };
		const can = id => p.evaluate(s => { const e = document.querySelector(s); return !!e && !e.disabled && e.offsetParent !== null; }, id);
		await p.goto(url);
		await settle();
		let mine = false;   // the ticks are the user's, not the page's
		for (let k = 0; k < Number(steps); k++) {
			const act = pick(ACTS), id = BUTTONS[act], a = await look();
			if (id) {
				if (!await can(id)) continue;
				const z = await press(id), own = a.version || a.drafts.length;
				if (act === 'update' && !mine) {
					need(!z.wrong.some(name => a.right.includes(name)), 'the offered button broke an example');
					need(!a.examples.length || !Object.keys(z.style).some(o => z.style[o] === 'keep' && a.style[o] !== 'keep'), 'the offered button stopped checking a setting');
				}
				if (act === 'update' && a.version) {
					const u = await press('#undo');
					need(same(u, a) && [u.box, ...u.drafts].some(t => t.trim() === a.box.trim()), 'undo of an update');
					need(same(await press('#redo'), z), 'redo of an update');
				}
				if (own && act !== 'discard' && act !== 'remove') need(act === 'accept' || kept(z, a.box), `a text lost by ${act}`);
				need(a.versions.every(v => z.versions.some(x => x.id === v.id)), `a version lost by ${act}`);
				mine = act === 'follow';
			} else if (act === 'paste') {
				const text = pick(TEXTS);
				log.push(`paste ${TEXTS.indexOf(text)}`);
				await p.fill('#example', text);
				await settle(true);
				const z = await look();
				need(!a.version || same(z, a), 'pasting changed the style');
				mine = false;
			} else if (act === 'tweak') {
				const o = pick(TWEAKS);
				log.push(o);
				await p.evaluate(x => document.querySelector(`#opt-${x}`).click(), o);
				await settle(true);
				const z = await look();
				if (a.version && !same(z, a)) { need(same(await press('#undo'), a), 'undo of a tweak'); need(same(await press('#redo'), z), 'redo of a tweak'); }
				mine = false;
			} else if (act === 'tick') {
				const n = await p.$$eval('#derived .changes input', e => e.length);
				if (!n) continue;
				const i = pick([...Array(n).keys()]);
				log.push(`tick ${i}`);
				await p.evaluate(x => document.querySelectorAll('#derived .changes input')[x].click(), i);
				await settle();
				mine = true;
			} else if (act === 'row') {
				const n = await p.$$eval('#examples button', e => e.length);
				if (!n || !a.version) continue;
				const i = pick([...Array(n).keys()]);
				log.push(`row ${i}`);
				await p.evaluate(x => document.querySelectorAll('#examples button')[x].click(), i);
				await settle(true);
				need(kept(await look(), a.box), 'a text lost by looking at another');
				mine = false;
			} else if (act === 'reload') {
				await settle(true);
				const b = await look();
				log.push('reload');
				await p.reload();
				await settle();
				const z = await look();
				need(same(z, b) && b.drafts.every(t => z.drafts.includes(t)) && z.versions.length === b.versions.length, 'a reload');
				mine = false;
			} else {
				const v = pick(a.versions.length ? a.versions : [null]);
				if (!v || v.id === a.version) continue;
				await p.click('#tab-history');
				await press(`#version-${v.id}`);
				await p.click('#tab-tests');
				await settle(true);
				const z = await look();
				need(JSON.stringify(z.style) === JSON.stringify(v.style) && z.versions.length === a.versions.length && a.drafts.every(t => z.drafts.includes(t)), 'going back');
				mine = false;
			}
			done++;
		}
		await p.context().close();
	}
	await browser.close();
	console.log(`page walk: ${done} steps, ${failed ? `${failed} failed` : 'all passed'}`);
	process.exit(failed ? 1 : 0);
})().catch(e => { console.log(e); process.exit(1); });
