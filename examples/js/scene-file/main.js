// A level described as data: a scene file, loaded, spawned, and added to at run time.
//
// The level is assets/level.scene: a floor, two ledges, two clouds, and a dropper, each an actor
// with its components set in the file. The file also contains two prefabs, a cloud and a crate.
// Change the level by editing the file: this code only does these things.
//
// - It loads the scene file, a resource, and waits for it to be READY.
// - It spawns the scene file under a 2D layer.
// - It finds the dropper by name on the layer, and the dropper's label by its path.
// - It spawns the crate prefab under the dropper, on a key press and every second.
// - It registers Patrol, the behavior the file names on the dropper.
//
// The controls:
// - Space drops a crate.
// - Escape quits, where quitting means anything (not in a browser).
//
import createWgfHost from "./wgf-host.js";
import {
    Actor, App, Asset, Behavior, Color, ColorStock, Draw, Keyboard, KeyboardKey, Loop, Presentation,
    PresentationMode, Probe, Render, Resource, ResourceStatus, SceneFile, Layer2d, Window, attach,
    WindowFlag,
} from "./wgf-typed.js";

const host = await createWgfHost({
    canvas: document.getElementById("canvas"),
    // libwgf logs every level to stderr: only its errors are the console's
    printErr: (text) => (/^\[(ERROR|FATAL)/.test(text) ? console.error : console.log)(text),
    // an autopilot run (tools/check_js_binding.py's), when one was passed to the page
    ...(typeof globalThis.wgfAutopilot === "string" ? { wgfAutopilot: globalThis.wgfAutopilot } : {}),
});
attach(host);

const DROP_EVERY = 1.0; // seconds between the crates that drop on their own

let layer = null;
let sceneFile = null;
let loaded = false;
let crate = null; // found once the scene file is READY, and retained
let dropper = null;
let label = null;
let spawned = 0;
let clock = 0;
const at = { x: 0, y: 0, z: 0 };

// Patrol: its actor turns back at `left` and `right`, the parameters the scene file provides it.
// Its speed is its motion, set in the file too.
class Patrol extends Behavior {
    at = { x: 0, y: 0, z: 0 };
    velocity = { x: 0, y: 0, z: 0 };

    onCreate() {
        this.left = this.getParamNumber("left");
        this.right = this.getParamNumber("right");
    }

    onTick(dt) {
        const at = this.actor.getPosition(this.at), velocity = this.actor.motion.getVelocity(this.velocity);
        if ((at.x > this.right && velocity.x > 0) || (at.x < this.left && velocity.x < 0)) {
            this.actor.motion.setVelocity(-velocity.x, velocity.y, 0);
        }
    }
}

function init() {
    Asset.setHost("assets");
    Render.setClearColor(Color.make(150, 196, 230, 255));
    layer = Layer2d.create();
    Behavior.register("Patrol", Patrol);
    sceneFile = SceneFile.create("level.scene"); // PENDING now: it loads while the frames go on
    publish();
}

// The scene file is READY: its actors created, and what the application requires from it found once.
function start() {
    loaded = true;
    sceneFile.spawn(layer);
    dropper = layer.findActor("dropper"); // by name, anywhere on the layer
    label = dropper.find("label"); // by path, from the dropper
    crate = sceneFile.findPrefab("crate");
}

function frame() {
    if (!loaded && Resource.getStatus(sceneFile) === ResourceStatus.READY) start();
    if (App.canQuit() && Keyboard.isPressed(KeyboardKey.ESCAPE)) App.quit();
    if (loaded) {
        clock += Loop.getFrameDeltaTime();
        if (Keyboard.isPressed(KeyboardKey.SPACE) || clock >= DROP_EVERY) drop();
    }
    layer.draw();
    hud();
    publish();
}

function drop() {
    clock = 0;
    dropper.getPosition(at);
    crate.spawnAt(layer, at.x, at.y + 24, 0, 0);
    spawned++;
    label.setString(`dropped ${spawned}`);
}

function hud() {
    const ink = Color.make(30, 34, 44, 255);
    Draw.text(null, "level.scene: a level as data", 16, 12, 20, ink);
    if (Resource.getStatus(sceneFile) === ResourceStatus.FAILED) {
        Draw.text(null, "level.scene failed to load (see the log)", 16, 40, 16, Color.get(ColorStock.MAROON));
        return;
    }
    if (!loaded) {
        Draw.text(null, "loading...", 16, 40, 16, ink);
        return;
    }
    const prefabs = sceneFile.getPrefabCount();
    Draw.text(null, `the file: ${sceneFile.getActorCount()} actors, ${prefabs} prefabs`, 16, 40, 16, ink);
    Draw.text(null, `simulated actors now: ${Actor.getCount()}`, 16, 60, 16, ink);
    Draw.text(null, "space: drop a crate (one drops each second)", 16, 80, 16, ink);
}

// Probes, for smoke.autopilot.
function publish() {
    Probe.setValue("scene.loaded", loaded ? 1 : 0);
    Probe.setValue("scene.actors", Actor.getCount());
    Probe.setValue("scene.spawned", spawned);
}

Window.setTitle("libwgf scene file (JS)");
// The design size, fitted to any window or page. A desktop window opens at this size.
Presentation.set(PresentationMode.FIT, 800, 450);
Window.setFlags(WindowFlag.MSAA);
App.enableArcade2d(); // the level has an arcade2d line
App.run(init, null, frame, null);
