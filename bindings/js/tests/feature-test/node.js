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
// node's own WebSocket to it beside libwgf's, outside libwgf: whether node delivers its close on this machine at
// all, so a WebSocket left CONNECTING is libwgf's fault only where node's own is CLOSED (feature.js)
const plainSince = Date.now();
const plain = new WebSocket(globalThis.wgfFeatureRefusing);
globalThis.wgfFeaturePlain = {closed: false, ms: 0, code: 0};
plain.onerror = () => {};
plain.onclose = (e) => { globalThis.wgfFeaturePlain = {closed: true, ms: Date.now() - plainSince, code: e.code}; };
// the echo server's addresses, where tools/check_features.py started one (WebSocket alone: node hasn't WebTransport)
globalThis.wgfFeatureEcho = JSON.parse(process.env.WGF_FEATURE_ECHO || "{}");
run(counting(host), "../assets");
