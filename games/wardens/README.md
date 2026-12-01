# Wardens

Helix's engine trial on [libwgf](https://github.com/whirlinggizmo/libwgf), in JS on its typed layer: a warden in a walled arena holding out against waves of enemies, wearing the gear she finds. The game is helix's `docs/trials/templates/wardens/spec.md`, unchanged, and so are its assets (`assets/CREDITS.md`); it is graded on that trial's `grading.md`. WASD or the arrows (a pad's left stick, or a finger anywhere on the play area) move her; her weapons strike on their own; Q (a shoulder button, or the bottom-right button on a touch screen) switches them once she has both; Escape or P (Start, the top-right button) pauses.

```sh
wgf serve                                   # in a browser, reloading as you save
wgf autopilot playthrough.autopilot         # the playthrough, headless under node (--web: in a browser)
wgf autopilot shots.autopilot --web --screenshots DIR   # the same, its play, cards and after saved as PNGs
wgf export --web                            # export/web, trimmed and smoke-tested
```

- **Run options:** `--enemies=N` (N alive from the start, the cap maintained there), `--seed=N` (the spawns' seed: the same seed plays the same enemies), `--frames=N` (quit after N frames), `--play` (past the title); on the web, `?enemies=200&seed=1`.
- **Screenshots** for grading: `shots.autopilot` with `--web --screenshots DIR` saves the play, the cards, and after. A JS game doesn't have a desktop application, so helix's `take_screenshots.py`, which runs one, doesn't apply.
- `src/main.js`: the screens (title, play, pause, level up, game over), the arena, the camera and lights, the HUD and the health bar, the controls. `src/game.js`: the play (the enemies, shots, gems, and warnings with it), at a fixed 60 ticks a second. `src/character.js`: a modular character, four part models on one skeleton assigned Animations.glb's clips, parts swapped in step. `src/fx.js`: sparks, the target ring, spawn warnings, the hit flash's materials. `src/menu.js`: the menus' widgets, nine-sliced from `assets/ui/`. `src/save.js`: the best time and the volume, in `user:wardens.save`.
- **Shaders:** `shaders/ring.glsl` (the target ring), `warning.glsl` (spawn warnings, their fill passed in), `flash.glsl` (the hit flash on the skinned, lit enemies), packed by `python3 tools/pack_shaders.py` into `assets/shaders/*.wgfshader`, which are committed (`--check` fails when one is stale).
- **Probes** (for the autopilots): `wardens.ready`, `wardens.state` (0 loading, 1 title, 2 play, 3 paused, 4 level up, 5 game over), `wardens.alive`, `wardens.kills`, `wardens.level`, `wardens.hp`, `wardens.time`, `wardens.x`, `wardens.z`, `wardens.gun`.
- `src/assets.js` and `src/card.js`: the files it loads, and a level-up card.
- `wgf dump` doesn't have anything to show: Wardens doesn't use an ecs component.
- What it took, and where libwgf didn't have a call for what the spec requires: [NOTES.md](NOTES.md) (the record of its writing).
