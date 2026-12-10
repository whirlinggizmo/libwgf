---
name: add-example
description: Add a C example to libwgf (examples/c/<layer>-<name>/) that builds against a staged variant, runs in the smoke run, a window, and the browser check; or a JS example under examples/js/. Use when a feature needs showing, or a check requires an application to run.
---

# Adding an example

Examples are applications outside libwgf, built against `dist/` as anyone's would be (CONVENTIONS.md, "Tests and examples"). Every one runs headless (`tools/run_smoke.py`), in a window (`tools/check_desktop.py`), and in a browser (`tools/check_web.py`); it must not log an error in any of them.

## A C example

1. **The directory**: `examples/c/<layer>-<name>/`, named for the layer it shows (`gfx-layer2d`, `ecs-scene-file`, `ui-menu`).
2. **`CMakeLists.txt`**, as the others:
   ```cmake
   cmake_minimum_required(VERSION 3.21)
   project(<layer>_<name> LANGUAGES C)
   include(../wgf_example.cmake)
   wgf_example(<layer>-<name> [ASSETS] main.c)
   ```
   `ASSETS` when it loads files from `examples/assets/`, which it then names with `wgf_asset_set_host("../assets")`.
3. **`main.c`**: public headers only (no sokol or Clay), a comment at its top stating what it shows and which keys do what, `wgf_window_set_size` before `wgf_app_run`, and Escape quitting only where `wgf_app_can_quit()`. It must start, draw, and keep running without input, since the checks don't provide any.
4. **Its page**, `index.html`, is written from `examples/c/wgf_page.html` at the first web build; commit it, then it is the example's own.
5. **Assets** it requires go in `examples/assets/`, each one not created here credited in `examples/assets/CREDITS.md` with its license.
6. **Run the checks**: `python3 tools/run_smoke.py <name>`, `python3 tools/check_desktop.py <name>`, `python3 tools/check_web.py <name>`; read the screenshots they save (`build/<preset>/check_*/<name>.png`) to see it draws what it should.

## A JS example

`examples/js/<name>/`: `index.html` (a canvas and `<script type="module" src="./main.js">`, as `examples/js/hello/`'s), `main.js`, and any modules beside it, on the JS binding's typed layer (`import { App, attach, ... } from "./wgf-typed.js"`): create the host on the canvas, passing it `globalThis.wgfAutopilot` when there is one, `attach` it, and `App.run`. A handle is an object whose calls are its methods, and a handle of 0 is `null` (`bindings/js/README.md`). It doesn't have files unless an `example.json` names others (`"assets"`), and its run is 120 frames unless it names an autopilot (`"autopilot"`), each a path from the root. `python3 tools/check_js_binding.py --only examples` flies it in a browser; `tools/measure_sizes.py` measures it as `js:<name>`, its host and binding trimmed to the calls and enums it names.
