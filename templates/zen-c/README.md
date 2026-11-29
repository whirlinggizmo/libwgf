# @NAME@

A program on [libwgf](https://github.com/whirlinggizmo/libwgf), in Zen C.

```sh
cmake -B build && cmake --build build && ./build/@NAME@          # on the desktop
emcmake cmake -B build-web && cmake --build build-web             # for the web: build-web/@NAME@/, a static folder
```

It builds against a staged variant of the libwgf `wgf new` made it from: `WGF_ROOT` in `CMakeLists.txt`, and its `out/<platform>/<debug|release>`, by the build type (`-DCMAKE_BUILD_TYPE=Release`). Stage one there first with `tools/stage_variant.py <preset>` (`linux-x64-debug`, `wasm32-release`, ...), or name another with `-DWGF_OUT=<path>`. libwgf's `cmake/wgf_app.cmake` says what else can be set.

`src/main.zc` sets an 800 by 600 design, fitted to any window or screen with bars (`wgf_presentation_set`; libwgf's `wgf_presentation.h` has the other modes): draw in those coordinates whatever the window's size.

`src/main.zc` is transpiled to C by `zc` at each build (on PATH, or `-DWGF_ZC=<path>`), with libwgf's Zen C binding on its import path (`import "wgf.zc";`): libwgf's `bindings/zenc/README.md` says what it declares and which zc it needs.

`zenc.server.json` tells zc's language server (`zc lsp`) the same paths, so an editor finds `wgf.zc` and libwgf's headers: written for this machine's desktop debug variant; change its second path to the variant you build against.

The web build serves as it is from `build-web/@NAME@/` (`python3 -m http.server` there): its page is `web/index.html`, written from libwgf's the first time it builds for the web, and the program's to change. `assets/` is copied beside the program at each build, natively and on the web.
