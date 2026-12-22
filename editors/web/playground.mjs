// Builds the style playground into ONE html file that needs no network:
// playground.html with index.mjs and the wasm (base64) inlined.
//   node editors/web/playground.mjs build/bombus.wasm build/playground.html
import { readFileSync, writeFileSync } from 'node:fs';
import { join, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const [wasm = join(here, '../../build/bombus.wasm'), out = join(here, '../../build/playground.html')] = process.argv.slice(2);

// the module as an expression a plain script and a worker can both hold
const lib = readFileSync(join(here, 'index.mjs'), 'utf8').replace(/^export (async function load)/m, '$1');
if (/^(export|import) /m.test(lib) || /<\/script|<!--/i.test(lib)) throw new Error('index.mjs: more exports than load(), or text a script element cannot hold');
let page = readFileSync(join(here, 'playground.html'), 'utf8');
for (const [mark, text] of [['/*LIBRARY*/', `const bombus = (() => {\n${lib}\nreturn { load };\n})();`], ['/*WASM*/', readFileSync(wasm).toString('base64')]]) {
	if (page.split(mark).length !== 2) throw new Error(`playground.html: ${mark} must be there once`);
	page = page.replace(mark, () => text);
}
writeFileSync(out, page);
console.log(`${out}: ${Math.round(page.length / 1024)} KB`);
