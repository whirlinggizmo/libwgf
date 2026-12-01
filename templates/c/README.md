# @NAME@

An application on [libwgf](https://github.com/whirlinggizmo/libwgf), in C.

```sh
cmake -B build && cmake --build build && ./build/@NAME@          # on the desktop
emcmake cmake -B build-web && cmake --build build-web             # for the web: build-web/@NAME@/, a static folder
```

It builds against the libwgf the `WGF_HOME` environment variable names: an unpacked release of libwgf, or a libwgf checkout's `dist/` (`tools/stage_variant.py <preset>` stages a variant there: `linux-x64-debug`, `wasm32-release`, ...). A build folder retains the one it was first configured with. The variant is the build's: its compiler (native, or `emcmake` for the web) and its build type (`-DCMAKE_BUILD_TYPE=Release`). libwgf's `cmake/wgf_app.cmake` states what else can be set.

`src/main.c` sets an 800 by 600 design, fitted to any window or screen with bars (`wgf_presentation_set`; libwgf's `wgf_presentation.h` has the other modes): draw in those coordinates whatever the window's size.

The web build serves as it is from `build-web/@NAME@/` (`python3 -m http.server` there): its page is `web/index.html`, written from libwgf's the first time it builds for the web, and the application's to change. `assets/` is copied beside the application at each build, natively and on the web.

Ship `libwgf-THIRD_PARTY_NOTICES.md` with the application: the licenses of the code libwgf vendors, a few of which require that their notice go with every copy. Each build places it beside the application, natively and on the web. libwgf itself is zlib, which doesn't require it.
