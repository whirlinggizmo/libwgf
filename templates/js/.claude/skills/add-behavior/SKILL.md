---
name: add-behavior
description: Add an actor whose game logic is a behavior: a class extending Behavior, registered by name, added to the actor in code or by a scene file's line, with its parameters, ticks, and events. Use for an enemy, a pickup, a projectile, a door, or anything with rules of its own.
---

# An actor with a behavior

A behavior is the game's code on one actor. libwgf creates an object of the class for each actor that has it, and calls it each tick and for the actor's events.

1. **Write the class**, in its own module or beside its kind:

   ```js
   import { Actor, Behavior, Motion } from "./wgf-typed.js";

   export class Patrol extends Behavior {
       onCreate() { this.right = this.getParamNumber("right"); }
       onTick(dt) {
           if (Actor.getPosition(this.actor).x > this.right) Motion.setVelocity(this.actor, -100, 0, 0);
       }
       onTriggerEnter(other, layer) { Actor.destroy(other); }
   }
   ```

   `this.actor` is the actor it is on. The callbacks are `onCreate`, `onTick(dt)`, `onFrame(dt)`, `onDestroy`, `onTriggerEnter` and `onTriggerExit` (colliders), `onContactBegin` and `onContactEnd` (physics bodies), and `onSceneEnter` and `onSceneExit` (a scene's own behavior).
2. **Register it once**, in `init`, before anything that has it is created: `Behavior.register("Patrol", Patrol)`.
3. **Put it on an actor**: `Actor.addBehavior(actor, "Patrol")` in code, or a line in a scene file's block, where its other keys are its parameters:

   ```
   actor guard
     shape2d rectangle=24,32 color=#C04040
     motion velocity=100,0,0
     collider rectangle=24,32
     behavior name=Patrol right=600
   end
   ```
4. **Parameters** are read in `onCreate`: `this.getParamNumber("right")`, `this.getParam("label")`, `this.getParamActor("target")` (a scene file's `target=@name`).
5. **The object exists from the next tick**, not inside the call that added the behavior: `Behavior.of(actor, "Patrol")` is null until then.
6. **Collisions**: a trigger requires a collider on both actors (`Actor.addComponent(actor, Component.COLLIDER)`, `Collider.setRadius`, or a scene file's `collider` line) whose layer and mask meet. `onTriggerEnter(other, layer)` then hears it.
7. **A name without code** is a tag: `Behavior.tag("Bullet")`, found with `Actor.findWithBehavior`.
8. **Check it**: publish a probe the behavior changes, and expect on it in an autopilot file.

A vector getter fills an object you pass (`Actor.getPosition(actor, this.at)`), so a behavior that reads one every tick keeps the object as a field.
