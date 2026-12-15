// The web host as `wgf` runs a JS application headless under node (node_run.mjs): copied into
// the build's folder as wgf-host.js, so the application's own import of it creates the real host
// (wgf-host-headless.js) with the application's options and the run's: its assets copied into the
// host's storage at /assets, and the autopilot, if any, named by LIBWGF_AUTOPILOT. WGF_WATCH_JS, when
// set, is a JSON list of JavaScript expressions (`wgf watch`'s js: keys): each is evaluated as an
// autopilot's dump writes a frame's probes, so at that frame, and written as a dump line,
// "wgf_autopilot: DUMP js| <the expression as a JSON string> <JSON value>" ("!<why>" where it threw),
// which tools/dumps.py reads, here or from another runner that writes the same lines. It sees what is global:
// the game's state is what it puts there (globalThis.wgfInspect in the template).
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

const WATCHED = process.env.WGF_WATCH_JS ? JSON.parse(process.env.WGF_WATCH_JS) : [];
const FRAME = "wgf_autopilot: DUMP probes BEGIN at frame ";

// A value as the dump line has it: a number, a truth as 1 or 0, a text, or JSON (200 characters at most).
function shown(value) {
    if (typeof value === "boolean") return value ? "1" : "0";
    if (typeof value === "number" || typeof value === "string") return JSON.stringify(value);
    const text = JSON.stringify(value, (key, v) => (typeof v === "bigint" ? Number(v) : v));
    return text === undefined ? "null" : text.length > 200 ? JSON.stringify(text.slice(0, 200)) : text;
}

function watching(printErr) {
    const evaluators = WATCHED.map((expression) => {
        try {
            return new Function(`return (${expression});`);
        } catch (error) {
            return () => { throw error; };
        }
    });
    return (text) => {
        printErr(text);
        if (!text.includes(FRAME)) return;
        evaluators.forEach((evaluate, index) => {
            const named = JSON.stringify(WATCHED[index]);
            let line;
            try {
                line = shown(evaluate());
            } catch (error) {
                line = "!" + String(error && error.message ? error.message : error).replace(/\s+/g, " ");
            }
            printErr(`wgf_autopilot: DUMP js| ${named} ${line}`);
        });
    };
}

export default function createWgfHost(options = {}) {
    const run = globalThis.wgfNodeRun ?? {};
    if (WATCHED.length > 0) {
        const printErr = options.printErr ?? ((text) => process.stderr.write(text + "\n"));
        options = { ...options, printErr: watching(printErr) };
    }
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
