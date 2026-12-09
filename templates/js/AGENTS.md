# Agent instructions

@NAME@ is a game on [libwgf](https://github.com/whirlinggizmo/libwgf), in JavaScript. The README states how it is built, run, and exported.

## Before writing something a game usually requires

Read libwgf's index, <https://whirlinggizmo.github.io/libwgf/llms.txt>: what libwgf has, a line a type, by what a game does with it. A health bar over a character, a menu drawn from the game's art, a pause menu, a level in a file, a camera that follows, a timer's ease: each is a call. Write it yourself only when the index doesn't have it.

- The index links each type's page: every call with its comment.
- <https://whirlinggizmo.github.io/libwgf/api/llms-medium.txt> is the guides: the JS binding, the `wgf` tool, autopilot files, and the scene file format.
- <https://whirlinggizmo.github.io/libwgf/api/llms-full.txt> is everything in one file. It is large: search it, don't read it whole.
- The declarations an editor reads are libwgf's `bindings/js/wgf-typed.d.ts`.

## How this game is checked

- `wgf autopilot autopilot/smoke.autopilot` flies it headless and reports PASS or FAIL. Publish what matters as probes (`Probe.setValue`) and expect on them in the autopilot file.
- `wgf screenshot` saves a frame of the web build as a PNG; `wgf dump` writes its actors as a scene file's text.
- A change isn't done until the autopilot passes.

## Skills

The steps for repeated work are in `.claude/skills/`: starting the game's structure, an actor with a behavior, a scene file, a scene, and checking and exporting.
