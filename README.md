# libwgf

A game framework for the web first and the desktop second: a C core on sokol, and games written in C, or in JavaScript and TypeScript through its JS binding against a prebuilt wasm host. Other languages reach it through bindings of their own (docs/BINDINGS.md).

It is done when it ships three games ([SPEC.md](docs/SPEC.md)): Asteroids, a chase-camera racing game, and an ARPG vertical slice with co-op. [docs/ROADMAP.md](docs/ROADMAP.md) states where it is.

## Docs

- For an agent writing a game: <https://whirlinggizmo.github.io/libwgf/llms.txt>, the index of what libwgf has, by what a game does with it, which links the guides (`llms-medium.txt`) and everything in one file (`llms-full.txt`).
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): how libwgf works: its layers and modules, handles, resources and tasks, the runtime.
- [BUILDING.md](docs/BUILDING.md): building and testing on each platform, what to install, and every tool.
- [docs/CONVENTIONS.md](docs/CONVENTIONS.md): the rules for changing libwgf.
- [games/asteroids/](games/asteroids/README.md): the first game, played at <https://whirlinggizmo.github.io/libwgf/asteroids/>.
- [games/racer/](games/racer/README.md): milestone 2's racer, its drivable slice, written outside libwgf by a game-developer session and imported (`tools/import_game.py`), played at <https://whirlinggizmo.github.io/libwgf/racer/>.
- [games/wardens/](games/wardens/README.md): helix's engine trial Wardens, its spec and assets unchanged, built in JS on the public API, played at <https://whirlinggizmo.github.io/libwgf/wardens/>.
- [BUILDING.md](docs/BUILDING.md#games-the-wgf-tool): making a game with the `wgf` tool: `./wgf new`, then `wgf serve`.
- [docs/BINDINGS.md](docs/BINDINGS.md): how a binding maps libwgf's calls; the JS binding is [bindings/js/](bindings/js/README.md).
- [docs/benchmarks.md](docs/benchmarks.md): every application's web size, beside libwgt's and wgrender-c's, which CI holds libwgf to.
- [docs/HISTORY.md](docs/HISTORY.md): what was built and decided, and why.
- [docs/ROADMAP.md](docs/ROADMAP.md): what is left, in order.
- [docs/ENGINE_COMPARISON.md](docs/ENGINE_COMPARISON.md): libwgf beside Defold, Godot, and helix-raylib, for a developer choosing: what each is, a feature a row, size, speed, limits, an agent's learning cost, and the same tasks on each.
- [docs/FRICTION.md](docs/FRICTION.md): each workaround and awkward use a game's developer found, until it is triaged.
- [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and [deps/README.md](deps/README.md): the vendored code, its licenses, and what a binary ships.

## Build

```
cmake --preset linux-x64-debug
cmake --build --preset linux-x64-debug
ctest --preset linux-x64-debug
python3 tools/stage_variant.py linux-x64-debug
```

Every preset, platform, and tool: [BUILDING.md](docs/BUILDING.md).

## License

zlib ([LICENSE](LICENSE)). The vendored code's licenses are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md), which an application built with libwgf ships: `wgf export` and `wgf_app` place it beside the application.
