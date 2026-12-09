// A JS application run headless, under node, on the headless web host (`wgf run --headless`,
// `wgf autopilot`, `wgf dump` for an application whose wgf.json specifies "lang": "js"):
//   node node_run.mjs <the build's folder> <main module> [<autopilot file>]
// WGF_QUERY, when set, is the page's query the application runs with ("enemies=200&seed=1"):
// globalThis.location stands in for a page's, so wgf_app_get_option and the application's own
// reading of location.search see it as in a page.
// The application creates its host itself (createWgfHost from ./wgf-host.js): the build's
// wgf-host.js is this runner's wrapper (written by the wgf tool), which creates the real host
// (wgf-host-headless.js) with the application's options and two of its own: before the application
// starts, its assets are copied into the host's storage at /assets (a headless host's files
// are the wasm's, so an application's "assets" is /assets, the storage's root its working
// folder), and the autopilot, if given, is written there and named by LIBWGF_AUTOPILOT, as
// natively. A page's globals the application may touch (document) are stood in for. The
// process's exit code is the host's. Standard node only.
import { pathToFileURL } from "node:url";
import { join, resolve } from "node:path";
import { readFileSync } from "node:fs";

const [folder, main, autopilot] = process.argv.slice(2);
globalThis.wgfNodeRun = {
    assets: join(resolve(folder), "assets"),
    autopilot: autopilot ? readFileSync(autopilot, "utf8") : null,
};
globalThis.document ??= { getElementById: () => null, querySelector: () => null };
if (process.env.WGF_QUERY) {
    const search = "?" + process.env.WGF_QUERY.replace(/^\?/, "");
    globalThis.location ??= { search, href: "http://localhost/index.html" + search, protocol: "http:" };
}
await import(pathToFileURL(join(resolve(folder), main)).href);
