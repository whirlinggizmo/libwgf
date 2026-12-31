# Building libwgf

CMake (3.21 or newer), Ninja, and Python 3 (3.12 or newer) build everything: the library, its tests, and the web builds. It doesn't use make, or anything in shell; every tool is Python, standard library only.

## Requirements

What every build on a platform requires is under Required; the rest is only for its row, and without it that part is skipped, which `tools/verify_builds.py` reports (`SKIPPING ...`).

### Linux

Required: CMake 3.21 or newer, Python 3.12 or newer, Ninja, a C compiler (gcc or clang, with their sanitizer runtimes for the sanitizer presets), and for the desktop presets the X11, OpenGL, and ALSA dev packages: `python3 tools/setup_system_packages.py install` installs them with apt, dnf, or pacman. An application that downloads (`wgf_asset_set_fetching`) uses the system's libcurl (`libcurl.so.4`) as it runs, loaded then and not linked; nothing is installed to build, and without it a download fails, logged with why. An application that makes a WebTransport session natively (`wgf_webtransport.h`) uses MsQuic the same way: loaded as the first session is made, from beside the executable first, else the system's (`libmsquic.so.2` on Linux, `msquic.dll` on Windows), and without it the session is CLOSED with why. A player's machine doesn't have it, so an application that makes a session ships it: each native variant stages its system's (`lib/<platform>/<variant>/libmsquic.so`, or `msquic.dll`; `tools/msquic.py` states where they are from: Linux's built with quictls linked in, requiring libc alone, Windows's Microsoft's own), which `wgf_app` copies beside the executable after each build (`cmake/wgf_ship.cmake`, libwgf's default way of meeting docs/BINDINGS.md's "Shipping an application"), and an Android variant's, which an APK is packed with (`cmake/wgf_apk.cmake`). Each does so only where the application names MsQuic, which only one that makes a session does. On Linux `tools/verify_builds.py` runs the tests with the pinned one on `LD_LIBRARY_PATH` (`tools/msquic.py`, fetched into the per-user cache once), so the WebTransport tests run against the MsQuic an application ships; CI also installs the system's `libmsquic`, which is loaded first where it is there. The tests skip where neither can be had. On Windows `tools/run_remote_windows.py` sends the pinned OpenSSL MsQuic with the tree, on PATH, which reads the PEM certificate the test's echo server starts with (Schannel's, which an application ships, doesn't). Under Wine the test skips: MsQuic's server requires socket calls Wine doesn't implement (SIO_CPU_AFFINITY among them; ListenerStart returns WSAEOPNOTSUPP). On Android the test runs on the phone, its echo server too, with the MsQuic `run_adb.py` pushes beside it; the listener's test is an APK there (its WebSocket client Java's), packed with the cached MsQuic. On Windows an application links `winhttp` (`wgf_app.cmake` does). On Android an APK that downloads is packed with the INTERNET permission. Whether it downloads from an http URL there is the application's choice: `ANDROID_HTTP allow` (the default, as on every other system) or `refuse` (https alone, Android's own default); `pack_apk.py --http`.

| For | Requires |
| --- | --- |
| the web presets | [Emscripten](https://emscripten.org/docs/getting_started/downloads.html), exactly the version in `cmake/emscripten-version.txt` (7.0.1): `emsdk install 7.0.1 && emsdk activate 7.0.1`, then `$EMSDK` set or `emcc` on PATH. It provides node, which runs the web tests, and the clang the API check uses |
| the browser tests | a Chromium-based browser: Chrome, Chromium, Brave, or Edge |
| the native window tests | Xvfb and Mesa (OpenGL on the CPU) |
| the Windows presets, cross-built | MinGW-w64 (`x86_64-w64-mingw32-gcc`), and to run their tests Wine (`wine64`, or Proton from Steam) |
| the Android presets | the Android SDK with the NDK `cmake/android-ndk-version.txt` names (27.3.13750724): `sdkmanager "ndk;27.3.13750724"`, then `ANDROID_HOME` set to the SDK (or `ANDROID_NDK_ROOT` to the NDK); to pack an APK, the build-tools and platform `cmake/wgf_apk.cmake` names (35.0.0, android-35) and a JDK; to run their tests or an APK, a device with USB debugging on, which `adb devices` lists |
| the API check without Emscripten | clang on PATH; without either, `check_api` is skipped |

### Windows

Required: CMake 3.21 or newer, Python 3.12 or newer, and Visual Studio with the "Desktop development with C++" workload, for the MSVC presets: they use Visual Studio's generator, which locates the compiler, so you don't need a developer prompt. The MinGW presets require Ninja; their compiler is set up for you (`tools/setup_mingw.py`).

### Set up by the tools

The build doesn't fetch anything. What the tools set up the first time it is required is downloaded, checked against its SHA-256, and stored in a per-user cache shared by every checkout -- `~/.cache/libwgf` on Linux, `%LOCALAPPDATA%\libwgf` on Windows, or `$LIBWGF_CACHE_DIR` -- and is safe to delete: on Windows the pinned MinGW-w64 (`tools/setup_mingw.py`), on Linux the Wine prefix the MinGW presets' tests run in (`tools/run_wine.py`), the pinned sokol-shdc for each system (`tools/setup_shdc.py`), which staging a native variant copies beside `wgf-pack-shader` when it is there, and the pinned MsQuic (`tools/setup_msquic.py`), whose Android build staging an Android variant copies into its folder for an APK to be packed with.

## Presets

Every build is a preset in `CMakePresets.json`, named `<platform>-<config>[-<feature>]` (CONVENTIONS, "Build"). Each machine lists the ones it can build: `cmake --list-presets`.

| Host | Preset | What it builds |
| --- | --- | --- |
| Linux | `linux-x64-debug` | the library and its tests, windowed |
| | `linux-x64-release` | optimized: benchmarks |
| | `linux-x64-release-headless` | optimized without a window or GPU: the actor benchmark (`tools/bench/measure_actors.py`), and a native server's build |
| | `linux-x64-debug-headless` | without a window or GPU (sokol's dummy backend), so every test runs anywhere |
| | `linux-x64-debug-tsan`, `-asan`, `-ubsan` | the headless tests under ThreadSanitizer, AddressSanitizer with LeakSanitizer, and UndefinedBehaviorSanitizer |
| Linux, Windows | `windows-x64-mingw-debug`, `-debug-headless`, `-release` | Windows with MinGW-w64: cross-built on Linux, tests under Wine |
| Windows | `windows-x64-msvc-debug`, `-debug-headless`, `-release` | Windows with MSVC, through Visual Studio's generator |
| Linux, Windows | `wasm32-debug`, `wasm32-release` | the web, WebGL2 and wasm SIMD (a browser of 2023 or later: Safari 16.4, Chrome 91, Firefox 89); tests under node, and in a browser where they require one |
| Linux, Windows | `wasm32-debug-headless` | the web without a canvas, Web Audio, or fetch: the native mixer (no device), asset layer, and file storage, in the wasm's own file system; every headless test, the binding's, and the feature test, under node |
| Linux | `android-arm64-debug`, `-release` | Android on 64-bit ARM, 8.0 (API 26) or later, OpenGL ES 3: an application is a shared library an APK's activity loads (`cmake/wgf_apk.cmake`); `-debug`'s tests are those that require an activity, each an APK, run on a device |
| Linux | `android-arm64-debug-headless` | Android without a window or GPU: every headless test, run on a device over adb, but those that require an activity |

A preset's CMake work goes to `build/<preset>/`. What it builds for others goes to `dist/` when it is staged (`python3 tools/stage_variant.py <preset>`), so an application or a binding doesn't require a libwgf checkout.

### What staging makes

Every variant is staged into the one tree, `dist/`, laid out as a release of libwgf is, so a checkout's `dist/` and an unpacked release are used alike: the `WGF_HOME` environment variable names one or the other, and is the one setting an application or a binding reads.

```
dist/                       ($WGF_HOME)
  bin/<os>-<cpu>/          the tools for a machine (linux-x64, windows-x64, macos-arm64):
                           wgf-pack-shader, and the sokol-shdc it runs; wgf-echo, the test
                           server, with the listener's shared library it is made on, its test
                           certificate, and the MsQuic it runs with
  include/                 the public headers, the same for every variant
  lib/<platform>/<variant>/  the archive (libwgf.a; MSVC's wgf.lib); a web variant's full host
                           beside it (wgf-host.js and .wasm, every call exported); a native
                           variant's MsQuic (libmsquic.so, msquic.dll), which an application
                           that makes a WebTransport session is shipped with; a desktop
                           variant's network layer as a library of its own, server and
                           clients, shared (libwgf-net.so, wgf-net.dll) for another
                           language's FFI and static (libwgf-net.a; wgf-net-static.lib)
  js/                      the JS binding (wgf.js), its typed layer (wgf-typed.js), their
                           declarations (wgf.d.ts, wgf-typed.d.ts)
  shaders/wgf.glsl         what a custom shader is written against
  cmake/wgf_app.cmake      the CMake a C application builds with (and emscripten-version.txt, the
                           Emscripten libwgf is built with; wgf_apk.cmake, which packs an APK, and
                           wgf_ship.cmake, which places what an application ships beside it)
  tools/trim_host.py       the trim step for an application compiled to JS from another language,
                           with the two modules it imports (hostlink.py, jsbinding.py)
  tools/pack_apk.py        the APK packer's front end, for a binding's Android build (it runs
                           cmake/wgf_apk.cmake beside it)
  tools/libwgf_export.zip  the Blender add-on, as Blender installs it
  web/page.html            the page a web application is shown in
  docs/                    the guides to libwgf's file formats, the same in every language:
                           scene-files.md and autopilot-files.md, and blender-addon.md, the
                           add-on's, cut from this file at staging
  libwgf-api.json          the API as JSON, for a binding's generator
  COMMIT                   the commit it was staged from, "-modified" after it where the tree had
                           changes not committed: what a binding reports as the engine's version
  VERSION  LICENSE  THIRD_PARTY_NOTICES.md
```

Only `lib/` is by variant: `<platform>` is `linux-x64`, `windows-x64-mingw`, `windows-x64-msvc`, `macos-arm64`, or `wasm32` (a library is its compiler's, so MSVC's and MinGW's apart), and `<variant>` the rest of the preset's name (`debug`, `release-headless`). `bin/` is by system alone, since a tool runs the same whatever compiled the library. Staging a variant writes the shared folders again and its own `lib/`, and retains the others'. libwgf's own tools copy the web host from there rather than link it again, and set `WGF_HOME` to `dist/` for what they build. An application builds against `dist/`, never `build/`. libwgf's own examples and benchmarks, built against it, are scratch, in `build/applications/<platform>/<variant>/`, and not part of it.

The engine's archive has the network layer in it, `wgf_net.h`'s calls included, so a game links `libwgf.a` alone. Linking `libwgf-net.a` beside it is harmless, in either order, unless one is linked whole (`--whole-archive`), when their symbols are duplicates. The shared `libwgf-net` isn't linked beside `libwgf.a`: each has a core of its own, so a handle or a log of one isn't the other's.

Every preset treats warnings as errors. A project that builds libwgf as part of its own doesn't, so a newer compiler's new warning can't break it; `-DWGF_WERROR=ON` or `OFF` decides either way.

## Linux

```sh
cmake --preset linux-x64-debug-headless
cmake --build --preset linux-x64-debug-headless
ctest --preset linux-x64-debug-headless          # unit tests, header checks, check_api, check_tools, check_lines
python3 tools/stage_variant.py linux-x64-debug-headless
```

The same four steps for any preset. A headless build runs frames at 60 a second until the application quits, or for `LIBWGF_HEADLESS_FRAMES` frames when that is set.

Two options choose the trigonometry (docs/ARCHITECTURE.md, "Trigonometry"), passed at configure (`cmake --preset <name> -DWGF_STANDARD_TRIG=ON`):

- `WGF_STANDARD_TRIG` (off): `wgf_trig.h`'s calls, and so the rotations', the easing curves', and everything else's, are the C library's: faster natively, and no longer the same bits on every target (the tests that check those bits against a hash skip that line).
- `WGF_EXACT_DRAW_TRIG` (on for the web, off natively): drawing's trigonometry is libwgf's own rather than the C library's. On the web that is as fast and removes the C library's from a page; natively it is a fifth as fast, and provides drawing with the same bits as the web's.

The C examples, in `examples/c/<layer>-<name>/`, are built against a staged variant, as an application outside libwgf would be. Three tools build, stage, and run them all, or the ones named:

```sh
python3 tools/run_smoke.py        # headless, 180 frames each: fails on a crash, a hang, or an error log
python3 tools/check_desktop.py    # in a window on a virtual display (Xvfb): fails on an error or an early exit,
                                  # and saves a screenshot of each in build/<preset>/check_desktop/
python3 tools/check_desktop.py --variant windows-x64-mingw-debug   # the Windows build, under Wine, the same way
python3 tools/check_web.py        # in a headless browser: fails one that doesn't start or logs an error,
                                  # and saves a screenshot of each in build/<preset>/check_web/
```

An application flies an autopilot -- a file of inputs and expectations ("Autopilot files", below) -- when `LIBWGF_AUTOPILOT` names one; on the web a page passes the module the file's text as `Module["wgfAutopilot"]`. Only an application that opts in has the runner: a C application calls `wgf_app_enable_autopilot()` before `wgf_app_run`; one that doesn't call it doesn't link any of it, and passed an autopilot reports it (`wgf_autopilot: FAIL (... no autopilot runner ...)`) and quits.

## The web

Configuring a web preset locates Emscripten through `$EMSDK` or the `emcc` on PATH, and fails unless it is exactly the pinned version, naming the command that installs it: its patch releases change behavior and output, so a size means something only from the same compiler. `LIBWGF_EMSCRIPTEN_VERSION=<version>` allows another on purpose, reported at every configure. The release web preset (`wasm32-release`) compiles for link-time optimization, so its staged archive contains LLVM bitcode: an application links it with the pinned Emscripten, and its link takes a few seconds longer (the examples and the web host link with `-flto`).

```sh
cmake --preset wasm32-debug && cmake --build --preset wasm32-debug && ctest --preset wasm32-debug
```

The tests run under node; the ones that require a real browser (IndexedDB, WebGL2's pixels) run in a headless Chromium-based browser through `tools/run_in_browser.py`, several visits in one browser context, and are skipped where there isn't one. `wasm32-debug-headless` builds the web without a canvas, Web Audio, or fetch, so every headless test runs under node, as the binding's does.

## Shaders

gfx's and the ui's shaders (`libwgf/gfx/src/shaders/*.glsl`, `libwgf/ui/src/shaders/*.glsl`) are written once in sokol-shdc's annotated GLSL and compiled into headers for GL 4.1 and WebGL2 by `gen_shaders.py`, which are committed: building never runs the compiler, the pinned sokol-shdc that `setup_shdc.py` downloads. The model shader's fragment shaders, variants of one, are stored as the functions they share, each once, which the layer joins (`share_functions`), in four groups: every application with a 3D layer links the first, and those of environments, of shadows, and of a draw with both are linked with the part that installs them (`wgf_gfx_layer3d_shader_environment.c`, `_shadows.c`). Every shader is stored without its spaces and with its numbers in the fewest digits that are the same 32-bit float (`minified`), as a page downloads its text.

Custom material shaders (`wgf_shader.h`) are written against `libwgf/gfx/shaders/wgf.glsl` and packed into a `.wgfshader` file by `wgf-pack-shader`, a tool in C (`libwgf/gfx/pack_shader/`) that every native variant builds and stages in `bin/<os>-<cpu>/`, with the pinned sokol-shdc it runs copied beside it from the per-user cache (staging never fetches it: `setup_shdc.py --for <os>-<cpu>` does). The staged tree contains both, as `bin/<os>-<cpu>/wgf-pack-shader` and `shaders/wgf.glsl`, so an application outside libwgf, in any language, packs its own without Python: it runs from there, locating them beside it. The examples' (`examples/shaders/*.glsl`) are packed into `examples/assets/shaders/` by `gen_shaders.py` and committed.

```sh
python3 tools/gen_shaders.py           # every shader's header, and the examples' packed shaders, again (--check: fail if stale)
dist/bin/linux-x64/wgf-pack-shader name.glsl  # a custom shader packed into name.wgfshader (-o: elsewhere)
python3 tools/gen_brdf_lut.py          # the environments' BRDF table header again (--check: fail if stale)
python3 tools/setup_shdc.py            # the pinned sokol-shdc, downloaded once into the per-user cache; prints its path (--for: another system's)
```

## The test server

`wgf-echo` (`libwgf/net/echo/`), a native variant's tool staged in `bin/<os>-<cpu>/`, is the server libwgf's network checks run against, and a binding's or a game's own, made on the network listener's shared library (`wgf_net.h`), as a server in another language is: a WebSocket on a TCP port and WebTransport on the UDP port of the same number, each echoing what it receives (its source states each step: the text or datagram "close" ends it with a code and reason). Staged beside it are the test certificate (`wgf-echo-cert.pem`, `wgf-echo-key.pem`, whose key is public: for tests alone) and the MsQuic it runs with: Linux's, and on Windows Microsoft's OpenSSL build, which reads a PEM certificate where the Schannel one an application ships doesn't (`tools/msquic.py`).

Its certificate is `--cert` and `--key`, else the files the environment's `WGF_ECHO_CERT` and `WGF_ECHO_KEY` name (one from mkcert, say, which the machine's browsers trust), else the test certificate. It prints its addresses and the certificate's SHA-256, which a client pins it by (`wgf_webtransport_create`, a browser's `serverCertificateHashes`); with a certificate a browser trusts, a client doesn't pin it. Both listen on every address, so a phone or another machine reaches it. Its WebSocket is `ws://`, or with `--wss` `wss://` on the certificate: a browser accepts `wss://` only from a certificate it trusts (it can't pin one, as WebTransport's is). In a browser, a page from `http://localhost` (a phone's, through `adb reverse`) reaches both; a page from elsewhere requires a secure page for WebTransport, and `wss://` with a certificate it trusts.

```sh
dist/bin/linux-x64/wgf-echo                       # serves until stopped (Ctrl-C); --port N, --cert/--key, --wss; --help
dist/bin/linux-x64/wgf-echo --stdin               # until its standard input ends, as tools/check_features.py starts it
python3 tools/setup_msquic.py                     # the pinned MsQuic, downloaded once into the per-user cache: Android's by default (--for: linux-x64, windows-x64, windows-x64-openssl)
```

## The bindings

```sh
python3 tools/gen_binding.py           # the JS binding, libwgf-api.json, and the host's exports, from the headers (--check: fail if stale)
python3 tools/build_host.py            # the full web host for a variant (default wasm32-release), wgf.js beside it
python3 tools/check_js_binding.py      # the JS binding: generated, its types, every JS example in a browser, and text input in one
python3 tools/check_features.py        # the feature test, reaching every public call, under node and in a browser
python3 tools/bench/measure_calls.py   # what a call costs from JS, through the JS binding
python3 tools/bench/measure_frames.py --write   # each game's frame times, on the reference machine, into the benchmarks
```

How the bindings map the C calls is [BINDINGS.md](BINDINGS.md); how to use the JS binding, [bindings/js/README.md](../bindings/js/README.md). The JS binding's type test requires TypeScript 7.0.2 (`npm install -g typescript@7.0.2`, or `TSC` naming a tsc), the version CI installs; without it the step is skipped, and reports it.

## Games: the `wgf` tool

`wgf` (at the repository's root) creates and works on a game, run in the game's directory. To run it as `wgf` from anywhere, put the repository on PATH (`export PATH="$PATH:$HOME/path/to/libwgf"`, in your shell's profile to keep it). On Windows `wgf <command>` works the same in cmd and PowerShell: `wgf.cmd` beside it runs it with Python (`py -3` when the Python launcher is there, else `python`), so with the repository on PATH (`setx PATH "%PATH%;C:\path\to\libwgf"`) it is `wgf` everywhere, and without, `<libwgf>\wgf.cmd`. `wgf new` reports which to type.

```sh
./wgf new ~/games/rocks             # a game in JS, from templates/js/
cd ~/games/rocks
wgf serve                           # in a browser, rebuilt as a module, a shader, or an asset is saved, and the page loaded again
wgf serve --no-reload               # rebuilt only: the page is left for you to load again
wgf build [--web | --headless]      # into build/<target>/
wgf run [--frames N | --autopilot FILE]   # headless, under node
wgf autopilot autopilot/smoke.autopilot [--web]   # an autopilot run: PASS or FAIL; --web saves its screenshots
wgf screenshot --frame 60 [--autopilot FILE]   # the web build at a frame, as a PNG
wgf dump --frame 60 [--autopilot FILE]         # the ecs's world, as a scene file's text
wgf export [--autopilot FILE]       # export/web (a trimmed host and binding, minified), smoke-tested or flown by FILE
```

The tool builds a game against the web variants staged in `dist/` (`wasm32-debug-headless` under node, `wasm32-debug` for a page, `wasm32-release` for an export) and never builds or stages libwgf itself: after changing libwgf, stage the variant again (`python3 tools/stage_variant.py wasm32-debug`) for a game to see it. A game is JavaScript: its modules in `src/`, its page in `web/`, and `wgf.json` specifying `"lang": "js"`. Its modules are copied beside the web host and the JS binding rather than compiled, and an export trims both to what its modules call and minifies every JS file. Headless (`run`, `autopilot`, `dump`) it runs under node on the headless web host, whose null adapters (no window, GPU, or audio device) allow it to run at full speed: `tools/wgf/node_run.mjs` runs it, and `node_host.mjs`, its `wgf-host.js` in `build/headless`, creates that host with its assets in the host's storage and its autopilot named by `LIBWGF_AUTOPILOT`. It doesn't have a desktop build. A shader's source saved (the game's `shaders/*.glsl`) is packed again into `assets/shaders/` by `wgf serve` (the staged `wgf-pack-shader`, staging this machine's debug-headless variant the first time it is required). `wgf new <dir> --lang c` creates an application in C (from `templates/c/`): a CMake project whose `wgf_app` (`cmake/wgf_app.cmake` in the staged tree) builds it against the libwgf `WGF_HOME` names (this checkout's `dist/`, or a release), natively or with `emcmake` for the web. The other commands are a JS game's; its README explains how to build and run it.

`wgf --help`, and each command's, explains the rest. An autopilot FILE is a path, or a file in the game's autopilot folder by its name (`wgf autopilot lap.autopilot`). The web export writes its assets' manifests (`tools/gen_manifest.py`) over what it exports, so a game that sets the root one (`wgf_asset_set_manifest("manifest.json")`) doesn't store one in its `assets/`; under `wgf serve` it doesn't have one, and its files are cached as the cache mode specifies. `run`, `autopilot`, `screenshot`, and `dump` accept `--query "enemies=200&seed=1"`, the page's query the game runs with, in a browser and under node alike (`wgf_app_get_option` and `location.search` read it). `autopilot --web` and `screenshot` accept `--size WxH`, the page's viewport (default 1024x900): a browser drawing on the CPU draws a smaller one faster, Wardens' frame 60 in 7.9 s at the default and 3.6 s at 512x288. `wgf screenshot` and `wgf dump` with `--autopilot` leave out the file's own screenshot and dump lines, and report it, so the one requested is the one produced. A game doesn't name a libwgf: it is built against the libwgf whose `wgf` runs, from its staged variants.

### Autopilot files

An autopilot flies an application without anyone at it: inputs at frames, and expectations on probes (`wgf_probe.h`), the numbers an application publishes. `wgf autopilot`, `wgf run --autopilot`, and the checks run them; natively the file `LIBWGF_AUTOPILOT` names is flown, and on the web a page passes the module the file's text as `Module["wgfAutopilot"]`. The runner is opt in: the `wgf` tool's own builds have it (the full host, which the JS binding's run turns on; a C application's, `wgf_app_enable_autopilot`), and what `wgf export` ships doesn't (each export is smoke-tested with it, then built again without it: 13 KB of gzip off Wardens' page), unless `--keep-autopilot`, so a deployed page can be flown. A line each, `#` starting a comment:

```
wgf-autopilot 1                 the first line: the format and its version
seed <int>                      the global generator's seed, set before the application's init
allow error <text>              an error whose text contains <text> doesn't fail the run (below); a
                                line each, before the commands
at <frame> <command>            a command at a frame, frames counted from 0
```

where a command is one of

```
key down|up|tap <key>           a key by name (wgf_keyboard.h's, lower case: a, 1, space, enter,
                                left, left_shift, f1...); tap is down at this frame and up at the next
text <characters>               typed characters (UTF-8, the rest of the line)
mouse move <x> <y>              the pointer, in logical pixels
mouse down|up|click <button>    left, right, or middle; click is down, then up the next frame
mouse scroll <dx> <dy>
pad <n> connect|disconnect      pad 0 to 3 (an autopilot's pads replace the real ones)
pad <n> down|up|tap <button>    wgf_gamepad.h's, lower case: south, dpad_up, start...
pad <n> axis <axis> <value>     left_x, left_y, right_x, right_y (-1 to 1), left_trigger,
                                right_trigger (0 to 1)
touch down|move|up <n> <x> <y>  finger 0 to 7, in logical pixels: down where it lands, move where
                                it went, up where it lifted
expect <probe> <op> <number>    after the frame: ==, !=, <, <=, >, or >= against a probe;
                                a probe not set fails
expect <probe> == "<text>"      the same against a text probe (wgf_probe_set_text; the UI's
                                focus is `ui.focus`), == or != alone, \" and \\ escaped
wait <probe> <op> <number> [within <s>]
                                after the frame, until the probe holds: the autopilot stays at this
                                frame while the application's frames go on, so every later line maintains its
                                distance from the wait (a load's end, which takes real time, comes at
                                the same point on every machine); past 30 real seconds (or <s>, for
                                a wait that can take longer on a slow machine), a failure, and the
                                autopilot goes on
log <text>                      the text, logged, to mark a point in the run
screenshot <name>               "wgf_autopilot: SCREENSHOT <name>" logged, for a tool watching the
                                run to save the frame: `wgf autopilot --web` saves each as
                                build/screenshots/<name>.png (--screenshots another folder), as
                                near its frame as the browser's capture allows
dump                            after the frame, each optional part's state as text (the ecs's
                                world, as a scene file), logged a line at a time
rotate                          the device turned: the window's width and height swapped (on the
                                web the canvas's size on the page), and the run a phone's, so a
                                game made for one orientation (wgf_presentation_set_orientation)
                                is suspended while the window is the other way
end                             after the frame: the run's result logged, and quit
```

For example, a game started, a thrust and a shot, and what should follow:

```
wgf-autopilot 1
seed 1
at 1 wait ready == 1            # the game's files loaded, however long that takes here
at 30 key tap enter             # start the game
at 40 key down up               # thrust...
at 100 key up up
at 100 key tap space            # ...and fire
at 101 expect bullets >= 1
at 120 end
```

`wait` accepts text as `expect` does. `core.loading`, the loads in flight, is a number every application's autopilot reads as a probe, so `at 0 wait core.loading == 0` waits for the files the application's init requested. While an autopilot runs, `window.orientation` is `"landscape"` or `"portrait"`, and `window.orientation_correct` is 0 while a game made for one orientation is held the other way (and suspended), so `at 30 rotate` then `at 32 expect window.orientation_correct == 0` checks a game's turn. Inputs at a frame are delivered before its ticks; expectations are checked after it: `at 10 key down space` is received by frame 10's ticks, so `at 10 expect shots == 1` holds if they fire on the press, and `at 9 expect shots == 1` doesn't. While an autopilot runs, time is the autopilot's: every frame lasts a sixtieth of a second, whatever the display does, so ticks, and the random numbers a seed yields, produce the same run everywhere. A headless run doesn't wait for a display; with a window it is shown at 60 frames a second at most, whatever the display's rate. The run's result is logged, "wgf_autopilot: PASS (0 of <n> expectations failed, <frames> frames)", or FAIL with how many failed, with an error for each expectation that failed, naming the probe and its value. **An error logged fails the run too**, libwgf's or the application's (`wgf_log_error`, `Log.error`), from the application's init on, whatever the expectations: the first is named, with how many there were. An error a run is meant to cause is let through by an `allow error` line with part of its text. A warning doesn't fail a run. An autopilot that can't be read, or an application that quits before its end, is an error too. Errors are what the tools judge a run by. Natively a run that fails also ends the process with exit status 1, so a script or CI reads the result from the status; on the web there isn't an exit code; `wgf autopilot` prints each one under its FAIL. In a browser a run may take two minutes, and its last frame's at 3 frames a second (a headless browser drawing 3D in software on a CI runner's few cores can be that slow), and each `wait`'s 30 seconds, before it is ended as one that never ended; `--timeout` sets another.

**Recording one** (natively): a build made to record (`wgf_app_record_native.c`, which isn't installed by a public call yet: ROADMAP.md, "Recording autopilots"; the only build with the recorder in it: an application that writes keystrokes to a file is what antivirus takes for a keylogger, so it isn't included in any other build, or in an export), run in a window with `LIBWGF_AUTOPILOT_RECORD` naming the file, played by hand, every input written as it reaches the application -- keys, typing, the pointer where it ended up each frame, its buttons and scroll, each finger (where it landed, ended up each frame, and lifted), and each pad's buttons and axes (to a hundredth) at each frame's start -- with the seed first, an `end` at the last frame, and the probes' last values as comments to write its expectations from. The run maintains the autopilot's time while it records (a sixtieth of a second a frame, paced to 60 a second), so flown back it provides the application the same inputs at the same ticks, and the same run, as long as the application draws its randomness from the global generator, `WGF_RNG_GLOBAL` (the seed is the autopilot's). Then add its `expect` lines, and fly it with `wgf autopilot`. A page isn't recorded this way: a page records its own input with `wgf_replay.h` (below). The pads connected are recorded too, a worn stick's drift included, and flown back in place of the real ones: give a stick's binding a threshold above its drift. When the application's init has loads in flight as the recording starts, the recording waits for them (`at 0 wait core.loading == 0`), counts its frames from the frame they ended, and writes what was received during them at 0, so a replay holds it through its own load and every later input lands at the same point after the load, however long that takes; a game whose play starts on its own when its load ends still starts at a different frame than an input would, so start play on an input (a key, a button) where you can.

**Recorded by the application itself** (`wgf_replay.h`): an application records its own input as it runs, into text in this format, on every platform, the web included, and plays any autopilot back as a replay (its inputs; the rest of its lines are an autopilot run's). Its recordings start with `wgf-autopilot 1` and the pointer where it was, count frames from the frame after recording started, and end with an `end` at their last frame; they don't have a `seed` (the application seeds the global generator itself), so one flown as an autopilot provides the application the same input from its start.

### Scene files

A scene file is a text file of actors -- their kinds, components, and behaviors -- and prefabs, the trees a game creates at run time (`wgf_scene_file.h`). `wgf_world_dump` and `wgf dump` write the simulated actors in the same format, so a dump loads again as a scene. Like Godot's `.tscn` it is a line per fact, so a scene file diffs and merges line by line; and like `.tscn` a tree is written flat, each actor a block naming its parent by path, never blocks inside blocks. A line each, `#` starting a comment, words split by spaces:

```
wgf-scene 2                     the first line: the format and its version
collider_layers <name>=bits ... the file's names for collider layers, outside any block
prefab <path>                   a prefab's actor, until its end: created by wgf_prefab_spawn
actor [<path>]                  an actor created by wgf_scene_file_spawn, until its end
  from <prefab>                 (first) starting as that prefab's tree, the lines after it
                                changing its top actor
  from <file> <prefab>          the same, of another scene file
  <kind> key=value ...          what the actor is: one kind line at most, none a plain actor
  <component> key=value ...     a component, with its settings
  behavior name=<name> key=value ...   a behavior added, the other keys its parameters;
                                without name=, the last one's parameters changed
end
```

A path is the actor's name, or its parent's path, `/`, and its name: `prefab ship` and then `prefab ship/flame` is the ship with an actor named `flame` under it. A parent comes before its children in the file, and the two are both prefabs or both actors; an `actor` without a name doesn't have children. An actor's name is the one `wgf_actor_find` and `wgf_layer2d_find_actor` look for. Settings not specified retain their defaults; a kind or component line given twice changes the first.

**A prefab of another file** is named by the file's path, from the assets folder as every path in a scene file is, and its name there: `from "props/torch.scene" torch`. It is that prefab as if it were written in this file: the lines after `from` change this copy, blocks under its path add to it, and the file it is in may place prefabs of others. Its files load with this one, so nothing arrives later. The prefab stays the other file's: `wgf_scene_file_find_prefab` doesn't find it in this one, and two files may each have a prefab of one name. Where the file, or the prefab in it, is missing, the rest loads, the error names both, and the placeholder checker is in its place: a cube of 1 on a 3D layer (plain magenta in an application without glTF), a square of 32 on a 2D one (`wgf_render_set_placeholder` replaces the checker). A file that comes to start as a prefab of its own is refused. Saved while a game that reloads its files runs, a file changes each copy that another placed.

A value is a number, a list of numbers (`1,2,3`), a color (`#RRGGBB` or `#RRGGBBAA`), a word (`true`, `wrap`), or text in double quotes (`"a \"b\" \\ c"`, with `\"` and `\\` escapes). A behavior's parameter starting with `@` refers to another actor: `@start_gate` is the one actor so named on the layer, `@car/wheel_rl` a path from it, `@./flame` a path from the actor itself, `@../gun` from its parent. It is found once, when the scene file's actors are all created (or the prefab is spawned), and retained: the behavior reads it with `wgf_behavior_get_param_actor`; one that doesn't find it is warned. The kinds and their keys:

```
shape2d    rectangle=w,h | circle=r | line=x0,y0,x1,y1 | polygon=x,y,x,y,...
           outline=t  corner=r (a rectangle's corners' radius)  color=#..  pivot=x,y (default 0.5,0.5: centered)
sprite     texture="path"  source_rect=x,y,w,h  size=w,h  pivot=x,y  tint=#..
           alpha=opaque|mask|blend|add  cutoff=c  facing=camera|camera-y|up|free
           pick_alpha=a (picked only where its texels' alpha reaches a, wgf_sprite.h)
           (on a layer3d: wgf_sprite.h)
text       string="..."  font="path"  size=s  color=#..  wrap=w
           align=left|center|right,top|middle|bottom  facing=camera|camera-y|up|free
           outline_width=N  outline_color=#RRGGBBAA  shadow_offset=X,Y  shadow_color=#RRGGBBAA
emitter2d  texture="path"  source_rect=x,y,w,h  frames=columns,rows,count,per_second  rate=r
           emitting=true|false  max=n  life=min,max  spawn_box=hw,hh | spawn_ellipse=rx,ry
           spawn_shell=true|false  velocity=x,y[,spread[,variance]]  gravity=x,y  drag=d
           normal_velocity=speed[,variance] (outward from the spawn shape)
           inherit=f  stretch=s  aligned=true|false  wander=distance,per_second
           orbit=min,max  pulse=per_second,depth  local_space=true|false
           size=start,end[,variance]  color=#..,#..  size_keys=t:s,...  color_keys=t:#..,...
           (a curve's keys, up to 8, each t 0..1 of a life, in place of size= and color='s
           two)  palette=#..,...  spin=min,max
           alpha=opaque|mask|blend|add  cutoff=c  seed=n  ending=true|false
           lingering=true|false (wgf_emitter2d.h), and as it is created, placed: prewarm=s,
           burst=n (that many at once) (in an application with emitters: one that creates one,
           as a game is whose scene files name one; elsewhere a plain actor, warned)
emitter3d  as emitter2d, in 3D: spawn_box=hx,hy,hz | spawn_ellipsoid=rx,ry,rz,
           velocity=x,y,z[,spread[,variance]], gravity=x,y,z, and lit=0..1, light_layer=bits
           (wgf_emitter3d.h; created once a layer3d has been, as a model is)
decal3d    texture="path"  normal_texture="path"  size=w,h,d  tint=#..  roughness=0..1 (-1: the surface's)
           emissive=#..  emissive_intensity=i  decal_mask=bits (wgf_decal3d.h): a picture laid on what
           is under it (in an application that has enabled decals, wgf_app_enable_decals)
trail3d    edge_start=x,y,z  edge_end=x,y,z  emitting=true|false  life=seconds  color=#..,#..
           alpha=add|blend (wgf_trail3d.h): the ribbon its edge leaves as it moves (in an
           application that has enabled trails, wgf_app_enable_trails)
model      a glTF file, path="path" (its nodes created under it once it loads; in an application
           with glTF, one that calls wgf_mesh_create, as a game's exports are), or a
           generated mesh (wgf_mesh.h), its create call's parameters in order:
           plane=w,l,subdivisions | cube=w,h,l | sphere=r,rings,segments |
           cylinder=r,h,segments | cone=r,h,segments | capsule=r,h,rings,segments |
           torus=r,thickness,rings,segments; and tint=#.., cast_shadows=true|false,
           receive_shadows=true|false (wgf_model.h; both true by default) (created once a
           layer3d has been, as it is drawn on one: before, a plain actor, warned);
           roughness=0..1  metallic=0..1: each of its mesh's slots is drawn with a material
           of the model's own (wgf_model_set_material), a copy of the mesh's with that
           number, so a prefab's paint or glass is retained without code; refused, warned, on
           a glTF file's root (which doesn't draw: set them in a node's block), a model
           without a mesh, and a custom material
camera2d   zoom=z (wgf_camera2d.h): a 2D layer's camera, the layer naming it (camera=@<name>)
clip2d     size=w,h (wgf_clip2d.h): what is under it clipped to its rectangle (a panel, a scrolling list)
           (in an application that has enabled clips, wgf_app_enable_clips)
camera3d   fov=radians  clip=near,far  orthographic=true|false  ortho_height=h (wgf_camera3d.h)
light      type=directional|point|spot (directional without it; what it is created as)
           color=#..  intensity=i  range=r  cone=inner,outer (a spot's, radians)
           specular=0..1 (how much of its highlight shows)  priority=n (taken before lights of a lower one)
           shadows=true|false  shadow_distance=d  shadow_map_size=n  shadow_strength=s
           shadow_filter=hard|soft|softer  shadow_color=#..  shadow_bias=constant,slope
           (wgf_light.h; created once a layer3d has been, as a model is: before, a plain actor, warned;
           shadows=true: after wgf_app_enable_shadows, skipped with an error without it)
layer2d    camera=@<name> (an actor on it, or "" for none: wgf_layer2d.h)
layer3d    camera=@<name>  ambient=#..  ambient_intensity=i  tonemap=none|neutral|aces
           exposure=stops  culling=true|false  depth_cleared=true|false (drawn over the layers
           before it)  environment="path" (an HDR image that lights
           it; "" none)  environment_intensity=i  environment_rotation=radians (both after
           environment=)  background="path" (drawn behind it)  background_blur=b
           (wgf_layer3d.h; an environment after wgf_app_enable_environments: without it none,
           an error logged)
           (a layer: a top actor alone, in a file that describes a whole scene, below)
each kind  visible=true|false (wgf_actor.h, true by default): false, the actor's own output
           isn't drawn, its children as they are -- a body's model that collides unseen;
           pickable=true|false (true by default): false, a pick and the pointer pass
           through it (wgf_layer2d_pick, wgf_layer3d_pick, wgf_pointer.h)
```

and the transform and the components:

```
transform  position=x,y,z  rotation=x,y,z (radians)  scale=x,y,z
motion     velocity=x,y,z  spin=x,y,z  damping=d  max_speed=s
bounds     rect=x,y,w,h  mode=wrap|clamp|destroy|bounce  margin=m  visible_area=true|false
lifetime   seconds=s
collider   radius=r | rectangle=w,h | box=w,h,d | polygon=x,y,x,y,... (3 to 16 points) | segment=x0,y0,x1,y1
           offset=x,y  collision_layer=bits  collision_mask=bits  collidable=true|false
arcade2d     size=w,h  velocity=x,y  gravity=g  max_fall=s (0: no limit)  solid_mask=bits
arcade3d     size=w,h,d  velocity=x,y,z  gravity=g  max_fall=s (0: no limit)  solid_mask=bits
           (arcade2d: after wgf_app_enable_arcade2d; arcade3d and a collider's box or mesh: after _arcade3d)
voice      sound="path"  streamed=true|false  volume=v  pitch=p  pan=p  loop=true|false
           play=true|false (played as it is created)
body3d     type=static|dynamic|kinematic|sensor|character  shape=box|sphere|capsule|convex|mesh
           size=x,y,z (a box's, m)  radius=r  height=h (a capsule's, end to end)
           model=@./<path> (what a convex or mesh shape is read from; without it, the models at and under it)
           offset=x,y,z (its shape's center from the actor)  mass=kg (0: its shape's)
           mass_offset=x,y,z (its center of mass from its shape's)  friction=f  bounce=b
           damping=linear,angular  collision_layer=bits  collision_mask=bits (15 each)  velocity=x,y,z  spin=x,y,z
vehicle    wheels=<child>,<child>,... (its children, left and right pairs, front first)
           radius=m  width=m  suspension=m (travel)  stiffness=Hz  damping=d (1 just enough)
           steering=radians  grip=g (1 a road tire's)  anti_roll=N/m  engine_torque=Nm
           max_rpm=rpm  gears=<ratio>,... (forward, lowest first)  drive=front|rear|all
body2d     type=static|dynamic|kinematic|sensor|character  shape=box|circle|capsule|polygon|segment|chain|loop
           size=w,h (a box's)  radius=r  height=h (a capsule's, end to end)
           points=x,y,x,y,... (a polygon's 3 to 8, a segment's 2, a chain's or loop's)
           offset=x,y  mass=kg (0: its shape's)  friction=f  bounce=b  rolling_resistance=r
           damping=linear,angular  step_height=h  max_slope=radians (a character's)
           gravity_scale=s  fixed_rotation=true|false  bullet=true|false  collision_layer=bits  collision_mask=bits
           velocity=x,y  spin=radians/s (all in the layer's units: wgf_physics2d_set_units_per_meter)
joint2d    type=revolute|distance|prismatic|wheel|weld  target=<name> (on the layer; none: the world)
           anchor=x,y (on the actor)  target_anchor=x,y (a distance joint's other end)  axis=x,y
           length=l  limits=lower,upper  limited=true|false  motor=speed,most  spring=hertz,ratio
           collide_connected=true|false  break_force=f
```

**Collider layers by name.** A `collider_layers` line, outside any block and above its uses, names layers for the file: `collider_layers ship=1 rock=2 bullet=4`. A `collision_layer=`, `collision_mask=`, or `solid_mask=` below it, of a collider, an arcade body, or a physics body, is then written with the names, several joined by `|`: `collider radius=24 collision_layer=rock collision_mask=ship|bullet`. A value written as a number is a number as before. A name the file doesn't have, a name written twice, and more than 32 names fail the file. The names are the file's alone: they are replaced by their numbers as the file is read, a dump writes numbers, and the game's code uses the same numbers.

**A whole scene** is a file too (`wgf_scene_create_from_file`, `wgf_scene.h`). A file with a layer (a top actor with a `layer2d` or `layer3d` line) or a `scene` line describes one scene: its layers are its top actors, in the order they draw, and every other actor is a block under one of them (`actor world`, then `actor world/player`). A layer's `camera=` is a reference to an actor on that layer, found once everything under the layer is created. The scene's own settings are a `scene` line in a top actor of its own, which is the scene: its name is the scene's, its behaviors and components are added to the scene, and it doesn't have actors under it.

```
scene      opaque=true|false  pausing=true|false  wait_loads=true|false (wgf_scene.h)
```

```
wgf-scene 2
actor pause                     the scene itself: its settings and its behaviors
  scene opaque=false
  behavior name=PauseMenu
end
actor menu                      a layer, drawn first
  layer2d camera=@view
end
actor menu/view
  camera2d zoom=2
end
actor menu/title
  text string="Paused"
end
```

In such a file a top actor that isn't a layer is refused, as are a layer in a prefab or inside another actor, and a second `scene` block; and the file isn't spawned (`wgf_scene_file_spawn` returns 0, logged), a layer never being placed under a parent. Its prefabs are spawned as any file's. A file without layers is content, spawned under a layer made in code, and can hold cameras and lights too. A scene's file loaded again in place changes the scene as it changes actors: its settings, a layer new to the file created and added in the file's order, one gone destroyed, a light of another type made again, and each layer's camera found again.

**A glTF file's nodes** are blocks too. Under an actor with `model path=`, a block whose path names one of the file's nodes (`actor track/road`, the file's node `road`) is that node: an actor isn't created for it, its lines are applied to the node the file created, and the blocks under it likewise; a block that doesn't name a node of the file is a new actor there. The file's nodes in between don't require blocks of their own: `actor track/gates/gate_0/checkpoint` is written without blocks for `track/gates` and `track/gates/gate_0`, which the file creates; a part in between that isn't a node of the file isn't created, nor what is written under it, warned. Away from a glTF file's model a block's parent is still a block written above it. The node's kind is the file's, so its block's kind line, if any, is the file's kind's and only changes it (`model tint=`, `roughness=0.2`, `cast_shadows=false`). They are created once the file has loaded, the scene file deferred until then, and the references in that tree are found then; a failed file doesn't create any of them, warned. A dump writes a file's actors the same way: its root as its `model path=` block, and a node only where it, or something under it, has more than the file provides it. So a track's surfaces each receive their own body in the scene file:

```
actor track
  model path="track/track.glb"
end
actor track/road
  body3d type=static shape=mesh friction=1
end
actor track/ground
  body3d type=static shape=mesh friction=0.7
end
```

`body3d` and `vehicle` are physics' (`wgf_body3d.h`, `wgf_vehicle.h`), and `body2d` and `joint2d` 2D physics' (`wgf_body2d.h`, `wgf_joint2d.h`): each refused until the application has enabled its physics (`wgf_app_enable_physics3d`, `wgf_app_enable_physics2d`; a vehicle also `wgf_app_enable_vehicles`, a body of `type=character` `wgf_app_enable_characters`), and the first one starts it. An `emitter2d` or `emitter3d` likewise requires `wgf_app_enable_emitters`, a `clip2d` `wgf_app_enable_clips`, and a `model path=` `wgf_app_enable_gltf`: each optional part is off until its enable (`wgf_app.h`), and a line that asks for one before then is skipped, with one error naming the call. A convex or mesh body is read from the models at and under its actor, each one's transform, scale included: a glTF file's nodes each their own triangles, and the body created once the files have loaded.

For example, a ship with its flame, a rock prefab and a smaller one from it, and a ship placed:

```
wgf-scene 2
prefab ship
  shape2d polygon=18,0,-12,-11,-6,0,-12,11 outline=2 color=#7FD4FF
  motion damping=0.35 max_speed=420
  behavior name=Ship lives=3 target=@start_gate
end
prefab ship/flame
  emitter2d rate=70 emitting=false life=0.12,0.3 direction=3.14159
end

prefab rock
  shape2d circle=40 outline=2
  collider radius=40 collision_layer=2 collision_mask=5
  behavior name=Rock size=3
end
prefab rock_small
  from rock
  collider radius=11
  behavior size=1
end

actor start_gate
  transform position=400,300,0
end
```

Paths in values name files as `wgf_texture_create` and the others accept them, through the asset layer. A file of more than 4 MB, a line of more than 4096 bytes, an unknown line, kind, component, or key, a second kind, a value of the wrong shape, a duplicate or unknown prefab, a path whose parent isn't above it, a block inside another, a tree deeper than 32, or a block left without its `end`, is refused: the scene file FAILED, each bad line logged with its number.

Room is reserved for structured values (milestone 3's lists and nested data) without giving up a line per fact: a key with `.`, `[`, or `]` in it (`wheels[0].radius=0.34`) is refused now, so it can mean a field of a list or a record later and a file written today doesn't read differently then.

**Version 1** (`wgf-scene 1`, before actors) is refused with a line stating so; `tools/update_scene.py FILE...` updates a file in place. The rule: `entity` becomes `actor`; a block's first kind line is its actor's own, and each further one becomes an actor under it named after its kind (`actor ship/emitter2d`), as a version 1 entity drew each of its kinds from its own place; an unnamed entity with such a part is named `_<n>`; everything else stays the actor's. A block `from` a prefab that adds a kind its prefab hasn't is left for a hand to write, the line named. A JSON form of a scene file, created and read outside the runtime, is ROADMAP's.

### The Blender add-on

`libwgf_export` exports a `.blend` file as a `.glb` that a libwgf game loads, with an action's markers as its clip's events, and, where it is asked for, a scene file with what is hidden, what collides, and what behaves. It requires Blender 4.2 or newer. It is installed from `tools/libwgf_export.zip` of an unpacked libwgf: in Blender, Preferences, Get Extensions, Install from Disk; or from a command:

```sh
blender --command extension install-file -r user_default -e libwgf_export.zip
```

**The panel** is the "libwgf" tab of the 3D view's sidebar (the N key). Its settings are saved in the `.blend`:

| Setting | What it chooses |
| --- | --- |
| File | the `.glb` to write; empty, the `.blend`'s own name beside it |
| Export | the whole scene, the selected objects, or a collection |
| Clips | the actions in use (where there is one armature alone, each action that moves its bones); every action; the NLA tracks; the whole timeline as one clip; or none |
| Events | whose markers are events: Auto is an action's in its clip, and the scene's where the timeline is one clip |
| Textures | the images inside the `.glb`, or outside, in a folder: empty, `textures` beside the `.glb` |
| Deform bones only | leaves out the bones that don't move a mesh |
| Write a scene file | a `.scene` beside the `.glb` ("The scene file", below) |
| Assets | the game's assets folder, which the scene file names the `.glb` from; empty, the folder named `assets` that the `.glb` is in |

Check finds problems without writing anything, and Export writes the file after the same checks. Go to selects the object, or shows the action at the frame.

**From a script**, the same export with the same settings. An option replaces a setting for that run alone:

```sh
blender -b crypt.blend --command wgf_export [--out crypt.glb] [--strict] [--check]
        [--clips actions|every|nla|timeline|none] [--events auto|action|scene|none] [--collection NAME]
        [--textures inside|outside] [--folder PATH] [--scene] [--assets PATH]
```

`--strict` doesn't write a file where a problem is found, and exits with 1; it exits with 1 too where one is found only as the file is written: a clip whose markers were lost, or animation that no clip was made of. A model without any animation isn't a problem, whatever `--clips` is: that no clips were found is stated. `--check` finds problems alone.

**Events.** A marker is placed on an action in the Action Editor (Marker, Show Pose Markers), and its name is the event's: a marker `hit` at frame 13 of an action that starts at frame 0, at 30 frames a second, is `hit` at 0.433 s. Each clip starts at 0, whatever its first frame is. In the file they are the clip's custom properties, `event.hit`, which wgf_mesh.h describes at `wgf_mesh_add_animation_event`, and a game pops them by `wgf_model_pop_animation_event`.

**Textures outside.** The `.glb` names its images by paths relative to it, and libwgf loads one texture for the models that name one file, so a character's pieces exported to one folder share theirs. An image is written under its name in Blender: one file for images that are the same, and a number after the second of two that differ, which is reported. The summary states how many files there already were changed, since another model's image of the same name would be too. The folder must be under the game's assets, as the `.glb` is.

**The scene file** (`crypt.scene`, "Scene files") is a prefab named for the `.glb`, and an actor of it: `wgf_scene_file_spawn` places the level, and `wgf_scene_file_find_prefab` finds it as a piece of another. Its blocks name the `.glb`'s nodes, one for each object with something to state:

| In Blender | In the scene file |
| --- | --- |
| hidden in renders (the camera icon) | `visible=false`: loaded, and not drawn |
| a rigid body: passive, active, animated | a `body3d`: static, dynamic, kinematic, with its friction and bounciness, and an active one's mass and damping |
| its shape: box, sphere, capsule, convex hull, mesh | the same, measured from the object's mesh with its scale; a cylinder, a cone, or a compound is its hull, and so is the mesh of a body that moves |
| its collision collections, the first 15 | `collision_layer` and `collision_mask`, where a body isn't in the first alone |
| an object named `Wall-col` | the collision shape of `Wall`, not drawn, with the friction and collections of `Wall`'s rigid body; without a `Wall`, a static body. The parent decides where two have the name |
| a custom property `behavior` | a behavior of that name; `behavior.speed` is its parameter `speed`: a number, text, true or false, or a list of numbers |

An object's own settings are in the "libwgf" panel of its Object Properties: hidden, collision (none, static, dynamic, kinematic, or a sensor), its shape, and its behavior. **Of what an object states of its collision, the most deliberate is used**: that setting, then its rigid body, then its name. Check lists where the first two differ. An empty drawn as a cube or a sphere is a sensor of that size. The objects of a collection placed several times have their lines in each place.

An export replaces a scene file that an export wrote, and refuses one that it didn't. What is added by hand belongs in a file of its own. A body requires `wgf_app_enable_physics3d`, and the `.glb` `wgf_app_enable_gltf`.

**A `-col` object of a body that moves** is its child, so that it moves with it, and is its hull (`model=` of its `body3d` line); one that isn't its child is reported.

**An object that places a collection of another `.blend`** (File, Link) places that file's own export: its scene file's prefab, at the object, with its bodies, behaviors, and what it places in turn. It isn't copied into this `.glb`. The other file is found by its own export's settings, and is exported once itself, with Write a scene file; until then Check reports it, and a game shows the placeholder. One whose `.glb` isn't in the assets folder is copied into this one, reported, as it is where a scene file isn't asked for; and so is one made local or overridden (Library Override).

It doesn't hide a light (reported).

**What Check finds:** a marker outside its clip, without a name, there twice, or with letters outside ASCII, which a game reads as codes; an action or a scene's markers left out; an NLA strip that has lost its action; an image that is missing, is at a path of this computer's, or is named with other capitals than its file; a vertex moved by more than four bones; shape keys, which libwgf doesn't read; an object hidden in renders, which is written; for a scene file, a name it can't state (over 63 letters, or with a quote, a slash, or a letter outside ASCII), a property that isn't a behavior's parameter, and a shape that isn't the one asked for; and a frame rate with a base other than 1.

## Windows

From Linux, with MinGW-w64:

```sh
cmake --preset windows-x64-mingw-debug-headless && cmake --build --preset windows-x64-mingw-debug-headless
ctest --preset windows-x64-mingw-debug-headless   # under Wine
```

The tests run through `tools/run_wine.py`: `$WINE`, else `wine64` or `wine` on PATH, else the newest Proton in a Steam library; its prefix is in the per-user cache unless `WINEPREFIX` specifies otherwise, and `verify_builds.py` stops that prefix's Wine server once its MinGW steps are done, whether they passed, failed, or were stopped. On Windows, the MinGW presets build with the pinned gcc (`tools/setup_mingw.py`, which configuring runs), or `LIBWGF_MINGW_BIN`'s on purpose.

To build and test on a Windows machine from Linux without pushing, over ssh:

```sh
python3 tools/run_remote_windows.py HOST           # the MinGW debug presets
python3 tools/run_remote_windows.py HOST --msvc    # the MSVC debug presets
python3 tools/run_remote_windows.py HOST --msvc --then "tools/run_smoke.py --variant windows-x64-msvc-debug-headless"
```

The working tree, committed or not, is copied to `%USERPROFILE%\libwgf-remote`, built and tested there, and what `--then` names is run. The folder's `build/` is retained, so the next run compiles only what changed, a dependency's sources not among it; `--clean` deletes it first, for a build from nothing.

## Android

From Linux, with the Android NDK (Requirements):

```sh
cmake --preset android-arm64-debug-headless && cmake --build --preset android-arm64-debug-headless
ctest --preset android-arm64-debug-headless   # on the device, over adb
cmake --preset android-arm64-debug && cmake --build --preset android-arm64-debug
ctest --preset android-arm64-debug            # the tests that require an activity, each as an APK
```

The tests run through `tools/run_adb.py`, on the one device `adb devices` lists, or `$ANDROID_SERIAL`'s. It pushes each test to `/data/local/tmp/libwgf/bin/` and runs it there with a data directory of its own, and first pushes what changed of the files tests read from the tree (`examples/assets`, each layer's `tests/`) to `/data/local/tmp/libwgf/source/`, where an Android test build names them. Without adb or a device each test is skipped. A test that requires Android's Java VM, which a program over adb doesn't have (the system's HTTP client and its sockets: `wgf_net_http_test`, `wgf_net_websocket_test`, `wgf_asset_download_test`, and `wgf_net_listener_test`, whose WebSocket clients are Java's), is `wgf_test`'s `ACTIVITY` (`cmake/wgf_library.cmake`): with a window it is an APK's library, its main called by the activity as a game's is, on a thread of its own as the activity's refuses the network (`libwgf/platform/tests/wgf_test_activity.c`), and `run_adb.py --apk` installs and starts it and reads main's return code from the log; headless it is built and disabled. `tools/verify_builds.py` runs both presets' tests on the device.

With a window, an application is `lib<name>.so` (`wgf_app` and `wgf_example` make a shared library there), built with the staged toolchain, `$WGF_HOME/cmake/android.cmake`, and packed as an APK. `<build>/<name>.apk` is packed by a `wgf_app` build itself, signed with a debug key, or with a release key named at configure (`-DWGF_ANDROID_KEYSTORE=... -DWGF_ANDROID_KEY_ALIAS=...`, its passwords read from `WGF_APK_STORE_PASSWORD` and `WGF_APK_KEY_PASSWORD`; `cmake/wgf_apk.cmake`), and installed and started by its `<name>_start` target (`cmake/wgf_apk.cmake`; shown in `wgf new --lang c`'s README). Anything else, such as a C example, is packed by the same packer through `tools/pack_apk.py`:

```sh
cmake --build --preset android-arm64-debug && python3 tools/stage_variant.py android-arm64-debug
WGF_HOME=$PWD/dist cmake -G Ninja -S examples/c/app-hello -B build/hello-android \
    -DCMAKE_TOOLCHAIN_FILE=$PWD/dist/cmake/android.cmake -DCMAKE_BUILD_TYPE=Debug
cmake --build build/hello-android
python3 tools/pack_apk.py build/hello-android/libapp-hello.so --out build/hello-android/app-hello.apk --start
# an application with files: --assets examples/assets (a C example), or its build's assets/ (wgf_app)
adb logcat -s libwgf stdout   # what it logs, and what it prints
adb shell am start -S -n org.libwgf.app_hello/android.app.NativeActivity --es args "--name=value" --es size 1280x720
adb shell am start -S -n <id>/android.app.NativeActivity --es autopilot assets/smoke.autopilot  # flown by an autopilot
```

Libraries are linked for devices whose pages are 16 KB as well as 4 KB (`android.cmake` turns on the NDK's `ANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES`), which a store requires, and the packing aligns the library in the APK to match. The APK's activity is Android's NativeActivity, which calls sokol_app's entry, so there isn't any Java. An autopilot is named by the intent's `autopilot` extra, as `LIBWGF_AUTOPILOT` names one on the desktop, and a relative path is read from the APK; its result is written to the log (`wgf_autopilot: PASS` or `FAIL`). Its intent's `args` are the application's arguments, as a desktop's command line (`wgf_app_get_option`), and `size` fixes its drawing surface's size in pixels, which Android scales to fill the screen; without it the surface is the screen's. sokol_app owns the entry on Android, so libwgf's `sokol_main` calls the application's `main`, whose `wgf_app_run` returns with the window described, as on the web. An application's files are in its APK: libwgf's default root on Android is the APK's own files (`/apk`, read through Android's asset manager), and `--assets DIR` places DIR there as `assets/`, where an example finds `../assets` and a `wgf_app` its `assets`, as on the desktop. Its saved files are in its own files directory and its downloads in its cache directory, which the activity names. Its gamepads and a keyboard's keys are read from the activity's input events, and its tilt from its gravity sensor. It is started in immersive mode, with the system bars hidden (they are shown by `wgf_window_request_fullscreen(false)`). Its orientation lock is the activity's, its safe area is the cutout's insets (and the bars', where they are shown), and a URL is opened through a view intent.

## Before calling a change done

```sh
python3 tools/verify_builds.py --quick                 # the quick tier, before every commit (about 3 minutes)
python3 tools/verify_builds.py                         # this machine's presets, MinGW under Wine
python3 tools/verify_builds.py --web                   # and the web presets
python3 tools/verify_builds.py --web --windows HOST    # the full tier: and MSVC and MinGW on a Windows machine over ssh
python3 tools/verify_builds.py --push --windows HOST   # the push tier: the quick tier, the sanitizers, the sizes, and MSVC there
python3 tools/verify_builds.py --only linux-x64-debug-asan   # just these steps (--list shows them all)
```

Which tier runs when is CONVENTIONS.md's ("Verifying").

## Continuous integration

A push or pull request of docs alone, changing only Markdown or what is under `docs/`, doesn't run a workflow (CONVENTIONS' "Verifying"). CI's jobs are one reusable workflow, `.github/workflows/checks.yml`, each job a check run through `tools/verify_builds.py --only` or the tool its step runs, so CI runs exactly what runs locally; `ci.yml` passes it the jobs it runs, as a JSON list a platform. `.github/workflows/ci.yml`, on every other push and pull request, runs the builds and tests, back in about 12 minutes: the Linux presets in three jobs (debug and debug-headless with every example headless and in a window; release and release-headless; the three sanitizers), Android's three presets built in one (their tests need a device, so they run locally), the web's two builds with their tests, the web's checks in four jobs side by side (every example in the runner's Chrome with the feature test under node and in Chrome; the JS binding's types and examples; the wgf tool; the games' checks; as one job they took 21 minutes, since each builds the web variants it requires), and Windows' MSVC debug builds, windowed and headless (in two jobs: a windowed build registers only some of the tests). Only Pages runs daily. `.github/workflows/pages.yml`, daily and on demand (`gh workflow run pages`), builds every game's web export (`tools/build_pages.py`) and deploys it to GitHub Pages, at <https://whirlinggizmo.github.io/libwgf/>. Compiles go through ccache, its folder cached per job: natively through CMake's compiler launcher, on the web through Emscripten's compiler wrapper (`EM_COMPILER_WRAPPER`). What CI fetches that is stable and external is cached, keyed on its pin and the OS: the pinned Emscripten. The Android job's NDK is the runner's own default, which `cmake/android-ndk-version.txt` pins (CI fails if the runner's default moves). The MinGW builds under Wine run locally only (`verify_builds.py`'s `smoke-mingw` and `desktop-mingw`, and `--windows HOST`).

## The tools

Every tool answers `--help` with what it does; `tools/check_tools.py` checks that they do.

| Tool | What it does |
| --- | --- |
| `check_api.py` | checks the public API's shape against CONVENTIONS through clang's parse of every public header (`headers.py`); `--self-test` runs it against a header that breaks every rule |
| `gen_binding.py` | writes the JS binding, its typed layer, and `bindings/libwgf-api.json` from the headers (`--check`: doesn't write anything, fails when one is stale) |
| `build_host.py` | links the web host a JS application runs on, the full one or a trimmed one (`--exports`), with the JS binding beside it, whole or trimmed alike |
| `measure_sizes.py` | measures every example's (C and JS) and game export's release web size (wasm and JS, raw, gzip, brotli, and the JS binding's share), beside libwgt's and wgrender-c's (`--references`), into `docs/benchmarks.md` (`--write`); `--check` compares each application with the baseline, and fails for one past its limit; `--write` refuses growth past it without `--accept REASON`, which it records (CONVENTIONS.md, "Guards"); `--shard K/N` measures a share of the applications |
| `check_games.py` | checks every game in `games/`: its generated files current, its playthrough headless under node and in a browser, its web export (within its budget, if it has one) |
| `check_phone.py` | flies every game's playthrough in a phone's Chrome over adb (its web export with the autopilot's runner kept, served here, its port reversed to the phone), failing on an exception the page doesn't catch; skipped, and reported so, without one device ready (verify's `phone` step) |
| `build_pages.py` | builds the GitHub Pages site: every game's web export, smoke-tested (and within its budget, if it has one), every example in C and JS with the launcher (`finish_site.py`), the API reference (`gen_apidoc.py`), and a page linking them; `--no-games`, `--no-examples`, `--no-api` leave a part out |
| `gen_apidoc.py` | writes the API reference as HTML from the headers' doc comments, one for each language: C by header, and JS and TypeScript by the typed layer's object, each JS member linked to the C call it wraps, with a search of every name, and the docs for agents (`tools/llms.py`'s, PixiJS's the model): `llms.txt`, an index of the typed layer's types by what a game does with them, each a line, under a handful of tasks an agent names in other words, and of the examples; `llms-medium.txt`, the guides a game's developer reads, whole (the JS binding's README, a game's folder, and this file's "Games: the `wgf` tool"); `llms-full.txt`, both and every type's calls with their docs; and `llms-c.txt`, the index for C, a line a header. A public header is placed in the index's groups as it is added (`llms.py`'s `TASKS`), or the tool fails naming it; what every binding's index has in common (each header's group and purpose, the groups, and the worked lines by their C calls) is written to `libwgf-api.json` too |
| `import_game.py` | copies a game written outside libwgf into `games/` (as the racer first was), less its `build/` and `export/`, with `IMPORTED.md` naming its source and commit, so the checks, sizes, frame times, and Pages cover it; the copy is changed only in its source and imported again |
| `gen_model.py` | writes the examples' glTF model (`examples/assets/models/toy_car.glb`), a toy car of named nodes, the same bytes every time (`--check`) |
| `gen_skybox.py` | writes the sky of gfx-cubemap (`examples/assets/textures/skybox.png`): a sky over a checkered plain worked out along each texel's direction, as a cubemap's 4 by 3 cross, generated once and committed |
| `gen_tilemaps.py` | writes gfx-tilemap-grids' Tiled maps (`examples/assets/maps/grids_*.tmj`: isometric, staggered, hexagonal, and infinite) and their tilesets, and the tiles they and gfx-tilemap draw (`examples/assets/textures/iso_tiles.png`, `hex_tiles.png`, `terrain.png` with `maps/terrain.tsj`'s corner terrain set, and `clouds.png`), generated once and committed |
| `gen_bitmap_font.py` | writes Gizmo 5, the bitmap font of the tests and gfx-bitmap-font (`examples/assets/fonts/gizmo5/`): printable ASCII drawn in the tool as a BMFont `.fnt` with its page and kerning pairs, and as an image of glyphs on magenta, generated once and committed |
| `gen_noise.py` | writes the dissolve shader's noise texture (`examples/assets/textures/noise.png`): tileable value noise from a fixed seed, generated once and committed |
| `gen_ui_skin.py` | writes the ui-document example's sprite sheet (`examples/assets/ui/skin.png`): rounded nine-patch panels, a button in each state, check boxes, a slider, and tabs, antialiased from their shapes, generated once and committed |
| `pack_sprite_sheet.py` | packs a folder of PNG frames into a sprite sheet, `name.png` and its atlas `name.json` (TexturePacker's JSON hash, as `wgf_sheet_create` reads it): each frame trimmed, packed in rows, never turned, an optional duration for every frame; frames named alike but for a number are a clip when read; standard library only |
| `gen_brdf_lut.py` | writes the environments' split-sum BRDF table (`libwgf/gfx/src/data/wgf_gfx_brdf_lut.h`, RG8), committed so building never computes it (`--check`: fails when stale; verify's `brdf-lut` step) |
| `compress_textures.py` | writes each PNG's GPU-compressed variants beside it (`name.bc7.ktx`, `name.astc.ktx`, `name.etc2.ktx`, with their mipmaps), which an application loads as `name.ktx`; `--gltf model.gltf` does a model's textures and writes `model.ktx.gltf` naming them; encodes with Basis Universal, built once from its pinned commit into the per-user cache (requires git, CMake, and a C++ compiler; only to create the files) |
| `gen_sounds.py` | writes Asteroids' sounds (`games/asteroids/assets/sounds/`) from their synthesis, the same bytes every time (`--check`) |
| `check_cli.py` | runs each `wgf` command on a JS game it creates from the template, judging what each produced and reported; `serve` is edited while it runs and must load the page again with the new module, then again with an asset of each kind saved changed (a texture, a glTF, a sound, a TrueType font, an image, a bitmap font, a cubemap, a packed shader, and a shader's source packed by the server); a web export, trimmed and smoke-tested; and `wgf new --lang c`, built with CMake and run |
| `check_ffi.py` | runs a WebSocket echo server in Bun on the network layer's library of its own (`libwgf-net.so`), through `bun:ffi`, without libwgf's frame, checked by Bun's own client and by libwgf's from the same library (`wgf_net_update`); with the cached MsQuic beside the library, WebTransport's listener and client too; skipped without Bun |
| `check_features.py` | runs the feature test (`bindings/js/tests/feature-test/`) under node and in a browser, and under node on the binding trimmed as a release export is, failing a call it never reached |
| `check_js_binding.py` | checks the JS binding, its raw and typed layers: generated, their declarations under TypeScript (`bindings/js/tests/types.ts`), the typed layer trimmed for an application (`bindings/js/tests/trim/`) and for the feature test, and every JS example (`examples/js/`) in a browser, flown by its autopilot, on the full host and trimmed as an export is; and text typed into a UI text field in a browser by the browser's own input events (`bindings/js/tests/input/`): a press without a move before it, keys, text placed in the page's hidden input, and Ctrl+V |
| `measure_frames.py` | (in `tools/bench/`) flies each game's web export (libwgf's `game:<name>`, or any game's folder) in a browser with its `autopilot/bench.autopilot` (a few hundred frames of its busiest play), else its playthrough, or a combination scene (`scene:scene-showroom`, built as an example is and flown by its `frames.autopilot`), or runs a benchmark (`bench:shadowbench`, `tools/bench/shadowbench/`, its cases read apart by the marks it leaves in the trace; or `bench:bunnymark` and `bench:robots`, helix's bunnymark (with `batch=1`, one sprite batch) and animated robots, timed as helix times its contenders: each count a page run of its own, unthrottled, its frame rate cap lifted, frame to frame, printed and not recorded; with `--native`, built in linux-x64-release and run in a window on this display, vsync off), and traces each frame's main-thread work and the garbage collections; `--write` records them in `docs/benchmarks.md` beside the sizes, from the reference machine (the GPU under Xvfb, the CPU throttled 4 times). A game's frame budget, there: a median of 6 ms and a 95th percentile of 10 ms of main-thread work, and no frame over 33 ms once play has started; the median and percentile are of every frame of the run, its loading's too, so a loading screen that grants loads more of its frames (`wgf_resource_set_load_budget`) raises them |
| `measure_actors.py` | (in `tools/bench/`) measures what an actor costs, bytes and nanoseconds, at 10k and 50k, static and moving, flat and deep, with behaviors, with churn, and finding by name, path, and component (`tools/bench/actors/main.c`), on `linux-x64-release-headless`; `--write` records them in `docs/benchmarks.md`, `--check` fails a row past its baseline |
| `measure_physics2d.py` | (in `tools/bench/`) measures what a 2D mover and a crate cost a tick: 100 and 1,000 movers on the arcade body and as physics2d's characters on one level of tiles, and piles of 250 and 1,000 crates until they sleep (`tools/bench/physics2d/main.c`), on `linux-x64-release-headless`; `--references` also runs the piles on helix-box2d (`../helix`, natively through hxcpp); `--write` records them in `docs/benchmarks.md`. A measurement: it doesn't check anything |
| `measure_calls.py` | (in `tools/bench/`) times a call into the host from JS, through the JS binding, in a browser on the release host (not a check: timing) |
| `pack_blender.py` | packs the Blender add-on (`tools/blender/libwgf_export/`) as the zip Blender installs, the same bytes every time; staging runs it |
| `check_blender.py` | checks the Blender add-on in Blender: installed in a profile of its own, run on a scene made for it in each way it makes clips, its events at their markers' times, each problem found, images kept outside, and a level's scene file; skipped, and reported so, without a Blender (`--blender PATH`) |
| `check_docs.py` | checks the docs against the code: every link resolves, ARCHITECTURE names every public header, this file every tool and preset, README every doc, deps/README every vendored directory (ctest runs it) |
| `check_lines.py` | checks every line of libwgf's C and C++ isn't over 120 columns and doesn't have a tab (not `deps/`, nor the generated shader headers) |
| `check_tools.py` | checks every tool is named for what it does, doesn't import a command, answers `--help` and doesn't do anything else, and refuses an argument it doesn't accept; and that the C tools libwgf ships (`wgf-pack-shader`, `wgf-echo`, from the debug-headless build) answer `--help` and `--version` and refuse an argument they don't accept |
| `stage_variant.py` | stages a built preset into `dist/`, fresh |
| `trim_host.py` | links a web host trimmed to the calls an application compiled to JS from another language makes, and `wgf.js` trimmed to them, from the staged tree alone (run as `$WGF_HOME/tools/trim_host.py`; docs/BINDINGS.md, "A language that compiles to JS") |
| `verify_builds.py` | every build and check this machine can run, in one command (the full tier with `--web --windows HOST`), or the quick tier's (`--quick`) |
| `run_in_browser.py` | runs a wasm test in a real browser, over several visits (ctest uses it) |
| `run_in_xvfb.py` | runs a native test in a real window on a virtual display (ctest uses it) |
| `run_entrant.py` | runs one entrant of helix's Wardens trial: a fresh `claude -p` building the game from helix's spec, in a bubblewrap sandbox on a private display without sound. `--engine libwgf` (the default): in JS on the JS binding, provided its API (its README and declarations), libwgf's C examples, and an `llms.txt` indexing them, against a worktree of libwgf. `--engine pixi` and `three`: in a page, on PixiJS with PixiJS 3D (given PixiJS's docs for agents, mirrored from its `llms.txt`) or three.js (its sources alone, helix's brief), run by helix's `run.cjs` in a headless Chromium |
| `create_grading_shots.py` | takes the screenshots helix's Wardens grading names of a page entrant's game (`run_entrant.py --engine pixi` or `three`): title, Play clicked, D held, paused, later, and a crowd of 200, its input the browser's own events, at 1280 x 720 on a private display |
| `run_wine.py` | runs a Windows test or application under Wine (the MinGW presets' test runner), starting it again when Wine's launcher failed |
| `pack_apk.py` | packs an Android application's `lib<name>.so` as an APK signed with a debug key (`cmake/wgf_apk.cmake`, run with `cmake -P`), and installs and starts it over adb |
| `run_adb.py` | runs an Android test or application on a device over adb (the Android presets' test runner), with the tree's test files pushed beside it |
| `run_remote_windows.py` | builds and tests the working tree on a Windows machine over ssh, then runs a tool there with `--then` |
| `run_smoke.py` | runs every example headless, failing a crash, a hang, an error log, or a sokol panic; a Windows variant on Linux under Wine |
| `check_desktop.py` | runs every example in a window on Xvfb, a Windows variant under Wine there, with screenshots |
| `check_web.py` | runs every example in a headless browser, each in a context of its own, checking it once its loads are done, with screenshots |
| `check_racer_stream.py` | the racer's web export on an emulated "Fast 4G" network, visited three times in one browser context, flying its `stream.autopilot`: first without anything cached (no frame over 33 ms once its race starts, on the reference machine's settings), again without anything downloaded, and with its files blocked, starting from the cache; skipped until the racer has the autopilot |
| `check_asset_cache.py` | visits the asset cache's test page again and again in one browser context, judging each visit by its requests, log, and screen (ctest runs it on the web presets) |
| `check_link_map.py` | reads a web application's link map (wasm-ld's) and fails when it contains an object file or function named as one it must not link: a part of libwgf an application reaches only by calling it (ctest runs it on the headless web preset, for the Clay UI's skins and widgets) |
| `check_stream.py` | serves a streamed sound slowly to its test page and checks each case: played as it arrives, from the cache, after a 304, through a redirect (ctest runs it on the web presets) |
| `update_scene.py` | updates scene files from `wgf-scene 1` to `wgf-scene 2`, in place, by the rule in "Scene files" (`--check`: fails naming a file still at version 1) |
| `gen_manifest.py` | writes the asset manifests for a directory tree (`wgf_asset_set_manifest`) |
| `finish_site.py` | finishes a web build's site: each example's page stamped with its application's version (`name.js?v=<hash>`), `examples.json`, and the launcher |
| `watch_browser.py` | the browser tools' watchdog: stops what a run started if the run can't |
| `setup_mingw.py` | sets up the pinned MinGW-w64 on Windows |
| `setup_msquic.py` | sets up the pinned MsQuic for a system in the per-user cache: Android's (libmsquic.so, which an APK making a WebTransport session is packed with) by default |
| `setup_system_packages.py` | checks for, or installs, the packages a Linux desktop build links |

Modules the tools share, without anything to run: `examples.py` (building the examples against a staged variant), `gltf.py` (writing glTF files: meshes, materials, an image, nodes, lights), `hostlink.py` (linking a web host and minifying JS, for webhost.py and the staged trim step), `headers.py` (the public API as clang reads it, in one parse), `jsbinding.py` (the JS binding's text, and its trimming for an export), `apijson.py` (the API as JSON, `bindings/libwgf-api.json`, for a binding built outside libwgf), `webhost.py` (linking the web host, the JS binding beside it, and a JS example's site), `browser.py` (locating and driving a Chromium-based browser over the DevTools protocol), `server.py` (serving a site as a static host would), `variants.py` (the presets, read from `CMakePresets.json`), `wine.py` (locating Wine), `msquic.py` (the pinned MsQuic: where it is from, and fetching it), and `usercache.py` (the per-user cache).
