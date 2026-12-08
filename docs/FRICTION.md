# Friction

Each workaround a game had to make, and each use of libwgf that was awkward, as the game's developer found it (SPEC.md, "Games test the framework only if they can't bend it"). A game developer works from the public API, the docs, and `wgf new` alone, and may work around a gap only by logging it here. A milestone closes only when each of its entries is triaged: it became a framework task (in ROADMAP.md), or a decision was recorded that the workaround is fine (in HISTORY.md, with why).

An entry is added by the game's developer, under its game, newest last, and is never rewritten; its triage is added to it. A triaged entry stays until its milestone closes, then moves to HISTORY.md with the milestone's record.

## Format

```
### <game>: <what was missing or awkward, in a few words>

- **Where:** <file and line, or the function, in the game>
- **Missing:** <what the framework lacked, or what made the use awkward>
- **Workaround:** <what the game did instead; "none" if it went without>
- **Cost:** <what it cost: lines, time, a measured number, a behavior the player sees>
- **Found by:** <the session: the game's developer, a clean-room rebuild, an adversarial review, a jam simulation>
- **Triage:** <empty until triaged; then "task: <ROADMAP step or item>" or "fine: <HISTORY entry>">
```

## Entries

Asteroids (milestone 1), from step 0 of milestone 2: the clean-room rebuild (`../libwgf-cleanroom/asteroids/FRICTION.md`, its entries numbered as there), the adversarial review (`../libwgf-review/asteroids/REVIEW.md`, its findings numbered as there), and what the triage itself found.

### Asteroids: `wgf` isn't on PATH, and the docs write it bare

- **Where:** BUILDING.md's "Games" block; `wgf new`'s closing message ("`cd ... && wgf serve`")
- **Missing:** a step putting `wgf` on PATH, or the docs saying how; after `cd` into a game, `wgf serve` is written bare
- **Workaround:** called it by its absolute path the whole session
- **Cost:** about a minute
- **Found by:** the clean-room rebuild (its #1)
- **Triage:** fixed in step 0: BUILDING.md says how to put the repository on PATH (and on Windows, `python <libwgf>\wgf`), and `wgf new` names the `wgf` it ran as

### Asteroids: the autopilot format is documented only in a private header

- **Where:** BUILDING.md and ARCHITECTURE.md, pointing to `app/src/wgf_app_autopilot_priv.h`; the template's `smoke.autopilot`, which shows only `expect` and `end`
- **Missing:** the format in a doc a game's developer reads: how to press, hold, and release a key, the comparison operators, the pad and mouse lines, the key names
- **Workaround:** probed the parser with junk lines until its errors gave the syntax away; the pad and mouse lines, and the operators, stayed unknown
- **Cost:** about 8 minutes, a dozen throwaway runs
- **Found by:** the clean-room rebuild (its #2)
- **Triage:** fixed in step 0: the format is BUILDING.md's ("Autopilot files"), the private header points there, and the template's smoke autopilot presses a key as an example

### Asteroids: no sound without bringing files

- **Where:** the game's sound effects
- **Missing:** a way for a first-time developer with no assets to make a sound: the template ships none, `tools/gen_sounds.py` writes the repository's own Asteroids' sounds, and no call makes a sound from samples in code
- **Workaround:** a game-side `tools/gen_sounds.py` (standard library `wave`), writing WAVs into the game's assets
- **Cost:** about 10 minutes, 60 lines
- **Found by:** the clean-room rebuild (its #4)
- **Triage:** task: milestone 2.5, "Sounds without files" (a sound from samples made in code, and a starter sound in the templates)

### Asteroids: hiding an entity's node does nothing

- **Where:** the game's `showShip` (`game/src/Main.hx`)
- **Missing:** a way to hide what an entity shows. Its node draws nothing itself, so `entity.getNode().setVisible(false)` returns true and changes nothing (as `wgf_node.h` says, `visible` is a node's own output); `enabled` would also stop its emitter's live particles
- **Workaround:** hid the SHAPE2D component's node instead
- **Cost:** about 5 minutes, 5 lines
- **Found by:** the clean-room rebuild (its #7)
- **Triage:** fixed in step 0: `wgf_entity_set_visible` and `_is_visible` hide or show everything an entity draws (its component nodes' output), while it moves, ticks, and its emitters keep simulating

### Asteroids: an autopilot's own `screenshot` line overrides `wgf screenshot --frame`

- **Where:** `wgf screenshot --frame 250 --autopilot autopilot/playthrough.autopilot`
- **Missing:** `--frame` winning over the file's own `screenshot` lines, or a warning; and `wgf autopilot --web` saving its named shots anywhere
- **Workaround:** filtered the file's screenshot lines out into a scratch copy
- **Cost:** about 5 minutes, two wasted browser runs
- **Found by:** the clean-room rebuild (its #8)
- **Triage:** the override fixed in step 0 (`wgf screenshot` and `wgf dump` drop the file's own screenshot lines, and say so); saving the named shots is a task: milestone 2, step 4, with the slice's autopilot tooling

### Asteroids: arrow keys drive both the game and the UI's focus, and the autopilot can't expect on text

- **Where:** the game-over screen (`game/src/Main.hx`, `gameOverScreen`)
- **Missing:** nothing in libwgf for the keys (the UI moves focus on arrows, as `wgf_ui.h` says); but probes are numbers only, so the autopilot couldn't check which button had focus, and finding it took a log line a frame
- **Workaround:** the game-over buttons appear 1.2 s after the panel; the playthrough stops steering before the game ends
- **Cost:** about 8 minutes, 12 lines
- **Found by:** the clean-room rebuild (its #9)
- **Triage:** fine for the keys: the game's design, a delay before a menu takes input, as the record says (HISTORY.md, "Step 0, Asteroids' friction triaged"); task for the text: milestone 2, step 4, an autopilot `expect` on the UI's focus and on text probes, which the racer's menus need too

### Asteroids: the template pins the web canvas to 800 by 600 in the page's corner

- **Where:** the template's `Main.hx` (`Window.setSize(800, 600)`)
- **Missing:** a design resolution with a fitting mode; on the web, `Window.setSize` pins the canvas, so the game sat in a corner of the page, and fitting, letterboxing, clipping, and the HUD's placement were left to the game
- **Workaround:** `Window.setSize` only off the web; a `Camera2d` zoomed to fit the field; `Render.pushClip` to the letterboxed field; the HUD placed by hand in the fitted rectangle
- **Cost:** about 10 minutes, 25 lines
- **Found by:** the clean-room rebuild (its #11)
- **Triage:** fixed in milestone 2, step 2: the presentation mode (`wgf_presentation.h`); the template sets an 800 by 600 design, fit, and no window size

### Asteroids: an export is smoke-tested only, and leaves a file in the desktop folder

- **Where:** `wgf export`; `export/desktop/.wgf-run.autopilot`
- **Missing:** a way to fly the game's own playthrough against the export; and the smoke run's copy of its autopilot left beside the shipped binary
- **Workaround:** ran `wgf autopilot --web` on the development build instead
- **Cost:** about a minute
- **Found by:** the clean-room rebuild (its #12)
- **Triage:** the leftover fixed in step 0 (a native run's autopilot file goes in a scratch folder, removed after, never beside the program); flying a chosen autopilot against the export is a task: milestone 2, step 4 (`wgf export --autopilot`)

### Asteroids: what worked (five notes)

- **Where:** the clean-room rebuild's #3, #5, #6, #10, #13
- **Missing:** nothing. `wgf new` and a headless autopilot worked first try; the headers are the docs, and thorough; the game compiled and ran first try, the generated Haxe reading like the headers; an autopilot's failure prints the probe's value, which with `wgf dump` made it a debugger; and exports are small (273 KB) and quick
- **Workaround:** none
- **Cost:** none
- **Found by:** the clean-room rebuild
- **Triage:** fine: kept as they are, and kept so (a change that loses one of them is a regression)

### Asteroids: not verified by the rebuild

- **Where:** the clean-room rebuild's "Not verified"
- **Missing:** a check of the sounds by ear (no audio device there), of the gamepad (the format it found had no pad lines), and of the desktop window by eye
- **Workaround:** none
- **Cost:** none in the build; the three are unchecked in that game
- **Found by:** the clean-room rebuild
- **Triage:** fine: the pad lines exist and are now documented (the autopilot format entry above); sound and the desktop window are checked by libwgf's own audio tests and window checks, not a game's

### Asteroids: spawn protection by `setMask(0)` doesn't protect (a live bug)

- **Where:** `games/asteroids/src/Ship.hx` (`setMask(0)` while it blinks, `setMask(2)` after); the scene file's ship `layer=1 mask=2`, rock `layer=2 mask=5`
- **Missing:** the collider's rule where it was needed: `wgf_collider.h`'s opening comment states it (a pair meets when either side's mask has the other's layer), but the mask's own line said only "what it is, and what it meets", and the game read it as one-sided, so a rock (mask 5) still met a ship whose mask was 0, and a ship respawned onto a rock died blinking; and a way to switch a collider off without editing bits the scene file owns
- **Workaround:** none that works: the game believed the mask protected it
- **Cost:** a bug a player meets, which no autopilot checked
- **Found by:** the adversarial review (its #1)
- **Triage:** fixed in step 0: the rule stated again on the mask's line and in ARCHITECTURE.md; `wgf_collider_set_enabled` and `_is_enabled` switch a collider off, its settings kept; Asteroids' ship uses it; the ecs's tests hold that a switched-off collider meets nothing from either side, and that one switched on again meets as its settings say. An area query (anything on these layers within a radius, no entity needed) is a task: milestone 2.5

### Asteroids: no logical resolution or screen fitting; on the web the canvas is pinned to the top-left

- **Where:** `games/asteroids/src/Main.hx` (`WIDTH`, `HEIGHT` in five places, `Window.setSize`); the scene file's `bounds rect=0,0,960,720`, three times
- **Missing:** a design size with a fit mode, bounds that can take the design area, the UI and `Draw` sharing its coordinates; and the docs saying that `Window.setSize` on the web fixes the canvas's size over the page's fill
- **Workaround:** none: the game is 960 by 720 at the top-left of any browser
- **Cost:** cut off on a phone, a corner of a large monitor; on a resized desktop window the menus and the field drift apart
- **Found by:** the adversarial review (its #2); the clean-room rebuild's #11 too
- **Triage:** fixed in milestone 2, step 2: Asteroids sets a 960 by 720 design, fit, and its scene file's bounds take the visible area (`bounds visible=true`); the `Window.setSize` sentence fixed in step 0 (`wgf_window.h`), and pointed at the presentation in step 2

### Asteroids: input mapped by hand

- **Where:** `games/asteroids/src/Ship.hx` (turn, thrust, fire as `||` chains of keys, pad 0's buttons, and stick and trigger thresholds); the title's help line
- **Missing:** named input actions bound to keys, pad buttons, axis directions, and touch regions, read across every pad, their bindings listable for help text and a remap screen
- **Workaround:** the chains; pad 0 only; no touch
- **Cost:** about 15 lines; unplayable on a phone; help text out of step with the bindings
- **Found by:** the adversarial review (its #3)
- **Triage:** task: milestone 2, step 4 (input actions, which the racer's `Car.hx` sketch now uses)

### Asteroids: four timers by hand, one already wrong

- **Where:** `games/asteroids/src/Main.hx` (`waveDelay`, `respawnDelay`), `Ship.hx` (`cooldown`, `safe` and its blink)
- **Missing:** timers on the tick clock owned by a behavior or the runtime (`after`, `every`, a cooldown), ended with their owner, cleared with a state; and a blink for a node
- **Workaround:** floats counted down by `dt`; `start()` resets neither delay, so a partial wave delay carries into the next game
- **Cost:** about 20 lines, and the stale-delay bug
- **Found by:** the adversarial review (its #4)
- **Triage:** task: milestone 2.5 ("Timers"); the stale delay fixed in the game in step 0 (`start()` resets both)

### Asteroids: a voice pool for one-shot sounds; the `voice` component unused

- **Where:** `games/asteroids/src/Sounds.hx` whole, copied in `games/asteroids/js/src/sounds.js`; `Ship.hx`'s thrust loop
- **Missing:** a fire-and-forget sound (`Audio.playOneShot`, a mixer-owned pool with a polyphony limit); and the docs saying the ecs's `voice` component holds a loop that ends with its entity
- **Workaround:** voices preallocated per sound and rotated; a global thrust voice the ship switches and must stop in `onDestroy`
- **Cost:** about 40 lines, twice
- **Found by:** the adversarial review (its #5)
- **Triage:** task: milestone 2, step 14 (the racer's engine, tires, and impacts need one-shots, and the component voice shown and documented there)

### Asteroids: prefab variants by name and string parameters; numbers twice

- **Where:** `games/asteroids/src/Rock.hx` (`PREFABS`, `RADII`, `SPEEDS`, `POINTS` by size; `setParam("size", ...)` after the spawn); the scene file's collider radii and margins
- **Missing:** typed behavior fields (milestone 3's); and the docs saying when `onCreate` runs (at the runtime's next poll, after the code that spawned it returns, so a parameter set right after `spawn` is there)
- **Workaround:** the size set as text after the spawn and read back as a number; radii kept twice
- **Cost:** a hidden ordering contract, and tuning that has to happen in two files
- **Found by:** the adversarial review (its #6)
- **Triage:** the `onCreate` timing documented in step 0 (`Behavior.hx`); typed fields are milestone 3's (SPEC); the game reading its prefabs' parameters and collider radius is fine as a later cleanup, not a framework task

### Asteroids: collider bits, the gun's offset, and the lives icon kept in code

- **Where:** `Ship.hx` (`setMask(2)`, the muzzle at 18 units, `drawIcon`'s outline)
- **Missing:** named layers in the scene file format; named points on a prefab (markers, sockets)
- **Workaround:** the numbers in code
- **Cost:** a few constants in step with the scene file by hand
- **Found by:** the adversarial review (its #7)
- **Triage:** named layers: task, milestone 2.5; markers: milestone 3 (SPEC's sockets); `setMask(2)` goes with the collider's enable in step 0; the icon: fine

### Asteroids: a one-shot effect is an entity with a lifetime tuned by hand

- **Where:** `Rock.hx`'s `explosion`; the scene file's `explosion` prefab (`lifetime seconds=1.2` against particles living up to 1.0)
- **Missing:** an emitter whose entity ends when it is empty; an owner's particles allowed to finish when it goes
- **Workaround:** a lifetime longer than the particles'
- **Cost:** two numbers in step by hand; the ship's exhaust vanishing with it
- **Found by:** the adversarial review (its #8)
- **Triage:** fixed in step 11: an emitter set ending destroys its actor once it has nothing left to emit and its last particle has died, and one set lingering, destroyed with particles alive, lets them finish at its layer's top (`wgf_emitter2d_set_ending`, `_set_lingering`, the 3D ones too; scene file keys `ending=`, `lingering=`); the explosion prefab ends itself, its lifetime gone, and the ship's exhaust lingers

### Asteroids: spawning is four lines each time, and a missed `snap` is a trap

- **Where:** `Main.hx`, `Rock.hx` (twice), `Bullet.hx`: `spawn`, `setPosition`, `snap`
- **Missing:** a spawn at a place, snapped (`scene.spawnAt`), and a scene file's default parent
- **Workaround:** the pattern, four times
- **Cost:** 12 lines; a forgotten snap draws a sweep from the origin
- **Found by:** the adversarial review (its #9)
- **Triage:** task: milestone 2, step 4 (`wgf_scene_file_spawn_at`; the racer spawns its car and props)

### Asteroids: trigger handling by type tests, a stale-entity guard, and an empty behavior class

- **Where:** `Rock.hx`'s `onTriggerEnter`; `Bullet.hx` (a class with no code); `Main.hx`'s registration
- **Missing:** the runtime dropping a trigger whose entity or other died earlier in the batch (or the docs saying it can arrive); the other side's layer in the trigger; and a behavior name used as a tag allowed without a class (today it logs a warning)
- **Workaround:** an `isAlive` guard; `Std.isOfType` dispatch; an empty `Bullet` class registered to be found
- **Cost:** a few lines, and a class that does nothing
- **Found by:** the adversarial review (its #10)
- **Triage:** task: milestone 2, step 4 (the racer's checkpoints are triggers: the runtime drops stale triggers, a trigger carries the other's layer, and a tag-only behavior name is documented and not warned about)

### Asteroids: UI focus by hand on every screen change; a held fire key can restart the game

- **Where:** `Main.hx` (`Ui.setFocus("again")` from the tick, `setFocus("play")` twice)
- **Missing:** a panel's default focus when the last input was keys or a pad; a guard so a press begun before a screen appears doesn't activate it; confirm keys apart from a game's fire key (input actions)
- **Workaround:** `setFocus` by string id on each screen
- **Cost:** ids duplicated; a player hammering fire as the last ship dies skips the game-over screen
- **Found by:** the adversarial review (its #11); the clean-room rebuild's #9 met the same thing
- **Triage:** task: milestone 2.5 (the UI's default focus and its input guard), with input actions from milestone 2, step 4

### Asteroids: the HUD placed by guessed coordinates

- **Where:** `Main.hx` (score at 24, 16; `wave` at `WIDTH - 120` to look right-aligned)
- **Missing:** alignment on `Draw.text`; anchors for HUD drawing to the visible area's corners
- **Workaround:** a guessed offset
- **Cost:** a label that overflows with another string or font
- **Found by:** the adversarial review (its #12)
- **Triage:** fixed in milestone 2, step 2: `Draw.textAligned`, and the visible area (`Presentation.getVisible`) to anchor to; the wave right-aligned at the design's edge

### Asteroids: the load gate, polled by hand

- **Where:** `Main.hx` (`ready` when the scene file is READY; Play guarded by it)
- **Missing:** nothing structural (polling is the one async model); the template doesn't show the gate, and `SceneFile.spawn` returning 0 before READY says nothing
- **Workaround:** the `ready` flag
- **Cost:** a trap every game meets once
- **Found by:** the adversarial review (its #13)
- **Triage:** fine: polling is right (SPEC's one async model); a spawn before READY logging once is a task, milestone 2.5, and the template's gate comes with step 2's template change

### Asteroids: what the game is right to own

- **Where:** the review's #14: the states, the wave layout, extra lives and score, the jagged rocks, the thrust's intent, the bullet cap, the probes; and `Ship.current`, set and never read
- **Missing:** nothing
- **Workaround:** none
- **Cost:** none
- **Found by:** the adversarial review (its #14)
- **Triage:** fine: the game's to own, as the review says; `Ship.current`, dead code, removed in step 0

### Asteroids: an emitter under a disabled parent still simulates

- **Where:** `gfx/src/emitter/wgf_gfx_emitter2d.c`'s update; any emitter under an entity's node or a subtree switched off
- **Missing:** the update stepping an emitter only when it and every node above it are enabled, as `wgf_node.h` promises ("skipped altogether, with everything under it"). It read the emitter's own flag alone, so particles were born, moved, and aged unseen, and showed aged when the parent came back. libwgt's emitter checks the chain (`enabled_in_tree`); libwgf's CPU emitter, written new in milestone 1, lost it
- **Workaround:** none in the game (Asteroids never disables a parent)
- **Cost:** none seen yet; a pause menu over a scene file with emitters would have shown it
- **Found by:** Rob's question during step 0's triage
- **Triage:** fixed in step 0 (libwgt's check, with a test); the CPU emitter itself is retired at milestone 2, step 11, by libwgt's GPU emitters, which have the check

### Asteroids: the particles are on the CPU; libwgt's were on the GPU

- **Where:** `gfx/src/emitter/wgf_gfx_emitter2d.c`, milestone 1's own emitter
- **Missing:** libwgt's GPU emitter core (2D and 3D in one, each particle written once at birth and moved by the GPU) and the breadth it had; milestone 1 carried no shaders, so it wrote a CPU emitter instead
- **Workaround:** none: Asteroids' few hundred sparks don't feel it
- **Cost:** wgrender-c measured 16,000 particles at 1.1 ms of CPU a frame against 0.1 on the GPU (6.2 against 0.6 on a phone)
- **Found by:** Rob's question during step 0's triage
- **Triage:** fixed in step 11: libwgt's emitter core carried whole, 2D and 3D, and the CPU one retired; a CPU mode for particles that react after birth waits in "Later" on its condition


### Asteroids: a playthrough raced its game's load

- **Where:** `games/asteroids/autopilot/playthrough.autopilot`, flown by the JS Asteroids in CI (0bb429e's run): `at 30 key tap enter`, then `at 31 expect asteroids.state == 1`
- **Missing:** a way for an autopilot to wait for the program: its frames are virtual time, but a load takes real time, so on CI's slower runner the scene file hadn't loaded by frame 30, the title ignored Play, and the run failed; the Haxe game's playthrough had the same race and hadn't lost it yet
- **Workaround:** none: the run failed
- **Cost:** a CI failure on a commit that had passed locally; a flake in every playthrough that acts before its loads end
- **Found by:** CI
- **Triage:** fixed in milestone 2's step 1: `at <frame> wait <probe> <op> <number>` holds the autopilot's clock while the program's frames go on (BUILDING.md, "Autopilot files"); Asteroids publishes `asteroids.ready`, and its playthrough and smoke autopilots wait for it

Racer (milestone 2), from step 4: the game-developer session that wrote the drivable slice outside libwgf (`games/racer/notes/FRICTION.md`, its log entries numbered as there; the game in `../libwgf-racer/game/`), 2026-10-07.

### Racer: the sketch calls what milestone 2 hasn't built yet

- **Where:** the sketches' `Vehicle`, `body`, box sensors, glTF and `AssetGroup`, `Environment`, shadow casting, render targets, custom shaders and effects, `Emitter3d`, `Ui.progress`
- **Missing:** each of them, as the brief expected; the mirror, the speed vignette, tire smoke, shadows, and the sky skipped; the car a prefab of generated meshes, the sky the clear color, the loading screen drawn text
- **Workaround:** Motion for the driving (`ArcadeDrive.hx`), sphere colliders for checkpoints
- **Cost:** none in time; the features skipped
- **Found by:** the racer's session (its #1)
- **Triage:** task: milestone 2's later steps, each where it already is: the vehicle, bodies, and sensors step 5; glTF step 6; shadows step 8; the environment step 9; asset groups and a progress bar step 10; 3D particles step 11; targets, effects, and shaders step 12

### Racer: the sketch's own slips

- **Where:** the sketches' `ChaseCamera.setFov(65)` (radians are wanted), `Laps.passed` (a lap counted on the first crossing), `ChaseCamera`'s spring on the camera's position (it trails a fast car by about 2v/ω), and `getRotation().y` as a heading
- **Missing:** nothing in libwgf: the sketch was wrong
- **Workaround:** degrees converted, the lap rule rewritten, the spring on the yaw only at a fixed distance, the heading kept by the game
- **Cost:** 15 minutes
- **Found by:** the racer's session (its #2)
- **Triage:** fine: HISTORY.md, "Milestone 2, step 4, the racer's friction": the sketch's bugs, recorded as the roadmap says, and the sketch left as it was written

### Racer: a simulated actor's drawn transform can't be read

- **Where:** the game's `Car.hx:33-60`, read by its chase camera
- **Missing:** the transform the ecs draws (between the last two ticks, blended by the tick fraction); a camera on `getWorldPosition` in the frame moves in tick steps while the car it follows moves smoothly
- **Workaround:** the car's transform kept as each tick begins, and blended in the frame by `Loop.getTickFraction()`, matching the ecs only because behaviors tick before the systems move the car
- **Cost:** 15 minutes, about 15 lines, on an ordering stated in three places
- **Found by:** the racer's session (its #3)
- **Triage:** fixed in step 4: `wgf_actor_get_drawn_position` and `wgf_actor_get_drawn_direction` read where an actor is drawn this frame; and `wgf_actor_get_world_position`, which read the drawn matrix (between the ticks in a frame, and in a tick a blend at the last frame's fraction), is now the simulation's everywhere, as ARCHITECTURE.md said the transform was

### Racer: `getRotation` past a half turn, and what Motion's spin does there

- **Where:** the game's `ArcadeDrive.hx:9-13, 89-90`
- **Missing:** a heading read back as it was set (a yaw past a quarter turn reads back as x=π, y=π−yaw, z=π, as `wgf_actor.h` warns), and the docs saying what a y spin does past it
- **Workaround:** the game keeps its heading and sets the rotation and the velocity each tick
- **Cost:** 5 minutes
- **Found by:** the racer's session (its #4)
- **Triage:** fixed in step 4, and a bug found by it: Motion's spin added to the angles read back, so a spin about y turned back at a quarter turn and never got past it; it now turns by each tick's share about the parent's axes, steadily past any half turn, with a test. A heading is read with `wgf_actor_get_world_direction(actor, 0, 0, -1)` (or the drawn one), with no angles; the angles themselves stay as `wgf_actor.h` says (a rotation, given back as some angles that make it)

### Racer: recording a lap needs a window and a person

- **Where:** `wgf autopilot --record`; the game's `tools/drive.py` (197 lines) and its `#if wgf_record` telemetry (`Main.hx:137-162`)
- **Missing:** a way to make a recording with no display and no hands: an agent's session, or CI
- **Workaround:** the record build under Xvfb, driven by a script that reads the game's logged telemetry, steers by pure pursuit, and types keys with xdotool
- **Cost:** 45 minutes, a telemetry block in the game
- **Found by:** the racer's session (its #5)
- **Triage:** task: ROADMAP's "Later", "AI players, an autopilot `set` command, and a supported way to record with no one there", when a game needs AI opponents or recording becomes a burden; until then the racer's `drive.py` stays the game's own tool: it steers by feedback, so a lap re-recorded after the driving changes (step 5's vehicle) is a re-run of it, not a person's time (HISTORY.md, "Milestone 2, step 4, the racer's friction")

### Racer: a recording counts frames from the start, but loading takes real time

- **Where:** the game's start (`Main.hx:118, 212`) and its `lap.autopilot`; BUILDING.md's "Recording one"
- **Missing:** a recording that waits for its load: the recorder writes the inputs by frame from the program's first, and a countdown begun when the scene file loaded starts at a different frame natively, headless, and in a browser, so the keys land elsewhere in the race on replay; the sketch's lap has the same flaw
- **Workaround:** the race starts on the throttle, and the driver adds `at 1 wait racer.state >= 1`
- **Cost:** 20 minutes, one game state, a re-record
- **Found by:** the racer's session (its #6)
- **Triage:** fixed in step 4: every program's autopilot reads `core.loading` (the loads in flight) as a probe, and a recording made while the init's loads are in flight starts with `at 0 wait core.loading == 0`, counts its frames from their end, and writes what came during them at 0, so its inputs land at the same point after the load on any machine; BUILDING.md says so, and that a game whose play starts on its own at the load's end should start it on an input where it can, as the racer did

### Racer: the recorder records the machine's pads

- **Where:** the first recording's `at 0 pad 0 connect`, `pad 0 axis left_x 0.17`: a worn stick's drift, steering the car through a threshold of 0
- **Missing:** BUILDING.md saying a recording takes in every pad connected
- **Workaround:** a 0.2 threshold on the stick (`Main.hx:70`)
- **Cost:** 5 minutes
- **Found by:** the racer's session (its #7)
- **Triage:** fixed in step 4: BUILDING.md's "Recording one" says the pads connected are recorded, drift and all, and flown back in place of the real ones, and to give a stick's binding a threshold above its drift

### Racer: checkpoints as spheres trigger before their line

- **Where:** the game's checkpoints (`Main.hx:103`): a 7.5 m sphere across a 12 m track; the grid 8 m behind the line was inside it
- **Missing:** a box or plane trigger, which is what a gate is
- **Workaround:** the grid moved to 12 m; the line triggers about 8 m early, the same every lap
- **Cost:** 10 minutes, a re-record
- **Found by:** the racer's session (its #8)
- **Triage:** fixed in step 5: a body of type sensor (`wgf_body3d.h`), a box among its shapes, raising the ecs's trigger events to both; the ecs's colliders stay spheres

### Racer: no mesh from vertices; the track is 763 models

- **Where:** the game's `Track.hx:105-132`
- **Missing:** a mesh made from the game's own vertices and indices (meshes are the generated primitives; glTF is step 6), so a ribbon of road along a centerline is unit boxes and planes, seams between them, and a draw each
- **Workaround:** asphalt from overlapping coplanar planes of one tint and normal, curbs at alternating heights
- **Cost:** 20 minutes; 763 static models (the 140 trees' 280 included) with no batching; measured only in a software-GL browser (about 40 fps)
- **Found by:** the racer's session (its #9)
- **Triage:** fixed in step 6: a mesh from a program's own vertices and indices (`wgf_mesh_create_triangles`; `wgf_mesh_create(path)` is glTF's, as every resource's create from a file is), so a track or a road generated along a centerline is one mesh; the track itself becomes glTF in the same step

### Racer: `wgf serve` fails on an initialized instance `final`, Asteroids' `Ship` too

- **Where:** any instance field written `final x = <initializer>` (the game's `Car` and `ArcadeDrive`; libwgf's `games/asteroids/src/Ship.hx`, `final heading = new Vec3()`)
- **Missing:** a hot build that takes them: hotreload-hx's macro wrote each initializer into a method run on an object a reload carries over, `this.x = e`, which Haxe refuses for a final; every error pointed into `deps/hotreload-hx`, none at the game, and only `wgf serve` uses the macro, so check_cli's template game (no instance finals) never showed it
- **Workaround:** the fields made `var`
- **Cost:** 25 minutes to bisect; the documented first step failed on the sample game
- **Found by:** the racer's session (its #10)
- **Triage:** fixed in step 4: the macro sets a final's initializer with `Reflect.setField` (a change to the vendored copy, listed in `deps/hotreload-hx/VERSION` until it went upstream, hotreload-hx 723c9e5, vendored unchanged since), and check_cli's serve step builds a class with an initialized instance final

### Racer: a browser autopilot gets 120 s, and its FAIL gives no reason

- **Where:** `tools/wgf/game.py`'s `run_page(..., timeout=120)`; the CLI's `wgf: autopilot ...: FAIL`
- **Missing:** a time that fits the file (a 3-lap race, 3,704 frames, at a headless browser's 30 to 40 fps), a way to give one, and the reason printed ("nothing ended the run within 120 s" was kept but never shown)
- **Workaround:** the full race flown natively only; the browser flies one lap
- **Cost:** 15 minutes; the browser covers a lap, not the race
- **Found by:** the racer's session (its #11)
- **Triage:** fixed in step 4: a browser run gets two minutes, its last frame's at 3 frames a second, and 30 s for each `wait` (the lap: about 11 minutes, for CI's software drawing; HISTORY.md, "The browser autopilot's allowance"), `--timeout` gives it another, and every FAIL prints why under it (the errors and FAIL lines, or that the run said nothing of a verdict); headless the same, and `wgf export --autopilot` takes the same time

### Racer: `wgf --help` leaves out `autopilot --record` and `export --autopilot`

- **Where:** the top-level help
- **Missing:** the two options, which BUILDING.md and each command's own `--help` have
- **Workaround:** read the command's help
- **Cost:** none measured
- **Found by:** the racer's session (its #12)
- **Triage:** fixed in step 4: the help lists `--record`, `--screenshots`, `--timeout`, and `export --autopilot`

### Racer: wgf.json's `title` doesn't reach the page

- **Where:** the game's `web/index.html`, whose `<title>` `wgf new` wrote once from the name
- **Missing:** the page's title from wgf.json
- **Workaround:** both set by hand
- **Cost:** none measured
- **Found by:** the racer's session (its #12)
- **Triage:** fixed in step 4: a web build's page takes its `<title>` from wgf.json's title (the game's `web/index.html` left as it is), so a page's title follows wgf.json

### Racer: no defines from wgf.json

- **Where:** the game's telemetry build, hung on `wgf_record`, the record build's own define
- **Missing:** a way to give a game's build a `-D` of its own (a bot, telemetry, a cheat build)
- **Workaround:** the record build's define
- **Cost:** none measured
- **Found by:** the racer's session (its #12)
- **Triage:** fixed in step 4: wgf.json's `defines` (a list of names, or name=value) are given to every build of the game as `-D`, hot builds included

### Racer: one random generator

- **Where:** the game's tree placement (`Track.hx:182`)
- **Missing:** a second generator: placing with `wgf_random` and restoring its seed would replay its sequence rather than go on with it
- **Workaround:** a generator of the game's own, so an autopilot's seed stays the game's
- **Cost:** none measured
- **Found by:** the racer's session (its #12)
- **Triage:** task: milestone 2.5, "Random generators of a game's own" (a generator as a handle, seeded, beside `wgf_random`, so a world's layout can draw its own numbers and the autopilot's seed stays the game's); the game's own generator is fine until then

### Racer: the D-pad can't be the two sides of an axis action

- **Where:** the game's `steer` action
- **Missing:** a pad-button pair bound as -1 and +1, as `bindKeys` pairs two keys
- **Workaround:** none: D-pad steering skipped
- **Cost:** a control the game doesn't have
- **Found by:** the racer's session (its #12)
- **Triage:** fixed in step 4: `wgf_action_bind_pad_buttons(action, negative, positive)`, a pair of pad buttons as -1 and 1 across the pads, as `bind_keys` pairs two keys

### Racer: an autopilot's input timing, written off by a frame

- **Where:** the game's first pad autopilot
- **Missing:** an example of what "inputs at a frame are delivered before its ticks; expectations are checked after it" means for a line's frame (BUILDING.md says it exactly)
- **Workaround:** found by running it
- **Cost:** a run
- **Found by:** the racer's session (its #12)
- **Triage:** fixed in step 4: BUILDING.md shows what it means for a line's frame (`at 10 key down space` is seen by frame 10's ticks, so `at 10 expect` holds and `at 9` doesn't)

### Racer: what worked (seven notes)

- **Where:** the racer's session's #13
- **Missing:** nothing. A lap recorded on the debug desktop build replayed frame-exact headless, in a browser, and against both release exports, across hxcpp's and JS's float math; the recorder took synthetic and real input alike, its probe comments making expectations quick to write; the car and gates are prefabs of generated meshes, placed by `spawnPrefab`; collider triggers worked on a 3D layer with a layer and mask; actions read well (`getBindingText` made the prompt); EXPAND with `Presentation.getVisible` anchored the HUD in two lines; and it all compiled and ran first build, its web export 258 KB gzipped (77 calls in its trimmed host), both exports smoke-tested in 23 s
- **Workaround:** none
- **Cost:** none
- **Found by:** the racer's session
- **Triage:** fine: kept as they are, and kept so (a change that loses one of them is a regression)

Racer (milestone 2), from step 5: the game-developer session's part 2, the car on physics3d (`games/racer/notes/FRICTION.md`, "Part 2", its entries P1 to P14; the game at d4c0284), 2026-10-07.

### Racer: the car rolled onto its roof, with no center of mass to lower

- **Where:** the car prefab (`racer.scene:10-14`, its wheels at `:36-63`)
- **Missing:** a center of mass apart from the body's shape's middle, or anti-roll bars: a 1.8 by 0.6 m box's middle sits 0.6 m up on a 1.9 m track, rolling over near 1.6 g, below the grip asked for
- **Workaround:** geometry: a flat 0.4 m body box, the wheels attached just below its middle on a 2.0 m track, grip 1.5; the model drawn taller than the physics box
- **Cost:** 30 minutes, three tries
- **Found by:** the racer's session (its P3)
- **Triage:** fixed in step 5: `wgf_body3d_set_mass_offset` (`mass_offset=` in a scene file) moves the center of mass off the shape's, and `wgf_vehicle_set_anti_roll` (`anti_roll=`) gives each axle an anti-roll bar, taken at once

### Racer: wheel slip read 1/60 rolling and 1 driving

- **Where:** the game's traction control, dropped
- **Missing:** a slip a game can steer by: the reading was Jolt's slip ratio over 0.2 and slip angle over 20 degrees, clamped at 1, so a rolling wheel's small slip angle read 1/60 and any spin past 0.2 read exactly 1, flipping from tick to tick
- **Workaround:** no traction control; torque and speed-narrowed steering keep the car pointed
- **Cost:** 25 minutes
- **Found by:** the racer's session (its P4)
- **Triage:** fixed in step 5: the slip is measured as Jolt's tire model measures it but against at least 1 m/s of ground speed (from rest Jolt's ratio divides by nearly nothing), and given as a share of the tires' grip peak, unclamped to 10: below 1 gripping, 1 at the limit, above it sliding; `wgf_vehicle.h` says so

### Racer: a vehicle on keys needs driver aids

- **Where:** the game's `Drive.hx:16, 57-61`: steering lock that narrows with speed
- **Missing:** a steering that takes a speed curve
- **Workaround:** the lock narrows as 1/speed² above 19 m/s, in the game
- **Cost:** 20 minutes
- **Found by:** the racer's session (its P5)
- **Triage:** fine: HISTORY.md, "Milestone 2, step 5, the racer's friction": an arcade feel is the game's to tune, its few lines on the vehicle's input, as the brief expected

### Racer: grass is ice, not drag, and settings remake a body at rest

- **Where:** the game's grass (`Drive.hx:51-56`); `wgf_body3d.h`'s "made again ... at rest"
- **Missing:** a drag on a surface: friction takes grip but not speed, and a body's settings changed during a race remade it at rest, ruling out damping as drag, or any live tuning
- **Workaround:** grass friction 0.7, and a game-side drag on the vehicle's input while on grass
- **Cost:** 15 minutes; live tuning designed around, never tried
- **Found by:** the racer's session (its P6 and P13)
- **Triage:** fixed in step 5: a body's friction, bounce, and damping take effect at once, its motion kept, so a car's damping can be its drag on grass; its other settings still remake it at the next tick, and a vehicle's anti-roll is taken at once

### Racer: a sensor centered on its actor

- **Where:** the checkpoints (`Main.hx:99`), spawned at y = 2 to sit on the road, their posts offset by -2
- **Missing:** a shape off its actor's origin
- **Workaround:** the actor raised, its parts lowered
- **Cost:** 5 minutes
- **Found by:** the racer's session (its P8)
- **Triage:** fixed in step 5: `wgf_body3d_set_offset` (`offset=`) centers the shape off its actor

### Racer: `wgf screenshot --autopilot` stopped at the first failed expectation

- **Where:** `tools/wgf/game.py`'s page runner
- **Missing:** a run that goes on past a failed `expect`: the runner ended at any line starting "wgf_autopilot: FAIL", a failed expectation's as well as the result's, and said the page never reached the frame
- **Workaround:** the `expect` lines stripped
- **Cost:** 15 minutes
- **Found by:** the racer's session (its P9)
- **Triage:** fixed in step 5: the runner ends at the run's result line alone ("PASS (" or "FAIL ("), and check_cli screenshots past a failed expectation

### Racer: the vehicle's scene file keys, their units, and what physics costs, undocumented

- **Where:** BUILDING.md's scene file lines (one sentence for `body` and `vehicle`); the template's 400 KB web budget against an export of 485.6 KB with Jolt; a mesh body's models' scale
- **Missing:** the keys in the table with their units (stiffness in Hz, suspension as travel in m), what physics adds to a page, and that a convex or mesh body reads each model's transform, scale included
- **Workaround:** the C example read for the keys; the budget raised to 550 KB
- **Cost:** minutes
- **Found by:** the racer's session (its P2, P7, P10, P12)
- **Triage:** fixed in step 5: BUILDING.md's components table has `body` and `vehicle` with their units and says how a mesh body reads its models; the template's README says what physics costs; `wgf_body3d.h` says a convex or mesh shape takes each model's scale

### Racer: the debug view's lines dashed on coplanar asphalt

- **Where:** the debug view (B) over the road
- **Missing:** lines drawn over the scene file rather than depth-tested against it
- **Workaround:** none needed
- **Cost:** none
- **Found by:** the racer's session (its P7)
- **Triage:** fine: HISTORY.md, "Milestone 2, step 5, the racer's friction": the 3D drawing's lines are depth-tested so a view of bodies shows what is in front; outlines on a surface fight with it, as any debug line does

### Racer: what worked on physics (five notes)

- **Where:** the racer's session's P1, P2, P7, P11, P12
- **Missing:** nothing. Five of part 1's frictions were fixed upstream (about 20 lines deleted); the sketch's physics lines mapped onto the real keys nearly one for one; a road of 500-odd scaled planes as one static mesh body just worked; a lap recorded on the debug desktop build replayed with every checkpoint on its frame on hxcpp, wasm in a browser, and both release exports, three laps too; the steering's sign matches the actions, and `reset` after `setTransform` put the car on the grid at rest
- **Workaround:** none
- **Cost:** none
- **Found by:** the racer's session
- **Triage:** fine: kept as they are, and kept so (a change that loses one of them is a regression)

### Racer: tuning a car, and teaching the driver tool to drive one

- **Where:** the game's tuning and its `tools/drive.py` (a rate controller, grip-limited corners, a trace)
- **Missing:** nothing in libwgf
- **Workaround:** none
- **Cost:** about 70 minutes
- **Found by:** the racer's session (its P14)
- **Triage:** fine: the game's, as expected; recording with no one there stays in ROADMAP's "Later" on its condition

Racer (milestone 2), from step 6: the game-developer session's part 3, the track as a glTF file (`games/racer/notes/FRICTION.md`, "Part 3", its entries G1 to G8; the game at db88e32), 2026-10-09.

### Racer: a scene file can't put a body on a node of a glTF file

- **Where:** the game's `Track.hx:64-76`, which polls the file's status and `find("road")` each tick of its load, then gives each surface node a body
- **Missing:** a scene file line that addresses a file's node: `actor track/road` under a `model path=` block made a new actor, and one body on the root took the whole file at one friction (grass, asphalt, and walls alike)
- **Workaround:** the bodies in code, after the load; Main waits on it before spawning the car
- **Cost:** 15 lines
- **Found by:** the racer's session (its G2)
- **Triage:** fixed in step 6: a block under a file's model naming one of the file's nodes is that node (Godot's editable children), its lines applied and the blocks under it made once the file has loaded, the scene file held until then; a block naming no node is a new actor there (a checkpoint under a gate); BUILDING.md's "Scene files" shows a track's surfaces each with its own body

### Racer: `wgf dump` wrote a file's bodied nodes as top actors, and left out what was under them

- **Where:** `wgf dump` of the racer at frame 30
- **Missing:** a dump that loads again as the same world: the file's root, having no component, wasn't written; the four nodes given bodies were written as top `model` actors with no mesh; the checkpoints under the gates weren't written at all
- **Workaround:** none needed (dump is a debugging tool)
- **Cost:** 10 minutes
- **Found by:** the racer's session (its G4)
- **Triage:** fixed in step 6: a simulated actor at or under a file's node is written with the file's root, as its `model path=` block, and a node only where it or something under it has more than its file gives (its transform, components, behaviors, and the actors under it), with no kind line; loaded again it is the same tree (`wgf_ecs_scene_file_test`)

### Racer: a glTF file carries no game data

- **Where:** the track's centerline (the grid, the grass test, the HUD's next checkpoint, the driver tool), which isn't geometry
- **Missing:** a node's glTF `extras`, or an accessor read back, so a track carries its own racing line; and the docs saying a file can't
- **Workaround:** `gen_track.py` writes `src/TrackData.hx` beside the file from the same centerline, `--check` covering both
- **Cost:** 10 minutes, and 11 KB of racer.js
- **Found by:** the racer's session (its G3)
- **Triage:** the docs gap fixed in step 6 (`wgf_mesh.h`: `extras` aren't read, a game's data beside its geometry is a file of its own); reading `extras` deferred to ROADMAP's "Later" on its condition, since one tool writing both files is the game's way and costs it nothing at run time

### Racer: a section type can't start at 0

- **Where:** `Track.hx:24`, `public static var root:Model = 0;`, a compile error
- **Missing:** `from Int` on the Haxe section types (`Model`, `Camera3d`, `Body` ...), which are `from Actor` only, where `Actor` and `Mesh` take 0
- **Workaround:** `root:Actor = 0`, used as a Model
- **Cost:** 2 minutes
- **Found by:** the racer's session (its G6)
- **Triage:** fixed in step 6: every section type is `from Int` too, reached by the feature test (`static var car:Model = 0`)

### Racer: the benchmark autopilot, documented only in a tool's help

- **Where:** `measure_frames.py --help` and benchmarks.md's row; neither the template's README nor BUILDING named `bench.autopilot`, and the session regenerated over the one it had
- **Missing:** the file's name and purpose where a game's developer reads
- **Workaround:** the driver tool now writes it from each lap it records
- **Cost:** 15 minutes
- **Found by:** the racer's session (its G7)
- **Triage:** fixed in step 6: the template's README, BUILDING's tool table, and `tools/wgf/game.py`'s account of wgf.json say what `autopilot/bench.autopilot` is and that frame times fly it before the playthrough

### Racer: what worked on glTF (three notes)

- **Where:** the racer's session's G1, G5, G8
- **Missing:** nothing. Loading a glTF and making collision from its nodes was a few lines and worked the first time (nodes found by path, a mesh body over a node's subtree, a sensor under a node); glTF linked for hxcpp and the trimmed web host with nothing done; the layer draws 280 trees and 15 file nodes where it drew 763 models; a hand-written .glb loaded as glTF says (winding, 32-bit indices, flat normals, linear colors). The faster car on a seamless road (G5) was the better geometry's, and the driver tool's to absorb; the track's file outside the web budget (G8) is fair, the budget counting the program
- **Workaround:** none
- **Cost:** none
- **Found by:** the racer's session
- **Triage:** fine: kept as they are, and kept so

Racer (milestone 2), from step 8: the game-developer session's part 4, a sun that casts (`games/racer/notes/FRICTION.md`, "Part 4", its entries S1 to S8; the game at 178a4ea), 2026-10-09.

### Racer: the shadow pass cost a fixed 12.5 ms a frame

- **Where:** the racer's bench run with its sun casting: a mean of 14.3 ms and a 95th percentile of 20.8 against 1.6 and 1.9 without, unmoved by casters, receivers, map size, or the CPU's throttle (libwgf's shadowbench showed the same step)
- **Missing:** a shadow pass that doesn't stall: the frame was waiting, not working
- **Workaround:** none: shadows kept, the budget missed
- **Cost:** 40 minutes of measuring
- **Found by:** the racer's session (its S4, a blocker)
- **Triage:** fixed in step 8: sokol asked WebGL whether each offscreen pass's framebuffer was complete (`glCheckFramebufferStatus`), a round trip to Chrome's GPU process that waits for every command before it, once a casting light a frame; a release web build no longer asks (`deps/sokol/sokol_gfx.h`; marked `[libwgf]` at first, the Whirling Gizmo fork's since 8194062e). The racer's bench run: a mean of 1.67 ms and a 95th percentile of 2.08, as without shadows

### Racer: `wgf dump` dropped a file node's shadow flags

- **Where:** `wgf dump` of the racer: `track/road` and `track/ground` written without their `model cast_shadows=false`, and `track/road/curbs` and `track/road/line`, changed by the flag alone, left out
- **Missing:** a dump that loads again as the same world
- **Workaround:** none needed (dump is a debugging tool)
- **Cost:** 5 minutes
- **Found by:** the racer's session (its S7)
- **Triage:** fixed in step 8: a file's node whose shadows aren't the default is written, with a `model cast_shadows= receive_shadows=` line, the file's kind's own

### Racer: the frame tool measured only libwgf's games, and the budget was no number

- **Where:** `measure_frames.py` took `game:<name>` from libwgf's `games/` alone; "the frame budget" was named and not given
- **Missing:** measuring a game where it lives, and the budget stated where a game's developer reads
- **Workaround:** the game's own `tools/frames.py`, held to 16.7 ms at the 95th percentile, a guess
- **Cost:** 20 minutes, 80 lines
- **Found by:** the racer's session (its S5)
- **Triage:** fixed in step 8: `measure_frames.py <a game's folder>`; the budget (a median of 6 ms and a 95th percentile of 10 ms of main-thread work on the reference machine, no frame over 33 ms once play has started, milestone 2's plan's) in BUILDING, the tool's help, and the template's README

### Racer: a file's node in between needs an empty block, and a scene file has no light

- **Where:** `actor track/gates/gate_0/checkpoint` refused until `actor track/gates/gate_0` had a block of its own, though the file makes it (eight empty blocks); and the sun, with its shadows, written in code, as a scene file has no `light` kind
- **Missing:** a file's nodes counting as blocks above a block; a `light` kind with its shadow keys
- **Workaround:** the blocks written; the sun in `Main.hx`
- **Cost:** 5 minutes, 16 lines
- **Found by:** the racer's session (its S2, S3)
- **Triage:** fixed 2026-12-08: a `light` kind (HISTORY.md, "A scene from its file"), and a file's nodes in between without blocks (HISTORY.md, "A glTF file's nodes in between without blocks")

### Racer: what worked on shadows (three notes)

- **Where:** the racer's session's S1, S6, S8
- **Missing:** nothing. The track's bodies, shadow flags, and checkpoints moved into the scene file as file-node blocks, physics bit-identical, so no recording changed; the default bias and a 35 m distance gave crisp shadows with no acne. The barriers stand 15 m out behind the run-off, so their shadows fall on the grass rather than the asphalt: the track's layout, the game's to move if it wants (S6)
- **Workaround:** none
- **Cost:** none
- **Found by:** the racer's session
- **Triage:** fine: kept as they are, and kept so; BUILDING says a node's block takes its kind's keys (`model cast_shadows=`)

Racer (milestone 2), from step 9: the game-developer session's part 5, a sky and reflections (`games/racer/notes/FRICTION.md`, "Part 5", its entries E1 to E8; the game at 83a5056), 2026-10-10.

### Racer: on the web the sky's preparation was one 1.48 s frame

- **Where:** the racer's bench run with its sky: the worst frame from 106.7 ms to 1,477 ms (4 times throttled), the mean from 1.68 to 4.19; `wgf_environment.h` said "tens of milliseconds"
- **Missing:** a preparation that doesn't stop a frame: on the web, with no workers, the loader's prepare ran whole on the main thread, and it was 360 ms natively, not tens
- **Workaround:** none needed: the grid waits for the sky, so it fell in the loading period
- **Cost:** none
- **Found by:** the racer's session (its E4; flagged by Rob as a framework issue)
- **Triage:** fixed: a loader may prepare in steps (`prepare_step`), which a worker runs to the end and the main thread, with no workers, runs a few an update within the load budget; an environment's preparation is steps of about a millisecond (its own `.hdr` decoder, a band of rows a step, in place of stb_image's; the irradiance, the source cube, the prefilter, each a band a step), and its prefilter works a mip's samples out once, so it is 180 ms natively where it was 360. The racer's bench run: no frame from it over the budget (its worst, 120 ms, the start-up one the baseline has), the 95th percentile 7.1 ms over the extra loading frames. The header says what it costs

### Racer: a failed run's reason wasn't on its FAIL line

- **Where:** `wgf autopilot --web` of the race: one of three runs printed `FAIL`, and the session kept only that line
- **Missing:** the reason with the verdict (part 1's #11 asked for it)
- **Workaround:** none: the run passed twice after
- **Cost:** unknown
- **Found by:** the racer's session (its E7)
- **Triage:** fixed: the last line is `FAIL: <the first reason>` (and how many more are above it); `tools/check_cli.py` holds it. The race's one unexplained failure stays unexplained

### Racer: `wgf screenshot` had no `--timeout`

- **Where:** `wgf screenshot --frame 1150` with the sky, at about 8 frames a second in the headless browser: "the page never reached frame 1150", where `wgf autopilot --web` flew past it
- **Missing:** the time autopilot gives (two minutes and the frames at 3 a second), and a message saying time ran out
- **Workaround:** earlier frames
- **Cost:** 10 minutes
- **Found by:** the racer's session (its E8)
- **Triage:** fixed: `--timeout`, by default autopilot's for the frame asked, and "frame N wasn't reached within S s ... give it longer with --timeout" when it runs out; `tools/check_cli.py` holds it

### Racer: a recording's inputs made while loads were in flight, all at frame 0

- **Where:** the racer's lap recording once the sky was its last load: the start press filed at frame 0, before the replay's grid
- **Missing:** inputs kept in order with what the game showed while its start's loads were in flight
- **Workaround:** the grid waits for the sky; the driver tool anchors its frames on the start press
- **Cost:** 45 minutes, three recordings
- **Found by:** the racer's session (its E3)
- **Triage:** milestone 2.5's (ROADMAP.md, "From the racer's friction"): the rule (a recording counts from its loads' end) is sound, and the game's wait is the right shape meanwhile

### Racer: a model's material numbers only in code

- **Where:** the car's glossy paint and glass: a scene file can tint a model but not set its material's roughness or metal
- **Missing:** `model roughness= metallic=` in scene files
- **Workaround:** a material a part in `Car.hx`, 20 lines
- **Cost:** 10 minutes
- **Found by:** the racer's session (its E5)
- **Triage:** fixed 2026-12-08: `model roughness= metallic=` (HISTORY.md, "A model's roughness and metallic in its scene file line")

### Racer: the environments libwgf carried, and where an environment's sun is

- **Where:** the brief's "CC0 HDRs": libwgf had one generated sky then (step 9 couldn't carry libwgt's photographs); a game aiming its sun along the sky's read gen_sky.py's source
- **Missing:** the photographs, and a way to know a panorama's brightest direction
- **Workaround:** the generated sky, its sun read from the tool
- **Cost:** 15 minutes
- **Found by:** the racer's session (its E2)
- **Triage:** the photographs are carried since (554842e: libwgt's two Poly Haven HDRs, CC0, credited; the generated sky removed, the racer keeps its copy, MIT, credited in its CREDITS.md); the brightest direction is milestone 2.5's (ROADMAP.md, "From the racer's friction")

### Racer: the game's size budget moved with libwgf's steps

- **Where:** the racer's web export at 550.3 KB, 0.3 over its 550 (the environment part about 16 KB)
- **Missing:** nothing of libwgf's: a budget is the game's
- **Workaround:** the game raised its budget to 600 KB (`wgf.json`)
- **Cost:** none
- **Found by:** the racer's session (its E6)
- **Triage:** fine: the game's own guard, moved by the game and reported as such; libwgf's size table holds the export (`game:racer`) to its own baseline

### Racer: what worked on the environment (two notes)

- **Where:** the racer's session's E1
- **Missing:** nothing. The sketch's three calls matched the binding name for name and worked first time; part 4's shadow stall was gone (its bench run's 95th percentile 20.8 to 2.07 ms)
- **Workaround:** none
- **Cost:** none
- **Found by:** the racer's session
- **Triage:** fine: kept as they are


Racer (milestone 2), from step 10: the game-developer session's part 6, the track streamed as Racing Kit pieces (`games/racer/notes/FRICTION.md`, "Part 6", its entries P1 to P8; the game at aff98b5), 2026-10-10.

### Racer: the root manifest lost to the browser store's first clearing

- **Where:** the stream check's second visit downloaded `assets/manifest.json` again, and the offline one found no manifest; the game set its manifest and ensured its start's files in its init, as `wgf_asset.h` says to
- **Missing:** asset tasks held until the browser's store has opened: on a new build's first visit it clears an older build's files as it opens, and the root manifest, fetched before then, went with them (libwgt's, carried)
- **Workaround:** one `Fs.exists` first, the manifest and the loads once it answers (`Main.load`)
- **Cost:** 30 minutes, three check runs
- **Found by:** the racer's session (its P1)
- **Triage:** fixed (8e652e1): a task on the web waits for the store, as a file request does; the asset cache check's page ensures a file before the store opens, and fails without the fix as the racer did

### Racer: an ensured start, and a recording counting from frame 0

- **Where:** the lap re-recorded with the start's files loading through an asset group: the replay's grid 13 frames later than the recording's, the lap diverging at the first S-bend
- **Missing:** a recording that waits for asset tasks as it waits for core's loads (`core.loading` counts no ensure)
- **Workaround:** the driver tool counts every input from the grid's first frame
- **Cost:** 40 minutes, two recordings
- **Found by:** the racer's session (its P2; part 5's E3 from the other side)
- **Triage:** milestone 2.5's, with E3 (ROADMAP.md, "From the racer's friction")

### Racer: the kit's pieces, imported (a good surprise)

- **Where:** Kenney's Racing Kit, nine pieces, through the game's own `gen_kit.py` (the kit's offsets, unused extension, and sRGB colors as linear factors fixed in its JSON)
- **Missing:** nothing of libwgf's: each piece loaded as glTF says, lit, and shared its mesh among the models of its path
- **Workaround:** none
- **Cost:** an hour, the kit's
- **Found by:** the racer's session (its P3)
- **Triage:** fine: kept as it is

### Racer: a stale manifest fails its file, and the export wrote none

- **Where:** an edit to a scene file, then the browser refused it ("isn't what the manifest lists"); gen_manifest.py says to run it on what is deployed, which `wgf export` didn't
- **Missing:** the export writing the manifests over what it exports
- **Workaround:** the game's generator writes the manifests into `assets/` last, its `--check` failing a stale one; `.gitattributes` keeps line endings out of their hashes
- **Cost:** 20 minutes
- **Found by:** the racer's session (its P4)
- **Triage:** fixed: the web export writes its assets' manifests (`tools/gen_manifest.py`'s, over what it exports), so a game keeps none in `assets/`, and under `wgf serve` has none (its files cached as the cache mode says); BUILDING, the template's README, and `wgf_asset.h` say so

### Racer: a body's model that isn't drawn took code

- **Where:** the collision file's road and walls, which collide unseen: a scene file's `model` line had no `visible=`, so the game hid each node in code once the file had made it
- **Missing:** the actor's visible flag in scene files
- **Workaround:** `Track.hideCollision`, each tick until the nodes exist, 15 lines
- **Cost:** 15 minutes
- **Found by:** the racer's session (its P5)
- **Triage:** fixed: every kind's line takes `visible=true|false` (the actor's own flag, `wgf_actor.h`), a glTF node's block too (`actor track/road` with `model visible=false`), and a dump writes it where it's off

### Racer: taller collision than the drawn barriers, and no tunnelling (a good surprise)

- **Where:** Rob's playtest bug (the car rolled over a barrier): walls colliding 2.6 m tall where drawn 0.9, hit at 30 to 32 m/s by `wall.autopilot`
- **Missing:** nothing: the walls held, nothing passed through, and recovery is the game's (a key, and on its own when upside down, off the track, or stuck)
- **Workaround:** none
- **Cost:** none
- **Found by:** the racer's session (its P6)
- **Triage:** fine: no continuous collision is needed yet; a square hit at speed wasn't tested

### Racer: a loading screen's load budget, measured as slow frames

- **Where:** the loading screen gave loads 16 ms, as `wgf_resource.h` advised; the bench run's 95th percentile went to 18.89 ms, since `measure_frames.py` counts the loading's frames too
- **Missing:** the docs saying which frames the budget's median and percentile count
- **Workaround:** the default budget (6.33 ms)
- **Cost:** 10 minutes
- **Found by:** the racer's session (its P7)
- **Triage:** docs: `wgf_resource.h` and BUILDING's `measure_frames.py` row say a measurement of the whole run counts the loading's frames, and a raised budget raises them. Measuring play alone belongs with step 14's benchmark autopilot (a lap at racing speed)

### Racer: smaller things on streaming

- **Where:** the racer's session's P8
- **Missing:** an ensured scene file brings none of the files it names, where `wgf_asset.h` said no format names others and ARCHITECTURE that glTF's do; `wgf export --autopilot lap.autopilot` ended in a traceback, where `autopilot/lap.autopilot` worked
- **Workaround:** the game lists each section's pieces beside its scene file; the autopilot's folder named
- **Cost:** a few minutes each
- **Found by:** the racer's session (its P8)
- **Triage:** `wgf_asset.h` says now which formats list their files (glTF's, in a program with glTF; a scene file's not yet), and a scene file's lister is milestone 2.5's (ROADMAP.md, "From the racer's friction"); the `wgf` tool finds an autopilot by its name in the game's autopilot folder, and names a missing one, before anything is built. The frame budget documented, `wgf screenshot --timeout`, and the environment prepared in steps (its worst loading frame 103 ms, from 1.48 s) were the session's good surprises

Racer (milestone 2), from step 11: the game-developer session's part 7, props, signs, the gantry, and tire smoke (`games/racer/notes/FRICTION.md`, "Part 7", its entries R1 to R11; the game at b1704d9), 2026-10-11.

### Racer: an emitter's first particles cost a frame of about 25 ms

- **Where:** the stream check's worst frame from the race's start went from about 4.4 ms to 32.5, a hair under its 33 ms line: the launch is the first frame anything spawns
- **Missing:** the particle shader and pipelines made before they are first drawn; they were made with the first record of live particles, mid-race
- **Workaround:** a transparent puff from each emitter on the grid, behind the loading screen, cleared two frames on
- **Cost:** an hour and three stream checks (halving the sections came first)
- **Found by:** the racer's session (its R4)
- **Triage:** fixed: the shader and pipelines are made with the first emitter (where a game makes its emitters, behind its loading screen), not at its first particles. Chrome may still finish some of it at the first draw (ANGLE makes its pipelines lazily); part 8 measures the launch without the workaround, and what is left belongs with milestone 2.5's shaders warmed before the first frame

### Racer: the smoke's curves were code, a scene file line holding two keys of each

- **Where:** a puff that fades in, grows fast then slowly, and greys as it thins: three or four keys of size and color
- **Missing:** a scene file line said only `size=start,end` and `color=#..,#..`
- **Workaround:** `Car.curves`, 15 lines clearing the keys and adding them in Haxe
- **Cost:** a few minutes
- **Found by:** the racer's session (its R3)
- **Triage:** fixed: `size_keys=t:s,...` and `color_keys=t:#..,...` on an emitter's line (up to 8 each, t 0..1 of a life, refused outside it), in place of `size=` and `color=`'s two; a dump writes them after those where a curve has more than its two ends; a color after a key's colon is a value, not a comment

### Racer: a draw count only from a hooked page

- **Where:** whether the props were drawn as runs: libwgf gave no count, so the session wrapped WebGL2's draw calls in a copy of the exported page
- **Missing:** a frame's draw count a program reads (a probe)
- **Workaround:** the hooked page (62 draws before the props, 126 with 376 of them, the order of a scene file's lines making no difference: instancing needed nothing)
- **Cost:** half an hour
- **Found by:** the racer's session (its R1, otherwise a good surprise)
- **Triage:** milestone 2.5 (ROADMAP.md, "From the racer's friction"): a frame's draws and instances, read by a program and published as a probe (libwgt's `get_last_frame_stats`, carried)

### Racer: puffs cut flat by the road, a slip that pegs, a number lost against its disc

- **Where:** a camera-facing puff growing into the road is cut on a straight line by the depth test (its R5); a rear wheel's slip pegs at 10 in most corners, so a smoke rate needed a threshold probed from a lap (its R6); a turn's number, text facing the camera at its disc sprite's place, loses the depth test to it from about 60 m (its R7)
- **Missing:** soft particles; a wheel's sliding speed beside its slip ratio; a depth offset for text over the sprite it labels
- **Workaround:** the emitters 20 cm up with a rising pull; smoke from a slip of 2; the numbers 0.3 m toward the track
- **Cost:** under an hour together
- **Found by:** the racer's session (its R5, R6, R7)
- **Triage:** milestone 2.5 (ROADMAP.md, "From the racer's friction"), each a game's reach rather than a block: soft particles (the depth buffer read by a particle's shader, after step 12's targets), a wheel's sliding speed (`wgf_vehicle_get_wheel_slide_speed`), and a text's depth offset toward the camera

### Racer: what worked in part 7 (good surprises)

- **Found by:** the racer's session (its R2, R8, R9, R10, R11)
- **Triage:** fine as built. The emitter's header told where to hang the smoke (velocity turns with the actor, particles stay where they were born, `skip_trail` on a teleport); signs and text in 3D did what BUILDING says on the first try; the emitter's limits never bit; part 6's frictions were fixed (`visible=`, the export's manifests, an autopilot by name). Of R10: a task waiting for the browser's store was in a commit and not in the header; `wgf_asset.h` says so now, so a game needs no wait of its own. The frame budget held: props and signs cost less than the run-to-run noise, the smoke about 0.1 ms of median (its table)

Racer (milestone 2), from step 12: the game-developer session's part 8, a rear-view mirror and a speed effect (`games/racer/notes/FRICTION.md`, "Part 8", its entries S1 to S8; the game at 0ee2d68), 2026-10-12.

### Racer: a release export crashed at a read every other run passed

- **Where:** the mirror's pixels read back (`TextureRead.getData`): the release web export quit at the read with `host._wgf_texture_read_get_size is not a function`; the development build and headless runs passed
- **Missing:** the export trims its host to the calls the program's JS names, and the JS binding's `get_data` asks the host for its length too
- **Workaround:** the game calls `getSize` itself, so the trimming keeps it
- **Cost:** four frame runs, about 25 minutes, found only by a run against the export
- **Found by:** the racer's session (its S5)
- **Triage:** fixed: a trimmed host also exports every host call its kept calls' binding makes, read from `wgf.js` (`jsbinding.host_calls`, in `webhost.build`, so a JS example's trimmed host too); `wgf_fs_task_get_data` had the same gap

### Racer: an effect redraws the HUD

- **Where:** the speed effect, strongest at the frame's edges, blurred and darkened the lap panel, the speed, and the mirror, which sit there
- **Missing:** effects applied before the HUD: an effect redraws the finished frame, the UI and 2D drawing too (`wgf_render.h` says so)
- **Workaround:** three rectangles the game's shader leaves alone, set each frame from the HUD's layout; the speed on a panel so its clear patch reads as one
- **Cost:** under an hour
- **Found by:** the racer's session (its S3)
- **Triage:** milestone 2.5 (ROADMAP.md, "From the racer's friction"): effects applied mid-frame, or an effect over the layers alone

### Racer: a read-back's stall put a race frame over 33 ms

- **Where:** the mirror's pixels read a second into the race: the stream check's worst frame 47.0 ms, with the CPU throttled 4 times
- **Missing:** a read that answers later without stalling: a read waits for the GPU at the next frame's update (`wgf_texture.h` says so)
- **Workaround:** the read in the countdown, where a hitch is unseen
- **Cost:** three stream checks
- **Found by:** the racer's session (its S8)
- **Triage:** milestone 2.5 (ROADMAP.md, "From the racer's friction"): a read answered a frame or two later, a fence polled; a read is for tests and a photo mode today, and the header says what it costs

### Racer: a mirrored texture, and a game's shaders packed by its own tool

- **Where:** the mirror shown left-right flipped (its S2); the speed effect's shader packed by the game's own `tools/pack_shaders.py`, which must find libwgf's `pack_shader.py` itself (its S1)
- **Missing:** a flip where a texture is drawn, and a header saying a negative scale mirrors a sprite (it does); `wgf build` and `wgf serve` packing a game's `shaders/*.glsl`
- **Workaround:** a sprite of the target scaled -1 on a 2D layer of its own; the game's tool takes `--libwgf`, `$LIBWGF`, or a checkout beside it, and `--check`s the packed file
- **Cost:** under an hour together
- **Found by:** the racer's session (its S1, S2)
- **Triage:** milestone 2.5 (ROADMAP.md, "From the racer's friction"): a negative source width to `wgf_draw_texture_region` or a sprite's flip, the sprite header's sentence, and the `wgf` tool packing shaders

### Racer: what an effect and a measurement couldn't see

- **Where:** a speed blur wants the previous frame or motion vectors, and a sharp car wants depth (its S4); `measure_frames.py` traces main-thread work, so a second view's GPU time isn't in the budget's numbers (its S7); `wgf dump` writes an emitter's `size=` and `color=` beside its keys (its S6)
- **Missing:** depth and the previous frame for an effect; a frame's GPU time; a dump without the ends where keys say them
- **Workaround:** a zoom blur toward the middle; none needed on this machine's GPU; none
- **Cost:** none
- **Found by:** the racer's session (its S4, S6, S7)
- **Triage:** milestone 2.5 (ROADMAP.md, "From the racer's friction"), each a game's reach rather than a block

### Racer: what worked in part 8 (good surprises)

- **Found by:** the racer's session (its S1, S6, S7)
- **Triage:** fine as built. A shader's errors cite the game's file and line, the export and the stream carry a packed shader as any asset, and an effect is skipped until its shader is READY; a custom material's parameters set before its shader loads are kept; part 7's two fixes held (no emitter warm-up, the stream check's worst frame 9.2 to 11.2 ms; the smoke's curves as scene file keys). The mirror's cost is how far its camera sees, not its pixels: 120 m adds about 0.5 ms of median, the default 1000 m put the 95th percentile past the budget

### examples: JS has no behavior class

- **Where:** every JS example with behaviors, screens, or trigger events (examples/js/behaviors/behaviors.js, scenes/scenes.js, physics/main.js, scene/main.js)
- **Missing:** The Haxe binding has `wgf.Behavior`: subclasses, registered by name, run by the runtime, with tick, frame, trigger, contact, and scene callbacks. The JS binding has nothing like it. Each JS program polls `World.takeEvents` itself, in its tick and its frame, and unsigns the handles (`>>> 0`).
- **Workaround:** Each example carries its own module (109 lines in behaviors, on top of Asteroids' 127). They already differ from each other and from Haxe's: no skip of frozen actors, no contact or screen events in some.
- **Cost:** The JS behaviors example is about 330 lines where Haxe's is 240, and four of eight topics read differently in the two languages. Reported by four agents independently.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "A Behavior class in the JS binding".

### examples: Window.setSize with a presentation fixes the canvas on the web

- **Where:** every example at first (they copied hello, which called Window.setSize)
- **Missing:** With `Window.setSize` called, the web canvas keeps that size. A `Presentation.set(FIT, ...)` then draws unscaled in the page's top-left, cut off on a smaller page. `wgf_window.h` says so, but `hello` and `wgf new`'s neighbours are what people copy.
- **Workaround:** The examples now set a design size through the presentation alone, with a comment saying why.
- **Cost:** Five of the eight examples shipped their first screenshots cropped, and seven of eight agents didn't notice.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "The page sizes the web canvas".

### examples: generated docs repeat a group's comment on every member

- **Where:** bindings/haxe/src/wgf/Model.hx and every other generated type
- **Missing:** One header comment often documents a group of calls ("Sets or gets ...", or a table for a whole family). The bindings copy it onto each member. `Model.hx` repeats a 60-line animation block on every animation call.
- **Workaround:** none: the reader scrolls
- **Cost:** Hard to look up one call in the Haxe or `.d.ts` file. The API site already shows "see <first call>, above" in these cases.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "A group's doc is written once in the bindings".

### examples: Haxe views don't convert to each other

- **Where:** anywhere an actor made in code needs two views: examples/haxe/behaviors/src/Ball.hx, physics/src/Main.hx
- **Missing:** `(shape : Motion)` fails when `shape` is a `Shape2d`, and a `Model` doesn't convert to `Body3d`: each view converts from and to `Actor` only, and Haxe won't chain two conversions.
- **Workaround:** Keep the handle typed `Actor` and cast to each view at each use.
- **Cost:** The first compile error anyone building actors in code will meet. Reported by two agents.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "A Haxe view converts to another view".

### examples: the UI's grid doesn't align columns

- **Where:** examples/haxe/ui/src/Main.hx, the settings form
- **Missing:** `Ui.beginGrid(id, 2)` wraps its children into rows of two, but columns don't line up across rows, and the grid's alignment doesn't reach the rows it makes. A label-and-widget form comes out ragged, with each label at the top of a taller widget. The header's "laid out in rows of `columns`" reads like a real grid.
- **Workaround:** The example builds each row itself: a row box, with the label in a fixed-width column box.
- **Cost:** A settings form is the first UI most games build.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "A grid's columns line up".

### examples: the text field doesn't take and return its value

- **Where:** examples/haxe/ui/src/Main.hx
- **Missing:** Every other value widget is `value = Ui.widget(id, value, ...)`. `Ui.textField(id, placeholder, max)` takes no value and returns whether Enter was pressed; its text is kept by the UI under its id (`Ui.getText`, `Ui.setText`).
- **Workaround:** The example reads the text back with `Ui.getText`, with a comment.
- **Cost:** One widget that breaks the pattern the rest teach.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "Text buffers" (the field takes a text buffer, its value, as the others take theirs).

### examples: a choice's chosen option is hard to see

- **Where:** the default UI style
- **Missing:** In the default style, the chosen option of a choice or tab row is drawn only slightly darker than the others.
- **Workaround:** none
- **Cost:** In the UI example's screenshot the chosen "Normal" can't be told from "Easy" and "Hard".
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "Three more fixes from the examples".

### examples: a modal has no built-in cancel

- **Where:** examples/haxe/ui/src/Main.hx
- **Missing:** A dropdown closes on Escape or the pad's east button. A modal doesn't: the game handles Escape itself.
- **Workaround:** The example checks Escape while the modal is open.
- **Cost:** A few lines in every game with a modal, and an inconsistency between two popups.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "Three more fixes from the examples".

### examples: a rectangle shape is anchored top-left, its collider centered

- **Where:** examples/haxe/scene/assets/level.scene
- **Missing:** A `shape2d rectangle` draws from its top-left by default, while a rectangle collider and an arcade body are centered on the actor. In a scene file every rectangle needs `pivot=0.5,0.5` to line up with its collider.
- **Workaround:** `pivot=0.5,0.5` on every rectangle in the scene.
- **Cost:** Easy to miss, and a shape that visibly doesn't match its collider.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "A rectangle shape is centered"

### examples: findWithBehavior needs an array already sized (JS)

- **Where:** examples/js/scene-file/main.js
- **Missing:** `Actor.findWithBehavior(name, out)` fills as many as `out` is long, so `[]` gets nothing, silently. The same holds for `Physics3d.castRay`'s `actors`. The typed layer's docs only say "as many as fit in `count`".
- **Workaround:** `new Array(Actor.countWithBehavior(name)).fill(0)`.
- **Cost:** A silent empty result. Reported by two agents.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "Two small fixes from the examples" (the binding's doc now says so on each such call).

### examples: Bus.create is a method of its parent (Haxe)

- **Where:** bindings/haxe/src/wgf/Bus.hx
- **Missing:** `wgf_bus_create(parent)` takes a bus first, so the binding makes it an instance method: `parent.create()`, which reads as making another of the same bus. JS has `Bus.create(parent)`.
- **Workaround:** none taken: the example uses the built-in buses
- **Cost:** A misleading name on the call that makes a bus.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "Two small fixes from the examples".

### examples: nothing says whether the browser has turned sound on

- **Where:** examples/haxe/audio/src/Main.hx
- **Missing:** Before the page's first input a voice reads PLAYING and is silent, its position still. There is no call that says whether sound is unlocked yet.
- **Workaround:** The example says so in its help text, always.
- **Cost:** A game can't show "click to enable sound" only when it is true.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "The rest of the examples' list" (`wgf_audio_is_blocked`)

### examples: a number tween doesn't freeze with its screen

- **Where:** examples/haxe/screens/src/Play.hx
- **Missing:** A tween on an actor freezes when its actor is frozen. A number tween has no actor, so it runs on under a pause. Neither `wgf_scene.h` nor `wgf_tween.h` says so.
- **Workaround:** The example pauses and resumes it by hand in the screen's exit and enter.
- **Cost:** A value that drifts while the game is paused, found only by reading wgf_ecs_tween.c.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: the headers say so now (HISTORY.md, "The rest of the examples' list")

### examples: destroying a finished tween warns

- **Where:** examples/haxe/screens
- **Missing:** `Tween.destroy` on a tween that has finished logs "handle ... is dead", though the header says it does nothing for a handle that isn't a tween.
- **Workaround:** Check `isAlive()` first.
- **Cost:** A warning in the log for the natural "stop the last one if it still runs".
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "Two small fixes from the examples".

### examples: no way to ask whether a body is at rest

- **Where:** examples/haxe/physics/src/Main.hx
- **Missing:** `Body3d` has no is-asleep or is-active call, so "the pile has settled" means polling every body's velocity. The default damping also kept a rolling sphere from ever reading still.
- **Workaround:** Poll `getVelocity` on each body against a threshold, with the spheres' damping raised.
- **Cost:** A loop over every body each frame for a common question.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "The rest of the examples' list" (`wgf_body3d_is_sleeping`)

### examples: three ways to tell a model has loaded

- **Where:** examples/c/gfx-model, gfx-skinning, examples/haxe/model
- **Missing:** The examples test the mesh's resource status, the model's child count, and its animation count. The headers don't say which a game should use.
- **Workaround:** The new example uses the resource status.
- **Cost:** Three idioms for one question.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "The rest of the examples' list"

### examples: bounds have no bounce

- **Where:** examples/haxe/behaviors
- **Missing:** `WGF_COMPONENT_BOUNDS` wraps, clamps, or destroys. A ball that bounces off the screen's edge needs clamp and a behavior that reflects the velocity.
- **Workaround:** The example wraps instead.
- **Cost:** A common arcade behavior left to each game.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "The rest of the examples' list" (`WGF_BOUNDS_MODE_BOUNCE`)

### examples: no call brings an actor to the front

- **Where:** examples/haxe/sprites/src/Player.hx
- **Missing:** Drawing order is the child index. To the front is `setIndex(actor, <a large number>)`, relying on the clamp.
- **Workaround:** `setIndex(1000)`.
- **Cost:** Reads as a trick.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** fine: HISTORY.md, "Three more fixes from the examples".

### examples: small things

- **Where:** several examples
- **Missing:** (a) `SceneFile.getActorCount` (the file's top actors) and `Actor.getCount` (simulated actors) are easy to confuse, and a text-only actor is in neither. (b) `voice.getSound()` returns the voice's own reference, easy to release by mistake. (c) Stick y running down is documented in `wgf_gamepad.h` only, not where actions are bound. (d) `Ui.number` works in floats, so a whole-number setting needs `Std.int` in Haxe. (e) Reaching a behavior's object in Haxe is `cast Behavior.of(actor, "Name")`, with no typed lookup. (f) Pressing play on a paused animation resumes it silently. (g) A behavior on a frozen actor gets no `onFrame`, said only in a comment on `tickAll`. (h) Loading a 1.6 MB glTF file took about 470 frames headless, 190 in a browser.
- **Workaround:** each worked around in its example
- **Cost:** Minor, each. Listed so none is lost.
- **Found by:** the agents that wrote the curated Haxe and JS examples (2026-11-22), each from the docs, the headers, and the bindings alone.
- **Triage:** (a), (b), (c), (g) said in the headers; (d) and (f) fine as they are (HISTORY.md, "The rest of the examples' list"); (e) fixed (HISTORY.md, "A behavior found by its class"); (h) the glTF file's slow load is open
