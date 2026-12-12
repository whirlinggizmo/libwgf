// The JS binding's run: wgf_app_run and wgf_app_start for JS, the calls that accept callbacks. Written by
// hand; tools/gen_binding.py places it in wgf.js after the runtime, so it is never loaded
// on its own.
//
// C accepts four function pointers, so four trampolines enter the wasm table, once: each
// reads its handler when it fires, so a handler changed by a later wgf_app_run (a hot
// reload's) is the one that runs, and a second function doesn't enter the table, which can't
// remove one. Each also owns what C can't do for a JS application:
//
// - it catches: a throw unwinding into the host's frames freezes the page on an opaque
//   "Uncaught [object WebAssembly.Exception]". It is logged and ends the run, so it is seen
//   rather than repeated every frame;
// - it runs the behaviors (behavior.js) before the application's tick, frame, and shutdown, once
//   the application has registered one;
// - it restores the wasm stack when the callback ends, fault or not, so a call that
//   threw between saving and restoring the stack can't leave it moved.

const handlers = [null, null, null, null];
const NAMES = ["init", "tick", "frame", "shutdown"];
let trampolines = null;
let faulted = false;
// The behaviors' runner (behavior.js), set at the first Behavior.register or Behavior.tag.
let behaviors = null;

function dispatch(which) {
    if (faulted && which !== 3) return;
    const mark = host["stackSave"]();
    try {
        if (behaviors !== null) {
            if (which === 1) behaviors.tick();
            else if (which === 2) behaviors.frame();
            else if (which === 3) behaviors.end();
        }
        const handler = handlers[which];
        // ticked while suspended for the behaviors' sake: the application's own tick waits
        if (handler && !(which === 1 && behaviors !== null && behaviors.suspended())) handler();
    } catch (e) {
        faulted = true;
        console.error(`wgf: uncaught exception in ${NAMES[which]}:`, e);
        host["_wgf_app_quit"]();
    }
    host["stackRestore"](mark);
}

/**
 * Whether the host is the libwgf this binding was generated from, major and minor; a
 * patch apart is compatible. A page fetches and caches the host and the binding apart,
 * so it can pair an old one with a new one: this reports it, rather than calls landing on
 * the wrong functions.
 */
export function matchesHost() {
    const major = host["_wgf_version_get_major"](), minor = host["_wgf_version_get_minor"]();
    if (major === BUILT_VERSION["major"] && minor === BUILT_VERSION["minor"]) return true;
    console.error(`wgf: the JS binding is for libwgf ${BUILT_VERSION["major"]}.${BUILT_VERSION["minor"]}, `
        + `the host is ${major}.${minor}: load the host the binding was generated with (or regenerate it, `
        + `tools/gen_binding.py)`);
    return false;
}

/** The handlers set, and the trampolines entered once; what a run and a start share. False when the
 * host is another version than the binding (reported on the console). */
function prepare(init, tick, frame, shutdown) {
    handlers[0] = init || null;
    handlers[1] = tick || null;
    handlers[2] = frame || null;
    handlers[3] = shutdown || null;
    if (!matchesHost()) return false;
    if (trampolines === null) {
        trampolines = [0, 1, 2, 3].map((which) => host["addFunction"](() => dispatch(which), "vi"));
    }
    faulted = false;
    // a host with the autopilot's runner allows an autopilot to fly the run; a game's web export
    // leaves it out (`wgf export`), so its host doesn't have one
    if (typeof host["_wgf_app_enable_autopilot"] === "function") host["_wgf_app_enable_autopilot"]();
    // a host that can load assets again in place retains what a reload requires; a game's web
    // export leaves the call out (`wgf export`), so its host doesn't retain anything for one
    if (typeof host["_wgf_scene_file_enable_reload"] === "function") host["_wgf_scene_file_enable_reload"]();
    else if (typeof host["_wgf_asset_enable_reload"] === "function") host["_wgf_asset_enable_reload"]();
    return true;
}

/**
 * Open the window and run, calling `init` once, `tick` at the tick rate (wgf_loop.h),
 * `frame` every frame, and `shutdown` after the last; any may be null. False when the
 * host is another major or minor version than the binding (reported on the console), or C
 * refuses (a run already going). On the web, and under node, it returns at once and the browser or node runs
 * the frames. C's `user` pointer doesn't have a use in JS, where a closure carries its state.
 */
export function wgf_app_run(init, tick, frame, shutdown) {
    if (!prepare(init, tick, frame, shutdown)) return false;
    return host["_wgf_app_run"](trampolines[0], trampolines[1], trampolines[2], trampolines[3], 0) !== 0;
}

/**
 * Start a run whose frames the application steps (wgf_app_step), in a headless host alone, with
 * the same callbacks as wgf_app_run. False when the host is another version than the binding, or C
 * refuses (a run already going, or a host with a window).
 */
export function wgf_app_start(init, tick, frame, shutdown) {
    // a refused start leaves the run going with its own handlers, where a later run's replace them
    const kept = handlers.slice(), keptFault = faulted;
    if (!prepare(init, tick, frame, shutdown)) return false;
    if (host["_wgf_app_start"](trampolines[0], trampolines[1], trampolines[2], trampolines[3], 0) !== 0) return true;
    kept.forEach((handler, which) => { handlers[which] = handler; });
    faulted = keptFault;
    return false;
}
