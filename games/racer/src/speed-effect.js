// The speed effect: a screen effect of the game's own (shaders/speed.glsl, packed into
// assets/shaders/speed.wgfshader by tools/pack_shaders.py) over the finished frame. Toward
// its edges the world blurs toward the middle and darkens, and everything warms a little,
// from none below FROM to all of it at FULL, set from the car's speed every frame.
//
// An effect redraws everything drawn, the HUD too, so the HUD's panels and the mirror are
// passed to it as rectangles it leaves as they are (`keep0`..`keep2`, in the frame's 0..1).
//
// Probe: racer.effect, its strength (0..1).
import { Material, Probe, Render, Resource, Shader } from "./wgf-typed.js";

const FROM = 8.0; // m/s (29 km/h): none below
const FULL = 32.0; // m/s (115 km/h): all of it, about the lap's top speed
const RADIUS = 0.45; // where it starts, a fraction of the half-diagonal
const BLUR = 0.12; // how far toward the middle an edge pixel reaches, of its distance
const DARK = 0.45; // the corners' darkening at full strength

let material = 0;

function set(s) {
    SpeedEffect.strength = s;
    if (material !== 0) Material.setFloat(material, "strength", s);
    Probe.setValue("racer.effect", s);
}

export const SpeedEffect = {
    strength: 0,

    create() {
        const shader = Shader.create("shaders/speed.wgfshader");
        material = Material.createCustom(shader);
        Resource.release(shader); // the material retains its own
        Material.setFloat(material, "radius", RADIUS);
        Material.setFloat(material, "blur", BLUR);
        Material.setFloat(material, "dark", DARK);
        Material.setVec4(material, "warm", 1.0, 0.93, 0.82, 1.0);
        Render.addEffect(material); // skipped until its shader is READY
        set(0);
    },

    /** Its strength from the car's speed (m/s), shown or not (0 off: the menus, the grid). */
    update(speed, on) {
        set(on ? Math.max(0, Math.min(1, (Math.abs(speed) - FROM) / (FULL - FROM))) : 0);
    },

    /** The rectangles left as they are, in the design's pixels, inside the visible area `v`. */
    keep(v, i, r) {
        if (material !== 0) Material.setVec4(material, `keep${i}`, (r.x - v.x) / v.z, (r.y - v.y) / v.w, r.z / v.z, r.w / v.w);
    },

    clearKeep(i) {
        if (material !== 0) Material.setVec4(material, `keep${i}`, 0, 0, 0, 0);
    },
};
