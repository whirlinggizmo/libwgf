---
name: check-and-export
description: Check a libwgf game without watching it, with an autopilot file that plays it and expects on its probes, a screenshot, and a dump; then export its web folder. Use after any change to the game's rules, before calling work done, and to ship.
---

# Checking and exporting

## Check with an autopilot

An autopilot file plays the game: inputs at frames, and expectations on probes, the numbers and text the game publishes about itself.

1. **Publish probes** for what the change should cause: `Probe.setValue("score", score)`, `Probe.setText("scene", "play")`.
2. **Write the file**, `autopilot/<name>.autopilot`:

   ```
   wgf-autopilot 1
   seed 7
   at 30 key tap enter
   at 31 expect scene == "play"
   at 60 key down right
   at 120 key up right
   at 121 expect player.x > 400
   at 200 expect score >= 1
   at 200 end
   ```

   Frames count from 0. `key tap` is down at that frame and up at the next. The other commands (text, mouse, touch, gamepad, a wait on a probe, a screenshot) are in the guides (<https://whirlinggizmo.github.io/libwgf/api/llms-medium.txt>, "Autopilot files").
3. **Run it**: `wgf autopilot autopilot/<name>.autopilot` (headless, under node), or with `--web` in a browser. It prints PASS or FAIL, the first reason on the FAIL line.
4. **The run is the same every time**: rules in `tick`, random numbers from `Rng.getGlobal()` (the file's `seed`), nothing from the wall clock.

## Look at it

- `wgf screenshot --frame 120 --autopilot autopilot/<name>.autopilot` saves the web build at that frame as `build/screenshot.png`. Read the image. A browser drawing on the CPU is slow: `--size 512x288` draws about twice as fast.
- A game's options from its page's query (`App.getOption`): `--query "enemies=200&seed=1"` on `wgf run`, `autopilot`, `screenshot`, and `dump`.
- `wgf dump --frame 120` writes the actors then, as a scene file's text: what exists, where, with which components.

## Export

1. `wgf export --web` writes `export/web/`: a static folder, the host and the binding trimmed to what the game's modules call, every JS file minified, smoke-tested with `autopilot/smoke.autopilot`.
2. A size budget is `"web_budget_kb"` in `wgf.json` (gzipped), which the export then enforces.
3. Ship `libwgf-THIRD_PARTY_NOTICES.md` with the folder.
4. A call computed at run time (`wgf["wgf_" + name]`) isn't seen by the trim: name calls as `Type.member`.
