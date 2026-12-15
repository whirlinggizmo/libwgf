# libwgf

We're building libwgf: a game framework for the web first and the desktop second, with a C core. Games are written in JavaScript or TypeScript on the web, or in C on the web and the desktop; other languages reach it through bindings of their own. It ships as an SDK. It is production software, not a demo: stable, tested, measured, and used to ship real games. No hacks, no shortcuts.

libwgf is a clean start, not a port. Six earlier libraries came before it (below), and they are its north star: the agent reads them, carries over what works, and redesigns what doesn't, recording why. Matching them is never the goal. Shipping the games below is.

## Done means games

In this order. Each milestone leaves everything before it working, and every game stays playable in CI.

1. **Asteroids** (2D). Ship, rocks that split, bullets, wraparound, score, lives, audio, particles, a title screen and a game-over screen built with the UI. This proves the loop, input, 2D drawing, audio, UI, entities, and export.
2. **A chase-camera racing game** (3D). One track from glTF, a car with real vehicle physics, a chase camera with smoothing, lap timing, a HUD, shadows, and an environment map. This proves 3D rendering, physics, asset streaming, and performance.
2.5. **Jam-ready: the framework's breadth.** libwgf is a framework, not one game's library: a game jam must not have to stop and add a feature under a deadline. Games drive the order of work, but breadth defines done. After the racer, restore what was trimmed from wgrender-c and libwgt and games haven't brought back yet, each feature with a showcase example (wgrender-c's suite is the model).
   - **Already trimmed** (keep this list in ROADMAP's catalog, and re-check it each milestone):
     - render targets and post-process effects
     - rounded rectangles, borders, nine-slice textures
     - text slices without copying (`draw_n`, `measure_n`) and the FPS overlay
     - particle color and size keyframes, palettes, spawn shapes, prewarm, sprite-sheet frames, spin, inherited velocity, alpha modes
     - a settable placeholder texture
     - public pointer capture, and cursor capture
     - debug drawing
     - whatever 3D milestone 2 didn't require
   - **An exception, to look into later and not restore by default:** Clay used directly, as wgrender-c's `clay` example did. libwgf's ui owns Clay, so an application driving Clay itself would be a second way to do UI. Whether to expose it, wrap it, or leave it out is an open question, not a catalog item.
   - Breadth stays cheap: only what an application calls is linked, and the size table shows that a small game doesn't incur its cost.
   - **Done when:**
     - every catalog feature has an example in the browser check and the size table
     - `wgf new` offers a few starter templates (top-down, platformer, menu-driven)
     - a jam game can go from `wgf new` to deployed on Pages in one sitting, which is checked by doing it
3. **The ARPG suite, then an ARPG vertical slice with co-op.** First the ARPG suite (Rob's, 2026-12-14): a 3D action RPG in the style of Path of Exile 2, stated as seven playable milestones (one room and one hero, a pack fight, a horde of 300 to 600 modular characters, a dungeon's lights and effects, loot and UI, streamed areas and a save, players together through an authoritative server), each with a measured bar, which libwgf and helix's Gyre both build from the same assets and are timed against, libwgf's WebAssembly core against Gyre's JavaScript one. Its spec and measurement format are its own repository's, `whirlinggizmo/experiments-arpg` (`docs/SPEC.md`, `docs/MEASUREMENTS.md`, from e5b6234); libwgf's entries are written through its bindings, the main one in Haxe, as Gyre's is, so the two differ below the game alone, and a feature heavy enough is a C library exported to Haxe, as libwgf is. Each engine builds the milestones in its own order. Then the slice below, on what the suite proved.

   **The slice** (Diablo / Torchlight / Darksburg style): one village at night, one player class with three abilities, three enemy types with navmesh pathing, loot drops, an inventory, and 2 to 4 players in co-op through a central server. This proves skinned animation with blending, many lit instances, navmesh and AI, an authoritative server, and replication.

   **The slice is the first scene file of Rob's game design "Whispers in the Shadows"** (WITS, an ARPG with in-world puzzles): a small town near a university, at night, whose seemingly normal townsfolk put on red hooded cloaks and try to sacrifice you (Rob's decision, 2026-10-10). A village rather than a dungeon level, since lantern- and window-lit streets prove many lit instances far better than corridors, the navmesh gets streets, alleys, and squares, and it is WITS's own setting.
   - **The player** is the modular character below dressed as a noir investigator, the gumshoe, through wearables on the shared skeleton: a fedora, a trench coat, perhaps a lantern on a socket. (Rob's earlier gumshoe was a Unity Asset Store model, not redistributable, so it isn't used.)
   - **The enemies** (three types) include the cultists: Rob's cultist model (`~/media/models/cultist`, his to publish), re-rigged to Quaternius's Universal Animation Library's skeleton and animated with its clips (CC0, `~/media/models/quaternius/universal-animation-library`). Its Mixamo rig and animations (`cultist-mixamo-reference.glb`) stay out of every public repository, a game's import into libwgf's `games/` included: Adobe's terms allow Mixamo's animations in a shipped project but not as redistributed files, and the auto-rig's output is a grey area, so the retarget removes both; the Mixamo file may serve as a private reference for how it should move. A townsperson turning cultist by putting on the red hooded cloak is a wearable swap, replicated as an item id, so the modular-character and replication work shows in play.
   - **One co-op puzzle**, chosen because it tests the replication of shared world state rather than of entities: a rune-locked crypt door at the town's edge that the players open together (runes found, placed in order; two players reaching for the same rune resolved by the server). The crypt's inside is outside the slice.
   - **Art:** the period is 1920s New England. Rob's existing village (a Unity Asset Store pack's, `village.blend`, its materials `Spooky_Village*`) is out: the Asset Store's licence forbids redistributing its files, as with the gumshoe and Mixamo, and it is one monolithic mesh where the slice requires modular pieces that instance. A CC0 kit of that period isn't known, so the proposed direction, to confirm with Rob at planning: a small owned kit of about a dozen low-poly modular pieces (clapboard houses in two or three sizes, a steepled church, a general store, picket fences, gas lamps, the university gate), modelled in Blender with Rob directing, so it is consistent, redistributable, and instances; and the people as one base body and a wardrobe, the modular character with period wearables (flat caps, waistcoats, cloche hats, long skirts), the gumshoe's fedora and trench coat, and the cultists' red hooded cloak. Fallbacks: CC-BY period models from Sketchfab, credited, or a commissioned CC0 kit.
   - The full WITS (more kinds of puzzle, the investigation loop) is a candidate game after milestone 3, written outside libwgf by a game session as the racer is; not part of the slice.

   The slice's characters are **modular**:
   - **Shared skeletons.** Several skinned meshes (body, head, chest, legs, and so on) are driven by one skeleton and one animation state, matched by joint name, and swapped at runtime. A piece whose skeleton doesn't match is refused, never drawn wrong.
   - **Sockets.** Named attachment points from the glTF or from data (`hand_r`, `hand_l`, `back`), each with an offset. Equipping an item from the inventory hangs the item's model on its socket: a weapon, a shield.
   - **Animation.** Crossfades between clips, and layers: an upper-body attack over lower-body movement.
   - **Co-op.** Equipment is replicated as item ids, never as meshes, so every player sees what the others wear and wield.

   - **Source.** The character comes from `~/media/models/woman/woman-src.blend` (Quaternius's Ultimate Modular Women, CC0). It has 10 outfits split into Body, Head, Legs and Feet, all on one 62-bone armature. A Sword and a Pistol are parented to the bone `Middle1.R`, which is the socket. It has 24 clips, including Sword_Slash, Punch, Kick, Roll, HitRecieve, Die and directional runs. `gen_woman.py` beside it is the export pattern: headless Blender. Write a new export script for the slice (one skeleton with every clip, each part in its own file, the weapons with their sockets) that writes into the game's assets, never into `~/media`. A shield, and the other enemies, come from elsewhere in `~/media/models/` or from other CC0 sources, credited (the cultist as above).

   - **Pieces as separate files.** A character is dressed from per-piece files, never from one file containing every piece, so a player downloads only what they wear.
     - The rig file contains the skeleton and the clips, in sets (locomotion, combat) fetched when needed.
     - Each piece's glTF contains just its skinned mesh, with its own joint list and inverse bind matrices, and not an animation.
     - A piece is bound to the character's skeleton instance by joint name: a remap table built once per piece and skeleton, and the skeleton posed once per character per frame and shared by every piece.
     - A rig id in the glTF extras, plus a bind-pose check within a tolerance, refuses a piece from another rig.
     - Pieces are listed in the asset manifest (rig id, slot, palette, file) and fetched on demand. The old piece stays drawn until the new one is ready, so equipping never pops.
     - Pieces follow the body-region convention (each piece *is* its region of the body, as Quaternius's are). Masks for clothing over a full body wait until an asset requires them.
     - Rigid items (weapons, shields) don't carry a skin; they hang on sockets.
     - Retargeting animation to a different rig (other proportions, a second character) is out of v1: later, when a second rig exists.
     - The exporter writes the rig with its clip sets, plus one file per piece, from `woman-src.blend`. Later, artists will author pieces as separate .blend files that link the rig file.

   Done when equipping a different helmet, chest piece and weapon from the inventory changes the character for every player in the session, mid-animation, without a pop.

   **Gameplay is behaviors first; ECS is the engine's inside and an escape hatch.** ARPG logic (buffs, procs, abilities, bosses, loot) is varied, rule-heavy and small in count. Writing it as pure ECS bends it out of shape (two poisons become effect entities with relationships and table fragmentation), so it is written as behaviors:
   - **More than one of the same behavior per entity.** Two `Poison`s, each with its own state.
   - **Typed fields, not string params.** Declared in the application's language (JS or TS), with the layout generated, so scene files (`poison dps=4 remaining=6`), `dump`, autopilot `expect` and co-op replication work for game state without hand-written code.
   - **Event hooks:** `onHit`, `onDamaged`, `onEquipped`, `onTrigger`, and so on. A sword's proc is a behavior on the sword, listening for its wielder's hits.
   - **Effects belong to their target, not their source.** A poison on the player, or a slow on a car, runs until its own duration ends or it's cured, whatever happens to whoever applied it. The source is stored as a weak handle (its generation checked, so a dead or reused entity reads as gone) plus a snapshot taken when the effect was applied: damage per tick, team, display name, and who gets kill credit. Players are referred to by a stable player id, never by an entity handle, so dying, respawning or logging out doesn't change anything.
   - **Behaviors talk through a typed pub/sub bus, which lives in the application's language's runtime (the JS binding's, for JS), not in C.**
     - An event is a typed class (`Hit { attacker, target, amount, kind }`, its subject fields marked). Subject fields are indexed, so `bus.subscribe(Hit, {attacker: wielder}, …)` checks only that entity's subscribers. A predicate filters further (`h -> h.amount > 100`). A subscription without a subject filter is global.
     - Delivery is queued by default, at phase boundaries, in a deterministic order, so the co-op server matches the browser. Immediate delivery is an opt-in, mainly for UI.
     - A subscription is owned by its subscriber and ends when that behavior or its entity goes away. A publisher dying never cancels anyone's subscription; it just stops publishing.
     - Events have typed fields, so they can be logged, checked by autopilot (`expect event Hit{target: player} count >= 3`), and replicated when co-op requires a game event to reach the server.
     - Engine events (hit, trigger, spawned, destroyed, animation markers, sound ended) still come through C's polled queue, and the runtime publishes them on the bus.
     - Why not in C: wgrender-c removed its C event bus (`wgr_event_on`/`emit`: callbacks across the binding, untyped `void *` payloads, it wasn't used). See its HISTORY, "The event bus goes". Its verdict stands for the C core. What's new is game code that must communicate, and that code all lives in one language.
   - **Phases.** Each tick runs Input (engine), Update (game), Simulate (engine: motion, physics, collision), React (game: hits and triggers), and Finalize (engine: queued spawns and destroys applied, nodes synced). Structural changes inside a phase are queued until it ends.
   - **The dispatch stays in one language.** The application's runtime (the JS binding's, for JS) owns its behavior instances and is entered once per game phase. Inside, it's a loop in that language calling its own methods. C never calls into script code once per entity.
   - **The engine's hot, uniform work stays data-oriented in C:** transforms, motion, collision, particles, physics, animation.
   - **The escape hatch:** batch query systems (components with field layouts, read and written a column at a time through caller-owned arrays) for the rare case of thousands of similar things. A system moves there, or into C, only when a measurement forces it, and HISTORY records the numbers.
   - **Prior art:** `~/projects/github/whirlinggizmo/flecs_wrapper-c` and `~/projects/github/robknopf/flecs_wrapper-hx` (read its `docs/PLAN-component-storage.md`). Keep their runtime components and per-table batching. Avoid what broke them: raw column pointers and callbacks passed to the host language.
   - **flecs is kept or replaced by measurement, decided right after the actor unification and before the racer** (Rob, 2026-10-07). Today libwgf uses only flecs' core, the case that flecs may be more than it requires (an open choice, not a reason to keep it): components by size, set, get, has and remove, and queries of up to 3 terms. Its hierarchy, prefabs, events, reflection and scheduling are all libwgf's own, and flecs is the ladder's biggest step (+87 KB gzipped, ecs included). The alternative is plain C sparse-set storage behind the same internal interface. The benchmark must not flatter either side:
     - **sparse sets' worst case:** a query whose rarest component is common but whose intersection is small (e.g. 50k actors with A, 50k with B, 100 with both), which archetype tables answer without scanning;
     - **archetype tables' worst case:** churn that adds and removes components on many actors each tick, which moves them between tables;
     - the ordinary cases: the actor benchmark's static and moving actors, spawn and destroy churn, lookups, and Asteroids' and the racer's real queries;
     - size: the ladder's "+ ecs" step for each.
     Keep the winner on the real load, with the worst cases recorded either way, and the reasons in HISTORY. Asteroids' autopilot runs are the regression test.
   - **The proof:** a stress autopilot run for the slice (4 players, 200 enemies with AI behaviors, about 100 active effects with stacked poisons, heals over time and procs firing, over a fixed number of frames). It maintains 60 fps in the browser on a mid-range machine, and its frame time is recorded in the benchmarks beside the size table.

The full ARPG is a game, not a framework milestone. The vertical slice is what libwgf must be able to support.

Each game lives in `games/<name>/`, uses only libwgf's public API, and is deployed to GitHub Pages. libwgf's games are JS, so they are web games; an application in C, or in a language whose binding builds natively, builds for the desktop too.

**Games test the framework only if they can't bend it.** Isolated examples prove a feature works; they don't prove it works with other features, over a session's lifetime, under load, or comfortably. A game built by the framework's own author tends to route around gaps quietly. So:

- **A separate game developer.** Each game is built, or rebuilt clean-room, by a session that can use only the public API, the docs and `wgf new`. It works in its own directory, and edits to libwgf are denied to it.
  - **The public surface only, enforced.** This tests libwgf as an SDK, not whether a determined developer could finish a game. The session may read what ships to a user: the docs, the public headers, the bindings (what users import, with their generated declarations), the `wgf` tool and its template, and the examples. Its settings deny reads of the library's source (`*/src/**`), `deps/`, the tests, HISTORY, ROADMAP and SPEC, and any existing game that would give the answer away.
  - **Anything only the source could answer is a failure.** It is logged with a severity: a docs gap at least, or a missing API when documentation wouldn't fix it. When something is missing or awkward, it files the gap. It may work around it only by logging the workaround.
- **A friction log.** `docs/FRICTION.md` lists each workaround and each awkward use: the game, the file, what was missing, and what it cost. A milestone closes only when each entry has become a framework task or a recorded decision that the workaround is fine.
- **Game code first.** Each new feature in a milestone's plan starts with the game-side code you'd want to write, committed in the plan. The framework is then made to fit that code, and any gap is recorded. The framework bends to the game, not the other way round.
- **An adversarial review at each milestone's end.** A fresh session reads the game looking for framework work done in game code (hand-written hit tests, timers, tweens, pools, collision, layout). Each finding is justified or becomes a task.
- **Combination scenes** sit beside the isolated examples: small realistic scenes mixing features (UI over 3D with particles, rendered to a target), between an example and a game.
- **Jam simulations** test breadth (milestone 2.5). A fresh, isolated session gets only the docs, `wgf new` and a random jam theme, with a time limit, and must ship to Pages. Its friction log is the result. Run several, across genres.
- **Asteroids is the first case, applied retroactively:** a clean-room rebuild from the docs and API alone, without seeing `games/asteroids/` and with a time limit, plus an adversarial review of the existing game. Both are triaged before milestone 2's building starts.

## Dev workflow

- Work autonomously. Ask questions only when truly blocked. Start by proposing the plan for milestone 1 in `docs/ROADMAP.md`, then build it.
- Read the reference repos (below) freely, but treat them as read-only. Don't look anywhere else on this machine.
- Before building any feature, read how the references did it, along with their `docs/HISTORY.md` entries for it. Carry over what works, redesign what doesn't, and record the decision in libwgf's `docs/HISTORY.md` with the reason.
- Testing comes first. Unit tests for logic. A headless smoke run of every game and example that fails on a crash, a hang, or an error log. A browser check that loads every game in headless Chromium. Image comparison for rendering once a regression slips past smoke.
- A feature-test scene file that exercises every component and the whole public API, run in CI on Linux, Windows, and the web.
- Test machines, besides CI:
  - This machine (Linux) runs the web builds with Emscripten 7.0.1 from `$EMSDK`, and the browser checks in headless Brave.
  - Windows builds cross-compiled with MinGW run their tests under Wine, located as libwgt's `tools/wine.py` locates it (Steam's Proton).
  - MSVC builds and native Windows runs go over ssh to `sightblinder` (Windows 11, Visual Studio 2026 Community, CMake, Python), as libwgt's `tools/run_remote_windows.py` does.
- Before every commit: review the diff against `docs/CONVENTIONS.md`, run the full verification, and make sure tests pass. A skipped check is reported as skipped, never as passed.
- Commit small, and push each reviewed commit to https://github.com/whirlinggizmo/libwgf (public, so Actions runners are free).
- Create `AGENTS.md`, `docs/CONVENTIONS.md`, `docs/ARCHITECTURE.md`, `docs/HISTORY.md` and `docs/ROADMAP.md`, plus skills for repeated work (adding a component, adding a binding call, adding an example). Each rule is stated once, in one doc.
- Code style and doc style: follow libwgt's CONVENTIONS.md unless a decision in libwgf's HISTORY says otherwise.

## Reference repos (read-only north star)

- `~/projects/github/whirlinggizmo/libwgt`: the latest. Layers, nodes (keep the idea), handles checked by clang, linking only what an application uses, the tools, and the Haxe binding plan. Its `docs/LINEAGE.md` is the summary of the whole line.
- `~/projects/github/whirlinggizmo/wgrender-c`: the most complete. glTF with skinning, scene files, picking, audio, async assets, the web harness, the JS and Haxe bindings, and Clay UI. Its `docs/HISTORY.md` is the deep record. It was the proving ground: what succeeded there was fed into libwgt, and some of it hasn't arrived yet (the JS binding, for one). When wgrender-c has something libwgt lacks, treat it as proven, not as abandoned.
- `~/projects/github/whirlinggizmo/wgrender-hx`, `hotreload-hx`, `hotreload-nim`: bindings and hot reload.
- `~/projects/github/whirlinggizmo/flecs_wrapper-c`, `wgutils-c` (WebSocket client for desktop and wasm), `experiments/`.
- `~/media/models/`: source art (Blender files, textures), read-only. Exports go into libwgf.
- `~/projects/github/robknopf/librl`: the raylib-era library, for its hot-reload state stash and its binding version stamps.

## Invariants (proven by measurement; change only with a new measurement)

- **Handle-only public C API.** Values and handles cross the API, never pointers into the library's memory. A backend identifier (sokol, flecs, Jolt) never appears in a public header.
- **An application links only what it uses.** Optional subsystems are never named by the core. Web size is measured per example in CI, with a budget per game.
- **Bulk calls for hot paths.** A call that reads or writes many objects accepts a caller-owned array and a count, filled or read in one call. This rules out a shared scratch area (librl's, dropped: results overwrote each other between calls, and views broke when wasm memory grew), and a command stream within a process (wg-vf's, which wins only across a process or network boundary; libwgt's LINEAGE.md). Heavy per-entity loops run as C systems (ECS, physics). Scripts set intent; they don't drive every transform every frame.
- **One async model.** Tasks polled from the frame. No synchronous twins, and no callbacks across a binding.
- **Bindings generated from the headers.** One name per C call, with sugar on top. Exports are called by quoted key so minification can't break them. Binding marshalling never piles up on the wasm stack.
- **Web first.** WebGL2 is the default, with WebGPU behind a build option until the condition in libwgt's ROADMAP holds. Threads are optional: a page that can be cross-origin isolated may use several cores through shared memory (Rob's, 2026-12-14), and every game still runs without isolation.
- **Failures are visible.** A failed load logs once and draws a placeholder. A failure is never silent.
- **"Later" has a checkable condition**, never "when we need it".

## Tech stack

- **Core: C (C11).** It provides the tightest wasm, the C ABI that bindings require, and the best tooling (sanitizers, clang checks). Nim and Zig were considered; C won on wasm size, ABI simplicity, and reliability for the agent.
- **Platform and graphics: sokol** (app, gfx, audio, fetch), vendored. One backend layer, never our own abstraction over several.
- **Games: JavaScript and TypeScript, and C.** A JS or TS game runs on the web host through the JS binding; a C application builds against the library natively or for the web (`wgf_app`). The `wgf` tool creates, runs, serves, and exports a JS game. The core doesn't include any other language.
- **Other languages are bindings, in repositories of their own.** Each is generated from `libwgf-api.json`, the public API as JSON, and builds against the SDK; libwgf doesn't know about any of them. A language that compiles to JS reaches the host through the JS binding, and libwgf's staged trim step links it a host of only its calls.
- **JS/TS binding: the one way JS reaches the wasm host.** It is generated from the headers: ES modules, `.d.ts` declarations, and each header comment as its JSDoc. It is the public API JS and TypeScript games are written against, and a language that compiles to JS goes through it too. When one requires something the JS binding can't express cheaply, extend the JS binding; never bypass it.
  - Source: wgrender-c's `bindings/js` (generator, runtime, guest, type tests, examples), proven there and not yet carried into libwgt. Its runtime rules carry over: records through one fixed slot, strings released per call, getters that fill a caller's object or array, quoted keys.
  - Checked by: a TypeScript type test, JS examples in the browser checks, the JS-to-wasm call benchmark, and the binding's size in the size table. Its cost was about 3% of download in wgrender; it stays measured, not assumed.
  - Versioned like the C API, with the version stamps checked at startup.
- **One kind of object: the actor** (Rob's decision, before the racer). This is Godot's tree with Unity-style components, named like the theatre it plays in: **actors** on a **layer**, loaded from **scene** files. Unreal's Actor-with-components is the same model, and wg-core's `actor` the same word. The roots are `layer2d` and `layer3d`, like the other 2d/3d pairs (camera, shape, emitter) and Flash's Layer and Layer3D. The old names (`wgf_node`, `canvas`, `layer`) go, without aliases.
  - Everything is an actor in one tree, with a transform and a place in the hierarchy. There isn't a separate entity object.
  - Visuals are actor kinds: sprite, shape, text, emitter, model, light, camera.
  - Any actor can carry behaviors (several, even of one type) and data components (motion, collider, game data), UI actors and cameras included.
  - Simulation and drawing are split inside the actor: an actor with simulated components maintains a transform at the tick rate and draws an interpolated one, so determinism, interpolation and co-op replication retain what they require.
  - A headless server runs the same tree without GPU resources behind the visual actors.
  - Scene files and prefabs describe actor trees with their components.
  - The pub/sub bus's subjects are actors, and an event may bubble up the actor tree, Flash-style (capture down, then bubble up, either one stoppable), so a click inside a panel reaches the panel and a hit on a weapon reaches its wielder. Bubbling is opt-in per event type.
  - **Actors stay light, by rule and by measurement.** Godot's nodes are known to struggle at scale for four reasons: each node is a heavy object (signals, notifications, name, metadata); the engine calls into a script once per node, every frame; transforms propagate through the tree; and its C# binding allocated on every call. libwgf avoids all four by design and holds itself to that:
    - an actor is a handle into data-oriented C storage, with optional fields stored only when used;
    - C never calls into a script once per actor;
    - the binding doesn't allocate;
    - the scale escape hatches are still actors (instancing, emitters, batch query systems).
  - **Finding an actor:**
    - keep the handle `spawn` returns (a behavior always has its own actor);
    - a path relative to an actor (`car.find("wheel_rl/smoke")`) for a prefab's parts;
    - a name unique within its layer (`layer.find("player")`);
    - tags (`tagged("enemy")`);
    - by component or behavior (`with(Health)`);
    - spatial queries (an area, a ray);
    - and, in co-op, a stable id.
    Lookups are indexed, never a walk of the tree, and many results go into a caller-owned array. The docs teach finding once and keeping the handle, never a find every frame. Scene files refer to other actors by name or path (`target=@start_gate`), resolved once when the scene file loads. The unification step covers handles, paths, names, and lookup by component or behavior; tags, spatial queries and stable ids come where the ROADMAP has them.
  - **An actor benchmark** is recorded beside sizes and frame times: 10k and 50k actors, static and moving, in deep and flat trees, with and without behaviors, and churn (1,000 spawned and destroyed a second). It records bytes and time per actor, and CI fails a regression the way the size table does.
  - The internals stay data-oriented C behind handles (Godot's servers are the same shape). flecs, or plain arrays, store the components; milestone 3 settles which by measurement.
- **Physics:** Box2D v3 (C) for 2D. Jolt (through its C API) for 3D, which provides vehicles for the racing game. Each is an optional module.
- **Game UI: Clay for layout, plus libwgf's own widget layer.** Clay only lays out boxes and hit-tests them; it doesn't have widgets. libwgf's ui module adds:
  - buttons, sliders, toggles, and text fields with the clipboard
  - focus, with keyboard and gamepad navigation
  - drag and drop (the ARPG inventory) and tooltips
  - per-game styling
  It is immediate-mode, drawn by libwgf, and small enough for the web budget. Each widget is added when a milestone requires it, starting with Asteroids' menus.
- **Developer UI: Dear ImGui through cimgui**, as an optional module linked only into development builds. Use it for inspectors and debugging; it never ships in a game.
- **Assets:** cgltf, stb, dr_libs and fontstash, as in the references. Fetch over HTTP on the web, and a fetch hook on the desktop.
- **Networking: an optional module.** WebSocket client (browser and desktop) plus a headless server running the game's own simulation without a window or GPU: a JS game's under node on the headless web host (as `wgf run` runs one), a C application's natively on a headless variant. The server is authoritative, clients predict their own player, and everything else is interpolated.
- **Distribution: an SDK.** libwgf ships as one tree an application builds against, located by `WGF_HOME`: the headers, the library by platform and configuration, the web host, the JS binding, the CMake, the tools, and the API file, staged in a checkout's `dist/` and released as one archive per developer's system. libwgf is under the zlib license; an application ships the vendored code's notices, which libwgf's tools place beside it.

## Architecture

- **Layers with dependencies pointing down:** core, platform, gfx, audio, asset, then the optional modules (ecs, physics2d, physics3d, ui, net), then app. Each is listed in `docs/ARCHITECTURE.md`.
- **Scene files as data:** a text scene file format (diffable) containing entities, components and prefabs. Prefabs are spawned at runtime.
- **Behavior in the application's language** (JS or TS for libwgf's games), attached to actors. Lifecycle: create, tick (fixed rate), frame (interpolated), destroy, trigger enter and exit.
- **Reloading assets and scene files while an application runs:** an application can choose to reload changed assets and scene files at run time. It enables it with `wgf_asset_enable_reload` (and `wgf_scene_file_enable_reload`, for scene files), and `wgf_asset_reload(path)` then loads a changed asset or scene file again in place, each resource retaining its handle. Natively, with reload enabled, libwgf also watches the files it loaded and reloads one when it is saved. An application's code is not libwgf's to reload. `wgf serve` uses this for a JS game in the browser, the everyday loop: an asset or a scene file saved is reloaded in the running page, and a module saved loads the page again.
- **Export:** one command (`wgf export`) builds a JS game for the web, a static folder with its host trimmed to the calls it makes, then smoke-tests the result. A C application builds natively with CMake.

## Agent-drivable

An agent must be able to build and check a game without a human looking:

- `wgf` CLI: create a project from a template, build, run headless for N frames, screenshot, dump the world as text, and run a scripted input sequence.
- Each game ships a scripted playthrough (inputs over time with assertions) that runs in CI.
- If a change can only be checked by a human looking at it, that is a missing tool. Build the tool first.

## Not in v1

- **No editor GUI.** Scene files are text, and the CLI plus hot reload are the authoring loop. Build an in-game inspector on the Dear ImGui module when a milestone requires one. A web editor comes after milestone 3, designed from what the ARPG slice required.
- Also out: consoles, native mobile, a scripting language built into libwgf (another language is a binding of its own), our own abstraction over multiple render backends, and accounts, matchmaking or persistence on the server.
