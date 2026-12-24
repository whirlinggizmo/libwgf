# libwgf's JS binding

libwgf from JavaScript and TypeScript in the browser: one ES module, `wgf.js`, and TypeScript's declarations beside it, `wgf.d.ts`, generated from libwgf's public headers (`tools/gen_binding.py`). It is the one way JS reaches libwgf's wasm host (`hosts/web/`), for an application written in JS or compiled to it from another language. Fifteen calls don't cross at all: the colors' and the trigonometry's are arithmetic on their arguments alone, which a call into wasm costs more than, so `wgf.js` works them itself, to the same bits as libwgf's C (`docs/BINDINGS.md`).

## Files

| | |
|---|---|
| `wgf.js`, `wgf.d.ts` | every exported C call under its C name, each header comment its JSDoc, and the enums; generated, never edited |
| `wgf-typed.js`, `wgf-typed.d.ts` | the typed layer: an object for each handle, its calls its methods (`actor.setPosition(...)`, `prefab.spawnAt(...)`), a create a static (`Texture.create(path)`), an actor's kind a subclass of `Actor` (`Sprite`), a component a facet (`actor.collider`), every other section a frozen namespace of functions (`Draw.text(...)`), each enum an object of its values (`KeyboardKey.SPACE`), each header's constants members of its type (`Color.RED`); in `wgf-typed.d.ts` each member's signature written out in the typed names, and each type starting at a `// type <Name>` line; generated (`tools/jstyped.py`) |
| `src/runtime.js` | how a call crosses into the host and back; placed at the top of `wgf.js` |
| `src/app.js` | `wgf_app_run` for JS, and the version check; placed in `wgf.js` after the runtime |
| `src/behavior.js` | the `Behavior` class, and its run; placed in `wgf.js` after `app.js`, and retained by a release copy only for an application that names `Behavior` |
| `src/typed.js` | the typed layer's core: the map from each handle to its object, its sweep, and how a handle parameter is read; placed at the top of `wgf-typed.js` |
| `src/wgf.d.ts` | the declarations of what `src/` writes by hand; placed in `wgf.d.ts` |
| `tests/types.ts` | what TypeScript must accept, and the mistakes it must catch (`tools/check_js_binding.py`) |
| `tests/input/` | a page of one UI text field, which the check's `input` step types into in a browser, as a person would |
| `tests/trim/` | an application the check's `trim` step trims the typed layer for, and what it must retain and leave out |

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
    Draw.text(null, "hello", 40, 40, 32, Color.DARKGRAY);
}
Window.setTitle("hello");
App.run(init, null, frame, null);
```

## The typed layer

An object for each handle, its calls its methods:

```js
import { Color, Component, Layer2d, Rng, Sprite, Texture } from "./wgf-typed.js";

const layer = Layer2d.create();                     // a create is a static, and returns the object
const ship = Sprite.create(Texture.create("ship.png"));
ship.setParent(layer);                              // a handle parameter accepts the object
ship.setName("ship");
ship.setPosition(100, 50, 0);                       // Actor's call, on a Sprite
ship.setTint(Color.RED);                            // Sprite's own
ship.addComponent(Component.COLLIDER);
ship.addComponent(Component.MOTION);
ship.collider.setRadius(8);                         // a component: a facet, ship.collider === ship.collider
ship.motion.setVelocity(1, 0, 0);
layer.findActor("ship") === ship;                   // one object a handle
Rng.GLOBAL.nextInt(0, 3);                           // a handle's constant is its object
```

- **A class per handle kind** (`Texture`, `Font`, `Sound`, `Voice`, `Prefab`, `SceneFile`, `Rng`, `Material`, `Tween`, ...), each extending `Handle`. A call that accepts the kind first is a method (`texture.getWidth()`); every other call of its section is a static (`Texture.create(path)`, `Font.getDefault()`). `handle` is the object's number, as `wgf.js` accepts it. `isAlive()` and `getKindName()` are every kind's.
- **An actor's kind is a subclass of `Actor`** (`Layer2d`, `Sprite`, `Camera2d`, `Text`, `Shape2d`, `Emitter2d`, `Camera3d`, `Layer3d`, `Light`, `Model`, `Shape3d`, `Emitter3d`, `SpriteBatch`, `TilemapLayer`), carrying its view's calls. An actor's object is made as its kind's class (`wgf_actor_get_kind`): `layer.findActor("ship")` is a `Sprite` for a sprite, and `instanceof` says so. A plain actor is an `Actor`.
- **A component is a facet**, an object of its calls reached by a getter every actor has, named for it: `arcade2d`, `arcade3d`, `behaviors` (an actor's behavior component, `wgf_behavior_*`), `body2d`, `body3d`, `bounds`, `collider`, `fly`, `follow`, `joint2d`, `lifetime`, `motion`, `pointer`, `scene`, `vehicle`. It is made the first time it is read and kept, so it is the same object each time. `facet.actor` is its actor. A component's statics stay its class's (`Scene.create()`, `Pointer.getHovered()`).
- **Every other section** is a frozen namespace of functions (`Draw`, `Window`, `Ui`, `App`, `Input`, `Log`, `Color`), each the raw function itself where a handle doesn't cross, so it costs what the raw call costs.
- **One object a handle.** A handle crossing out of a call is its object, the same object every time, and 0 is `null`. A handle parameter accepts the object or `null`, and a handle's number too. A number from an array a bulk call filled (`Actor.findWithComponent`), an event, or `wgf.js` becomes its object by `from`: `Actor.from(found[i])`, `Texture.from(n)`, or `Handle.from(n)` for any kind, made as its kind's class. Arrays hold numbers, in and out, as C's do: `vehicle.setWheels(wheels.map((wheel) => wheel.handle))`.
- **The objects of dead handles are dropped.** A destroy or a release through the layer drops its object once the handle is dead. An actor destroyed with its parent, or a resource its owner released, is dropped by a sweep, each time the objects the layer holds double past 1,024 (`getHeldObjectCount()`). A handle is generational, so a dropped object's number never names a new thing, and an object kept after its thing is gone is refused by every call, as its handle is.
- **What a call costs.** A method reads `this.handle` and makes the raw call; a handle parameter is read with a type check; a returned handle is one map lookup, and an object made the first time. A call doesn't allocate anything. Under node the difference from the raw call is within a nanosecond.
- In TypeScript a handle parameter is its class or `null`, a returned handle its class or `null`, and an array of handles `number[]` or a `Uint32Array`. A view's create returns its class (`Sprite.create(...)` is a `Sprite | null`). A vector is a `Vec2`, `Vec3`, or `Vec4`, and a color a `Color`, each declared in `wgf-typed.d.ts`. Its docs name the typed layer's members and types, not C's (`App.run`, not `wgf_app_run`), and a call returning a handle says null where the header says 0.

`sceneFile.spawnPrefab(name, parent, x?, y?, z?, angle?)` finds the prefab and spawns it, placed when a place is given: it looks the prefab up on every call, so a hot path finds it once (`sceneFile.findPrefab(name)`) and keeps it. A header's constants are members of its type, less `WGF_<SECTION>_`: a number as its value (`Log.FORMAT_MAX`), and a constant that C defines as a call as a getter that makes the call each time it is read (`Color.RED`, `wgf_color_get(WGF_COLOR_STOCK_RED)`), a handle's its object (`Rng.GLOBAL`). In `wgf.js` a number is a constant under its C name (`WGF_LOG_FORMAT_MAX`), and a call's constant is the call itself.

## Behaviors

A behavior is the application's code on an actor: a class extending `Behavior`, registered by the name an actor's behavior has (`actor.addBehavior`, or a scene file's `behavior name=...` line). `wgf.js` and `wgf-typed.js` both export it.

```js
import { ActorDestroy, Behavior } from "./wgf-typed.js";

class Patrol extends Behavior {
    onCreate() { this.right = this.getParamNumber("right"); }
    onTick(dt) { if (this.actor.getPosition().x > this.right) this.actor.motion.setVelocity(-100, 0, 0); }
    onTriggerEnter(other, layer) { other.destroy(ActorDestroy.DESTROY_CHILDREN); }
}
Behavior.register("Patrol", Patrol);
```

- **A behavior sees actors as the typed layer's objects** once `wgf-typed.js` is loaded: `this.actor`, the `other` of a trigger or a contact, a scene's `from` and `to`, and `getParamActor`, with 0 as `null`. On `wgf.js` alone each is its handle. `Behavior.of` and `Behavior.all` accept either.

- **The run creates one object for each behavior**, before the next tick or frame, and calls `onCreate`. It is never created inside the call that added it, so `Behavior.of(actor, "Patrol")` is null until then.
- **Each tick and frame** it calls `onTick(dt)` and `onFrame(dt)` before the application's own, skipping a behavior whose actor is paused (a scene under the top one) or disabled. A behavior can't enable its own actor again, as it isn't called: something else does.
- **Events reach the actor's behaviors:** `onTriggerEnter` and `onTriggerExit` (colliders), `onContactBegin` and `onContactEnd` (bodies), `onSceneEnter` and `onSceneExit` (scenes), `onJointBreak` (2D joints).
- **`onDestroy`** is called when the behavior is removed, its actor is destroyed, or the run ends.
- **A tag** is a behavior name without a class (`Behavior.tag("Bullet")`): an object isn't created and a warning isn't logged. A name that isn't registered or tagged is logged once.
- **The run consumes the world's events** (`wgf_world_pop_events`) from the first `register` or `tag` on. An application with behaviors doesn't consume them itself. An application without any still can.

## Minifying

Everything the binding sends across a module boundary is a quoted key (`host["_wgf_..."]`, `into["x"]`), so a minifier that mangles property names leaves it alone. Two rules for an application's own code, as wgrender-c measured them for this binding's original: keep `wgf_` out of a mangling pattern (the calls are module exports, which a namespace import reads by name), and read vectors into an array if the application's own `x`, `y`, `z` get mangled.

## Release

A full host and the whole `wgf.js` are for development. A release ships a host trimmed to the calls its application makes, and the binding trimmed to the same: a game's export does it (`wgf export`), and so does a JS example's release build (`tools/webhost.py`'s `build_js_example`).

- `wgf.js` retains the calls and enums the application's modules name (`tools/jsbinding.py`'s `trim`, by the `// wgf: ` sections), without its comments.
- `wgf-typed.js` retains what the application can reach (`trim_typed`). It retains each class the application can hold an object of: one it names, one a retained call returns, every actor's kind once it holds an actor, and a facet once it reads its getter. Of those it retains each method the application names anywhere (`.setPosition(`), and each static, namespace function, and enum value it names after its type (`Texture.create`, `Draw.text`).
- The host retains every raw call those reach.

What the binding costs, in time and in bytes, is measured: `tools/bench/measure_calls.py`, and the binding's share in `docs/benchmarks.md`.
