// The calls the JS binding works itself (bindings/js/src/local.js) checked against the host's C, to
// the bit, under node on the full headless host (tools/check_js_binding.py, "local"):
//   node local.mjs <the host's folder: wgf-host.js and wgf.js>
// Every stock color, and colors made and lerped over a grid (C's float arithmetic included).
// Prints PASS or each FAIL; exits 0 when every one agrees.
import { pathToFileURL } from 'node:url';
import { resolve, join } from 'node:path';

const dir = process.argv[2];
const host = await (await import(pathToFileURL(resolve(join(dir, 'wgf-host.js'))).href)).default();
const wgf = await import(pathToFileURL(resolve(join(dir, 'wgf.js'))).href);
wgf.attach(host);
const c = (name, ...args) => host['_' + name](...args);
let failures = 0;
const expect = (ok, what) => { if (!ok) { failures++; console.log(`FAIL: ${what}`); } };

let same = true;
for (let stock = -1; stock < 27; stock++) same &&= wgf.wgf_color_get(stock) === c('wgf_color_get', stock) >>> 0;
for (const v of [-20, 0, 1, 127, 128, 254, 255, 300]) {
    same &&= wgf.wgf_color_make(v, 255 - v, v * 3, 200) === c('wgf_color_make', v, 255 - v, v * 3, 200) >>> 0;
    same &&= wgf.wgf_color_with_alpha(0x11223344, v) === c('wgf_color_with_alpha', 0x11223344, v) >>> 0;
}
const colors = [0, 0xFFFFFFFF, 0x11223344, 0xFF8000C0, 0x00FF7F01];
for (const col of colors) {
    for (const part of ['red', 'green', 'blue', 'alpha']) {
        same &&= wgf[`wgf_color_get_${part}`](col) === c(`wgf_color_get_${part}`, col);
    }
    for (const to of colors) {
        for (let i = -2; i < 13; i++) {
            const t = i / 10 + 0.0137;
            same &&= wgf.wgf_color_lerp(col, to, t) === c('wgf_color_lerp', col, to, t) >>> 0;
        }
    }
}
for (let i = -5; i < 106; i++) {
    const v = i / 100 + 0.00321;
    same &&= wgf.wgf_color_make_float(v, 1 - v, v * 0.5, 0.25) === c('wgf_color_make_float', v, 1 - v, v * 0.5, 0.25) >>> 0;
}
expect(same, "colors worked in JS: C's, to the bit");
console.log(failures === 0 ? 'local: PASS' : `local: FAIL (${failures})`);
process.exit(failures === 0 ? 0 : 1);
