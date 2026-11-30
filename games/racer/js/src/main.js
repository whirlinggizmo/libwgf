// The racer's slice in JavaScript, ported from the Haxe game (../../src/) call for call, on its
// assets and flying its autopilots: a box car on a track of Kenney's Racing Kit pieces,
// streamed in (Stream), driven on physics (Drive: a Jolt wheeled vehicle, physics3d's), a
// chase camera, checkpoints in order and lap times, and a HUD of drawn text.
//
// What the framework does: the stage draws the track, car, and trees; physics drives the
// car on the track's static body from the intent, the ecs draws it between ticks, and the
// checkpoints' sensors raise their triggers. What this does: the race's states, the camera,
// the HUD.
//
// The race starts on the throttle, not when loading ends: loading takes real time, which
// differs between runs, and an autopilot's inputs are counted in frames, so a start the
// player makes is one a recorded lap replays at the same point. The track streams in from
// then on (Stream): the loading screen holds only what the grid needs, and nothing loads
// between it and the start, so a recording's count, which starts where the loads end, starts
// before the grid's frames on every run.
//
// The car is put back at the last checkpoint passed, facing along the track, on a key (or
// pad's Back), and by itself when it has been upside down, past the barriers, or stuck
// (Car's onTick).
//
// Its probes (Laps.tick): racer.state (0 loading, 1 ready, 2 countdown, 3 racing, 4 results),
// racer.lap, racer.checkpoint (the one wanted next), racer.passed (checkpoints passed in
// order since the start), racer.lap_time, racer.last, racer.best, racer.speed, racer.steer,
// racer.grass, racer.recoveries; and Stream's.
//
// Left out from the Haxe game: its record build's telemetry (-D wgf_record, tools/drive.py's)
// and its debug build's frame counter, which no JS build has.
import createWgfHost from "./wgf-host.js";
import { Action, Actor, App, Asset, Behavior, Color, ColorStock, Draw, Environment, Fs, FsTask, FsTaskStatus,
    GamepadAxis, GamepadButton, Keyboard, KeyboardKey, Light, LightType, Loop, Physics3d, Presentation,
    PresentationMode, Probe, Render, Resource, ResourceStatus, Scene, Stage3d, Stage3dTonemap, Text, TextHalign,
    TextValign, Ui, UiAlign, Window, attach } from "./wgf-typed.js";
import { Car } from "./car.js";
import { ChaseCamera } from "./chase-camera.js";
import { Checkpoint, Laps } from "./laps.js";
import { Mirror } from "./mirror.js";
import { SpeedEffect } from "./speed-effect.js";
import { Stream } from "./stream.js";
import { Track } from "./track.js";

/** The race's states. */
export const State = Object.freeze({
    LOADING: 0,
    READY: 1, // on the grid, waiting for the throttle to start the countdown
    COUNTDOWN: 2,
    RACING: 3,
    RESULTS: 4,
});

const WIDTH = 1280;
const HEIGHT = 720;
const COUNTDOWN = 3.0;
const SHADOW_DISTANCE = 35.0; // m of the camera's view the sun's map covers
// the light, tuned with the sky: how much the panorama lights, the sun beside it, exposure
const SKY_LIGHT = 0.7;
const SUN = 3.5;
const EXPOSURE = 0.0;
// the sky's sun (examples' sky.hdr, tools/gen_sky.py: 25 degrees up, 40 from -z to +x)
const SUN_X = 0.5826; // cos 25 sin 40
const SUN_Y = 0.4226; // sin 25
const SUN_Z = -0.6943; // -cos 25 cos 40
// the rear-view mirror and the speed effect, each switched off to measure what it costs
// (tools/frames.py; FRICTION part 8)
const MIRROR = true;
const EFFECT = true;

/** What the other modules read and call: the stage, the car's scene, the car, the state. */
export const Main = {
    stage: 0,
    scene: 0,
    car: null,
    state: State.LOADING,
    carReady,
    recover,
};

let camera = null;
let countdown = COUNTDOWN;
let showBodies = false;
let placed = false;
let sky = 0;
let track = 0;
let recoveries = 0;
let storage = 0;
let failed = false; // a scene didn't load: said on the loading screen, which stays
let gantry = 0; // the start gantry's lap board (section 0's), once it is placed
let gantrySays = "";

// 12 m back from the line's sensor, so the line is crossed after the start
const GRID = (Track.checkpointSample(0) - 6 + Track.xs.length) % Track.xs.length;

function init() {
    Asset.setHost("assets");
    // the browser's file store, open (and cleared of an older build's files) before the
    // manifest and the start's files are asked for: a request waits for it (wgf_fs.h)
    storage = Fs.exists("manifest.json");
    Render.setClearColor(Color.make(150, 196, 236, 255)); // behind the sky until it has loaded
    Loop.setTickRate(60); // the car's intent and the ecs, at a fixed rate

    Physics3d.setGravity(0, -9.81, 0); // physics started: before the scene's bodies load
    const stage = Main.stage = Stage3d.create();
    Stage3d.setTonemap(stage, Stage3dTonemap.NEUTRAL, EXPOSURE);
    // the sun: aimed along the sky's own sun (25 degrees up, 40 from -z toward +x, the
    // panorama unturned), so the light, the shadows, and the bright disc in the sky agree
    const sun = Light.create(LightType.DIRECTIONAL);
    Light.setIntensity(sun, SUN);
    Light.setColor(sun, Color.make(255, 240, 220, 255));
    Actor.setParent(sun, stage); // a light is an actor on the stage
    Actor.lookAt(sun, -SUN_X, -SUN_Y, -SUN_Z, 0, 1, 0); // shining down its -z, from the origin, away from the sky's sun
    // the sun casts: one map fitted around what the chase camera sees, SHADOW_DISTANCE out
    Light.setShadowCasting(sun, true);
    Light.setShadowDistance(sun, SHADOW_DISTANCE);
    Light.setShadowMapSize(sun, 2048);
    Light.setShadowStrength(sun, 0.85);

    camera = new ChaseCamera(stage);
    if (EFFECT) SpeedEffect.create();

    bindControls();
    Behavior.register("Car", Car);
    Behavior.register("Checkpoint", Checkpoint);
    Laps.tick(0);
}

/** The controls, as named actions: keys, pad buttons, and axes bound to each. */
function bindControls() {
    Action.bindKeys("steer", KeyboardKey.LEFT, KeyboardKey.RIGHT);
    Action.bindKeys("steer", KeyboardKey.A, KeyboardKey.D);
    Action.bindPadAxis("steer", GamepadAxis.LEFT_X, 0, 0.2); // past a worn stick's drift
    Action.bindKey("throttle", KeyboardKey.UP);
    Action.bindKey("throttle", KeyboardKey.W);
    Action.bindPadAxis("throttle", GamepadAxis.RIGHT_TRIGGER, 1, 0.05);
    Action.bindPadButton("throttle", GamepadButton.SOUTH);
    Action.bindKey("brake", KeyboardKey.DOWN);
    Action.bindKey("brake", KeyboardKey.S);
    Action.bindPadAxis("brake", GamepadAxis.LEFT_TRIGGER, 1, 0.05);
    Action.bindPadButton("brake", GamepadButton.WEST);
    Action.bindKey("handbrake", KeyboardKey.SPACE);
    Action.bindPadButton("handbrake", GamepadButton.EAST);
    Action.bindKey("restart", KeyboardKey.R);
    Action.bindKey("recover", KeyboardKey.BACKSPACE); // back on the track at the last checkpoint
    Action.bindKey("recover", KeyboardKey.T);
    Action.bindPadButton("recover", GamepadButton.BACK);
    Action.bindKey("bodies", KeyboardKey.B); // the physics debug view
    Action.bindPadButton("restart", GamepadButton.START);
}

/** The car's behavior is made: the race can start. */
function carReady(c) {
    Main.car = c;
    Mirror.create(c.actor);
    grid();
}

function spawn() {
    Scene.spawnPrefab(Main.scene, "car", Main.stage);
}

/** The car on the grid, behind the line, waiting for the start (or counting down to it). */
function grid(counting = false) {
    const car = Main.car;
    car.reset(Track.xs[GRID], Track.zs[GRID], Track.headings[GRID]);
    camera.snap(car);
    Laps.reset();
    countdown = COUNTDOWN;
    Main.state = counting ? State.COUNTDOWN : State.READY;
}

/**
 * The car back on the track: on the last checkpoint passed (the grid before the first),
 * a few metres on, facing along the track, at rest.
 */
function recover() {
    const s = Laps.passed === 0 ? GRID
        : (Track.checkpointSample((Laps.next + Track.CHECKPOINTS - 1) % Track.CHECKPOINTS) + 2) % Track.xs.length;
    Main.car.reset(Track.xs[s], Track.zs[s], Track.headings[s]);
    camera.snap(Main.car);
    recoveries++;
}

function tick() {
    const dt = Loop.getTickDeltaTime();
    switch (Main.state) {
        case State.LOADING:
            load();
            break;
        case State.READY:
            if (Action.isPressed("throttle")) {
                Main.state = State.COUNTDOWN;
                Stream.start(); // the rest of the track, from now on
            }
            break;
        case State.COUNTDOWN:
            countdown -= dt;
            if (countdown <= 0) {
                Main.state = State.RACING;
                Stream.raced();
            }
            break;
        case State.RACING:
            if (Laps.lap > Laps.LAPS) {
                Main.state = State.RESULTS;
                Ui.setFocus("again");
            }
            break;
        case State.RESULTS:
            break;
    }
    if (Main.state !== State.LOADING && Action.isPressed("restart")) grid(true);
    if (Main.state === State.RACING && Action.isPressed("recover")) recover();
    if (Main.state !== State.LOADING) Stream.update(Main.car.drive.sample);
    Laps.tick(dt);
    Probe.setValue("racer.recoveries", recoveries);
    gantryBoard();
}

/** The start gantry's board: the lap the car is on, the last one called, then the finish. */
function gantryBoard() {
    if (gantry === 0 && (gantry = Actor.find(Main.stage, "gantry_board/lap")) === 0) return;
    const lap = Math.trunc(Math.min(Laps.lap, Laps.LAPS));
    const says = Main.state === State.RESULTS ? "FINISH"
        : (lap === Laps.LAPS && Laps.LAPS > 1 ? "FINAL LAP" : `LAP ${lap} / ${Laps.LAPS}`);
    if (says !== gantrySays) {
        Text.setString(gantry, says);
        gantrySays = says;
        Probe.setText("racer.gantry", says);
    }
}

/**
 * The start: once its files are local, the sky, the scenes (the car's, and the track's
 * collision and checkpoints, made once its file has loaded), and the grid's sections;
 * then the car on the grid once all of them are in, the sky prepared on a worker (or
 * failed), so the start a player makes is after every load a recording counts from.
 */
function load() {
    const stage = Main.stage;
    if (storage !== 0) {
        if (FsTask.getStatus(storage) === FsTaskStatus.PENDING) return;
        FsTask.destroy(storage);
        storage = 0;
        Asset.setManifest("manifest.json"); // a second visit reads everything from the cache
        Stream.begin(stage); // the start's files, behind the loading screen
    }
    if (!Stream.filesLocal()) return;
    if (sky === 0) {
        // the sky: one panorama lighting the stage (soft light all around, and what glossy
        // surfaces reflect) and drawn behind it; it takes the place of a flat ambient light
        sky = Environment.create("sky/sky.hdr");
        Stage3d.setEnvironment(stage, sky, SKY_LIGHT, 0);
        Stage3d.setBackground(stage, sky, 0);
        Main.scene = Scene.create("scenes/racer.scene");
        track = Scene.create("scenes/track.scene");
    }
    const scene = Main.scene;
    failed = Resource.getStatus(scene) === ResourceStatus.FAILED || Resource.getStatus(track) === ResourceStatus.FAILED;
    if (!placed && Resource.getStatus(scene) === ResourceStatus.READY && Resource.getStatus(track) === ResourceStatus.READY) {
        Scene.instantiate(track, stage);
        placed = true;
    }
    Stream.update(GRID);
    if (placed && Track.collisionPlaced(stage) && Actor.countWithBehavior("Checkpoint") === Track.CHECKPOINTS
        && Stream.gridReady() && Main.car === null && Resource.getStatus(sky) !== ResourceStatus.PENDING
        && Actor.countWithBehavior("Car") === 0)
        spawn();
}

function frame() {
    const car = Main.car;
    if (car !== null) camera.update(car, Loop.getFrameDeltaTime());
    // into its target, drawn before the screen
    Mirror.draw(Main.stage, MIRROR && (Main.state === State.COUNTDOWN || Main.state === State.RACING));
    Stage3d.draw(Main.stage);
    SpeedEffect.update(car === null ? 0 : car.drive.speed, Main.state === State.RACING);
    if (Action.isPressed("bodies")) showBodies = !showBodies;
    if (showBodies && Draw.begin3d(camera.camera)) {
        Physics3d.drawBodies(Color.get(ColorStock.YELLOW));
        Draw.end3d();
    }
    hud();
    if (App.canQuit() && Keyboard.isPressed(KeyboardKey.ESCAPE)) App.quit();
}

const visible = { x: 0, y: 0, z: 0, w: 0 };
const panel = { x: 0, y: 0, z: 0, w: 0 };

function setPanel(x, y, z, w) {
    panel.x = x;
    panel.y = y;
    panel.z = z;
    panel.w = w;
    return panel;
}

function hud() {
    const white = Color.get(ColorStock.WHITE);
    const shade = Color.make(0, 0, 0, 140);
    const v = Presentation.getVisible(visible); // under EXPAND, past the design on a wide page
    const left = v.x + 24, top = v.y + 20, right = v.x + v.z - 24, bottom = v.y + v.w - 24;
    if (Main.state === State.LOADING) {
        loadingScreen();
        return;
    }
    const drive = Main.car.drive;
    Draw.rectangle(left - 12, top - 8, 300, 128, shade);
    SpeedEffect.keep(v, 0, setPanel(left - 12, top - 8, 300, 128));
    // the speed's panel: the effect leaves both panels as they are, so each is a shaded box
    Draw.rectangle(right - 138, bottom - 88, 150, 100, shade);
    SpeedEffect.keep(v, 1, setPanel(right - 138, bottom - 88, 150, 100));
    Draw.text(0, `LAP ${Math.trunc(Math.min(Laps.lap, Laps.LAPS))}/${Laps.LAPS}`, left, top, 32, white);
    Draw.text(0, `time  ${Laps.format(Laps.current)}`, left, top + 42, 20, white);
    Draw.text(0, `best  ${Laps.best > 0 ? Laps.format(Laps.best) : "-:--.--"}`, left, top + 66, 20, Color.get(ColorStock.GOLD));
    const kmh = Math.round(Math.abs(drive.speed) * 3.6);
    Draw.textAligned(0, `${kmh}`, right, bottom - 22, 56, white, TextHalign.RIGHT, TextValign.BOTTOM);
    Draw.textAligned(0, "km/h", right, bottom, 18, white, TextHalign.RIGHT, TextValign.BOTTOM);
    const checkpoint = Laps.passed === 0 ? 0 : (Laps.next === 0 ? Track.CHECKPOINTS : Laps.next);
    Draw.text(0, `checkpoint ${checkpoint}/${Track.CHECKPOINTS}`, left, top + 92, 16, Color.get(ColorStock.LIGHTGRAY));
    Mirror.show(v);
    if (Mirror.shown) SpeedEffect.keep(v, 2, Mirror.rect);
    else SpeedEffect.clearKeep(2);
    if (Main.state === State.READY)
        Draw.textAligned(0, `press ${Action.getBindingText("throttle", 0)} to start`, v.x + v.z / 2, v.y + v.w * 0.35, 40,
            white, TextHalign.CENTER, TextValign.MIDDLE);
    if (Main.state === State.COUNTDOWN)
        Draw.textAligned(0, `${Math.ceil(countdown)}`, v.x + v.z / 2, v.y + v.w * 0.35, 120, white, TextHalign.CENTER,
            TextValign.MIDDLE);
    else if (Main.state === State.RACING && Laps.passed <= 1 && Laps.current < 1.5)
        Draw.textAligned(0, "GO", v.x + v.z / 2, v.y + v.w * 0.35, 120, Color.get(ColorStock.LIME), TextHalign.CENTER,
            TextValign.MIDDLE);
    if (Main.state === State.RESULTS) results();
}

function loadingScreen() {
    if (!Ui.begin()) return;
    Ui.beginPanel("loading");
    Ui.setAlign(UiAlign.CENTER, UiAlign.START);
    Ui.label("RACER", 64);
    Ui.spacer(8);
    Ui.progress(Stream.progress()); // the start's files, then the pieces loading
    Ui.label(failed ? "the track didn't load: see the log" : "loading the track", 18);
    Ui.endPanel();
    Ui.end();
}

function results() {
    if (!Ui.begin()) return;
    Ui.beginPanel("results");
    Ui.setAlign(UiAlign.CENTER, UiAlign.START);
    Ui.label("FINISHED", 48);
    Ui.label(`best lap ${Laps.format(Laps.best)}`, 24);
    Ui.spacer(12);
    if (Ui.button("again", "Race again")) grid(true);
    Ui.endPanel();
    Ui.end();
}

// ---- the host, then the run ---------------------------------------------------------

const host = await createWgfHost({
    canvas: document.getElementById("canvas"),
    // libwgf writes every level to stderr, a line at a time: the level is the line's own
    printErr: (text) => {
        const level = /^\[(TRACE|DEBUG|INFO|WARN|ERROR|FATAL)\s*\]/.exec(text);
        const kind = level ? level[1] : "";
        (kind === "ERROR" || kind === "FATAL" ? console.error : kind === "WARN" ? console.warn : console.log)(text);
    },
    // an autopilot run (wgf autopilot --web), when one was handed the page
    ...(typeof globalThis.wgfAutopilot === "string" ? { wgfAutopilot: globalThis.wgfAutopilot } : {}),
});
attach(host);
const status = document.getElementById("status");
if (status) status.textContent = "";

Window.setTitle("Racer");
Presentation.set(PresentationMode.EXPAND, WIDTH, HEIGHT); // the design at least, the page filled
App.run(init, tick, frame, null);
