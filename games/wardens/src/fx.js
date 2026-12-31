// The effects: death bursts of sparks, the target ring and the spawn warnings (the game's
// own shaders on quads laid over the ground), the hit flash's materials, and the meshes and
// materials of shots and gems.
import { Actor, AlphaMode, Color, Emitter3d, Material, MaterialShading, Mesh, Model, Resource } from "./wgf-typed.js";
import { Assets } from "./assets.js";

const BURSTS = 50; // emitters taken in turn, 40 sparks each: 2,000 alive at most

const bursts = [];
let nextBurst = 0;
let ringMaterial = null;
const flashMaterials = new Map();
let quad = null;

export const Fx = {
    SPARKS: 40,
    SPARK_LIFE: 0.6,

    ring: null,
    shotMesh: null,
    shotMaterial: null,
    gemMesh: null,
    gemMaterial: null,

    create(parent) {
        for (let i = 0; i < BURSTS; i++) {
            const e = Emitter3d.create();
            e.setMax(Fx.SPARKS);
            e.setLife(Fx.SPARK_LIFE, Fx.SPARK_LIFE);
            e.setAlphaMode(AlphaMode.ADD, 0); // added to what is behind: they glow where they cross
            e.setSpawnEllipsoid(0.25, 0.25, 0.25);
            e.setVelocity(0, 4.5, 0, 1.3, 0.6); // out and up, every way within 75 degrees of up
            e.setGravity(0, -12, 0); // and falling
            e.setDrag(0.6);
            e.setSize(0.16, 0.06, 0.3);
            e.setStretch(0.03);
            e.setParent(parent);
            bursts.push(e);
        }

        quad = Mesh.createPlane(1, 1, 0);
        ringMaterial = Material.createCustom(Assets.ringShader);
        ringMaterial.setAlphaMode(AlphaMode.BLEND, 0);
        ringMaterial.setColor("color", Color.make(120, 230, 255, 200));
        ringMaterial.setFloat("width", 0.08);
        Fx.ring = Model.create(quad);
        Fx.ring.setMaterial(-1, ringMaterial);
        Fx.ring.setShadowCasting(false);
        Fx.ring.setParent(parent);

        Fx.shotMesh = Mesh.createSphere(0.12, 8, 12);
        Fx.shotMaterial = Material.create(MaterialShading.UNLIT);
        Fx.shotMaterial.setVec4("base_color", 4.0, 3.2, 1.0, 1.0); // past white: it glows

        Fx.gemMesh = Mesh.createSphere(0.16, 2, 4); // two rings of four: an octahedron, a crystal
        Fx.gemMaterial = Material.create(MaterialShading.PBR);
        Fx.gemMaterial.setVec4("base_color", 0.1, 0.9, 0.3, 1.0);
        Fx.gemMaterial.setVec3("emissive", 0.05, 0.9, 0.25);
        Fx.gemMaterial.setFloat("metallic", 0.1);
        Fx.gemMaterial.setFloat("roughness", 0.2);
    },

    /** A death burst of 40 sparks of `color` at (x, y, z), fading out over 0.6 s. */
    burst(x, y, z, color) {
        const e = bursts[nextBurst];
        nextBurst = (nextBurst + 1) % BURSTS;
        e.skipTrail(); // put there, not moved there
        e.setPosition(x, y, z);
        e.setColor(color, Color.withAlpha(color, 0));
        e.burst(Fx.SPARKS);
    },

    clearBursts() {
        for (const e of bursts) e.clear();
    },

    /** The ring around the warden, `radius` her sword's reach. */
    placeRing(x, z, radius, visible) {
        const size = 2 * radius + 0.6;
        Fx.ring.setTransform(x, 0.025, z, 0, 0, 0, size, 1, size);
        Fx.ring.setVisible(visible);
        ringMaterial.setVec2("center", x, z);
        ringMaterial.setFloat("radius", radius);
    },

    /** A spawn warning: a quad with a material of its own, whose fill the game sets each tick. */
    makeWarning(parent, x, z, radius) {
        const material = Material.createCustom(Assets.warningShader);
        material.setAlphaMode(AlphaMode.BLEND, 0);
        material.setColor("color", Color.make(255, 40, 30, 230));
        material.setVec2("center", x, z);
        material.setFloat("radius", radius);
        material.setFloat("fill", 0);
        const m = Model.create(quad);
        m.setMaterial(-1, material);
        Resource.release(material); // the model retains it
        m.setShadowCasting(false);
        m.setTransform(x, 0.03, z, 0, 0, 0, 2 * radius + 0.3, 1, 2 * radius + 0.3);
        m.setParent(parent);
        return m;
    },

    setWarningFill(warning, fill) {
        warning.getMaterial(0).setFloat("fill", fill);
    },

    /** The flash material for slot `slot` of a part's mesh: the game's shader, its base the slot's own color. */
    flashMaterial(mesh, slot) {
        const key = `${mesh.handle}:${slot}`;
        let material = flashMaterials.get(key);
        if (material === undefined) {
            material = Material.createCustom(Assets.flashShader);
            const own = mesh.getMaterial(slot);
            const base = own === null ? { x: 1, y: 1, z: 1, w: 1 } : own.getVec4("base_color");
            material.setVec4("base", base.x, base.y, base.z, base.w);
            material.setFloat("flash", 0.85);
            flashMaterials.set(key, material);
        }
        return material;
    },
};
