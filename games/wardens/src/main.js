// Wardens, on the JS binding's typed layer, on its assets
// and flying its autopilots. It is helix's engine trial (its spec.md, unchanged): a warden in
// a walled arena holding out against waves of enemies, wearing the gear she finds.
//
// The screens are this module's states, drawn in immediate mode from the UI art (Menu). The
// play is Game's, run at a fixed 60 ticks a second. The arena, the camera and the lights are
// set up here, and the HUD and the warden's health bar are drawn here each frame.
//
// Run options (`--name=value` natively, `name=value` in the page's address):
// - `enemies=N`: N alive from the start, the cap held there.
// - `seed=N`: the spawns' seed.
// - `frames=N`: quit after N frames (a headless run's end).
// - `play`: start playing at once, past the title.
//
// Probes, for its autopilots: wardens.ready, wardens.state (State's numbers), wardens.alive,
// wardens.kills, wardens.level, wardens.hp, wardens.time, wardens.x, wardens.z, wardens.gun.
import createWgfHost from "./wgf-host.js";
import { Action, Actor, App, Asset, Bus, Camera3d, Color, ColorStock, Draw, GamepadAxis, GamepadButton, Identity,
    KeyboardKey, Light, LightType, Loop, Material, MaterialShading, Mesh, Model, Presentation, PresentationMode, Probe,
    Rng, Render, Resource, Sound, Layer3d, Layer3dTonemap, TextHalign, TextValign, Touch, Trig, Voice, Window,
    WindowFlag, attach } from "./wgf-typed.js";
import { Assets } from "./assets.js";
import { Game } from "./game.js";
import { Menu } from "./menu.js";
import { Save } from "./save.js";

/** The screens. */
export const State = Object.freeze({
    LOADING: 0,
    TITLE: 1,
    PLAY: 2,
    PAUSED: 3,
    LEVEL_UP: 4,
    GAME_OVER: 5,
});

const WIDTH = 1280;
const HEIGHT = 720;
const CAMERA_DISTANCE = 14.0;
const CAMERA_PITCH = 0.95993; // 55 degrees down
const BAR_HEIGHT = 2.25; // the health bar's height over her feet

let game = null;
let state = State.LOADING;
let cards = [];
let touched = false;
let frames = 0;
let maxFrames = 0;
let autoplay = false;
let music = 0;
let focusX = 0;
let focusZ = 0;
let newBest = false;
const stickRegion = { x: -1, y: -1, z: -1, w: -1 };
const visible = { x: 0, y: 0, z: 0, w: 0 };
const screen = { x: 0, y: 0, z: 0 };
const stickAt = { x: 0, y: 0 };
const knobAt = { x: 0, y: 0 };

/** What the other modules read and call: the layer, the camera, a sound played, a point in view. */
export const Main = {
    layer: 0,
    camera: 0,
    play,
    inView,
};

function init() {
    Asset.setHost("assets");
    Loop.setTickRate(60);
    maxFrames = App.getOptionInt("frames", 0);
    autoplay = App.hasOption("play");
    const enemies = Math.trunc(Math.max(0, Math.min(200, App.getOptionInt("enemies", 0))));
    const seed = App.hasOption("seed") ? App.getOptionInt("seed", 1) : Rng.nextInt(Rng.getGlobal(), 1, 1000000);
    Save.load();
    Assets.load();
    Render.setClearColor(Color.make(22, 20, 26, 255));

    const layer = Main.layer = Layer3d.create();
    const camera = Main.camera = Camera3d.create();
    Camera3d.setFov(camera, 0.87); // 50 degrees
    Camera3d.setClip(camera, 0.3, 120);
    Layer3d.setCamera(layer, camera);
    Layer3d.setTonemap(layer, Layer3dTonemap.NEUTRAL, 0);
    // one sun, and a soft fill from above
    const sun = Light.create(LightType.DIRECTIONAL);
    Light.setColor(sun, Color.make(255, 238, 214, 255));
    Light.setIntensity(sun, 2.6);
    Actor.lookAt(sun, -0.45, -1.0, -0.35, 0, 1, 0);
    Light.setShadowCasting(sun, true);
    Light.setShadowDistance(sun, 32);
    Light.setShadowMapSize(sun, 2048);
    Light.setShadowStrength(sun, 0.7);
    Actor.setParent(sun, layer);
    const fill = Light.create(LightType.DIRECTIONAL);
    Light.setColor(fill, Color.make(170, 190, 255, 255));
    Light.setIntensity(fill, 0.7);
    Actor.lookAt(fill, 0.05, -1.0, 0.02, 0, 0, -1);
    Actor.setParent(fill, layer);
    Layer3d.setAmbient(layer, Color.make(150, 160, 190, 255), 0.35);

    buildArena();
    game = new Game(layer, enemies, seed);
    game.reset();
    bindControls();
    Probe.setValue("wardens.ready", 0);
}

/** The ground (40 by 40, a grid drawn on it each frame), low walls of the dungeon kit's wall around it, pillars at its corners, props outside. */
function buildArena() {
    const layer = Main.layer;
    const groundMesh = Mesh.createPlane(160, 160, 0);
    const ground = Model.create(groundMesh);
    Resource.release(groundMesh);
    const stone = Material.create(MaterialShading.PBR);
    Material.setVec4(stone, "base_color", 0.16, 0.15, 0.16, 1);
    Material.setFloat(stone, "metallic", 0);
    Material.setFloat(stone, "roughness", 0.92);
    Model.setMaterial(ground, -1, stone);
    Resource.release(stone);
    Model.setShadowCasting(ground, false);
    Actor.setParent(ground, layer);
    const inner = Mesh.createPlane(Game.HALF * 2, Game.HALF * 2, 0);
    const floor = Model.create(inner);
    Resource.release(inner);
    const slab = Material.create(MaterialShading.PBR);
    Material.setVec4(slab, "base_color", 0.30, 0.28, 0.25, 1);
    Material.setFloat(slab, "metallic", 0);
    Material.setFloat(slab, "roughness", 0.85);
    Model.setMaterial(floor, -1, slab);
    Resource.release(slab);
    Model.setShadowCasting(floor, false);
    Actor.setPosition(floor, 0, 0.005, 0);
    Actor.setParent(floor, layer);

    // the kit's wall is 4 long (x), 1 thick, 4 high: scaled to 1.2 m high and half thick, ten a side, just outside the edge
    const wallY = 0.3, wallT = 0.5;
    for (let side = 0; side < 4; side++) {
        for (let i = 0; i < 10; i++) {
            const along = -Game.HALF + 2 + 4 * i;
            const out = Game.HALF + wallT / 2;
            const w = Model.create(Assets.wall);
            switch (side) {
                case 0:
                    Actor.setTransform(w, along, 0, -out, 0, 0, 0, 1, wallY, wallT);
                    break;
                case 1:
                    Actor.setTransform(w, along, 0, out, 0, Math.PI, 0, 1, wallY, wallT);
                    break;
                case 2:
                    Actor.setTransform(w, -out, 0, along, 0, Math.PI / 2, 0, 1, wallY, wallT);
                    break;
                default:
                    Actor.setTransform(w, out, 0, along, 0, -Math.PI / 2, 0, 1, wallY, wallT);
            }
            Actor.setParent(w, layer);
        }
    }
    const corner = Game.HALF + 0.4;
    for (const c of [[-1, -1], [1, -1], [-1, 1], [1, 1]]) {
        const p = Model.create(Assets.pillar);
        Actor.setTransform(p, c[0] * corner, 0, c[1] * corner, 0, 0, 0, 0.6, 0.45, 0.6);
        Actor.setParent(p, layer);
    }
    // props stand about outside the walls: they don't change anything
    const spots = [
        [-23.0, -8.0, 0.0], [-23.5, 6.0, 1.0], [23.0, -12.0, 2.0], [23.5, 4.0, 3.0], [-10.0, -23.0, 4.0], [8.0, -23.5, 0.0],
        [-14.0, 23.0, 1.0], [12.0, 23.5, 2.0], [-23.0, 15.0, 3.0], [23.0, 16.0, 0.0], [0.0, -23.5, 2.0], [-2.0, 23.5, 3.0],
    ];
    for (const s of spots) {
        const m = Model.create(Assets.props[Math.trunc(s[2])]);
        Actor.setTransform(m, s[0], 0, s[1], 0, s[0] * 0.7 + s[1], 0, 0.6, 0.6, 0.6);
        Actor.setParent(m, layer);
    }
}

/** The controls, as named actions: keys, a pad's left stick and buttons, and touch. */
function bindControls() {
    Action.bindKeys("move_x", KeyboardKey.A, KeyboardKey.D);
    Action.bindKeys("move_x", KeyboardKey.LEFT, KeyboardKey.RIGHT);
    Action.bindPadAxis("move_x", GamepadAxis.LEFT_X, 0, 0.15);
    Action.bindKeys("move_z", KeyboardKey.W, KeyboardKey.S); // up the screen is -z
    Action.bindKeys("move_z", KeyboardKey.UP, KeyboardKey.DOWN);
    Action.bindPadAxis("move_z", GamepadAxis.LEFT_Y, 0, 0.15); // a pad's y is down, as the screen's
    Action.bindKey("pause", KeyboardKey.ESCAPE);
    Action.bindKey("pause", KeyboardKey.P);
    Action.bindPadButton("pause", GamepadButton.START);
    Action.bindKey("switch", KeyboardKey.Q);
    Action.bindPadButton("switch", GamepadButton.LEFT_BUMPER);
    Action.bindPadButton("switch", GamepadButton.RIGHT_BUMPER);
    bindTouch();
}

/**
 * The touch controls, bound to the visible area as it is now (again when the window
 * changes). The pause button is at the top right, the switch button at the bottom right,
 * and the stick anywhere else, in two regions around those corners, so a finger on a
 * button never moves her.
 */
function bindTouch() {
    Presentation.getVisible(visible);
    if (visible.x === stickRegion.x && visible.y === stickRegion.y && visible.z === stickRegion.z && visible.w === stickRegion.w)
        return;
    stickRegion.x = visible.x;
    stickRegion.y = visible.y;
    stickRegion.z = visible.z;
    stickRegion.w = visible.w;
    for (const a of ["stick_x", "stick_y", "stick2_x", "stick2_y", "touch_pause", "touch_switch"]) Action.clear(a);
    const b = touchButtons();
    const column = b.size + 2 * b.margin;
    const right = visible.x + visible.z;
    Action.bindTouchStick("stick_x", "stick_y", visible.x, visible.y, visible.z - column, visible.w, 70);
    Action.bindTouchStick("stick2_x", "stick2_y", right - column, b.pauseY + b.size + b.margin, column,
        b.switchY - b.margin - (b.pauseY + b.size + b.margin), 70);
    Action.bindTouch("touch_pause", right - b.size - b.margin, b.pauseY, b.size, b.size);
    Action.bindTouch("touch_switch", right - b.size - b.margin, b.switchY, b.size, b.size);
}

function touchButtons() {
    const size = 84.0, margin = 18.0;
    return {
        size,
        margin,
        pauseY: visible.y + 100,
        switchY: visible.y + visible.w - size - 100,
    };
}

/** A sound effect, through the effects bus. */
function play(sound) {
    Sound.play(sound, 1, 1, 0);
}

/** Whether a point of the ground (about a body's height up) shows on the screen now. */
function inView(x, z) {
    Presentation.getVisible(visible);
    Camera3d.worldToScreen(Main.camera, x, 0.9, z, screen);
    const margin = 60;
    return screen.z >= 0 && screen.z <= 1 && screen.x > visible.x - margin && screen.x < visible.x + visible.z + margin
        && screen.y > visible.y - margin && screen.y < visible.y + visible.w + margin;
}

// ---- the states -------------------------------------------------------------------------

function startPlay() {
    game.reset();
    newBest = false;
    state = State.PLAY;
    Actor.setPaused(game.world, false);
    focusX = focusZ = 0;
    if (Window.canFullscreen()) Window.requestFullscreen(true);
    if (music === 0) {
        music = Voice.create(Assets.music);
        Voice.setBus(music, Bus.getMusic());
        Voice.setLoop(music, true);
    }
    Voice.stop(music);
    Voice.play(music);
    Bus.fade(Bus.getMusic(), 1, 0);
}

function toTitle() {
    game.reset();
    state = State.TITLE;
    Actor.setPaused(game.world, false);
    if (music !== 0) Voice.stop(music);
}

function pause() {
    state = State.PAUSED;
    Actor.setPaused(game.world, true);
    Bus.fade(Bus.getMusic(), 0.5, 0.25); // ducked to half while paused
}

function resume() {
    state = State.PLAY;
    Actor.setPaused(game.world, false);
    Bus.fade(Bus.getMusic(), 1, 0.25);
    Save.write(); // the volume, as it was left
}

function gameOver() {
    state = State.GAME_OVER;
    if (game.time > Save.best) {
        Save.best = game.time;
        newBest = true;
        Save.write();
    }
    Bus.fade(Bus.getMusic(), 0.5, 1);
}

// ---- the loop ---------------------------------------------------------------------------

function tick() {
    const dt = Loop.getTickDeltaTime();
    game.update();
    switch (state) {
        case State.LOADING:
            if (Assets.progress() >= 1 && game.isReady() && Save.loaded) {
                Bus.setVolume(Bus.getMaster(), Save.volume);
                Probe.setValue("wardens.ready", 1);
                if (autoplay) startPlay();
                else state = State.TITLE;
            }
            break;
        case State.TITLE:
            game.showcase(dt);
            break;
        case State.PLAY: {
            const mx = Action.getAxis("move_x") + Action.getAxis("stick_x") + Action.getAxis("stick2_x");
            const mz = Action.getAxis("move_z") - Action.getAxis("stick_y") - Action.getAxis("stick2_y");
            const switching = Action.isPressed("switch") || (touched && Action.isPressed("touch_switch"));
            game.tick(dt, mx, mz, switching);
            if (game.levelUps > 0 && !game.dead) {
                cards = game.drawCards();
                state = State.LEVEL_UP;
                Actor.setPaused(game.world, true); // play stops
            } else if (game.dead && game.deadFor > 2.5) {
                gameOver();
            }
            break;
        }
        case State.GAME_OVER:
            game.tick(dt, 0, 0, false); // the enemies stand about her
            break;
    }
    publish();
}

function publish() {
    Probe.setValue("wardens.state", state);
    Probe.setValue("wardens.alive", game.alive);
    Probe.setValue("wardens.kills", game.kills);
    Probe.setValue("wardens.level", game.level);
    Probe.setValue("wardens.hp", game.hp);
    Probe.setValue("wardens.time", game.time);
    Probe.setValue("wardens.x", game.x);
    Probe.setValue("wardens.z", game.z);
    Probe.setValue("wardens.gun", game.hasGun ? 1 : 0);
}

function frame() {
    const dt = Loop.getFrameDeltaTime();
    frames++;
    if (maxFrames > 0 && frames >= maxFrames) App.quit();
    Save.update();
    if (Touch.getCount() > 0) touched = true;
    bindTouch();
    placeCamera(dt);
    Layer3d.draw(Main.layer);
    if (state !== State.LOADING) drawWorldExtras();
    Presentation.getVisible(visible);
    switch (state) {
        case State.LOADING:
            loadingScreen();
            break;
        case State.TITLE:
            titleScreen();
            break;
        case State.PLAY: {
            hud();
            touchControls();
            const pausing = Action.isPressed("pause") || (touched && Action.isPressed("touch_pause"));
            if (pausing && !game.dead) pause();
            break;
        }
        case State.PAUSED:
            hud();
            pauseScreen();
            break;
        case State.LEVEL_UP:
            hud();
            levelUpScreen();
            break;
        case State.GAME_OVER:
            hud();
            gameOverScreen();
            break;
    }
}

function placeCamera(dt) {
    const camera = Main.camera;
    if (state === State.TITLE || state === State.LOADING) {
        // close on the warden, standing in the middle
        Actor.setPosition(camera, 0, 2.1, 5.2);
        Actor.lookAt(camera, 0, 1.05, 0, 0, 1, 0);
        return;
    }
    // following her smoothly, looking down at 55 degrees from 14 m
    const k = 1 - Math.exp(-5 * dt);
    focusX += (game.x - focusX) * k;
    focusZ += (game.z - focusZ) * k;
    Actor.setPosition(camera, focusX, CAMERA_DISTANCE * Trig.sin(CAMERA_PITCH), focusZ + CAMERA_DISTANCE * Trig.cos(CAMERA_PITCH));
    Actor.lookAt(camera, focusX, 0, focusZ, 0, 1, 0);
}

/** The grid on the ground, and her health bar above her head, facing the camera. */
function drawWorldExtras() {
    if (!Draw.begin3d(Main.camera)) return;
    const line = Color.make(120, 110, 95, 255);
    let i = -Game.HALF;
    while (i <= Game.HALF) {
        Draw.line3d(i, 0.012, -Game.HALF, i, 0.012, Game.HALF, line);
        Draw.line3d(-Game.HALF, 0.012, i, Game.HALF, 0.012, i, line);
        i += 2;
    }
    if (state !== State.TITLE && !game.dead) {
        // turned up by the camera's pitch: square to its view
        const tilt = -CAMERA_PITCH;
        const ny = Trig.sin(CAMERA_PITCH) * 0.02, nz = Trig.cos(CAMERA_PITCH) * 0.02;
        const w = 1.2, h = 0.14;
        const share = Math.max(0, Math.min(1, game.hp / game.maxHp));
        const bx = game.x, by = BAR_HEIGHT, bz = game.z;
        Draw.rectangle3d(bx, by, bz, w + 0.08, h + 0.08, tilt, 0, 0, Color.make(20, 12, 10, 255));
        const fillW = w * share;
        Draw.rectangle3d(bx - (w - fillW) / 2, by + ny, bz + nz, fillW, h, tilt, 0, 0,
            share > 0.3 ? Color.make(70, 220, 90, 255) : Color.make(240, 70, 50, 255));
    }
    Draw.end3d();
}

// ---- the screens ------------------------------------------------------------------------

function loadingScreen() {
    const cx = visible.x + visible.z / 2, cy = visible.y + visible.w / 2;
    const white = Color.get(ColorStock.WHITE);
    Draw.textAligned(0, "Wardens", cx, cy - 40, 48, white, TextHalign.CENTER, TextValign.MIDDLE);
    Draw.rectangle(cx - 200, cy + 10, 400, 14, Color.make(50, 44, 40, 255));
    Draw.rectangle(cx - 200, cy + 10, 400 * Assets.progress(), 14, Color.make(230, 180, 90, 255));
}

function titleScreen() {
    Menu.begin(State.TITLE, false);
    const cx = visible.x + visible.z / 2;
    Menu.shadowed("Wardens", cx, visible.y + 60, 84, Color.make(250, 230, 190, 255), TextHalign.CENTER, TextValign.TOP);
    Menu.shadowed(`Best: ${Menu.clock(Save.best)}`, cx, visible.y + 168, 30, Color.make(230, 215, 190, 255), TextHalign.CENTER,
        TextValign.TOP);
    const bw = 260.0, bh = 62.0;
    const by = visible.y + visible.w - 190;
    if (Menu.button("Play", cx - bw - 20, by, bw, bh)) startPlay();
    if (Menu.button("Quit", cx + 20, by, bw, bh, App.canQuit())) App.quit();
}

function pauseScreen() {
    Menu.begin(State.PAUSED, false);
    const w = 420.0, h = 450.0;
    const x = visible.x + (visible.z - w) / 2, y = visible.y + (visible.w - h) / 2;
    Draw.rectangle(visible.x, visible.y, visible.z, visible.w, Color.make(0, 0, 0, 110));
    Menu.panel(x, y, w, h);
    Draw.textAligned(Assets.font, "Paused", x + w / 2, y + 30, 40, Menu.dark, TextHalign.CENTER, TextValign.TOP);
    const bw = 280.0, bh = 58.0, bx = x + (w - bw) / 2;
    if (Menu.button("Resume", bx, y + 100, bw, bh) || Action.isPressed("pause")) {
        resume();
        return;
    }
    if (Menu.button("Restart", bx, y + 170, bw, bh)) {
        Save.write();
        startPlay();
        return;
    }
    if (Menu.button("Title", bx, y + 240, bw, bh)) {
        Save.write();
        toTitle();
        return;
    }
    const before = Save.volume;
    Save.volume = Menu.slider("Volume", Save.volume, x + 40, y + 330, w - 80, 70);
    if (Save.volume !== before) Bus.setVolume(Bus.getMaster(), Save.volume);
}

function levelUpScreen() {
    Menu.begin(State.LEVEL_UP, true);
    Draw.rectangle(visible.x, visible.y, visible.z, visible.w, Color.make(0, 0, 0, 90));
    const cx = visible.x + visible.z / 2;
    Menu.shadowed(`Level ${game.level}!`, cx, visible.y + 90, 48, Color.make(250, 230, 190, 255), TextHalign.CENTER,
        TextValign.TOP);
    Menu.shadowed("Choose one", cx, visible.y + 148, 22, Color.make(230, 215, 190, 255), TextHalign.CENTER, TextValign.TOP);
    const w = 280.0, h = 330.0, gap = 36.0;
    const x0 = cx - (3 * w + 2 * gap) / 2, y = visible.y + (visible.w - h) / 2 + 40;
    for (let i = 0; i < cards.length; i++) {
        if (Menu.card(cards[i], x0 + i * (w + gap), y, w, h)) {
            game.apply(cards[i]);
            if (game.levelUps > 0) {
                cards = game.drawCards();
            } else {
                state = State.PLAY;
                Actor.setPaused(game.world, false);
            }
            return;
        }
    }
}

function gameOverScreen() {
    Menu.begin(State.GAME_OVER, false);
    const w = 480.0, h = 470.0;
    const x = visible.x + (visible.z - w) / 2, y = visible.y + (visible.w - h) / 2;
    Draw.rectangle(visible.x, visible.y, visible.z, visible.w, Color.make(0, 0, 0, 120));
    Menu.panel(x, y, w, h);
    const c = x + w / 2;
    Draw.textAligned(Assets.font, "Game over", c, y + 28, 42, Menu.dark, TextHalign.CENTER, TextValign.TOP);
    const text = Color.make(70, 50, 35, 255);
    Draw.textAligned(Assets.font, `Time survived: ${Menu.clock(game.time)}`, c, y + 96, 26, text, TextHalign.CENTER,
        TextValign.TOP);
    Draw.textAligned(Assets.font, `Level ${game.level}`, c, y + 134, 26, text, TextHalign.CENTER, TextValign.TOP);
    Draw.textAligned(Assets.font, `Enemies defeated: ${game.kills}`, c, y + 172, 26, text, TextHalign.CENTER, TextValign.TOP);
    if (newBest)
        Draw.textAligned(Assets.font, "A new best!", c, y + 218, 30, Color.make(200, 90, 20, 255), TextHalign.CENTER,
            TextValign.TOP);
    else
        Draw.textAligned(Assets.font, `Best: ${Menu.clock(Save.best)}`, c, y + 222, 24, text, TextHalign.CENTER, TextValign.TOP);
    const bw = 280.0, bh = 58.0, bx = x + (w - bw) / 2;
    if (Menu.button("Restart", bx, y + 290, bw, bh)) {
        startPlay();
        return;
    }
    if (Menu.button("Title", bx, y + 360, bw, bh)) toTitle();
}

// ---- the HUD ----------------------------------------------------------------------------

function hud() {
    const left = visible.x, top = visible.y, right = visible.x + visible.z, bottom = visible.y + visible.w;
    const light = Color.make(245, 235, 215, 255);
    // the experience bar along the top, the level's number at its left
    const barX = left + 96, barW = visible.z - 96 - 16, barH = 18.0;
    Draw.rectangle(left, top, visible.z, 30, Color.make(16, 12, 10, 200));
    Draw.rectangle(barX, top + 6, barW, barH, Color.make(40, 34, 30, 255));
    Draw.rectangle(barX, top + 6, barW * Math.min(1, game.xp / game.xpToNext()), barH, Color.make(90, 220, 120, 255));
    Draw.rectangleLines(barX, top + 6, barW, barH, 1, Color.make(120, 100, 80, 255));
    Menu.shadowed(`Lv ${game.level}`, left + 14, top + 15, 20, light, TextHalign.LEFT, TextValign.MIDDLE);
    // the time survived at the top left; enemies defeated and frames a second at the top right
    Menu.shadowed(Menu.clock(game.time), left + 18, top + 44, 34, light, TextHalign.LEFT, TextValign.TOP);
    Menu.shadowed(`Defeated: ${game.kills}`, right - 18, top + 44, 22, light, TextHalign.RIGHT, TextValign.TOP);
    Menu.shadowed(`FPS: ${Math.trunc(Loop.getFps() + 0.5)}`, right - 18, top + 72, 18, Color.make(200, 200, 190, 255),
        TextHalign.RIGHT, TextValign.TOP);
    // her gear at the bottom: head, body, legs, feet, each its outfit's icon with its slot's; then her weapons
    const size = 52.0, gap = 8.0;
    const count = 4 + (game.hasGun ? 2 : 1);
    let x = left + (visible.z - (count * size + (count - 1) * gap + 16)) / 2;
    const y = bottom - size - 18;
    Menu.panel(x - 10, y - 10, count * size + (count - 1) * gap + 36, size + 20);
    for (let s = 0; s < 4; s++) {
        Menu.icon(5 + game.warden.outfits[s], x, y, size);
        Menu.icon(15 + s, x + size - 22, y + size - 22, 22);
        x += size + gap;
    }
    x += 16;
    for (let w = 0; w < (game.hasGun ? 2 : 1); w++) {
        if (game.holding === w)
            Draw.rectangleRounded(x - 3, y - 3, size + 6, size + 6, 6, 0, Color.make(250, 210, 120, 255));
        Menu.icon(19 + w, x, y, size, game.holding === w ? -1 : Color.make(160, 160, 160, 255));
        x += size + gap;
    }
}

/** Once the screen has been touched: the stick where a finger holds it, the pause button, and the switch button once she has both weapons. */
function touchControls() {
    if (!touched) return;
    const b = touchButtons();
    const right = visible.x + visible.z;
    const bx = right - b.size - b.margin;
    Menu.drawButton("II", bx, b.pauseY, b.size, b.size, Action.isDown("touch_pause") ? Menu.PRESSED : Menu.NORMAL, 28);
    if (game.hasGun) {
        Menu.drawButton("", bx, b.switchY, b.size, b.size, Action.isDown("touch_switch") ? Menu.PRESSED : Menu.NORMAL);
        Menu.icon(game.holding === Game.SWORD ? 20 : 19, bx + 14, b.switchY + 12, b.size - 28);
    }
    for (const stick of ["stick_x", "stick2_x"]) {
        if (!Action.isStickHeld(stick)) continue;
        Action.getStickOrigin(stick, stickAt);
        Action.getStickKnob(stick, knobAt);
        Draw.circle(stickAt.x, stickAt.y, 70, Color.make(255, 255, 255, 50));
        Draw.circleLines(stickAt.x, stickAt.y, 70, 3, Color.make(255, 255, 255, 140));
        Draw.circle(knobAt.x, knobAt.y, 30, Color.make(255, 240, 220, 170));
    }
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
    // an autopilot run (wgf autopilot --web), when one was passed to the page
    ...(typeof globalThis.wgfAutopilot === "string" ? { wgfAutopilot: globalThis.wgfAutopilot } : {}),
});
attach(host);
const status = document.getElementById("status");
if (status) status.textContent = "";

Identity.setCompany("WhirlingGizmo"); // where the save is stored: <data>/WhirlingGizmo/Wardens
Identity.setProduct("Wardens");
Window.setTitle("Wardens");
Window.setResizable(true);
Window.setFlags(WindowFlag.MSAA);
// the design at least, the window filled: the HUD keeps to the window's edges. The window
// opens at the design's size natively; on the web the page sizes the canvas
Presentation.set(PresentationMode.EXPAND, WIDTH, HEIGHT);
App.enableEmitters();
App.enableGltf();
App.enableShadows();
App.run(init, tick, frame, null);
