// The feature test under node, on the headless web host: node node.js <wgf-host.js> <assets>.
// The examples' assets are copied into the host's own storage at /assets first (a headless
// host's files are the wasm's), the host counted (reach.js), and the test run; the process's
// exit code is the verdict's. tools/check_features.py's node step runs it.
import { pathToFileURL } from "node:url";
import { join, relative, resolve } from "node:path";
import { readdirSync, readFileSync, statSync } from "node:fs";
import { createServer } from "node:net";
import { counting } from "./reach.js";
import { run } from "./feature.js";

const [hostPath, assets] = process.argv.slice(2);
const createWgfHost = (await import(pathToFileURL(resolve(hostPath)).href)).default;
const host = await createWgfHost();
const copy = (from, to) => {
    host["FS"].mkdirTree(to);
    for (const name of readdirSync(from)) {
        const path = join(from, name);
        const inside = to + "/" + relative(from, path).split("\\").join("/");
        if (statSync(path).isDirectory()) copy(path, inside);
        else host["FS"].writeFile(inside, readFileSync(path));
    }
};
copy(resolve(assets), "/assets");
// a host that ends every connection at once, for the WebSocket the test expects to fail: its own, so the
// failure doesn't depend on the machine's network (a port that may not refuse, a lookup that may hang)
const refusing = createServer((socket) => socket.destroy());
await new Promise((ready) => refusing.listen(0, "127.0.0.1", ready));
refusing.unref();
globalThis.wgfFeatureRefusing = `ws://127.0.0.1:${refusing.address().port}/`;
// node's own WebSocket to it, outside libwgf: whether node delivers its close here at all, and when
const plainSince = Date.now();
const plain = new WebSocket(globalThis.wgfFeatureRefusing);
plain.onerror = () => {};
plain.onclose = (e) => console.log(`feature test: node's own WebSocket CLOSED ${e.code} in ${Date.now() - plainSince} ms`);
run(counting(host), "../assets");
