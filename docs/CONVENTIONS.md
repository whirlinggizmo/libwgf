# libwgf conventions

The rules for changing libwgf: layout, naming, the public API, builds, dependencies, tools, and docs. For developers and agents. This file states current rules only; why each is so is in [HISTORY.md](HISTORY.md). libwgf follows libwgt's conventions (its `docs/CONVENTIONS.md`) except where HISTORY.md records a decision otherwise; this file is libwgf's own statement of them, and the one to follow.

## Layout

```
libwgf/
  CMakeLists.txt  CMakePresets.json  VERSION
  README.md  AGENTS.md  BUILDING.md  LICENSE  THIRD_PARTY_NOTICES.md
  wgf             the command-line tool's launcher (tools/wgf/)
  include/        wgf_api.h, the export macro every public header uses
  libwgf/         the library, a directory a layer:
    math/ core/ platform/ net/ asset/ gfx/ audio/    the layers
    ecs/ physics2d/ physics3d/ ui/              the optional modules
    app/                                        the runtime
      include/    public headers
      src/        implementation and private headers
      tests/
  hosts/web/      the web host JS applications run on
  bindings/js/    the JS binding (wgf.js, wgf.d.ts), the one way JS reaches the host
  examples/c/<layer>-<name>/ C examples; examples/js/<name>/ JS examples
  games/<name>/   the games
  templates/      what `wgf new` copies
  deps/           vendored third-party code
  tools/          Python tools
  docs/           CONVENTIONS, ARCHITECTURE, HISTORY, ROADMAP
  .claude/skills/ skills for repeated work
  build/          scratch (Build, below)
  dist/            staged artifacts (Build, below)
```

## Layers and dependencies

libwgf is one library, `libwgf.a` (`wgf.lib` with MSVC), built in layers and modules: directories under `libwgf/` that depend on each other in one direction. An application runs through app's runtime (`wgf_app_run`), which starts and drives everything below it.

| Layer | Role | May depend on |
|------|------|---------------|
| math | vectors, matrices, and the math on them | nothing |
| core | handles, logging, time, files, loading, resources, probes, random numbers | math |
| platform | the window, its events, input, an autopilot's input | core, math |
| net | HTTP requests and WebSockets | core, math |
| asset | where a resource's file comes from | net, core, math |
| gfx | drawing | platform, asset, core, math |
| audio | sounds and voices | platform, asset, core, math |
| ecs (module) | components and behaviors on actors, systems, scene files | gfx, audio, platform, asset, core, math |
| physics2d (module) | bodies, sensors, joints, and characters in 2D, on Box2D | ecs, gfx, core, math |
| physics3d (module) | bodies, sensors, and wheeled vehicles, on Jolt | ecs, gfx, core, math |
| nav (module) | navmeshes built from a level, paths found on them, and agents steered along them, on Recast and Detour | ecs, gfx, core, math |
| ui (module) | layout and widgets | gfx, platform, asset, core, math |
| app | the runtime: run, the loop, ticks | any other |

- Dependencies point down only. A layer never includes a header of a layer it may not depend on; each layer is one CMake object target (`wgf_layer()`) that accesses only its dependencies' headers, so a forbidden include fails to build.
- A layer may use the private headers of the layers it depends on, through their never-installed `wgf_<layer>_priv` targets.
- A layer requests what it requires from the layers under it; a layer above never pushes anything down into it.
- **An optional part is reached through its hook.** The frame, the runtime, and the stops never call an optional part by name: the part installs itself (`wgf_core_priv_part_install`, and a layer's own hooks) the first time an application creates one of it, and they call through the hook, so an application links only the parts it creates. Code never runs before `main` except a constructor that only fills a static table (`WGF_CORE_PRIV_ON_LINK`), in an object only its part references. A module is a part.
- **A part that data can ask for is enabled by a call.** A part an application's data reaches without its code naming it (a scene file's line, a file's path), or one that costs enough to be chosen (physics, its characters and vehicles), is off until its enable in `wgf_app.h` (`wgf_app_enable_<part>`, with `wgf_app_is_<part>_enabled`): a shell, in a file of its own, over the layer's private enable (`wgf_<layer>_enable_priv.h`), which sets the part's hooks and is the reference that links it. Whatever asks for the part before then is refused, with one error naming the call. An enable is explicit: never a side effect of another call, a constructor that runs as a file is linked, or a list in a build's file. It doesn't start anything, doesn't enable another part, and lasts until the application exits. The query reads app's own record, so asking doesn't link the part. What a build has and a game's code doesn't name (the autopilot's runner, reload) is the build's to retain, not an enable of the game's.
- core doesn't have a window. sokol's implementations are compiled once, in the platform layer (`wgf_platform_sokol_impl.c`), and audio's in audio; sokol's log goes to core's log.

## Naming

| Thing | Form | Example |
|-------|------|---------|
| Public function | `wgf_<section>_<action>`; a section doesn't name its layer (`check_api.py`'s `LAYER_NAMED` lists the exceptions) | `wgf_actor_set_position` |
| Private function | `static`, or `wgf_<layer>_priv_*` | `wgf_gfx_priv_end_frame` |
| Type | `wgf_<section>[_<name>]_t` | `wgf_log_level_t` |
| Handle type | `wgf_<kind>_t`, a typedef of `wgf_handle_t` | `wgf_texture_t` |
| Macro, constant, enum value | `WGF_<SECTION>_*` | `WGF_LOG_LEVEL_INFO` |
| Include guard | `WGF_<FILE>_H` | `WGF_NODE_H` |
| Public header | `wgf_<section>.h`; `wgf.h` for the version | `wgf_actor.h` |
| Source file | `wgf_<layer>_<section>.c`, in the layer's `src/` | `wgf_gfx_actor.c` |
| Private header | `wgf_<layer>_<section>_priv.h` | `wgf_gfx_actor_priv.h` |
| Platform source | `wgf_<layer>_<section>_<platform>.c` | `wgf_core_fs_web.c` |
| Typed layer's type (JS) | `<Section>` | `Actor` |
| C example dir | `<layer>-<name>` | `gfx-shapes` |

- A name states what it acts on: a call named for a kind of handle (`wgf_prefab_spawn`) accepts that kind first among its handles, or, not accepting one, returns one; a call named for what an actor is or has (`wgf_sprite_*`, `wgf_motion_*`, `wgf_layer2d_*`) accepts the actor. A call that accepts what it is created from first (`wgf_sprite_create(texture)`) is listed with why; `tools/check_api.py` fails any other, so a call is never named for a part of libwgf (an "ecs") rather than what it acts on: `wgf_actor_find_with_behavior`, `wgf_world_pop_events`.
- A word means one thing across the API, and one thing has one word, so a name learned on one type reads right on another. On and off is `enabled`; shown and hidden is `visible`; a lookup by name is `find_<thing>`; actors made from data are spawned (`spawn`); `release` drops a resource's reference, never stops anything else; `get_` reads, and a draw that moves a sequence on is `next_` (`wgf_rng_next_int`). A setter of several numbers has one getter of its name, returning them as a vector in the setter's order (`wgf_window_set_size`, `wgf_window_get_size`). A member name doesn't mean two things on two types; a different shape is allowed (`set_color` accepts one color on a text, a start and an end on an emitter).
- A view of an actor (`wgf_sprite_*`, `wgf_layer2d_*`) doesn't name a call as an actor call it isn't: the typed layer puts a view's members on the actor's object, and `tools/gen_binding.py` refuses a view member that hides one of the actor's. A component's view is reached by a getter named for it (`actor.collider`), so a component isn't named as an actor's member either (`Binding.clashes`).
- A request the platform may refuse or grant later is `request_`, its answer read back with `is_`, `get_`, or `can_`: `wgf_window_request_fullscreen` returns whether the request was made, never whether it was granted, which `wgf_window_is_fullscreen` reports (wgrender-c's design; `can_` reports whether to offer it at all).
- Public names don't carry the layer, except the layer-wide calls of app, asset, audio, net, and ui (`wgf_app_run`, `wgf_ui_begin`, `wgf_net_listener_create_websocket`). Section names are unique across layers, since they are the public names. A section named after its layer lives in `<layer>/src/wgf_<layer>.c`.
- Platform-specific code goes in its own file with a platform suffix: `_web`, `_native`, `_posix`, `_windows`, `_linux`, `_macos`, `_headless` (the build without a window), `_none` (a section without anything to use). CMake picks the files. Shared files don't contain a platform `#if`.
- Inside libwgf, a pointer resolved from a handle is `<noun>_ptr`.
- No double underscores, and no leading underscore followed by a capital.
- Repo and directory names group with dashes; code identifiers use underscores.
- An archive's file name never carries the platform, config, or feature; the variant is in its directory.

## Public API

**The hard rule.** Every public parameter and return value is one of:

- a handle (`wgf_handle_t`, or a handle type of it);
- an integer, float, bool, or enum;
- a `const char *` for a path or text (UTF-8, NUL-terminated);
- a math value (`wgf_vec2_t`, `wgf_vec3_t`, `wgf_vec4_t`, `wgf_mat3_t`, `wgf_mat4_t`), **as a return value only**; a setter accepts its components;
- a byte span: `const unsigned char *data, int size` in, or a `_get_data` beside a `_get_data_size` out;
- a caller-owned array of 32-bit numbers, followed by its `int count` (`int <name>_count` for a call's second): `float`, `int`, or `unsigned int`, or a typedef of one (a handle type's `wgf_<kind>_t`, `wgf_color_t`), as `const T *` read or `T *` filled, within the call. Every binding passes such an array as it is; `wgf_api.h` asserts the three are 32 bits. Not `bool`, `double`, a 64-bit integer, or single bytes: each would be converted element by element (bytes are a byte span).

No other pointer, no struct, no function pointer, no `void *`, no variadic call. A byte span is opaque: the layer never reads it as a structure. In: copied before the call returns. Out: owned by the task or handle that produced it, valid until that is destroyed. An array is the caller's: the layer reads or fills it during the call and never retains it, and a call that fills one returns how many it filled. An array may be NULL, with a count of 0, only where its header specifies what that means; a binding passes a null array so.

**Bulk calls for hot paths.** A call that reads or writes many objects accepts a caller-owned array and a count, filled or read in one call (SPEC's invariant): never a scratch area the library shares between calls, whose results the next call overwrites, and never a command stream within a process. Per-actor work every tick runs as a C system (ecs); a binding sets intent, it doesn't drive every transform every frame.

**One exception: `wgf_app_run`**, whose callbacks are `wgf_app_callback_t`, `void (*)(void *user)`, because the window system owns the loop. `tools/check_api.py` lists it in `CALLBACKS_ALLOWED`; another is a decision recorded in HISTORY.md, not a convenience.

**Handles are typed by kind.** A public handle parameter or return uses the kind's typedef (`wgf_texture_t`), never bare `wgf_handle_t`, except a call that accepts any kind (`wgf_handle_get_kind_name`, `wgf_resource_release`). Actors of every kind are `wgf_actor_t`. A handle is valid only in the running application: never saved, never sent. 0 is none.

**A resource's create is a shell.** A public call that returns a new reference to a resource is marked `WGF_API_CREATE`, and is a one-line shell: it calls its private function (`wgf_<layer>_priv_<kind>_create...`, declared in `wgf_<layer>_create_priv.h`), and gives the reference to the resource owner where one is set (`wgf_core_priv_resource_own`; `wgf_resource.h`). libwgf's own code calls the private function, and `wgf_core_priv_resource_release` for a release, so what the library creates for itself is never an owner's. Inside libwgf a call of a marked function, or of `wgf_resource_release`, doesn't compile (`wgf_api.h`), and `check_api` fails a create without its mark.

**A dead handle is refused, and reported.** A call on a handle whose thing was destroyed or released refuses (false, 0, or nothing), as it does 0; in a debug build it also warns, once a call, naming the call and the handle (`wgf_core_priv_handle_stale`, through `WGF_CORE_PRIV_CALLER` where a call resolves). Code that expects a handle may be dead queries `wgf_handle_is_alive` (every typed handle's `isAlive()`) first; the checks themselves (`is_alive`, an actor's `get_kind`) never warn.

**Shape of calls.**

- Every value a setter stores has a getter: `set_<value>` with `get_<value>`, or `is_<value>` for a bool; a setter of several values has a getter per value or one returning their vector. A getter returns 0 (or its documented none) for a handle that isn't valid. An exception is listed with its reason in check_api's `GETTERS_EXEMPT`.
- A transform is set part by part (position, rotation, scale), each leaving the others as they are, and all at once with `set_transform`.
- What plays over time has one state, `wgf_play_state_t` (STOPPED, PLAYING, PAUSED, COMPLETE), and four calls: play, pause, resume, stop, each false where it doesn't apply.
- **Say clamp or refuse.** A setter clamps when every value in range is the same request at another fidelity; it refuses, returning false, when the value would change what was requested or doesn't have a meaning. Its comment states which, and a "false for ..." sentence names every refusal.
- Predicates: `is_<state>` (now), `has_<noun>` (whether something exists), `can_<verb>` (whether an action is possible), all `bool`.
- What is turned on once and stays on is `<section>_enable_<what>`, with `<section>_is_<what>_enabled` (`wgf_app_enable_emitters`, `wgf_app_is_emitters_enabled`); what is turned on and off is a `set_enabled` with its `is_enabled`.
- **Values are got and set; a queue's items are peeked and popped.** `get_` and `set_` are for values, and a `get_` call doesn't change anything, so calling it twice returns the same answer; how many items a queue contains is a value (`wgf_world_get_event_count`). A call that reads a queue's items without removing them is `peek_`, and one that returns them and removes them is `pop_` (`wgf_world_pop_events`): it returns as many as fit in the caller's array, and what didn't fit waits for the next call. `tools/check_api.py` restricts a call that fills an array of events (`_events`) to `peek_` or `pop_`, and refuses `take_`, `drain_`, and `poll_` anywhere.
- **Resources and objects.** A resource is shared data (a texture, a font, a sound, a scene file), created from a path, loading on create, reference counted, released with `wgf_resource_release`; `wgf_resource_get_status` answers NONE, PENDING, READY, or FAILED, and a resource is usable while PENDING. An object is owned (an actor, a voice), created from a resource handle or from nothing, and destroyed with its own `_destroy`; it retains a reference to each resource it uses. No `_create_from_memory`.
- **Asynchronous work** returns a task handle, polled for its status (an enum per kind of task: NONE 0, PENDING 1, then its outcomes), read through getters, then destroyed. A status changes only in the runtime's update at the start of a frame. An operation that could wait anywhere is asynchronous everywhere. libwgf never calls back. A section doesn't expose a readiness check: a request made early is queued.
- **Failures are visible.** A failed load logs one error naming the file, and what uses it draws a placeholder. A failure is never silent.

**Other rules.**

- Public headers and examples don't include a backend header (sokol, Clay) or name a backend identifier.
- Symbols are hidden by default; only `wgf_*` marked `WGF_API` are exported. Every public header compiles on its own.
- **An enum is a typedef** (`typedef enum wgf_x_t { ... } wgf_x_t`): one without a name reaches no binding. One whose values are combined with or is named `*_flag_t`, each value 0 or one bit, which `libwgf-api.json` states as `"flags"`; a call accepts or returns them as an `unsigned int` (`check_api` checks the three).
- A binding receives only exported functions, enums, and constants. Macros and `static inline` functions only rename or wrap exported functions. A constant is a number, or a macro over an exported call (`WGF_COLOR_RED`, `WGF_RNG_GLOBAL`), and `libwgf-api.json` states it by its meaning, its value or its call and arguments, so no binding reads C (BINDINGS.md); `tools/gen_binding.py` refuses a `#define` of another shape. A public function may be `inline` in its header with one `extern inline` in the layer's source.
- The public API behaves the same on every platform; differences stay inside.

## Code

- C11, compiled with `-Wall -Wextra -Wpedantic` (`/W4` with MSVC), warnings as errors. C++ is two files, each a module's way into a C++ dependency, its interface C: physics3d's into Jolt (`libwgf/physics3d/src/wgf_physics3d_jolt.cpp`) and ui's into RmlUi (`libwgf/ui/src/wgf_ui_rmlui.cpp`), C++17 without exceptions or RTTI; C++ isn't in any other file, or in a header.
- Four spaces, no tabs; lines up to 120 columns (`tools/check_lines.py` checks both, in the tests); a function's opening brace on its own line, a block's on the line of its statement. Comments are `/* */`, sentences, stating what and why, not how, written as "Writing" specifies.
- A public header comment states what the call does now, and is changed in the commit that changes the behavior. When a header and the code disagree, the header is the bug.
- What a simulation starts from or steps with is the same to the bit on every target: trigonometry there is `wgf_trig.h`'s (the JS binding's `Trig`), never the C library's or a binding's own, whose results differ by target (glibc's and Emscripten's `sinf` disagree in a last bit); a multiply and an add are never fused into one rounding (`-ffp-contract=off`, for the library and for an application `wgf_app.cmake` builds), which clang does by default on ARM64 and not on x86 or the web; and a check compares a pile of physics bodies with one hash on every target (`wgf_physics3d_test`, and in 2D `wgf_physics2d_test`).
- Untrusted input (files, autopilot files, scene file text) is checked before it is read: sizes and offsets bounded, numbers parsed with their range checked. A parser refuses rather than guessing.

## Build

- CMake, with every variant defined once in `CMakePresets.json`, named `<platform>-<config>[-<feature>]`: platforms `linux-x64`, `windows-x64-mingw`, `windows-x64-msvc`, `wasm32`, `android-arm64`; configs `debug`, `release`; features `headless` (no window or GPU), `asan`, `ubsan`, `tsan`.
- `build/<preset>/` contains scratch trees: delete freely. `dist/` contains the staged tree, laid out as a release of libwgf (BUILDING.md, "What staging makes"): what every variant shares once, the library by variant in `lib/<platform>/<config>[-<feature>]/`, a machine's tools in `bin/<os>-<cpu>/`; written by `tools/stage_variant.py <preset>` after a successful build. Applications built against it go to `build/applications/`. Bindings, examples, and games read `dist/`, never `build/`, and locate it by `WGF_HOME` alone.
- The web uses exactly the Emscripten in `cmake/emscripten-version.txt`.
- MSVC builds use the static C runtime (`/MT`, `/MTd`).

## Dependencies

- Third-party source is copied into `deps/`, pinned, and never fetched at build time. `deps/README.md` lists each with its version, license, and how to update it; `THIRD_PARTY_NOTICES.md` has each license in full and what a binary must ship.
- An altered vendored file states it at its top and is listed in THIRD_PARTY_NOTICES.md; a change of libwgf's is marked `[libwgf]`, one carried from another project retains its mark.
- The JS binding doesn't depend on anything; TypeScript, a tool its type test runs, is pinned in `tools/check_js_binding.py` (`TYPESCRIPT`), which CI installs.

## Versioning

- One version for the repository, in `VERSION`; the library and its bindings change together in one commit.

## Bindings

- How a binding maps the C calls is [BINDINGS.md](BINDINGS.md)'s, stated only there.
- Binding code that can be generated from the headers is generated, and the generated files are committed; `--check` fails when one is stale.

## Tests and examples

- A layer's tests are in `<layer>/tests/`, through its public headers, and its private ones for private pieces. A test that waits on a load times out and fails.
- Every example and game runs headless in the smoke run and in a browser in the browser check; a game also ships an autopilot playthrough.
- A C example's files are under `examples/assets/`; a game's under `games/<name>/assets/`. Each asset not created here is credited, with its license, in a `CREDITS.md` beside it.

## Tooling

- Tools are Python 3.12 or newer, standard library only, and run on Linux, macOS, and Windows. Nothing shell-only. The one exception is `wgf.cmd`, Windows' launcher for `wgf`, whose only job is locating Python (`py -3`, else `python`) and running `wgf` with every argument, returning its exit code.
- A tool libwgf ships for an application's own work, which an application in any language runs, is C, built and staged with every native variant in `bin/<os>-<cpu>/`, so a release doesn't require Python: `wgf-pack-shader` (`libwgf/gfx/pack_shader/`). It answers `--help` and `--version`, and locates what it requires beside it in the staged tree. The tools that work on libwgf itself stay Python, and so does a shipped tool that runs Emscripten, which is Python itself: the trim step (`tools/trim_host.py`), staged in `tools/` with the modules it imports, which don't read a checkout.
- Every tool answers `--help` with its usage, from its docstring, and doesn't do anything else; it refuses an argument it doesn't accept. A C tool libwgf ships in `bin/` (`wgf-pack-shader`, `wgf-echo`) does too, and answers `--version`. `tools/check_tools.py` checks every one, the C tools in this machine's debug-headless build.
- A tool you run is named `<verb>_<noun>.py`, its verb from check_tools' `VERBS`; a module that tools import is one word, listed in `MODULES`. A file never imports a command.
- A check that can't run here (no compiler, browser, Wine, Xvfb) prints `<tool>: SKIPPING <what> (<why>)` before running anything, and a driver of checks repeats every skip in its last line. A skipped check is reported as skipped, never as passed.
- Rules are enforced by the compiler and CMake where possible. A check of the API reads headers through clang (`tools/headers.py`), never regular expressions over source.

## Verifying

- **Before every commit:** `python3 tools/verify_builds.py --quick`: this machine's debug-headless preset and its tests, every example headless (the smoke run), and the release web build. A change to the bindings, the web host, or another platform adds, by `--only`, the steps it touches (`features`, `web`, `js-binding`, `cli`, `games`, a preset); one to the Blender add-on, `tools/check_blender.py`, which CI doesn't have a Blender for. A commit that changes only Markdown runs `tools/check_docs.py` in its place.
- **After every push:** its CI run is watched to its end (CI runs what the quick tier doesn't: MSVC windowed and headless, and the sanitizers), and a failure is fixed before new work. `python3 tools/verify_builds.py --push [--windows HOST]` runs CI's checks here first, for a change likely to fail them: the quick tier, the sanitizer presets, the size check ("Guards", below), and the MSVC presets on a Windows machine over ssh (HOST, a Host in `~/.ssh/config`); Rob's call, 2026-11-29, it is not run before every push, as it repeated CI's jobs one after another.
- CI runs the builds and tests on each push; a CI failure is fixed before new work. Checks don't run daily.
- A check that can't run here is reported as a skip, never as a pass.

## Guards

One, download size (Rob's, 2026-12-26). `python3 tools/measure_sizes.py --check` compares every example and game with `docs/benchmarks.json`, and fails for one more than 1% and 1 KB larger.

- **It is run before the push of a commit that changes what a web application links** (libwgf's sources, a shader, the web host, the JS binding). It takes about ten minutes, so it isn't in the quick tier.
- **Growth is explained first**: which commit, and which functions or data. An application that doesn't use a feature doesn't pay for it: what it links of one it doesn't use is a defect, and is fixed ("Layers and dependencies": a part reached through its hook).
- **Then it is reduced**, where it can be.
- **What is left is Rob's to accept.** The baseline is raised with `--write --accept REASON` alone, in a commit that states what grew and why. It is never raised to make the check pass.
- An application that became smaller has its baseline lowered (`--write`), so that what was saved isn't spent unseen.

Times and the other benchmarks aren't guarded: `tools/bench/` stays as measurements, and its numbers are recorded, not enforced.

## Writing

How libwgf's prose reads: public header comments first (they are the API reference in C and JS, and the bindings' docs), then every doc, comment, and commit message. HISTORY.md entries written before this rule stay as they are.

- **Lead with what it does,** in one plain sentence. Details come after.
- **One idea a sentence,** usually under about 25 words. No chains of clauses joined by semicolons or colons.
- **Lists for cases:** values, defaults, refusals, and what each option does.
- **Results and failures as sentences:** "Returns 0 if `path` is empty (logged)." Not "0 (logged) for an empty path". "(logged)" marks a failure the log explains.
- **One order:** what it does, then details, then what it returns and when it fails, then notes. A setter and its getter are documented together, as "Sets or gets".
- **Defaults and units the same way every time:** "(default: OPAQUE)" after what it sets, and a unit wherever a number has one (radians, seconds, pixels).
- **Negate the verb** (not-negation), not a noun (no-negation): "doesn't ask for anything", not "asks nothing"; "doesn't need restoring", not "needs no restoring"; "libwgf doesn't know about it", not "knows nothing of it".
- **No ellipsis:** a sentence has its words, its verb above all, not a clause that leaves them for the reader to supply. "Its clips play in step", not "its clips in step"; "The quick tier passes", not "Checked: the quick tier"; "A layer that is fading out doesn't pass its events", not "a layer's not fading out". That includes a clause that ends on its verb, the rest dropped (verb-phrase ellipsis): "the events are numbers, like a sprite sheet's events", not "the events are numbers, as a sprite sheet's are"; "it loads on the worker thread, as a texture loads", not "as a texture's does". A list item or a table cell may be a noun phrase, where it names one thing.
- **The precise verb** for what a call or a tool does, Latinate, not a general Germanic verb used as if the API were a person: "accepts a path", not "takes a path"; "returns 0", not "gives 0 back"; "requires reload to be enabled", not "needs reload"; "refuses", "expects", "provides". A Germanic verb stays where it is literal ("takes a second", "draws", "loads").
- **Plain words, passive voice (the engineering register), and the parameter's name.** What is done is stated, not who does it: "the lock is read back at the next frame's start", not "libwgf reads the lock back"; "the pads are read from the activity's input events", not "we read the pads". A call's own comment still opens with its verb ("Returns 0 if `path` is empty.", "Sets or gets the dead zone."), its subject the call. Not "you" or "we". A short example where use isn't obvious.
- **Cross-references in the sentence,** as "see wgf_resource_release", rather than a call's name in brackets every few words.
- **No lineage in public comments.** Where a design came from (libwgt, wgrender, helix) is HISTORY.md's or ARCHITECTURE.md's.
- **A public comment doesn't cite libwgf's repository** (Rob's, 2026-12-08): not a doc, a tool, or an example, by a path or by a URL. A public comment reaches the SDK and every binding's generated docs, whose reader has the binding and not libwgf's docs, so it states what it requires itself, or names the header that does (`wgf_scene_file.h`). `tools/check_docs.py` fails one that cites.
- **Name the specific thing.** Not "something" or "thing": use the nouns below, or list the types it applies to ("a sprite, model, or emitter").

The nouns, each with one meaning:

- **application:** what a developer builds on libwgf, and runs: a game, an example, a benchmark, in any language. Its files are the application's (its `.js` and `.wasm`, its executable). Never "program", which means only a GPU program (a shader's, sokol-shdc's `@program`); a test is a test, and a tool a tool.
- **actor:** an object placed in a scene tree, such as a sprite, model, light, camera, text, or emitter.
- **object:** what an application creates and ends with its own destroy call, and that isn't shared: an actor, a voice, a bus, a tween, a scene file, a document, a file task (ARCHITECTURE.md, "Resources and objects").
- **component:** data an actor carries that a system runs, such as motion, a collider, or a body.
- **resource:** shared, reference-counted data, loaded or created, such as a texture, mesh, material, font, sound, or shader.
- **asset:** a file a game ships (an image, a glTF file, a sound), loaded as a resource.
- **layer:** a root of a tree of actors, 2D or 3D, with its camera, drawn in order with the others (`layer2d`, `layer3d`; a stage until 2026-12-08). Where a tilemap's layer, a collider's layer, or one of libwgf's own (core, gfx, ecs: "Layers and dependencies") is near, each is named in full.
- **handle:** the number a call returns for an object or a resource. 0 is none.
- **element:** an RmlUi document's element, and nothing else.

## Docs

- Every rule lives in one developer doc, exactly once: this file, BINDINGS.md, ARCHITECTURE.md, BUILDING.md, or the binding's README. AGENTS.md links to rules and adds only what an agent needs.
- `README.md` is where a reader starts, and links every doc.
- ARCHITECTURE.md describes the design as it is now; a change to it updates it in the same commit. BUILDING.md describes how to build and test, and what every tool does; a change to a preset, requirement, or tool updates it in the same commit.
- What a game's developer or its agent reads is generated from the headers: the API reference, the binding's docs, and the `llms.txt` files (`tools/gen_apidoc.py`, `tools/llms.py`). Two parts are written by hand, and a new feature updates them in its own commit: the worked lines under "How do I..." (`HOW` in `tools/llms.py`), where a developer would look for it by another name, and its row in ENGINE_COMPARISON.md.
- ROADMAP.md lists what is left. An item leaving it, done or dropped, is deleted, and its record moves to HISTORY.md in the same commit; a dropped item states why. A deferred item has a condition anyone can check, never "when we need it".
- HISTORY.md is the record, never rewritten: a line or two a feature, stating what was done and any choice worth knowing.
- FRICTION.md logs what a game's developer had to work around or found awkward, each entry triaged into a ROADMAP task or a HISTORY decision before its milestone closes, then moved to HISTORY.md (SPEC.md, "Games test the framework only if they can't bend it"). A plan's game code first is in `docs/sketches/<game>/`, never compiled, and stays as written once its milestone closes.
- Every other doc describes how things are now: rewrite what changed rather than adding history.
