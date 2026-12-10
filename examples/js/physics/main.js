// 3D physics, in JS: a pile of boxes and spheres falls onto a floor and settles.
//
// It shows rigid bodies (Body3d) on generated models:
// - A static floor, and dynamic boxes and spheres with their own mass, friction, and bounce.
// - Layers and masks: two bodies meet when either one's mask has the other's layer.
// - A ray cast from the camera through the pointer (Physics3d.castRay). The body it hits is tinted.
// - A sensor (the green outline) that counts each body falling through it, in a behavior's
//   onTriggerEnter.
//
// Controls:
// - Point at a body to highlight it.
// - Space kicks the highlighted body up, or the next one in the pile when one isn't.
// - R puts the pile back where it started.
// - Escape quits, where quitting means anything (not in a browser).
//
// On the typed layer (wgf-typed.js).
import createWgfHost from "./wgf-host.js";
import {
    Actor, App, Behavior, Body3dShape, Body3dType, Camera3d, Color, ColorStock, Component, Draw, Keyboard,
    KeyboardKey, Light, LightType, Loop, Mesh, Model, Mouse, Physics3d, Presentation, PresentationMode, Probe,
    Render, Resource, Layer3d, Window, attach,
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

// Each body's layer. The pile meets everything; the floor and the sensor meet only the pile.
const PILE = 1, FLOOR = 2, SENSE = 4;

let layer = null, camera = null, sensor = null, yellow = 0;
const pieces = []; // { actor, tint, x, y, z, turn }: each body of the pile, and where it starts
let hovered = null;
let kicks = 0, nextKick = 0;

const mouse = { x: 0, y: 0 };
const origin = { x: 0, y: 0, z: 0 }, direction = { x: 0, y: 0, z: 0 };
const hit = new Uint32Array(1);

// A model of `mesh` on the layer at (x, y, z), tinted, with a body (a dynamic box until set).
function body(mesh, tint, x, y, z) {
    const model = Model.create(mesh);
    model.setTint(tint);
    model.setPosition(x, y, z);
    model.setParent(layer);
    model.addComponent(Component.BODY3D);
    return model;
}

// The sensor's behavior: it counts the bodies that enter it. A sensor body doesn't meet any body, so
// the pile falls straight through it.
class Sensor extends Behavior {
    count = 0; // how many bodies have entered, since the last reset
    sinceLast = 99; // seconds since the last one, to flash the sensor's outline

    onTick(dt) {
        this.sinceLast += dt;
    }

    onTriggerEnter(other, layer) {
        this.count++;
        this.sinceLast = 0;
    }
}

// The sensor's behavior, or null before it is created (at the first tick or frame after init).
const counter = () => Behavior.of(sensor, "Sensor");

function init() {
    Behavior.register("Sensor", Sensor);
    Render.setClearColor(Color.make(150, 180, 210, 255));
    Physics3d.setGravity(0, -9.81, 0); // physics starts here, before the first body
    yellow = Color.get(ColorStock.YELLOW);

    layer = Layer3d.create();
    camera = Camera3d.create();
    camera.setPosition(0, 7, 12);
    camera.lookAt(0, 1.5, 0, 0, 1, 0);
    layer.setCamera(camera);
    layer.setAmbient(Color.make(150, 170, 200, 255), 0.35);
    const sun = Light.create(LightType.DIRECTIONAL);
    sun.lookAt(-0.4, -1.0, -0.3, 0, 1, 0);
    sun.setIntensity(1.2);
    sun.setParent(layer);

    // The floor: a static box, its top at y = 0.
    const slab = Mesh.createCube(20, 1, 20);
    const floor = body(slab, Color.make(90, 120, 80, 255), 0, -0.5, 0);
    Resource.release(slab); // the model retains its own reference
    floor.body3d.setType(Body3dType.STATIC);
    floor.body3d.setShape(Body3dShape.BOX, 20, 1, 20);
    floor.body3d.setCollisionLayer(FLOOR);
    floor.body3d.setCollisionMask(PILE);

    // The pile: two layers of three by three, boxes and spheres in turn.
    const cube = Mesh.createCube(0.9, 0.9, 0.9), ball = Mesh.createSphere(0.45, 16, 24);
    for (let i = 0; i < 18; i++) {
        const tier = Math.floor(i / 9);
        const x = ((i % 3) - 1) * 1.2 + tier * 0.3, y = 4 + tier * 1.3, z = ((Math.floor(i / 3) % 3) - 1) * 1.2;
        const isBox = i % 2 === 0;
        const tint = isBox ? Color.make(210, 140, 60, 255) : Color.make(70, 120, 220, 255);
        const actor = body(isBox ? cube : ball, tint, x, y, z);
        actor.body3d.setType(Body3dType.DYNAMIC);
        actor.body3d.setCollisionLayer(PILE);
        if (isBox) { // heavy, and grippy
            actor.body3d.setShape(Body3dShape.BOX, 0.9, 0.9, 0.9);
            actor.body3d.setMass(20);
            actor.body3d.setFriction(0.8);
        } else { // light, and bouncy, with damping so it stops rolling
            actor.body3d.setShape(Body3dShape.SPHERE, 0.45, 0, 0);
            actor.body3d.setMass(4);
            actor.body3d.setFriction(0.3);
            actor.body3d.setBounce(0.6);
            actor.body3d.setDamping(0.9, 0.95);
        }
        pieces.push({ actor, tint, x, y, z, turn: i * 0.4 });
    }
    Resource.release(cube);
    Resource.release(ball);

    // The sensor: a body with no model, which the pile falls through on its way down.
    sensor = Actor.create();
    sensor.setPosition(0, 2.6, 0);
    sensor.setParent(layer);
    sensor.addComponent(Component.BODY3D);
    sensor.body3d.setType(Body3dType.SENSOR);
    sensor.body3d.setShape(Body3dShape.BOX, 5, 0.8, 5);
    sensor.body3d.setCollisionLayer(SENSE);
    sensor.body3d.setCollisionMask(PILE);
    sensor.addBehavior("Sensor");
    reset();
}

// Puts every piece back where it started, at rest, and starts the count again.
function reset() {
    for (const piece of pieces) {
        piece.actor.setTransform(piece.x, piece.y, piece.z, 0.2, piece.turn, 0.1, 1, 1, 1);
        piece.actor.body3d.setVelocity(0, 0, 0);
        piece.actor.body3d.setSpin(0, 0, 0);
    }
    if (counter()) counter().count = 0;
    kicks = 0;
    nextKick = 0;
}

function tick() {
    if (Keyboard.isPressed(KeyboardKey.R)) reset();

    // The ray under the pointer: from the camera, into the scene. Its mask detects only the pile.
    Mouse.getPosition(mouse);
    camera.screenToOrigin(mouse.x, mouse.y, origin);
    camera.screenToDirection(mouse.x, mouse.y, direction);
    const n = Physics3d.castRay(origin.x, origin.y, origin.z, direction.x, direction.y, direction.z, 100, PILE, hit,
        null);
    const now = n > 0 ? pieces.find((piece) => piece.actor.handle === hit[0]) ?? null : null;
    if (now !== hovered) {
        if (hovered) hovered.actor.setTint(hovered.tint);
        if (now) now.actor.setTint(yellow);
        hovered = now;
    }

    // Space: an impulse up, and a little sideways, sized to the body's mass for a 7 m/s kick.
    if (Keyboard.isPressed(KeyboardKey.SPACE)) {
        const target = hovered ?? pieces[nextKick++ % pieces.length];
        const mass = target.actor.body3d.getMass();
        target.actor.body3d.addImpulse(mass * 1.5, mass * 7, 0);
        kicks++;
    }

    // Settled: the world has put every piece to sleep.
    const settled = pieces.every((piece) => piece.actor.body3d.isSleeping());
    Probe.setValue("physics.bodies", pieces.length);
    Probe.setValue("physics.sensed", counter() ? counter().count : 0);
    Probe.setValue("physics.settled", settled ? 1 : 0);
    Probe.setValue("physics.hovered", hovered ? 1 : 0);
    Probe.setValue("physics.kicks", kicks);
}

function frame() {
    if (App.canQuit() && Keyboard.isPressed(KeyboardKey.ESCAPE)) App.quit();
    layer.draw();

    // The sensor doesn't have a model: its outline is drawn, bright for a moment after each entry.
    if (Draw.begin3d(camera)) {
        const lit = counter() && counter().sinceLast < 0.2;
        Draw.cubeWires(0, 2.6, 0, 5, 0.8, 5, Color.get(lit ? ColorStock.LIME : ColorStock.DARKGREEN));
        Draw.end3d();
    }

    const dark = Color.get(ColorStock.DARKGRAY);
    Draw.text(null, "libwgf physics: point at a body, Space kicks it, R resets", 12, 12, 20, dark);
    Draw.text(null, `through the sensor: ${counter() ? counter().count : 0}`, 12, 40, 20, dark);
    Draw.text(null, `kicks: ${kicks}`, 12, 64, 20, dark);
    Draw.text(null, `${Math.round(Loop.getFps())} FPS`, 12, 576, 16, Color.make(0, 120, 0, 255));
}

Window.setTitle("libwgf physics (JS)");
// The design size, fitted to any window or page. A desktop window opens at this size.
Presentation.set(PresentationMode.FIT, 960, 600);
Window.setFlags(WindowFlag.MSAA);
App.enablePhysics3d();
App.run(init, tick, frame, null);
