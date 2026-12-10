---
name: start-game
description: Lay out a new libwgf game in JavaScript, from what `wgf new` created: its design size, its layers, its first actors, its probes, and its smoke autopilot. Use when starting a game or replacing the template's ship.
---

# Starting a game

`wgf new` created a working application: `src/main.js` (a ship that turns), `web/index.html`, `wgf.json`, and `autopilot/smoke.autopilot`. Keep it running while you change it: `wgf serve` rebuilds and reloads the page as a file is saved.

1. **Read the index first**: <https://whirlinggizmo.github.io/libwgf/llms.txt>. Find the types the game requires (sprites or models, input, sound, UI, scenes) before writing any of it.
2. **The design size**: `Presentation.set(PresentationMode.FIT, width, height)` before `App.run`. Everything is then placed in those coordinates, whatever the page's size. A game for phones sets a portrait design and keeps its HUD in the safe area (`Presentation`'s page).
3. **The callbacks**: `App.run(init, tick, frame, shutdown)`, any of them null.
   - `init` runs once the window exists: create layers and actors, and start loads here.
   - `tick(dt)` is the fixed step: game rules, so a run is the same every time.
   - `frame(dt)` draws: `layer.draw()`, then immediate drawing and the UI over it.
4. **Layers and actors**: a layer is the root of a tree (`Layer2d.create()`, `Layer3d.create()`). Everything shown is an actor under one: `Sprite.create(texture)`, `Shape2d.create()`, `Text.create(null)` (a null font is the default), `Model.create(mesh)`, then `actor.setParent(layer)` and `actor.setPosition(x, y, 0)`. Each create returns an object whose calls are its methods, or `null` when it fails.
5. **Files**: `Asset.setHost("assets")` in `init`, then paths from that folder (`Texture.create("ship.png")`). A resource is PENDING until it loads; what uses it draws once it is READY, without code of yours.
6. **Motion and rules on actors**: a component moves an actor without code (`actor.addComponent(Component.MOTION)`, then `actor.motion.setVelocity(100, 0, 0)`); a behavior is your code on one (the add-behavior skill).
7. **Probes**: publish what a check should see, each frame or as it changes: `Probe.setValue("score", score)`.
8. **The smoke autopilot**: change `autopilot/smoke.autopilot` to press what the game's first seconds require and to expect on those probes (the check-and-export skill). Run `wgf autopilot autopilot/smoke.autopilot`.

A game with more than one screen is scenes on the stage (the add-scene skill); a level is a scene file (the write-scene-file skill).
