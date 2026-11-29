# @NAME@

A program on [libwgf](https://github.com/whirlinggizmo/libwgf), in Zen C.

```sh
cmake -B build && cmake --build build && ./build/@NAME@          # on the desktop
emcmake cmake -B build-web && cmake --build build-web             # for the web: build-web/@NAME@/, a static folder
python3 tools/serve_web.py                                        # and serve it: http://127.0.0.1:8000/
```

It builds against a staged variant of the libwgf `wgf new` made it from: `WGF_ROOT` in `CMakeLists.txt`, and its `out/<platform>/<debug|release>`, by the build type (`-DCMAKE_BUILD_TYPE=Release`). Stage one there first with `tools/stage_variant.py <preset>` (`linux-x64-debug`, `wasm32-release`, ...), or name another with `-DWGF_OUT=<path>`. libwgf's `cmake/wgf_app.cmake` says what else can be set.

`src/main.zc` sets an 800 by 600 design, fitted to any window or screen with bars (`wgf_presentation_set`; libwgf's `wgf_presentation.h` has the other modes): draw in those coordinates whatever the window's size.

`src/main.zc`, with the `src/app.zc` it imports, is transpiled to C by `zc` at each build (on PATH, or `-DWGF_ZC=<path>`), with libwgf's Zen C binding on its import path (`import "wgf.zc";`): libwgf's `bindings/zenc/README.md` says what it declares and which zc it needs.

`zenc.server.json` tells zc's language server (`zc lsp`) the same paths, so an editor finds `wgf.zc` and libwgf's headers: written for this machine's desktop debug variant; change its second path to the variant you build against.

The web build serves as it is from `build-web/@NAME@/`, from any static server: `tools/serve_web.py` is one (standard library Python, which emsdk needs anyway; `--port` and `--directory` change where). It serves on the LAN too, at the address it prints, for a phone or another machine; `--host 127.0.0.1` keeps it to this one. VS Code's "serve @NAME@-web" task runs it, as "Launch (web)" does before it opens the page in Chrome. A server already on the port is left serving: it serves the new build. Its page is `web/index.html`, written from libwgf's the first time it builds for the web, and the program's to change. `assets/` is copied beside the program at each build, natively and on the web.

## Hot reload

```sh
cmake -B build -DHOT_RELOAD=ON && cmake --build build && ./build/@NAME@-hotreload
```

`@NAME@-hotreload` (desktop x86-64 Linux) runs `src/main-hotreload.zc`, a host that owns the window and all of libwgf, and hot reloads `src/app.zc` with the `Reloader` of zc's `feat/reload-harness` branch (its `HOT_RELOAD.md` has what a reload keeps and refuses), built by `zc_reload_host` from the `ZcReload.cmake` installed with that zc (in `share/zenc/cmake`; `-DZENC_CMAKE_DIR=` names another): save `app.zc` and the running program switches to it between two frames, its globals (the actors' handles, the counters) kept. `app_init` runs once, so an edit to it shows at the next start; `app_frame`'s show at once. A build error or a crash leaves the version before running. `@NAME@` itself, and the web build, link `app.zc` through `src/main.zc` as before, with none of this.
