# How a binding maps libwgf

The rules a binding follows to carry libwgf's C calls into another language, stated here only (CONVENTIONS.md, "Bindings"). libwgf has one binding of its own, generated from the headers by `tools/gen_binding.py`:

- **The JS binding** (`bindings/js/`): an ES module, `wgf.js`, with TypeScript's declarations beside it, `wgf.d.ts`, and its typed layer, `wgf-typed.js` and `wgf-typed.d.ts`. It is the one way JS reaches the wasm host, libwgf linked for the web without a `main` (`hosts/web/`), for an application written in JS or TypeScript, or compiled to JS from another language.

A binding for another language lives in a repository of its own, and libwgf doesn't know about it: it is generated from `bindings/libwgf-api.json`, the API as JSON (`tools/apijson.py` states what is in it), written by `tools/gen_binding.py` beside the JS binding and staged at the top of libwgf's staged tree (`$WGF_HOME/libwgf-api.json`; BUILDING.md, "What staging makes"), with the page a web application is shown in (`web/page.html`, from `examples/c/wgf_page.html`), the JS binding (`js/`), and each web variant's host (`lib/wasm32/<variant>/`), for a language that compiles to JS. The file contains what this file's "What a binding receives" names, and for a binding that compiles C the static inline functions and function-like macros too, each marked; each type as spelled and through every typedef, each doc comment, the order each header declares its functions and enums in, libwgf's version, and the headers' digest; its `format` is raised when a field changes meaning or goes, so a binding can refuse one it doesn't read; and `api_digest`, which a binding compares with the staged one to confirm it was generated from this API. For an index for agents in the binding's own names (an `llms.txt`, as `tools/llms.py` writes the JS binding's and C's), the file states what every such index shares: each header's `group` (what a game does with it) and `purpose` (a line), and `index`, the groups in order and a handful of worked lines, each call in them by its C name in backticks, which the binding replaces with its own; a line's example is a C example's name, for the binding's author: the libwgf example that shows the line, to port. A binding's index links an example only where it is the binding's own, a file of its own that makes the line's first call, and doesn't link one otherwise. A binding's user requires only the binding's docs and examples: what libwgf states is included in them, not linked. None of it is in `api_digest`. The guides to libwgf's file formats, which a game in any language writes, are staged beside it for such a binding's own guides: `$WGF_HOME/docs/scene-files.md` and `autopilot-files.md`, cut from BUILDING.md at staging, so they are the pinned libwgf's.

How each piece works is ARCHITECTURE.md's ("The bindings"); why, HISTORY.md's.

## What a binding receives

- Only exported functions (`WGF_API`), enums, and constants. A macro or a `static inline` function in a header only renames or wraps exported ones, so a binding doesn't require any of them; libwgf's math is header-only, and a binding has its own.
- **A constant** is a header's `#define` of a number, or of a public call with numbers and enum values for its arguments (`WGF_COLOR_RED`, `wgf_color_get(WGF_COLOR_STOCK_RED)`). `libwgf-api.json` states each by its meaning, so a binding doesn't parse C. Its `constants` lists each, in the headers' order:

  ```json
  {"name": "WGF_LOG_FORMAT_MAX", "type": "int", "value": 2048, "header": "libwgf/core/include/wgf_log.h"}
  {"name": "WGF_COLOR_RED", "type": "wgf_color_t", "call": "wgf_color_get", "args": ["WGF_COLOR_STOCK_RED"],
   "header": "libwgf/gfx/include/wgf_color.h"}
  ```

  - `name` is the C name, and `header` the header that defines it.
  - A number has `value`, a JSON number, and `type`: `int`, `unsigned int`, `float`, or `double`, as C reads the literal.
  - A call has `call`, an exported function's name, and `args`, its arguments in order. Each argument is a JSON number, or a string naming a value of the enum its parameter accepts (in `enums`). `type` is the call's result, as the header spells it (`wgf_color_t`, a handle kind's `wgf_<kind>_t`). A binding binds it as the call made each time it is read, not as a value computed once, since the call may require the host.
  - A `#define` that isn't a constant isn't listed: the log macros' machinery (`WGF_LOG_VFORMAT`, `WGF_LOG_FILE`), which a binding that compiles C reaches through the macros (`NOT_CONSTANTS` in `tools/apijson.py`, each with its reason). `tools/gen_binding.py` refuses a `#define` of any other shape, naming it, so a new shape is decided, not dropped.
- Every parameter and result is one of the hard rule's kinds (CONVENTIONS.md, "Public API"): a handle, a number, a bool, an enum, text, a math value returned, a byte span, or a caller-owned array with its count. Each maps as one rule below, so a new call doesn't require hand work.

## One name per C call

- Every exported call is exactly one member of the binding's API, or is listed, with its reason, as left to the binding's runtime (`wgf_app_run`, whose callbacks are C function pointers).
- A member calls exactly one C function, and never reaches C by a second path that skips a check.
- **On the web, a call that is arithmetic on its arguments alone is worked by the JS binding itself**, where a crossing into wasm costs more than the work: the colors' calls and the trigonometry (`LOCAL` in `tools/jsbinding.py`, each with its reason). Its `wgf.js` function is written by hand in `bindings/js/src/local.js` to the same bits as C's (rounding to a 32-bit float wherever C's float arithmetic does, the trigonometry's polynomials in double), so every application on the binding shares the one path, and a trimmed host doesn't link any of their C. `tools/check_js_binding.py`'s `local` step checks every one against the host's C (every stock color, colors created and lerped over a grid, the trigonometry's sweep to `wgf_math_test`'s hash, and its edges).
- So each call's documentation, its "false for ..." sentence included, has one home.
- Names: in JS, a call retains its C name (`wgf_actor_set_position`), its header comment its JSDoc, so the header is the documentation for both. In the typed layer, a member is its C name less its prefix and its type's name, in camel case (`wgf_actor_set_position` is `Actor`'s `setPosition`, `actor.setPosition(...)`).

## Where a call goes

- **In JS**, every call is a function of the one module, and every enum value a constant of it (`WGF_KEY_UP`). In TypeScript a handle kind is a branded number of its own (`wgf_texture_t`, so a texture is not an actor, and a plain number isn't either; 0, none, is any kind), an enum the union of its values, and a returned vector `wgf_vec2_t`, `wgf_vec3_t`, or `wgf_vec4_t`.
- **The typed layer** (`wgf-typed.js`, written by `tools/jstyped.py`) is an object for each handle, its calls its methods (bindings/js/README.md):
  - **A handle kind** (`wgf_<kind>_t`) is a class extending `Handle` (`Texture`, `Actor`). A call named for the kind that accepts it first is a method (`texture.getWidth()`, `wgf_texture_get_width`), and any other call of its section a static (`Texture.create(path)`, a create or a lookup that returns one). The object holds its handle's number as `handle`. `Handle`'s methods are every kind's: `isAlive()` (`wgf_handle_is_alive`) is what code that expects a handle may be dead queries first. A member's name is always its C name's (`sceneFile.findPrefab("bullet")`, `wgf_scene_file_find_prefab`); a type's sugar over its calls is written in the generator (`sceneFile.spawnPrefab(name, parent, x?, y?, z?, angle?)`).
  - **One object a handle.** A handle crossing out of a call is its object, the same one each time (`layer.findActor("ship") === ship`), and 0 is null. A handle parameter accepts the object or null, or a handle's number, as an array a bulk call fills or an event holds it; `<Kind>.from(number)` returns a number's object (`Actor.from(found[i])`), and `Handle.from(number)` one of any kind, made as its kind's class. Handles are generational, so the object of a destroyed handle never answers for a new one. Arrays hold handles' numbers, in and out, as C's do.
  - **An actor's kind** (`wgf_actor_kind_t`, but PLAIN) is a subclass of `Actor` carrying its view's calls (`Sprite`, `Layer2d`, `Camera3d`): an actor's object is made as its kind's class (`wgf_actor_get_kind`), so a sprite has `setTexture` beside `setPosition`, and its view's create is the subclass's static (`Sprite.create(texture)`). A method of such a view never has the name of one of Actor's from another C call, which it would hide (`Layer2d.find`, a lookup by name, beside `Actor.find`, a child's path, before it became `findActor`). `tools/gen_binding.py` refuses one, naming both calls (`Binding.hidden_members`, `tools/mapping.py`), and the C call is renamed.
  - **A component** -- any other section over Actor, every call of it accepting an actor first -- is a facet: an object of its calls, reached by a getter on every actor named for it in camel case (`ship.collider.setRadius(8)`, `ship.body2d.setVelocity(1, 0)`, `actor.scene.getLayer(0)`), made the first time it is read and kept, so `ship.collider === ship.collider`. An actor's behavior component (`wgf_behavior_*`) is `behaviors` (`FACET_NAMES`). A facet's calls pass its actor's handle; its statics stay its class's (`Scene.create()`). A getter never has the name of an actor's method or of what an object has of its own (`handle`): `tools/gen_binding.py` refuses one (`Binding.clashes`).
  - **Any other call** is a member of its header's section, a frozen namespace of functions (`Draw.text`, `Ui.button`), the raw function itself where a handle doesn't cross; a call accepting any handle (`wgf_handle_t`) stays one (`Resource.release(texture)`).
  - **A section named like a runtime type** receives another name, listed with its reason in the generator's model (`TYPE_NAMES`, `tools/mapping.py`): `wgf_behavior_*`, an actor's behaviors' calls, is `BehaviorComponent`, since `Behavior` is the runtime's base class for a game's behaviors (SPEC's name), which reaches its own parameters through it (`getParamNumber("size")`).
  - **An enum** is an object of its values, less their shared prefix (`ActorKind.LAYER2D`; a value that would start with a digit retains the prefix's last word: `KEY_0`).
  - **A constant** is a member of its header's type, less `WGF_<SECTION>_`: a number its value (`Log.FORMAT_MAX`), a call a getter that makes it each time it is read (`Color.RED`), a handle its object (`Rng.GLOBAL.nextInt(0, 3)`); on a class, a static. In `wgf.js` a number is a constant under its C name (`WGF_LOG_FORMAT_MAX`), and a call's constant is the call itself.

## How values cross

On the web the JS binding does the crossing.

- **Flags:** an enum whose values are combined with or is named `*_flag_t` (`wgf_window_flag_t`, `wgf_asset_ensure_flag_t`), each value 0 or one bit, and `libwgf-api.json` states `"flags": true` for it. The calls that accept them accept an unsigned int, so a binding whose enums are typed emits such an enum as values that combine without a cast, in its own idiom. A mask of layers (a collider's, a body's) is an int the game defines, not an enum.
- **Numbers, bools, enums, handles, colors:** as they are. A color is its 32 bits as an int. In JS a `uint32_t` (a handle, a color) comes back unsigned, so it equals the constant it was created from.
- **Text in** is copied for the call onto the wasm stack, released as the call returns. Null passes as `NULL`, which some calls distinguish from "".
- **Text out** is copied as it returns. C's text is valid only until it changes, so a binding never retains the pointer.
- **A returned math value** comes back as the binding's own vector type. Its getter accepts one to fill (`getPosition(into)`: an object, filled by `x`, `y`, `z`, or an array or typed array, filled by index), so a loop calling it doesn't allocate any. It comes through one result slot, `_malloc`'d once and read out at once.
- **A byte span in** is copied for the call (a `Uint8Array` or `ArrayBuffer`); **out** (`_get_data` beside `_get_data_size`) is copied out whole as the call returns (a `Uint8Array`).
- **A caller-owned array** is an array or a typed array, its length the count. It is copied into a slot of its own (a call's first array slot 0, its second slot 1), each `_malloc`'d once and grown when too small, and an array C fills is copied back before the call returns. Handles and colors (`wgf_color_t`) cross unsigned, as JS stores them (a `Uint32Array`); ints signed. A null array passes as NULL with a count of 0, which only a call whose header allows it accepts.

## The web host

- **Values don't pile up on the wasm stack.** A string is on the stack for its call alone; vectors and arrays use the slots. An arena retained for a whole frame overflowed the 64 KB stack at 5,000 vector getters (wgrender-c, 2026-10-02).
- **Never retain a heap view.** The host grows its memory, which replaces its views; every read names `HEAPF32` (or the rest) where it reads.
- **Every name into another module is a quoted key** -- the JS binding's into the host (`host["_wgf_node_set_position"]`, `host["HEAPF32"]`) and into an object a caller passed (`into["x"]`) -- so a minifier can't rename it. A call before the host is attached reports it, naming the call.
- **The full host** exports every call (`hosts/web/exports.json`, which the generator writes from the headers), with the whole JS binding beside it, for development; a web variant stages it (`lib/wasm32/<variant>/` in libwgf's staged tree, the binding in `js/`). A game's export links a trimmed one, exporting only what its application calls, and the JS binding beside it is trimmed to the same calls (`tools/jsbinding.py`). Either retains what the binding's run requires: `wgf_app_run`, `wgf_app_quit`, the version's major and minor, `_malloc`, and `_free`.

## A language that compiles to JS

An application compiled to JS from another language runs on the web host through the JS binding, and can't link libwgf itself, so libwgf links its host for it: the staged trim step, `$WGF_HOME/tools/trim_host.py --exports calls.json --out DIR [--variant release]`, links a host from `lib/wasm32/<variant>/libwgf.a` with only the calls `calls.json` lists (`{"exports": [C names], "constants": [enums the application reads, optional]}`) and what the binding always requires, and writes `wgf.js` trimmed to the same calls (and those enums, or every enum), minified in a release: what `wgf export` does for a JS game, the same link and the same trim (`tools/hostlink.py`). The binding locates the calls in its application, the way its compiler leaves them; the typed layer isn't written. It requires the Emscripten libwgf is built with (`cmake/emscripten-version.txt`): where there isn't one, or another version, it exits 3, and the application ships the full host and the whole binding. It is Python because Emscripten is: a machine that can link a host has it (CONVENTIONS.md, "Tooling").

## The runtime

- **One run, the one callback.** `wgf_app_run(init, tick, frame, shutdown)`, the JS binding's, which accepts JS functions, installs four trampolines in C once (four `addFunction`s); each reads the handler it dispatches to when it fires, so a handler set later is the one that runs, and the wasm table doesn't gain any more entries. Each trampoline restores the wasm stack when its handler ends.
- **A throw stops at the trampoline.** Unwinding through C would leave libwgf mid-call, so the trampoline catches, logs the error and its stack, and ends the run.
- **No callback otherwise: polled events.** What C reports (a behavior added to an actor, its actor's triggers, its end) an application receives in bulk each tick and frame (`wgf_world_pop_events`). The runtime dispatches them to the behaviors registered by their name (`Behavior.register`), from the first behavior an application registers (`bindings/js/src/behavior.js`), so an application without one can still receive the events itself.
- **Version stamps.** The binding stores the version and a digest of the headers it was generated from (`BUILT_VERSION` in `wgf.js`). The run checks the host's version first and refuses another major or minor (a patch apart is compatible), since a page's host, binding, and application are cached apart and a returning visit can pair an old one with a new one.

## Checks

`tools/check_js_binding.py` runs them all, each step skipped, and reported, where this machine can't:

- **generated:** `tools/gen_binding.py --check` -- a generated file isn't stale against the headers.
- **types:** the declarations under TypeScript `--strict` (`bindings/js/tests/types.ts`): what an application should write compiles, and each mistake marked as one is caught.
- **local:** the calls the binding implements itself, checked against the staged full host's C under node.
- **examples:** each JS example (`examples/js/<name>/`) in a browser, flown by its autopilot to a PASS: hello and the topics. The games (`games/`) are `tools/check_games.py`'s.
- **input:** the page's input, delivered by a browser as a player's.
- **The reach:** the feature test (`bindings/js/tests/feature-test/`, `tools/check_features.py`) calls every exported call, under node and in a browser, and fails naming any it never made.
- **The cost:** `tools/bench/measure_calls.py` times a call from JS through the JS binding, and the size table shows the binding's share of each application (`docs/benchmarks.md`).
