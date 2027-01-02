// The feature test in JS: one application reaching every call of libwgf's public API through the
// JS binding's typed layer, every component in a scene file with them, section by section, with its
// checks and its messages.
// It runs under node on the headless web host (node.js) and in a page on the full host
// (main.js). Each section is a group of calls with what it can check where the answer is the
// same everywhere. A call whose answer is the platform's (a window's position headless, a pad
// that isn't there) is made and its answer left alone. The host is counted (reach.js), and
// the run fails naming any call it never made (tools/check_features.py).
import * as layer from "./wgf-typed.js";
import * as raw from "./wgf.js";
import { counted, missing } from "./reach.js";

// the typed layer, its calls counted: those the binding works in JS too (reach.js)
const {
    Action, Actor, ActorDestroy, ActorKind, AlphaMode, App, Arcade2d, Arcade3d, Arcade3dShape, Asset, AssetCacheMode, AssetEnsureFlag, AssetTask, Audio, Behavior,
    BehaviorComponent, BlendSpace, Body2d, Body2dShape, Body2dType, Body3d, Body3dShape, Body3dType, Bounds, BoundsMode, Bus,
    Effect, EffectKind, FilterKind, Camera2d, Camera3d, Clip2d, Collide2d, Collide3d,
    Collider, ColliderShape, Color, ColorStock, Component, Cubemap, CubemapLayout, Debug, Document, Draw, DrawFill, Ease,
    Easing, Element, Emitter2d, Emitter3d, Environment, Fly, FlyMode, Follow, FollowMode, Font, FramePart, FrameStat, Fs, FsTask,
    FsTaskStatus, Gamepad, GamepadAxis, GamepadButton, GamepadStick, GamepadTrigger, Handle, Http, HttpTask, HttpTaskStatus, Identity, Image, Input, Joint2d, Joint2dType,
    InputState, Keyboard, KeyboardKey, Lifetime, Light, LightShadowFilter, LightType, LightVolume, Log, LogLevel, Loop, Material, MaterialShading, Mesh,
    Model, Motion, Mouse, MouseButton, MouseCursor, Navmesh, Net, NetEventType, NetListener, NetSession, NetSessionKind, NetStat,
    Physics2d, Physics3d, PlayState, Pointer, Prefab, Presentation,
    Outline, PresentationMode, Probe, Rng, Render, Replay, Resource, ResourceStatus, Scene, SceneFile, Shader, ShadowShape, Shape2d,
    Shape2dKind, Shape3d, Shape3dKind, Sheet, SheetDirection, Sound, Spline, SplineKind, Sprite, SpriteBatch,
    SpriteFacing, Stage, Layer2d, Layer3d, Layer3dChangeFlag, Layer3dTonemap, Text, TextBuffer, TextHalign, TextValign, Texture, TextureFilter,
    TextureRead, TextureReadStatus, TextureWrap, Tilemap, TilemapFlip, TilemapLayer, TilemapLayerKind,
    TilemapOrientation, TilemapPropertyType, TilemapShape, TilemapTerrainKind, Tilt, TiltStatus, Time, Touch, Trail3d,
    Decal3d, DecalMode, Layer3dLighting,
    Transition, Trig, Tween, Ui, UiAlign, UiColor, UiDirection, UiFill, UiFrom, UiPart, UiPatch, UiSizing, UiState,
    UiValue, UiWidget, Vehicle, VehicleDrive, Version, Voice, Websocket, WebsocketStatus, Webtransport, WebtransportStatus, Window, WindowFlag, WindowOrientation, World, attach,
    getHeldObjectCount,
} = counted(layer);

// The scene file's rocks: counted as created, and as they meet a collider, each seeing its actor and
// the other as the typed layer's objects.
let rocksMade = 0;
let rockHits = 0;

class Rock extends Behavior {
    onCreate() {
        if (this.actor instanceof Actor && Behavior.of(this.actor, "Rock") === this
            && Behavior.of(this.actor.handle, "Rock") === this) rocksMade++;
    }

    onTriggerEnter(other, layer) {
        if (other instanceof Actor && other !== this.actor) rockHits++;
    }
}

// Two of these, one on a disabled actor: that one isn't ticked.
const ticked = { on: 0, off: 0 };

class Ticker extends Behavior {
    onTick(dt) {
        ticked[this.actor.getName()]++;
    }
}

// The title scene: counted as it comes to the top and leaves it.
let titleEntered = 0;
let titleExited = 0;

class Title extends Behavior {
    onSceneEnter(from) {
        if (from === null || from instanceof Actor) titleEntered++;
    }

    onSceneExit(to) {
        if (to === null || to instanceof Actor) titleExited++;
    }
}

let failures = 0;
let frames = 0;
let assetsHost = "../assets";
let behaviorsRunning = false; // whether a behavior was registered
let world = null;
let hud = null;
let camera = null;
let tiles = null;
let car = null; // a section type starts as none, as a handle does
let robot = null; // a skinned, animated glTF file's root
let gems = null; // an atlas, TexturePacker's hash
let uiIcon = null; // a view of tiles: one of its cells, the UI's picture
let uiTarget = null; // a render target with a UI of its own
let island = null; // a Tiled map, gfx-tilemap's
let font = null;
let pixelFont = null; // a bitmap font, a BMFont's .fnt and its page
let picture = null; // an image on the CPU, loaded from a file
let checks = null; // an image made in code
let checksTexture = null; // a texture made from it
let tilesRead = null; // a texture loaded from a file, read back
let menu = null;
let menuDone = false;
let click = null;
let music = null;
let voice = null;
let sceneFile = null;
let pauseScene = null;
let spawned = false;
let tasks = [];
let fetched = null; // an HTTP request, in a browser
let refused = null; // a WebSocket to a host that ends it, CLOSED between frames, under node as in a browser: under
// node the runner's host that ends every connection (node.js), in a browser the page's own, which isn't a WebSocket's;
// never the machine's network, where a port may not refuse and a lookup may hang (CI's did both)
let refusedBy = 0; // when it's given up on (Date.now's): a time, not a count of frames
// the echo server's addresses (libwgf/net/echo/wgf_net_echo.c, wgf-echo, which tools/check_features.py starts): node.js's under node,
// the page's query in a browser; none where it isn't built. Its WebSocket and WebTransport, driven a frame at a time.
const echoAt = globalThis.wgfFeatureEcho
    ?? (typeof location !== "undefined" ? Object.fromEntries(new URLSearchParams(location.search)) : {});
const echo = {"ws": null, "wt": null, "by": 0, "wsSent": false, "wtSent": false, "wtClosing": false,
    "wsGot": [], "wtMessages": [], "wtDatagrams": []};

function echoStep() {
    const ws = echo["ws"], wt = echo["wt"];
    if (ws && ws.getStatus() === WebsocketStatus.OPEN && !echo["wsSent"]) {
        echo["wsSent"] = ws.sendText("h\u00e9llo") && ws.sendData(new Uint8Array([1, 2, 3])) && ws.sendText("close");
    }
    while (ws && ws.popMessage()) echo["wsGot"].push(ws.isText() ? ws.getText() : Array.from(ws.getData()));
    if (wt && wt.getStatus() === WebtransportStatus.OPEN && !echo["wtSent"]) {
        const big = new Uint8Array(300).map((_, i) => i & 255);
        echo["wtSent"] = wt.sendMessage(new TextEncoder().encode("hi")) && wt.sendMessage(big)
            && wt.sendDatagram(new Uint8Array([9, 8, 7]));
        echo["wtRtt"] = wt.getStat(NetStat.RTT); // the browser's getStats, refreshed every half second: the number is the browser's
    }
    while (wt && wt.popMessage()) echo["wtMessages"].push(Array.from(wt.getData()));
    while (wt && wt.popDatagram()) echo["wtDatagrams"].push(Array.from(wt.getData()));
    if (wt && !echo["wtClosing"] && echo["wtMessages"].length === 2 && echo["wtDatagrams"].length >= 1) {
        echo["wtClosing"] = wt.sendDatagram(new TextEncoder().encode("close")); // the server ends it with 7 and "bye"
    }
}

function echoDone() {
    return Date.now() > echo["by"] || ((!echo["ws"] || echo["ws"].getStatus() === WebsocketStatus.CLOSED)
        && (!echo["wt"] || echo["wt"].getStatus() === WebtransportStatus.CLOSED));
}

function echoChecks() {
    const ws = echo["ws"], wt = echo["wt"];
    if (ws) {
        const got = JSON.stringify(echo["wsGot"]);
        expect(got === JSON.stringify(["h\u00e9llo", [1, 2, 3]]) && ws.getStatus() === WebsocketStatus.CLOSED
            && ws.getCloseCode() === 4000 && ws.getCloseReason() === "bye" && ws.destroy(),
            `a WebSocket to the echo server: text and bytes back, then its close (${got}, ${ws.getStatus()}, `
            + `${ws.getCloseCode()} "${ws.getCloseReason()}")`);
    }
    if (wt) {
        const messages = echo["wtMessages"], datagrams = JSON.stringify(echo["wtDatagrams"]);
        expect(messages.length === 2 && new TextDecoder().decode(new Uint8Array(messages[0])) === "hi"
            && messages[1].length === 300 && messages[1][299] === 299 % 256 && datagrams.startsWith("[[9,8,7]")
            && wt.getStatus() === WebtransportStatus.CLOSED && wt.getCloseCode() === 7 && wt.getCloseReason() === "bye"
            && wt.destroy(),
            `a WebTransport session to the echo server: messages and a datagram back, then its close (`
            + `${messages.length} messages, datagrams ${datagrams}, ${wt.getStatus()}, ${wt.getCloseCode()} `
            + `"${wt.getCloseReason()}")`);
    }
}
let ensure = null;
let group = null;
let ping = null;
let fieldText = null; // the UI's text fields' buffers, made at the first frame
let secretText = null;
let reported = false;

function expect(ok, what) {
    if (!ok) {
        failures++;
        Log.message(LogLevel.ERROR, `FAIL: ${what}`);
    }
}

function near(a, b) {
    return Math.abs(a - b) < 1e-3;
}

/** `n` zeros, an array for a call to fill. */
function zeros(n) {
    return new Array(n).fill(0);
}

/** Whether two byte arrays contain the same bytes. */
function sameBytes(a, b) {
    if (a.length !== b.length) return false;
    for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) return false;
    return true;
}

/** The test on `host` (counted), its files at `assets`. */
export function run(host, assets) {
    attach(host);
    assetsHost = assets;
    Window.setTitle("feature-test");
    Window.setSize(640, 360);
    if (!App.run(init, tick, frame, shutdown))
        Log.message(LogLevel.ERROR, "feature test: the run was refused");
}

// ---- init: everything that doesn't require a frame ------------------------------------------

function init() {
    expect(!App.start(null, null, null, null) && !App.step() && !App.stop(),
        "a stepped run refused while a run goes on, and its step and stop without one");
    // the optional parts, each off until its enable: refused before it (an emitter here), enabled after
    expect(!App.isEmittersEnabled() && Emitter2d.create() === null, "an emitter before emitters are enabled: refused");
    expect(!App.isClipsEnabled() && Clip2d.create() === null, "a clip before clips are enabled: refused");
    expect(!App.isArcade2dEnabled() && App.enableArcade2d() && App.isArcade2dEnabled(), "arcade2d enabled");
    expect(!App.isArcade3dEnabled() && App.enableArcade3d() && App.isArcade3dEnabled(), "arcade3d enabled");
    expect(!App.isBitmapFontsEnabled() && App.enableBitmapFonts() && App.isBitmapFontsEnabled(), "bitmapFonts enabled");
    expect(!App.isCharactersEnabled() && App.enableCharacters() && App.isCharactersEnabled(), "characters enabled");
    expect(!App.isClipsEnabled() && App.enableClips() && App.isClipsEnabled(), "clips enabled");
    expect(!App.isEmittersEnabled() && App.enableEmitters() && App.isEmittersEnabled(), "emitters enabled");
    expect(!App.isDecalsEnabled() && Decal3d.create(null) === null, "a decal before decals are enabled: refused");
    expect(App.enableDecals() && App.isDecalsEnabled(), "decals enabled");
    expect(!App.isTrailsEnabled() && Trail3d.create() === null, "a trail before trails are enabled: refused");
    expect(App.enableTrails() && App.isTrailsEnabled(), "trails enabled");
    expect(!App.isEnvironmentsEnabled() && App.enableEnvironments() && App.isEnvironmentsEnabled(), "environments enabled");
    expect(!App.isGltfEnabled() && App.enableGltf() && App.isGltfEnabled(), "gltf enabled");
    expect(!App.isPhysics2dEnabled() && App.enablePhysics2d() && App.isPhysics2dEnabled(), "physics2d enabled");
    expect(!App.isPhysics3dEnabled() && App.enablePhysics3d() && App.isPhysics3dEnabled(), "physics3d enabled");
    expect(!App.isShadowsEnabled() && App.enableShadows() && App.isShadowsEnabled(), "shadows enabled");
    expect(!App.isVehiclesEnabled() && App.enableVehicles() && App.isVehiclesEnabled(), "vehicles enabled");
    typedLayer();
    core();
    collide2d();
    tweens();
    platform();
    network();
    assetsSection();
    audio();
    gfx();
    images();
    ecs();
    physics();
    physics2d();
}

/** The typed layer itself: one object a handle, of its kind's class; a facet kept; a number made
 * its object; and the objects of dead handles dropped. First, so each kind's handle below is new. */
function typedLayer() {
    const ship = Actor.create(), parent = Layer2d.create();
    expect(ship.setParent(parent) && ship.getParent() === parent && parent.getChild(0) === ship
        && Actor.from(ship.handle) === ship && Handle.from(ship.handle) === ship, "one object a handle");
    expect(parent instanceof Layer2d && parent instanceof Actor && parent instanceof Handle && !(ship instanceof Layer2d)
        && parent.getKindName() === "gfx.actor", "an actor's object of its kind's class");
    expect(ship.addComponent(Component.COLLIDER) && ship.collider === ship.collider && ship.collider.actor === ship
        && ship.collider.handle === ship.handle && ship.collider.setRadius(4) && near(ship.collider.getRadius(), 4),
        "a facet, made once and kept");
    expect(Actor.from(0) === null && Texture.from(0) === null && Handle.from(0) === null && parent.getChild(5) === null,
        "none is null");
    expect(`${ship}` === String(ship.handle) && `${ship}` !== `${parent}`, "an object in a string is its handle's number");
    // a handle the raw binding made, never seen by the typed layer: Handle.from makes it its kind's class
    // (mapping.HANDLE_KIND_NAMES), and so does an actor's kind
    const texture = raw.wgf_texture_create_blank(1, 1);
    const sound = raw.wgf_sound_create_from_samples([0, 0], 1, 44100);
    const made = [
        [texture, Texture], [raw.wgf_rng_create(1), Rng], [raw.wgf_mesh_create_cube(1, 1, 1), Mesh],
        [raw.wgf_material_create(raw.WGF_MATERIAL_SHADING_UNLIT), Material], [raw.wgf_text_buffer_create_text("a"), TextBuffer],
        [raw.wgf_image_create_color(1, 1, Color.RED), Image], [raw.wgf_tween_create(0, 1, 1, Easing.LINEAR), Tween],
        [raw.wgf_bus_create(raw.wgf_bus_get_master()), Bus], [sound, Sound],
        [raw.wgf_sound_create_streamed("music/a_hero_is_born.mp3"), Sound], [raw.wgf_voice_create(sound), Voice],
        [raw.wgf_scene_file_create("scenes/field.scene"), SceneFile], [raw.wgf_fs_exists("feature"), FsTask],
        [raw.wgf_asset_create_group(), AssetTask], [raw.wgf_texture_read(texture), TextureRead],
        [raw.wgf_font_create("fonts/JetBrainsMono/JetBrainsMono-Regular.ttf"), Font],
        [raw.wgf_tilemap_create("maps/island.tmj"), Tilemap], [raw.wgf_cubemap_create("textures/skybox.png", 0), Cubemap],
        [raw.wgf_environment_create("textures/tiles.png"), Environment], [raw.wgf_sheet_create_grid(texture, 1, 1, 0, 0, 0), Sheet],
        [raw.wgf_sprite_create(texture), Sprite], [raw.wgf_camera3d_create(), Camera3d], [raw.wgf_actor_create(), Actor],
    ];
    expect(made.every(([handle, Type]) => handle !== 0 && Handle.from(handle) instanceof Type
        && Handle.from(handle) === Type.from(handle) && Handle.from(handle).handle === handle),
        "a handle of every kind its kind's class: " + made.filter(([handle, Type]) => !(Handle.from(handle) instanceof Type))
            .map(([handle]) => raw.wgf_handle_get_kind_name(handle)).join(", "));
    for (const [handle] of made) {
        const object = Handle.from(handle);
        if (object instanceof Actor) object.destroy(ActorDestroy.DESTROY_CHILDREN);
        else if (typeof object.destroy === "function") object.destroy();
        else Resource.release(object);
    }
    // the objects of dead handles: dropped as they are destroyed through the layer, else by a sweep
    const start = getHeldObjectCount();
    const crowd = Actor.create();
    for (let i = 0; i < 2000; i++) Actor.create().setParent(crowd);
    const held = getHeldObjectCount();
    crowd.destroy(ActorDestroy.DESTROY_CHILDREN); // its children's objects wait for a sweep
    const more = [];
    let last = getHeldObjectCount(), swept = false;
    for (let i = 0; i < 20000 && !swept; i++) {
        more.push(Actor.create());
        const now = getHeldObjectCount();
        swept = now < last;
        last = now;
    }
    for (const actor of more) actor.destroy(ActorDestroy.DESTROY_CHILDREN);
    expect(held > 2000 && swept && last < 100 && getHeldObjectCount() <= start, "dead handles' objects dropped");
    parent.destroy(ActorDestroy.DESTROY_CHILDREN);
}

function collide2d() {
    const hit = zeros(6);
    const out = zeros(6);
    const square = [0, 0, 10, 0, 10, 10, 0, 10];
    const shifted = [8, 2, 18, 2, 18, 12, 8, 12];
    expect(Collide2d.rectRect(0, 0, 10, 10, 8, 2, 10, 10, hit) && near(hit[2], 2), "rectangles overlapping");
    expect(Collide2d.circleCircle(0, 0, 5, 8, 0, 5, hit) && Collide2d.circleRect(5, -2, 3, 0, 0, 10, 10, hit)
        && Collide2d.circleSegment(5, 1, 2, 0, 0, 10, 0, hit) && Collide2d.circlePolygon(5, 12, 3, square, hit)
        && Collide2d.polygonPolygon(square, shifted, hit), "circles and polygons overlapping");
    expect(Collide2d.pointInRect(1, 1, 0, 0, 10, 10) && Collide2d.pointInCircle(1, 1, 0, 0, 2)
        && Collide2d.pointInTriangle(2, 1, 0, 0, 10, 0, 0, 10) && Collide2d.pointInPolygon(5, 5, square), "points in shapes");
    expect(Collide2d.segmentSegment(0, 5, 10, 5, 4, 0, 4, 10, hit) && near(hit[5], 0.4), "segments crossing");
    { // 3D shapes and rays, and splines
        const hit3 = zeros(8);
        expect(Collide3d.pointInBox(1, 1, 1, 0, 0, 0, 2, 2, 2) && Collide3d.pointInSphere(0, 0.5, 0, 0, 0, 0, 1)
            && Collide3d.boxBox(0, 0, 0, 2, 2, 2, 1, 0, 0, 3, 2, 2, hit3) && Collide3d.sphereSphere(0, 0, 0, 1, 1.5, 0, 0, 1, hit3)
            && Collide3d.sphereBox(0, 2.5, 0, 1, -1, -1, -1, 1, 2, 1, hit3), "3D points and overlaps");
        expect(Collide3d.raySphere(-5, 0, 0, 1, 0, 0, 0, 0, 0, 1, hit3) && near(hit3[7], 4)
            && Collide3d.rayBox(0, 5, 0, 0, -1, 0, -1, -1, -1, 1, 1, 1, hit3)
            && Collide3d.rayTriangle(1, 1, 0, 0, 0, 1, [0, 0, 5, 4, 0, 5, 0, 4, 5], hit3) && near(hit3[7], 5), "rays");
        expect(Collide3d.sweepBoxBox(0, 0, 0, 1, 1, 1, 4, 0, 0, 3, 0, 0, 4, 1, 1, hit3) && near(hit3[7], 0.5)
            && Collide3d.sweepSphereSphere(0, 0, 0, 1, 0, 0, 10, 0, 0, 5, 1, hit3) && near(hit3[7], 0.3), "3D sweeps");
        const out3 = zeros(9);
        expect(Collide3d.moveBoxes(0, 0.5, 0, 1, 1.5, 1, 0, -2, 0, [-10, -1, -10, 10, 0, 10], out3) && near(out3[1], 0)
            && out3[5] === 1, "a box moved onto a floor");
        expect(Collide3d.moveCells(0.25, 1.5, 0.25, 0.75, 2.5, 0.75, 0, -3, 0, 1, [1, 1, 1, 1], 2, 2, out3)
            && near(out3[1], 1) && out3[5] === 1, "a box moved onto a level of cells");
        const path = [0, 0, 5, 10, 10, 0];
        expect(Spline.getSegmentCount(SplineKind.BEZIER_QUADRATIC, path) === 1
            && near(Spline.getPoint(SplineKind.BEZIER_QUADRATIC, path, 0.5).y, 5), "a spline's point");
    }
    expect(Collide2d.rayRect(-10, 5, 20, 0, 0, 0, 10, 10, hit) && Collide2d.rayCircle(-10, 0, 20, 0, 0, 0, 2, hit)
        && Collide2d.sweepRectRect(-20, 0, 10, 10, 20, 0, 0, 0, 10, 10, hit)
        && Collide2d.sweepCircleCircle(-10, 0, 1, 20, 0, 0, 0, 1, hit), "rays and sweeps");
    expect(Collide2d.moveRects(10, 80, 16, 16, 0, 10, [0, 100, 200, 10], out) && near(out[1], 84) && out[5] === 1,
        "moved onto a floor");
    const cells = Array.from({ length: 20 }, (_, i) => (i >= 10 ? 1 : 0));
    expect(Collide2d.moveCells(20, -10, 16, 16, 0, 40, 16, cells, 10, out) && near(out[1], 0) && out[5] === 1,
        "moved onto a row of cells");
}

function tweens() {
    expect(near(Easing.apply(Easing.QUAD_IN, 0.5), 0.25) && near(Easing.apply(Easing.BOUNCE_OUT, 1), 1), "easing");
    const number = Tween.create(0, 10, 1, Easing.LINEAR);
    expect(number.setDelay(0.1) && near(number.getDelay(), 0.1) && number.setRepeat(1)
        && number.getRepeat() === 1 && number.setYoyo(true) && number.isYoyo()
        && number.setPaused(true) && number.isPaused() && number.setPaused(false),
        "a number's tween, its delay, repeat, yoyo, and pause");
    expect(number.setSuspendable(false) && !number.isSuspendable() && number.setSuspendable(true),
        "a number's tween not suspendable, through the game's suspension");
    number.getValue();
    number.destroy();
    const mover = Actor.create();
    const moving = Tween.move(mover, 1, 2, 3, 0.5, Easing.SINE_OUT);
    const turning = Tween.rotate(mover, 0, 1, 0, 0.5, Easing.BACK_OUT);
    const growing = Tween.scale(mover, 2, 2, 2, 0.5, Easing.ELASTIC_OUT);
    expect(moving.isAlive() && turning.isAlive() && growing.isAlive(), "an actor moved, turned, and scaled");
    const drawn = Texture.createBlank(2, 2);
    const pixels = new Uint8Array(16).fill(255);
    expect(drawn.getWidth() === 2 && drawn.write(pixels) && !drawn.write(pixels),
        "a texture made in code, written once a frame");
    expect(Render.getPlaceholder() === null && Render.setPlaceholder(drawn) && Render.getPlaceholder()?.handle === drawn.handle
        && Render.setPlaceholder(null) && Render.getPlaceholder() === null,
        "the placeholder set, read, and returned to the built-in checker");
    const box = Mesh.createCube(2, 4, 6), boxed = Model.create(box);
    expect(near(box.getBoundsMax().z, 3) && near(box.getBoundsMin().y, -2) && near(boxed.getBoundsMax().y, 2)
        && near(boxed.getBoundsMin().x, -1), "a mesh's and a model's bounds");
    boxed.destroy(ActorDestroy.DESTROY_CHILDREN);
    mover.destroy(ActorDestroy.DESTROY_CHILDREN);
}

function core() {
    expect(Version.get() !== "" && Version.getMajor() >= 0 && Version.getMinor() >= 0 && Version.getPatch() >= 0,
        "the version");
    Log.setLevel(LogLevel.INFO);
    expect(Log.getLevel() === LogLevel.INFO, "the log level");
    expect(Log.setHistory(4) && Log.getHistory() === 4, "log lines retained");
    Log.message(LogLevel.WARN, "kept for the game");
    expect(Log.getHistoryCount() === 1 && Log.getHistoryLine(0) === "kept for the game"
        && Log.getHistoryLevel(0) === LogLevel.WARN, "a line retained, read back");
    Log.clearHistory();
    Log.setHistory(0);
    Log.message(LogLevel.INFO, "feature-test begins");
    Log.messageSource(LogLevel.DEBUG, "feature.js", 1, "a line at its source, below the level shown");
    expect(Identity.setCompany("Whirling Gizmo") && Identity.getCompany() === "Whirling Gizmo", "the company");
    expect(Identity.setProduct("feature-test") && Identity.getProduct() === "feature-test", "the product");
    const global = Rng.getGlobal();
    expect(global !== null && !global.destroy(), "the global generator, not destroyed");
    global.setSeed(7);
    expect(global.getSeed() === 7, "the seed");
    const f = global.nextFloat(), r = global.nextRange(2, 3), i = global.nextInt(1, 6);
    expect(f >= 0 && f < 1 && r >= 2 && r <= 3 && i >= 1 && i <= 6, "random numbers in range");
    const deck = [1, 2, 3, 4];
    expect(global.shuffle(deck) === 4, "a shuffle");
    const own = Rng.create(5);
    expect(own.getSeed() === 5 && own.setSeed(6) && own.nextFloat() < 1
        && own.nextRange(2, 3) >= 2 && own.nextInt(1, 6) >= 1 && own.shuffle(deck) === 4,
        "a game's own generator");
    expect(own.destroy(), "a generator destroyed");
    const hued = Color.makeHsv(120, 1, 1, 255);
    expect(near(Color.getHue(hued), 120) && near(Color.getSaturation(hued), 1) && near(Color.getValue(hued), 1)
        && Color.brighten(hued, 0.5) !== hued && Color.multiply(hued, Color.get(ColorStock.WHITE)) === hued, "color math");
    expect(Color.RED === Color.get(ColorStock.RED) && Color.WHITE === Color.get(ColorStock.WHITE)
        && Log.FORMAT_MAX === 2048, "a header's constants");
    expect(!App.hasOption("wgf-feature-missing") && App.getOption("wgf-feature-missing") === ""
        && App.getOptionInt("wgf-feature-missing", 3) === 3 && App.getOptionFloat("wgf-feature-missing", 1.5) === 1.5,
        "an option not given");
    expect(Time.getSeconds() >= 0, "the time");
    expect(Probe.setValue("feature.answer", 42) && Probe.hasValue("feature.answer") && Probe.getValue("feature.answer") === 42,
        "a probe");
    expect(Probe.getCount() >= 1 && Probe.getName(0) !== "", "the probes listed");
    expect(Probe.setText("feature.screen", "title") && Probe.getText("feature.screen") === "title"
        && Probe.getText("feature.answer") === "", "a text probe");
    // the root is the application's directory, or "" (the working directory) where that can't be determined
    expect(Fs.setRoot(Fs.getRoot()), "the storage's root, set to itself");
    tasks.push(Fs.mkdir("feature"));
    tasks.push(Fs.list("feature"));
    tasks.push(Fs.write("feature/a.txt", new TextEncoder().encode("feature")));
    expect(Resource.setLoadBudget(4) && near(Resource.getLoadBudget(), 4), "the load budget");
    expect(Resource.getPendingCount() >= 0 && Resource.getFailedCount() >= 0, "how many are loading, and FAILED");
}

function platform() {
    expect(Window.getTitle() === "feature-test", "the title");
    Window.getSize();
    Window.requestFullscreen(false);
    Window.isFullscreen();
    Window.canFullscreen();
    Window.setPosition(10, 10);
    Window.getPosition();
    const monitors = Window.getMonitorCount();
    Window.setMonitor(0);
    Window.getMonitor();
    Window.getMonitorWidth(0);
    Window.getMonitorHeight(0);
    Window.getMonitorX(0);
    Window.getMonitorY(0);
    Window.getMonitorName(0);
    expect(monitors >= 0, "the monitors");
    Window.setVisible(true);
    Window.isVisible();
    Window.setResizable(true);
    Window.isResizable();
    Window.setDecorated(true);
    Window.isDecorated();
    Window.isFocused();
    Window.isResized();
    expect(Window.setIcon(new Uint8Array(16 * 16 * 4), 16, 16), "a window icon");
    Window.setFlags(WindowFlag.NONE);
    Window.getFlags();
    Window.isTransparent();
    expect(Window.getMaxDpiScale() === 0 && !Window.setMaxDpiScale(2), "no limit of the density, nor one once open");
    Window.isVsync();
    Window.isMsaa();
    Window.getMsaaSamples();
    Loop.setTickRate(60);
    expect(Loop.getTickRate() === 60 && near(Loop.getTickDeltaTime(), 1 / 60), "the tick rate");
    Loop.setTimeScale(1);
    expect(Loop.getTimeScale() === 1, "the time scale");
    Loop.setTargetFps(0);
    expect(Loop.getTargetFps() === 0, "no target fps");
    Loop.setSuspendUnfocused(true);
    expect(Loop.isSuspendUnfocused(), "suspended while unfocused");
    Loop.setSuspendUnfocused(false);
    Loop.setSuspended(true);
    expect(Loop.isSuspended(), "the game suspended");
    Loop.setSuspended(false);
    expect(!Loop.isSuspended() && Loop.getTime() >= 0 && Loop.getDeltaTime() >= 0, "resumed; the game's time");
    expect(!Loop.isSuspendedNow() || !Presentation.isOrientationCorrect(), "not suspended now, but by a turn");
    expect(Loop.isTickWhileSuspended() === behaviorsRunning, "ticked while suspended once a behavior is registered");
    Gamepad.setDeadzone(0.2);
    expect(near(Gamepad.getDeadzone(), 0.2), "the dead zone");
    expect(Gamepad.getAxis(0, GamepadAxis.LEFT_X) === 0, "no pad, no axis");
    expect(Action.bindKeys("steer", KeyboardKey.LEFT, KeyboardKey.RIGHT) && Action.bindKey("fire", KeyboardKey.SPACE)
        && Action.bindPadButton("fire", GamepadButton.SOUTH) && Action.bindPadAxis("steer", GamepadAxis.LEFT_X, 0, 0)
        && Action.bindTouch("fire", 0, 0, 100, 100)
        && Action.bindPadButtons("steer", GamepadButton.DPAD_LEFT, GamepadButton.DPAD_RIGHT), "input actions bound");
    expect(Action.getCount() >= 2 && Action.getName(0) === "steer" && Action.getBindingCount("steer") === 3
        && Action.getBindingText("steer", 0) === "Left / Right", "listed");
    expect(Action.getAxis("steer") === 0 && Action.getValue("fire") === 0 && Action.getState("fire") === InputState.UP
        && !Action.isDown("fire") && !Action.isPressed("fire") && !Action.isReleased("fire"), "read, at rest");
    expect(Action.clear("fire") && Action.getBindingCount("fire") === 0, "cleared");
    expect(Action.bindTouchStick("move_x", "move_y", 0, 0, 400, 600, 60) && !Action.isStickHeld("move_x")
        && Action.getStickOrigin("move_x").x === 0 && Action.getStickKnob("move_x").y === 0, "an on-screen stick, not held");
    Touch.setMouseEmulated(true);
    expect(Touch.isMouseEmulated(), "touch drives the mouse");
    Touch.setFromMouse(true);
    expect(Touch.isFromMouse(), "the mouse's left button a finger");
    Touch.setFromMouse(false);
    const tilted = Tilt.request(true);
    expect(tilted ? Tilt.getStatus() !== TiltStatus.OFF : Tilt.getStatus() === TiltStatus.UNAVAILABLE
        || Tilt.getStatus() === TiltStatus.NEEDS_HTTPS, "the tilt requested");
    Tilt.setRange(45);
    expect(Tilt.getRange() === 45 && Tilt.getX() === 0 && Tilt.getY() === 0 && !Tilt.isReady() && !Tilt.isCalibrating(),
        "no reading yet, a range");
    Tilt.calibrate();
    expect(Tilt.request(false) && Tilt.getStatus() === TiltStatus.OFF, "the tilt stopped");
    Mouse.requestLock(false);
    expect(!Mouse.isLocked(), "the mouse free");
    Mouse.setCursorVisible(true);
    Mouse.isCursorVisible();
    Input.setPointerCaptured(false);
    expect(!Input.isPointerCaptured(), "the pointer the game's");
    Input.setKeyboardCaptured(false);
    expect(!Input.isKeyboardCaptured(), "the keyboard the game's");
}

// The assets section: named apart from the `assets` that run() is passed.
function assetsSection() {
    expect(Asset.setHost(assetsHost) && Asset.getHost() !== "", "the asset host (beside the application)");
    Log.message(LogLevel.INFO, "feature-test assets from " + Asset.getHost());
    expect(Asset.enableReload() && Asset.isReloadEnabled(), "reload enabled");
    expect(SceneFile.enableReload() && SceneFile.isReloadEnabled(), "scene reload enabled");
    expect(Asset.reload("nothing/made/from.png") === 0, "a reload of a path that wasn't loaded: none");
    expect(!Asset.canReload("nothing/made/from.png"), "a path that wasn't loaded can't load again");
    Asset.setCacheDir("feature-cache");
    Asset.getCacheDir();
    Asset.setFetching(false);
    expect(!Asset.isFetching(), "fetching off");
    Asset.setFetchByApplication(false); // refused on the web, where the browser downloads
    expect(!Asset.isFetchByApplication(), "libwgf downloads, not the application");
    // the web's fetch doesn't have a timeout of its own: there the call doesn't store anything, and reports it
    const timed = Asset.setFetchTimeout(10);
    expect(timed ? near(Asset.getFetchTimeout(), 10) : Asset.getFetchTimeout() >= 0, "the fetch timeout");
    Asset.setCacheMode(AssetCacheMode.REVALIDATE);
    Asset.getCacheMode();
    Asset.setManifest("");
    Asset.getManifest();
    expect(Asset.addRedirect("old/", "textures/"), "a redirect");
    Asset.clearRedirects();
    ensure = Asset.ensure("textures/tiles.png", null, AssetEnsureFlag.NONE);
    group = Asset.createGroup();
    expect(Asset.addToGroup(group, Asset.ensure("sounds/click_004.ogg", null, 0)), "a group");
    ping = Asset.ping(assetsHost, 1000);
    // an application that didn't request it doesn't fetch anything natively: a task of its own is read then
    const request = Asset.fetchNext();
    const fetched = request ?? ensure;
    fetched.getUrl();
    fetched.getDest();
    fetched.isPing();
    Asset.fetchDone(request, false);
    Asset.evict("nothing/here.png");
    Asset.clearCache();
    // a text buffer: made in code, and loaded from a file (read as text, whatever it contains)
    const chat = TextBuffer.createText("hello");
    const version = chat.getVersion();
    expect(chat.append(", world") && chat.getText() === "hello, world" && chat.getLength() === 12
        && chat.getVersion() !== version, "a text buffer, added to");
    expect(chat.setText("") && chat.getText() === "" && TextBuffer.from(0) === null,
        "a text buffer, emptied; none reads \"\"");
    Resource.release(chat);
    const file = TextBuffer.create("scenes/field.scene");
    file.getText();
    Resource.release(file);
}

function audio() {
    expect(Audio.setVolume(0.5) && near(Audio.getVolume(), 0.5), "the master volume");
    Audio.setPaused(false);
    expect(!Audio.isPaused(), "audio playing");
    Audio.isBlocked(); // a browser's, until its page's first input
    click = Sound.create("sounds/click_004.ogg");
    music = Sound.createStreamed("music/a_hero_is_born.mp3");
    expect(click.addSegment("start", 0, 0.05), "a segment");
    voice = Voice.create(click);
    expect(voice.setSound(click) && voice.getSound() === click, "a voice's sound");
    expect(voice.setLoop(false) && !voice.isLoop(), "not looping");
    expect(voice.setVolume(0.8) && near(voice.getVolume(), 0.8), "a voice's volume");
    expect(voice.setPitch(1.25) && near(voice.getPitch(), 1.25), "its pitch");
    expect(voice.setPan(-0.5) && near(voice.getPan(), -0.5), "its pan");
    expect(voice.setSegment("start") && voice.getSegment() === "start", "its segment");
    voice.setPlaybackPosition(0);
    voice.getPlaybackPosition();
    expect(voice.play(), "played");
    voice.getState();
    voice.pause();
    voice.resume();
    expect(click.setPolyphony(3) && click.getPolyphony() === 3, "a sound's polyphony");
    expect(click.play(0.5, 1, 0) && !music.play(1, 1, 0), "a sound played once; a streamed one refused");
    const tone = Sound.createFromSamples(Array.from({ length: 4410 }, (_, i) => 0.25 * Math.sin(i * 0.0627)), 1, 44100);
    expect(Resource.getStatus(tone) === ResourceStatus.READY && near(tone.getDuration(), 0.1) && tone.play(0.2, 1, 0),
        "a sound made from samples, READY at once and played");
    Resource.release(tone);
    const master = Bus.getMaster(), effects = Bus.getEffects();
    expect(Bus.getMusic().getParent() === master && effects.getParent() === master, "the buses that always exist");
    const ui = Bus.create(effects);
    expect(ui.setVolume(0.5) && near(ui.getVolume(), 0.5) && near(ui.getHeardVolume(), 0.5), "a bus's volume, heard");
    expect(ui.setMuted(true) && ui.isMuted() && ui.getHeardVolume() === 0 && ui.setMuted(false), "muted");
    expect(ui.fade(0, 0.5) && ui.isFading(), "a fade");
    expect(voice.setBus(ui) && voice.getBus() === ui && click.setBus(ui) && click.getBus() === ui,
        "a voice's and a sound's bus");
    expect(voice.setSuspendable(false) && !voice.isSuspendable() && voice.setSuspendable(true)
        && click.setSuspendable(false) && !click.isSuspendable() && click.setSuspendable(true),
        "a voice and a sound not suspendable, through the game's suspension");
    const filter = Effect.createFilter(ui, FilterKind.HIGH_PASS);
    const echo = Effect.createDelay(ui), room = Effect.createReverb(ui);
    expect(filter.getKind() === EffectKind.FILTER && filter.getBus() === ui
        && filter.getFilterKind() === FilterKind.HIGH_PASS && filter.setFilterKind(FilterKind.LOW_PASS)
        && filter.setCutoff(800) && near(filter.getCutoff(), 800)
        && filter.setResonance(2) && near(filter.getResonance(), 2) && filter.setEnabled(false) && !filter.isEnabled(),
        "a bus's filter");
    expect(echo.setDelayTime(0.1) && near(echo.getDelayTime(), 0.1) && echo.setFeedback(0.3)
        && near(echo.getFeedback(), 0.3) && echo.setMix(0.4) && near(echo.getMix(), 0.4) && !echo.setCutoff(100),
        "a bus's delay");
    expect(room.setRoomSize(0.8) && near(room.getRoomSize(), 0.8) && room.setDamping(0.2)
        && near(room.getDamping(), 0.2), "a bus's reverb");
    echo.destroy();
    expect(echo.getKind() === EffectKind.NONE, "an effect destroyed");
    ui.destroy();
    expect(voice.getBus() === effects && click.getBus() === effects, "its bus gone: back to its parent");
    expect(filter.getKind() === EffectKind.NONE && room.getBus() === null, "and its effects with it");
    expect(voice.setSpatial(true) && voice.isSpatial() && voice.setPlace(1, 2, 3) && near(voice.getPlace().z, 3)
        && voice.setRange(2, 30) && near(voice.getRange().y, 30) && voice.setSpatial(false), "a spatial voice");
    expect(Audio.setListenerPosition(0, 1, 0) && near(Audio.getListenerPosition().y, 1) && Audio.setListenerFacing(0, 0, -1)
        && near(Audio.getListenerFacing().z, -1), "the listener");
    // a pushed voice: STOPPED, its queue isn't consumed, so its fill is the same everywhere
    const pushed = Voice.createPushed(22050, 2, 100);
    expect(pushed !== null && pushed.push([0.5, -0.5, 0.25, -0.25]) === 2 && pushed.pushInt16([16384, -16384]) === 1
        && pushed.getQueued() === 3 && pushed.getRoom() === 97 && pushed.getUnderruns() === 0, "a pushed voice's queue");
    expect(pushed.push([0.5]) === 0 && Voice.createPushed(22050, 3, 100) === null, "part of a frame, and three channels, refused");
    expect(pushed.play() && pushed.stop() && pushed.getQueued() === 0, "played, and stopped: its queue emptied");
    pushed.destroy();
}

let camera3d = null;
let camera3dMade = false;

let layer3d = 0;

/** A layer, its lights, and its models. */
function makeLayer() {
    layer3d = Layer3d.create();
    expect(layer3d.setCamera(camera3d) && layer3d.getCamera() === camera3d, "a layer's camera");
    expect(layer3d.setAmbient(Color.get(ColorStock.WHITE), 0.2) && layer3d.getAmbientColor() === Color.get(ColorStock.WHITE)
        && Math.abs(layer3d.getAmbientIntensity() - 0.2) < 1e-6, "its ambient light");
    expect(layer3d.setTonemap(Layer3dTonemap.ACES, 0.5) && layer3d.getTonemap() === Layer3dTonemap.ACES
        && layer3d.getExposure() === 0.5 && layer3d.setTonemap(Layer3dTonemap.NEUTRAL, 0), "its tone mapping");
    expect(layer3d.getLighting() === Layer3dLighting.MODEL && layer3d.setLighting(Layer3dLighting.PIXEL)
        && layer3d.getLighting() === Layer3dLighting.PIXEL && layer3d.setLighting(Layer3dLighting.MODEL),
        "its models lit per model or per pixel");
    expect(layer3d.setCulling(false) && !layer3d.isCulling() && layer3d.setCulling(true), "its culling");
    expect(!layer3d.isDepthCleared() && layer3d.setDepthCleared(true) && layer3d.isDepthCleared()
        && layer3d.setDepthCleared(false), "its depth cleared before it draws");
    const sky = Environment.create("textures/tiles.png"); // any image is a panorama
    expect(sky !== null && layer3d.setEnvironment(sky, 0.5, 1) && layer3d.getEnvironment() === sky
        && layer3d.getEnvironmentIntensity() === 0.5 && layer3d.getEnvironmentRotation() === 1, "its environment");
    expect(layer3d.setBackground(sky, 0.25) && layer3d.getBackground() === sky
        && layer3d.getBackgroundBlur() === 0.25, "its background");
    Resource.release(sky); // the layer retains its own
    const decal = Decal3d.create(tiles);
    decal.setParent(layer3d);
    expect(decal.getKind() === ActorKind.DECAL3D && decal.getTexture() === tiles && decal.setSize(2, 0.5, 3)
        && near(decal.getSize().z, 3) && !decal.setSize(0, 1, 1) && decal.setTexture(null)
        && decal.getTexture() === null, "a decal, its picture, and its size");
    expect(decal.getTint() === Color.get(ColorStock.WHITE) && decal.setTint(Color.get(ColorStock.RED))
        && decal.getTint() === Color.get(ColorStock.RED) && decal.getRoughness() === -1 && decal.setRoughness(0.25)
        && decal.getRoughness() === 0.25 && decal.setNormalTexture(tiles) && decal.getNormalTexture() === tiles
        && decal.setEmissive(Color.get(ColorStock.BLUE), 2) && decal.getEmissiveIntensity() === 2
        && decal.getEmissiveColor() === Color.get(ColorStock.BLUE), "its color, its surface, and its light");
    expect(decal.getDecalMask() === -1 && decal.setDecalMask(~2) && decal.getDecalMask() === ~2
        && layer3d.getDecalMode() === DecalMode.FULL && layer3d.setDecalMode(DecalMode.SIMPLE)
        && layer3d.getDecalMode() === DecalMode.SIMPLE && layer3d.setDecalMode(DecalMode.FULL),
        "what it is laid on, and how");
    const trail = Trail3d.create();
    trail.setParent(layer3d);
    expect(trail.getKind() === ActorKind.TRAIL3D && !trail.isEmitting() && trail.setEdge(0, 0.25, 0, 0, 1.5, 0.5)
        && near(trail.getEdgeStart().y, 0.25) && near(trail.getEdgeEnd().z, 0.5) && !trail.setEdge(NaN, 0, 0, 0, 1, 0),
        "a trail, and its edge");
    expect(trail.setLife(0.5) && near(trail.getLife(), 0.5) && !trail.setLife(0)
        && trail.setColor(Color.get(ColorStock.RED), Color.make(0, 64, 112, 0))
        && trail.getStartColor() === Color.get(ColorStock.RED) && trail.getEndColor() === Color.make(0, 64, 112, 0),
        "its life and its colors");
    expect(trail.getAlphaMode() === AlphaMode.ADD && trail.setAlphaMode(AlphaMode.BLEND)
        && trail.getAlphaMode() === AlphaMode.BLEND && !trail.setAlphaMode(AlphaMode.MASK)
        && trail.setEmitting(true) && trail.isEmitting() && trail.clear(), "added or blended, emitting, cleared");
    trail.destroy(ActorDestroy.DESTROY_CHILDREN);
    const smoke = Emitter3d.create();
    smoke.setParent(layer3d);
    expect(smoke.setTexture(tiles) && smoke.getTexture() === tiles && smoke.setTexture(0),
        "an emitter3d's texture, and none");
    expect(smoke.setSourceRect(0, 0, 16, 16) && near(smoke.getSourceRect().z, 16), "its source");
    expect(smoke.setFrames(2, 2, 3, 12) && smoke.getFrameColumns() === 2 && smoke.getFrameRows() === 2
        && smoke.getFrameCount() === 3 && near(smoke.getFrameRate(), 12), "its flipbook");
    expect(smoke.skipTrail(), "its trail skipped");
    expect(smoke.setRate(30) && near(smoke.getRate(), 30), "its rate");
    expect(smoke.setEmitting(true) && smoke.isEmitting(), "emitting");
    expect(smoke.setMax(64) && smoke.getMax() === 64, "its max");
    expect(smoke.setLife(0.2, 0.5) && near(smoke.getLife().x, 0.2) && near(smoke.getLife().y, 0.5),
        "its life");
    expect(smoke.setSpawnBox(1, 2, 3) && near(smoke.getSpawnBox().z, 3), "its spawn box");
    expect(smoke.setSpawnEllipsoid(4, 2, 0) && near(smoke.getSpawnEllipsoid().y, 2), "its spawn ellipsoid");
    expect(smoke.setNormalVelocity(-3, 0.5) && near(smoke.getNormalVelocity().x, -3)
        && near(smoke.getNormalVelocity().y, 0.5) && smoke.setNormalVelocity(0, 0), "its normal velocity");
    expect(smoke.setVelocity(0, 5, 0, 0.5, 0.25) && near(smoke.getVelocity().y, 5)
        && near(smoke.getSpread(), 0.5) && near(smoke.getSpeedVariance(), 0.25), "its velocity");
    expect(smoke.setGravity(0, -9.8, 0) && near(smoke.getGravity().y, -9.8), "its gravity");
    expect(smoke.setDrag(0.5) && near(smoke.getDrag(), 0.5), "its drag");
    expect(smoke.setInheritVelocity(0.5) && near(smoke.getInheritVelocity(), 0.5), "its inherited velocity");
    expect(smoke.setStretch(0.1) && near(smoke.getStretch(), 0.1), "its stretch");
    expect(smoke.getLit() === 0 && smoke.setLit(0.5) && near(smoke.getLit(), 0.5), "lit, by half");
    expect(smoke.getLightLayer() === 1 && smoke.setLightLayer(6) && smoke.getLightLayer() === 6, "its light layers");
    expect(smoke.setSpawnShell(true) && smoke.isSpawnShell() && smoke.setSpawnShell(false),
        "its spawn shell");
    expect(smoke.setAlignedToMotion(true) && smoke.isAlignedToMotion(), "aligned to its motion");
    expect(smoke.setWander(0.5, 2) && near(smoke.getWander().x, 0.5) && near(smoke.getWander().y, 2)
        && !smoke.setWander(-1, 1), "its wander");
    expect(smoke.setOrbit(1, 3) && near(smoke.getOrbit().x, 1) && near(smoke.getOrbit().y, 3),
        "its orbit");
    expect(smoke.setPulse(2, 1.5) && near(smoke.getPulse().x, 2) && near(smoke.getPulse().y, 1),
        "its pulse, its depth held to 1");
    expect(smoke.setLocalSpace(true) && smoke.isLocalSpace() && smoke.setLocalSpace(false),
        "local space");
    expect(smoke.setSize(4, 1, 0.5) && near(smoke.getSizeKeyValue(0), 4)
        && near(smoke.getSizeVariance(), 0.5), "its sizes");
    expect(smoke.clearSizeKeys() && smoke.addSizeKey(0.5, 2) && smoke.getSizeKeyCount() === 1
        && near(smoke.getSizeKeyTime(0), 0.5), "a size key");
    expect(smoke.setColor(Color.get(ColorStock.WHITE), 0) && smoke.getColorKeyValue(0) === Color.get(ColorStock.WHITE),
        "its colors");
    expect(smoke.clearColorKeys() && smoke.addColorKey(0.5, Color.get(ColorStock.WHITE))
        && smoke.getColorKeyCount() === 1 && near(smoke.getColorKeyTime(0), 0.5), "a color key");
    expect(smoke.addPaletteColor(Color.get(ColorStock.WHITE)) && smoke.getPaletteCount() === 1
        && smoke.getPaletteColor(0) === Color.get(ColorStock.WHITE) && smoke.clearPalette(), "its palette");
    expect(smoke.setPaletteBlend(true) && smoke.isPaletteBlend() && smoke.setPaletteBlend(false),
        "its palette blended");
    expect(smoke.setBirthColor(Color.make(255, 0, 0, 255)) && smoke.getBirthColor() === Color.make(255, 0, 0, 255)
        && smoke.setBirthColor(Color.get(ColorStock.WHITE)), "its birth color");
    expect(smoke.setSpin(1, 2) && near(smoke.getSpin().x, 1) && near(smoke.getSpin().y, 2), "its spin");
    expect(smoke.setAlphaMode(AlphaMode.BLEND, 0.25) && smoke.getAlphaMode() === AlphaMode.BLEND
        && near(smoke.getAlphaCutoff(), 0.25), "its alpha");
    expect(smoke.setSeed(42) && smoke.getSeed() === 42, "its seed");
    expect(smoke.setEnding(false) && !smoke.isEnding() && smoke.setLingering(true)
        && smoke.isLingering(), "ending, lingering");
    expect(smoke.prewarm(0.5) && smoke.burst(8) && smoke.getCount() >= 8, "prewarmed, and a burst");
    expect(smoke.clear() && smoke.getCount() === 0, "its particles cleared");
    expect(smoke.burstAt(4, 3, 0, -2) && smoke.getCount() === 4 && !smoke.burstAt(-1, 0, 0, 0),
        "a burst at a place");
    smoke.clear();
    smoke.burst(8);
    const sign = Sprite.create(tiles); // a 3D layer's sprite: the instanced batch
    sign.setParent(layer3d);
    sign.setPosition(0, 2, 0);
    expect(sign.setFacing(SpriteFacing.CAMERA_FIXED_Y) && sign.setSize(1, 1), "a sprite on the 3D layer");
    const banner = Text.create(0); // a 3D layer's text: a block facing as specified
    banner.setParent(layer3d);
    banner.setPosition(0, 3, 0);
    expect(banner.setString("START") && banner.getFontSize() === 1, "text on the 3D layer, a unit a line");
    expect(banner.setFacing(SpriteFacing.CAMERA_FIXED_Y) && banner.getFacing() === SpriteFacing.CAMERA_FIXED_Y,
        "its facing");
    expect(sign.setDepthOffset(0.01) && near(sign.getDepthOffset(), 0.01) && banner.setDepthOffset(0.02)
        && near(banner.getDepthOffset(), 0.02), "drawn nearer the camera: depth offsets");
    const sun = Light.create(LightType.SPOT);
    expect(sun.getType() === LightType.SPOT && sun.setColor(Color.get(ColorStock.GOLD))
        && sun.getColor() === Color.get(ColorStock.GOLD), "a light's color");
    expect(sun.setIntensity(3) && sun.getIntensity() === 3 && sun.setRange(20) && sun.getRange() === 20,
        "its strength");
    expect(sun.getLightMask() === -1 && sun.setLightMask(~2) && sun.getLightMask() === ~2 && sun.setLightMask(-1),
        "which models a light lights");
    expect(sun.getPriority() === 0 && sun.setPriority(-3) && sun.getPriority() === -3 && sun.setPriority(0),
        "which lights are taken first");
    expect(sun.getSpecular() === 1 && sun.setSpecular(0.25) && sun.getSpecular() === 0.25 && sun.setSpecular(1),
        "how much of its highlight shows");
    expect(sun.setSpotCone(0.25, 0.5) && sun.getSpotCone().x === 0.25 && sun.getSpotCone().y === 0.5,
        "its cone");
    sun.setParent(layer3d);
    expect(sun.setName("sun") && layer3d.findActor("sun") === sun, "found on its layer");
    sun.setPosition(0, 5, 0);
    const cube = Mesh.createCube(1, 1, 1);
    const model = Model.create(cube);
    expect(model.setInstanceValue(0.5) && model.getInstanceValue() === 0.5 && model.setInstanceValue(0),
        "a model's instance value");
    expect(model.getMaskTint() === Color.get(ColorStock.WHITE) && model.setMaskTint(Color.get(ColorStock.RED))
        && model.getMaskTint() === Color.get(ColorStock.RED), "its mask tint");
    expect(model.getMesh() === cube && model.setMesh(cube) && model.setTint(Color.get(ColorStock.WHITE))
        && model.getTint() === Color.get(ColorStock.WHITE), "a model");
    const own = Material.create(MaterialShading.UNLIT);
    expect(model.setMaterial(0, own) && model.getMaterial(0) === own && Resource.release(own), "its own material");
    model.setParent(layer3d);
    expect(sun.setShadowCasting(true) && sun.isShadowCasting() && sun.setShadowDistance(30)
        && sun.getShadowDistance() === 30 && sun.setShadowMapSize(1000) && sun.getShadowMapSize() === 512,
        "a light's shadows: on, their reach, their map (a power of two)");
    expect(sun.setShadowStrength(0.5) && sun.getShadowStrength() === 0.5
        && sun.setShadowColor(Color.get(ColorStock.DARKBLUE)) && sun.getShadowColor() === Color.get(ColorStock.DARKBLUE),
        "how dark, and a tint");
    expect(sun.getShadowFilter() === LightShadowFilter.SOFT && sun.setShadowFilter(LightShadowFilter.HARD)
        && sun.getShadowFilter() === LightShadowFilter.HARD && !sun.setShadowFilter(3), "its edges' filter");
    expect(sun.setShadowBias(2, 3) && sun.getShadowBias().x === 2 && sun.getShadowBias().y === 3
        && !sun.setShadowBias(-1, 0), "its bias, a negative refused");
    expect(model.isShadowCasting() && model.setShadowCasting(false) && !model.isShadowCasting()
        && model.isShadowReceiving() && model.setShadowReceiving(false) && !model.isShadowReceiving()
        && model.setShadowCasting(true) && model.setShadowReceiving(true), "a model's shadows, cast and received");
    expect(model.getDecalLayer() === 1 && model.setDecalLayer(6) && model.getDecalLayer() === 6
        && model.setDecalLayer(1) && model.getMaxDecals() === 8 && model.setMaxDecals(3) && model.getMaxDecals() === 3
        && model.setMaxDecals(8), "which decals are laid on a model, and how many");
    expect(model.getLightLayer() === 1 && model.setLightLayer(6) && model.getLightLayer() === 6
        && model.setLightLayer(1), "which light layers a model is on");
    expect(model.getMaxShadows() === 4 && model.setMaxShadows(8) && model.getMaxShadows() === 8
        && model.setMaxShadows(4), "how many lights can shadow it");
    expect(model.getMaxLights() === 8 && model.setMaxLights(2) && model.getMaxLights() === 2
        && model.setMaxLights(20) && model.getMaxLights() === 16 && model.setMaxLights(8), "how many lights light it");
    const volume = LightVolume.create(4, 2, 4, 0.5);
    volume.setParent(layer3d);
    expect(volume.getKind() === ActorKind.LIGHT_VOLUME && !sun.isBaked() && sun.setBaked(true) && sun.isBaked()
        && volume.bake() && sun.setBaked(false) && LightVolume.create(1, 1, 1, 0) === null, "a light volume baked");
    volume.destroy(ActorDestroy.DESTROY_CHILDREN);
    expect(layer3d.prepareShaders(Layer3dChangeFlag.HIGHLIGHTS | Layer3dChangeFlag.SHADOWS) >= 0
        && Render.getWaitingCount() >= 0, "a layer's shaders built ahead");
    expect(layer3d.getBloom() === 0 && layer3d.setBloom(0.5) && layer3d.getBloom() === 0.5
        && layer3d.getBloomThreshold() === 1 && layer3d.setBloomThreshold(2) && layer3d.getBloomThreshold() === 2
        && layer3d.getBloomRadius() === 0.5 && layer3d.setBloomRadius(7) && layer3d.getBloomRadius() === 1
        && !layer3d.setBloom(NaN), "a layer's bloom");
    expect(layer3d.getContrast() === 1 && layer3d.setContrast(1.5) && layer3d.getContrast() === 1.5
        && layer3d.getSaturation() === 1 && layer3d.setSaturation(0) && layer3d.getSaturation() === 0
        && layer3d.getColorFilter() === Color.get(ColorStock.WHITE)
        && layer3d.setColorFilter(Color.get(ColorStock.GOLD))
        && layer3d.getColorFilter() === Color.get(ColorStock.GOLD), "its grading");
    const mist = Color.get(ColorStock.GOLD);
    expect(!layer3d.isLinearFogEnabled() && layer3d.setLinearFog(mist, 5, 50) && !layer3d.isLinearFogEnabled()
        && layer3d.setLinearFogEnabled(true) && layer3d.isLinearFogEnabled() && layer3d.getLinearFogColor() === mist
        && layer3d.getLinearFogStart() === 5 && layer3d.getLinearFogEnd() === 50
        && !layer3d.setLinearFog(mist, 50, 5), "a layer's linear fog");
    expect(!layer3d.isExponentialFogEnabled() && layer3d.setExponentialFog(mist, 0.25)
        && layer3d.setExponentialFogEnabled(true) && layer3d.isExponentialFogEnabled()
        && layer3d.getExponentialFogColor() === mist && layer3d.getExponentialFogDensity() === 0.25,
        "its exponential fog");
    expect(!layer3d.isFloorFogEnabled() && layer3d.setFloorFog(mist, 0.5, -1, 2) && layer3d.setFloorFogEnabled(true)
        && layer3d.isFloorFogEnabled() && layer3d.getFloorFogColor() === mist && layer3d.getFloorFogDensity() === 0.5
        && layer3d.getFloorFogHeight() === -1 && layer3d.getFloorFogFalloff() === 2, "its floor fog");
    expect(layer3d.prepareShaders(Layer3dChangeFlag.FOG) >= 0, "its shaders with fog and without");
    expect(model.getOutline() === Outline.NONE && model.getOutlineWidth() === 2
        && model.getOutlineColor() === Color.get(ColorStock.WHITE), "a model without an outline");
    expect(model.getOutlinePriority() === 0 && model.setOutlinePriority(2) && model.getOutlinePriority() === 2,
        "which outlined models it shows through");
    expect(model.setOutline(Outline.BOTH) && model.getOutline() === Outline.BOTH && !model.setOutline(4)
        && model.setOutlineWidth(3) && model.getOutlineWidth() === 3 && !model.setOutlineWidth(-1)
        && model.setOutlineColor(Color.get(ColorStock.GOLD))
        && model.getOutlineColor() === Color.get(ColorStock.GOLD)
        && model.setOutlineFillColor(Color.get(ColorStock.BLUE))
        && model.getOutlineFillColor() === Color.get(ColorStock.BLUE), "its outline, its line, and its fill");
    expect(model.getShadowShape() === ShadowShape.MESH && model.setShadowShape(ShadowShape.BLOB)
        && model.getShadowShape() === ShadowShape.BLOB && !model.setShadowShape(2)
        && model.setShadowShape(ShadowShape.MESH), "a model's shadow: its meshes, or a blob");
    expect(model.getShadowBlobRadius() === 0 && model.setShadowBlobRadius(1.5) && model.getShadowBlobRadius() === 1.5
        && !model.setShadowBlobRadius(-1) && model.setShadowBlobStrength(2) && model.getShadowBlobStrength() === 1
        && !model.setShadowBlobStrength(NaN), "a blob's radius, a negative refused, and its strength, clamped");
    expect(model.getShadowMesh() === null && model.setShadowMesh(cube) && model.getShadowMesh() === cube
        && model.setShadowMesh(null) && model.getShadowMesh() === null, "a shadow mesh, and none again");
    Resource.release(cube);
    const moving = Model.create(0);
    moving.setParent(layer3d);
    expect(moving.addComponent(Component.MOTION) && moving.motion.setVelocity(0, 0, 1), "a model with motion");
    const shape = Shape3d.create();
    expect(shape.getShape() === Shape3dKind.NONE && shape.setCube(1, 2, 3) && shape.getShape() === Shape3dKind.CUBE
        && shape.getSize().z === 3, "a 3D shape: a cube");
    expect(shape.setSphere(2) && shape.getRadius() === 2 && shape.setRectangle(1, 2)
        && shape.getSize().y === 2 && shape.setCircle(1), "a sphere, a rectangle, a circle");
    expect(shape.setLine(0, 0, 0, 1, 2, 3) && shape.getLineStart().x === 0 && shape.getLineEnd().z === 3,
        "a line");
    const points = [0, 0, 0, 1, 0, 0, 1, 1, 0];
    const back = zeros(9);
    expect(shape.setLineStrip(points) && shape.getPointCount() === 3 && shape.getPoints(back) === 9
        && back[7] === 1, "a line strip, from an array and back into one");
    expect(shape.setColor(Color.get(ColorStock.LIME)) && shape.getColor() === Color.get(ColorStock.LIME), "its color");
    shape.setParent(layer3d);
}

/** Generated meshes and materials. */
function meshes() {
    // the same bits on every target: a simulation's trigonometry (wgf_trig.h)
    expect(Trig.sin(0) === 0 && Trig.cos(0) === 1 && Math.abs(Trig.tan(0.5) - 0.5463025) < 1e-6
        && Math.abs(Trig.atan2(1, 1) - Math.PI / 4) < 1e-6 && Math.abs(Trig.asin(1) - Math.PI / 2) < 1e-6
        && Math.abs(Trig.acos(0) - Math.PI / 2) < 1e-6, "trigonometry alike on every target");
    const turn = Trig.cosSin(0.5);
    expect(turn.x === Trig.cos(0.5) && turn.y === Trig.sin(0.5), "a cosine and sine together: the two calls' bits");
    const cube = Mesh.createCube(1, 2, 3);
    expect(cube !== null && Mesh.createCube(1, 2, 3) === cube && Resource.release(cube), "a cube, shared");
    for (const mesh of [Mesh.createPlane(2, 2, 1), Mesh.createSphere(1, 8, 16), Mesh.createCylinder(1, 2, 12),
        Mesh.createCone(1, 2, 12), Mesh.createCapsule(0.5, 2, 8, 12), Mesh.createTorus(1, 0.25, 12, 8)])
        expect(mesh !== null && mesh.getMaterialCount() === 1 && Resource.release(mesh), "a generated shape");
    const strip = Mesh.createTriangles([0, 0, 0, 0, 0, 1, 1, 0, 0], [], [], [0, 1, 2]);
    expect(strip !== null && strip.getMaterialCount() === 1 && Resource.release(strip),
        "the application's own triangles");
    const land = Mesh.createHeightmap([0, 1, 0, 0, 1, 0], 3, 2, 2, 4);
    const corners = zeros(24);
    expect(land.getVertexCount() === 6 && land.getPositions(corners) === 18 && near(corners[4], 2)
        && land.getNormals(corners) === 18 && land.getUvs(corners) === 12 && near(corners[10], 1),
        "a heightmap: its corners, normals, and texture coordinates");
    const flat = zeros(18);
    land.getPositions(flat);
    for (let i = 0; i < 6; i++)
        flat[i * 3 + 1] = 0.5;
    expect(land.setPositions(flat) && near(land.getBoundsMax().y, 0.5) && land.setNormals([]) && land.setUvs([])
        && land.getNormals(corners) === 18 && near(corners[1], 1), "changed in place: flattened, its normals recomputed");
    expect(land.setColors(Array.from({ length: 24 }, (_, i) => (i % 4 === 1 ? 0.5 : 1.0))) && land.getColors(corners) === 24
        && Math.abs(corners[1] - 0.5) < 1e-3 && !land.setColors([1.0, 0, 0, 1]),
        "its corners colored; a count that isn't its corners': refused");
    expect(Resource.release(land), "a heightmap released");
    const pieces = [Mesh.createCube(1, 1, 1), Mesh.createSphere(1, 8, 16)];
    const merged = Mesh.createMerged(pieces.map((piece) => piece.handle), 0);  // an array holds handles
    expect(merged !== null && Resource.getStatus(merged) === ResourceStatus.PENDING,
        "meshes merged: PENDING until created in the parts' update");
    for (const piece of pieces)
        Resource.release(piece);
    Resource.release(merged);
    const file = Mesh.create("models/toy_car.glb");
    car = Model.create(file);
    expect(file !== null && car !== null && Resource.release(file), "a glTF file's mesh, a model of it");
    const robotFile = Mesh.create("models/robot.glb");
    robot = Model.create(robotFile);
    Resource.release(robotFile);
    expect(robot.getAnimationCount() === 0 && robot.findAnimation("Robot_Dance") === -1 && robot.getAnimation() === -1
        && robot.getAnimationState() === PlayState.STOPPED, "no animations while a skinned file loads");
    expect(robot.playAnimation(0, 0, true) && robot.getAnimationState() === PlayState.PLAYING,
        "an animation played while it loads");
    const material = cube.getMaterial(0);
    expect(material.getShading() === MaterialShading.PBR && material.getFloat("metallic") === 0, "the mesh's material");
    const own = Material.create(MaterialShading.UNLIT);
    expect(own.setShading(MaterialShading.PBR) && own.getShading() === MaterialShading.PBR, "a material's shading");
    expect(own.setAlphaMode(AlphaMode.MASK, 0.25) && own.getAlphaMode() === AlphaMode.MASK
        && own.getAlphaCutoff() === 0.25, "its alpha mode");
    expect(own.setDoubleSided(true) && own.isDoubleSided(), "double sided");
    expect(own.setInt("base_color_texture_texcoord", 1) && own.getInt("base_color_texture_texcoord") === 1, "an int");
    expect(own.setFloat("roughness", 0.5) && own.getFloat("roughness") === 0.5, "a float");
    expect(own.setVec2("normal_texture_scale", 2, 3) && own.getVec2("normal_texture_scale").y === 3, "a vec2");
    expect(own.setVec3("emissive", 1, 2, 3) && own.getVec3("emissive").z === 3, "a vec3");
    expect(own.setVec4("base_color", 1, 0, 0, 1) && own.getVec4("base_color").x === 1, "a vec4");
    expect(own.setColor("base_color", Color.get(ColorStock.WHITE)) && own.getVec4("base_color").w === 1
        && own.getColor("base_color") === Color.get(ColorStock.WHITE), "a color, read back");
    expect(own.setTexture("base_color_texture", tiles) && own.getTexture("base_color_texture") === tiles, "a texture");
    expect(own.setTextureSampling("base_color_texture", TextureWrap.CLAMP, TextureWrap.MIRROR, TextureFilter.NEAREST)
        && own.getTextureWrapU("base_color_texture") === TextureWrap.CLAMP
        && own.getTextureWrapV("base_color_texture") === TextureWrap.MIRROR
        && own.getTextureFilter("base_color_texture") === TextureFilter.NEAREST, "its sampling");
    expect(Resource.release(own), "a material released");
    // a custom shader's material (wgf_shader.h): its values stored by the shader's names while it loads
    const shader = Shader.create("shaders/toon.wgfshader");
    const toon = Material.createCustom(shader);
    expect(shader !== null && toon.getShader() === shader && toon.getShading() === MaterialShading.CUSTOM
        && Resource.release(shader), "a custom material, retaining its shader");
    expect(toon.setFloat("bands", 3) && toon.getFloat("bands") === 3, "a custom material's value");
    expect(Resource.release(toon), "a custom material released");
    // a cubemap (wgf_cubemap.h): six faces from one image in a layout or six files, sampled by a custom shader
    const skybox = Cubemap.create("textures/skybox.png", CubemapLayout.AUTO);
    const faces = Cubemap.createFaces("textures/particle.png", "textures/particle.png", "textures/particle.png",
        "textures/particle.png", "textures/particle.png", "textures/particle.png");
    expect(skybox !== null && skybox.getSize() === 0 && faces.getLayout() === CubemapLayout.FACES,
        "cubemaps, loading");
    const skyShader = Shader.create("shaders/skybox.wgfshader");
    const skyMaterial = Material.createCustom(skyShader);
    Resource.release(skyShader);
    expect(skyMaterial.setCubemap("sky", skybox) && skyMaterial.getCubemap("sky") === skybox
        && !skyMaterial.setCubemap("sky", tiles), "a custom material's cubemap, and a texture refused");
    expect(Resource.release(skyMaterial) && Resource.release(skybox) && Resource.release(faces), "cubemaps released");
    // a screen effect (wgf_render_add_effect): a custom material over the finished frame
    const vignette = Shader.create("shaders/vignette.wgfshader");
    const effect = Material.createCustom(vignette);
    const unlit = Material.create(MaterialShading.UNLIT);
    Resource.release(vignette);
    expect(!Render.addEffect(unlit) && Render.addEffect(effect) && Render.getEffectCount() === 1
        && Resource.release(unlit), "an effect, and a built-in material refused");
    Render.clearEffects();
    expect(Render.getEffectCount() === 0 && Resource.release(effect), "the effects cleared");
}

/** The 3D camera, look_at, and immediate mode in 3D. */
function threeD() {
    if (!camera3dMade) {
        camera3dMade = true;
        camera3d = Camera3d.create();
        expect(camera3d.setFov(0.8) && Math.abs(camera3d.getFov() - 0.8) < 1e-4, "a 3D camera's field of view");
        expect(!camera3d.setClip(2, 1) && camera3d.setClip(0.5, 200) && camera3d.getClip().x === 0.5
            && camera3d.getClip().y === 200, "its clip planes");
        expect(camera3d.setOrthoHeight(6) && camera3d.getOrthoHeight() === 6 && camera3d.setOrthographic(true)
            && camera3d.isOrthographic() && camera3d.setOrthographic(false), "orthographic");
        camera3d.setPosition(6, 4, 6);
        const onScreen = camera3d.worldToScreen(0, 0, 0);
        camera3d.screenToOrigin(onScreen.x, onScreen.y);
        camera3d.screenToDirection(onScreen.x, onScreen.y);
        expect(camera3d.lookAt(0, 0, 0, 0, 1, 0) && !camera3d.lookAt(6, 4, 6, 0, 1, 0), "aimed with lookAt");
    }
    if (frames === 2) meshes();
    if (frames === 2) makeLayer();
    if (frames >= 2) layer3d.draw();
    if (frames === 2) renderTarget();
    expect(Draw.begin3d(camera3d), "3D immediate mode");
    Draw.grid(4, 1, Color.get(ColorStock.GRAY));
    Draw.line3d(0, 0, 0, 1, 1, 1, Color.get(ColorStock.RED));
    Draw.cube(0, 0.5, 0, 1, 1, 1, Color.get(ColorStock.SKYBLUE));
    Draw.cubeWires(0, 0.5, 0, 1, 1, 1, Color.get(ColorStock.DARKBLUE));
    { // a skinned model as it stands, once its file is READY; refused before
        const ready = robot !== null && Resource.getStatus(robot.getMesh()) === ResourceStatus.READY;
        const drawn = Draw.modelWires(robot, Color.get(ColorStock.LIME))
            && Draw.modelPoints(robot, Color.get(ColorStock.YELLOW))
            && Draw.modelSkeleton(robot, Color.get(ColorStock.MAGENTA));
        expect(drawn === ready, "a model's wires, points, and skeleton, drawn once it is READY");
        expect(!Draw.modelWires(camera3d, Color.get(ColorStock.LIME)), "a camera's wires refused: not a model");
    }
    Draw.sphere(2, 0.5, 0, 0.5, Color.get(ColorStock.GOLD));
    Draw.triangle3d(0, 0, 0, 1, 0, 0, 0, 1, 0, Color.get(ColorStock.GOLD));
    Draw.cylinder(-2, 0.5, 0, 0.3, 1, Color.get(ColorStock.GOLD));
    Draw.cylinderWires(-2, 0.5, 1, 0.3, 1, Color.get(ColorStock.GOLD));
    Draw.sphereWires(2, 0.5, 1, 0.5, Color.get(ColorStock.GOLD));
    Draw.capsuleWires(0, 0.5, 2, 0.3, 1, Color.get(ColorStock.GOLD));
    Draw.rectangle3d(-2, 0.5, 0, 1, 1, 0, 0.5, 0, Color.get(ColorStock.GREEN));
    Draw.circle3d(0, 0.01, 0, 2, Math.PI / 2, 0, 0, Color.get(ColorStock.WHITE));
    Draw.text3d(font, "3D", 0, 2, 0, 0.5, Color.get(ColorStock.WHITE));
    Draw.end3d();
}

function gfx() {
    Render.setClearColor(Color.make(10, 12, 20, 255));
    expect(Render.getClearColor() === Color.make(10, 12, 20, 255), "the clear color");
    Render.getWidth();
    Render.getHeight();
    expect(Render.set3dScale(0.75) && Render.get3dScale() === 0.75 && !Render.set3dScale(3)
        && Render.set3dScale(1), "the 3D scale set, one above 2 refused, and set back");
    expect(Render.set3dMsaaSamples(4) && Render.get3dMsaaSamples() === 4 && !Render.set3dMsaaSamples(3)
        && Render.set3dMsaaSamples(1) && Render.get3dMsaaSamples() === 1 && Render.set3dMsaaSamples(0),
        "the 3D layers' samples set, 3 refused, and set back");
    expect(Presentation.set(PresentationMode.EXPAND, 320, 180) && Presentation.getMode() === PresentationMode.EXPAND
        && Presentation.getWidth() === 320 && Presentation.getHeight() === 180, "a presentation");
    expect(Presentation.getVisible().z >= 320 && Presentation.getScale() > 0, "what it shows, and its scale");
    {
        const shown = Presentation.getVisible(), safe = Presentation.getSafeVisible();
        expect(safe.x >= shown.x && safe.y >= shown.y && safe.z <= shown.z && safe.w <= shown.w, "its safe area, inside it");
    }
    expect(Presentation.setPortrait(240, 320) && Presentation.getPortrait().x === 240 && Presentation.getPortrait().y === 320
        && Presentation.setPortrait(0, 0) && Presentation.getPortrait().x === 0, "a portrait design, and none");
    expect(Presentation.setOrientation(WindowOrientation.LANDSCAPE) && Presentation.getOrientation() === WindowOrientation.LANDSCAPE
        && Presentation.isOrientationCorrect() && Presentation.setOrientation(WindowOrientation.ANY),
        "made for landscape, a desktop's never held wrong, let go");
    expect(!Window.isOrientationChanged() || Window.isResized(), "a turn is a resize");
    expect(!Presentation.set(PresentationMode.FIT, 0, 180) && Presentation.set(PresentationMode.NONE, 0, 0),
        "a design under 1 refused; none again");
    Presentation.setBarColor(Color.make(1, 2, 3, 255));
    expect(Presentation.getBarColor() === Color.make(1, 2, 3, 255), "the bars' color");
    expect(Render.getDpiScale() >= 1, "the dpi scale");
    const white = Color.get(ColorStock.WHITE);
    expect(Color.getRed(white) === 255 && Color.getGreen(white) === 255 && Color.getBlue(white) === 255
        && Color.getAlpha(Color.withAlpha(white, 9)) === 9, "colors");
    expect(Color.getRed(Color.makeFloat(1, 0, 0, 1)) === 255 && Color.getRed(Color.lerp(0xFF0000FF, 0x000000FF, 0.5)) > 100,
        "colors from floats, and between two");
    tiles = Texture.create("textures/tiles.png");
    font = Font.create("fonts/JetBrainsMono/JetBrainsMono-Regular.ttf");
    expect(Font.getDefault() === null && font.setDefault() && Font.getDefault() === font, "the default font");
    expect(font.measure("feature", 16).x > 0, "text measured");
    pixelFont = Font.create("fonts/gizmo5/gizmo5.fnt");
    expect(pixelFont.getFilter() === TextureFilter.NEAREST && pixelFont.setFilter(TextureFilter.LINEAR)
        && pixelFont.getFilter() === TextureFilter.LINEAR && pixelFont.setFilter(TextureFilter.NEAREST)
        && !font.setFilter(TextureFilter.LINEAR), "a bitmap font's filter; a TrueType font doesn't have one");
    expect(font.getSize() === 0, "a TrueType font doesn't have a size of its own");
    expect(Ui.setDocumentFont("Mono", font) && Ui.getDocumentFont("mono") === font, "a document's font family");
    expect(Ui.setDocumentFontFace("Mono", 700, false, font) && Ui.getDocumentFontFace("mono", 700, false) === font
        && Ui.setDocumentFontFace("Mono", 700, false, 0) && Ui.getDocumentFontFace("mono", 700, false) === null,
        "a family's bold face, set and unset");
    menu = Document.create("ui/options.rml");
    expect(menu.setVisible(true) && menu.isVisible(), "a document, shown once loaded");

    world = Layer2d.create();
    hud = Layer2d.create();
    camera = Camera2d.create();
    expect(camera.setZoom(1.5) && near(camera.getZoom(), 1.5), "a camera's zoom");
    expect(world.setCamera(camera) && world.getCamera() === camera, "a 2D layer's camera");
    {
        const shown = world.worldToScreen(10, 20), under = world.screenToWorld(shown.x, shown.y);
        expect(near(under.x, 10) && near(under.y, 20), "a 2D layer's point on the screen and back");
    }
    const follower = Camera2d.create(), followed = Actor.create();
    expect(follower.follow.setTarget(followed) && follower.follow.getTarget() === followed, "a camera following");
    expect(follower.follow.setSmoothing(4) && near(follower.follow.getSmoothing(), 4) && follower.follow.setDeadZone(10, 8)
        && near(follower.follow.getDeadZone().x, 10) && follower.follow.setBounds(0, 0, 100, 100)
        && near(follower.follow.getBounds().z, 100), "its smoothing, dead zone, and bounds");
    expect(follower.follow.setOffset(0, 2, 5) && near(follower.follow.getOffset().z, 5) && follower.follow.setMode(FollowMode.ORBIT)
        && follower.follow.getMode() === FollowMode.ORBIT && follower.follow.setOrbit(0.5, 0.2, 7)
        && near(follower.follow.getOrbit().z, 7), "its offset, mode, and orbit");
    expect(World.setListener(followed) && World.getListener() === followed && World.setListener(0), "a listener actor");
    expect(follower.follow.shake(0.5) && near(follower.follow.getTrauma(), 0.5) && follower.snap() && follower.follow.setTarget(0),
        "shaken, snapped, and let go");
    const flier = Camera3d.create();
    expect(flier.fly.getMode() === FlyMode.NONE && flier.fly.setSpeed(3) && near(flier.fly.getSpeed(), 3)
        && flier.fly.setSensitivity(0.002) && near(flier.fly.getSensitivity(), 0.002) && flier.fly.setRotationSpeed(1.5)
        && near(flier.fly.getRotationSpeed(), 1.5), "a flown camera's speed, sensitivity, and turn speed");
    expect(flier.fly.setLook(0.5, 2) && near(flier.fly.getLook().x, 0.5) && near(flier.fly.getLook().y, 1.5533430)
        && flier.fly.setLookHeld(true) && flier.fly.isLookHeld() && !flier.fly.setSpeed(-1),
        "its look, the pitch clamped; looking while held; a negative speed refused");
    expect(flier.fly.setMode(FlyMode.FREE) && flier.fly.getMode() === FlyMode.FREE && flier.fly.setMode(FlyMode.FIRST_PERSON)
        && flier.fly.setMode(FlyMode.NONE) && flier.fly.getMode() === FlyMode.NONE && !follower.fly.setMode(FlyMode.FREE),
        "flown free, first person, and stopped; a 2D camera refused");
    flier.destroy(ActorDestroy.DESTROY_CHILDREN);

    const node = Actor.create(); // named apart from the asset group
    expect(node.setParent(world) && node.getParent() === world && world.getChildCount() === 1
        && world.getChild(0) === node, "an actor on a 2D layer");
    expect(node.setName("group") && node.getName() === "group" && world.findActor("group") === node
        && world.find("group") === node, "named: found on its layer, and by its path");
    expect(node.setTransform(5, 6, 0, 0, 0, 0.5, 2, 2, 1), "a transform at once");
    expect(node.setPosition(10, 20, 0) && near(node.getPosition().x, 10), "a position");
    expect(node.setRotation(0, 0, 1) && near(node.getRotation().z, 1), "a rotation");
    expect(node.setScale(2, 2, 1) && near(node.getScale().x, 2), "a scale");
    {
        const at = node.getWorldPosition(), heading = node.getWorldDirection(1, 0, 0);
        expect(near(node.getDrawnPosition().x, at.x) && near(node.getDrawnDirection(1, 0, 0).y, heading.y)
            && near(heading.x * heading.x + heading.y * heading.y, 1), "where it is, drawn there, and its heading");
    }
    expect(node.setEnabled(true) && node.isEnabled() && node.setVisible(true) && node.isVisible(),
        "on and shown");
    expect(node.setSuspendable(false) && !node.isSuspendable() && node.setSuspendable(true), "not suspendable");
    expect(node.isEnabledInTree(), "enabled in the tree");
    expect(node.setPaused(true) && node.isPaused() && node.isPausedInTree() && node.setPaused(false)
        && !node.isPausedInTree(), "paused and resumed");
    expect(node.getKind() === ActorKind.PLAIN && node.setIndex(0) && node.getIndex() === 0, "its type and index");
    expect(node.moveToFront() && node.moveToBack() && node.getIndex() === 0, "to the front and the back");

    const clip = Clip2d.create();
    expect(clip.getKind() === ActorKind.CLIP2D && near(clip.getSize().x, 0) && clip.setSize(120, 40)
        && near(clip.getSize().x, 120) && near(clip.getSize().y, 40) && clip.setSize(-1, 5) && near(clip.getSize().x, 0),
        "a clip: no size at first, its size set, below 0 is 0");
    clip.destroy(ActorDestroy.DESTROY_CHILDREN);

    const shape = Shape2d.create();
    shape.setParent(node);
    expect(shape.setRectangle(20, 10) && shape.getShape() === Shape2dKind.RECTANGLE
        && near(shape.getSize().x, 20), "a rectangle");
    expect(shape.setCircle(4) && near(shape.getRadius(), 4), "a circle");
    expect(shape.setLine(0, 0, 3, 4) && near(shape.getLineStart().x, 0) && near(shape.getLineEnd().y, 4),
        "a line");
    expect(shape.setPolygon([0, 0, 10, 0, 5, 8]) && shape.getPointCount() === 3, "a polygon");
    const points = zeros(6);
    expect(shape.getPoints(points) === 6 && near(points[2], 10), "its points");
    expect(near(shape.getPivot().x, 0.5) && shape.setPivot(0, 1) && near(shape.getPivot().y, 1)
        && shape.setPivot(0.5, 0.5), "centered as created, and a pivot");
    expect(shape.setOutline(2) && near(shape.getOutline(), 2), "an outline");
    expect(shape.setCornerRadius(3) && near(shape.getCornerRadius(), 3) && shape.setCornerRadius(0),
        "a corner radius");
    expect(shape.setColor(white) && shape.getColor() === white, "its color");

    const sprite = Sprite.create(tiles);
    sprite.setParent(node);
    expect(sprite.setTexture(tiles) && sprite.getTexture() === tiles, "a sprite's texture");
    expect(sprite.setSourceRect(0, 0, 16, 16) && near(sprite.getSourceRect().z, 16), "its source");
    expect(sprite.setSize(32, 32) && near(sprite.getSize().y, 32), "its size");
    expect(sprite.setPivot(0.5, 0.5) && near(sprite.getPivot().x, 0.5), "its pivot");
    expect(sprite.setTint(white) && sprite.getTint() === white, "its tint");
    expect(sprite.setAlphaMode(AlphaMode.MASK, 0.25) && sprite.getAlphaMode() === AlphaMode.MASK
        && near(sprite.getAlphaCutoff(), 0.25) && sprite.setAlphaMode(AlphaMode.BLEND, 0.5), "its alpha mode");
    expect(sprite.setPickAlpha(0.5) && near(sprite.getPickAlpha(), 0.5) && !sprite.setPickAlpha(2)
        && sprite.setPickAlpha(0), "its pick alpha");
    expect(sprite.setPickable(false) && !sprite.isPickable() && sprite.setPickable(true) && sprite.isPickable(),
        "pickable");
    const spriteMaterial = Material.create(MaterialShading.PBR);
    expect(sprite.getMaterial() === null && sprite.setMaterial(spriteMaterial) && sprite.getMaterial() === spriteMaterial
        && sprite.setMaterial(0) && Resource.release(spriteMaterial), "a material of its own, and none again");
    expect(sprite.setNineSlice(4, 4, 4, 4) && sprite.getNineSlice().x === 4 && sprite.setNineSlice(0, 0, 0, 0),
        "a nine-slice");
    expect(sprite.setFacing(SpriteFacing.CAMERA_FIXED_Y) && sprite.getFacing() === SpriteFacing.CAMERA_FIXED_Y
        && sprite.setFacing(SpriteFacing.CAMERA), "its facing on a 3D layer");
    const sheet = Sheet.createGrid(tiles, 16, 16, 0, 0, 0);
    expect(sheet.getTexture() === tiles && sheet.addClip("spin", [0, 1, 2], 0.1, SheetDirection.PING_PONG)
        && sheet.getClipCount() === 1, "a sprite sheet and a clip");
    sheet.getFrameCount();
    sheet.getFrame(0);
    const flipbook = Sprite.create(tiles);
    expect(flipbook.setSheet(sheet) && flipbook.getSheet() === sheet && flipbook.playClip("spin", true)
        && flipbook.getClip() === "spin" && flipbook.getClipFrame() === 0
        && flipbook.getClipState() === PlayState.PLAYING, "a sprite playing it");
    expect(flipbook.setClipTimeScale(2) && near(flipbook.getClipTimeScale(), 2) && flipbook.pauseClip()
        && flipbook.resumeClip() && flipbook.stopClip(), "its speed, paused, resumed, stopped");
    flipbook.destroy(ActorDestroy.DESTROY_CHILDREN);
    Resource.release(sheet);
    gems = Sheet.create("sheets/gem.json");
    expect(Resource.getStatus(gems) === ResourceStatus.PENDING, "an atlas loading");
    island = Tilemap.create("maps/island.tmj");
    expect(Resource.getStatus(island) === ResourceStatus.PENDING && island.getColumns() === 0, "a Tiled map loading");
    const quads = SpriteBatch.create(tiles);
    quads.setParent(node);
    const floats = zeros(8);
    const ints = [0, 0];
    expect(quads.getKind() === ActorKind.SPRITE_BATCH && quads.setTexture(tiles)
        && quads.getTexture() === tiles, "a sprite batch's texture");
    expect(quads.setCount(2) && quads.getCount() === 2, "its count");
    expect(quads.setPositions(0, [40, 200, 60, 200]) === 2 && quads.getPositions(0, floats) === 4
        && near(floats[2], 60), "its positions");
    expect(quads.setSizes(0, [16, 16, 8, 8]) === 2 && quads.getSizes(1, floats) === 2 && near(floats[0], 8),
        "its sizes");
    expect(quads.setRotations(0, [0, 0.5]) === 2 && quads.getRotations(1, floats) === 1
        && near(floats[0], 0.5), "its rotations");
    expect(quads.setRegions(0, [0, 0, 16, 16]) === 1 && quads.getRegions(0, floats) === 8
        && near(floats[2], 16), "its regions");
    expect(quads.setTints(0, [white, white]) === 2 && quads.getTints(0, ints) === 2
        && ints[1] === white, "its tints");
    expect(quads.setPivot(0, 0) && near(quads.getPivot().y, 0), "its pivot");
    expect(quads.setAlphaMode(AlphaMode.ADD, 0.5) && quads.getAlphaMode() === AlphaMode.ADD
        && near(quads.getAlphaCutoff(), 0.5), "its alpha mode");

    const label = Text.create(font);
    expect(label.setSpacing(1, 4) && label.getSpacing().x === 1 && label.getSpacing().y === 4
        && label.setSpacing(0, 0), "a text's letter and line spacing");
    expect(label.setOutlineWidth(2) && label.getOutlineWidth() === 2 && label.setOutlineColor(Color.RED)
        && label.getOutlineColor() === Color.RED && label.setShadowOffset(1, 3) && label.getShadowOffset().y === 3
        && label.setShadowColor(Color.BLUE) && label.getShadowColor() === Color.BLUE, "a text's outline and shadow");
    Draw.setTextSpacing(0, 0);
    expect(Draw.getTextSpacing().x === 0, "immediate mode's");
    label.setParent(hud);
    expect(label.setFont(font) && label.getFont() === font, "a text's font");
    expect(label.setString("feature-test") && label.getString() === "feature-test", "its string");
    expect(label.setFontSize(18) && near(label.getFontSize(), 18), "its size");
    expect(label.setColor(white) && label.getColor() === white, "its color");
    expect(label.setWrapWidth(200) && near(label.getWrapWidth(), 200), "its wrap");
    expect(label.setAlign(TextHalign.CENTER, TextValign.MIDDLE) && label.getHalign() === TextHalign.CENTER
        && label.getValign() === TextValign.MIDDLE, "its alignment");

    const emitter = Emitter2d.create();
    emitter.setParent(world);
    expect(emitter.setTexture(tiles) && emitter.getTexture() === tiles && emitter.setTexture(0),
        "an emitter2d's texture, and none");
    expect(emitter.setSourceRect(0, 0, 16, 16) && near(emitter.getSourceRect().z, 16), "its source");
    expect(emitter.setFrames(2, 2, 3, 12) && emitter.getFrameColumns() === 2 && emitter.getFrameRows() === 2
        && emitter.getFrameCount() === 3 && near(emitter.getFrameRate(), 12), "its flipbook");
    expect(emitter.skipTrail(), "its trail skipped");
    expect(emitter.setRate(30) && near(emitter.getRate(), 30), "its rate");
    expect(emitter.setEmitting(true) && emitter.isEmitting(), "emitting");
    expect(emitter.setMax(64) && emitter.getMax() === 64, "its max");
    expect(emitter.setLife(0.2, 0.5) && near(emitter.getLife().x, 0.2) && near(emitter.getLife().y, 0.5),
        "its life");
    expect(emitter.setSpawnBox(2, 3) && near(emitter.getSpawnBox().y, 3), "its spawn box");
    expect(emitter.setSpawnEllipse(4, 2) && near(emitter.getSpawnEllipse().y, 2), "its spawn ellipse");
    expect(emitter.setNormalVelocity(-3, 0.5) && near(emitter.getNormalVelocity().x, -3)
        && near(emitter.getNormalVelocity().y, 0.5) && emitter.setNormalVelocity(0, 0), "its normal velocity");
    expect(emitter.setVelocity(10, 0, 0.5, 0.25) && near(emitter.getVelocity().x, 10)
        && near(emitter.getSpread(), 0.5) && near(emitter.getSpeedVariance(), 0.25), "its velocity");
    expect(emitter.setGravity(0, 10) && near(emitter.getGravity().y, 10), "its gravity");
    expect(emitter.setDrag(0.5) && near(emitter.getDrag(), 0.5), "its drag");
    expect(emitter.setInheritVelocity(0.5) && near(emitter.getInheritVelocity(), 0.5), "its inherited velocity");
    expect(emitter.setStretch(0.1) && near(emitter.getStretch(), 0.1), "its stretch");
    expect(emitter.setSpawnShell(true) && emitter.isSpawnShell() && emitter.setSpawnShell(false),
        "its spawn shell");
    expect(emitter.setAlignedToMotion(true) && emitter.isAlignedToMotion(), "aligned to its motion");
    expect(emitter.setWander(0.5, 2) && near(emitter.getWander().x, 0.5)
        && near(emitter.getWander().y, 2) && !emitter.setWander(-1, 1), "its wander");
    expect(emitter.setOrbit(1, 3) && near(emitter.getOrbit().x, 1) && near(emitter.getOrbit().y, 3),
        "its orbit");
    expect(emitter.setPulse(2, 1.5) && near(emitter.getPulse().x, 2) && near(emitter.getPulse().y, 1),
        "its pulse, its depth held to 1");
    expect(emitter.setLocalSpace(true) && emitter.isLocalSpace() && emitter.setLocalSpace(false),
        "local space");
    expect(emitter.setSize(4, 1, 0.5) && near(emitter.getSizeKeyValue(0), 4)
        && near(emitter.getSizeVariance(), 0.5), "its sizes");
    expect(emitter.clearSizeKeys() && emitter.addSizeKey(0.5, 2) && emitter.getSizeKeyCount() === 1
        && near(emitter.getSizeKeyTime(0), 0.5), "a size key");
    expect(emitter.setColor(white, 0) && emitter.getColorKeyValue(0) === white, "its colors");
    expect(emitter.clearColorKeys() && emitter.addColorKey(0.5, white) && emitter.getColorKeyCount() === 1
        && near(emitter.getColorKeyTime(0), 0.5), "a color key");
    expect(emitter.addPaletteColor(white) && emitter.getPaletteCount() === 1
        && emitter.getPaletteColor(0) === white && emitter.clearPalette(), "its palette");
    expect(emitter.setPaletteBlend(true) && emitter.isPaletteBlend() && emitter.setPaletteBlend(false),
        "its palette blended");
    expect(emitter.setBirthColor(Color.make(255, 0, 0, 255)) && emitter.getBirthColor() === Color.make(255, 0, 0, 255)
        && emitter.setBirthColor(white), "its birth color");
    expect(emitter.setSpin(1, 2) && near(emitter.getSpin().x, 1) && near(emitter.getSpin().y, 2),
        "its spin");
    expect(emitter.setAlphaMode(AlphaMode.BLEND, 0.25) && emitter.getAlphaMode() === AlphaMode.BLEND
        && near(emitter.getAlphaCutoff(), 0.25), "its alpha");
    expect(emitter.setSeed(42) && emitter.getSeed() === 42, "its seed");
    expect(emitter.setEnding(false) && !emitter.isEnding() && emitter.setLingering(true)
        && emitter.isLingering(), "ending, lingering");
    expect(emitter.prewarm(0.5) && emitter.burst(8) && emitter.getCount() >= 8,
        "prewarmed, and a burst");
    expect(emitter.clear() && emitter.getCount() === 0, "its particles cleared");
    expect(emitter.burstAt(4, 30, 40) && emitter.getCount() === 4 && !emitter.burstAt(-1, 0, 0),
        "a burst at a place");
    emitter.clear();
    emitter.burst(8);

    const gone = Actor.create();
    gone.destroy(ActorDestroy.DESTROY_CHILDREN);
    expect(gone.getKind() === ActorKind.NONE, "an actor destroyed");
    expect(tiles.setSampling(TextureWrap.REPEAT, TextureWrap.CLAMP, TextureFilter.NEAREST)
        && tiles.getWrapU() === TextureWrap.REPEAT && tiles.getWrapV() === TextureWrap.CLAMP
        && tiles.getFilter() === TextureFilter.NEAREST, "a texture's sampling");
}

function scenes() {
    Behavior.register("Title", Title);
    behaviorsRunning = true;
    const title = Scene.create(), play = Scene.create(), pauseMenu = Scene.create(), loading = Scene.create();
    const playLayer = Layer2d.create();
    expect(title !== null && play.scene.addLayer(playLayer) && play.scene.getLayerCount() === 1
        && play.scene.getLayer(0) === playLayer, "scenes, one with a layer");
    title.addBehavior("Title");
    expect(Stage.setTransition(Transition.NONE, 0) && Stage.getTransition() === Transition.NONE
        && Stage.getTransitionSeconds() === 0, "changes at once");
    Stage.setTransitionColor(Color.make(0, 0, 0, 255));
    expect(Stage.getTransitionColor() === Color.make(0, 0, 0, 255) && Stage.setTransitionEase(Easing.QUAD_OUT)
        && Stage.getTransitionEase() === Easing.QUAD_OUT, "the transition's color and ease");
    expect(Stage.pushScene(title) && Stage.getTopScene() === title && Stage.getSceneCount() === 1 && Stage.getScene(0) === title, "a title pushed");
    expect(Stage.replaceScene(play) && Stage.getTopScene() === play, "replaced by play");
    expect(pauseMenu.scene.setOpaque(false) && !pauseMenu.scene.isOpaque() && pauseMenu.scene.setPausing(true)
        && pauseMenu.scene.isPausing(), "a pause menu over it");
    expect(Stage.pushScene(pauseMenu) && playLayer.isPausedInTree() && Stage.popScene() && !playLayer.isPausedInTree(),
        "pushed, play paused; popped");
    expect(Stage.setLoadingScene(loading) && Stage.getLoadingScene() === loading && Stage.getLoadProgress() === 1
        && !Stage.isChanging() && Stage.getChangeProgress() === 0, "a loading scene; nothing changing");
    expect(!play.scene.isWaitLoads() && play.scene.setWaitLoads(true) && play.scene.isWaitLoads()
        && play.scene.setWaitLoads(false), "waiting for every load, or not");
    expect(play.scene.setAssets(0) && play.scene.getAssets() === null && play.scene.removeLayer(playLayer),
        "no assets; a layer removed");
    Stage.draw();
    Stage.setLoadingScene(0);
    // resources owned by a scene: the stage set the one on top; a level's own, freed with it
    expect(Resource.getOwner() === play, "the scene on top is the resource owner");
    const level = Scene.create();
    expect(Resource.setOwner(level) && Resource.getOwner() === level, "a level's scene the owner");
    const levelTexture = Texture.createBlank(4, 4);
    level.destroy(ActorDestroy.DESTROY_CHILDREN);
    expect(Resource.getStatus(levelTexture) === ResourceStatus.NONE && Resource.getOwner() === null,
        "destroyed: its texture freed without a release, and no owner");
    expect(Resource.setOwner(play), "the owner the stage set, again");
}

function ecs() {
    scenes();
    Behavior.register("Rock", Rock);
    Behavior.register("Ticker", Ticker);
    for (const as of ["on", "off"]) {
        const actor = Actor.create();
        actor.addBehavior("Ticker");
        actor.setName(as);
        actor.setEnabled(as === "on");
    }
    sceneFile = SceneFile.create("scenes/field.scene");
    pauseScene = Scene.createFromFile("scenes/pause.scene");
    expect(pauseScene !== null && pauseScene.scene.getFile() !== null, "a scene made from its file");
    const ship = Shape2d.create();
    ship.setParent(world);
    expect(ship.setName("probe ship") && world.findActor("probe ship") === ship, "named");
    expect(ship.setTransform(100, 100, 0, 0, 0, 0, 1, 1, 1) && ship.snap(), "a transform, snapped");
    for (const c of [Component.MOTION, Component.BOUNDS, Component.LIFETIME, Component.COLLIDER, Component.VOICE])
        expect(ship.addComponent(c) && ship.hasComponent(c), `a component: ${c}`);
    expect(Actor.getCount() >= 1 && ship.getVoice() !== null, "counted, and its voice");
    const motion = ship;
    expect(motion.motion.setVelocity(1, 0, 0) && near(motion.motion.getVelocity().x, 1), "a velocity");
    expect(motion.motion.setSpin(0, 0, 1) && near(motion.motion.getSpin().z, 1), "a spin");
    expect(motion.motion.setDamping(0.1) && near(motion.motion.getDamping(), 0.1), "damping");
    expect(motion.motion.setMaxSpeed(50) && near(motion.motion.getMaxSpeed(), 50), "a top speed");
    const bounds = ship;
    expect(bounds.bounds.setRect(0, 0, 640, 360) && near(bounds.bounds.getRect().z, 640), "bounds");
    expect(bounds.bounds.setMode(BoundsMode.BOUNCE) && bounds.bounds.getMode() === BoundsMode.BOUNCE, "bouncing");
    expect(bounds.bounds.setMode(BoundsMode.WRAP) && bounds.bounds.getMode() === BoundsMode.WRAP, "wrapping");
    expect(bounds.bounds.setMargin(10) && near(bounds.bounds.getMargin(), 10), "a margin");
    expect(bounds.bounds.setVisibleArea(true) && bounds.bounds.isVisibleArea(), "bounds the visible area");
    expect(bounds.bounds.setRect(0, 0, 640, 360) && !bounds.bounds.isVisibleArea(), "until a rectangle is set");
    const life = ship;
    expect(life.lifetime.setSeconds(100) && near(life.lifetime.getSeconds(), 100), "a lifetime");
    const collider = ship;
    expect(collider.collider.setRadius(8) && near(collider.collider.getRadius(), 8), "a collider");
    expect(collider.collider.setCollisionLayer(2) && collider.collider.getCollisionLayer() === 2 && collider.collider.setCollisionMask(1)
        && collider.collider.getCollisionMask() === 1, "its layers");
    collider.collider.getOverlaps([ship]);
    expect(collider.collider.setRectangle(16, 8) && collider.collider.getShape() === ColliderShape.RECTANGLE
        && near(collider.collider.getSize().x, 16), "a rectangle collider");
    expect(collider.collider.setPolygon([0, 0, 8, 0, 8, 8]) && collider.collider.getShape() === ColliderShape.POLYGON
        && collider.collider.getPoints(zeros(6)) === 6, "a polygon collider");
    expect(collider.collider.setSegment(0, 0, 0, 8) && collider.collider.getShape() === ColliderShape.SEGMENT, "a segment collider");
    expect(collider.collider.setOffset(1, 2) && near(collider.collider.getOffset().y, 2) && collider.collider.setOffset(0, 0),
        "an offset");
    expect(collider.collider.setBox(8, 8, 8) && collider.collider.getShape() === ColliderShape.BOX
        && collider.collider.getBox().z === 8, "a box collider");
    expect(collider.collider.getPush(ship).x === 0 && collider.collider.getPush3d(ship).z === 0
        && collider.collider.setRadius(8), "no push from itself; a circle again");
    {
        const hero = Actor.create();
        expect(hero.addComponent(Component.ARCADE2D), "a 2D body");
        const body = hero;
        expect(body.arcade2d.setSize(12, 20) && near(body.arcade2d.getSize().y, 20) && body.arcade2d.setVelocity(3, 0)
            && near(body.arcade2d.getVelocity().x, 3), "its size and velocity");
        expect(body.arcade2d.setGravity(900) && near(body.arcade2d.getGravity(), 900) && body.arcade2d.setMaxFallSpeed(600)
            && near(body.arcade2d.getMaxFallSpeed(), 600) && body.arcade2d.setSolidMask(1) && body.arcade2d.getSolidMask() === 1,
            "its gravity, fall, mask");
        expect(!body.arcade2d.isGrounded() && !body.arcade2d.isBlockedLeft() && !body.arcade2d.isBlockedRight()
            && !body.arcade2d.isBlockedAbove() && body.arcade2d.getAirTime() === 0, "not touching anything yet");
        const ground = Actor.create();
        expect(ground.arcade2d.setGrid([0, 1, 1, 1], 2, 16, 0, 0) && ground.arcade2d.getGridCell(1, 0) === 1
            && ground.arcade2d.setGridCell(0, 0, 1) && ground.arcade2d.clearGrid(), "a grid of solid cells");
        ground.destroy(ActorDestroy.DESTROY_CHILDREN);
        hero.destroy(ActorDestroy.DESTROY_CHILDREN);
    }
    {
        const body = Actor.create();
        expect(body.addComponent(Component.ARCADE3D), "a 3D body");
        expect(body.arcade3d.setSize(1, 2, 1) && near(body.arcade3d.getSize().y, 2) && body.arcade3d.setVelocity(0, 0, 3)
            && near(body.arcade3d.getVelocity().z, 3), "its size and velocity");
        expect(body.arcade3d.setGravity(30) && near(body.arcade3d.getGravity(), 30) && body.arcade3d.setMaxFallSpeed(40)
            && near(body.arcade3d.getMaxFallSpeed(), 40) && body.arcade3d.setSolidMask(1) && body.arcade3d.getSolidMask() === 1,
            "its gravity, fall, mask");
        expect(!body.arcade3d.isGrounded() && body.arcade3d.getBlocked().y === 0 && body.arcade3d.getAirTime() === 0,
            "not touching anything yet");
        expect(body.arcade3d.setCapsule(0.35, 1.8) && body.arcade3d.getShape() === Arcade3dShape.CAPSULE
            && near(body.arcade3d.getCapsule().y, 1.8) && body.arcade3d.setStepHeight(0.4)
            && near(body.arcade3d.getStepHeight(), 0.4) && body.arcade3d.setMaxSlope(0.5) && near(body.arcade3d.getMaxSlope(), 0.5)
            && body.arcade3d.getGroundNormal().y === 0, "a capsule, its step and slope; no ground yet");
        {
            const level = Actor.create();
            level.addComponent(Component.COLLIDER);
            expect(level.collider.setMesh() && level.collider.getShape() === ColliderShape.MESH, "a mesh collider");
            level.destroy(ActorDestroy.DESTROY_CHILDREN);
        }
        const ground = Actor.create();
        expect(ground.arcade3d.setGrid([1, 1, 1, 1], 2, 2, 1, 0, 0, 0) && ground.arcade3d.getGridCell(1, 1, 0) === 1
            && ground.arcade3d.setGridCell(0, 0, 0, 0) && ground.arcade3d.setGridFromHeights([1, 2], 2, 1, 0, 0, 0)
            && ground.arcade3d.getGridCell(1, 0, 1) === 1 && ground.arcade3d.clearGrid(), "a grid of solid cells, and heights");
        ground.destroy(ActorDestroy.DESTROY_CHILDREN);
        body.destroy(ActorDestroy.DESTROY_CHILDREN);
    }
    {
        const room = Actor.create(), post = Actor.create();
        post.setParent(room);
        post.addComponent(Component.COLLIDER);
        post.collider.setBox(2, 2, 2);
        post.setPosition(5, 0, 0);
        const near3 = [0, 0];
        const hits3 = zeros(7);
        expect(room.collider.overlapSphere(0, 0, 0, 4.5, -1, near3) === 1 && near3[0] === post.handle
            && room.collider.castRay(0, 0, 0, 1, 0, 0, 10, -1, near3, hits3) === 1 && near(hits3[6], 4),
            "the colliders' query: a box within a radius, and met by a ray");
        room.destroy(ActorDestroy.DESTROY_CHILDREN);
    }
    expect(collider.isCollidable() && collider.setCollidable(false) && !collider.isCollidable()
        && collider.setCollidable(true), "a collider switched off and on");
    const id = ship.addBehavior("Probe");
    const second = ship.addBehavior("Probe");
    expect(id === 1 && second === 2 && ship.getBehaviorCount() === 2 && ship.getBehavior(1) === second
        && ship.findBehavior("Probe") === id, "two behaviors of a name");
    const behavior = ship;
    expect(behavior.getBehaviorName(id) === "Probe", "a behavior's name");
    expect(behavior.behaviors.setParam(id, "speed", "3.5") && behavior.behaviors.hasParam(id, "speed")
        && behavior.behaviors.getParam(id, "speed") === "3.5" && near(behavior.behaviors.getParamNumber(id, "speed"), 3.5)
        && !behavior.behaviors.hasParam(second, "speed"), "a parameter, its own");
    expect(behavior.behaviors.getParamCount(id) === 1 && behavior.behaviors.getParamKey(id, 0) === "speed",
        "the parameters listed");
    expect(behavior.behaviors.setParam(second, "self", "@.") && behavior.behaviors.getParamActor(second, "self") === ship
        && behavior.behaviors.getParamActor(id, "speed") === null, "a parameter referring to an actor");
    expect(ship.removeBehavior(second) && ship.getBehaviorCount() === 1, "a behavior removed");
    expect(ship.removeComponent(Component.LIFETIME) && !ship.hasComponent(Component.LIFETIME), "a component removed");
    expect(Actor.countWithBehavior("Probe") === 1 && Actor.findWithBehavior("Probe", [0]) === 1, "behaviors found");
    const found = [ship];
    expect(Actor.countWithComponent(Component.COLLIDER) >= 1 && Actor.findWithComponent(Component.COLLIDER, found) === 1,
        "components found");
    World.getEventCount();
    const doomed = Actor.create();
    doomed.addComponent(Component.LIFETIME);
    doomed.destroy(ActorDestroy.DESTROY_CHILDREN);
    expect(doomed.getKind() === ActorKind.NONE && !doomed.hasComponent(Component.LIFETIME), "an actor destroyed");
}

function physics() {
    expect(Physics3d.setGravity(0, -9.81, 0) && near(Physics3d.getGravity().y, -9.81), "physics started, its gravity");
    const floor = Actor.create();
    floor.setParent(layer3d);
    expect(floor.addComponent(Component.BODY3D) && floor.hasComponent(Component.BODY3D), "a body");
    const body = floor;
    expect(body.body3d.setType(Body3dType.STATIC) && body.body3d.getType() === Body3dType.STATIC, "static");
    expect(body.body3d.setShape(Body3dShape.BOX, 50, 1, 50) && body.body3d.getShape() === Body3dShape.BOX
        && near(body.body3d.getSize().x, 50), "a box");
    expect(body.body3d.setMass(0) && body.body3d.getMass() === 0 && body.body3d.setFriction(0.8) && near(body.body3d.getFriction(), 0.8),
        "mass, friction");
    expect(body.body3d.setBounce(0.1) && near(body.body3d.getBounce(), 0.1) && body.body3d.setDamping(0.1, 0.2)
        && near(body.body3d.getDamping().y, 0.2), "bounce, damping");
    expect(body.body3d.setCollisionLayer(4) && body.body3d.getCollisionLayer() === 4 && body.body3d.setCollisionMask(3) && body.body3d.getCollisionMask() === 3,
        "its layer and mask");
    expect(body.body3d.getModel() === null && body.body3d.setModel(body) && body.body3d.getModel() === body
        && body.body3d.setModel(null) && body.body3d.getModel() === null, "what a body's shape is read from");
    expect(body.body3d.setOffset(0, 0.5, 0) && near(body.body3d.getOffset().y, 0.5) && body.body3d.setMassOffset(0, -0.2, 0)
        && near(body.body3d.getMassOffset().y, -0.2), "its offsets");
    const racer = Actor.create(); // named apart from the glTF file's car
    racer.setParent(layer3d);
    racer.setPosition(0, 1, 0);
    racer.addComponent(Component.BODY3D);
    const carBody = racer;
    expect(carBody.body3d.setVelocity(0, 0, 1) && near(carBody.body3d.getVelocity().z, 1) && carBody.body3d.setSpin(0, 1, 0)
        && near(carBody.body3d.getSpin().y, 1) && carBody.body3d.addImpulse(0, 0, 10) && !carBody.body3d.isSleeping(), "moving");
    const wheels = Array.from({ length: 4 }, () => Actor.create());
    for (let i = 0; i < 4; i++) {
        wheels[i].setParent(racer);
        wheels[i].setPosition(i % 2 === 0 ? -0.8 : 0.8, -0.2, i < 2 ? 1.4 : -1.4);
    }
    expect(racer.addComponent(Component.VEHICLE), "a vehicle");
    const vehicle = racer;
    expect(vehicle.vehicle.setWheels(wheels.map((wheel) => wheel.handle)) && vehicle.vehicle.getWheelCount() === 4 && vehicle.vehicle.getWheel(0) === wheels[0],
        "its wheels");
    expect(vehicle.vehicle.setWheelSize(0.34, 0.22) && vehicle.vehicle.setSuspension(0.3, 1.6, 0.5) && vehicle.vehicle.setSteering(0.5)
        && vehicle.vehicle.setGrip(1.2), "its wheels' settings");
    expect(vehicle.vehicle.setAntiRoll(4000) && near(vehicle.vehicle.getAntiRoll(), 4000), "its anti-roll bars");
    expect(near(vehicle.vehicle.getWheelSize().x, 0.34) && near(vehicle.vehicle.getSuspension().y, 1.6)
        && near(vehicle.vehicle.getSteering(), 0.5) && near(vehicle.vehicle.getGrip(), 1.2), "read back");
    expect(vehicle.vehicle.setEngine(420, 7000) && vehicle.vehicle.setGears([3.2, 2.1, 1.5])
        && vehicle.vehicle.setDrive(VehicleDrive.REAR), "its drive train");
    expect(near(vehicle.vehicle.getEngine().x, 420) && vehicle.vehicle.getGearCount() === 3 && near(vehicle.vehicle.getGearRatio(1), 2.1)
        && vehicle.vehicle.getDrive() === VehicleDrive.REAR, "its drive train read back");
    expect(vehicle.vehicle.setInput(1, 0, 0, false), "its intent");
    vehicle.vehicle.getSpeed();
    vehicle.vehicle.getRpm();
    vehicle.vehicle.getGear();
    vehicle.vehicle.getWheelSlip(0);
    expect(vehicle.vehicle.reset(), "reset");
    const found = zeros(4);
    const hits = zeros(28);
    Physics3d.castRay(0, 10, 0, 0, -1, 0, 20, 0x7FFF, found, hits);
    Physics3d.castSphere(0, 10, 0, 0.5, 0, -1, 0, 20, 0x7FFF, found, hits);
    Physics3d.overlapSphere(0, 0, 0, 1, 0x7FFF, found);
    Physics3d.overlapBox(0, 0, 0, 1, 1, 1, 0x7FFF, found);
    const walker = Actor.create();
    walker.setParent(layer3d);
    walker.setPosition(10, 3, 0);
    walker.addComponent(Component.BODY3D);
    const character = walker;
    expect(character.body3d.setType(Body3dType.CHARACTER) && character.body3d.setShape(Body3dShape.CAPSULE, 0.4, 1.8, 0),
        "a character");
    expect(character.body3d.setStepHeight(0.25) && near(character.body3d.getStepHeight(), 0.25) && character.body3d.setMaxSlope(0.7)
        && near(character.body3d.getMaxSlope(), 0.7), "its step and slope");
    expect(!character.body3d.isGrounded() && character.body3d.getGroundNormal().y === 0, "not yet standing");
}

function physics2d() {
    expect(Physics2d.setUnitsPerMeter(32) && Physics2d.getUnitsPerMeter() === 32, "2D physics in pixels: 32 a meter");
    expect(Physics2d.setGravity(0, 314) && near(Physics2d.getGravity().y, 314), "2D physics started, its gravity");
    const ground = Actor.create();
    ground.setParent(world);
    ground.setPosition(0, 400, 0);
    expect(ground.addComponent(Component.BODY2D) && ground.hasComponent(Component.BODY2D), "a 2D body");
    expect(ground.body2d.setType(Body2dType.STATIC) && ground.body2d.getType() === Body2dType.STATIC, "static");
    expect(ground.body2d.setPoints([-300, 0, 300, 0]) && ground.body2d.getPoints(zeros(4)) === 4
        && ground.body2d.setShape(Body2dShape.CHAIN, 0, 0) && ground.body2d.getShape() === Body2dShape.CHAIN, "a chain");
    expect(ground.body2d.setOffset(0, 2) && near(ground.body2d.getOffset().y, 2), "its offset");
    const crate = Actor.create();
    crate.setParent(world);
    crate.setPosition(0, 300, 0);
    crate.addComponent(Component.BODY2D);
    expect(crate.body2d.setShape(Body2dShape.BOX, 32, 32) && near(crate.body2d.getSize().x, 32), "a crate");
    expect(crate.body2d.setMass(2) && crate.body2d.getMass() === 2 && crate.body2d.setFriction(0.4)
        && near(crate.body2d.getFriction(), 0.4), "mass, friction");
    expect(crate.body2d.setRollingResistance(0.02) && near(crate.body2d.getRollingResistance(), 0.02), "rolling resistance");
    expect(crate.body2d.setBounce(0.2) && near(crate.body2d.getBounce(), 0.2) && crate.body2d.setDamping(0.1, 0.3)
        && near(crate.body2d.getDamping().y, 0.3), "bounce, damping");
    expect(crate.body2d.setGravityScale(0.5) && crate.body2d.getGravityScale() === 0.5
        && crate.body2d.setFixedRotation(true) && crate.body2d.isFixedRotation()
        && crate.body2d.setBullet(true) && crate.body2d.isBullet(), "gravity scale, fixed rotation, a bullet");
    expect(crate.body2d.setCollisionLayer(2) && crate.body2d.getCollisionLayer() === 2 && crate.body2d.setCollisionMask(3) && crate.body2d.getCollisionMask() === 3,
        "its layer and mask");
    expect(crate.body2d.setVelocity(10, 0) && near(crate.body2d.getVelocity().x, 10) && crate.body2d.setSpin(1)
        && near(crate.body2d.getSpin(), 1) && crate.body2d.addImpulse(0, -5) && !crate.body2d.isSleeping(), "moving");
    const hero = Actor.create();
    hero.setParent(world);
    hero.setPosition(-100, 300, 0);
    hero.addComponent(Component.BODY2D);
    expect(hero.body2d.setType(Body2dType.CHARACTER) && hero.body2d.setShape(Body2dShape.CAPSULE, 10, 48)
        && hero.body2d.getType() === Body2dType.CHARACTER, "a 2D character");
    expect(hero.body2d.setStepHeight(8) && hero.body2d.getStepHeight() === 8 && hero.body2d.setMaxSlope(0.7)
        && near(hero.body2d.getMaxSlope(), 0.7), "its step and slope");
    expect(!hero.body2d.isGrounded() && hero.body2d.getGroundNormal().y === 0, "not yet standing");
    const found = zeros(4);
    const hits = zeros(20);
    Physics2d.castRay(0, 0, 0, 1, 500, 0x7FFF, found, hits);
    Physics2d.castCircle(0, 0, 8, 0, 1, 500, 0x7FFF, found, hits);
    Physics2d.overlapCircle(0, 300, 20, 0x7FFF, found);
    Physics2d.overlapBox(0, 300, 40, 40, 0x7FFF, found);
    const door = Actor.create();
    door.setParent(world);
    door.setPosition(100, 300, 0);
    door.addComponent(Component.BODY2D);
    expect(door.addComponent(Component.JOINT2D) && door.joint2d.setType(Joint2dType.REVOLUTE)
        && door.joint2d.getType() === Joint2dType.REVOLUTE, "a 2D joint");
    expect(door.joint2d.setTarget(crate) && door.joint2d.getTarget() === crate && door.joint2d.setTarget(0), "its target");
    expect(door.joint2d.setAnchor(-16, 0) && door.joint2d.getAnchor().x === -16 && door.joint2d.setTargetAnchor(4, 0)
        && door.joint2d.getTargetAnchor().x === 4, "its anchors");
    expect(door.joint2d.setAxis(0, 2) && door.joint2d.getAxis().y === 1 && door.joint2d.setLength(20)
        && door.joint2d.getLength() === 20, "its axis, its length");
    expect(door.joint2d.setLimits(-1, 1) && door.joint2d.getLimits().y === 1 && door.joint2d.setLimited(false)
        && !door.joint2d.isLimited(), "its limits");
    expect(door.joint2d.setMotor(2, 50) && door.joint2d.getMotor().y === 50 && door.joint2d.setSpring(4, 0.7)
        && near(door.joint2d.getSpring().y, 0.7), "its motor, its spring");
    expect(door.joint2d.setCollideConnected(true) && door.joint2d.isCollideConnected() && door.joint2d.setBreakForce(1e6)
        && door.joint2d.getBreakForce() === 1e6 && !door.joint2d.isBroken(), "colliding, its break force");
    expect(door.joint2d.getAngle() === 0 && door.joint2d.getTranslation() === 0, "not yet created");
}

let target = 0;
let targetRead = 0;
let screenRead = 0;

/** A render target: drawn into with the layer through another camera, then on the screen. */
// A navmesh built from a floor the frame after its actor is added, a path found across it, and an
// agent that walks on it.
let navmesh = null, navFloor = null, hunter = null;
function navigation() {
    if (frames === 4) {
        navFloor = Actor.create();
        const slab = Mesh.createCube(10, 1, 10), floor = Model.create(slab);
        Resource.release(slab);
        floor.setPosition(0, -0.5, 0);
        floor.setParent(navFloor);
        navmesh = Navmesh.create();
        expect(navmesh !== null && navmesh.setAgent(0.4, 1.8, 0.4, 45) && near(navmesh.getAgent().y, 1.8)
            && navmesh.addActor(navFloor) && Resource.getStatus(navmesh) === ResourceStatus.PENDING,
            "a navmesh for an agent, PENDING once its floor is added");
    }
    if (frames === 6) {
        const corners = zeros(3 * 8);
        expect(navmesh.getCrowding() === 1 && navmesh.setCrowding(2) && navmesh.getCrowding() === 2, "its crowding");
        expect(Resource.getStatus(navmesh) === ResourceStatus.READY && navmesh.findPath(-3, 0, -3, 3, 0, 3, corners) === 2
            && near(corners[3], 3) && near(corners[5], 3), "built, and a straight path across it");
        hunter = Actor.create();
        const agent = hunter.navAgent;
        hunter.addComponent(Component.ARCADE3D);
        expect(!agent.isSteered() && agent.add(navmesh) && agent.isSteered() && !agent.hasArrived(), "an agent on it");
        expect(agent.setSpeed(4) && agent.getSpeed() === 4 && agent.setReach(0.25) && agent.getReach() === 0.25,
            "its speed and its reach");
        expect(agent.setTargetActor(navFloor) && agent.getTargetActor() === navFloor && agent.clearTarget()
            && agent.getTargetActor() === null, "an actor to follow, and cleared");
        expect(agent.setSteered(false) && agent.setSteered(true) && agent.setTarget(3, 0, 0)
            && near(agent.getTarget().x, 3), "a place to walk to");
        Resource.release(navmesh);
    }
    if (frames === 20) {
        expect(hunter.getPosition().x > 0 && hunter.navAgent.getVelocity().x > 0, "it walks there");
        expect(hunter.navAgent.remove() && !hunter.navAgent.remove(), "and is removed, its navmesh with it");
        hunter.destroy(ActorDestroy.DESTROY_CHILDREN);
        navFloor.destroy(ActorDestroy.DESTROY_CHILDREN);
    }
}

function renderTarget() {
    target = Texture.createTarget(64, 48);
    expect(target !== null && target.getWidth() === 64, "a render target");
    expect(Render.setTargetMsaaSamples(target, 4) && Render.getTargetMsaaSamples(target) === 4
        && Render.setTargetMsaaSamples(target, 0) && !Render.setTargetMsaaSamples(target, 2), "its samples");
    expect(Render.setTargetClearColor(target, Color.get(ColorStock.DARKGRAY))
        && Render.getTargetClearColor(target) === Color.get(ColorStock.DARKGRAY), "its clear color");
    expect(!Render.beginTarget(tiles) && Render.beginTarget(target), "a texture that isn't a target refused, a target begun");
    expect(Render.getWidth() === 64 && Render.getHeight() === 48 && Render.getDpiScale() === 1, "inside it, its size");
    layer3d.drawWith(camera3d);
    Render.endTarget();
    Draw.texture(target, 220, 4, 64, 48, Color.get(ColorStock.WHITE));
    targetRead = target.read();
    screenRead = Render.readScreen();
    tilesRead = tiles.read();
    expect(targetRead.getStatus() === TextureReadStatus.PENDING
        && tilesRead.getStatus() === TextureReadStatus.PENDING, "a target read back, PENDING, and a texture of a file");
}

/** Images on the CPU: made in code (each generator), a pixel read and set, their bytes, a
 * texture made from one, saved as a PNG, and one loaded from a file (checked once READY). */
function images() {
    const red = Color.get(ColorStock.RED), blue = Color.get(ColorStock.BLUE), green = Color.get(ColorStock.GREEN);
    const black = Color.get(ColorStock.BLACK), white = Color.get(ColorStock.WHITE);
    checks = Image.createChecked(8, 4, 2, 2, red, blue);
    expect(checks !== null && Resource.getStatus(checks) === ResourceStatus.READY && checks.getKindName() === "gfx.image",
        "an image made in code: READY at once");
    expect(checks.getWidth() === 8 && checks.getHeight() === 4 && checks.getDataSize() === 128
        && checks.getData().length === 128, "its size, and its bytes");
    expect(checks.getPixel(0, 0) === red && checks.getPixel(2, 0) === blue && checks.getPixel(2, 2) === red, "checks");
    expect(checks.setPixel(1, 1, green) && checks.getPixel(1, 1) === green && !checks.setPixel(8, 0, green)
        && checks.getPixel(-1, 0) === 0, "a pixel set and read; outside it refused");
    const ramp = Image.createGradientLinear(4, 2, 0, black, white);
    expect(ramp.getPixel(0, 1) === black && ramp.getPixel(3, 0) === white, "a linear gradient's ends");
    const radial = Image.createGradientRadial(5, 5, 0, white, black), square = Image.createGradientSquare(5, 5, 0, white, black);
    expect(radial.getPixel(2, 2) === white && radial.getPixel(0, 0) === black && square.getPixel(2, 2) === white
        && square.getPixel(4, 2) === black, "radial and square gradients: the middle inner, the edges outer");
    const flat = Image.createColor(2, 2, green);
    expect(flat.getPixel(1, 1) === green, "a color");
    const noise = Image.createWhiteNoise(16, 16, 0.5, 7), perlin = Image.createPerlinNoise(16, 16, 0, 0, 2, 7);
    const cells = Image.createCellular(16, 16, 4, 7);
    expect(sameBytes(noise.getData(), Image.createWhiteNoise(16, 16, 0.5, 7).getData())
        && sameBytes(perlin.getData(), Image.createPerlinNoise(16, 16, 0, 0, 2, 7).getData())
        && sameBytes(cells.getData(), Image.createCellular(16, 16, 4, 7).getData()),
        "noise: the same for a seed");
    checksTexture = Texture.createFromImage(checks);
    expect(checksTexture !== null && checksTexture.getWidth() === 8 && !checksTexture.writeImage(checks),
        "a texture from an image; written once in its frame");
    const saved = checks.save("feature-image.png");
    expect(saved !== null, "an image saved as a PNG");
    saved.destroy();
    Fs.remove("feature-image.png").destroy();
    picture = Image.create("textures/tiles.png");
    expect(Resource.getStatus(picture) === ResourceStatus.PENDING && picture.getWidth() === 0, "an image from a file, PENDING");
    for (const image of [ramp, radial, square, flat, noise, perlin, cells])
        Resource.release(image);
}

/** The read, the frame after: DONE with the target's pixels, or FAILED with no GPU (headless). */
function targetReadBack() {
    const status = targetRead.getStatus();
    const done = status === TextureReadStatus.DONE;
    const data = targetRead.getData();
    const width = targetRead.getWidth(), height = targetRead.getHeight(), size = targetRead.getDataSize();
    expect(done || status === TextureReadStatus.FAILED, "read in the next frame");
    expect(done ? width === 64 && height === 48 && size === 64 * 48 * 4 && data.length === size
        : width === 0 && height === 0 && size === 0, "DONE: its pixels, 4 bytes each; FAILED: none");
    expect(targetRead.destroy() && !targetRead.isAlive(), "the read destroyed");
    { // a file's texture read: DONE where there is a GPU and it was READY in time, and made an image
        const tilesDone = tilesRead.getStatus() === TextureReadStatus.DONE;
        expect(tilesDone || tilesRead.getStatus() === TextureReadStatus.FAILED, "a file's texture read");
        const copy = Image.createFromRead(tilesRead);
        expect(tilesDone ? copy.getWidth() === tilesRead.getWidth() && copy.getDataSize() === tilesRead.getDataSize()
            : copy === null, "an image of the read: its pixels; none of a FAILED read");
        if (tilesDone)
            Resource.release(copy);
        tilesRead.destroy();
    }
    expect(checksTexture.writeImage(checks) && !checksTexture.writeImage(checks),
        "a texture written with an image the frames after it was made; once a frame");
    const screenDone = screenRead.getStatus() === TextureReadStatus.DONE;
    expect(screenDone || screenRead.getStatus() === TextureReadStatus.FAILED, "the screen read as its frame ended");
    const shot = screenRead.save("feature-shot.png");
    expect(screenDone ? shot !== null : shot === null, "a screenshot saved; none from a FAILED read");
    if (screenDone) {
        shot.destroy();
        Fs.remove("feature-shot.png").destroy();
    }
    screenRead.destroy();
}

// ---- the frames ----------------------------------------------------------------------

/** Picking in 3D and 2D, and the pointer over a layer's actors. */
function picking() {
    const hit = zeros(8);
    const cube = Mesh.createCube(1, 1, 1);
    const box = Model.create(cube);
    Resource.release(cube); // the model retains its own
    box.setParent(layer3d);
    box.setPosition(100, 0, 0);
    expect(layer3d.pickRay(100, 0, 10, 0, 0, -1, hit) === box && near(hit[2], 1) && near(hit[6], 0.5)
        && near(hit[7], 9.5), "a ray picks the nearest model: its normal, point, and distance");
    expect(box.pickRay(100, 0, 10, 0, 0, -1, hit) && near(hit[6], 0.5), "a model tested alone");
    expect(layer3d.pickRay(100, 10, 10, 0, 0, -1, hit) === null && hit[7] === 0, "a ray past it: nothing");
    layer3d.pick(320, 180, hit); // the screen's middle: whatever the layer has there
    box.destroy(ActorDestroy.DESTROY_CHILDREN);

    const mark = Shape2d.create();
    mark.setRectangle(20, 20);
    mark.setPosition(600, 300, 0);
    mark.setParent(hud);
    expect(hud.pick(605, 307, hit) === mark && near(hit[2], 5) && near(hit[3], 7), "a 2D pick, its own point");
    expect(hud.pick(500, 300, hit) === null, "a 2D miss");
    const pointer = hud;
    expect(pointer.pointer.setInteractive(true) && pointer.pointer.isInteractive(), "the HUD under the pointer");
    Pointer.getHovered();
    Pointer.getHeld();
    const over = mark;
    expect(over.pointer.getHoverState() !== InputState.PRESSED || Pointer.getHovered() === mark, "its hover state");
    expect(over.pointer.getPressState() === InputState.UP && !over.pointer.isClicked(), "no press, no click without input");
    expect(pointer.pointer.setInteractive(false) && !pointer.pointer.isInteractive(), "and taken off");
    mark.destroy(ActorDestroy.DESTROY_CHILDREN);
}

function tick() {}

function frame() {
    frames++;
    echoStep();
    Physics3d.drawBodies(Color.get(ColorStock.YELLOW)); // outside a 3D drawing: nothing, but reached
    world.draw();
    Physics2d.drawBodies(world, Color.get(ColorStock.YELLOW));
    hud.draw();
    Draw.rectangle(4, 4, 20, 10, Color.get(ColorStock.RED));
    Draw.rectangleLines(4, 20, 20, 10, 1, Color.get(ColorStock.GREEN));
    Draw.rectangleRounded(30, 4, 30, 16, 6, 0, Color.get(ColorStock.RED));
    Draw.rectangleRoundedLines(30, 24, 30, 16, 6, 4, 2, Color.get(ColorStock.GREEN));
    Draw.border(30, 44, 30, 16, 1, 2, 3, 4, 6, 6, 0, 0, Color.get(ColorStock.GREEN));
    Draw.line(0, 0, 30, 30, 2, Color.get(ColorStock.BLUE));
    Draw.circle(50, 50, 5, Color.get(ColorStock.YELLOW));
    Draw.circleLines(70, 50, 5, 1, Color.get(ColorStock.ORANGE));
    Draw.triangle(80, 80, 90, 80, 85, 90, Color.get(ColorStock.PURPLE));
    expect(Draw.polyline([0, 100, 20, 110, 40, 100], false, 2, Color.get(ColorStock.WHITE)), "a polyline");
    expect(Draw.spline(SplineKind.CATMULL_ROM, [0, 100, 20, 110, 40, 100, 60, 110], 8, 2, Color.get(ColorStock.WHITE)),
        "a spline drawn");
    Draw.textureNineSlice(tiles, 0, 0, 16, 16, 4, 4, 4, 4, 10, 10, 80, 40, Color.get(ColorStock.WHITE));
    Draw.textureTiled(tiles, 0, 0, 16, 16, 10, 60, 50, 20, 1, Color.get(ColorStock.WHITE));
    expect(Draw.texturePolygon(tiles, [0, 0, 10, 0, 0, 10], [0, 0, 1, 0, 0, 1], Color.get(ColorStock.WHITE)), "a textured polygon");
    expect(Draw.setBlendMode(AlphaMode.MULTIPLY) && Draw.getBlendMode() === AlphaMode.MULTIPLY && Draw.setBlendMode(AlphaMode.BLEND),
        "immediate mode's blend mode");
    expect(Render.getDrawCalls() >= 0 && Render.getTriangleCount() >= 0 && Render.getGpuBytes() >= 0, "frame stats");
    expect(!Render.isContextLost() && !Render.isContextRestored(), "the GPU's context not lost or restored");
    expect(Draw.polygon([100, 100, 120, 100, 110, 115], Color.get(ColorStock.WHITE)), "a polygon drawn");
    Render.pushClip(0, 0, 200, 200);
    Draw.text(font, "feature-test", 4, 120, 14, Color.get(ColorStock.WHITE));
    Draw.text(pixelFont, "pixels", 4, 160, 20, Color.get(ColorStock.WHITE));
    Draw.textAligned(font, "right", 200, 140, 14, Color.get(ColorStock.WHITE), TextHalign.RIGHT, TextValign.MIDDLE);
    Draw.texture(tiles, 140, 4, 32, 32, Color.get(ColorStock.WHITE));
    Draw.textureRegion(tiles, 0, 0, 8, 8, 180, 4, 16, 16, Color.get(ColorStock.WHITE));
    const white = Color.get(ColorStock.WHITE);
    Draw.ring(40, 300, 10, 20, 0, 3, white);
    Draw.arc(90, 300, 15, 0, 3, 2, white);
    Draw.ellipse(140, 300, 20, 10, white);
    Draw.ellipseLines(190, 300, 20, 10, 2, white);
    Draw.rectangleGradient(220, 290, 30, 20, white, white, Color.get(ColorStock.RED), Color.get(ColorStock.RED));
    Draw.circleGradient(280, 300, 12, white, Color.get(ColorStock.BLANK));
    Draw.textureRotated(tiles, 0, 0, 8, 8, 320, 300, 16, 16, 0.5, 0.5, 0.3, white);
    Draw.textureFill(tiles, 350, 290, 32, 8, 0.5, DrawFill.LEFT_TO_RIGHT, white);
    Draw.textureFill(tiles, 390, 290, 16, 16, 0.75, DrawFill.CLOCKWISE, white);
    Render.clearDepth(); /* under the clip */
    Render.popClip();
    threeD();
    navigation();
    ui();
    documentSection();
    input();
    replay();
    if (frames === 2) {
        Loop.getFrameDeltaTime();
        Loop.getTickFraction();
        Loop.getFps();
        expect(App.isRunning(), "running");
        expect(!App.enableAutopilot(), "the autopilot enabled only before the run");
        App.isAutopilotEnabled();
        expect(!Debug.isFpsVisible(), "the frame-rate overlay off by default");
        expect(Debug.setFpsStyle(0, 8, 8, 14, Color.get(ColorStock.LIME)) && Debug.getFpsPosition().x === 8
            && Debug.getFpsSize() === 14 && Debug.getFpsFont() === null && Debug.getFpsColor() === Color.get(ColorStock.LIME),
            "its style");
        Debug.setFpsVisible(true);
        expect(Debug.isFpsVisible(), "and shown");
        expect(Debug.getFrameStat(FrameStat.FRAMES) === 0, "frames counted from the first query");
        Debug.startFrameRecording();
        expect(Debug.isFrameRecording(), "the frames recorded");
        expect(Debug.getFramePartTime(FramePart.APP) === 0, "the frame's parts timed from the next frame");
    }
    if (frames === 3) {
        picking();
        targetReadBack();
        expect(Loop.getFrameCost() > 0, "a frame's cost, measured");
        Debug.setFpsVisible(false);
        expect(!Debug.isFpsVisible(), "the overlay hidden");
        expect(Debug.getFrameStat(FrameStat.FRAMES) >= 1 && Debug.getFrameStat(FrameStat.TIME_P95) > 0, "the last frames' stats");
        expect(Debug.stopFrameRecording() && Debug.getRecordedFrameStat(FrameStat.FRAMES) === 0
            && Debug.getRecordedFrameTimes([0, 0], false) === 0, "a recording stopped before its first frame ended");
    }
    if (frames === 4) {
        // the app's part alone above 0: a browser's clock may be too coarse for the drawing's
        expect(Debug.getFramePartTime(FramePart.APP) > 0 && Debug.getFramePartTime(FramePart.DRAW) >= 0,
            "the last frame's app and drawing, timed");
        expect(Debug.getFrameTicks() >= 0, "the ticks it ran");
    }
    waitOnTasks();
    if (!spawned && Resource.getStatus(sceneFile) === ResourceStatus.READY && pauseScene.scene.getLayerCount() > 0) {
        spawned = true;
        expect(pauseScene.scene.getLayerCount() === 1 && !pauseScene.scene.isOpaque()
            && pauseScene.scene.getLayer(0).findActor("title") !== null, "built as its file describes: its layer and settings");
        expect(sceneFile.getActorCount() === 4 && sceneFile.getPrefabCount() === 2 && sceneFile.getPrefabName(0) === "rock"
            && sceneFile.hasPrefab("spark"), "the scene file");
        expect(sceneFile.spawn(world) === 4, "the scene file's actors created");
        const spark = sceneFile.findPrefab("spark");
        expect(spark !== null && spark.isAlive() && spark.spawn(world) !== null, "a prefab found once, spawned");
        const placed = spark.spawnAt(world, 10, 20, 0, 0.5);
        expect(placed !== null && near(placed.getPosition().x, 10) && near(placed.getRotation().z, 0.5),
            "a prefab spawned at a place, turned");
        // the typed layer's SceneFile.spawnPrefab: the prefab found, then spawned or spawned at a place
        expect(sceneFile.findPrefab("spark").spawn(world) !== null
            && near(sceneFile.findPrefab("spark").spawnAt(world, 5, 6, 0, 0).getPosition().y, 6),
            "spawned by name, at its own transform or placed");
        expect(placed.isAlive() && Actor.from(0) === null, "alive; none is null");
        Behavior.tag("Spark");
        expect(World.dump().indexOf("wgf-scene 2") === 0, "the world dumped");
    }
    if (frames >= 30 && spawned && step > 3 && menuDone && !reported
        && (fetched === null || fetched.getStatus() !== HttpTaskStatus.PENDING)
        && (refused.getStatus() !== WebsocketStatus.CONNECTING || Date.now() > refusedBy) && echoDone()
        && Resource.getStatus(robot.getMesh()) !== ResourceStatus.PENDING
        && Resource.getStatus(gems) !== ResourceStatus.PENDING && Resource.getStatus(island) !== ResourceStatus.PENDING
        && Resource.getStatus(pixelFont) !== ResourceStatus.PENDING && Resource.getStatus(picture) !== ResourceStatus.PENDING) {
        expect(Resource.getStatus(picture) === ResourceStatus.READY && picture.getWidth() === tiles.getWidth()
            && picture.getDataSize() === picture.getWidth() * picture.getHeight() * 4,
            "an image from a file READY, at its size");
        expect(pixelFont.getSize() === 10 && pixelFont.measure("AV", 10).x === 11,
            "a bitmap font READY: its own size, A and V kerned a pixel closer");
        finish();
    }
    if (frames > 600 && !reported) {
        const status = (handle) => Resource.getStatus(handle);
        expect(false, `still waiting at frame 600 (scene file ${status(sceneFile)}, spawned ${spawned}, storage step ${step}, `
            + `menu ${menuDone}, fetched ${fetched === null ? "none" : fetched.getStatus()}, `
            + `WebSocket ${refused.getStatus()}, robot ${status(robot.getMesh())}, gems ${status(gems)}, `
            + `island ${status(island)}, bitmap font ${status(pixelFont)}, image ${status(picture)})`);
        finish();
    }
}

function ui() {
    Ui.resetStyle();
    expect(Ui.setStyleColor(UiColor.FOCUS, Color.get(ColorStock.GOLD)) && Ui.getStyleColor(UiColor.FOCUS) === Color.get(ColorStock.GOLD),
        "a style color");
    expect(Ui.setStyleValue(UiValue.GAP, 10) && near(Ui.getStyleValue(UiValue.GAP), 10), "a style value");
    expect(Ui.setStyleFont(font) && Ui.getStyleFont() === font, "the style's font");
    expect(Ui.setStyleTexture(UiColor.BAR, tiles, 2, 2, 2, 2) && Ui.getStyleTexture(UiColor.BAR) === tiles
        && !Ui.setStyleTexture(UiColor.TEXT, tiles, 0, 0, 0, 0), "a part drawn from art");
    expect(Ui.setSkin(UiWidget.SLIDER, UiPart.HANDLE, UiState.NORMAL, tiles, 0, 0, 16, 16)
        && Ui.getSkin(UiWidget.SLIDER, UiPart.HANDLE, UiState.NORMAL) === tiles
        && near(Ui.getSkinSourceRect(UiWidget.SLIDER, UiPart.HANDLE, UiState.NORMAL).z, 16), "a skin, from a texture's region");
    expect(Ui.setSkinBorders(UiWidget.SLIDER, UiPart.HANDLE, UiState.NORMAL, 4, 0, 4, 0)
        && near(Ui.getSkinBorders(UiWidget.SLIDER, UiPart.HANDLE, UiState.NORMAL).z, 4), "its borders: a bar with caps");
    expect(Ui.setSkinTint(UiWidget.SLIDER, UiPart.HANDLE, UiState.NORMAL, Color.get(ColorStock.GOLD))
        && Ui.getSkinTint(UiWidget.SLIDER, UiPart.HANDLE, UiState.NORMAL) === Color.get(ColorStock.GOLD), "its tint");
    expect(Ui.setSkinPatch(UiWidget.SLIDER, UiPart.HANDLE, UiState.NORMAL, UiPatch.TILED)
        && Ui.getSkinPatch(UiWidget.SLIDER, UiPart.HANDLE, UiState.NORMAL) === UiPatch.TILED, "its patches tiled");
    expect(Ui.setTextOffset(UiWidget.BUTTON, UiState.PRESSED, 0, 2) && near(Ui.getTextOffset(UiWidget.BUTTON, UiState.PRESSED).y, 2),
        "a pressed face's text offset");
    expect(Ui.setTextAlign(UiWidget.TILE, UiAlign.START, UiAlign.END) && Ui.getTextAlignX(UiWidget.TILE) === UiAlign.START
        && Ui.getTextAlignY(UiWidget.TILE) === UiAlign.END && Ui.setTextAlign(UiWidget.TILE, UiAlign.CENTER, UiAlign.CENTER),
        "a tile's text at the bottom left, and centered again");
    expect(Ui.setFill(UiWidget.PROGRESS, UiFill.CLIPPED, UiFrom.RIGHT) && Ui.getFill(UiWidget.PROGRESS) === UiFill.CLIPPED
        && Ui.getFillFrom(UiWidget.PROGRESS) === UiFrom.RIGHT, "a fill clipped, from the right");
    if (Ui.begin()) {
        Ui.beginPanel("menu");
        Ui.setPadding(10, 10);
        Ui.label("feature-test", 0);
        Ui.beginBox("row", UiDirection.ROW);
        Ui.setWidth(UiSizing.FIT, 0);
        Ui.setHeight(UiSizing.FIT, 0);
        Ui.setGap(4);
        Ui.setAlign(UiAlign.CENTER, UiAlign.CENTER);
        expect(Ui.setStretch(true), "a row stretching its children");
        Ui.setColor(0);
        Ui.button("a", "A");
        Ui.spacer(8);
        Ui.button("b", "B");
        Ui.endBox();
        expect(Ui.progress(0.5), "a progress bar");
        expect(Ui.toggle("toggle", "Toggle", true) && !Ui.checkbox("check", "Check", false), "a toggle and a checkbox, untouched");
        expect(near(Ui.slider("slider", 3, 0, 10), 3), "a slider, untouched");
        expect(Ui.isEnabled() && Ui.setEnabled(false) && !Ui.isEnabled(), "disabled from here");
        expect(!Ui.iconButton("icon", tiles, "Icon"), "a disabled icon button");
        if (uiIcon === null)
            uiIcon = tiles.createView(16, 0, 16, 16);
        const region = uiIcon.getRegion();
        expect(uiIcon.getSource() === tiles && uiIcon.getWidth() === 16 && region.x === 16 && region.z === 16
            && !Ui.iconButton("view icon", uiIcon, "Icon"), "a disabled icon button, its icon a view of a texture");
        expect(!Ui.imageButton("picture", tiles, 0, picture), "a disabled image button, its mask an image");
        Ui.setEnabled(true);
        expect(Ui.beginGroup("group", "Group") && Ui.separator() && Ui.image(tiles, 16, 16) && Ui.custom("room", 20, 10)
            && Ui.endGroup(), "a group of a separator, an image, and a room of the application's");
        expect(Ui.tabs("tabs", "One\nTwo", 1) === 1 && Ui.choice("choice", "A\nB\nC", 2) === 2 && Ui.combo("combo", "X\nY", 0) === 0,
            "tabs, a choice, and a combo, untouched");
        expect(near(Ui.number("number", 0.5, 0, 1, 0.1), 0.5), "a number, untouched");
        expect(Ui.beginGrid("grid", 2) && !Ui.tile("tile", tiles, "Tile") && !Ui.tile("view tile", uiIcon, "Tile")
            && Ui.endGrid(), "a grid of a tile, and of one of a view");
        expect(Ui.beginScroll("scroll", 120, 40) && Ui.label("A\nB\nC\nD", 0) && Ui.endScroll(), "a scroll area");
        expect(Ui.list("list", "One\nTwo\nThree", 1, 2) === 1 && !Ui.isActivated(), "a list, untouched, its item not activated");
        expect(Ui.dropdown("dropdown", "Low\nHigh", 1) === 1 && Ui.tooltip("Its quality"), "a dropdown, untouched, and a tooltip");
        if (fieldText === null)
            fieldText = TextBuffer.createText("typed");
        if (secretText === null)
            secretText = TextBuffer.createText("");
        expect(!Ui.textField("field", fieldText, "Name", 8) && fieldText.getText() === "typed",
            "a text field, untouched, its buffer's text");
        expect(Ui.setInvalid(true) && Ui.isInvalid() && !Ui.passwordField("secret", secretText, null, 0) && Ui.setInvalid(false)
            && secretText.getText() === "", "an invalid password field, empty");
        expect(Ui.textView("log", fieldText, 200, 60, true), "a text view");
        Ui.endPanel();
        expect(Ui.beginModal("modal") && Ui.label("Sure?", 0) && !Ui.isModalCancelled() && Ui.endModal(), "a modal");
        expect(Ui.end(), "a UI");
    }
    if (uiTarget === null)
        uiTarget = Texture.createTarget(96, 64);
    expect(!Ui.setPointer(NaN, 0) && Ui.setPointer(10, 10) && Ui.beginTarget(uiTarget), "a target's own UI, passed a pointer");
    Ui.beginBox("placed", UiDirection.COLUMN);
    expect(Ui.setPosition(48, 32, UiAlign.CENTER, UiAlign.CENTER), "a box placed at a point");
    Ui.label("in the world", 0);
    Ui.endBox();
    expect(Ui.end(), "the target's UI");
    expect(Ui.setFocus("a") && Ui.getFocus() === "a", "the focus");
    expect(Ui.setAlpha(0.5) && near(Ui.getAlpha(), 0.5) && !Ui.setAlpha(2) && Ui.setAlpha(1), "the whole UI's alpha");
    expect(near(Ui.getBounds("room").z, 20), "where the room was laid out");
    expect(Ui.setScroll("list", 0, 1000) && Ui.getScroll("list").y > 0 && !Ui.setScroll("nothing", 0, 0),
        "a list scrolled, held to its content");
}

// The document section: named apart from the page's `document`.
function documentSection() {
    Ui.drawDocuments();
    if (menuDone || Resource.getStatus(menu) !== ResourceStatus.READY)
        return;
    menuDone = true;
    const play = menu.find("play"), name = menu.find("name"), volume = menu.find("volume");
    const sound = menu.find("sound");
    const status = menu.find("status");
    expect(play !== null && play.getDocument() === menu && play.getId() === "play" && menu.find("nothing") === null,
        "a document's elements, found by id");
    expect(status.setText("<feature>") && status.getText() === "<feature>" && status.setRml("<b>bold</b>")
        && status.getRml().indexOf("<b>") >= 0, "an element's text and RML");
    expect(status.setAttribute("data-x", "1") && status.getAttribute("data-x") === "1"
        && status.hasAttribute("data-x") && status.removeAttribute("data-x"), "an attribute");
    expect(status.setClass("hot", true) && status.hasClass("hot"), "a class");
    expect(status.setProperty("color", "#ff0000") && status.getProperty("color") !== "", "a property");
    expect(name.setValue("Feature") && name.getValue() === "Feature", "a text field's value");
    expect(volume.setNumber(3) && volume.getNumber() === 3, "a slider's number");
    expect(sound.setChecked(false) && !sound.isChecked(), "a check box");
    expect(name.isEnabled() && name.setEnabled(false) && !name.isEnabled() && name.setEnabled(true),
        "a form control disabled");
    expect(menu.setFocus(play) && menu.getFocus() === play, "the focus");
    const events = zeros(16);
    menu.getEventCount();
    expect(menu.popEvents(events) % 2 === 0, "events, two ints each");
}

// Input recorded and played back: two frames recorded, then a replay holding space for three.
function replay() {
    switch (frames) {
        case 4:
            expect(Replay.startRecording() && Replay.isRecording(), "input recorded");
            break;
        case 6:
            expect(Replay.stopRecording() && !Replay.isRecording() && Replay.getRecordingFrameCount() === 2
                && Replay.getRecording().startsWith("wgf-autopilot 1"), "two frames recorded, as an autopilot");
            Replay.clearRecording();
            expect(Replay.getRecording() === "" && Replay.getRecordingFrameCount() === 0, "the recording released");
            expect(!Replay.play("not an autopilot"), "a replay that isn't an autopilot refused");
            expect(Replay.play("wgf-autopilot 1\nat 0 key down space\nat 2 end\n") && Replay.getState() === PlayState.PLAYING
                && Replay.getFrameCount() === 3 && Replay.getFramesPlayed() === 0, "a replay played");
            break;
        case 7:
            expect(Keyboard.isDown(KeyboardKey.SPACE) && Replay.getFramesPlayed() === 1 && !Replay.hasRealPress(),
                "the replay's key down, the real input suppressed");
            expect(Replay.pause() && Replay.getState() === PlayState.PAUSED && Replay.resume(), "a replay paused and resumed");
            break;
        case 10:
            expect(Replay.getState() === PlayState.COMPLETE && Replay.getFramesPlayed() === 3 && !Keyboard.isDown(KeyboardKey.SPACE),
                "the replay complete, its key let go of");
            expect(Replay.stop() && Replay.getState() === PlayState.STOPPED, "the replay stopped");
            break;
        default:
    }
}

function input() {
    Input.getChars();
    Keyboard.getState(KeyboardKey.SPACE);
    Keyboard.isDown(KeyboardKey.SPACE);
    Keyboard.isPressed(KeyboardKey.SPACE);
    Keyboard.isReleased(KeyboardKey.SPACE);
    Keyboard.isRepeated(KeyboardKey.SPACE);
    Keyboard.getLastPressed();
    expect(Gamepad.getLastPressed(0) === GamepadButton.NONE, "no pad button pressed");
    Touch.isTapped();
    Touch.isDoubleTapped();
    Touch.getTapPosition();
    Touch.getSwipe();
    Touch.isHolding();
    expect(Mouse.setCursor(MouseCursor.HAND) && Mouse.getCursor() === MouseCursor.HAND && Mouse.setCursor(MouseCursor.DEFAULT),
        "the cursor's shape");
    expect(Input.setClipboard("wgf") && Input.getClipboard() != null, "the clipboard");
    expect(!Window.openUrl(""), "an empty URL refused (a real one would open a browser)");
    Window.hasTouch();
    Window.hasFinePointer();
    Window.getOs();
    Window.isWeb();
    Mouse.getPosition();
    Mouse.isOverWindow();
    Mouse.getDelta();
    Mouse.getWheel();
    Mouse.getButtonState(MouseButton.LEFT);
    Mouse.isDown(MouseButton.LEFT);
    Mouse.isPressed(MouseButton.LEFT);
    Mouse.isReleased(MouseButton.LEFT);
    Touch.getCount();
    Touch.getId(0);
    Touch.getState(0);
    Touch.getPosition(0);
    Touch.getDelta(0);
    Touch.isGesture();
    Touch.getGestureCenter();
    Touch.getGesturePan();
    Touch.getGestureScale();
    Touch.getGestureRotation();
    Gamepad.isConnected(0);
    Gamepad.getName(0);
    Gamepad.getButtonState(0, GamepadButton.SOUTH);
    Gamepad.isDown(0, GamepadButton.SOUTH);
    Gamepad.isPressed(0, GamepadButton.SOUTH);
    Gamepad.isReleased(0, GamepadButton.SOUTH);
    Gamepad.getStick(0, GamepadStick.LEFT);
    Gamepad.getTrigger(0, GamepadTrigger.LEFT);
    expect(!Gamepad.canRumble(0) && !Gamepad.rumble(0, 1, 1, 0.5) && !Gamepad.isRumbling(0) && !Gamepad.stopRumble(0),
        "no pad: no rumble");
    expect(Gamepad.addMappings("# a pad of no one's\n05000000111100002222000000000000,Nobody's Pad,a:b1,b:b0,leftx:a0,") === 1,
        "a pad's mapping, SDL's line");
    Gamepad.getGuid(0);
    Gamepad.isMapped(0);
    expect(Window.getSafeInsetTop() >= 0 && Window.getSafeInsetRight() >= 0 && Window.getSafeInsetBottom() >= 0
        && Window.getSafeInsetLeft() >= 0, "the safe area's insets");
    expect(Window.getOrientation() === (Window.getSize().y > Window.getSize().x ? WindowOrientation.PORTRAIT : WindowOrientation.LANDSCAPE),
        "the orientation is the window's shape");
    Window.canLockOrientation();
    Window.requestOrientation(WindowOrientation.ANY); // natively refused; a page lets go of what it never held
    expect(Window.getOrientationLock() === WindowOrientation.ANY, "no orientation locked");
}

/** The network's calls, with nothing sent: a request is destroyed before the update that would make
 * it, and a WebSocket as it connects. */
function network() {
    expect(Http.setTimeout(5) && near(Http.getTimeout(), 5) && Http.setTimeout(30), "the requests' timeout");
    const task = Http.request("POST", "http://127.0.0.1:1/", "X-Score: 1", new Uint8Array([1, 2]));
    expect(task instanceof HttpTask && task.getStatus() === HttpTaskStatus.PENDING && task.getResponseCode() === 0
        && task.getHeaders() === "" && task.getError() === "" && task.getText() === "" && task.getDataSize() === 0
        && task.getData().length === 0 && task.destroy() && !task.isAlive(), "an HTTP request, destroyed");
    if (typeof document !== "undefined") // in a browser: this file, from the page's own host (finish checks it)
        fetched = Http.request("GET", new URL("feature.js", document.baseURI).href, "X-Test: 1", null);
    refused = Websocket.create(globalThis.wgfFeatureRefusing ?? `ws://${location.host}/not-a-websocket`);
    refusedBy = Date.now() + 10000;
    if (echoAt["ws"]) echo["ws"] = Websocket.create(echoAt["ws"]);
    if (echoAt["wt"] && echoAt["hash"]) echo["wt"] = Webtransport.create(echoAt["wt"], echoAt["hash"]);
    echo["by"] = Date.now() + 10000;
    const connecting = Websocket.create("ws://127.0.0.1:1/");
    expect(connecting.getStatus() === WebsocketStatus.CONNECTING && connecting.destroy(), "a WebSocket, destroyed");
    const socket = Websocket.from(9 << 26 | 1); // one that was never created
    expect(socket.getStatus() === WebsocketStatus.NONE && socket.getCloseCode() === 0 && socket.getCloseReason() === ""
        && !socket.sendText("x") && !socket.sendData(new Uint8Array(1)) && socket.getMessageCount() === 0
        && !socket.popMessage() && !socket.isText() && socket.getText() === "" && socket.getData().length === 0
        && socket.getDataSize() === 0 && !socket.destroy(), "a WebSocket that isn't one");
    const transport = Webtransport.create("https://127.0.0.1:1/", null);
    expect(transport.getStatus() === WebtransportStatus.CONNECTING && transport.destroy(), "a WebTransport session, destroyed");
    expect(Webtransport.create("http://127.0.0.1:1/", null) === null
        && Webtransport.create("https://127.0.0.1:1/", "not a hash") === null, "WebTransport's refusals");
    const session = Webtransport.from(10 << 26 | 1); // one that was never created
    expect(session.getStatus() === WebtransportStatus.NONE && session.getCloseCode() === 0
        && session.getCloseReason() === "" && !session.sendDatagram(new Uint8Array(1)) && session.getMaxDatagramSize() === 0
        && session.getStat(NetStat.RTT) === Net.STAT_NONE
        && !session.sendMessage(new Uint8Array(1)) && session.getDatagramCount() === 0 && session.getMessageCount() === 0
        && !session.popDatagram() && !session.popMessage() && session.getData().length === 0
        && session.getDataSize() === 0 && !session.destroy(), "a WebTransport session that isn't one");

    // net's clients are advanced by libwgf's frame here, so Net.update (a program without it) doesn't
    expect(!Net.update(), "Net.update refused where libwgf's frame runs");

    // the network listener, the server's side (wgf_net.h): there isn't one on the web
    expect(NetListener.createWebsocket(Net.PORT_ANY, null, null) === null
        && NetListener.createWebtransport(Net.PORT_ANY, "cert.pem", "key.pem") === null, "no network listener on the web");
    const listener = NetListener.from(11 << 26 | 1); // never created
    const accepted = NetSession.from(12 << 26 | 1);
    expect(!listener.update() && !listener.popEvent() && listener.getPort() === 0 && listener.getKind() === NetSessionKind.NONE
        && listener.getEventType() === NetEventType.NONE && listener.getEventSession() === null && listener.getData().length === 0
        && listener.getDataSize() === 0 && !listener.isEventText() && listener.getEventCloseCode() === 0
        && listener.getEventCloseReason() === "" && !listener.acceptSession(accepted) && !listener.rejectSession(accepted, 403)
        && listener.getSessionKind(accepted) === NetSessionKind.NONE && listener.getSessionPath(accepted) === ""
        && listener.getSessionOrigin(accepted) === "" && listener.getSessionAddress(accepted) === ""
        && listener.getSessionStat(accepted, NetStat.RTT) === Net.STAT_NONE && Net.CLOSE_LOST === -1
        && !listener.sendMessage(accepted, new Uint8Array(1), false) && !listener.sendDatagram(accepted, new Uint8Array(1))
        && listener.getMaxDatagramSize(accepted) === 0 && !listener.closeSession(accepted, 1000, "x") && !listener.destroy(),
        "a network listener that isn't one");
}

/** The storage's tasks, a step at a time: each step's done before the next is requested. */
let step = 0;

function waitOnTasks() {
    if (step > 3)
        return;
    for (const task of tasks)
        if (task.getStatus() === FsTaskStatus.PENDING)
            return;
    for (const task of tasks) {
        const status = task.getStatus();
        switch (step) {
            case 0: // mkdir, write
                expect(status === FsTaskStatus.DONE, `created and written: ${task.getPath()}`);
                break;
            case 1: // read, exists
                expect(status === FsTaskStatus.DONE, `read and found: ${task.getPath()}`);
                if (task.getDataSize() > 0)
                    expect(task.getText() === "feature" && task.getData().length === 7, "read back");
                break;
            default: // remove, then rmdir
                expect(status === FsTaskStatus.DONE, `removed: ${task.getPath()}`);
        }
        task.destroy();
    }
    switch (step++) {
        case 0: tasks = [Fs.read("feature/a.txt"), Fs.exists("feature/a.txt")]; break;
        case 1: tasks = [Fs.remove("feature/a.txt")]; break;
        case 2: tasks = [Fs.rmdir("feature")]; break;
        default: tasks = [];
    }
}

/** A skinned glTF file's animations, played on its root, once it has loaded. */
function skinning() {
    expect(Resource.getStatus(robot.getMesh()) === ResourceStatus.READY && robot.getAnimationCount() === 14,
        "a skinned file loaded: its 14 animations");
    const dance = robot.findAnimation("Robot_Dance"), wave = robot.findAnimation("Robot_Wave");
    expect(dance >= 0 && robot.getAnimationName(dance) === "Robot_Dance" && robot.findAnimation("nope") === -1,
        "animations found by name");
    expect(near(robot.getAnimationDuration(dance), 3.3333333), "an animation's length");
    expect(robot.playAnimation(dance, 0, true) && robot.getAnimation() === dance && robot.getAnimationWeight() === 1,
        "played, cut to");
    expect(robot.setAnimationTime(1.5) && near(robot.getAnimationTime(), 1.5), "its time set");
    expect(robot.setAnimationTimeScale(0.5) && robot.getAnimationTimeScale() === 0.5, "its time scale");
    expect(robot.setAnimationLoop(false) && !robot.isAnimationLoop() && robot.setAnimationLoop(true), "looping");
    expect(robot.playAnimation(wave, 0.25, true) && robot.getAnimationWeight() === 0, "crossfaded into another");
    expect(robot.playLayerAnimation(0, dance, "Torso", 0, true) && robot.getLayerAnimation(0) === dance
        && robot.getLayerState(0) === PlayState.PLAYING && robot.getLayerWeight(0) === 1
        && robot.setLayerTimeScale(0, 1.5) && robot.getLayerTimeScale(0) === 1.5
        && robot.setLayerTime(0, 0.25) && near(robot.getLayerTime(0), 0.25) && robot.setLayerTimeScale(0, 1)
        && robot.stopLayerAnimation(0, 0), "a layer from the torso up, its own time scale and time, and stopped");
    {
        const twin = Model.create(robot.getMesh());
        expect(twin.syncAnimation(robot) && twin.getAnimation() === robot.getAnimation(), "a model synced to another");
        expect(robot.findNode("Hand.R") !== null && robot.findNode("nope") === null, "a socket found by name");
        twin.destroy(ActorDestroy.DESTROY_CHILDREN);
    }
    expect(robot.pauseAnimation() && robot.getAnimationState() === PlayState.PAUSED && robot.resumeAnimation()
        && robot.stopAnimation() && robot.getAnimationState() === PlayState.STOPPED, "paused, resumed, stopped");
    expect(robot.setAnimations(robot.getMesh()) && robot.getAnimations() === robot.getMesh()
        && robot.getAnimationCount() === 14 && robot.setAnimations(0), "clips from a file by its nodes' names, and its own again");
    {   // a blend space of two of its clips, and an event on one
        const dance = robot.findAnimation("Robot_Dance"), wave = robot.findAnimation("Robot_Wave");
        const space = BlendSpace.create();
        expect(space !== null && space.add("Robot_Dance", 0, 0) && space.add("Robot_Wave", 1, 0) && space.getCount() === 2
            && space.getAnimation(1) === "Robot_Wave" && space.getPoint(1).x === 1, "a blend space's two points");
        expect(space.setOffset(1, 1.5) && space.getOffset(1) === 0.5 && space.getOffset(0) === 0 && space.setOffset(1, 0),
            "an offset set, wrapped, and set back");
        expect(robot.playBlendSpace(space, 0) && robot.getBlendSpace() === space && robot.setBlendPosition(0.75, 0)
            && robot.getBlendPosition().x === 0.75 && robot.getAnimation() === wave, "played, wave weighed most");
        Resource.release(space); // the model retains it
        const file = robot.getMesh();
        expect(file.addAnimationEvent(dance, 0, "step") && !file.addAnimationEvent(dance, -1, "step")
            && robot.playAnimation(dance, 0, true) && robot.getBlendSpace() === null, "an event at dance's start; dance alone");
        expect(file.findAnimation("Robot_Dance") === dance && file.getAnimationDuration(dance) === robot.getAnimationDuration(dance)
            && file.getRootNode() !== "" && file.setRootNode("") && !file.setRootNode("no such node"),
            "a file's clips and its root node, without a model");
        expect(near(file.getRootMotion(dance, 0).x, 0) && near(file.getRootTurn(dance, 0), 0)
            && robot.setRootMotionHeld(true) && robot.isRootMotionHeld() && robot.setRootMotionHeld(false),
            "no root motion at a clip's start; the root held, and let go");
        expect(robot.popAnimationEvent() === "" && file.removeAnimationEvents(dance, null),
            "none passed before the frame moves it on (the C test checks the passing); removed");
    }
}

function finish() {
    reported = true;
    echoChecks();
    const refusal = `status ${refused.getStatus()}, code ${refused.getCloseCode()}, "${refused.getCloseReason()}", `
        + `frame ${frames}, ${10000 - (refusedBy - Date.now())} ms after it was made`;
    const plain = globalThis.wgfFeaturePlain; // node's own WebSocket to the same host (node.js); none in a browser
    if (plain && !plain.closed && refused.getStatus() === WebsocketStatus.CONNECTING) {
        // this machine doesn't deliver node's own WebSocket's close either: its network's, not libwgf's
        console.log(`feature test: NOTE node's own WebSocket wasn't CLOSED either, so libwgf's isn't judged (${refusal})`);
        refused.destroy();
    } else {
        const beside = plain ? `; node's own: ${plain.closed ? `CLOSED ${plain.code} in ${plain.ms} ms` : "CONNECTING"}` : "";
        expect(refused.getStatus() === WebsocketStatus.CLOSED && refused.getCloseCode() === 1006 && refused.destroy(),
            `a WebSocket its host ends, CLOSED with 1006 while the run goes on (${refusal}${beside})`);
    }
    if (fetched !== null)
        expect(fetched.getStatus() === HttpTaskStatus.DONE && fetched.getResponseCode() === 200
            && fetched.getHeaders().toLowerCase().includes("content-length: ") && fetched.getError() === ""
            && fetched.getText().includes("a request's own body, read back"), "a request's own body, read back");
    expect(rocksMade === 3, `the scene file's rocks assigned their behaviors (${rocksMade})`);
    expect(ticked.on > 0 && ticked.off === 0, `a disabled actor's behavior isn't ticked (${ticked.on}, ${ticked.off})`);
    expect(titleEntered === 1 && titleExited === 1, `a screen's behavior notified it came and went (${titleEntered}, ${titleExited})`);
    expect(tiles !== null && tiles.getWidth() > 0 && tiles.getHeight() > 0, "a texture loaded");
    expect(Resource.getPath(tiles) === "textures/tiles.png" && Resource.getStatus(tiles) === ResourceStatus.READY, "a resource");
    expect(tiles.getKindName() === "gfx.texture", "its kind");
    expect(Resource.getStatus(car.getMesh()) === ResourceStatus.READY && car.find("toy_car/body/wheel_fl") !== null,
        "a glTF file loaded, its nodes under its model");
    skinning();
    tilemap();
    { // the atlas, loaded
        expect(Resource.getStatus(gems) === ResourceStatus.READY && gems.getFrameCount() === 4
            && gems.getFrameName(0) === "gem_1.png" && gems.findFrame("gem_3.png") === 2,
            "an atlas read: its frames by name");
        expect(gems.getClipCount() === 1 && gems.getClipName(0) === "gem" && gems.findClip("gem") === 0,
            "its numbered run, a clip");
        expect(gems.addClipEvent("gem", 0, "shine") && gems.addClipEvent("gem", 0, "gone")
            && gems.removeClipEvent("gem", 0, "gone"), "events on its first frame, one removed");
        const gem = Sprite.create(0);
        expect(gem.setSheet(gems) && gem.playClip("gem", true) && gem.popClipEvent() === "shine"
            && gem.popClipEvent() === "" && gems.removeClipEvents("gem"), "played: its first frame's event, popped once");
        expect(gem.setClipFacing("left") && gem.getClipFacing() === "left" && gem.getClip() === "gem",
            "a facing it doesn't have a clip for");
        gem.destroy(ActorDestroy.DESTROY_CHILDREN);
        Resource.release(gems);
    }
    expect(music.getDuration() >= 0 && click.getDuration() > 0, "the sounds' lengths");
    ensure.getStatus();
    ensure.getPath();
    ensure.getProgress();
    ensure.destroy();
    group.destroy();
    ping.getStatus();
    ping.getMilliseconds();
    ping.destroy();
    voice.stop();
    voice.destroy();
    World.clear();
    expect(Actor.getCount() === 0, "the world cleared");
    expect(Resource.release(sceneFile) && Resource.release(music), "resources released");
    // the run ends after this frame, which finishes first: the verdict is still reported
    App.canQuit();
    App.quit();
    const unreached = missing();
    if (unreached.length > 0)
        Log.message(LogLevel.ERROR, `feature test: ${unreached.length} call(s) never reached: ${unreached.join(", ")}`);
    const reach = unreached.length === 0;
    const passed = failures === 0 && reach;
    Log.message(passed ? LogLevel.INFO : LogLevel.ERROR,
        `feature test: ${passed ? "PASS" : `FAIL (${failures})` + (reach ? "" : ", calls unreached")}`);
}

function tilemap() {
    expect(Resource.getStatus(island) === ResourceStatus.READY && island.getColumns() === 24 && island.getRows() === 16
        && island.getTileWidth() === 16 && island.getTileHeight() === 16
        && island.getBackgroundColor() === 0x18202cff, "a Tiled map read: its size, tile size, background");
    expect(island.getLayerCount() === 5 && island.getLayerName(0) === "ground" && island.findLayer("props") === 2
        && island.getLayerKind(3) === TilemapLayerKind.OBJECTS && island.getLayerKind(4) === TilemapLayerKind.IMAGE
        && island.getLayerTexture(4) !== null && island.getLayerTexture(0) === null, "its layers, an image layer's image");
    expect(island.getTilesetCount() === 3 && island.getTilesetName(0) === "tiles"
        && island.getTilesetFirstGid(1) === 9 && island.getTilesetTileCount(0) === 8
        && island.getTilesetTexture(1) !== null, "its tilesets");
    expect(island.getOrientation() === TilemapOrientation.ORTHOGONAL && !island.isInfinite()
        && island.getOriginColumn() === 0 && island.getOriginRow() === 0 && island.getPixelWidth() === 384
        && island.getPixelHeight() === 256 && island.getCellMiddle(1, 1).x === 24
        && island.getColumnAt(40, 40) === 2 && island.getRowAt(40, 40) === 2,
        "its grid: orthogonal, finite, its size in pixels, cells and points");
    expect(island.getTerrainsetCount() === 1 && island.getTerrainsetName(0) === "trail"
        && island.getTerrainsetKind(0) === TilemapTerrainKind.CORNER && island.getTerrainsetTileset(0) === 2
        && island.findTerrainset("trail") === 0 && island.getTerrainCount(0) === 1
        && island.getTerrainName(0, 1) === "dirt" && island.findTerrain(0, "dirt") === 1
        && island.getTileTerrain(0, 13 + 15, 1) === 1, "its terrain set");
    let hero = 0;
    while (hero < island.getObjectCount(3) && island.getObjectName(3, hero) !== "hero")
        hero++;
    expect(island.getObjectClass(3, hero) === "hero" && island.getObjectShape(3, hero) === TilemapShape.POINT
        && island.getObjectId(3, hero) === hero + 1 && near(island.getObjectPosition(3, hero).x, 72)
        && island.getObjectSize(3, hero).x === 0 && island.getObjectRotation(3, hero) === 0
        && island.isObjectVisible(3, hero) && island.getObjectTile(3, hero) === 0
        && island.getObjectPointCount(3, hero) === 0 && island.getObjectPoints(3, hero, [0, 0]) === 0
        && near(island.getObjectMiddle(3, hero).y, 152), "an object: its name, class, shape, place");
    expect(island.getObjectTile(3, 20) === 8 && island.getObjectTileFlips(3, 20) === TilemapFlip.X
        && near(island.getObjectMiddle(3, 20).x, 48) && near(island.getObjectMiddle(3, 20).y, 56),
        "a tile object: its tile, flips, and middle");
    expect(island.getPropertyCount(-1, -1) === 1 && island.getPropertyName(-1, -1, 0) === "title"
        && island.getProperty(-1, -1, "title") === "Coin island"
        && island.getPropertyType(3, hero, "speed") === TilemapPropertyType.FLOAT
        && near(island.getPropertyNumber(3, hero, "speed"), 40), "the map's and an object's properties");
    expect(island.getTileClass(8) === "rock" && island.getTilePropertyCount(8) === 1
        && island.getTilePropertyName(8, 0) === "solid"
        && island.getTilePropertyType(8, "solid") === TilemapPropertyType.BOOL
        && island.getTileProperty(8, "solid") === "true" && island.getTilePropertyNumber(8, "solid") === 1,
        "a tile's class and properties");
    const root = island.spawn(world);
    const ground = root.find("ground");
    const props = root.find("props");
    const things = root.find("things");
    const trail = root.find("trail");
    expect(root !== null && root.getChildCount() === 5 && ground.getMap() === island && props.getLayerIndex() === 2
        && ground.getKind() === ActorKind.TILEMAP_LAYER, "placed: a layer actor each");
    expect(things.getObjectActor(20) !== null && things.getObjectActor(0) === null,
        "a tile object drawn as its tile");
    expect(trail.paintTerrain(5, 5, 0, 1) && trail.getCell(5, 5) === 13 + 15
        && trail.getCell(4, 4) === 13 + 4 && trail.getCellMiddle(5, 5).x === 88,
        "terrain painted, the cells around fitted");
    expect(ground.getCell(0, 0) === 1 && props.getCell(21, 9) === 8
        && props.getCellFlips(21, 9) === TilemapFlip.X && ground.setCell(0, 0, 2, TilemapFlip.NONE)
        && ground.getCell(0, 0) === 2, "a cell read and set");
    const cells = zeros(24 * 16);
    expect(ground.getCells(cells) === 24 * 16 && cells[0] === 2 && ground.setCells(cells),
        "every cell, in bulk");
    expect(ground.getColumnAt(40, 0) === 2 && ground.getRowAt(0, 40) === 2, "a cell from a point");
    const walls = things;
    expect(walls.arcade2d.setGridFromLayer(props) && walls.arcade2d.getGridCell(21, 9) === 1 && walls.arcade2d.getGridCell(4, 9) === 0,
        "a layer's cells a 2D body's solid grid");
    expect(sceneFile.spawnObjects(things) === 0, "the field's scene file doesn't have a prefab of the map's classes");
    root.destroy(ActorDestroy.DESTROY_CHILDREN);
    Resource.release(island);
}

function shutdown() {
    if (typeof process !== "undefined") process.exitCode = reported && failures === 0 && missing().length === 0 ? 0 : 1;
}
