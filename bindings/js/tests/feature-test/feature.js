// The feature test in JS: one application reaching every call of libwgf's public API through the
// JS binding's typed layer, every component in a scene file with them, section by section, with its
// checks and its messages.
// It runs under node on the headless web host (node.js) and in a page on the full host
// (main.js). Each section is a group of calls with what it can check where the answer is the
// same everywhere. A call whose answer is the platform's (a window's position headless, a pad
// that isn't there) is made and its answer left alone. The host is counted (reach.js), and
// the run fails naming any call it never made (tools/check_features.py).
import * as layer from "./wgf-typed.js";
import { counted, missing } from "./reach.js";

// the typed layer, its calls counted: those the binding works in JS too (reach.js)
const {
    Action, Actor, ActorDestroy, ActorKind, AlphaMode, App, Arcade2d, Arcade3d, Asset, AssetCacheMode, AssetEnsureFlag, AssetTask, Audio, Behavior,
    BehaviorComponent, Body2d, Body2dShape, Body2dType, Body3d, Body3dShape, Body3dType, Bounds, BoundsMode, Bus, Camera2d, Camera3d, Collide2d, Collide3d,
    Collider, ColliderShape, Color, ColorStock, Component, Cubemap, CubemapLayout, Debug, Document, Draw, DrawFill, Ease,
    Easing, Element, Emitter2d, Emitter3d, Environment, Fly, FlyMode, Follow, FollowMode, Font, FrameStat, Fs, FsTask,
    FsTaskStatus, Gamepad, GamepadAxis, GamepadButton, GamepadStick, GamepadTrigger, Handle, Identity, Image, Input, Joint2d, Joint2dType,
    InputState, Keyboard, KeyboardKey, Lifetime, Light, LightShadowFilter, LightType, Log, LogLevel, Loop, Material, MaterialShading, Mesh,
    Model, Motion, Mouse, MouseButton, MouseCursor, Physics2d, Physics3d, PlayState, Pointer, Prefab, Presentation,
    PresentationMode, Probe, Rng, Render, Replay, Resource, ResourceStatus, Scene, SceneFile, Shader, ShadowShape, Shape2d,
    Shape2dKind, Shape3d, Shape3dKind, Sheet, SheetDirection, Sound, Spline, SplineKind, Sprite, SpriteBatch,
    SpriteFacing, Stage, Layer2d, Layer3d, Layer3dTonemap, Text, TextBuffer, TextHalign, TextValign, Texture, TextureFilter,
    TextureRead, TextureReadStatus, TextureWrap, Tilemap, TilemapFlip, TilemapLayer, TilemapLayerKind,
    TilemapOrientation, TilemapPropertyType, TilemapShape, TilemapTerrainKind, Tilt, TiltStatus, Time, Touch,
    Transition, Trig, Tween, Ui, UiAlign, UiColor, UiDirection, UiFill, UiFrom, UiPart, UiPatch, UiSizing, UiState,
    UiValue, UiWidget, Vehicle, VehicleDrive, Version, Voice, Window, WindowFlag, WindowOrientation, World, attach,
} = counted(layer);

// The scene file's rocks: counted as created, and as they meet a collider.
let rocksMade = 0;
let rockHits = 0;

class Rock extends Behavior {
    onCreate() {
        rocksMade++;
    }

    onTriggerEnter(other, layer) {
        rockHits++;
    }
}

// The title scene: counted as it comes to the top and leaves it.
let titleEntered = 0;
let titleExited = 0;

class Title extends Behavior {
    onSceneEnter(from) {
        titleEntered++;
    }

    onSceneExit(to) {
        titleExited++;
    }
}

let failures = 0;
let frames = 0;
let assetsHost = "../assets";
let behaviorsRunning = false; // whether a behavior was registered
let world = 0;
let hud = 0;
let camera = 0;
let tiles = 0;
let car = 0; // a section type starts as none, as a handle does
let robot = 0; // a skinned, animated glTF file's root
let gems = 0; // an atlas, TexturePacker's hash
let uiIcon = 0; // a view of tiles: one of its cells, the UI's picture
let uiTarget = 0; // a render target with a UI of its own
let island = 0; // a Tiled map, gfx-tilemap's
let font = 0;
let pixelFont = 0; // a bitmap font, a BMFont's .fnt and its page
let picture = 0; // an image on the CPU, loaded from a file
let checks = 0; // an image made in code
let checksTexture = 0; // a texture made from it
let tilesRead = 0; // a texture loaded from a file, read back
let menu = 0;
let menuDone = false;
let click = 0;
let music = 0;
let voice = 0;
let sceneFile = 0;
let pauseScene = 0;
let spawned = false;
let tasks = [];
let ensure = 0;
let group = 0;
let ping = 0;
let fieldText = 0; // the UI's text fields' buffers, made at the first frame
let secretText = 0;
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
    // the optional parts, each off until its enable: refused before it (an emitter here), enabled after
    expect(!App.isEmittersEnabled() && Emitter2d.create() === 0, "an emitter before emitters are enabled: refused");
    expect(!App.isArcade2dEnabled() && App.enableArcade2d() && App.isArcade2dEnabled(), "arcade2d enabled");
    expect(!App.isArcade3dEnabled() && App.enableArcade3d() && App.isArcade3dEnabled(), "arcade3d enabled");
    expect(!App.isBitmapFontsEnabled() && App.enableBitmapFonts() && App.isBitmapFontsEnabled(), "bitmapFonts enabled");
    expect(!App.isCharactersEnabled() && App.enableCharacters() && App.isCharactersEnabled(), "characters enabled");
    expect(!App.isEmittersEnabled() && App.enableEmitters() && App.isEmittersEnabled(), "emitters enabled");
    expect(!App.isEnvironmentsEnabled() && App.enableEnvironments() && App.isEnvironmentsEnabled(), "environments enabled");
    expect(!App.isGltfEnabled() && App.enableGltf() && App.isGltfEnabled(), "gltf enabled");
    expect(!App.isPhysics2dEnabled() && App.enablePhysics2d() && App.isPhysics2dEnabled(), "physics2d enabled");
    expect(!App.isPhysics3dEnabled() && App.enablePhysics3d() && App.isPhysics3dEnabled(), "physics3d enabled");
    expect(!App.isShadowsEnabled() && App.enableShadows() && App.isShadowsEnabled(), "shadows enabled");
    expect(!App.isVehiclesEnabled() && App.enableVehicles() && App.isVehiclesEnabled(), "vehicles enabled");
    core();
    collide2d();
    tweens();
    platform();
    assetsSection();
    audio();
    gfx();
    images();
    ecs();
    physics();
    physics2d();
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
    expect(Tween.setDelay(number, 0.1) && near(Tween.getDelay(number), 0.1) && Tween.setRepeat(number, 1)
        && Tween.getRepeat(number) === 1 && Tween.setYoyo(number, true) && Tween.isYoyo(number)
        && Tween.setPaused(number, true) && Tween.isPaused(number) && Tween.setPaused(number, false),
        "a number's tween, its delay, repeat, yoyo, and pause");
    expect(Tween.setSuspendable(number, false) && !Tween.isSuspendable(number) && Tween.setSuspendable(number, true),
        "a number's tween not suspendable, through the game's suspension");
    Tween.getValue(number);
    Tween.destroy(number);
    const mover = Actor.create();
    const moving = Tween.move(mover, 1, 2, 3, 0.5, Easing.SINE_OUT);
    const turning = Tween.rotate(mover, 0, 1, 0, 0.5, Easing.BACK_OUT);
    const growing = Tween.scale(mover, 2, 2, 2, 0.5, Easing.ELASTIC_OUT);
    expect(Tween.isAlive(moving) && Tween.isAlive(turning) && Tween.isAlive(growing), "an actor moved, turned, and scaled");
    const drawn = Texture.createBlank(2, 2);
    const pixels = new Uint8Array(16).fill(255);
    expect(Texture.getWidth(drawn) === 2 && Texture.write(drawn, pixels) && !Texture.write(drawn, pixels),
        "a texture made in code, written once a frame");
    const box = Mesh.createCube(2, 4, 6), boxed = Model.create(box);
    expect(near(Mesh.getBoundsMax(box).z, 3) && near(Mesh.getBoundsMin(box).y, -2) && near(Model.getBoundsMax(boxed).y, 2)
        && near(Model.getBoundsMin(boxed).x, -1), "a mesh's and a model's bounds");
    Actor.destroy(boxed, ActorDestroy.DESTROY_CHILDREN);
    Actor.destroy(mover, ActorDestroy.DESTROY_CHILDREN);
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
    expect(global !== 0 && !Rng.destroy(global), "the global generator, not destroyed");
    Rng.setSeed(global, 7);
    expect(Rng.getSeed(global) === 7, "the seed");
    const f = Rng.nextFloat(global), r = Rng.nextRange(global, 2, 3), i = Rng.nextInt(global, 1, 6);
    expect(f >= 0 && f < 1 && r >= 2 && r <= 3 && i >= 1 && i <= 6, "random numbers in range");
    const deck = [1, 2, 3, 4];
    expect(Rng.shuffle(global, deck) === 4, "a shuffle");
    const own = Rng.create(5);
    expect(Rng.getSeed(own) === 5 && Rng.setSeed(own, 6) && Rng.nextFloat(own) < 1
        && Rng.nextRange(own, 2, 3) >= 2 && Rng.nextInt(own, 1, 6) >= 1 && Rng.shuffle(own, deck) === 4,
        "a game's own generator");
    expect(Rng.destroy(own), "a generator destroyed");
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
    Window.isHighDpi();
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
    const request = Asset.fetchNext(); // an application that didn't request it doesn't fetch anything natively
    AssetTask.getUrl(request);
    AssetTask.getDest(request);
    AssetTask.isPing(request);
    Asset.fetchDone(request, false);
    Asset.evict("nothing/here.png");
    Asset.clearCache();
    // a text buffer: made in code, and loaded from a file (read as text, whatever it contains)
    const chat = TextBuffer.createText("hello");
    const version = TextBuffer.getVersion(chat);
    expect(TextBuffer.append(chat, ", world") && TextBuffer.getText(chat) === "hello, world" && TextBuffer.getLength(chat) === 12
        && TextBuffer.getVersion(chat) !== version, "a text buffer, added to");
    expect(TextBuffer.setText(chat, "") && TextBuffer.getText(chat) === "" && TextBuffer.getText(0) === "",
        "a text buffer, emptied; none reads \"\"");
    Resource.release(chat);
    const file = TextBuffer.create("scenes/field.scene");
    TextBuffer.getText(file);
    Resource.release(file);
}

function audio() {
    expect(Audio.setVolume(0.5) && near(Audio.getVolume(), 0.5), "the master volume");
    Audio.setPaused(false);
    expect(!Audio.isPaused(), "audio playing");
    Audio.isBlocked(); // a browser's, until its page's first input
    click = Sound.create("sounds/click_004.ogg");
    music = Sound.createStreamed("music/a_hero_is_born.mp3");
    expect(Sound.addSegment(click, "start", 0, 0.05), "a segment");
    voice = Voice.create(click);
    expect(Voice.setSound(voice, click) && Voice.getSound(voice) === click, "a voice's sound");
    expect(Voice.setLoop(voice, false) && !Voice.isLoop(voice), "not looping");
    expect(Voice.setVolume(voice, 0.8) && near(Voice.getVolume(voice), 0.8), "a voice's volume");
    expect(Voice.setPitch(voice, 1.25) && near(Voice.getPitch(voice), 1.25), "its pitch");
    expect(Voice.setPan(voice, -0.5) && near(Voice.getPan(voice), -0.5), "its pan");
    expect(Voice.setSegment(voice, "start") && Voice.getSegment(voice) === "start", "its segment");
    Voice.setPlaybackPosition(voice, 0);
    Voice.getPlaybackPosition(voice);
    expect(Voice.play(voice), "played");
    Voice.getState(voice);
    Voice.pause(voice);
    Voice.resume(voice);
    expect(Sound.setPolyphony(click, 3) && Sound.getPolyphony(click) === 3, "a sound's polyphony");
    expect(Sound.play(click, 0.5, 1, 0) && !Sound.play(music, 1, 1, 0), "a sound played once; a streamed one refused");
    const tone = Sound.createFromSamples(Array.from({ length: 4410 }, (_, i) => 0.25 * Math.sin(i * 0.0627)), 1, 44100);
    expect(Resource.getStatus(tone) === ResourceStatus.READY && near(Sound.getDuration(tone), 0.1) && Sound.play(tone, 0.2, 1, 0),
        "a sound made from samples, READY at once and played");
    Resource.release(tone);
    const master = Bus.getMaster(), effects = Bus.getEffects();
    expect(Bus.getParent(Bus.getMusic()) === master && Bus.getParent(effects) === master, "the buses that always exist");
    const ui = Bus.create(effects);
    expect(Bus.setVolume(ui, 0.5) && near(Bus.getVolume(ui), 0.5) && near(Bus.getHeardVolume(ui), 0.5), "a bus's volume, heard");
    expect(Bus.setMuted(ui, true) && Bus.isMuted(ui) && Bus.getHeardVolume(ui) === 0 && Bus.setMuted(ui, false), "muted");
    expect(Bus.fade(ui, 0, 0.5) && Bus.isFading(ui), "a fade");
    expect(Voice.setBus(voice, ui) && Voice.getBus(voice) === ui && Sound.setBus(click, ui) && Sound.getBus(click) === ui,
        "a voice's and a sound's bus");
    expect(Voice.setSuspendable(voice, false) && !Voice.isSuspendable(voice) && Voice.setSuspendable(voice, true)
        && Sound.setSuspendable(click, false) && !Sound.isSuspendable(click) && Sound.setSuspendable(click, true),
        "a voice and a sound not suspendable, through the game's suspension");
    Bus.destroy(ui);
    expect(Voice.getBus(voice) === effects && Sound.getBus(click) === effects, "its bus gone: back to its parent");
    expect(Voice.setSpatial(voice, true) && Voice.isSpatial(voice) && Voice.setPlace(voice, 1, 2, 3) && near(Voice.getPlace(voice).z, 3)
        && Voice.setRange(voice, 2, 30) && near(Voice.getRange(voice).y, 30) && Voice.setSpatial(voice, false), "a spatial voice");
    expect(Audio.setListenerPosition(0, 1, 0) && near(Audio.getListenerPosition().y, 1) && Audio.setListenerFacing(0, 0, -1)
        && near(Audio.getListenerFacing().z, -1), "the listener");
    // a pushed voice: STOPPED, its queue isn't consumed, so its fill is the same everywhere
    const pushed = Voice.createPushed(22050, 2, 100);
    expect(pushed !== 0 && Voice.push(pushed, [0.5, -0.5, 0.25, -0.25]) === 2 && Voice.pushInt16(pushed, [16384, -16384]) === 1
        && Voice.getQueued(pushed) === 3 && Voice.getRoom(pushed) === 97 && Voice.getUnderruns(pushed) === 0, "a pushed voice's queue");
    expect(Voice.push(pushed, [0.5]) === 0 && Voice.createPushed(22050, 3, 100) === 0, "part of a frame, and three channels, refused");
    expect(Voice.play(pushed) && Voice.stop(pushed) && Voice.getQueued(pushed) === 0, "played, and stopped: its queue emptied");
    Voice.destroy(pushed);
}

let camera3d = 0;
let camera3dMade = false;

let layer3d = 0;

/** A layer, its lights, and its models. */
function makeLayer() {
    layer3d = Layer3d.create();
    expect(Layer3d.setCamera(layer3d, camera3d) && Layer3d.getCamera(layer3d) === camera3d, "a layer's camera");
    expect(Layer3d.setAmbient(layer3d, Color.get(ColorStock.WHITE), 0.2) && Layer3d.getAmbientColor(layer3d) === Color.get(ColorStock.WHITE)
        && Math.abs(Layer3d.getAmbientIntensity(layer3d) - 0.2) < 1e-6, "its ambient light");
    expect(Layer3d.setTonemap(layer3d, Layer3dTonemap.ACES, 0.5) && Layer3d.getTonemap(layer3d) === Layer3dTonemap.ACES
        && Layer3d.getExposure(layer3d) === 0.5 && Layer3d.setTonemap(layer3d, Layer3dTonemap.NEUTRAL, 0), "its tone mapping");
    expect(Layer3d.setCulling(layer3d, false) && !Layer3d.isCulling(layer3d) && Layer3d.setCulling(layer3d, true), "its culling");
    const sky = Environment.create("textures/tiles.png"); // any image is a panorama
    expect(sky !== 0 && Layer3d.setEnvironment(layer3d, sky, 0.5, 1) && Layer3d.getEnvironment(layer3d) === sky
        && Layer3d.getEnvironmentIntensity(layer3d) === 0.5 && Layer3d.getEnvironmentRotation(layer3d) === 1, "its environment");
    expect(Layer3d.setBackground(layer3d, sky, 0.25) && Layer3d.getBackground(layer3d) === sky
        && Layer3d.getBackgroundBlur(layer3d) === 0.25, "its background");
    Resource.release(sky); // the layer retains its own
    const smoke = Emitter3d.create();
    Actor.setParent(smoke, layer3d);
    expect(Emitter3d.setTexture(smoke, tiles) && Emitter3d.getTexture(smoke) === tiles && Emitter3d.setTexture(smoke, 0),
        "an emitter3d's texture, and none");
    expect(Emitter3d.setSourceRect(smoke, 0, 0, 16, 16) && near(Emitter3d.getSourceRect(smoke).z, 16), "its source");
    expect(Emitter3d.setFrames(smoke, 2, 2, 3, 12) && Emitter3d.getFrameColumns(smoke) === 2 && Emitter3d.getFrameRows(smoke) === 2
        && Emitter3d.getFrameCount(smoke) === 3 && near(Emitter3d.getFrameRate(smoke), 12), "its flipbook");
    expect(Emitter3d.skipTrail(smoke), "its trail skipped");
    expect(Emitter3d.setRate(smoke, 30) && near(Emitter3d.getRate(smoke), 30), "its rate");
    expect(Emitter3d.setEmitting(smoke, true) && Emitter3d.isEmitting(smoke), "emitting");
    expect(Emitter3d.setMax(smoke, 64) && Emitter3d.getMax(smoke) === 64, "its max");
    expect(Emitter3d.setLife(smoke, 0.2, 0.5) && near(Emitter3d.getLife(smoke).x, 0.2) && near(Emitter3d.getLife(smoke).y, 0.5),
        "its life");
    expect(Emitter3d.setSpawnBox(smoke, 1, 2, 3) && near(Emitter3d.getSpawnBox(smoke).z, 3), "its spawn box");
    expect(Emitter3d.setSpawnSphere(smoke, 4) && near(Emitter3d.getSpawnSphere(smoke), 4), "its spawn sphere");
    expect(Emitter3d.setVelocity(smoke, 0, 5, 0, 0.5, 0.25) && near(Emitter3d.getVelocity(smoke).y, 5)
        && near(Emitter3d.getSpread(smoke), 0.5) && near(Emitter3d.getSpeedVariance(smoke), 0.25), "its velocity");
    expect(Emitter3d.setGravity(smoke, 0, -9.8, 0) && near(Emitter3d.getGravity(smoke).y, -9.8), "its gravity");
    expect(Emitter3d.setDrag(smoke, 0.5) && near(Emitter3d.getDrag(smoke), 0.5), "its drag");
    expect(Emitter3d.setInheritVelocity(smoke, 0.5) && near(Emitter3d.getInheritVelocity(smoke), 0.5), "its inherited velocity");
    expect(Emitter3d.setStretch(smoke, 0.1) && near(Emitter3d.getStretch(smoke), 0.1), "its stretch");
    expect(Emitter3d.setSpawnShell(smoke, true) && Emitter3d.isSpawnShell(smoke) && Emitter3d.setSpawnShell(smoke, false),
        "its spawn shell");
    expect(Emitter3d.setAlignedToMotion(smoke, true) && Emitter3d.isAlignedToMotion(smoke), "aligned to its motion");
    expect(Emitter3d.setWander(smoke, 0.5, 2) && near(Emitter3d.getWander(smoke).x, 0.5) && near(Emitter3d.getWander(smoke).y, 2)
        && !Emitter3d.setWander(smoke, -1, 1), "its wander");
    expect(Emitter3d.setOrbit(smoke, 1, 3) && near(Emitter3d.getOrbit(smoke).x, 1) && near(Emitter3d.getOrbit(smoke).y, 3),
        "its orbit");
    expect(Emitter3d.setPulse(smoke, 2, 1.5) && near(Emitter3d.getPulse(smoke).x, 2) && near(Emitter3d.getPulse(smoke).y, 1),
        "its pulse, its depth held to 1");
    expect(Emitter3d.setLocalSpace(smoke, true) && Emitter3d.isLocalSpace(smoke) && Emitter3d.setLocalSpace(smoke, false),
        "local space");
    expect(Emitter3d.setSize(smoke, 4, 1, 0.5) && near(Emitter3d.getSizeKeyValue(smoke, 0), 4)
        && near(Emitter3d.getSizeVariance(smoke), 0.5), "its sizes");
    expect(Emitter3d.clearSizeKeys(smoke) && Emitter3d.addSizeKey(smoke, 0.5, 2) && Emitter3d.getSizeKeyCount(smoke) === 1
        && near(Emitter3d.getSizeKeyTime(smoke, 0), 0.5), "a size key");
    expect(Emitter3d.setColor(smoke, Color.get(ColorStock.WHITE), 0) && Emitter3d.getColorKeyValue(smoke, 0) === Color.get(ColorStock.WHITE),
        "its colors");
    expect(Emitter3d.clearColorKeys(smoke) && Emitter3d.addColorKey(smoke, 0.5, Color.get(ColorStock.WHITE))
        && Emitter3d.getColorKeyCount(smoke) === 1 && near(Emitter3d.getColorKeyTime(smoke, 0), 0.5), "a color key");
    expect(Emitter3d.addPaletteColor(smoke, Color.get(ColorStock.WHITE)) && Emitter3d.getPaletteCount(smoke) === 1
        && Emitter3d.getPaletteColor(smoke, 0) === Color.get(ColorStock.WHITE) && Emitter3d.clearPalette(smoke), "its palette");
    expect(Emitter3d.setPaletteBlend(smoke, true) && Emitter3d.isPaletteBlend(smoke) && Emitter3d.setPaletteBlend(smoke, false),
        "its palette blended");
    expect(Emitter3d.setBirthColor(smoke, Color.make(255, 0, 0, 255)) && Emitter3d.getBirthColor(smoke) === Color.make(255, 0, 0, 255)
        && Emitter3d.setBirthColor(smoke, Color.get(ColorStock.WHITE)), "its birth color");
    expect(Emitter3d.setSpin(smoke, 1, 2) && near(Emitter3d.getSpin(smoke).x, 1) && near(Emitter3d.getSpin(smoke).y, 2), "its spin");
    expect(Emitter3d.setAlphaMode(smoke, AlphaMode.BLEND, 0.25) && Emitter3d.getAlphaMode(smoke) === AlphaMode.BLEND
        && near(Emitter3d.getAlphaCutoff(smoke), 0.25), "its alpha");
    expect(Emitter3d.setSeed(smoke, 42) && Emitter3d.getSeed(smoke) === 42, "its seed");
    expect(Emitter3d.setEnding(smoke, false) && !Emitter3d.isEnding(smoke) && Emitter3d.setLingering(smoke, true)
        && Emitter3d.isLingering(smoke), "ending, lingering");
    expect(Emitter3d.prewarm(smoke, 0.5) && Emitter3d.burst(smoke, 8) && Emitter3d.getCount(smoke) >= 8, "prewarmed, and a burst");
    expect(Emitter3d.clear(smoke) && Emitter3d.getCount(smoke) === 0, "its particles cleared");
    expect(Emitter3d.burstAt(smoke, 4, 3, 0, -2) && Emitter3d.getCount(smoke) === 4 && !Emitter3d.burstAt(smoke, -1, 0, 0, 0),
        "a burst at a place");
    Emitter3d.clear(smoke);
    Emitter3d.burst(smoke, 8);
    const sign = Sprite.create(tiles); // a 3D layer's sprite: the instanced batch
    Actor.setParent(sign, layer3d);
    Actor.setPosition(sign, 0, 2, 0);
    expect(Sprite.setFacing(sign, SpriteFacing.CAMERA_FIXED_Y) && Sprite.setSize(sign, 1, 1), "a sprite on the 3D layer");
    const banner = Text.create(0); // a 3D layer's text: a block facing as specified
    Actor.setParent(banner, layer3d);
    Actor.setPosition(banner, 0, 3, 0);
    expect(Text.setString(banner, "START") && Text.getFontSize(banner) === 1, "text on the 3D layer, a unit a line");
    expect(Text.setFacing(banner, SpriteFacing.CAMERA_FIXED_Y) && Text.getFacing(banner) === SpriteFacing.CAMERA_FIXED_Y,
        "its facing");
    expect(Sprite.setDepthOffset(sign, 0.01) && near(Sprite.getDepthOffset(sign), 0.01) && Text.setDepthOffset(banner, 0.02)
        && near(Text.getDepthOffset(banner), 0.02), "drawn nearer the camera: depth offsets");
    const sun = Light.create(LightType.SPOT);
    expect(Light.getType(sun) === LightType.SPOT && Light.setColor(sun, Color.get(ColorStock.GOLD))
        && Light.getColor(sun) === Color.get(ColorStock.GOLD), "a light's color");
    expect(Light.setIntensity(sun, 3) && Light.getIntensity(sun) === 3 && Light.setRange(sun, 20) && Light.getRange(sun) === 20,
        "its strength");
    expect(Light.setSpotCone(sun, 0.25, 0.5) && Light.getSpotCone(sun).x === 0.25 && Light.getSpotCone(sun).y === 0.5,
        "its cone");
    Actor.setParent(sun, layer3d);
    expect(Actor.setName(sun, "sun") && Layer3d.findActor(layer3d, "sun") === sun, "found on its layer");
    Actor.setPosition(sun, 0, 5, 0);
    const cube = Mesh.createCube(1, 1, 1);
    const model = Model.create(cube);
    expect(Model.setInstanceValue(model, 0.5) && Model.getInstanceValue(model) === 0.5 && Model.setInstanceValue(model, 0),
        "a model's instance value");
    expect(Model.getMesh(model) === cube && Model.setMesh(model, cube) && Model.setTint(model, Color.get(ColorStock.WHITE))
        && Model.getTint(model) === Color.get(ColorStock.WHITE), "a model");
    const own = Material.create(MaterialShading.UNLIT);
    expect(Model.setMaterial(model, 0, own) && Model.getMaterial(model, 0) === own && Resource.release(own), "its own material");
    Actor.setParent(model, layer3d);
    expect(Light.setShadowCasting(sun, true) && Light.isShadowCasting(sun) && Light.setShadowDistance(sun, 30)
        && Light.getShadowDistance(sun) === 30 && Light.setShadowMapSize(sun, 1000) && Light.getShadowMapSize(sun) === 512,
        "a light's shadows: on, their reach, their map (a power of two)");
    expect(Light.setShadowStrength(sun, 0.5) && Light.getShadowStrength(sun) === 0.5
        && Light.setShadowColor(sun, Color.get(ColorStock.DARKBLUE)) && Light.getShadowColor(sun) === Color.get(ColorStock.DARKBLUE),
        "how dark, and a tint");
    expect(Light.getShadowFilter(sun) === LightShadowFilter.SOFT && Light.setShadowFilter(sun, LightShadowFilter.HARD)
        && Light.getShadowFilter(sun) === LightShadowFilter.HARD && !Light.setShadowFilter(sun, 3), "its edges' filter");
    expect(Light.setShadowBias(sun, 2, 3) && Light.getShadowBias(sun).x === 2 && Light.getShadowBias(sun).y === 3
        && !Light.setShadowBias(sun, -1, 0), "its bias, a negative refused");
    expect(Model.isShadowCasting(model) && Model.setShadowCasting(model, false) && !Model.isShadowCasting(model)
        && Model.isShadowReceiving(model) && Model.setShadowReceiving(model, false) && !Model.isShadowReceiving(model)
        && Model.setShadowCasting(model, true) && Model.setShadowReceiving(model, true), "a model's shadows, cast and received");
    expect(Model.getShadowShape(model) === ShadowShape.MESH && Model.setShadowShape(model, ShadowShape.BLOB)
        && Model.getShadowShape(model) === ShadowShape.BLOB && !Model.setShadowShape(model, 2)
        && Model.setShadowShape(model, ShadowShape.MESH), "a model's shadow: its meshes, or a blob");
    Resource.release(cube);
    const moving = Model.create(0);
    Actor.setParent(moving, layer3d);
    expect(Actor.addComponent(moving, Component.MOTION) && Motion.setVelocity(moving, 0, 0, 1), "a model with motion");
    const shape = Shape3d.create();
    expect(Shape3d.getShape(shape) === Shape3dKind.NONE && Shape3d.setCube(shape, 1, 2, 3) && Shape3d.getShape(shape) === Shape3dKind.CUBE
        && Shape3d.getSize(shape).z === 3, "a 3D shape: a cube");
    expect(Shape3d.setSphere(shape, 2) && Shape3d.getRadius(shape) === 2 && Shape3d.setRectangle(shape, 1, 2)
        && Shape3d.getSize(shape).y === 2 && Shape3d.setCircle(shape, 1), "a sphere, a rectangle, a circle");
    expect(Shape3d.setLine(shape, 0, 0, 0, 1, 2, 3) && Shape3d.getLineStart(shape).x === 0 && Shape3d.getLineEnd(shape).z === 3,
        "a line");
    const points = [0, 0, 0, 1, 0, 0, 1, 1, 0];
    const back = zeros(9);
    expect(Shape3d.setLineStrip(shape, points) && Shape3d.getPointCount(shape) === 3 && Shape3d.getPoints(shape, back) === 9
        && back[7] === 1, "a line strip, from an array and back into one");
    expect(Shape3d.setColor(shape, Color.get(ColorStock.LIME)) && Shape3d.getColor(shape) === Color.get(ColorStock.LIME), "its color");
    Actor.setParent(shape, layer3d);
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
    expect(cube !== 0 && Mesh.createCube(1, 2, 3) === cube && Resource.release(cube), "a cube, shared");
    for (const mesh of [Mesh.createPlane(2, 2, 1), Mesh.createSphere(1, 8, 16), Mesh.createCylinder(1, 2, 12),
        Mesh.createCone(1, 2, 12), Mesh.createCapsule(0.5, 2, 8, 12), Mesh.createTorus(1, 0.25, 12, 8)])
        expect(mesh !== 0 && Mesh.getMaterialCount(mesh) === 1 && Resource.release(mesh), "a generated shape");
    const strip = Mesh.createTriangles([0, 0, 0, 0, 0, 1, 1, 0, 0], [], [], [0, 1, 2]);
    expect(strip !== 0 && Mesh.getMaterialCount(strip) === 1 && Resource.release(strip),
        "the application's own triangles");
    const land = Mesh.createHeightmap([0, 1, 0, 0, 1, 0], 3, 2, 2, 4);
    const corners = zeros(24);
    expect(Mesh.getVertexCount(land) === 6 && Mesh.getPositions(land, corners) === 18 && near(corners[4], 2)
        && Mesh.getNormals(land, corners) === 18 && Mesh.getUvs(land, corners) === 12 && near(corners[10], 1),
        "a heightmap: its corners, normals, and texture coordinates");
    const flat = zeros(18);
    Mesh.getPositions(land, flat);
    for (let i = 0; i < 6; i++)
        flat[i * 3 + 1] = 0.5;
    expect(Mesh.setPositions(land, flat) && near(Mesh.getBoundsMax(land).y, 0.5) && Mesh.setNormals(land, []) && Mesh.setUvs(land, [])
        && Mesh.getNormals(land, corners) === 18 && near(corners[1], 1), "changed in place: flattened, its normals recomputed");
    expect(Mesh.setColors(land, Array.from({ length: 24 }, (_, i) => (i % 4 === 1 ? 0.5 : 1.0))) && Mesh.getColors(land, corners) === 24
        && Math.abs(corners[1] - 0.5) < 1e-3 && !Mesh.setColors(land, [1.0, 0, 0, 1]),
        "its corners colored; a count that isn't its corners': refused");
    expect(Resource.release(land), "a heightmap released");
    const pieces = [Mesh.createCube(1, 1, 1), Mesh.createSphere(1, 8, 16)];
    const merged = Mesh.createMerged(pieces, 0);
    expect(merged !== 0 && Resource.getStatus(merged) === ResourceStatus.PENDING,
        "meshes merged: PENDING until created in the parts' update");
    for (const piece of pieces)
        Resource.release(piece);
    Resource.release(merged);
    const file = Mesh.create("models/toy_car.glb");
    car = Model.create(file);
    expect(file !== 0 && car !== 0 && Resource.release(file), "a glTF file's mesh, a model of it");
    const robotFile = Mesh.create("models/robot.glb");
    robot = Model.create(robotFile);
    Resource.release(robotFile);
    expect(Model.getAnimationCount(robot) === 0 && Model.findAnimation(robot, "Robot_Dance") === -1 && Model.getAnimation(robot) === -1
        && Model.getAnimationState(robot) === PlayState.STOPPED, "no animations while a skinned file loads");
    expect(Model.playAnimation(robot, 0, 0) && Model.getAnimationState(robot) === PlayState.PLAYING,
        "an animation played while it loads");
    const material = Mesh.getMaterial(cube, 0);
    expect(Material.getShading(material) === MaterialShading.PBR && Material.getFloat(material, "metallic") === 0, "the mesh's material");
    const own = Material.create(MaterialShading.UNLIT);
    expect(Material.setShading(own, MaterialShading.PBR) && Material.getShading(own) === MaterialShading.PBR, "a material's shading");
    expect(Material.setAlphaMode(own, AlphaMode.MASK, 0.25) && Material.getAlphaMode(own) === AlphaMode.MASK
        && Material.getAlphaCutoff(own) === 0.25, "its alpha mode");
    expect(Material.setDoubleSided(own, true) && Material.isDoubleSided(own), "double sided");
    expect(Material.setInt(own, "base_color_texture_texcoord", 1) && Material.getInt(own, "base_color_texture_texcoord") === 1, "an int");
    expect(Material.setFloat(own, "roughness", 0.5) && Material.getFloat(own, "roughness") === 0.5, "a float");
    expect(Material.setVec2(own, "normal_texture_scale", 2, 3) && Material.getVec2(own, "normal_texture_scale").y === 3, "a vec2");
    expect(Material.setVec3(own, "emissive", 1, 2, 3) && Material.getVec3(own, "emissive").z === 3, "a vec3");
    expect(Material.setVec4(own, "base_color", 1, 0, 0, 1) && Material.getVec4(own, "base_color").x === 1, "a vec4");
    expect(Material.setColor(own, "base_color", Color.get(ColorStock.WHITE)) && Material.getVec4(own, "base_color").w === 1
        && Material.getColor(own, "base_color") === Color.get(ColorStock.WHITE), "a color, read back");
    expect(Material.setTexture(own, "base_color_texture", tiles) && Material.getTexture(own, "base_color_texture") === tiles, "a texture");
    expect(Material.setTextureSampling(own, "base_color_texture", TextureWrap.CLAMP, TextureWrap.MIRROR, TextureFilter.NEAREST)
        && Material.getTextureWrapU(own, "base_color_texture") === TextureWrap.CLAMP
        && Material.getTextureWrapV(own, "base_color_texture") === TextureWrap.MIRROR
        && Material.getTextureFilter(own, "base_color_texture") === TextureFilter.NEAREST, "its sampling");
    expect(Resource.release(own), "a material released");
    // a custom shader's material (wgf_shader.h): its values stored by the shader's names while it loads
    const shader = Shader.create("shaders/toon.wgfshader");
    const toon = Material.createCustom(shader);
    expect(shader !== 0 && Material.getShader(toon) === shader && Material.getShading(toon) === MaterialShading.CUSTOM
        && Resource.release(shader), "a custom material, retaining its shader");
    expect(Material.setFloat(toon, "bands", 3) && Material.getFloat(toon, "bands") === 3, "a custom material's value");
    expect(Resource.release(toon), "a custom material released");
    // a cubemap (wgf_cubemap.h): six faces from one image in a layout or six files, sampled by a custom shader
    const skybox = Cubemap.create("textures/skybox.png", CubemapLayout.AUTO);
    const faces = Cubemap.createFaces("textures/particle.png", "textures/particle.png", "textures/particle.png",
        "textures/particle.png", "textures/particle.png", "textures/particle.png");
    expect(skybox !== 0 && Cubemap.getSize(skybox) === 0 && Cubemap.getLayout(faces) === CubemapLayout.FACES,
        "cubemaps, loading");
    const skyShader = Shader.create("shaders/skybox.wgfshader");
    const skyMaterial = Material.createCustom(skyShader);
    Resource.release(skyShader);
    expect(Material.setCubemap(skyMaterial, "sky", skybox) && Material.getCubemap(skyMaterial, "sky") === skybox
        && !Material.setCubemap(skyMaterial, "sky", tiles), "a custom material's cubemap, and a texture refused");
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
        expect(Camera3d.setFov(camera3d, 0.8) && Math.abs(Camera3d.getFov(camera3d) - 0.8) < 1e-4, "a 3D camera's field of view");
        expect(!Camera3d.setClip(camera3d, 2, 1) && Camera3d.setClip(camera3d, 0.5, 200) && Camera3d.getClip(camera3d).x === 0.5
            && Camera3d.getClip(camera3d).y === 200, "its clip planes");
        expect(Camera3d.setOrthoHeight(camera3d, 6) && Camera3d.getOrthoHeight(camera3d) === 6 && Camera3d.setOrthographic(camera3d, true)
            && Camera3d.isOrthographic(camera3d) && Camera3d.setOrthographic(camera3d, false), "orthographic");
        Actor.setPosition(camera3d, 6, 4, 6);
        const onScreen = Camera3d.worldToScreen(camera3d, 0, 0, 0);
        Camera3d.screenToOrigin(camera3d, onScreen.x, onScreen.y);
        Camera3d.screenToDirection(camera3d, onScreen.x, onScreen.y);
        expect(Actor.lookAt(camera3d, 0, 0, 0, 0, 1, 0) && !Actor.lookAt(camera3d, 6, 4, 6, 0, 1, 0), "aimed with lookAt");
    }
    if (frames === 2) meshes();
    if (frames === 2) makeLayer();
    if (frames >= 2) Layer3d.draw(layer3d);
    if (frames === 2) renderTarget();
    expect(Draw.begin3d(camera3d), "3D immediate mode");
    Draw.grid(4, 1, Color.get(ColorStock.GRAY));
    Draw.line3d(0, 0, 0, 1, 1, 1, Color.get(ColorStock.RED));
    Draw.cube(0, 0.5, 0, 1, 1, 1, Color.get(ColorStock.SKYBLUE));
    Draw.cubeWires(0, 0.5, 0, 1, 1, 1, Color.get(ColorStock.DARKBLUE));
    { // a skinned model as it stands, once its file is READY; refused before
        const ready = Resource.getStatus(Model.getMesh(robot)) === ResourceStatus.READY;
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
    expect(Font.getDefault() === 0 && Font.setDefault(font) && Font.getDefault() === font, "the default font");
    expect(Font.measure(font, "feature", 16).x > 0, "text measured");
    pixelFont = Font.create("fonts/gizmo5/gizmo5.fnt");
    expect(Font.getFilter(pixelFont) === TextureFilter.NEAREST && Font.setFilter(pixelFont, TextureFilter.LINEAR)
        && Font.getFilter(pixelFont) === TextureFilter.LINEAR && Font.setFilter(pixelFont, TextureFilter.NEAREST)
        && !Font.setFilter(font, TextureFilter.LINEAR), "a bitmap font's filter; a TrueType font doesn't have one");
    expect(Font.getSize(font) === 0, "a TrueType font doesn't have a size of its own");
    expect(Ui.setDocumentFont("Mono", font) && Ui.getDocumentFont("mono") === font, "a document's font family");
    expect(Ui.setDocumentFontFace("Mono", 700, false, font) && Ui.getDocumentFontFace("mono", 700, false) === font
        && Ui.setDocumentFontFace("Mono", 700, false, 0) && Ui.getDocumentFontFace("mono", 700, false) === 0,
        "a family's bold face, set and unset");
    menu = Document.create("ui/options.rml");
    expect(Document.setVisible(menu, true) && Document.isVisible(menu), "a document, shown once loaded");

    world = Layer2d.create();
    hud = Layer2d.create();
    camera = Camera2d.create();
    expect(Camera2d.setZoom(camera, 1.5) && near(Camera2d.getZoom(camera), 1.5), "a camera's zoom");
    expect(Layer2d.setCamera(world, camera) && Layer2d.getCamera(world) === camera, "a 2D layer's camera");
    {
        const shown = Layer2d.worldToScreen(world, 10, 20), under = Layer2d.screenToWorld(world, shown.x, shown.y);
        expect(near(under.x, 10) && near(under.y, 20), "a 2D layer's point on the screen and back");
    }
    const follower = Camera2d.create(), followed = Actor.create();
    expect(Follow.setTarget(follower, followed) && Follow.getTarget(follower) === followed, "a camera following");
    expect(Follow.setSmoothing(follower, 4) && near(Follow.getSmoothing(follower), 4) && Follow.setDeadZone(follower, 10, 8)
        && near(Follow.getDeadZone(follower).x, 10) && Follow.setBounds(follower, 0, 0, 100, 100)
        && near(Follow.getBounds(follower).z, 100), "its smoothing, dead zone, and bounds");
    expect(Follow.setOffset(follower, 0, 2, 5) && near(Follow.getOffset(follower).z, 5) && Follow.setMode(follower, FollowMode.ORBIT)
        && Follow.getMode(follower) === FollowMode.ORBIT && Follow.setOrbit(follower, 0.5, 0.2, 7)
        && near(Follow.getOrbit(follower).z, 7), "its offset, mode, and orbit");
    expect(World.setListener(followed) && World.getListener() === followed && World.setListener(0), "a listener actor");
    expect(Follow.shake(follower, 0.5) && near(Follow.getTrauma(follower), 0.5) && Actor.snap(follower) && Follow.setTarget(follower, 0),
        "shaken, snapped, and let go");
    const flier = Camera3d.create();
    expect(Fly.getMode(flier) === FlyMode.NONE && Fly.setSpeed(flier, 3) && near(Fly.getSpeed(flier), 3)
        && Fly.setSensitivity(flier, 0.002) && near(Fly.getSensitivity(flier), 0.002) && Fly.setRotationSpeed(flier, 1.5)
        && near(Fly.getRotationSpeed(flier), 1.5), "a flown camera's speed, sensitivity, and turn speed");
    expect(Fly.setLook(flier, 0.5, 2) && near(Fly.getLook(flier).x, 0.5) && near(Fly.getLook(flier).y, 1.5533430)
        && Fly.setLookHeld(flier, true) && Fly.isLookHeld(flier) && !Fly.setSpeed(flier, -1),
        "its look, the pitch clamped; looking while held; a negative speed refused");
    expect(Fly.setMode(flier, FlyMode.FREE) && Fly.getMode(flier) === FlyMode.FREE && Fly.setMode(flier, FlyMode.FIRST_PERSON)
        && Fly.setMode(flier, FlyMode.NONE) && Fly.getMode(flier) === FlyMode.NONE && !Fly.setMode(follower, FlyMode.FREE),
        "flown free, first person, and stopped; a 2D camera refused");
    Actor.destroy(flier, ActorDestroy.DESTROY_CHILDREN);

    const node = Actor.create(); // named apart from the asset group
    expect(Actor.setParent(node, world) && Actor.getParent(node) === world && Actor.getChildCount(world) === 1
        && Actor.getChild(world, 0) === node, "an actor on a 2D layer");
    expect(Actor.setName(node, "group") && Actor.getName(node) === "group" && Layer2d.findActor(world, "group") === node
        && Actor.find(world, "group") === node, "named: found on its layer, and by its path");
    expect(Actor.setTransform(node, 5, 6, 0, 0, 0, 0.5, 2, 2, 1), "a transform at once");
    expect(Actor.setPosition(node, 10, 20, 0) && near(Actor.getPosition(node).x, 10), "a position");
    expect(Actor.setRotation(node, 0, 0, 1) && near(Actor.getRotation(node).z, 1), "a rotation");
    expect(Actor.setScale(node, 2, 2, 1) && near(Actor.getScale(node).x, 2), "a scale");
    {
        const at = Actor.getWorldPosition(node), heading = Actor.getWorldDirection(node, 1, 0, 0);
        expect(near(Actor.getDrawnPosition(node).x, at.x) && near(Actor.getDrawnDirection(node, 1, 0, 0).y, heading.y)
            && near(heading.x * heading.x + heading.y * heading.y, 1), "where it is, drawn there, and its heading");
    }
    expect(Actor.setEnabled(node, true) && Actor.isEnabled(node) && Actor.setVisible(node, true) && Actor.isVisible(node),
        "on and shown");
    expect(Actor.setSuspendable(node, false) && !Actor.isSuspendable(node) && Actor.setSuspendable(node, true), "not suspendable");
    expect(Actor.isEnabledInTree(node), "enabled in the tree");
    expect(Actor.setPaused(node, true) && Actor.isPaused(node) && Actor.isPausedInTree(node) && Actor.setPaused(node, false)
        && !Actor.isPausedInTree(node), "paused and resumed");
    expect(Actor.getKind(node) === ActorKind.PLAIN && Actor.setIndex(node, 0) && Actor.getIndex(node) === 0, "its type and index");
    expect(Actor.moveToFront(node) && Actor.moveToBack(node) && Actor.getIndex(node) === 0, "to the front and the back");

    const shape = Shape2d.create();
    Actor.setParent(shape, node);
    expect(Shape2d.setRectangle(shape, 20, 10) && Shape2d.getShape(shape) === Shape2dKind.RECTANGLE
        && near(Shape2d.getSize(shape).x, 20), "a rectangle");
    expect(Shape2d.setCircle(shape, 4) && near(Shape2d.getRadius(shape), 4), "a circle");
    expect(Shape2d.setLine(shape, 0, 0, 3, 4) && near(Shape2d.getLineStart(shape).x, 0) && near(Shape2d.getLineEnd(shape).y, 4),
        "a line");
    expect(Shape2d.setPolygon(shape, [0, 0, 10, 0, 5, 8]) && Shape2d.getPointCount(shape) === 3, "a polygon");
    const points = zeros(6);
    expect(Shape2d.getPoints(shape, points) === 6 && near(points[2], 10), "its points");
    expect(near(Shape2d.getPivot(shape).x, 0.5) && Shape2d.setPivot(shape, 0, 1) && near(Shape2d.getPivot(shape).y, 1)
        && Shape2d.setPivot(shape, 0.5, 0.5), "centered as created, and a pivot");
    expect(Shape2d.setOutline(shape, 2) && near(Shape2d.getOutline(shape), 2), "an outline");
    expect(Shape2d.setCornerRadius(shape, 3) && near(Shape2d.getCornerRadius(shape), 3) && Shape2d.setCornerRadius(shape, 0),
        "a corner radius");
    expect(Shape2d.setColor(shape, white) && Shape2d.getColor(shape) === white, "its color");

    const sprite = Sprite.create(tiles);
    Actor.setParent(sprite, node);
    expect(Sprite.setTexture(sprite, tiles) && Sprite.getTexture(sprite) === tiles, "a sprite's texture");
    expect(Sprite.setSourceRect(sprite, 0, 0, 16, 16) && near(Sprite.getSourceRect(sprite).z, 16), "its source");
    expect(Sprite.setSize(sprite, 32, 32) && near(Sprite.getSize(sprite).y, 32), "its size");
    expect(Sprite.setPivot(sprite, 0.5, 0.5) && near(Sprite.getPivot(sprite).x, 0.5), "its pivot");
    expect(Sprite.setTint(sprite, white) && Sprite.getTint(sprite) === white, "its tint");
    expect(Sprite.setAlphaMode(sprite, AlphaMode.MASK, 0.25) && Sprite.getAlphaMode(sprite) === AlphaMode.MASK
        && near(Sprite.getAlphaCutoff(sprite), 0.25) && Sprite.setAlphaMode(sprite, AlphaMode.BLEND, 0.5), "its alpha mode");
    expect(Sprite.setPickAlpha(sprite, 0.5) && near(Sprite.getPickAlpha(sprite), 0.5) && !Sprite.setPickAlpha(sprite, 2)
        && Sprite.setPickAlpha(sprite, 0), "its pick alpha");
    expect(Actor.setPickable(sprite, false) && !Actor.isPickable(sprite) && Actor.setPickable(sprite, true) && Actor.isPickable(sprite),
        "pickable");
    const spriteMaterial = Material.create(MaterialShading.PBR);
    expect(Sprite.getMaterial(sprite) === 0 && Sprite.setMaterial(sprite, spriteMaterial) && Sprite.getMaterial(sprite) === spriteMaterial
        && Sprite.setMaterial(sprite, 0) && Resource.release(spriteMaterial), "a material of its own, and none again");
    expect(Sprite.setNineSlice(sprite, 4, 4, 4, 4) && Sprite.getNineSlice(sprite).x === 4 && Sprite.setNineSlice(sprite, 0, 0, 0, 0),
        "a nine-slice");
    expect(Sprite.setFacing(sprite, SpriteFacing.CAMERA_FIXED_Y) && Sprite.getFacing(sprite) === SpriteFacing.CAMERA_FIXED_Y
        && Sprite.setFacing(sprite, SpriteFacing.CAMERA), "its facing on a 3D layer");
    const sheet = Sheet.createGrid(tiles, 16, 16, 0, 0, 0);
    expect(Sheet.getTexture(sheet) === tiles && Sheet.addClip(sheet, "spin", [0, 1, 2], 0.1, SheetDirection.PING_PONG)
        && Sheet.getClipCount(sheet) === 1, "a sprite sheet and a clip");
    Sheet.getFrameCount(sheet);
    Sheet.getFrame(sheet, 0);
    const flipbook = Sprite.create(tiles);
    expect(Sprite.setSheet(flipbook, sheet) && Sprite.getSheet(flipbook) === sheet && Sprite.playClip(flipbook, "spin", true)
        && Sprite.getClip(flipbook) === "spin" && Sprite.getClipFrame(flipbook) === 0
        && Sprite.getClipState(flipbook) === PlayState.PLAYING, "a sprite playing it");
    expect(Sprite.setClipSpeed(flipbook, 2) && near(Sprite.getClipSpeed(flipbook), 2) && Sprite.pauseClip(flipbook)
        && Sprite.resumeClip(flipbook) && Sprite.stopClip(flipbook), "its speed, paused, resumed, stopped");
    Actor.destroy(flipbook, ActorDestroy.DESTROY_CHILDREN);
    Resource.release(sheet);
    gems = Sheet.create("sheets/gem.json");
    expect(Resource.getStatus(gems) === ResourceStatus.PENDING, "an atlas loading");
    island = Tilemap.create("maps/island.tmj");
    expect(Resource.getStatus(island) === ResourceStatus.PENDING && Tilemap.getColumns(island) === 0, "a Tiled map loading");
    const quads = SpriteBatch.create(tiles);
    Actor.setParent(quads, node);
    const floats = zeros(8);
    const ints = [0, 0];
    expect(Actor.getKind(quads) === ActorKind.SPRITE_BATCH && SpriteBatch.setTexture(quads, tiles)
        && SpriteBatch.getTexture(quads) === tiles, "a sprite batch's texture");
    expect(SpriteBatch.setCount(quads, 2) && SpriteBatch.getCount(quads) === 2, "its count");
    expect(SpriteBatch.setPositions(quads, 0, [40, 200, 60, 200]) === 2 && SpriteBatch.getPositions(quads, 0, floats) === 4
        && near(floats[2], 60), "its positions");
    expect(SpriteBatch.setSizes(quads, 0, [16, 16, 8, 8]) === 2 && SpriteBatch.getSizes(quads, 1, floats) === 2 && near(floats[0], 8),
        "its sizes");
    expect(SpriteBatch.setRotations(quads, 0, [0, 0.5]) === 2 && SpriteBatch.getRotations(quads, 1, floats) === 1
        && near(floats[0], 0.5), "its rotations");
    expect(SpriteBatch.setRegions(quads, 0, [0, 0, 16, 16]) === 1 && SpriteBatch.getRegions(quads, 0, floats) === 8
        && near(floats[2], 16), "its regions");
    expect(SpriteBatch.setTints(quads, 0, [white, white]) === 2 && SpriteBatch.getTints(quads, 0, ints) === 2
        && ints[1] === white, "its tints");
    expect(SpriteBatch.setPivot(quads, 0, 0) && near(SpriteBatch.getPivot(quads).y, 0), "its pivot");
    expect(SpriteBatch.setAlphaMode(quads, AlphaMode.ADD, 0.5) && SpriteBatch.getAlphaMode(quads) === AlphaMode.ADD
        && near(SpriteBatch.getAlphaCutoff(quads), 0.5), "its alpha mode");

    const label = Text.create(font);
    expect(Text.setSpacing(label, 1, 4) && Text.getSpacing(label).x === 1 && Text.getSpacing(label).y === 4
        && Text.setSpacing(label, 0, 0), "a text's letter and line spacing");
    Draw.setTextSpacing(0, 0);
    expect(Draw.getTextSpacing().x === 0, "immediate mode's");
    Actor.setParent(label, hud);
    expect(Text.setFont(label, font) && Text.getFont(label) === font, "a text's font");
    expect(Text.setString(label, "feature-test") && Text.getString(label) === "feature-test", "its string");
    expect(Text.setFontSize(label, 18) && near(Text.getFontSize(label), 18), "its size");
    expect(Text.setColor(label, white) && Text.getColor(label) === white, "its color");
    expect(Text.setWrapWidth(label, 200) && near(Text.getWrapWidth(label), 200), "its wrap");
    expect(Text.setAlign(label, TextHalign.CENTER, TextValign.MIDDLE) && Text.getHalign(label) === TextHalign.CENTER
        && Text.getValign(label) === TextValign.MIDDLE, "its alignment");

    const emitter = Emitter2d.create();
    Actor.setParent(emitter, world);
    expect(Emitter2d.setTexture(emitter, tiles) && Emitter2d.getTexture(emitter) === tiles && Emitter2d.setTexture(emitter, 0),
        "an emitter2d's texture, and none");
    expect(Emitter2d.setSourceRect(emitter, 0, 0, 16, 16) && near(Emitter2d.getSourceRect(emitter).z, 16), "its source");
    expect(Emitter2d.setFrames(emitter, 2, 2, 3, 12) && Emitter2d.getFrameColumns(emitter) === 2 && Emitter2d.getFrameRows(emitter) === 2
        && Emitter2d.getFrameCount(emitter) === 3 && near(Emitter2d.getFrameRate(emitter), 12), "its flipbook");
    expect(Emitter2d.skipTrail(emitter), "its trail skipped");
    expect(Emitter2d.setRate(emitter, 30) && near(Emitter2d.getRate(emitter), 30), "its rate");
    expect(Emitter2d.setEmitting(emitter, true) && Emitter2d.isEmitting(emitter), "emitting");
    expect(Emitter2d.setMax(emitter, 64) && Emitter2d.getMax(emitter) === 64, "its max");
    expect(Emitter2d.setLife(emitter, 0.2, 0.5) && near(Emitter2d.getLife(emitter).x, 0.2) && near(Emitter2d.getLife(emitter).y, 0.5),
        "its life");
    expect(Emitter2d.setSpawnBox(emitter, 2, 3) && near(Emitter2d.getSpawnBox(emitter).y, 3), "its spawn box");
    expect(Emitter2d.setSpawnCircle(emitter, 4) && near(Emitter2d.getSpawnCircle(emitter), 4), "its spawn circle");
    expect(Emitter2d.setVelocity(emitter, 10, 0, 0.5, 0.25) && near(Emitter2d.getVelocity(emitter).x, 10)
        && near(Emitter2d.getSpread(emitter), 0.5) && near(Emitter2d.getSpeedVariance(emitter), 0.25), "its velocity");
    expect(Emitter2d.setGravity(emitter, 0, 10) && near(Emitter2d.getGravity(emitter).y, 10), "its gravity");
    expect(Emitter2d.setDrag(emitter, 0.5) && near(Emitter2d.getDrag(emitter), 0.5), "its drag");
    expect(Emitter2d.setInheritVelocity(emitter, 0.5) && near(Emitter2d.getInheritVelocity(emitter), 0.5), "its inherited velocity");
    expect(Emitter2d.setStretch(emitter, 0.1) && near(Emitter2d.getStretch(emitter), 0.1), "its stretch");
    expect(Emitter2d.setSpawnShell(emitter, true) && Emitter2d.isSpawnShell(emitter) && Emitter2d.setSpawnShell(emitter, false),
        "its spawn shell");
    expect(Emitter2d.setAlignedToMotion(emitter, true) && Emitter2d.isAlignedToMotion(emitter), "aligned to its motion");
    expect(Emitter2d.setWander(emitter, 0.5, 2) && near(Emitter2d.getWander(emitter).x, 0.5)
        && near(Emitter2d.getWander(emitter).y, 2) && !Emitter2d.setWander(emitter, -1, 1), "its wander");
    expect(Emitter2d.setOrbit(emitter, 1, 3) && near(Emitter2d.getOrbit(emitter).x, 1) && near(Emitter2d.getOrbit(emitter).y, 3),
        "its orbit");
    expect(Emitter2d.setPulse(emitter, 2, 1.5) && near(Emitter2d.getPulse(emitter).x, 2) && near(Emitter2d.getPulse(emitter).y, 1),
        "its pulse, its depth held to 1");
    expect(Emitter2d.setLocalSpace(emitter, true) && Emitter2d.isLocalSpace(emitter) && Emitter2d.setLocalSpace(emitter, false),
        "local space");
    expect(Emitter2d.setSize(emitter, 4, 1, 0.5) && near(Emitter2d.getSizeKeyValue(emitter, 0), 4)
        && near(Emitter2d.getSizeVariance(emitter), 0.5), "its sizes");
    expect(Emitter2d.clearSizeKeys(emitter) && Emitter2d.addSizeKey(emitter, 0.5, 2) && Emitter2d.getSizeKeyCount(emitter) === 1
        && near(Emitter2d.getSizeKeyTime(emitter, 0), 0.5), "a size key");
    expect(Emitter2d.setColor(emitter, white, 0) && Emitter2d.getColorKeyValue(emitter, 0) === white, "its colors");
    expect(Emitter2d.clearColorKeys(emitter) && Emitter2d.addColorKey(emitter, 0.5, white) && Emitter2d.getColorKeyCount(emitter) === 1
        && near(Emitter2d.getColorKeyTime(emitter, 0), 0.5), "a color key");
    expect(Emitter2d.addPaletteColor(emitter, white) && Emitter2d.getPaletteCount(emitter) === 1
        && Emitter2d.getPaletteColor(emitter, 0) === white && Emitter2d.clearPalette(emitter), "its palette");
    expect(Emitter2d.setPaletteBlend(emitter, true) && Emitter2d.isPaletteBlend(emitter) && Emitter2d.setPaletteBlend(emitter, false),
        "its palette blended");
    expect(Emitter2d.setBirthColor(emitter, Color.make(255, 0, 0, 255)) && Emitter2d.getBirthColor(emitter) === Color.make(255, 0, 0, 255)
        && Emitter2d.setBirthColor(emitter, white), "its birth color");
    expect(Emitter2d.setSpin(emitter, 1, 2) && near(Emitter2d.getSpin(emitter).x, 1) && near(Emitter2d.getSpin(emitter).y, 2),
        "its spin");
    expect(Emitter2d.setAlphaMode(emitter, AlphaMode.BLEND, 0.25) && Emitter2d.getAlphaMode(emitter) === AlphaMode.BLEND
        && near(Emitter2d.getAlphaCutoff(emitter), 0.25), "its alpha");
    expect(Emitter2d.setSeed(emitter, 42) && Emitter2d.getSeed(emitter) === 42, "its seed");
    expect(Emitter2d.setEnding(emitter, false) && !Emitter2d.isEnding(emitter) && Emitter2d.setLingering(emitter, true)
        && Emitter2d.isLingering(emitter), "ending, lingering");
    expect(Emitter2d.prewarm(emitter, 0.5) && Emitter2d.burst(emitter, 8) && Emitter2d.getCount(emitter) >= 8,
        "prewarmed, and a burst");
    expect(Emitter2d.clear(emitter) && Emitter2d.getCount(emitter) === 0, "its particles cleared");
    expect(Emitter2d.burstAt(emitter, 4, 30, 40) && Emitter2d.getCount(emitter) === 4 && !Emitter2d.burstAt(emitter, -1, 0, 0),
        "a burst at a place");
    Emitter2d.clear(emitter);
    Emitter2d.burst(emitter, 8);

    const gone = Actor.create();
    Actor.destroy(gone, ActorDestroy.DESTROY_CHILDREN);
    expect(Actor.getKind(gone) === ActorKind.NONE, "an actor destroyed");
    expect(Texture.setSampling(tiles, TextureWrap.REPEAT, TextureWrap.CLAMP, TextureFilter.NEAREST)
        && Texture.getWrapU(tiles) === TextureWrap.REPEAT && Texture.getWrapV(tiles) === TextureWrap.CLAMP
        && Texture.getFilter(tiles) === TextureFilter.NEAREST, "a texture's sampling");
}

function scenes() {
    Behavior.register("Title", Title);
    behaviorsRunning = true;
    const title = Scene.create(), play = Scene.create(), pauseMenu = Scene.create(), loading = Scene.create();
    const playLayer = Layer2d.create();
    expect(title !== 0 && Scene.addLayer(play, playLayer) && Scene.getLayerCount(play) === 1
        && Scene.getLayer(play, 0) === playLayer, "scenes, one with a layer");
    Actor.addBehavior(title, "Title");
    expect(Stage.setTransition(Transition.NONE, 0) && Stage.getTransition() === Transition.NONE
        && Stage.getTransitionSeconds() === 0, "changes at once");
    Stage.setTransitionColor(Color.make(0, 0, 0, 255));
    expect(Stage.getTransitionColor() === Color.make(0, 0, 0, 255) && Stage.setTransitionEase(Easing.QUAD_OUT)
        && Stage.getTransitionEase() === Easing.QUAD_OUT, "the transition's color and ease");
    expect(Stage.pushScene(title) && Stage.getTopScene() === title && Stage.getSceneCount() === 1 && Stage.getScene(0) === title, "a title pushed");
    expect(Stage.replaceScene(play) && Stage.getTopScene() === play, "replaced by play");
    expect(Scene.setOpaque(pauseMenu, false) && !Scene.isOpaque(pauseMenu) && Scene.setPausing(pauseMenu, true)
        && Scene.isPausing(pauseMenu), "a pause menu over it");
    expect(Stage.pushScene(pauseMenu) && Actor.isPausedInTree(playLayer) && Stage.popScene() && !Actor.isPausedInTree(playLayer),
        "pushed, play paused; popped");
    expect(Stage.setLoadingScene(loading) && Stage.getLoadingScene() === loading && Stage.getLoadProgress() === 1
        && !Stage.isChanging() && Stage.getChangeProgress() === 0, "a loading scene; nothing changing");
    expect(!Scene.isWaitLoads(play) && Scene.setWaitLoads(play, true) && Scene.isWaitLoads(play)
        && Scene.setWaitLoads(play, false), "waiting for every load, or not");
    expect(Scene.setAssets(play, 0) && Scene.getAssets(play) === 0 && Scene.removeLayer(play, playLayer),
        "no assets; a layer removed");
    Stage.draw();
    Stage.setLoadingScene(0);
    // resources owned by a scene: the stage set the one on top; a level's own, freed with it
    expect(Resource.getOwner() === play, "the scene on top is the resource owner");
    const level = Scene.create();
    expect(Resource.setOwner(level) && Resource.getOwner() === level, "a level's scene the owner");
    const levelTexture = Texture.createBlank(4, 4);
    Actor.destroy(level, ActorDestroy.DESTROY_CHILDREN);
    expect(Resource.getStatus(levelTexture) === ResourceStatus.NONE && Resource.getOwner() === 0,
        "destroyed: its texture freed without a release, and no owner");
    expect(Resource.setOwner(play), "the owner the stage set, again");
}

function ecs() {
    scenes();
    Behavior.register("Rock", Rock);
    sceneFile = SceneFile.create("scenes/field.scene");
    pauseScene = Scene.createFromFile("scenes/pause.scene");
    expect(pauseScene !== 0 && Scene.getFile(pauseScene) !== 0 && Scene.getFile(0) === 0, "a scene made from its file");
    const ship = Shape2d.create();
    Actor.setParent(ship, world);
    expect(Actor.setName(ship, "probe ship") && Layer2d.findActor(world, "probe ship") === ship, "named");
    expect(Actor.setTransform(ship, 100, 100, 0, 0, 0, 0, 1, 1, 1) && Actor.snap(ship), "a transform, snapped");
    for (const c of [Component.MOTION, Component.BOUNDS, Component.LIFETIME, Component.COLLIDER, Component.VOICE])
        expect(Actor.addComponent(ship, c) && Actor.hasComponent(ship, c), `a component: ${c}`);
    expect(Actor.getCount() >= 1 && Actor.getVoice(ship) !== 0, "counted, and its voice");
    const motion = ship;
    expect(Motion.setVelocity(motion, 1, 0, 0) && near(Motion.getVelocity(motion).x, 1), "a velocity");
    expect(Motion.setSpin(motion, 0, 0, 1) && near(Motion.getSpin(motion).z, 1), "a spin");
    expect(Motion.setDamping(motion, 0.1) && near(Motion.getDamping(motion), 0.1), "damping");
    expect(Motion.setMaxSpeed(motion, 50) && near(Motion.getMaxSpeed(motion), 50), "a top speed");
    const bounds = ship;
    expect(Bounds.setRect(bounds, 0, 0, 640, 360) && near(Bounds.getRect(bounds).z, 640), "bounds");
    expect(Bounds.setMode(bounds, BoundsMode.BOUNCE) && Bounds.getMode(bounds) === BoundsMode.BOUNCE, "bouncing");
    expect(Bounds.setMode(bounds, BoundsMode.WRAP) && Bounds.getMode(bounds) === BoundsMode.WRAP, "wrapping");
    expect(Bounds.setMargin(bounds, 10) && near(Bounds.getMargin(bounds), 10), "a margin");
    expect(Bounds.setVisibleArea(bounds, true) && Bounds.isVisibleArea(bounds), "bounds the visible area");
    expect(Bounds.setRect(bounds, 0, 0, 640, 360) && !Bounds.isVisibleArea(bounds), "until a rectangle is set");
    const life = ship;
    expect(Lifetime.setSeconds(life, 100) && near(Lifetime.getSeconds(life), 100), "a lifetime");
    const collider = ship;
    expect(Collider.setRadius(collider, 8) && near(Collider.getRadius(collider), 8), "a collider");
    expect(Collider.setCollisionLayer(collider, 2) && Collider.getCollisionLayer(collider) === 2 && Collider.setCollisionMask(collider, 1)
        && Collider.getCollisionMask(collider) === 1, "its layers");
    Collider.getOverlaps(collider, [ship]);
    expect(Collider.setRectangle(collider, 16, 8) && Collider.getShape(collider) === ColliderShape.RECTANGLE
        && near(Collider.getSize(collider).x, 16), "a rectangle collider");
    expect(Collider.setPolygon(collider, [0, 0, 8, 0, 8, 8]) && Collider.getShape(collider) === ColliderShape.POLYGON
        && Collider.getPoints(collider, zeros(6)) === 6, "a polygon collider");
    expect(Collider.setSegment(collider, 0, 0, 0, 8) && Collider.getShape(collider) === ColliderShape.SEGMENT, "a segment collider");
    expect(Collider.setOffset(collider, 1, 2) && near(Collider.getOffset(collider).y, 2) && Collider.setOffset(collider, 0, 0),
        "an offset");
    expect(Collider.setBox(collider, 8, 8, 8) && Collider.getShape(collider) === ColliderShape.BOX
        && Collider.getBox(collider).z === 8, "a box collider");
    expect(Collider.getPush(collider, ship).x === 0 && Collider.getPush3d(collider, ship).z === 0
        && Collider.setRadius(collider, 8), "no push from itself; a circle again");
    {
        const hero = Actor.create();
        expect(Actor.addComponent(hero, Component.ARCADE2D), "a 2D body");
        const body = hero;
        expect(Arcade2d.setSize(body, 12, 20) && near(Arcade2d.getSize(body).y, 20) && Arcade2d.setVelocity(body, 3, 0)
            && near(Arcade2d.getVelocity(body).x, 3), "its size and velocity");
        expect(Arcade2d.setGravity(body, 900) && near(Arcade2d.getGravity(body), 900) && Arcade2d.setMaxFallSpeed(body, 600)
            && near(Arcade2d.getMaxFallSpeed(body), 600) && Arcade2d.setSolidMask(body, 1) && Arcade2d.getSolidMask(body) === 1,
            "its gravity, fall, mask");
        expect(!Arcade2d.isGrounded(body) && !Arcade2d.isBlockedLeft(body) && !Arcade2d.isBlockedRight(body)
            && !Arcade2d.isBlockedAbove(body) && Arcade2d.getAirTime(body) === 0, "not touching anything yet");
        const ground = Actor.create();
        expect(Arcade2d.setGrid(ground, [0, 1, 1, 1], 2, 16, 0, 0) && Arcade2d.getGridCell(ground, 1, 0) === 1
            && Arcade2d.setGridCell(ground, 0, 0, 1) && Arcade2d.clearGrid(ground), "a grid of solid cells");
        Actor.destroy(ground, ActorDestroy.DESTROY_CHILDREN);
        Actor.destroy(hero, ActorDestroy.DESTROY_CHILDREN);
    }
    {
        const body = Actor.create();
        expect(Actor.addComponent(body, Component.ARCADE3D), "a 3D body");
        expect(Arcade3d.setSize(body, 1, 2, 1) && near(Arcade3d.getSize(body).y, 2) && Arcade3d.setVelocity(body, 0, 0, 3)
            && near(Arcade3d.getVelocity(body).z, 3), "its size and velocity");
        expect(Arcade3d.setGravity(body, 30) && near(Arcade3d.getGravity(body), 30) && Arcade3d.setMaxFallSpeed(body, 40)
            && near(Arcade3d.getMaxFallSpeed(body), 40) && Arcade3d.setSolidMask(body, 1) && Arcade3d.getSolidMask(body) === 1,
            "its gravity, fall, mask");
        expect(!Arcade3d.isGrounded(body) && Arcade3d.getBlocked(body).y === 0 && Arcade3d.getAirTime(body) === 0,
            "not touching anything yet");
        const ground = Actor.create();
        expect(Arcade3d.setGrid(ground, [1, 1, 1, 1], 2, 2, 1, 0, 0, 0) && Arcade3d.getGridCell(ground, 1, 1, 0) === 1
            && Arcade3d.setGridCell(ground, 0, 0, 0, 0) && Arcade3d.setGridFromHeights(ground, [1, 2], 2, 1, 0, 0, 0)
            && Arcade3d.getGridCell(ground, 1, 0, 1) === 1 && Arcade3d.clearGrid(ground), "a grid of solid cells, and heights");
        Actor.destroy(ground, ActorDestroy.DESTROY_CHILDREN);
        Actor.destroy(body, ActorDestroy.DESTROY_CHILDREN);
    }
    {
        const room = Actor.create(), post = Actor.create();
        Actor.setParent(post, room);
        Actor.addComponent(post, Component.COLLIDER);
        Collider.setBox(post, 2, 2, 2);
        Actor.setPosition(post, 5, 0, 0);
        const near3 = [0, 0];
        const hits3 = zeros(7);
        expect(Collider.overlapSphere(room, 0, 0, 0, 4.5, -1, near3) === 1 && near3[0] === post
            && Collider.castRay(room, 0, 0, 0, 1, 0, 0, 10, -1, near3, hits3) === 1 && near(hits3[6], 4),
            "the colliders' query: a box within a radius, and met by a ray");
        Actor.destroy(room, ActorDestroy.DESTROY_CHILDREN);
    }
    expect(Actor.isCollidable(collider) && Actor.setCollidable(collider, false) && !Actor.isCollidable(collider)
        && Actor.setCollidable(collider, true), "a collider switched off and on");
    const id = Actor.addBehavior(ship, "Probe");
    const second = Actor.addBehavior(ship, "Probe");
    expect(id === 1 && second === 2 && Actor.getBehaviorCount(ship) === 2 && Actor.getBehavior(ship, 1) === second
        && Actor.findBehavior(ship, "Probe") === id, "two behaviors of a name");
    const behavior = ship;
    expect(Actor.getBehaviorName(behavior, id) === "Probe", "a behavior's name");
    expect(BehaviorComponent.setParam(behavior, id, "speed", "3.5") && BehaviorComponent.hasParam(behavior, id, "speed")
        && BehaviorComponent.getParam(behavior, id, "speed") === "3.5" && near(BehaviorComponent.getParamNumber(behavior, id, "speed"), 3.5)
        && !BehaviorComponent.hasParam(behavior, second, "speed"), "a parameter, its own");
    expect(BehaviorComponent.getParamCount(behavior, id) === 1 && BehaviorComponent.getParamKey(behavior, id, 0) === "speed",
        "the parameters listed");
    expect(BehaviorComponent.setParam(behavior, second, "self", "@.") && BehaviorComponent.getParamActor(behavior, second, "self") === ship
        && BehaviorComponent.getParamActor(behavior, id, "speed") === 0, "a parameter referring to an actor");
    expect(Actor.removeBehavior(ship, second) && Actor.getBehaviorCount(ship) === 1, "a behavior removed");
    expect(Actor.removeComponent(ship, Component.LIFETIME) && !Actor.hasComponent(ship, Component.LIFETIME), "a component removed");
    expect(Actor.countWithBehavior("Probe") === 1 && Actor.findWithBehavior("Probe", [0]) === 1, "behaviors found");
    const found = [ship];
    expect(Actor.countWithComponent(Component.COLLIDER) >= 1 && Actor.findWithComponent(Component.COLLIDER, found) === 1,
        "components found");
    World.getEventCount();
    const doomed = Actor.create();
    Actor.addComponent(doomed, Component.LIFETIME);
    Actor.destroy(doomed, ActorDestroy.DESTROY_CHILDREN);
    expect(Actor.getKind(doomed) === ActorKind.NONE && !Actor.hasComponent(doomed, Component.LIFETIME), "an actor destroyed");
}

function physics() {
    expect(Physics3d.setGravity(0, -9.81, 0) && near(Physics3d.getGravity().y, -9.81), "physics started, its gravity");
    const floor = Actor.create();
    Actor.setParent(floor, layer3d);
    expect(Actor.addComponent(floor, Component.BODY3D) && Actor.hasComponent(floor, Component.BODY3D), "a body");
    const body = floor;
    expect(Body3d.setType(body, Body3dType.STATIC) && Body3d.getType(body) === Body3dType.STATIC, "static");
    expect(Body3d.setShape(body, Body3dShape.BOX, 50, 1, 50) && Body3d.getShape(body) === Body3dShape.BOX
        && near(Body3d.getSize(body).x, 50), "a box");
    expect(Body3d.setMass(body, 0) && Body3d.getMass(body) === 0 && Body3d.setFriction(body, 0.8) && near(Body3d.getFriction(body), 0.8),
        "mass, friction");
    expect(Body3d.setBounce(body, 0.1) && near(Body3d.getBounce(body), 0.1) && Body3d.setDamping(body, 0.1, 0.2)
        && near(Body3d.getDamping(body).y, 0.2), "bounce, damping");
    expect(Body3d.setCollisionLayer(body, 4) && Body3d.getCollisionLayer(body) === 4 && Body3d.setCollisionMask(body, 3) && Body3d.getCollisionMask(body) === 3,
        "its layer and mask");
    expect(Body3d.setOffset(body, 0, 0.5, 0) && near(Body3d.getOffset(body).y, 0.5) && Body3d.setMassOffset(body, 0, -0.2, 0)
        && near(Body3d.getMassOffset(body).y, -0.2), "its offsets");
    const racer = Actor.create(); // named apart from the glTF file's car
    Actor.setParent(racer, layer3d);
    Actor.setPosition(racer, 0, 1, 0);
    Actor.addComponent(racer, Component.BODY3D);
    const carBody = racer;
    expect(Body3d.setVelocity(carBody, 0, 0, 1) && near(Body3d.getVelocity(carBody).z, 1) && Body3d.setSpin(carBody, 0, 1, 0)
        && near(Body3d.getSpin(carBody).y, 1) && Body3d.addImpulse(carBody, 0, 0, 10) && !Body3d.isSleeping(carBody), "moving");
    const wheels = Array.from({ length: 4 }, () => Actor.create());
    for (let i = 0; i < 4; i++) {
        Actor.setParent(wheels[i], racer);
        Actor.setPosition(wheels[i], i % 2 === 0 ? -0.8 : 0.8, -0.2, i < 2 ? 1.4 : -1.4);
    }
    expect(Actor.addComponent(racer, Component.VEHICLE), "a vehicle");
    const vehicle = racer;
    expect(Vehicle.setWheels(vehicle, wheels) && Vehicle.getWheelCount(vehicle) === 4 && Vehicle.getWheel(vehicle, 0) === wheels[0],
        "its wheels");
    expect(Vehicle.setWheelSize(vehicle, 0.34, 0.22) && Vehicle.setSuspension(vehicle, 0.3, 1.6, 0.5) && Vehicle.setSteering(vehicle, 0.5)
        && Vehicle.setGrip(vehicle, 1.2), "its wheels' settings");
    expect(Vehicle.setAntiRoll(vehicle, 4000) && near(Vehicle.getAntiRoll(vehicle), 4000), "its anti-roll bars");
    expect(near(Vehicle.getWheelSize(vehicle).x, 0.34) && near(Vehicle.getSuspension(vehicle).y, 1.6)
        && near(Vehicle.getSteering(vehicle), 0.5) && near(Vehicle.getGrip(vehicle), 1.2), "read back");
    expect(Vehicle.setEngine(vehicle, 420, 7000) && Vehicle.setGears(vehicle, [3.2, 2.1, 1.5])
        && Vehicle.setDrive(vehicle, VehicleDrive.REAR), "its drive train");
    expect(near(Vehicle.getEngine(vehicle).x, 420) && Vehicle.getGearCount(vehicle) === 3 && near(Vehicle.getGearRatio(vehicle, 1), 2.1)
        && Vehicle.getDrive(vehicle) === VehicleDrive.REAR, "its drive train read back");
    expect(Vehicle.setInput(vehicle, 1, 0, 0, false), "its intent");
    Vehicle.getSpeed(vehicle);
    Vehicle.getRpm(vehicle);
    Vehicle.getGear(vehicle);
    Vehicle.getWheelSlip(vehicle, 0);
    expect(Vehicle.reset(vehicle), "reset");
    const found = zeros(4);
    const hits = zeros(28);
    Physics3d.castRay(0, 10, 0, 0, -1, 0, 20, 0x7FFF, found, hits);
    Physics3d.castSphere(0, 10, 0, 0.5, 0, -1, 0, 20, 0x7FFF, found, hits);
    Physics3d.overlapSphere(0, 0, 0, 1, 0x7FFF, found);
    Physics3d.overlapBox(0, 0, 0, 1, 1, 1, 0x7FFF, found);
    const walker = Actor.create();
    Actor.setParent(walker, layer3d);
    Actor.setPosition(walker, 10, 3, 0);
    Actor.addComponent(walker, Component.BODY3D);
    const character = walker;
    expect(Body3d.setType(character, Body3dType.CHARACTER) && Body3d.setShape(character, Body3dShape.CAPSULE, 0.4, 1.8, 0),
        "a character");
    expect(Body3d.setStepHeight(character, 0.25) && near(Body3d.getStepHeight(character), 0.25) && Body3d.setMaxSlope(character, 0.7)
        && near(Body3d.getMaxSlope(character), 0.7), "its step and slope");
    expect(!Body3d.isGrounded(character) && Body3d.getGroundNormal(character).y === 0, "not yet standing");
}

function physics2d() {
    expect(Physics2d.setUnitsPerMeter(32) && Physics2d.getUnitsPerMeter() === 32, "2D physics in pixels: 32 a meter");
    expect(Physics2d.setGravity(0, 314) && near(Physics2d.getGravity().y, 314), "2D physics started, its gravity");
    const ground = Actor.create();
    Actor.setParent(ground, world);
    Actor.setPosition(ground, 0, 400, 0);
    expect(Actor.addComponent(ground, Component.BODY2D) && Actor.hasComponent(ground, Component.BODY2D), "a 2D body");
    expect(Body2d.setType(ground, Body2dType.STATIC) && Body2d.getType(ground) === Body2dType.STATIC, "static");
    expect(Body2d.setPoints(ground, [-300, 0, 300, 0]) && Body2d.getPoints(ground, zeros(4)) === 4
        && Body2d.setShape(ground, Body2dShape.CHAIN, 0, 0) && Body2d.getShape(ground) === Body2dShape.CHAIN, "a chain");
    expect(Body2d.setOffset(ground, 0, 2) && near(Body2d.getOffset(ground).y, 2), "its offset");
    const crate = Actor.create();
    Actor.setParent(crate, world);
    Actor.setPosition(crate, 0, 300, 0);
    Actor.addComponent(crate, Component.BODY2D);
    expect(Body2d.setShape(crate, Body2dShape.BOX, 32, 32) && near(Body2d.getSize(crate).x, 32), "a crate");
    expect(Body2d.setMass(crate, 2) && Body2d.getMass(crate) === 2 && Body2d.setFriction(crate, 0.4)
        && near(Body2d.getFriction(crate), 0.4), "mass, friction");
    expect(Body2d.setRollingResistance(crate, 0.02) && near(Body2d.getRollingResistance(crate), 0.02), "rolling resistance");
    expect(Body2d.setBounce(crate, 0.2) && near(Body2d.getBounce(crate), 0.2) && Body2d.setDamping(crate, 0.1, 0.3)
        && near(Body2d.getDamping(crate).y, 0.3), "bounce, damping");
    expect(Body2d.setGravityScale(crate, 0.5) && Body2d.getGravityScale(crate) === 0.5
        && Body2d.setFixedRotation(crate, true) && Body2d.isFixedRotation(crate)
        && Body2d.setBullet(crate, true) && Body2d.isBullet(crate), "gravity scale, fixed rotation, a bullet");
    expect(Body2d.setCollisionLayer(crate, 2) && Body2d.getCollisionLayer(crate) === 2 && Body2d.setCollisionMask(crate, 3) && Body2d.getCollisionMask(crate) === 3,
        "its layer and mask");
    expect(Body2d.setVelocity(crate, 10, 0) && near(Body2d.getVelocity(crate).x, 10) && Body2d.setSpin(crate, 1)
        && near(Body2d.getSpin(crate), 1) && Body2d.addImpulse(crate, 0, -5) && !Body2d.isSleeping(crate), "moving");
    const hero = Actor.create();
    Actor.setParent(hero, world);
    Actor.setPosition(hero, -100, 300, 0);
    Actor.addComponent(hero, Component.BODY2D);
    expect(Body2d.setType(hero, Body2dType.CHARACTER) && Body2d.setShape(hero, Body2dShape.CAPSULE, 10, 48)
        && Body2d.getType(hero) === Body2dType.CHARACTER, "a 2D character");
    expect(Body2d.setStepHeight(hero, 8) && Body2d.getStepHeight(hero) === 8 && Body2d.setMaxSlope(hero, 0.7)
        && near(Body2d.getMaxSlope(hero), 0.7), "its step and slope");
    expect(!Body2d.isGrounded(hero) && Body2d.getGroundNormal(hero).y === 0, "not yet standing");
    const found = zeros(4);
    const hits = zeros(20);
    Physics2d.castRay(0, 0, 0, 1, 500, 0x7FFF, found, hits);
    Physics2d.castCircle(0, 0, 8, 0, 1, 500, 0x7FFF, found, hits);
    Physics2d.overlapCircle(0, 300, 20, 0x7FFF, found);
    Physics2d.overlapBox(0, 300, 40, 40, 0x7FFF, found);
    const door = Actor.create();
    Actor.setParent(door, world);
    Actor.setPosition(door, 100, 300, 0);
    Actor.addComponent(door, Component.BODY2D);
    expect(Actor.addComponent(door, Component.JOINT2D) && Joint2d.setType(door, Joint2dType.REVOLUTE)
        && Joint2d.getType(door) === Joint2dType.REVOLUTE, "a 2D joint");
    expect(Joint2d.setTarget(door, crate) && Joint2d.getTarget(door) === crate && Joint2d.setTarget(door, 0), "its target");
    expect(Joint2d.setAnchor(door, -16, 0) && Joint2d.getAnchor(door).x === -16 && Joint2d.setTargetAnchor(door, 4, 0)
        && Joint2d.getTargetAnchor(door).x === 4, "its anchors");
    expect(Joint2d.setAxis(door, 0, 2) && Joint2d.getAxis(door).y === 1 && Joint2d.setLength(door, 20)
        && Joint2d.getLength(door) === 20, "its axis, its length");
    expect(Joint2d.setLimits(door, -1, 1) && Joint2d.getLimits(door).y === 1 && Joint2d.setLimited(door, false)
        && !Joint2d.isLimited(door), "its limits");
    expect(Joint2d.setMotor(door, 2, 50) && Joint2d.getMotor(door).y === 50 && Joint2d.setSpring(door, 4, 0.7)
        && near(Joint2d.getSpring(door).y, 0.7), "its motor, its spring");
    expect(Joint2d.setCollideConnected(door, true) && Joint2d.isCollideConnected(door) && Joint2d.setBreakForce(door, 1e6)
        && Joint2d.getBreakForce(door) === 1e6 && !Joint2d.isBroken(door), "colliding, its break force");
    expect(Joint2d.getAngle(door) === 0 && Joint2d.getTranslation(door) === 0, "not yet created");
}

let target = 0;
let targetRead = 0;
let screenRead = 0;

/** A render target: drawn into with the layer through another camera, then on the screen. */
function renderTarget() {
    target = Texture.createTarget(64, 48);
    expect(target !== 0 && Texture.getWidth(target) === 64, "a render target");
    expect(Render.setTargetClearColor(target, Color.get(ColorStock.DARKGRAY))
        && Render.getTargetClearColor(target) === Color.get(ColorStock.DARKGRAY), "its clear color");
    expect(!Render.beginTarget(tiles) && Render.beginTarget(target), "a texture that isn't a target refused, a target begun");
    expect(Render.getWidth() === 64 && Render.getHeight() === 48 && Render.getDpiScale() === 1, "inside it, its size");
    Layer3d.drawWith(layer3d, camera3d);
    Render.endTarget();
    Draw.texture(target, 220, 4, 64, 48, Color.get(ColorStock.WHITE));
    targetRead = Texture.read(target);
    screenRead = Render.readScreen();
    tilesRead = Texture.read(tiles);
    expect(TextureRead.getStatus(targetRead) === TextureReadStatus.PENDING
        && TextureRead.getStatus(tilesRead) === TextureReadStatus.PENDING, "a target read back, PENDING, and a texture of a file");
}

/** Images on the CPU: made in code (each generator), a pixel read and set, their bytes, a
 * texture made from one, saved as a PNG, and one loaded from a file (checked once READY). */
function images() {
    const red = Color.get(ColorStock.RED), blue = Color.get(ColorStock.BLUE), green = Color.get(ColorStock.GREEN);
    const black = Color.get(ColorStock.BLACK), white = Color.get(ColorStock.WHITE);
    checks = Image.createChecked(8, 4, 2, 2, red, blue);
    expect(checks !== 0 && Resource.getStatus(checks) === ResourceStatus.READY && Handle.getKindName(checks) === "gfx.image",
        "an image made in code: READY at once");
    expect(Image.getWidth(checks) === 8 && Image.getHeight(checks) === 4 && Image.getDataSize(checks) === 128
        && Image.getData(checks).length === 128, "its size, and its bytes");
    expect(Image.getPixel(checks, 0, 0) === red && Image.getPixel(checks, 2, 0) === blue && Image.getPixel(checks, 2, 2) === red, "checks");
    expect(Image.setPixel(checks, 1, 1, green) && Image.getPixel(checks, 1, 1) === green && !Image.setPixel(checks, 8, 0, green)
        && Image.getPixel(checks, -1, 0) === 0, "a pixel set and read; outside it refused");
    const ramp = Image.createGradientLinear(4, 2, 0, black, white);
    expect(Image.getPixel(ramp, 0, 1) === black && Image.getPixel(ramp, 3, 0) === white, "a linear gradient's ends");
    const radial = Image.createGradientRadial(5, 5, 0, white, black), square = Image.createGradientSquare(5, 5, 0, white, black);
    expect(Image.getPixel(radial, 2, 2) === white && Image.getPixel(radial, 0, 0) === black && Image.getPixel(square, 2, 2) === white
        && Image.getPixel(square, 4, 2) === black, "radial and square gradients: the middle inner, the edges outer");
    const flat = Image.createColor(2, 2, green);
    expect(Image.getPixel(flat, 1, 1) === green, "a color");
    const noise = Image.createWhiteNoise(16, 16, 0.5, 7), perlin = Image.createPerlinNoise(16, 16, 0, 0, 2, 7);
    const cells = Image.createCellular(16, 16, 4, 7);
    expect(sameBytes(Image.getData(noise), Image.getData(Image.createWhiteNoise(16, 16, 0.5, 7)))
        && sameBytes(Image.getData(perlin), Image.getData(Image.createPerlinNoise(16, 16, 0, 0, 2, 7)))
        && sameBytes(Image.getData(cells), Image.getData(Image.createCellular(16, 16, 4, 7))),
        "noise: the same for a seed");
    checksTexture = Texture.createFromImage(checks);
    expect(checksTexture !== 0 && Texture.getWidth(checksTexture) === 8 && !Texture.writeImage(checksTexture, checks),
        "a texture from an image; written once in its frame");
    const saved = Image.save(checks, "feature-image.png");
    expect(saved !== 0, "an image saved as a PNG");
    FsTask.destroy(saved);
    FsTask.destroy(Fs.remove("feature-image.png"));
    picture = Image.create("textures/tiles.png");
    expect(Resource.getStatus(picture) === ResourceStatus.PENDING && Image.getWidth(picture) === 0, "an image from a file, PENDING");
    for (const image of [ramp, radial, square, flat, noise, perlin, cells])
        Resource.release(image);
}

/** The read, the frame after: DONE with the target's pixels, or FAILED with no GPU (headless). */
function targetReadBack() {
    const status = TextureRead.getStatus(targetRead);
    const done = status === TextureReadStatus.DONE;
    const data = TextureRead.getData(targetRead);
    const width = TextureRead.getWidth(targetRead), height = TextureRead.getHeight(targetRead), size = TextureRead.getDataSize(targetRead);
    expect(done || status === TextureReadStatus.FAILED, "read in the next frame");
    expect(done ? width === 64 && height === 48 && size === 64 * 48 * 4 && data.length === size
        : width === 0 && height === 0 && size === 0, "DONE: its pixels, 4 bytes each; FAILED: none");
    expect(TextureRead.destroy(targetRead) && !TextureRead.isAlive(targetRead), "the read destroyed");
    { // a file's texture read: DONE where there is a GPU and it was READY in time, and made an image
        const tilesDone = TextureRead.getStatus(tilesRead) === TextureReadStatus.DONE;
        expect(tilesDone || TextureRead.getStatus(tilesRead) === TextureReadStatus.FAILED, "a file's texture read");
        const copy = Image.createFromRead(tilesRead);
        expect(tilesDone ? Image.getWidth(copy) === TextureRead.getWidth(tilesRead) && Image.getDataSize(copy) === TextureRead.getDataSize(tilesRead)
            : copy === 0, "an image of the read: its pixels; none of a FAILED read");
        if (tilesDone)
            Resource.release(copy);
        TextureRead.destroy(tilesRead);
    }
    expect(Texture.writeImage(checksTexture, checks) && !Texture.writeImage(checksTexture, checks),
        "a texture written with an image the frames after it was made; once a frame");
    const screenDone = TextureRead.getStatus(screenRead) === TextureReadStatus.DONE;
    expect(screenDone || TextureRead.getStatus(screenRead) === TextureReadStatus.FAILED, "the screen read as its frame ended");
    const shot = TextureRead.save(screenRead, "feature-shot.png");
    expect(screenDone ? shot !== 0 : shot === 0, "a screenshot saved; none from a FAILED read");
    if (screenDone) {
        FsTask.destroy(shot);
        FsTask.destroy(Fs.remove("feature-shot.png"));
    }
    TextureRead.destroy(screenRead);
}

// ---- the frames ----------------------------------------------------------------------

/** Picking in 3D and 2D, and the pointer over a layer's actors. */
function picking() {
    const hit = zeros(8);
    const cube = Mesh.createCube(1, 1, 1);
    const box = Model.create(cube);
    Resource.release(cube); // the model retains its own
    Actor.setParent(box, layer3d);
    Actor.setPosition(box, 100, 0, 0);
    expect(Layer3d.pickRay(layer3d, 100, 0, 10, 0, 0, -1, hit) === box && near(hit[2], 1) && near(hit[6], 0.5)
        && near(hit[7], 9.5), "a ray picks the nearest model: its normal, point, and distance");
    expect(Model.pickRay(box, 100, 0, 10, 0, 0, -1, hit) && near(hit[6], 0.5), "a model tested alone");
    expect(Layer3d.pickRay(layer3d, 100, 10, 10, 0, 0, -1, hit) === 0 && hit[7] === 0, "a ray past it: nothing");
    Layer3d.pick(layer3d, 320, 180, hit); // the screen's middle: whatever the layer has there
    Actor.destroy(box, ActorDestroy.DESTROY_CHILDREN);

    const mark = Shape2d.create();
    Shape2d.setRectangle(mark, 20, 20);
    Actor.setPosition(mark, 600, 300, 0);
    Actor.setParent(mark, hud);
    expect(Layer2d.pick(hud, 605, 307, hit) === mark && near(hit[2], 5) && near(hit[3], 7), "a 2D pick, its own point");
    expect(Layer2d.pick(hud, 500, 300, hit) === 0, "a 2D miss");
    const pointer = hud;
    expect(Pointer.setInteractive(pointer, true) && Pointer.isInteractive(pointer), "the HUD under the pointer");
    Pointer.getHovered();
    Pointer.getHeld();
    const over = mark;
    expect(Pointer.getHoverState(over) !== InputState.PRESSED || Pointer.getHovered() === mark, "its hover state");
    expect(Pointer.getPressState(over) === InputState.UP && !Pointer.isClicked(over), "no press, no click without input");
    expect(Pointer.setInteractive(pointer, false) && !Pointer.isInteractive(pointer), "and taken off");
    Actor.destroy(mark, ActorDestroy.DESTROY_CHILDREN);
}

function tick() {}

function frame() {
    frames++;
    Physics3d.drawBodies(Color.get(ColorStock.YELLOW)); // outside a 3D drawing: nothing, but reached
    Layer2d.draw(world);
    Physics2d.drawBodies(world, Color.get(ColorStock.YELLOW));
    Layer2d.draw(hud);
    Draw.rectangle(4, 4, 20, 10, Color.get(ColorStock.RED));
    Draw.rectangleLines(4, 20, 20, 10, 1, Color.get(ColorStock.GREEN));
    Draw.rectangleRounded(30, 4, 30, 16, 6, 0, Color.get(ColorStock.RED));
    Draw.rectangleRoundedLines(30, 24, 30, 16, 6, 4, 2, Color.get(ColorStock.GREEN));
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
    Render.popClip();
    threeD();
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
            && Debug.getFpsSize() === 14 && Debug.getFpsFont() === 0 && Debug.getFpsColor() === Color.get(ColorStock.LIME),
            "its style");
        Debug.setFpsVisible(true);
        expect(Debug.isFpsVisible(), "and shown");
        expect(Debug.getFrameStat(FrameStat.FRAMES) === 0, "frames counted from the first query");
        Debug.startFrameRecording();
        expect(Debug.isFrameRecording(), "the frames recorded");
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
    waitOnTasks();
    if (!spawned && Resource.getStatus(sceneFile) === ResourceStatus.READY && Scene.getLayerCount(pauseScene) > 0) {
        spawned = true;
        expect(Scene.getLayerCount(pauseScene) === 1 && !Scene.isOpaque(pauseScene)
            && Layer2d.findActor(Scene.getLayer(pauseScene, 0), "title") !== 0, "built as its file describes: its layer and settings");
        expect(SceneFile.getActorCount(sceneFile) === 4 && SceneFile.getPrefabCount(sceneFile) === 2 && SceneFile.getPrefabName(sceneFile, 0) === "rock"
            && SceneFile.hasPrefab(sceneFile, "spark"), "the scene file");
        expect(SceneFile.spawn(sceneFile, world) === 4, "the scene file's actors created");
        const spark = SceneFile.findPrefab(sceneFile, "spark");
        expect(spark !== 0 && Prefab.isAlive(spark) && Prefab.spawn(spark, world) !== 0, "a prefab found once, spawned");
        const placed = Prefab.spawnAt(spark, world, 10, 20, 0, 0.5);
        expect(placed !== 0 && near(Actor.getPosition(placed).x, 10) && near(Actor.getRotation(placed).z, 0.5),
            "a prefab spawned at a place, turned");
        // the typed layer's SceneFile.spawnPrefab: the prefab found, then spawned or spawned at a place
        expect(Prefab.spawn(SceneFile.findPrefab(sceneFile, "spark"), world) !== 0
            && near(Actor.getPosition(Prefab.spawnAt(SceneFile.findPrefab(sceneFile, "spark"), world, 5, 6, 0, 0)).y, 6),
            "spawned by name, at its own transform or placed");
        expect(Actor.isAlive(placed) && !Actor.isAlive(0) && Handle.isAlive(placed), "alive");
        Behavior.tag("Spark");
        expect(World.dump().indexOf("wgf-scene 2") === 0, "the world dumped");
    }
    if (frames >= 30 && spawned && step > 3 && menuDone && !reported
        && Resource.getStatus(Model.getMesh(robot)) !== ResourceStatus.PENDING
        && Resource.getStatus(gems) !== ResourceStatus.PENDING && Resource.getStatus(island) !== ResourceStatus.PENDING
        && Resource.getStatus(pixelFont) !== ResourceStatus.PENDING && Resource.getStatus(picture) !== ResourceStatus.PENDING) {
        expect(Resource.getStatus(picture) === ResourceStatus.READY && Image.getWidth(picture) === Texture.getWidth(tiles)
            && Image.getDataSize(picture) === Image.getWidth(picture) * Image.getHeight(picture) * 4,
            "an image from a file READY, at its size");
        expect(Font.getSize(pixelFont) === 10 && Font.measure(pixelFont, "AV", 10).x === 11,
            "a bitmap font READY: its own size, A and V kerned a pixel closer");
        finish();
    }
    if (frames > 600 && !reported) {
        expect(false, `still waiting at frame 600 (scene file ${Resource.getStatus(sceneFile)}, storage step ${step})`);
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
        if (uiIcon === 0)
            uiIcon = Texture.createView(tiles, 16, 0, 16, 16);
        const region = Texture.getRegion(uiIcon);
        expect(Texture.getSource(uiIcon) === tiles && Texture.getWidth(uiIcon) === 16 && region.x === 16 && region.z === 16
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
        if (fieldText === 0)
            fieldText = TextBuffer.createText("typed");
        if (secretText === 0)
            secretText = TextBuffer.createText("");
        expect(!Ui.textField("field", fieldText, "Name", 8) && TextBuffer.getText(fieldText) === "typed",
            "a text field, untouched, its buffer's text");
        expect(Ui.setInvalid(true) && Ui.isInvalid() && !Ui.passwordField("secret", secretText, null, 0) && Ui.setInvalid(false)
            && TextBuffer.getText(secretText) === "", "an invalid password field, empty");
        expect(Ui.textView("log", fieldText, 200, 60, true), "a text view");
        Ui.endPanel();
        expect(Ui.beginModal("modal") && Ui.label("Sure?", 0) && !Ui.isModalCancelled() && Ui.endModal(), "a modal");
        expect(Ui.end(), "a UI");
    }
    if (uiTarget === 0)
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
    const play = Document.find(menu, "play"), name = Document.find(menu, "name"), volume = Document.find(menu, "volume");
    const sound = Document.find(menu, "sound");
    const status = Document.find(menu, "status");
    expect(play !== 0 && Element.getDocument(play) === menu && Element.getId(play) === "play" && Document.find(menu, "nothing") === 0,
        "a document's elements, found by id");
    expect(Element.setText(status, "<feature>") && Element.getText(status) === "<feature>" && Element.setRml(status, "<b>bold</b>")
        && Element.getRml(status).indexOf("<b>") >= 0, "an element's text and RML");
    expect(Element.setAttribute(status, "data-x", "1") && Element.getAttribute(status, "data-x") === "1"
        && Element.hasAttribute(status, "data-x") && Element.removeAttribute(status, "data-x"), "an attribute");
    expect(Element.setClass(status, "hot", true) && Element.hasClass(status, "hot"), "a class");
    expect(Element.setProperty(status, "color", "#ff0000") && Element.getProperty(status, "color") !== "", "a property");
    expect(Element.setValue(name, "Feature") && Element.getValue(name) === "Feature", "a text field's value");
    expect(Element.setNumber(volume, 3) && Element.getNumber(volume) === 3, "a slider's number");
    expect(Element.setChecked(sound, false) && !Element.isChecked(sound), "a check box");
    expect(Element.isEnabled(name) && Element.setEnabled(name, false) && !Element.isEnabled(name) && Element.setEnabled(name, true),
        "a form control disabled");
    expect(Document.setFocus(menu, play) && Document.getFocus(menu) === play, "the focus");
    const events = zeros(16);
    Document.getEventCount(menu);
    expect(Document.popEvents(menu, events) % 2 === 0, "events, two ints each");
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

/** The storage's tasks, a step at a time: each step's done before the next is requested. */
let step = 0;

function waitOnTasks() {
    if (step > 3)
        return;
    for (const task of tasks)
        if (FsTask.getStatus(task) === FsTaskStatus.PENDING)
            return;
    for (const task of tasks) {
        const status = FsTask.getStatus(task);
        switch (step) {
            case 0: // mkdir, write
                expect(status === FsTaskStatus.DONE, `created and written: ${FsTask.getPath(task)}`);
                break;
            case 1: // read, exists
                expect(status === FsTaskStatus.DONE, `read and found: ${FsTask.getPath(task)}`);
                if (FsTask.getDataSize(task) > 0)
                    expect(FsTask.getText(task) === "feature" && FsTask.getData(task).length === 7, "read back");
                break;
            default: // remove, then rmdir
                expect(status === FsTaskStatus.DONE, `removed: ${FsTask.getPath(task)}`);
        }
        FsTask.destroy(task);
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
    expect(Resource.getStatus(Model.getMesh(robot)) === ResourceStatus.READY && Model.getAnimationCount(robot) === 14,
        "a skinned file loaded: its 14 animations");
    const dance = Model.findAnimation(robot, "Robot_Dance"), wave = Model.findAnimation(robot, "Robot_Wave");
    expect(dance >= 0 && Model.getAnimationName(robot, dance) === "Robot_Dance" && Model.findAnimation(robot, "nope") === -1,
        "animations found by name");
    expect(near(Model.getAnimationDuration(robot, dance), 3.3333333), "an animation's length");
    expect(Model.playAnimation(robot, dance, 0) && Model.getAnimation(robot) === dance && Model.getAnimationWeight(robot) === 1,
        "played, cut to");
    expect(Model.setAnimationTime(robot, 1.5) && near(Model.getAnimationTime(robot), 1.5), "its time set");
    expect(Model.setAnimationSpeed(robot, 0.5) && Model.getAnimationSpeed(robot) === 0.5, "its speed");
    expect(Model.setAnimationLoop(robot, false) && !Model.isAnimationLoop(robot) && Model.setAnimationLoop(robot, true), "looping");
    expect(Model.playAnimation(robot, wave, 0.25) && Model.getAnimationWeight(robot) === 0, "crossfaded into another");
    expect(Model.playLayerAnimation(robot, 0, dance, "Torso", 0, true) && Model.getLayerAnimation(robot, 0) === dance
        && Model.getLayerState(robot, 0) === PlayState.PLAYING && Model.getLayerWeight(robot, 0) === 1
        && Model.stopLayerAnimation(robot, 0, 0), "a layer from the torso up, and stopped");
    {
        const twin = Model.create(Model.getMesh(robot));
        expect(Model.syncAnimation(twin, robot) && Model.getAnimation(twin) === Model.getAnimation(robot), "a model synced to another");
        expect(Model.findNode(robot, "Hand.R") !== 0 && Model.findNode(robot, "nope") === 0, "a socket found by name");
        Actor.destroy(twin, ActorDestroy.DESTROY_CHILDREN);
    }
    expect(Model.pauseAnimation(robot) && Model.getAnimationState(robot) === PlayState.PAUSED && Model.resumeAnimation(robot)
        && Model.stopAnimation(robot) && Model.getAnimationState(robot) === PlayState.STOPPED, "paused, resumed, stopped");
    expect(Model.setAnimations(robot, Model.getMesh(robot)) && Model.getAnimations(robot) === Model.getMesh(robot)
        && Model.getAnimationCount(robot) === 14 && Model.setAnimations(robot, 0), "clips from a file by its nodes' names, and its own again");
}

function finish() {
    reported = true;
    expect(rocksMade === 3, `the scene file's rocks assigned their behaviors (${rocksMade})`);
    expect(titleEntered === 1 && titleExited === 1, `a screen's behavior notified it came and went (${titleEntered}, ${titleExited})`);
    expect(tiles !== 0 && Texture.getWidth(tiles) > 0 && Texture.getHeight(tiles) > 0, "a texture loaded");
    expect(Resource.getPath(tiles) === "textures/tiles.png" && Resource.getStatus(tiles) === ResourceStatus.READY, "a resource");
    expect(Handle.getKindName(tiles) === "gfx.texture", "its kind");
    expect(Resource.getStatus(Model.getMesh(car)) === ResourceStatus.READY && Actor.find(car, "toy_car/body/wheel_fl") !== 0,
        "a glTF file loaded, its nodes under its model");
    skinning();
    tilemap();
    { // the atlas, loaded
        expect(Resource.getStatus(gems) === ResourceStatus.READY && Sheet.getFrameCount(gems) === 4
            && Sheet.getFrameName(gems, 0) === "gem_1.png" && Sheet.findFrame(gems, "gem_3.png") === 2,
            "an atlas read: its frames by name");
        expect(Sheet.getClipCount(gems) === 1 && Sheet.getClipName(gems, 0) === "gem" && Sheet.findClip(gems, "gem") === 0,
            "its numbered run, a clip");
        expect(Sheet.setClipEvent(gems, "gem", 0, 5) && Sheet.getClipEvent(gems, "gem", 0) === 5, "an event on its first frame");
        const gem = Sprite.create(0);
        const taken = [0, 0];
        expect(Sprite.setSheet(gem, gems) && Sprite.playClip(gem, "gem", true) && Sprite.popClipEvents(gem, taken) === 1 && taken[0] === 5,
            "played: its first frame's event");
        expect(Sprite.setClipFacing(gem, "left") && Sprite.getClipFacing(gem) === "left" && Sprite.getClip(gem) === "gem",
            "a facing it doesn't have a clip for");
        Actor.destroy(gem, ActorDestroy.DESTROY_CHILDREN);
        Resource.release(gems);
    }
    expect(Sound.getDuration(music) >= 0 && Sound.getDuration(click) > 0, "the sounds' lengths");
    AssetTask.getStatus(ensure);
    AssetTask.getPath(ensure);
    AssetTask.getProgress(ensure);
    AssetTask.destroy(ensure);
    AssetTask.destroy(group);
    AssetTask.getStatus(ping);
    AssetTask.getMilliseconds(ping);
    AssetTask.destroy(ping);
    Voice.stop(voice);
    Voice.destroy(voice);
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
    expect(Resource.getStatus(island) === ResourceStatus.READY && Tilemap.getColumns(island) === 24 && Tilemap.getRows(island) === 16
        && Tilemap.getTileWidth(island) === 16 && Tilemap.getTileHeight(island) === 16
        && Tilemap.getBackgroundColor(island) === 0x18202cff, "a Tiled map read: its size, tile size, background");
    expect(Tilemap.getLayerCount(island) === 5 && Tilemap.getLayerName(island, 0) === "ground" && Tilemap.findLayer(island, "props") === 2
        && Tilemap.getLayerKind(island, 3) === TilemapLayerKind.OBJECTS && Tilemap.getLayerKind(island, 4) === TilemapLayerKind.IMAGE
        && Tilemap.getLayerTexture(island, 4) !== 0 && Tilemap.getLayerTexture(island, 0) === 0, "its layers, an image layer's image");
    expect(Tilemap.getTilesetCount(island) === 3 && Tilemap.getTilesetName(island, 0) === "tiles"
        && Tilemap.getTilesetFirstGid(island, 1) === 9 && Tilemap.getTilesetTileCount(island, 0) === 8
        && Tilemap.getTilesetTexture(island, 1) !== 0, "its tilesets");
    expect(Tilemap.getOrientation(island) === TilemapOrientation.ORTHOGONAL && !Tilemap.isInfinite(island)
        && Tilemap.getOriginColumn(island) === 0 && Tilemap.getOriginRow(island) === 0 && Tilemap.getPixelWidth(island) === 384
        && Tilemap.getPixelHeight(island) === 256 && Tilemap.getCellMiddle(island, 1, 1).x === 24
        && Tilemap.getColumnAt(island, 40, 40) === 2 && Tilemap.getRowAt(island, 40, 40) === 2,
        "its grid: orthogonal, finite, its size in pixels, cells and points");
    expect(Tilemap.getTerrainsetCount(island) === 1 && Tilemap.getTerrainsetName(island, 0) === "trail"
        && Tilemap.getTerrainsetKind(island, 0) === TilemapTerrainKind.CORNER && Tilemap.getTerrainsetTileset(island, 0) === 2
        && Tilemap.findTerrainset(island, "trail") === 0 && Tilemap.getTerrainCount(island, 0) === 1
        && Tilemap.getTerrainName(island, 0, 1) === "dirt" && Tilemap.findTerrain(island, 0, "dirt") === 1
        && Tilemap.getTileTerrain(island, 0, 13 + 15, 1) === 1, "its terrain set");
    let hero = 0;
    while (hero < Tilemap.getObjectCount(island, 3) && Tilemap.getObjectName(island, 3, hero) !== "hero")
        hero++;
    expect(Tilemap.getObjectClass(island, 3, hero) === "hero" && Tilemap.getObjectShape(island, 3, hero) === TilemapShape.POINT
        && Tilemap.getObjectId(island, 3, hero) === hero + 1 && near(Tilemap.getObjectPosition(island, 3, hero).x, 72)
        && Tilemap.getObjectSize(island, 3, hero).x === 0 && Tilemap.getObjectRotation(island, 3, hero) === 0
        && Tilemap.isObjectVisible(island, 3, hero) && Tilemap.getObjectTile(island, 3, hero) === 0
        && Tilemap.getObjectPointCount(island, 3, hero) === 0 && Tilemap.getObjectPoints(island, 3, hero, [0, 0]) === 0
        && near(Tilemap.getObjectMiddle(island, 3, hero).y, 152), "an object: its name, class, shape, place");
    expect(Tilemap.getObjectTile(island, 3, 20) === 8 && Tilemap.getObjectTileFlips(island, 3, 20) === TilemapFlip.X
        && near(Tilemap.getObjectMiddle(island, 3, 20).x, 48) && near(Tilemap.getObjectMiddle(island, 3, 20).y, 56),
        "a tile object: its tile, flips, and middle");
    expect(Tilemap.getPropertyCount(island, -1, -1) === 1 && Tilemap.getPropertyName(island, -1, -1, 0) === "title"
        && Tilemap.getProperty(island, -1, -1, "title") === "Coin island"
        && Tilemap.getPropertyType(island, 3, hero, "speed") === TilemapPropertyType.FLOAT
        && near(Tilemap.getPropertyNumber(island, 3, hero, "speed"), 40), "the map's and an object's properties");
    expect(Tilemap.getTileClass(island, 8) === "rock" && Tilemap.getTilePropertyCount(island, 8) === 1
        && Tilemap.getTilePropertyName(island, 8, 0) === "solid"
        && Tilemap.getTilePropertyType(island, 8, "solid") === TilemapPropertyType.BOOL
        && Tilemap.getTileProperty(island, 8, "solid") === "true" && Tilemap.getTilePropertyNumber(island, 8, "solid") === 1,
        "a tile's class and properties");
    const root = Tilemap.spawn(island, world);
    const ground = Actor.find(root, "ground");
    const props = Actor.find(root, "props");
    const things = Actor.find(root, "things");
    const trail = Actor.find(root, "trail");
    expect(root !== 0 && Actor.getChildCount(root) === 5 && TilemapLayer.getMap(ground) === island && TilemapLayer.getLayerIndex(props) === 2
        && Actor.getKind(ground) === ActorKind.TILEMAP_LAYER, "placed: a layer actor each");
    expect(TilemapLayer.getObjectActor(things, 20) !== 0 && TilemapLayer.getObjectActor(things, 0) === 0,
        "a tile object drawn as its tile");
    expect(TilemapLayer.paintTerrain(trail, 5, 5, 0, 1) && TilemapLayer.getCell(trail, 5, 5) === 13 + 15
        && TilemapLayer.getCell(trail, 4, 4) === 13 + 4 && TilemapLayer.getCellMiddle(trail, 5, 5).x === 88,
        "terrain painted, the cells around fitted");
    expect(TilemapLayer.getCell(ground, 0, 0) === 1 && TilemapLayer.getCell(props, 21, 9) === 8
        && TilemapLayer.getCellFlips(props, 21, 9) === TilemapFlip.X && TilemapLayer.setCell(ground, 0, 0, 2, TilemapFlip.NONE)
        && TilemapLayer.getCell(ground, 0, 0) === 2, "a cell read and set");
    const cells = zeros(24 * 16);
    expect(TilemapLayer.getCells(ground, cells) === 24 * 16 && cells[0] === 2 && TilemapLayer.setCells(ground, cells),
        "every cell, in bulk");
    expect(TilemapLayer.getColumnAt(ground, 40, 0) === 2 && TilemapLayer.getRowAt(ground, 0, 40) === 2, "a cell from a point");
    const walls = things;
    expect(Arcade2d.setGridFromLayer(walls, props) && Arcade2d.getGridCell(walls, 21, 9) === 1 && Arcade2d.getGridCell(walls, 4, 9) === 0,
        "a layer's cells a 2D body's solid grid");
    expect(SceneFile.spawnObjects(sceneFile, things) === 0, "the field's scene file doesn't have a prefab of the map's classes");
    Actor.destroy(root, ActorDestroy.DESTROY_CHILDREN);
    Resource.release(island);
}

function shutdown() {
    if (typeof process !== "undefined") process.exitCode = reported && failures === 0 && missing().length === 0 ? 0 : 1;
}
