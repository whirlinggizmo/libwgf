// The effects: death bursts of sparks, the target ring and the spawn warnings (the game's
// own shaders on quads laid over the ground), the hit flash's materials, and the meshes and
// materials of shots and gems.
import { Actor, AlphaMode, Color, Emitter3d, Material, MaterialShading, Mesh, Model, Resource } from "./wgf-typed.js";
import { Assets } from "./assets.js";

const BURSTS = 50; // emitters taken in turn, 40 sparks each: 2,000 alive at most

const bursts = [];
let nextBurst = 0;
let ringMaterial = 0;
const flashMaterials = new Map();
let quad = 0;

export const Fx = {
    SPARKS: 40,
    SPARK_LIFE: 0.6,

    ring: 0,
    shotMesh: 0,
    shotMaterial: 0,
    gemMesh: 0,
    gemMaterial: 0,

    create(parent) {
        for (let i = 0; i < BURSTS; i++) {
            const e = Emitter3d.create();
            Emitter3d.setMax(e, Fx.SPARKS);
            Emitter3d.setLife(e, Fx.SPARK_LIFE, Fx.SPARK_LIFE);
            Emitter3d.setAlphaMode(e, AlphaMode.ADD, 0); // added to what is behind: they glow where they cross
            Emitter3d.setSpawnSphere(e, 0.25);
            Emitter3d.setVelocity(e, 0, 4.5, 0, 1.3, 0.6); // out and up, every way within 75 degrees of up
            Emitter3d.setGravity(e, 0, -12, 0); // and falling
            Emitter3d.setDrag(e, 0.6);
            Emitter3d.setSize(e, 0.16, 0.06, 0.3);
            Emitter3d.setStretch(e, 0.03);
            Actor.setParent(e, parent);
            bursts.push(e);
        }

        quad = Mesh.createPlane(1, 1, 0);
        ringMaterial = Material.createCustom(Assets.ringShader);
        Material.setAlphaMode(ringMaterial, AlphaMode.BLEND, 0);
        Material.setColor(ringMaterial, "color", Color.make(120, 230, 255, 200));
        Material.setFloat(ringMaterial, "width", 0.08);
        Fx.ring = Model.create(quad);
        Model.setMaterial(Fx.ring, -1, ringMaterial);
        Model.setShadowCasting(Fx.ring, false);
        Actor.setParent(Fx.ring, parent);

        Fx.shotMesh = Mesh.createSphere(0.12, 8, 12);
        Fx.shotMaterial = Material.create(MaterialShading.UNLIT);
        Material.setVec4(Fx.shotMaterial, "base_color", 4.0, 3.2, 1.0, 1.0); // past white: it glows

        Fx.gemMesh = Mesh.createSphere(0.16, 2, 4); // two rings of four: an octahedron, a crystal
        Fx.gemMaterial = Material.create(MaterialShading.PBR);
        Material.setVec4(Fx.gemMaterial, "base_color", 0.1, 0.9, 0.3, 1.0);
        Material.setVec3(Fx.gemMaterial, "emissive", 0.05, 0.9, 0.25);
        Material.setFloat(Fx.gemMaterial, "metallic", 0.1);
        Material.setFloat(Fx.gemMaterial, "roughness", 0.2);
    },

    /** A death burst of 40 sparks of `color` at (x, y, z), fading out over 0.6 s. */
    burst(x, y, z, color) {
        const e = bursts[nextBurst];
        nextBurst = (nextBurst + 1) % BURSTS;
        Emitter3d.skipTrail(e); // put there, not moved there
        Actor.setPosition(e, x, y, z);
        Emitter3d.setColor(e, color, Color.withAlpha(color, 0));
        Emitter3d.burst(e, Fx.SPARKS);
    },

    clearBursts() {
        for (const e of bursts) Emitter3d.clear(e);
    },

    /** The ring around the warden, `radius` her sword's reach. */
    placeRing(x, z, radius, visible) {
        const size = 2 * radius + 0.6;
        Actor.setTransform(Fx.ring, x, 0.025, z, 0, 0, 0, size, 1, size);
        Actor.setVisible(Fx.ring, visible);
        Material.setVec2(ringMaterial, "center", x, z);
        Material.setFloat(ringMaterial, "radius", radius);
    },

    /** A spawn warning: a quad with a material of its own, whose fill the game sets each tick. */
    makeWarning(parent, x, z, radius) {
        const material = Material.createCustom(Assets.warningShader);
        Material.setAlphaMode(material, AlphaMode.BLEND, 0);
        Material.setColor(material, "color", Color.make(255, 40, 30, 230));
        Material.setVec2(material, "center", x, z);
        Material.setFloat(material, "radius", radius);
        Material.setFloat(material, "fill", 0);
        const m = Model.create(quad);
        Model.setMaterial(m, -1, material);
        Resource.release(material); // the model retains it
        Model.setShadowCasting(m, false);
        Actor.setTransform(m, x, 0.03, z, 0, 0, 0, 2 * radius + 0.3, 1, 2 * radius + 0.3);
        Actor.setParent(m, parent);
        return m;
    },

    setWarningFill(warning, fill) {
        Material.setFloat(Model.getMaterial(warning, 0), "fill", fill);
    },

    /** The flash material for slot `slot` of a part's mesh: the game's shader, its base the slot's own color. */
    flashMaterial(mesh, slot) {
        const key = `${mesh}:${slot}`;
        let material = flashMaterials.get(key);
        if (material === undefined) {
            material = Material.createCustom(Assets.flashShader);
            const own = Mesh.getMaterial(mesh, slot);
            const base = own === 0 ? { x: 1, y: 1, z: 1, w: 1 } : Material.getVec4(own, "base_color");
            Material.setVec4(material, "base", base.x, base.y, base.z, base.w);
            Material.setFloat(material, "flash", 0.85);
            flashMaterials.set(key, material);
        }
        return material;
    },
};
