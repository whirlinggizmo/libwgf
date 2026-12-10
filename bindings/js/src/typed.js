// wgf: head
// The typed layer's core: one object for each handle. Written by hand; tools/gen_binding.py places
// it at the top of wgf-typed.js, whose classes are built on it, and a trimmed copy retains it whole.
//
// - One object a handle. A handle crossing out of a call is looked up in `objects` and wrapped
//   once, so the same handle is always the same object (`layer.findActor("ship") === ship`). 0 is
//   null. A handle is generational: a destroyed thing's number isn't reused, so an entry left
//   for a dead handle never answers for a new one.
// - Dead handles' entries are dropped. A destroy or a release through this layer drops its
//   entry once the handle is dead, and every time the map doubles past SWEEP_MIN entries a
//   sweep drops each whose handle isn't alive (wgf_handle_is_alive): an actor destroyed with its
//   parent, a resource its owner released. Each sweep visits every entry, and the next waits
//   for as many new ones, so a sweep costs a constant amount a wrap.
// - A handle parameter accepts the object, null (0), or a handle's number, as a bulk call's array
//   or an event holds it (unwrap). A call through this layer doesn't allocate anything: it
//   reads `handle`, crosses, and looks a returned handle up.
import * as raw from "./wgf.js";
/** The host passed in, as the raw binding accepts it: an application on this layer doesn't import anything else. */
export { attach, isAttached } from "./wgf.js";

const SWEEP_MIN = 1024;
const objects = new Map(); // a handle -> its object
let sweepAt = SWEEP_MIN;
const handleKinds = new Map(); // a kind's name (wgf_handle_get_kind_name) -> its class, for Handle.from
const actorKinds = []; // an actor's kind (wgf_actor_get_kind) -> its class, for Actor.from

/** A handle parameter's number: an object's handle, a number as it is, and 0 for null. */
function unwrap(value) {
    return typeof value === "object" ? (value === null ? 0 : value.handle) : value === undefined ? 0 : value;
}

/** The object of `handle`, made as a `Type` the first time; null for 0. */
function wrap(handle, Type) {
    if (handle === 0) return null;
    let object = objects.get(handle);
    if (object === undefined) {
        object = new Type(handle);
        remember(handle, object);
    }
    return object;
}

/** The object of the actor `handle`, made as its kind's class the first time; null for 0. */
function wrapActor(handle) {
    if (handle === 0) return null;
    let object = objects.get(handle);
    if (object === undefined) {
        object = new (actorKinds[raw.wgf_actor_get_kind(handle)] ?? actorKinds[1])(handle);
        remember(handle, object);
    }
    return object;
}

function remember(handle, object) {
    objects.set(handle, object);
    if (objects.size >= sweepAt) {
        for (const each of objects.keys()) if (!raw.wgf_handle_is_alive(each)) objects.delete(each);
        sweepAt = Math.max(SWEEP_MIN, 2 * objects.size);
    }
}

/** Drops `handle`'s object once the handle is dead: after a destroy or a release. */
function forget(handle) {
    if (!raw.wgf_handle_is_alive(handle)) objects.delete(handle);
}

/** Returns how many handles' objects the layer holds: for a test of its sweep. */
export function getHeldObjectCount() {
    return objects.size;
}
