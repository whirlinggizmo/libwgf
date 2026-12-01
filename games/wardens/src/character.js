// A modular character: four part models (head, body, legs, feet), each a glTF file on the
// one shared skeleton, assigned Animations.glb's clips (Model.setAnimations) and played alike,
// so they move as one. The warden is one, and so is each enemy.
//
// A part's tree (its joints and its skinned mesh) is created once its file is there. The
// models with meshes in it are collected then (`nodes`), for the tint and the hit flash,
// which are each model's own. A part swapped for another outfit's is created off the stage,
// and put on once its tree is there, playing as the others do (Model.syncAnimation), so the
// animation doesn't jump.
import { Actor, ActorDestroy, ActorKind, Color, ColorStock, Mesh, Model } from "./wgf-typed.js";
import { Assets } from "./assets.js";
import { Fx } from "./fx.js";

function makePart(outfit, slot) {
    const part = Model.create(Assets.parts[outfit][slot]);
    Model.setAnimations(part, Assets.clips); // the clips file's channels move this file's nodes of the same names
    return part;
}

/** The models with meshes at and under `actor`: a file's skinned parts, and anything held at a bone. */
function collect(actor, into) {
    for (let i = 0; i < Actor.getChildCount(actor); i++) {
        const child = Actor.getChild(actor, i);
        if (Actor.getKind(child) === ActorKind.MODEL && Model.getMesh(child) !== 0) into.push(child);
        collect(child, into);
    }
}

export class Character {
    static HEAD = 0;
    static BODY = 1;
    static LEGS = 2;
    static FEET = 3;

    parts = [];
    /** Called as a new body goes on, before the old one goes: what is held at its bones moves over. */
    onBodySwap = null;

    nodes = [[], [], [], []];
    dressed = [false, false, false, false];
    pending = [0, 0, 0, 0];
    flashing = false;

    constructor(parent, outfits, tint) {
        this.root = Actor.create();
        Actor.setParent(this.root, parent);
        this.outfits = outfits.slice();
        this.tint = tint;
        for (let s = 0; s < 4; s++) {
            const part = makePart(outfits[s], s);
            Actor.setParent(part, this.root);
            this.parts.push(part);
        }
    }

    /** Every part's tree created, and its clips there. */
    isReady() {
        for (let s = 0; s < 4; s++)
            if (!this.dressed[s]) return false;
        return Model.getAnimationCount(this.parts[Character.BODY]) > 0;
    }

    /** Once a frame or a tick: parts whose trees have just been created are tinted; parts put on are swapped in. */
    update() {
        for (let s = 0; s < 4; s++) {
            if (!this.dressed[s] && Actor.getChildCount(this.parts[s]) > 0) {
                collect(this.parts[s], this.nodes[s]);
                for (const m of this.nodes[s]) Model.setTint(m, this.tint);
                this.dressed[s] = true;
            }
            const next = this.pending[s];
            if (next !== 0 && Actor.getChildCount(next) > 0 && Model.getAnimationCount(next) > 0) this.putOn(s, next);
        }
    }

    /** `outfit`'s part in `slot`, put on as soon as its tree is created. */
    swap(slot, outfit) {
        if (this.pending[slot] !== 0) Actor.destroy(this.pending[slot], ActorDestroy.DESTROY_CHILDREN);
        this.pending[slot] = makePart(outfit, slot);
        this.outfits[slot] = outfit;
    }

    putOn(slot, now) {
        this.pending[slot] = 0;
        const old = this.parts[slot];
        const from = this.parts[slot === Character.BODY ? Character.LEGS : Character.BODY]; // a part that stays, playing on
        Model.syncAnimation(now, from); // its clip, time, speed, loop, state and layer: no jump
        Actor.setParent(now, this.root);
        this.parts[slot] = now;
        this.nodes[slot] = [];
        collect(now, this.nodes[slot]);
        for (const m of this.nodes[slot]) Model.setTint(m, this.tint);
        this.dressed[slot] = true;
        if (slot === Character.BODY && this.onBodySwap !== null) this.onBodySwap(old, now);
        Actor.destroy(old, ActorDestroy.DESTROY_CHILDREN);
    }

    play(clip, fade, loop) {
        for (const p of this.parts) {
            Model.setAnimationLoop(p, loop);
            Model.playAnimation(p, clip, fade);
        }
    }

    playLayer(index, clip, bone, fade, loop) {
        for (const p of this.parts) Model.playLayerAnimation(p, index, clip, bone, fade, loop);
    }

    stopLayer(index, fade) {
        for (const p of this.parts) Model.stopLayerAnimation(p, index, fade);
    }

    animation() {
        return Model.getAnimation(this.parts[Character.BODY]);
    }

    animationState() {
        return Model.getAnimationState(this.parts[Character.BODY]);
    }

    setTint(color) {
        this.tint = color;
        if (this.flashing) return;
        for (let s = 0; s < 4; s++)
            for (const m of this.nodes[s]) Model.setTint(m, color);
    }

    /** The hit flash: every slot of every part drawn by the game's flash shader (Fx.flashMaterial), white-tinted; or back to its own. */
    setFlash(on) {
        if (on === this.flashing) return;
        this.flashing = on;
        for (let s = 0; s < 4; s++)
            for (const m of this.nodes[s]) {
                if (on) {
                    const mesh = Model.getMesh(m);
                    for (let slot = 0; slot < Mesh.getMaterialCount(mesh); slot++)
                        Model.setMaterial(m, slot, Fx.flashMaterial(mesh, slot));
                    Model.setTint(m, Color.get(ColorStock.WHITE));
                } else {
                    Model.setMaterial(m, -1, 0);
                    Model.setTint(m, this.tint);
                }
            }
    }

    destroy() {
        for (let s = 0; s < 4; s++)
            if (this.pending[s] !== 0) Actor.destroy(this.pending[s], ActorDestroy.DESTROY_CHILDREN);
        Actor.destroy(this.root, ActorDestroy.DESTROY_CHILDREN);
    }
}
