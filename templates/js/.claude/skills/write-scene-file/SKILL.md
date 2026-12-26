---
name: write-scene-file
description: Describe a level, a menu, or a set of prefabs as a libwgf scene file (text, `wgf-scene 2`) in place of code, then load it, spawn it, and spawn its prefabs. Use when a game's content should be data: a level's layout, an enemy's kind, a HUD.
---

# A scene file

A scene file is text in `assets/`: blocks of actors, each with its kind, components, and behaviors. Changing a level is then editing the file, which `wgf serve` reloads in place. The whole format is in the guides (<https://whirlinggizmo.github.io/libwgf/api/llms-medium.txt>, "Scene files"): every kind and component with its keys.

1. **Write the file**, `assets/level.scene`:

   ```
   wgf-scene 2
   collider_layers player=1 enemy=2 shot=4
   prefab crate
     shape2d rectangle=24,24 color=#C08040
     collider rectangle=24,24 collision_layer=enemy collision_mask=shot
   end
   actor floor
     shape2d rectangle=800,16 color=#404858
     transform position=400,580,0
   end
   actor guard
     shape2d rectangle=24,32 color=#C04040
     transform position=200,548,0
     behavior name=Patrol right=600
   end
   actor guard/label
     text string="guard" size=14
     transform position=0,-28,0
   end
   ```

   - A block is `actor <path>` or `prefab <path>` until `end`. A path names its parent by `/`: `guard/label` is under `guard`, and its parent's block comes first.
   - One kind line at most (`sprite`, `shape2d`, `text`, `model`, `emitter2d`, a camera, a light); none is a plain actor, a group.
   - `from <prefab>`, first in a block, starts it as that prefab.
   - A `collider_layers` line names the file's layers; `collision_layer=` and `collision_mask=` then accept the names.
2. **Load it** in `init`: `sceneFile = SceneFile.create("level.scene")`. It is PENDING at first.
3. **Spawn it once it is READY**, under a layer:

   ```js
   if (!loaded && Resource.getStatus(sceneFile) === ResourceStatus.READY) {
       loaded = true;
       sceneFile.spawn(layer);
       guard = layer.findActor("guard");        // by name, anywhere on the layer
       label = guard.find("label");             // by path, from an actor
       crate = sceneFile.findPrefab("crate");   // found once, kept
   }
   ```

   A file that FAILED logged each bad line with its number.
4. **Spawn its prefabs** during play: `crate.spawnAt(layer, x, y, 0, angle)`.
5. **Register the behaviors it names** before it is spawned (`Behavior.register`), and enable each optional part it asks for before `App.run`: `App.enableArcade2d()` for an `arcade2d` line, `App.enableArcade3d()` for an `arcade3d` line or a collider's `box`, `App.enableEmitters()` for an `emitter2d` or `emitter3d`, `App.enableTrails()` for a `trail3d`, `App.enableDecals()` for a `decal3d`, `App.enableGltf()` for a `model path=`, `App.enableEnvironments()` for a layer3d's `environment=` or `background=`, `App.enableShadows()` for a light's `shadows=true`, `App.enablePhysics2d()` for a `body2d` or `joint2d`, `App.enablePhysics3d()` for a `body3d`, and with it `App.enableVehicles()` for a `vehicle` and `App.enableCharacters()` for a body of `type=character`. A line whose part isn't enabled is skipped, with one error in the log naming the call.
6. **A model's parts**: under an actor with `model path="car.glb"`, a block at `car/wheel_fl` is the file's node of that name, its lines applied to it.
7. **See what is there**: `wgf dump` writes the running game's actors in this same format.

A file with layers (`layer2d`, `layer3d`) or a `scene` line is a whole scene, made by one call: the add-scene skill.
