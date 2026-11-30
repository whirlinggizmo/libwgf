# Wardens, in JS

Wardens ported from Haxe to JS (docs/ROADMAP.md, "Haxe becomes a binding"): the same game, module for module (`src/`, one a Haxe class), on the JS binding's typed layer. It shares the Haxe game's assets, autopilot files, shaders, and tools through `../`. It flies its recorded runs the same: at every frame of the playthrough, its probes read what the Haxe game's do.

```sh
../../../wgf autopilot playthrough.autopilot    # its playthrough, headless under node on the headless web host
../../../wgf serve                              # in a browser, loading again as you save
../../../wgf export --web                       # its web export, trimmed and smoke-tested
```

The shaders are packed by `../tools/pack_shaders.py` into `../assets/shaders/`, which both games load. `wgf dump` has nothing to show for either game: Wardens uses no ecs component, so there is no scene state to dump.
