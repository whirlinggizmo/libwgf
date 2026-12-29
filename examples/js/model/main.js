// A skinned, animated 3D model, in JS: Quaternius's robot, its clips crossfaded one into the next.
//
// This is the C example gfx-skinning made small, on the JS binding's
// typed layer (wgf-typed.js). It shows a glTF file loaded without waiting, and played once it is there:
// - The model is created at once, and doesn't draw anything while its file loads. The text shows the status.
// - Once the file is READY, its clips are found by name, and the idle clip plays.
// - Every few seconds, or on N, the next clip crossfades in.
// - The sun casts shadows on a ground made in code, with a material of its own.
// - The camera circles slowly.
//
// Controls:
// - N: the next clip, crossfaded.
// - Space: pause or resume the clip.
// - Escape: quit, where quitting means anything (not in a browser).
import createWgfHost from "./wgf-host.js";
import {
    App, Asset, Camera3d, Color, ColorStock, Debug, Draw, Keyboard, KeyboardKey, Light, LightType, Loop,
    Material, MaterialShading, Mesh, Model, Probe, Render, Resource, ResourceStatus, Layer3d, Window, attach,
} from "./wgf-typed.js";
import { Presentation, PresentationMode, WindowFlag } from "./wgf-typed.js";

const host = await createWgfHost({
    canvas: document.getElementById("canvas"),
    // libwgf logs every level to stderr: only its errors are the console's
    printErr: (text) => (/^\[(ERROR|FATAL)/.test(text) ? console.error : console.log)(text),
    // an autopilot run (tools/check_js_binding.py's), when one was passed to the page
    ...(typeof globalThis.wgfAutopilot === "string" ? { wgfAutopilot: globalThis.wgfAutopilot } : {}),
});
attach(host);

const PATH = "models/robot.glb";
const FADE = 0.3; // seconds of crossfade into each clip
const STEP = 4.0; // seconds of each clip before the next

const statusNames = {
    [ResourceStatus.PENDING]: "pending", [ResourceStatus.READY]: "ready", [ResourceStatus.FAILED]: "failed",
};

const g = { layer: null, camera: null, robot: null, started: false, paused: false, clip: -1, since: 0, angle: 0 };

function init() {
    Asset.setHost("assets");
    Render.setClearColor(Color.make(24, 26, 34, 255));

    g.camera = Camera3d.create();
    g.layer = Layer3d.create();
    g.layer.setCamera(g.camera);
    g.layer.setAmbient(Color.get(ColorStock.WHITE), 0.35);

    const sun = Light.create(LightType.DIRECTIONAL);
    sun.lookAt(-0.4, -1.0, -0.6, 0, 1, 0); // from the origin, shining that way
    sun.setIntensity(2.5);
    sun.setShadowCasting(true);
    sun.setShadowDistance(20);
    sun.setParent(g.layer);

    // The ground: a generated mesh, with a material of its own.
    const plane = Mesh.createPlane(40, 40, 0);
    const ground = Model.create(plane);
    Resource.release(plane); // the model retains its own reference
    const material = Material.create(MaterialShading.PBR);
    material.setVec4("base_color", 0.18, 0.2, 0.24, 1.0);
    material.setFloat("roughness", 0.9);
    ground.setMaterial(-1, material); // -1: every slot
    Resource.release(material);
    ground.setParent(g.layer);

    // The robot: its file starts loading now, and the model draws once it is READY.
    const mesh = Mesh.create(PATH);
    g.robot = Model.create(mesh);
    Resource.release(mesh);
    g.robot.setParent(g.layer);
}

// Once the file is READY: its clips are there, found by name.
function start() {
    g.clip = Math.max(g.robot.findAnimation("Robot_Idle"), 0);
    g.robot.playAnimation(g.clip, 0, true); // cut straight to it
    g.started = true;
}

function nextClip() {
    g.clip = (g.clip + 1) % g.robot.getAnimationCount();
    g.robot.playAnimation(g.clip, FADE, true); // plays from any state, so a paused robot plays again
    g.paused = false;
    g.since = 0;
}

function frame() {
    const dt = Loop.getFrameDeltaTime();
    if (App.canQuit() && Keyboard.isPressed(KeyboardKey.ESCAPE)) App.quit();

    const status = Resource.getStatus(g.robot.getMesh());
    if (!g.started && status === ResourceStatus.READY) start();
    if (g.started) {
        if (Keyboard.isPressed(KeyboardKey.SPACE)) {
            g.paused = !g.paused;
            if (g.paused) g.robot.pauseAnimation();
            else g.robot.resumeAnimation();
        }
        if (!g.paused) g.since += dt;
        if (Keyboard.isPressed(KeyboardKey.N) || g.since >= STEP) nextClip();
    }

    g.angle += dt * 0.15;
    g.camera.setPosition(9 * Math.sin(g.angle), 4, 9 * Math.cos(g.angle));
    g.camera.lookAt(0, 1.8, 0, 0, 1, 0);

    g.layer.draw();

    const white = Color.get(ColorStock.RAYWHITE);
    const gray = Color.get(ColorStock.LIGHTGRAY);
    if (g.started) {
        const name = g.robot.getAnimationName(g.clip);
        const time = g.robot.getAnimationTime().toFixed(1);
        const duration = g.robot.getAnimationDuration(g.clip).toFixed(1);
        Draw.text(null, `${name}   ${time} / ${duration} s`, 12, 36, 20, white);
        const fading = g.robot.getAnimationWeight() < 1 ? ", crossfading" : "";
        const state = g.paused ? ", paused" : "";
        const count = g.robot.getAnimationCount();
        Draw.text(null, `clip ${g.clip + 1} of ${count}${fading}${state}`, 12, 62, 16, gray);
    } else {
        Draw.text(null, `loading ${PATH}: ${statusNames[status] ?? "none"}`, 12, 36, 20, white);
    }
    Draw.text(null, App.canQuit() ? "N: next clip   SPACE: pause   ESC: quit" : "N: next clip   SPACE: pause",
        12, 86, 16, gray);

    // Probes publish numbers an autopilot run can check (smoke.autopilot).
    Probe.setValue("model.loaded", g.started ? 1 : 0);
    Probe.setValue("model.clips", g.robot.getAnimationCount());
    Probe.setValue("model.clip", g.clip);
    Probe.setValue("model.paused", g.paused ? 1 : 0);
}

Window.setTitle("libwgf model (JS)");
// The design size, fitted to any window or page. A desktop window opens at this size.
Presentation.set(PresentationMode.FIT, 1000, 600);
Window.setFlags(WindowFlag.MSAA);
Window.setResizable(true);
Debug.setFpsVisible(true);
App.enableGltf();
App.enableShadows();
App.run(init, null, frame, null);
