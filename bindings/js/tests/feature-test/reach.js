// Which of libwgf's exported calls an application made: the host passed to attach() wrapped so that
// every call crossing into it (host["_wgf_..."], whichever layer of the JS binding made it) is
// counted. The calls there are to make are the raw binding's (wgf.js): every exported call
// under its C name. The feature test fails naming each one it never made.
import * as raw from "./wgf.js";

const counts = new Map();

/** `host`, counting each call into it by its C name. */
export function counting(host) {
    const wrapped = new Map();
    return new Proxy(host, {
        get(target, key) {
            const value = target[key];
            if (typeof key !== "string" || !key.startsWith("_wgf_") || typeof value !== "function") return value;
            let call = wrapped.get(key);
            if (call === undefined) {
                const name = key.slice(1);
                call = function (...args) {
                    counts.set(name, (counts.get(name) ?? 0) + 1);
                    return value.apply(target, args);
                };
                wrapped.set(key, call);
            }
            return call;
        },
    });
}

// The calls the binding works in JS itself (tools/jsbinding.py's LOCAL: color and trig) never
// cross into the host, so counting() can't observe them. counted() counts them where an application
// makes them: each typed namespace's function that is the raw call itself, under its C name. Every
// LOCAL call is a namespace's (Color, Trig); a class's methods cross, and are counted there.
const names = new Map(calls().map((name) => [raw[name], name]));

/** The typed layer `layer` (wgf-typed.js's exports), each of its namespaces' raw calls counted by its C name. */
export function counted(layer) {
    const out = {};
    for (const [key, group] of Object.entries(layer)) {
        if (group === null || typeof group !== "object") {  // a class, a function: as it is
            out[key] = group;
            continue;
        }
        const wrapped = {};
        for (const [method, property] of Object.entries(Object.getOwnPropertyDescriptors(group))) {
            if (property.get) {  // a constant that is a call (Rng.GLOBAL): read when the application reads it
                Object.defineProperty(wrapped, method, { get: property.get, enumerable: true });
                continue;
            }
            const call = property.value;
            const name = typeof call === "function" ? names.get(call) : undefined;
            wrapped[method] = name === undefined ? call : function (...args) {
                counts.set(name, (counts.get(name) ?? 0) + 1);
                return call.apply(this, args);
            };
        }
        out[key] = Object.freeze(wrapped);
    }
    return out;
}

/** Every exported call the binding has. */
export function calls() {
    return Object.keys(raw).filter((name) => name.startsWith("wgf_") && typeof raw[name] === "function");
}

/** The calls never made. */
export function missing() {
    return calls().filter((name) => !counts.has(name));
}
