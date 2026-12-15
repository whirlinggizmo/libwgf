# Agent instructions

@NAME@ is a game on [libwgf](https://github.com/whirlinggizmo/libwgf), in JavaScript. The README states how it is built, run, and exported.

## Before writing something a game usually requires

Read libwgf's index, <https://whirlinggizmo.github.io/libwgf/llms.txt>: what libwgf has, a line a type, by what a game does with it. A health bar over a character, a menu drawn from the game's art, a pause menu, a level in a file, a camera that follows, a timer's ease: each is a call. Write it yourself only when the index doesn't have it.

- The index links each type's page: every call with its comment.
- <https://whirlinggizmo.github.io/libwgf/api/llms-medium.txt> is the guides: the JS binding, the `wgf` tool, autopilot files, and the scene file format.
- <https://whirlinggizmo.github.io/libwgf/api/llms-full.txt> is everything in one file. It is large: search it, don't read it whole.
- The declarations an editor reads are libwgf's `bindings/js/wgf-typed.d.ts`.

## Optional parts are enabled first

Twelve of libwgf's parts are off until the game enables them, before `App.run`: `App.enableEmitters()`, `enableClips()` (2D clips), `enableGltf()` (a model's file), `enableEnvironments()`, `enableShadows()`, `enableBitmapFonts()`, `enableArcade2d()`, `enableArcade3d()`, `enablePhysics2d()`, `enablePhysics3d()`, and with it `enableCharacters()` and `enableVehicles()`. Without its enable a part's create returns null, its calls return false, and a scene file's line for it is skipped, each with one error in the log that names the call. An enable is also what puts the part in the web export, so enable only what the game uses.

## How this game is checked

- `wgf autopilot autopilot/smoke.autopilot` flies it headless and reports PASS or FAIL. Publish what matters as probes (`Probe.setValue`) and expect on them in the autopilot file.
- `wgf screenshot` saves a frame of the web build as a PNG; `wgf dump` writes its actors as a scene file's text.
- `wgf inspect <actor>` shows an actor's values at a frame, and `wgf watch <actor> <key>...` how they change over frames (first, last, min, max, when they changed), `--until "<key> <op> <value>"` the first frame a condition holds: `wgf watch player transform.position.x motion.velocity.x --from 60 --frames 300 --autopilot smoke.autopilot`. An actor is its path, a pattern, or `@<Behavior>` for every actor with that behavior. A key is a component's field, `up`, `tilt`, `speed`, `probe.<name>`, or `js:<expression>`, any JavaScript evaluated at each frame: `src/main.js` puts the game's state in `globalThis.wgfInspect`, so `js:wgfInspect.frames`; add what you need to see there. Use them to see why something happened before guessing from a screenshot.
- A change isn't done until the autopilot passes.

## Skills

The steps for repeated work are in `.claude/skills/`: starting the game's structure, an actor with a behavior, a scene file, a scene, and checking and exporting.
