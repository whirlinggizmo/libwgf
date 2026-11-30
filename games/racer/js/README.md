# Racer, in JS

The racer ported from Haxe to JS (docs/ROADMAP.md, "Haxe becomes a binding"): the same game, module for module (`src/`, one a Haxe class), on the JS binding's typed layer. It shares the Haxe game's assets, autopilot files, shaders, and tools through `../`, and flies its recorded laps the same, to the bit: a scene dumped after any of them is the Haxe game's.

```sh
../../../wgf autopilot lap.autopilot    # its playthrough, headless under node on the headless web host
../../../wgf serve                      # in a browser, loading again as you save
../../../wgf export --web               # its web export, trimmed and smoke-tested
```

`src/track-data.js` is written by `../tools/gen_track.py`, with the Haxe game's `src/TrackData.hx`. A lap is recorded on the Haxe game (`../tools/drive.py`, its `wgf_record` build): JS has no record build.
