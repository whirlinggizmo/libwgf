// The web host as `wgf` runs a JS application headless under node (node_run.mjs): copied into
// the build's folder as wgf-host.js, so the application's own import of it creates the real host
// (wgf-host-headless.js) with the application's options and the run's: its assets copied into the
// host's storage at /assets, and the autopilot, if any, named by LIBWGF_AUTOPILOT.
import createRealHost from "./wgf-host-headless.js";
import { existsSync, readdirSync, readFileSync, statSync } from "node:fs";
import { join } from "node:path";

function copyInto(FS, from, to) {
    FS.mkdirTree(to);
    for (const name of readdirSync(from)) {
        const path = join(from, name);
        if (statSync(path).isDirectory()) copyInto(FS, path, `${to}/${name}`);
        else FS.writeFile(`${to}/${name}`, readFileSync(path));
    }
}

export default function createWgfHost(options = {}) {
    const run = globalThis.wgfNodeRun ?? {};
    const preRun = [].concat(options.preRun ?? []);
    preRun.push((module) => {
        if (run.assets && existsSync(run.assets)) copyInto(module["FS"], run.assets, "/assets");
        if (run.autopilot) {
            module["FS"].writeFile("/wgf.autopilot", run.autopilot);
            module["ENV"]["LIBWGF_AUTOPILOT"] = "/wgf.autopilot";
        }
    });
    return createRealHost({ ...options, canvas: undefined, preRun });
}
