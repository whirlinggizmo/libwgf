// The game rung, on the JS binding's typed layer: helix-raylib's size ladder's `10-game`
// (../helix's engines/raylib/tests/sizes/10-game), written on libwgf feature for feature, as a libwgf game
// writes it, so the two pages' sizes can be set side by side (docs/COMPARISON.md, "Size"). What
// a real game uses, a file format of each kind:
// - a skinned glTF model, lit, its idle and run crossfaded by how it moves;
// - PNG textures and a sprite sheet's clip, a TTF font and the built-in one;
// - 2D and 3D, each with a camera;
// - a shader of its own, as a screen effect, over the world drawn into a render target;
// - sound effects (WAV) and music (Ogg, streamed);
// - the keyboard, the mouse, a pad, and touch; a ray from the pointer to the ground;
// - a save kept and read back; collisions; fullscreen and the window's size.
// Measured by tools/measure_sizes.py as a game's web export is (`game:game-rung`); run only by
// its smoke autopilot.
import createWgfHost from "./wgf-host.js";
import { Actor, App, Asset, Camera2d, Camera3d, Collide2d, Collide3d, Color, ColorStock, Debug, Draw, Font, Fs,
    FsTask, FsTaskStatus, Gamepad, GamepadAxis, GamepadButton, Keyboard, KeyboardKey, Light, LightType, Loop,
    Material, Mesh, Model, Mouse, MouseButton, Presentation, PresentationMode, Rng, Render, Resource, Shader,
    Sheet, SheetDirection, Sound, Sprite, Layer2d, Layer3d, Text, Texture, Touch, Voice, Window,
    attach } from "./wgf-typed.js";

const host = await createWgfHost({
    canvas: document.getElementById("canvas"),
    // libwgf logs every level to stderr: only its errors are the console's
    printErr: (text) => (/^\[(ERROR|FATAL)/.test(text) ? console.error : console.log)(text),
    // an autopilot run (wgf autopilot --web), when one was handed the page
    ...(typeof globalThis.wgfAutopilot === "string" ? { wgfAutopilot: globalThis.wgfAutopilot } : {}),
});
attach(host);

let world, camera, hero, overlay, spark, gem, tile, scoreText, target, effect, jump, coin, load = 0;
let idle = -1, run = -1, running = false, clipAdded = false;
let px = 0, pz = 0, coinX = 3, coinZ = 0, score = 0, best = 0, time = 0;
const hit = [0, 0, 0, 0, 0, 0];
const pointer = { x: 0, y: 0 }, from = { x: 0, y: 0, z: 0 }, way = { x: 0, y: 0, z: 0 };

function init() {
    Asset.setHost("assets");
    Render.setClearColor(Color.get(ColorStock.BLACK));

    // 3D: a lit layer, the hero on it
    camera = Camera3d.create();
    Actor.setPosition(camera, 6, 4, 6);
    Actor.lookAt(camera, 0, 1.5, 0, 0, 1, 0);
    world = Layer3d.create();
    Layer3d.setCamera(world, camera);
    Actor.setParent(camera, world);
    Layer3d.setAmbient(world, Color.get(ColorStock.WHITE), 0.3);
    const sun = Light.create(LightType.POINT);
    Actor.setPosition(sun, 2, 4, 2);
    Light.setIntensity(sun, 20);
    Actor.setParent(sun, world);
    const mesh = Mesh.create("models/woman_casual/woman_casual.glb");
    hero = Model.create(mesh);
    Resource.release(mesh);
    Actor.setParent(hero, world);

    // the world drawn into a target, then to the screen through a shader of its own
    target = Texture.createTarget(400, 225);
    Render.setTargetClearColor(target, Color.get(ColorStock.SKYBLUE));
    effect = Material.createCustom(Shader.create("shaders/scanlines.wgfshader"));
    Material.setFloat(effect, "lines", 225);
    Material.setFloat(effect, "darkness", 0.25);
    Material.setFloat(effect, "offset", 0.5);
    Render.addEffect(effect);

    // 2D: tiles and a sprite from a sheet under a 2D camera, then the text
    overlay = Layer2d.create();
    const camera2d = Camera2d.create();
    Camera2d.setZoom(camera2d, 1);
    Actor.setParent(camera2d, overlay);
    Layer2d.setCamera(overlay, camera2d);
    tile = Sprite.create(Texture.create("textures/hex_tiles.png"));
    Sprite.setSourceRect(tile, 0, 0, 32, 32);
    Sprite.setPivot(tile, 0, 0);
    Actor.setPosition(tile, -400, 193, 0);
    Actor.setParent(tile, overlay);
    gem = Sheet.create("sheets/gem.json");
    spark = Sprite.create(Sheet.getTexture(gem));
    Sprite.setSheet(spark, gem);
    Sprite.setSize(spark, 32, 32);
    Actor.setParent(spark, overlay);
    scoreText = Text.create(Font.create("fonts/Komika/KOMIKAH_.ttf"));
    Text.setFontSize(scoreText, 32);
    Text.setColor(scoreText, Color.get(ColorStock.WHITE));
    Actor.setPosition(scoreText, -380, -205, 0);
    Actor.setParent(scoreText, overlay);

    // sound: two effects and music streamed
    jump = Sound.create("sounds/jump.wav");
    coin = Sound.create("sounds/coin.wav");
    const music = Voice.create(Sound.createStreamed("sounds/click_004.ogg"));
    Voice.setLoop(music, true);
    Voice.play(music);

    load = Fs.read("user:save.txt");
}

function frame() {
    const dt = Loop.getFrameDeltaTime();
    time += dt;
    if (load !== 0 && FsTask.getStatus(load) !== FsTaskStatus.PENDING) {
        if (FsTask.getStatus(load) === FsTaskStatus.DONE)
            best = parseInt(new TextDecoder().decode(FsTask.getData(load)), 10) || 0;
        FsTask.destroy(load);
        load = 0;
    }
    if (Keyboard.isPressed(KeyboardKey.F)) Window.requestFullscreen(!Window.isFullscreen());
    if (Keyboard.isPressed(KeyboardKey.R)) Window.setSize(1280, 720);

    // the keyboard, a pad's stick, and the mouse or a finger move the hero
    let mx = 0, mz = 0;
    if (Keyboard.isDown(KeyboardKey.RIGHT)) mx += 1;
    if (Keyboard.isDown(KeyboardKey.LEFT)) mx -= 1;
    if (Gamepad.isConnected(0)) {
        mx += Gamepad.getAxis(0, GamepadAxis.LEFT_X);
        mz += Gamepad.getAxis(0, GamepadAxis.LEFT_Y);
    }
    if (Touch.getCount() > 0) Touch.getPosition(Touch.getId(0), pointer);
    else Mouse.getPosition(pointer);
    if (Mouse.isDown(MouseButton.LEFT) || Touch.getCount() > 0) {
        Camera3d.screenToOrigin(camera, pointer.x, pointer.y, from);
        Camera3d.screenToDirection(camera, pointer.x, pointer.y, way);
        if (Collide3d.rayBox(from.x, from.y, from.z, way.x, way.y, way.z, -10, -0.1, -10, 10, 0, 10, hit)) {
            const dx = hit[0] - px, dz = hit[2] - pz, length = Math.sqrt(dx * dx + dz * dz);
            if (length > 0.01) {
                mx = dx / length;
                mz = dz / length;
            }
        }
    }
    if (Keyboard.isPressed(KeyboardKey.SPACE) || Gamepad.isPressed(0, GamepadButton.SOUTH)) Sound.play(jump, 1, 1, 0);
    px += mx * 4 * dt;
    pz += mz * 4 * dt;
    Actor.setPosition(hero, px, 0, pz);
    if (Collide3d.sphereSphere(px, 0.5, pz, 0.5, coinX, 0.5, coinZ, 0.5, hit)) {
        score++;
        coinX = Rng.nextInt(Rng.getGlobal(), -5, 5);
        coinZ = Rng.nextInt(Rng.getGlobal(), -5, 5);
        Sound.play(coin, 1, 1, 0);
        if (score > best) {
            best = score;
            FsTask.destroy(Fs.write("user:save.txt", new TextEncoder().encode(String(best))));
        }
    }

    // the hero's idle and run, crossfaded as it starts and stops
    if (idle < 0 && Model.getAnimationCount(hero) > 0) {
        idle = Model.findAnimation(hero, "idle-loop");
        run = Model.findAnimation(hero, "run-loop");
        Model.playAnimation(hero, idle, 0);
    }
    const moving = mx * mx + mz * mz > 0.01;
    if (idle >= 0 && moving !== running) {
        running = moving;
        Model.playAnimation(hero, running ? run : idle, 0.2);
    }
    if (!clipAdded && Sheet.getFrameCount(gem) > 0) {
        clipAdded = Sprite.playClip(spark, "spin", true)
            || Sheet.addClip(gem, "spin", Array.from({ length: Sheet.getFrameCount(gem) }, (_, i) => i), 0.8,
                SheetDirection.FORWARD) && Sprite.playClip(spark, "spin", true);
    }

    // the world into the target; the target to the screen, through the effect
    Material.setFloat(effect, "flicker", 0.05 + 0.05 * Math.sin(time * 6)); // driven by time, as helix's wave shader is
    if (Render.beginTarget(target)) {
        Layer3d.draw(world);
        Draw.begin3d(camera);
        Draw.grid(20, 1, Color.get(ColorStock.GRAY));
        Draw.sphere(coinX, 0.5, coinZ, 0.5, Color.get(ColorStock.GOLD));
        Draw.end3d();
        Render.endTarget();
    }
    Draw.texture(target, 0, 0, 800, 450, Color.get(ColorStock.WHITE));

    // 2D over it: the sprite at the pointer, outlined where it meets the tile
    Actor.setPosition(spark, pointer.x - 400, pointer.y - 225, 0);
    if (Collide2d.rectRect(pointer.x - 416, pointer.y - 241, 32, 32, -400, 193, 32, 32, hit))
        Draw.rectangleLines(pointer.x - 16, pointer.y - 16, 32, 32, 2, Color.get(ColorStock.RED));
    Text.setString(scoreText, `Score ${score}`);
    Layer2d.draw(overlay);
    Draw.text(0, `Best ${best}`, 20, 60, 20, Color.get(ColorStock.LIGHTGRAY));
}

Window.setTitle("libwgf game rung");
Window.setSize(800, 450);
Presentation.set(PresentationMode.FIT, 800, 450); // helix's window: in a page, fitted with bars
Debug.setFpsStyle(0, 700, 20, 16, Color.get(ColorStock.LIME));
Debug.setFpsVisible(true);
App.enableGltf();
App.run(init, null, frame, null);
