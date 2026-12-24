// wgf: behaviors
// The JS binding's behaviors: the application's code on an actor. Written by hand.
// tools/gen_binding.py places it in wgf.js after the run, and a release copy retains it only for an application that names Behavior, and the host each parameter call only for
// one that names its method (tools/jsbinding.py's behavior_calls).
//
// C doesn't call a behavior. The run consumes the ecs's events before each of the application's
// ticks and frames (wgf_world_pop_events) and creates, notifies, and ends the objects from them.
// It starts doing so at the first Behavior.register or Behavior.tag, so an application with no
// behaviors can still consume the events itself.
//
// A behavior sees an actor as the typed layer's object when the typed layer (wgf-typed.js) is
// loaded, which passes its wrapper here (wrapBehaviorActors), and as its handle otherwise. The run
// keys its behaviors by the handle either way.

const behaviorTypes = new Map(); // name -> the class registered for it
const behaviorTags = new Set();
const behaviorUnknown = new Set();
const behaviorLive = new Map(); // actor -> its objects, in the order added
let behaviorOrder = [];
const behaviorEvents = new Int32Array(4 * 64);
let behaviorActor = (handle) => handle; // an actor's handle as a behavior sees it

/** The typed layer's: makes `wrap` what a behavior sees an actor's handle as (its object; null for 0). */
export function wrapBehaviorActors(wrap) {
    behaviorActor = wrap;
}

// An actor's handle, from its object, a number, or null.
function behaviorHandle(actor) {
    return typeof actor === "object" ? (actor === null ? 0 : actor.handle) : actor >>> 0;
}

/**
 * A behavior: the application's code on an actor. Extend it, and register the class by name:
 *
 *     class Rock extends Behavior {
 *         onTick(dt) { this.actor.motion.setVelocity(...); }
 *     }
 *     Behavior.register("Rock", Rock);
 *
 * An actor receives a behavior from wgf_actor_add_behavior (the typed layer's actor.addBehavior) or a
 * scene file's `behavior name=...` line. The run creates one object for each, before the next tick or
 * frame, and calls what the class overrides:
 *
 * - `onCreate` once, before the next tick or frame, never inside the call that added it.
 * - `onTick` and `onFrame` before the application's own, skipped while the actor is disabled or
 *   paused in the tree (`wgf_actor_is_enabled_in_tree`, `wgf_actor_is_paused_in_tree`). So a
 *   behavior can't enable its own actor again: something else does.
 * - `onTriggerEnter` and `onTriggerExit` for its actor's collider.
 * - `onContactBegin` and `onContactEnd` for its actor's body.
 * - `onSceneEnter` and `onSceneExit` when its actor is a scene.
 * - `onJointBreak` when its actor's 2D joint breaks.
 * - `onDestroy` when the behavior is removed, its actor is destroyed, or the run ends.
 *
 * `actor` is the behavior's actor (the typed layer's object; its handle on wgf.js alone), `id` its id
 * among that actor's behaviors, and `name` the name it was created for. An actor an event names is
 * one the same way, and 0 is null on the typed layer. A behavior of a name never registered is logged once
 * and doesn't receive an object.
 * A class with its own constructor passes its arguments on: `constructor(...args) { super(...args); }`.
 */
export class Behavior {
    constructor(actor, id, name) {
        this.actor = actor;
        this.id = id;
        this.name = name;
    }

    /** The behavior was added. */
    onCreate() {}
    /** Each tick, with its length in seconds. */
    onTick(dt) {}
    /** Each frame, with its length in seconds. */
    onFrame(dt) {}
    /** The actor started to overlap `other`, whose collider's layer was `layer`. Both are alive. */
    onTriggerEnter(other, layer) {}
    /** The actor stopped overlapping `other`. */
    onTriggerExit(other, layer) {}
    /** The actor's body began to touch `other`'s, whose body layer was `layer`. Both are alive. */
    onContactBegin(other, layer) {}
    /** The actor's body stopped touching `other`'s. */
    onContactEnd(other, layer) {}
    /** The actor, a scene, came to the top of the stack. `from` is the scene it covers or replaced, or 0 (null). */
    onSceneEnter(from) {}
    /** The actor, a scene, left the top of the stack. `to` is the scene now there, or 0 (null). */
    onSceneExit(to) {}
    /** The actor's 2D joint broke, pulled past its break force. `target` is what it held to, or 0 (null): the world. */
    onJointBreak(target) {}
    /** The behavior was removed or its actor is gone. `actor` may be dead from here. */
    onDestroy() {}

    /** Returns this behavior's parameter `key` as text, or "" if it doesn't have one. */
    getParam(key) { return wgf_behavior_get_param(behaviorHandle(this.actor), this.id, key); }
    /** Returns this behavior's parameter `key` as a number, or 0 if it doesn't have one or it isn't a number. */
    getParamNumber(key) { return wgf_behavior_get_param_number(behaviorHandle(this.actor), this.id, key); }
    /** Returns the actor this behavior's parameter `key` names ("@name"), or 0 (null) if it doesn't name one. */
    getParamActor(key) {
        return behaviorActor(wgf_behavior_get_param_actor(behaviorHandle(this.actor), this.id, key));
    }
    /** Returns whether this behavior has the parameter `key`. */
    hasParam(key) { return wgf_behavior_has_param(behaviorHandle(this.actor), this.id, key); }

    /** Creates a `type` for each behavior named `name`. A second call for a name replaces the first. */
    static register(name, type) {
        behaviorTypes.set(name, type);
        behaviorsOn();
    }

    /** Marks `name` as a tag: a behavior name with no class, which doesn't get an object or a warning. */
    static tag(name) {
        behaviorTags.add(name);
        behaviorsOn();
    }

    /** Returns the first behavior on `actor` named `name` (any name if omitted), or null. */
    static of(actor, name) {
        const list = behaviorLive.get(behaviorHandle(actor));
        if (!list) return null;
        for (const behavior of list) if (name === undefined || name === null || behavior.name === name) return behavior;
        return null;
    }

    /** Returns every behavior on `actor`, in the order added. */
    static all(actor) {
        return (behaviorLive.get(behaviorHandle(actor)) || []).slice();
    }

    /** Returns how many behaviors are live. */
    static count() {
        return behaviorOrder.length;
    }
}

function behaviorIsLive(behavior) {
    const list = behaviorLive.get(behaviorHandle(behavior.actor));
    return list !== undefined && list.includes(behavior);
}

function behaviorMake(actor, id) {
    if (!wgf_handle_is_alive(actor)) return; // gone again before this poll: its DESTROYED follows
    const name = wgf_actor_get_behavior_name(actor, id);
    if (name === "") return;
    const type = behaviorTypes.get(name);
    if (!type) {
        if (!behaviorUnknown.has(name) && !behaviorTags.has(name)) {
            behaviorUnknown.add(name);
            console.warn(`wgf: no behavior registered as "${name}" (Behavior.register, or Behavior.tag for a tag)`);
        }
        return;
    }
    const behavior = new type(behaviorActor(actor), id, name);
    let list = behaviorLive.get(actor);
    if (!list) behaviorLive.set(actor, list = []);
    list.push(behavior);
    behaviorOrder.push(behavior);
    behavior.onCreate();
}

function behaviorEnd(actor, id) {
    const list = behaviorLive.get(actor);
    if (!list) return;
    const at = list.findIndex((behavior) => behavior.id === id);
    if (at < 0) return;
    const behavior = list[at];
    list.splice(at, 1);
    if (list.length === 0) behaviorLive.delete(actor);
    behaviorOrder.splice(behaviorOrder.indexOf(behavior), 1);
    behavior.onDestroy();
}

// Notifies an actor's behaviors of one event. One destroyed by a behavior notified earlier is dropped.
// `other` reaches each as the behavior sees an actor.
function behaviorTell(actor, other, otherMustLive, tell) {
    const list = behaviorLive.get(actor);
    if (!list) return;
    const seen = behaviorActor(other);
    for (const behavior of list.slice()) {
        if (!behaviorIsLive(behavior) || !wgf_handle_is_alive(actor)) break;
        if (otherMustLive && !wgf_handle_is_alive(other)) break;
        tell(behavior, seen);
    }
}

// The ecs's events since the last poll: behaviors created, notified, and ended. The numbers are
// wgf_world_event_t's.
function behaviorPoll() {
    for (;;) {
        const count = wgf_world_pop_events(behaviorEvents);
        if (count === 0) break;
        for (let i = 0; i < count; i += 4) {
            const kind = behaviorEvents[i], actor = behaviorEvents[i + 1] >>> 0;
            const second = behaviorEvents[i + 2], layer = behaviorEvents[i + 3];
            const other = second >>> 0;
            if (kind === 1) behaviorMake(actor, second);
            else if (kind === 2) behaviorEnd(actor, second);
            else if (kind === 3) behaviorTell(actor, other, true, (b, o) => b.onTriggerEnter(o, layer));
            else if (kind === 4) behaviorTell(actor, other, true, (b, o) => b.onTriggerExit(o, layer));
            else if (kind === 5) behaviorTell(actor, other, true, (b, o) => b.onContactBegin(o, layer));
            else if (kind === 6) behaviorTell(actor, other, true, (b, o) => b.onContactEnd(o, layer));
            else if (kind === 7) behaviorTell(actor, other, false, (b, o) => b.onSceneEnter(o));
            else if (kind === 8) behaviorTell(actor, other, false, (b, o) => b.onSceneExit(o));
            else if (kind === 9) behaviorTell(actor, other, false, (b, o) => b.onJointBreak(o));
        }
    }
}

// The behaviors run, from the first registration: ticked while the game is suspended too, so
// those on actors that aren't suspendable tick on (app.js skips the game's own tick then).
function behaviorsOn() {
    if (behaviors === behaviorRun) return;
    behaviors = behaviorRun;
    wgf_loop_set_tick_while_suspended(true);
}

// Whether a behavior's actor is enabled and running, and everything above it.
function behaviorRuns(behavior) {
    const actor = behaviorHandle(behavior.actor);
    return wgf_actor_is_enabled_in_tree(actor) && !wgf_actor_is_paused_in_tree(actor);
}

// What the run calls (app.js's `behaviors`), once a behavior is registered.
const behaviorRun = {
    // Whether the game is suspended now, for any reason: the application's tick is skipped then.
    suspended() {
        return wgf_loop_is_suspended_now();
    },
    tick() {
        behaviorPoll();
        const dt = wgf_loop_get_tick_delta_time();
        for (const behavior of behaviorOrder.slice()) {
            if (behaviorIsLive(behavior) && behaviorRuns(behavior)) {
                behavior.onTick(dt);
            }
        }
    },
    frame() {
        behaviorPoll();
        const dt = wgf_loop_get_frame_delta_time();
        for (const behavior of behaviorOrder.slice()) {
            if (behaviorIsLive(behavior) && behaviorRuns(behavior)) {
                behavior.onFrame(dt);
            }
        }
    },
    end() {
        for (let i = behaviorOrder.length - 1; i >= 0; i--) behaviorOrder[i].onDestroy();
        behaviorOrder = [];
        behaviorLive.clear();
    },
};
