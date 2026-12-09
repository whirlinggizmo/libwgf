---
name: add-scene
description: Give a libwgf game its screens as scenes on the stage: a title, play, a pause menu, game over, each made in code or from one scene file, pushed, popped, and replaced with a transition. Use when a game has more than one screen, a menu over play, or levels to change between.
---

# Scenes on the stage

A scene is one part of a game shown and run as a whole. The stage is the one stack of them: the top scene runs, and the scenes under it pause or keep running as each states.

## A scene from a file

1. **Write it**, `assets/scenes/pause.scene`. Its top actors are its layers, in the order they draw, and everything else is a block under one of them. The scene's own settings are a `scene` line in a block of its own:

   ```
   wgf-scene 2
   actor pause
     scene opaque=false pausing=true
     behavior name=PauseMenu
   end
   actor hud
     layer2d
   end
   actor hud/title
     text string="Paused" size=32 color=#FFFFFF
     transform position=340,260,0
   end
   ```

   - `opaque=false`: the scene under it is still drawn. `pausing=true`: it is paused while this one is on top.
   - A 3D layer names its camera, an actor on it: `layer3d camera=@eye`, with `actor world/eye` holding a `camera3d` line. Lights are `light` lines.
2. **Make and push it**: `const pause = Scene.createFromFile("scenes/pause.scene"); Stage.pushScene(pause);`. It is built once its file has loaded; the change waits until then. The scene owns its layers and frees them, and what was created while it was on top, when it is destroyed.

## A scene in code

1. `const play = Scene.create();`, then its layers in the order they draw: `Scene.addLayer(play, world); Scene.addLayer(play, hud);`.
2. Its rules are a behavior on the scene itself (`Actor.addBehavior(play, "Play")`), which hears `onSceneEnter(from)` and `onSceneExit(to)`.

## Changing between them

- `Stage.pushScene(scene)` places one on top (a pause menu); `Stage.popScene()` removes the top and returns to the one under it; `Stage.replaceScene(scene)` swaps the top (title to play, a level to the next).
- A transition: `Stage.setTransition(Transition.FADE, seconds)` (the `Transition` enum's page has the others), with a color and an ease.
- A loading scene shown while the next one's files load: `Stage.setLoadingScene(scene)`.
- Each frame, `Stage.draw()` draws the stack in place of drawing layers yourself.

Publish the scene on top as a probe (`Probe.setText("scene", "pause")`) so an autopilot can expect on it.
