# @NAME@

An application on [libwgf](https://github.com/whirlinggizmo/libwgf), in JavaScript.

```sh
wgf serve                   # in a browser, loading again as you save its code or an asset
wgf build                   # build/web: the page, its modules, libwgf's web host and JS binding, its assets
wgf autopilot autopilot/smoke.autopilot   # an autopilot run, headless under node (--web: in a browser; its format: libwgf's BUILDING.md, "Autopilot files")
wgf export --web            # export/web: a static folder, the host and binding trimmed to what its modules call, smoke-tested
```

An agent writing this game reads libwgf's index first, <https://whirlinggizmo.github.io/libwgf/llms.txt>: what libwgf has, by what a game does with it, so that what a game usually requires is called and not written again. `AGENTS.md` states so for an agent (`CLAUDE.md` includes it), and `.claude/skills/` contains the steps for a game's repeated work: starting it, an actor with a behavior, a scene file, a scene, and checking and exporting.

It runs in a page, or headless under node on libwgf's headless web host (`wgf run --headless`, `wgf autopilot`, `wgf dump`): it doesn't have a desktop build. `src/` contains its modules, copied as they are beside libwgf's web host (`wgf-host.js` and `.wasm`) and the JS binding (`wgf.js`, and its typed layer, `wgf-typed.js`); `src/main.js` is the one the page loads. The binding's types are libwgf's `bindings/js/wgf-typed.d.ts`, for an editor that reads them.

`src/main.js` sets an 800 by 600 design, fitted to the page with bars (`Presentation.set`; libwgf's `wgf_presentation.h` has the other modes): draw in those coordinates whatever the page's size.

`web/index.html` is the application's page, and the application's to change. `wgf.json` is the application's: its name, its title (its page's), its language (`js`), the module the page loads, where its sources, assets, and autopilot files are, and a web size budget if it sets one (`web_budget_kb`, gzipped, which `wgf export` then enforces). A key the tool doesn't read is refused by name, so a misspelt one isn't read as absent.

`wgf export` places `libwgf-THIRD_PARTY_NOTICES.md` in the export: the licenses of the code libwgf vendors, a few of which require that their notice go with every copy. Ship it with the game. libwgf itself is zlib, which doesn't require it.
