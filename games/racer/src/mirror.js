// The rear-view mirror: the layer seen from the car looking back, drawn into a render target
// on each frame it shows (the countdown and the race), and shown at the top of the screen,
// wide and short in a dark frame, left-right mirrored as a mirror is. The mirroring is the
// sprite's: a sprite on a 2D layer of its own, scaled -1 in x (Draw.texture can't flip, a
// camera's scale is ignored, and an effect redraws the screen, not a target).
//
// Its camera rides on the car, behind the cabin, and sees only the near track (FAR m), so
// the second view draws less than the first.
//
// Probes: racer.mirror (1 on a frame it is drawn, 0 else); once, half a second into the
// countdown, its pixels are read back (Texture.read): racer.mirror_read (2 DONE, 3 FAILED,
// as headless builds don't have a GPU to read), racer.mirror_seen (the share of its pixels
// unlike its clear color; -1 where it couldn't be read).
import { Actor, AlphaMode, Camera3d, Color, Draw, Probe, Render, Sprite, Layer2d, Layer3d, Texture, TextureRead,
    TextureReadStatus } from "./wgf-typed.js";
import { Main, State } from "./main.js";

const WIDTH = 480; // the target's pixels, 4:1
const HEIGHT = 120;
const SHOWN_WIDTH = 400; // on the screen, in the design's pixels
const SHOWN_HEIGHT = 100;
const BORDER = 5;
const TOP = 14;
const FAR = 120; // m: what the mirror sees behind
const FOV = 0.36; // vertical, radians: about 69 degrees across at 4:1
// what it is cleared to: the sky's color, under the sky (Main's clear color)
const CLEAR_R = 150;
const CLEAR_G = 196;
const CLEAR_B = 236;

let target = 0;
let camera = 0;
let hud = 0;
let sprite = 0;
let read = 0;
let asked = false;
let drawn = 0;

export const Mirror = {
    shown: false,
    /** Where it is on the screen this frame (the design's pixels): the effect leaves it be. */
    rect: { x: 0, y: 0, z: 0, w: 0 },

    /** The target, its camera on the car, and the sprite that shows it. */
    create(car) {
        target = Texture.createTarget(WIDTH, HEIGHT);
        Render.setTargetClearColor(target, Color.make(CLEAR_R, CLEAR_G, CLEAR_B, 255));
        camera = Camera3d.create();
        Camera3d.setFov(camera, FOV);
        Camera3d.setClip(camera, 0.3, FAR);
        Actor.setParent(camera, car);
        Actor.setPosition(camera, 0, 1.05, -2.4); // behind the cabin; unturned it looks down -z, back
        hud = Layer2d.create();
        sprite = Sprite.create(target);
        Sprite.setSize(sprite, SHOWN_WIDTH, SHOWN_HEIGHT);
        Sprite.setAlphaMode(sprite, AlphaMode.OPAQUE, 0.5);
        Actor.setScale(sprite, -1, 1, 1); // a mirror's left is its right
        Actor.setParent(sprite, hud);
        Probe.setValue("racer.mirror", 0);
    },

    /** Into the target, when it shows this frame: before the screen, whatever the order. */
    draw(layer, show) {
        Mirror.shown = show && target !== 0;
        Probe.setValue("racer.mirror", Mirror.shown ? 1 : 0);
        if (!Mirror.shown) return;
        if (Render.beginTarget(target)) {
            Layer3d.drawWith(layer, camera);
            Render.endTarget();
        }
        check();
    },

    /** On the screen, at the top of the visible area `v`, over the HUD's other parts. */
    show(v) {
        if (!Mirror.shown) return;
        const rect = Mirror.rect;
        const x = v.x + v.z / 2, y = v.y + TOP + BORDER + SHOWN_HEIGHT / 2;
        rect.x = x - SHOWN_WIDTH / 2 - BORDER;
        rect.y = y - SHOWN_HEIGHT / 2 - BORDER;
        rect.z = SHOWN_WIDTH + 2 * BORDER;
        rect.w = SHOWN_HEIGHT + 2 * BORDER;
        Draw.rectangle(rect.x, rect.y, rect.z, rect.w, Color.make(20, 20, 24, 255));
        Actor.setPosition(sprite, x, y, 0);
        Layer2d.draw(hud);
    },
};

/** Its pixels, read once in the countdown: drawn, and not its clear color alone. */
function check() {
    // in the countdown, half a second in: the read stalls the next frame's update, which
    // the grid can afford and the race (the stream check's budget, 33 ms) can't
    if (!asked && Main.state === State.COUNTDOWN && ++drawn >= 30) {
        read = Texture.read(target);
        asked = true;
    }
    if (read === 0) return;
    const status = TextureRead.getStatus(read);
    if (status === TextureReadStatus.PENDING) return;
    Probe.setValue("racer.mirror_read", status);
    let seen = -1;
    if (status === TextureReadStatus.DONE) {
        // its size requested by name: the web export's host retains only the calls a game makes
        const n = Math.trunc(TextureRead.getDataSize(read) / 4);
        const data = TextureRead.getData(read);
        let unlike = 0;
        for (let i = 0; i < n; i++) {
            const r = data[i * 4], g = data[i * 4 + 1], b = data[i * 4 + 2];
            if (Math.abs(r - CLEAR_R) + Math.abs(g - CLEAR_G) + Math.abs(b - CLEAR_B) > 24) unlike++;
        }
        seen = n > 0 ? unlike / n : 0;
    }
    Probe.setValue("racer.mirror_seen", seen);
    TextureRead.destroy(read);
    read = 0;
}
