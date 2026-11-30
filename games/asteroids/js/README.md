# Asteroids, in JS

Asteroids ported from Haxe to JS (docs/ROADMAP.md, "Haxe becomes a binding"): the same game, call for call, on the JS binding (`wgf.js`, the C names). It shares the Haxe game's assets and autopilot files through `../`, and flies its playthrough.

```sh
../../../wgf autopilot playthrough.autopilot    # its playthrough, headless under node on the headless web host
../../../wgf serve                              # in a browser, loading again as you save
../../../wgf export --web                       # its web export, trimmed and smoke-tested
```

`../assets/sounds/` is written by `tools/gen_sounds.py`; `src/sounds.js` loads them.
