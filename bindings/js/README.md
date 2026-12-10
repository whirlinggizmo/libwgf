# libwgf's JS binding

libwgf from JavaScript and TypeScript in the browser: one ES module, `wgf.js`, and TypeScript's declarations beside it, `wgf.d.ts`, generated from libwgf's public headers (`tools/gen_binding.py`). It is the one way JS reaches libwgf's wasm host (`hosts/web/`), for an application written in JS or compiled to it from another language. Fifteen calls don't cross at all: the colors' and the trigonometry's are arithmetic on their arguments alone, which a call into wasm costs more than, so `wgf.js` works them itself, to the same bits as libwgf's C (`docs/BINDINGS.md`).

## Files

| | |
|---|---|
| `wgf.js`, `wgf.d.ts` | every exported C call under its C name, each header comment its JSDoc, and the enums; generated, never edited |
| `wgf-typed.js`, `wgf-typed.d.ts` | the typed layer: the same calls by type and member (`Actor.setPosition(actor, ...)`, `Prefab.spawnAt(prefab, ...)`, `World.popEvents(...)`), each type a frozen namespace of `wgf.js`'s own functions -- without wrappers, so a call doesn't allocate -- each handle kind its branded type (`Actor`, `Prefab`), each enum an object of its values (`KeyboardKey.SPACE`), each header's constants members of its type (`Color.RED`), and `SceneFile.spawnPrefab`; in `wgf-typed.d.ts` each member's signature written out in the typed names (`bindKey: (action: string \| null, key: KeyboardKey) => boolean`), and each type starting at a `// type <Name>` line; generated |
| `src/runtime.js` | how a call crosses into the host and back; placed at the top of `wgf.js` |
| `src/app.js` | `wgf_app_run` for JS, and the version check; placed in `wgf.js` after the runtime |
| `src/behavior.js` | the `Behavior` class, and its run; placed in `wgf.js` after `app.js`, and retained by a release copy only for an application that names `Behavior` |
| `src/wgf.d.ts` | the declarations of what `src/` writes by hand; placed in `wgf.d.ts` |
| `tests/types.ts` | what TypeScript must accept, and the mistakes it must catch (`tools/check_js_binding.py`) |
| `tests/input/` | a page of one UI text field, which the check's `input` step types into in a browser, as a person would |

The examples are `examples/js/`: `hello` (the C `app-hello`, call for call, on the typed layer), and eight topics. The games (`games/`) are JS too.

## Use

```js
import createWgfHost from "./wgf-host.js";   // the host: tools/build_host.py, wgf.js beside it
import * as wgf from "./wgf.js";

wgf.attach(await createWgfHost({ canvas: document.getElementById("canvas") }));

let white = 0;
function init() {
    white = wgf.wgf_color_get(wgf.WGF_COLOR_STOCK_RAYWHITE);
    wgf.wgf_render_set_clear_color(white);
}
function frame() {
    wgf.wgf_draw_text(0, "hello", 40, 40, 32, wgf.wgf_color_get(wgf.WGF_COLOR_STOCK_DARKGRAY));
}

wgf.wgf_window_set_title("hello");
wgf.wgf_app_run(init, null, frame, null);
```

`attach` comes first: a call before it throws, naming the call. `wgf_app_run(init, tick, frame, shutdown)` accepts JS functions, any of them null; it checks the host is the libwgf the binding was generated from (`BUILT_VERSION`, major and minor) and refuses another, reporting why. A throw out of a callback is logged and ends the run.

How each kind of value crosses -- text, arrays and typed arrays, bytes, vectors filled into the caller's object or array -- is [docs/BINDINGS.md](../../docs/BINDINGS.md)'s, as is how a handle kind is typed in TypeScript.

Or the same through the typed layer:

```js
import createWgfHost from "./wgf-host.js";
import { App, Color, Draw, Render, Window, attach } from "./wgf-typed.js";

attach(await createWgfHost({ canvas: document.getElementById("canvas") }));
function init() {
    Render.setClearColor(Color.RAYWHITE);
}
function frame() {
    Draw.text(0, "hello", 40, 40, 32, Color.DARKGRAY);
}
Window.setTitle("hello");
App.run(init, null, frame, null);
```

Each member is the raw call itself, so it accepts what the raw call accepts, its handle first (`Actor.setPosition(actor, 1, 2, 3)`), and costs what it costs. In TypeScript an `Actor` can't go where a `Prefab` does. `SceneFile.spawnPrefab(sceneFile, name, parent, x?, y?, z?, angle?)` finds the prefab and spawns it, placed when a place is given: it looks the prefab up on every call, so a hot path finds it once (`SceneFile.findPrefab`) and keeps the handle. A header's constants are members of its type, less `WGF_<SECTION>_`: a number as its value (`Log.FORMAT_MAX`), and a constant that C defines as a call as a getter that makes the call each time it is read (`Color.RED`, `wgf_color_get(WGF_COLOR_STOCK_RED)`). In `wgf.js` a number is a constant under its C name (`WGF_LOG_FORMAT_MAX`), and a call's constant is the call itself. A trimmed export retains the members an application names (`Type.member`), and the calls they reach.

## Behaviors

A behavior is the application's code on an actor: a class extending `Behavior`, registered by the name an actor's behavior has (`Actor.addBehavior`, or a scene file's `behavior name=...` line). `wgf.js` and `wgf-typed.js` both export it.

```js
import { Actor, Behavior, Motion } from "./wgf-typed.js";

class Patrol extends Behavior {
    onCreate() { this.right = this.getParamNumber("right"); }
    onTick(dt) { if (Actor.getPosition(this.actor).x > this.right) Motion.setVelocity(this.actor, -100, 0, 0); }
    onTriggerEnter(other, layer) { Actor.destroy(other); }
}
Behavior.register("Patrol", Patrol);
```

- **The run creates one object for each behavior**, before the next tick or frame, and calls `onCreate`. It is never created inside the call that added it, so `Behavior.of(actor, "Patrol")` is null until then.
- **Each tick and frame** it calls `onTick(dt)` and `onFrame(dt)` before the application's own, skipping a behavior whose actor is frozen (a scene under the top one).
- **Events reach the actor's behaviors:** `onTriggerEnter` and `onTriggerExit` (colliders), `onContactBegin` and `onContactEnd` (bodies), `onSceneEnter` and `onSceneExit` (scenes), `onJointBreak` (2D joints).
- **`onDestroy`** is called when the behavior is removed, its actor is destroyed, or the run ends.
- **A tag** is a behavior name without a class (`Behavior.tag("Bullet")`): an object isn't created and a warning isn't logged. A name that isn't registered or tagged is logged once.
- **The run consumes the world's events** (`wgf_world_pop_events`) from the first `register` or `tag` on. An application with behaviors doesn't consume them itself. An application without any still can.

## Minifying

Everything the binding sends across a module boundary is a quoted key (`host["_wgf_..."]`, `into["x"]`), so a minifier that mangles property names leaves it alone. Two rules for an application's own code, as wgrender-c measured them for this binding's original: keep `wgf_` out of a mangling pattern (the calls are module exports, which a namespace import reads by name), and read vectors into an array if the application's own `x`, `y`, `z` get mangled.

## Release

A full host and the whole `wgf.js` are for development. A release ships a host trimmed to the calls its application makes, and `wgf.js` trimmed to the same (`tools/jsbinding.py`'s `trim`, which retains whole sections, each marked `// wgf: `, and drops the comments): a game's export does it (`wgf export`), and a JS example's release build reads the calls and enums its modules name (`tools/webhost.py`'s `build_js_example`). What the binding costs, in time and in bytes, is measured: `tools/bench/measure_calls.py`, and the binding's share in `docs/benchmarks.md`.
