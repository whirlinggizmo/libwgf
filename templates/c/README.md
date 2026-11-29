# @NAME@

A program on [libwgf](https://github.com/whirlinggizmo/libwgf), in C.

```sh
cmake -B build && cmake --build build && ./build/@NAME@          # on the desktop
emcmake cmake -B build-web && cmake --build build-web             # for the web: build-web/@NAME@/, a static folder
```

It builds against a staged variant of the libwgf `wgf new` made it from: `WGF_ROOT` in `CMakeLists.txt`, and its `out/<platform>/<debug|release>`, by the build type (`-DCMAKE_BUILD_TYPE=Release`). Stage one there first with `tools/stage_variant.py <preset>` (`linux-x64-debug`, `wasm32-release`, ...), or name another with `-DWGF_OUT=<path>`. libwgf's `cmake/wgf_app.cmake` says what else can be set.

`src/main.c` sets an 800 by 600 design, fitted to any window or screen with bars (`wgf_presentation_set`; libwgf's `wgf_presentation.h` has the other modes): draw in those coordinates whatever the window's size.

The web build serves as it is from `build-web/@NAME@/` (`python3 -m http.server` there): its page is `web/index.html`, written from libwgf's the first time it builds for the web, and the program's to change. `assets/` is copied beside the program at each build, natively and on the web.
