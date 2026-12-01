// The feature test in a page: the full web host created on the canvas, counted (reach.js), and the
// test (feature.js) run on it. tools/check_features.py's browser step loads it.
import createWgfHost from "./wgf-host.js";
import { counting } from "./reach.js";
import { run } from "./feature.js";

const host = await createWgfHost({
    canvas: document.getElementById("canvas"),
    printErr: (text) => (/^\[(ERROR|FATAL)/.test(text) ? console.error : console.log)(text),
});
run(counting(host), "../assets");
