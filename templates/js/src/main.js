// @NAME@, a libwgf application in JavaScript: a ship that the ecs turns, its turn reversed by Space.
// `wgf serve` runs it in a browser and reloads it as you save; `wgf export` creates its web folder.
// It calls libwgf through the JS binding's typed layer (wgf-typed.js), which the build places
// beside it with libwgf's web host (wgf-host.js and .wasm).
import createWgfHost from "./wgf-host.js";
import { App, Asset, Color, ColorStock, Component, Draw, Keyboard, KeyboardKey, Log, LogLevel, Presentation,
    PresentationMode, Probe, Render, Shape2d, Layer2d, Window, attach } from "./wgf-typed.js";

const host = await createWgfHost({
    canvas: document.getElementById("canvas"),
    // libwgf logs every level to stderr: only its errors are the console's
    printErr: (text) => (/^\[(ERROR|FATAL)/.test(text) ? console.error : console.log)(text),
    // an autopilot run (wgf autopilot --web), when one was passed to the page
    ...(typeof globalThis.wgfAutopilot === "string" ? { wgfAutopilot: globalThis.wgfAutopilot } : {}),
});
attach(host);

let frames = 0;
let flips = 0;
let world = null;
let ship = null;
// What `wgf watch`'s js: keys read (js:wgfInspect.frames): the game's state, put where they see it.
globalThis.wgfInspect = { get frames() { return frames; }, get flips() { return flips; } };

function init() {
    Asset.setHost("assets"); // the application's files, beside it everywhere
    Render.setClearColor(Color.make(12, 14, 22, 255));
    world = Layer2d.create();
    // an actor: a shape, which the ecs moves (its motion's spin); the application only sets its intent
    ship = Shape2d.create();
    ship.setPolygon([18, 0, -12, -10, -6, 0, -12, 10]);
    ship.setOutline(2);
    ship.setColor(Color.get(ColorStock.SKYBLUE));
    ship.setParent(world);
    ship.setName("ship");
    ship.setPosition(400, 300, 0);
    ship.addComponent(Component.MOTION);
    ship.motion.setSpin(0, 0, 1.2);
}

function frame() {
    frames++;
    if (Keyboard.isPressed(KeyboardKey.SPACE)) { // Space turns the ship's spin around
        flips++;
        ship.motion.setSpin(0, 0, -ship.motion.getSpin().z);
    }
    Probe.setValue("frames", frames); // probes: what an autopilot expects on
    Probe.setValue("flips", flips);
    if (frames % 60 === 0) Log.message(LogLevel.INFO, `hello, frame ${frames}`);
    world.draw();
    Draw.text(null, "@NAME@", 12, 12, 20, Color.get(ColorStock.WHITE));
    if (App.canQuit() && Keyboard.isPressed(KeyboardKey.ESCAPE)) App.quit();
}

Window.setTitle("@NAME@");
Presentation.set(PresentationMode.FIT, 800, 600); // the design, fitted to the page
App.run(init, null, frame, null);
