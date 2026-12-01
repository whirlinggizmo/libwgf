// The bunnymark in JS, on the JS binding's typed layer, as a libwgf game runs in a page:
// main.c's application (its header states what it draws and how it is timed), each call crossing from
// JS into libwgf's wasm. Its Bunny is helix-raylib's (../helix's
// tools/speed/contenders/helix-raylib/bunnymark/Main.hx).
//
// Each bunny is a sprite actor, moved with a setPosition each. Options from the page's query:
// count=N, or incrementCount=N with startCount=M. It prints main.c's JSON line, with
// "lang":"js", then logs "bunnymark-js: done" (measure_frames.py's bench:bunnymark-js).
import createWgfHost from "./wgf-host.js";
import { Actor, App, Asset, Log, LogLevel, Render, Resource, ResourceStatus, Sprite, Stage2d, Texture, Window,
    WindowFlag, attach } from "./wgf-typed.js";

const host = await createWgfHost({
    canvas: document.getElementById("canvas"),
    printErr: (text) => (/^\[(ERROR|FATAL)/.test(text) ? console.error : console.log)(text),
});
attach(host);

const SCREEN_W = 800, SCREEN_H = 450, BUNNY = 32, WARMUP = 120, TIMED = 600, MAX_SPRITES = 65536;

let seed = 0x92D68CA2; // 2463534242
let stage = 0, texture = 0;
const bunnies = [], sprites = [];
let limit = false, asked = 1000, increment = 0, frameIndex = -1, last = 0, windowStart = 0, maxCount = 0;
const deltas = [];
let done = false;

// xorshift32, main.c's and helix's, so every bunny starts the same
function rnd(min, max) {
    let x = seed;
    x ^= x << 13;
    x ^= x >>> 17;
    x ^= x << 5;
    seed = x;
    return min + ((x >>> 8) % (max - min + 1));
}

function spawn(n) {
    for (let k = 0; k < n; k++) {
        if (sprites.length === MAX_SPRITES) {
            limit = true;
            return;
        }
        const sprite = Sprite.create(texture);
        if (sprite === 0) {
            limit = true;
            return;
        }
        const x = rnd(0, SCREEN_W - BUNNY);
        const y = rnd(40, SCREEN_H - BUNNY);
        const vx = rnd(-250, 250) / 60.0;
        const vy = rnd(-250, 250) / 60.0;
        const red = rnd(50, 240), green = rnd(80, 240), blue = rnd(100, 240);
        bunnies.push({ x, y, vx, vy });
        Sprite.setSize(sprite, BUNNY, BUNNY);
        Sprite.setPivot(sprite, 0, 0); // raylib's DrawTexture places the top-left
        Sprite.setTint(sprite, ((red << 24) | (green << 16) | (blue << 8) | 0xFF) >>> 0);
        Actor.setParent(sprite, stage);
        sprites.push(sprite);
    }
}

function finish() {
    done = true;
    Log.message(LogLevel.INFO, "bunnymark-js: done");
    if (App.canQuit()) App.quit();
}

function init() {
    Asset.setHost("assets");
    Render.setClearColor(0xF5F5F5FF);
    stage = Stage2d.create();
    texture = Texture.create("textures/wabbit_alpha.png");
}

function frame() {
    if (done || Resource.getStatus(texture) === ResourceStatus.PENDING) return;
    const time = performance.now();
    if (frameIndex < 0) spawn(asked);
    else deltas.push(time - last);
    last = time;
    frameIndex++;

    for (let i = 0; i < bunnies.length; i++) {
        const b = bunnies[i];
        b.x += b.vx;
        b.y += b.vy;
        if (b.x + BUNNY / 2 > SCREEN_W || b.x + BUNNY / 2 < 0) b.vx *= -1;
        if (b.y + BUNNY / 2 > SCREEN_H || b.y + BUNNY / 2 - 40 < 0) b.vy *= -1;
        Actor.setPosition(sprites[i], Math.trunc(b.x), Math.trunc(b.y), 0);
    }
    Stage2d.draw(stage);

    if (increment === 0) {
        if (deltas.length === WARMUP + TIMED) {
            const timed = deltas.slice(WARMUP);
            const sorted = timed.slice().sort((a, b) => a - b);
            const mean = timed.reduce((sum, d) => sum + d, 0) / TIMED;
            console.log(`{"contender":"libwgf","lang":"js","draw":"actors","target":"page","mode":"count",`
                + `"count":${sprites.length},"asked":${asked},"limit":${limit},"mean_ms":${mean},`
                + `"median_ms":${sorted[TIMED >> 1]},"p95_ms":${sorted[Math.trunc(TIMED * 95 / 100)]},"fps":${1000 / mean}}`);
            finish();
        }
    } else if (deltas.length >= WARMUP && (deltas.length - WARMUP) % 60 === 0) {
        if (deltas.length > WARMUP) {
            const fps = 60 * 1000 / (time - windowStart);
            if (fps >= 59 && !limit) {
                maxCount = sprites.length;
                spawn(increment);
            } else {
                console.log(`{"contender":"libwgf","lang":"js","draw":"actors","target":"page","mode":"ramp",`
                    + `"max_count":${maxCount},"limit":${limit},"last_fps":${fps}}`);
                finish();
            }
        }
        windowStart = time;
    }
}

asked = App.getOptionInt("count", 1000);
increment = App.getOptionInt("incrementCount", 0);
const start = App.getOptionInt("startCount", 0);
if (increment !== 0) asked = start > 0 ? start : increment;
Window.setTitle("libwgf bunnymark (JS)");
Window.setSize(SCREEN_W, SCREEN_H);
Window.setFlags(WindowFlag.VSYNC_OFF | WindowFlag.LOW_DPI);
App.run(init, null, frame, null);
