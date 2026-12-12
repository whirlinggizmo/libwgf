// The declarations of what is written by hand (runtime.js, app.js, behavior.js): tools/gen_binding.py
// places them in wgf.d.ts, before the generated ones.

/** The Emscripten module createWgfHost() resolves to: libwgf's web host. */
export interface WgfHost { readonly [name: string]: unknown }

/** Pass the binding its host: the module createWgfHost() resolved to. */
export declare function attach(module: WgfHost): void;

/** Whether attach() has been passed a host. */
export declare function isAttached(): boolean;

/**
 * Whether the host is the libwgf this binding was generated from, major and minor; a
 * patch apart is compatible. False reports why on the console.
 */
export declare function matchesHost(): boolean;

/**
 * Open the window and run, calling `init` once, `tick` at the tick rate (wgf_loop.h),
 * `frame` every frame, and `shutdown` after the last; any may be null. False when the
 * host is another major or minor version than the binding (reported on the console), or C
 * refuses (a run already going). On the web, and under node, it returns at once and the browser or node runs
 * the frames. A throw out of a callback is logged and ends the run.
 */
export declare function wgf_app_run(init: (() => void) | null, tick: (() => void) | null,
                                    frame: (() => void) | null, shutdown: (() => void) | null): boolean;

/**
 * Start a run whose frames the application steps (wgf_app_step), in a headless host alone, with the
 * same callbacks as wgf_app_run. False when the host is another major or minor version than the
 * binding (reported on the console), or C refuses (a run already going, or a host with a window).
 */
export declare function wgf_app_start(init: (() => void) | null, tick: (() => void) | null,
                                      frame: (() => void) | null, shutdown: (() => void) | null): boolean;

/**
 * A behavior: the application's code on an actor. Extend it, and register the class by name:
 *
 *     class Rock extends Behavior {
 *         onTick(dt: number) { this.actor.motion.setVelocity(...); }
 *     }
 *     Behavior.register("Rock", Rock);
 *
 * An actor receives a behavior from wgf_actor_add_behavior (the typed layer's actor.addBehavior) or a
 * scene file's `behavior name=...` line. The run creates one object for each, before the next tick or
 * frame, and calls what the class overrides:
 *
 * - `onCreate` once, before the next tick or frame, never inside the call that added it.
 * - `onTick` and `onFrame` before the application's own, skipped while the actor is frozen.
 * - `onTriggerEnter` and `onTriggerExit` for its actor's collider.
 * - `onContactBegin` and `onContactEnd` for its actor's body.
 * - `onSceneEnter` and `onSceneExit` when its actor is a scene.
 * - `onJointBreak` when its actor's 2D joint breaks.
 * - `onDestroy` when the behavior is removed, its actor is destroyed, or the run ends.
 *
 * `actor`, and an actor an event names, is the typed layer's object when wgf-typed.js is loaded, and
 * its handle otherwise (0 is null on the typed layer). The run consumes the ecs's events itself
 * (wgf_world_pop_events) from the first `register` or `tag` on. An application with behaviors doesn't consume them too. A class with its own constructor
 * passes its arguments on: `constructor(...args: [wgf_actor_t, number, string]) { super(...args); }`.
 */
export declare class Behavior {
    constructor(actor: wgf_actor_t, id: number, name: string);
    /** The actor this behavior is on. */
    readonly actor: wgf_actor_t;
    /** Its id among the actor's behaviors, for the wgf_behavior_* calls. */
    readonly id: number;
    /** The name it was created for. */
    readonly name: string;
    /** The behavior was added. */
    onCreate(): void;
    /** Each tick, with its length in seconds. */
    onTick(dt: number): void;
    /** Each frame, with its length in seconds. */
    onFrame(dt: number): void;
    /** The actor started to overlap `other`, whose collider's layer was `layer`. Both are alive. */
    onTriggerEnter(other: wgf_actor_t, layer: number): void;
    /** The actor stopped overlapping `other`. */
    onTriggerExit(other: wgf_actor_t, layer: number): void;
    /** The actor's body began to touch `other`'s, whose body layer was `layer`. Both are alive. */
    onContactBegin(other: wgf_actor_t, layer: number): void;
    /** The actor's body stopped touching `other`'s. */
    onContactEnd(other: wgf_actor_t, layer: number): void;
    /** The actor, a scene, came to the top of the stack. `from` is the scene it covers or replaced, or 0. */
    onSceneEnter(from: wgf_actor_t | 0): void;
    /** The actor, a scene, left the top of the stack. `to` is the scene now there, or 0. */
    onSceneExit(to: wgf_actor_t | 0): void;
    /** The actor's 2D joint broke, pulled past its break force. `target` is what it held to, or 0 for the world. */
    onJointBreak(target: wgf_actor_t | 0): void;
    /** The behavior was removed or its actor is gone. `actor` may be dead from here. */
    onDestroy(): void;
    /** Returns this behavior's parameter `key` as text, or "" if it doesn't have one. */
    getParam(key: string): string;
    /** Returns this behavior's parameter `key` as a number, or 0 if it doesn't have one or it isn't a number. */
    getParamNumber(key: string): number;
    /** Returns the actor this behavior's parameter `key` names ("@name"), or 0 if it doesn't name one. */
    getParamActor(key: string): wgf_actor_t;
    /** Returns whether this behavior has the parameter `key`. */
    hasParam(key: string): boolean;
    /** Creates a `type` for each behavior named `name`. A second call for a name replaces the first. */
    static register(name: string, type: new (actor: wgf_actor_t, id: number, name: string) => Behavior): void;
    /** Marks `name` as a tag: a behavior name with no class, which doesn't receive an object or a warning. */
    static tag(name: string): void;
    /** Returns the first behavior on `actor` named `name` (any name if omitted), or null. */
    static of<T extends Behavior = Behavior>(actor: wgf_actor_t | 0, name?: string | null): T | null;
    /** Returns every behavior on `actor`, in the order added. */
    static all(actor: wgf_actor_t | 0): Behavior[];
    /** Returns how many behaviors are live. */
    static count(): number;
}

/** The typed layer's: makes `wrap` what a behavior sees an actor's handle as (its object; null for 0). */
export declare function wrapBehaviorActors(wrap: (handle: wgf_actor_t) => unknown): void;
