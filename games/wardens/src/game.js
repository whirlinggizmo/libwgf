// The play: the warden, her weapons and gear, the enemies, their spawning and pushing apart,
// shots, gems, experience and levels. Run at the fixed tick (Main.tick), so a seed plays the
// same enemies at any frame rate. Every actor of the play is under `world`, which Main
// pauses under a menu: the animations, the sparks and the rest hold still with it.
import { Actor, ActorDestroy, Color, ColorStock, Model, PlayState, Random, Trig } from "./wgf-typed.js";
import { Assets } from "./assets.js";
import { Card } from "./card.js";
import { Character } from "./character.js";
import { Fx } from "./fx.js";
import { Main } from "./main.js";

const HALF = 20.0; // the arena is 40 by 40, centered on the origin
const BODY_RADIUS = 0.4;
const SPEED = 5.0;
const ENEMY_SPEED = 2.5;
const CONTACT = 0.75; // centers this close: touching
const CONTACT_DPS = 8.0;
const FADE = 0.2; // every change of animation blends over this
const SWORD_TIME = 0.8;
const SWORD_ARC_COS = 0.5; // cos 60: a 120 degree arc
const GUN_TIME = 0.5;
const GUN_RANGE = 12.0;
const GUN_ARC_COS = 0.70710678; // cos 45: a 90 degree arc
const SHOT_SPEED = 20.0;
const SHOT_DAMAGE = 6;
const GEM_SPEED = 11.0;
const WARNING_TIME = 1.0;
const MOST_ALIVE = 200;
const MOST_MADE = 240; // alive, coming, and dying: what the actor pool is sized for
const SWORD = 0;
const GUN = 1;
const UPPER_BODY = "Abdomen"; // the mask's bone: the waist up; Hips and the legs run on

let SPARK_RED = 0;
let deathTime = 1.0;

export class Enemy {
    static ALIVE = 0;
    static DYING = 1;

    y = 0;
    heading = 0;
    flash = 0;
    state = Enemy.ALIVE;
    timer = 0;

    constructor(character, x, z, hp) {
        this.character = character;
        this.x = x;
        this.z = z;
        this.hp = hp;
    }

    place() {
        Actor.setTransform(this.character.root, this.x, this.y, this.z, 0, this.heading, 0, 1, 1, 1);
    }
}

class Shot {
    life = 0.75;

    constructor(model, x, z, dx, dz) {
        this.model = model;
        this.x = x;
        this.z = z;
        this.dx = dx;
        this.dz = dz;
    }

    place() {
        Actor.setPosition(this.model, this.x, 1.1, this.z);
    }
}

class Gem {
    spin = 0;
    flying = false;

    constructor(model, x, z) {
        this.model = model;
        this.x = x;
        this.z = z;
    }
}

class Warning {
    t = 0;

    constructor(model, x, z) {
        this.model = model;
        this.x = x;
        this.z = z;
    }
}

export class Game {
    static HALF = HALF;
    static SWORD = SWORD;
    static GUN = GUN;
    static UPPER_BODY = UPPER_BODY;
    static ENEMY_RED = 0;

    // the clips, found by name once the warden's parts have them
    static idle = -1;
    static run = -1;
    static slash = -1;
    static shoot = -1;
    static hitClip = -1;
    static death = -1;

    swordNode = 0;
    gunNode = 0;
    armed = false;

    // the warden
    x = 0;
    z = 0;
    heading = 0; // radians about y; 0 faces +z
    moving = false;
    hp = 100;
    maxHp = 100;
    armor = 0; // the share of damage kept off
    speed = SPEED;
    pull = 3.0; // gems fly to her from this far
    swordDamage = 10;
    swordReach = 2.0;
    quickness = 1.0; // every weapon's time between attacks, times this
    hasGun = false;
    gunShots = 1;
    holding = SWORD;
    swordTimer = 0;
    gunTimer = 0;
    hurtTimer = 0;
    baseClip = -1;
    dead = false;
    deadFor = 0;

    // the run
    time = 0;
    kills = 0;
    level = 1;
    xp = 0;
    levelUps = 0; // owed: a card choice each
    maxAlive = 5;
    spawner = 0;
    cards = 0;

    enemies = [];
    shots = [];
    gems = [];
    warnings = [];
    alive = 0;

    constructor(stage, fixedAlive, seed) {
        Game.ENEMY_RED = Color.make(255, 70, 60, 255);
        SPARK_RED = Color.make(255, 50, 30, 255);
        this.fixedAlive = fixedAlive; // --enemies=N: N from the start, held there
        this.seed = seed;
        this.world = Actor.create();
        Actor.setParent(this.world, stage);
        const adventurer = Assets.ADVENTURER;
        this.warden = new Character(this.world, [adventurer, adventurer, adventurer, adventurer], Color.get(ColorStock.WHITE));
        this.warden.onBodySwap = (old, now) => this.socket(now);
        // the weapons: each file contains the skeleton with the weapon under Middle1.R, placed in the
        // bind pose's hand. The weapon's node is moved to the warden's own Middle1.R (a socket), so
        // it keeps that place in her hand and follows it through every clip
        this.swordRoot = Model.create(Assets.sword);
        this.gunRoot = Model.create(Assets.gun);
        Fx.create(this.world);
    }

    /** Once a frame, before the play's tick: trees created, clips found, weapons held. */
    update() {
        this.warden.update();
        if (!this.armed && this.warden.isReady() && Actor.getChildCount(this.swordRoot) > 0
            && Actor.getChildCount(this.gunRoot) > 0) {
            this.swordNode = Model.findNode(this.swordRoot, "Sword");
            this.gunNode = Model.findNode(this.gunRoot, "Pistol");
            this.socket(this.warden.parts[Character.BODY]);
            Game.findClips(this.warden.parts[Character.BODY]);
            this.armed = true;
            this.holdWeapon();
            this.baseClip = Game.idle;
            this.warden.play(Game.idle, 0, true);
        }
    }

    isReady() {
        return this.armed;
    }

    socket(body) {
        const hand = Model.findNode(body, "Middle1.R");
        if (hand === 0) return;
        if (this.swordNode !== 0) Actor.setParent(this.swordNode, hand);
        if (this.gunNode !== 0) Actor.setParent(this.gunNode, hand);
    }

    static findClips(part) {
        const find = (name) => Model.findAnimation(part, `CharacterArmature|${name}`);
        Game.idle = find("Idle");
        Game.run = find("Run");
        Game.slash = find("Sword_Slash");
        Game.shoot = find("Gun_Shoot");
        Game.hitClip = find("HitRecieve");
        Game.death = find("Death");
        deathTime = Model.getAnimationDuration(part, Game.death);
    }

    holdWeapon() {
        if (this.swordNode !== 0) Actor.setVisible(this.swordNode, this.holding === SWORD);
        if (this.gunNode !== 0) Actor.setVisible(this.gunNode, this.holding === GUN);
    }

    /** A new run: the arena cleared, the warden back in the middle in her Adventurer gear with the sword. */
    reset() {
        for (const e of this.enemies) e.character.destroy();
        this.enemies.length = 0;
        for (const s of this.shots) Actor.destroy(s.model, ActorDestroy.DESTROY_CHILDREN);
        this.shots.length = 0;
        for (const g of this.gems) Actor.destroy(g.model, ActorDestroy.DESTROY_CHILDREN);
        this.gems.length = 0;
        for (const w of this.warnings) Actor.destroy(w.model, ActorDestroy.DESTROY_CHILDREN);
        this.warnings.length = 0;
        Fx.clearBursts();
        this.alive = 0;
        for (let s = 0; s < 4; s++)
            if (this.warden.outfits[s] !== Assets.ADVENTURER) this.warden.swap(s, Assets.ADVENTURER);
        this.x = this.z = this.heading = 0;
        this.moving = false;
        this.hp = this.maxHp = 100;
        this.armor = 0;
        this.speed = SPEED;
        this.pull = 3;
        this.swordDamage = 10;
        this.swordReach = 2;
        this.quickness = 1;
        this.hasGun = false;
        this.gunShots = 1;
        this.holding = SWORD;
        this.swordTimer = this.gunTimer = this.hurtTimer = 0;
        this.dead = false;
        this.deadFor = 0;
        this.time = 0;
        this.kills = 0;
        this.level = 1;
        this.xp = 0;
        this.levelUps = 0;
        this.maxAlive = this.fixedAlive > 0 ? this.fixedAlive : 5;
        if (this.spawner !== 0) Random.destroy(this.spawner);
        if (this.cards !== 0) Random.destroy(this.cards);
        this.spawner = Random.create(this.seed);
        this.cards = Random.create(this.seed * 7 + 3);
        if (this.armed) {
            this.holdWeapon();
            this.warden.stopLayer(0, 0);
            this.warden.stopLayer(1, 0);
            this.baseClip = Game.idle;
            this.warden.play(Game.idle, FADE, true);
        }
        this.placeWarden();
    }

    /** The title's warden: in the middle, idling, turning slowly. */
    showcase(dt) {
        this.heading += 0.35 * dt;
        this.x = this.z = 0;
        if (this.armed && this.baseClip !== Game.idle) {
            this.baseClip = Game.idle;
            this.warden.play(Game.idle, FADE, true);
        }
        this.placeWarden();
        Fx.placeRing(0, 0, this.swordReach, false);
    }

    placeWarden() {
        Actor.setTransform(this.warden.root, this.x, 0, this.z, 0, this.heading, 0, 1, 1, 1);
    }

    // ---- the tick ---------------------------------------------------------------------------

    tick(dt, moveX, moveZ, switchWeapon) {
        if (this.dead) {
            this.deadFor += dt;
            this.tickEnemies(dt);
            this.tickShots(dt);
            return;
        }
        this.time += dt;
        if (this.fixedAlive <= 0) this.maxAlive = Math.trunc(Math.min(MOST_ALIVE, 5 + 10 * Math.floor(this.time / 30)));
        if (switchWeapon && this.hasGun) {
            this.holding = this.holding === SWORD ? GUN : SWORD;
            this.holdWeapon();
        }
        this.moveWarden(dt, moveX, moveZ);
        this.attack(dt);
        this.spawn(dt);
        this.tickEnemies(dt);
        this.tickShots(dt);
        this.tickGems(dt);
        this.hurtTimer -= dt;
    }

    moveWarden(dt, moveX, moveZ) {
        let len = Math.sqrt(moveX * moveX + moveZ * moveZ);
        if (len > 1) { // no faster on a diagonal
            moveX /= len;
            moveZ /= len;
            len = 1;
        }
        this.moving = len > 0.15;
        if (this.moving) {
            this.x += moveX * this.speed * dt;
            this.z += moveZ * this.speed * dt;
            this.heading = Trig.atan2(moveX, moveZ);
            const edge = HALF - BODY_RADIUS; // the walls stop her
            this.x = Math.max(-edge, Math.min(edge, this.x));
            this.z = Math.max(-edge, Math.min(edge, this.z));
        }
        this.placeWarden();
        // the base clip: Run moving, Idle standing; an attack played standing goes back to Idle when it ends
        if (this.moving && this.baseClip !== Game.run) {
            this.baseClip = Game.run;
            this.warden.play(Game.run, FADE, true);
        } else if (!this.moving && this.baseClip === Game.run) {
            this.baseClip = Game.idle;
            this.warden.play(Game.idle, FADE, true);
        } else if (!this.moving && this.baseClip !== Game.idle && this.warden.animationState() === PlayState.COMPLETE) {
            this.baseClip = Game.idle;
            this.warden.play(Game.idle, FADE, true);
        }
        Fx.placeRing(this.x, this.z, this.swordReach, true);
    }

    /** The attack's clip: on her whole body standing, from the waist up moving (the legs running on). */
    attackAnimation(clip) {
        if (this.moving) {
            this.warden.playLayer(0, clip, UPPER_BODY, FADE, false);
        } else {
            this.baseClip = clip;
            this.warden.play(clip, FADE, false);
        }
    }

    attack(dt) {
        const fx = Trig.sin(this.heading), fz = Trig.cos(this.heading);
        if (this.holding === SWORD) {
            this.swordTimer += dt;
            if (this.swordTimer >= SWORD_TIME * this.quickness) {
                this.swordTimer = 0;
                this.attackAnimation(Game.slash);
                Main.play(Assets.slash);
                for (const e of this.enemies) {
                    if (e.state !== Enemy.ALIVE) continue;
                    const dx = e.x - this.x, dz = e.z - this.z;
                    const d = Math.sqrt(dx * dx + dz * dz);
                    if (d > this.swordReach + BODY_RADIUS) continue;
                    if (d > 0.3 && (dx * fx + dz * fz) / d < SWORD_ARC_COS) continue;
                    this.damage(e, this.swordDamage);
                }
            }
        } else {
            this.gunTimer += dt;
            if (this.gunTimer >= GUN_TIME * this.quickness) {
                const targets = this.nearestInFront(fx, fz, this.gunShots);
                if (targets.length > 0) {
                    this.gunTimer = 0;
                    this.attackAnimation(Game.shoot);
                    Main.play(Assets.shot);
                    for (const t of targets) this.fire(t);
                }
            }
        }
    }

    /** Up to `count` enemies within the gun's range and arc, nearest first. */
    nearestInFront(fx, fz, count) {
        const found = [];
        for (const e of this.enemies) {
            if (e.state !== Enemy.ALIVE) continue;
            const dx = e.x - this.x, dz = e.z - this.z;
            const d = Math.sqrt(dx * dx + dz * dz);
            if (d > GUN_RANGE || d < 0.01 || (dx * fx + dz * fz) / d < GUN_ARC_COS) continue;
            found.push({ e, d });
        }
        found.sort((a, b) => (a.d < b.d ? -1 : a.d > b.d ? 1 : 0));
        const out = [];
        for (let i = 0; i < Math.trunc(Math.min(count, found.length)); i++) out.push(found[i].e);
        return out;
    }

    fire(target) {
        const dx = target.x - this.x, dz = target.z - this.z;
        const d = Math.sqrt(dx * dx + dz * dz);
        const m = Model.create(Fx.shotMesh);
        Model.setMaterial(m, -1, Fx.shotMaterial);
        Model.setShadowCasting(m, false);
        Actor.setParent(m, this.world);
        const s = new Shot(m, this.x + dx / d * 0.6, this.z + dz / d * 0.6, dx / d, dz / d);
        s.place();
        this.shots.push(s);
    }

    tickShots(dt) {
        let i = this.shots.length;
        while (i-- > 0) {
            const s = this.shots[i];
            s.x += s.dx * SHOT_SPEED * dt;
            s.z += s.dz * SHOT_SPEED * dt;
            s.life -= dt;
            let spent = s.life <= 0 || Math.abs(s.x) > HALF || Math.abs(s.z) > HALF;
            if (!spent) {
                for (const e of this.enemies) { // the first it meets
                    if (e.state !== Enemy.ALIVE) continue;
                    const dx = e.x - s.x, dz = e.z - s.z;
                    if (dx * dx + dz * dz < 0.5 * 0.5) {
                        this.damage(e, SHOT_DAMAGE);
                        spent = true;
                        break;
                    }
                }
            }
            if (spent) {
                Actor.destroy(s.model, ActorDestroy.DESTROY_CHILDREN);
                this.shots.splice(i, 1);
            } else {
                s.place();
            }
        }
    }

    damage(e, amount) {
        e.hp -= amount;
        e.flash = 0.1;
        if (e.hp <= 0) {
            e.state = Enemy.DYING;
            e.timer = 0;
            e.character.setFlash(false);
            e.character.stopLayer(0, FADE);
            e.character.play(Game.death, FADE, false);
            this.alive--;
            this.kills++;
            Fx.burst(e.x, 1.0, e.z, SPARK_RED);
            this.dropGem(e.x, e.z);
        } else {
            e.character.playLayer(0, Game.hitClip, UPPER_BODY, FADE, false);
        }
    }

    // ---- enemies ----------------------------------------------------------------------------

    spawn(dt) {
        let i = this.warnings.length;
        while (i-- > 0) {
            const w = this.warnings[i];
            w.t += dt;
            Fx.setWarningFill(w.model, Math.min(1, w.t / WARNING_TIME));
            if (w.t >= WARNING_TIME) {
                Actor.destroy(w.model, ActorDestroy.DESTROY_CHILDREN);
                this.warnings.splice(i, 1);
                this.makeEnemy(w.x, w.z);
            }
        }
        let made = 0;
        while (this.alive + this.warnings.length < this.maxAlive && this.enemies.length + this.warnings.length < MOST_MADE
            && made < 4) {
            made++;
            // at the arena's edge, out of view where it can be
            let px = 0, pz = 0, seen = true;
            for (let k = 0; k < 8; k++) {
                const side = Random.nextInt(this.spawner, 0, 3);
                const along = Random.nextRange(this.spawner, -HALF + 1, HALF - 1);
                const edge = HALF - 1;
                px = side === 0 ? -edge : side === 1 ? edge : along;
                pz = side === 2 ? -edge : side === 3 ? edge : along;
                seen = Main.inView(px, pz);
                if (!seen) break;
            }
            if (seen) this.warnings.push(new Warning(Fx.makeWarning(this.world, px, pz, 0.7), px, pz));
            else this.makeEnemy(px, pz);
        }
    }

    makeEnemy(px, pz) {
        // the other outfits' parts: one outfit but the warden's Adventurer, all four of its parts (an outfit's legs and feet are
        // made for each other; mixed across outfits, they leave gaps at the shin)
        const outfit = Random.nextInt(this.spawner, 1, Assets.OUTFITS.length - 1);
        const outfits = [outfit, outfit, outfit, outfit];
        const c = new Character(this.world, outfits, Game.ENEMY_RED);
        const e = new Enemy(c, px, pz, 20 + 5 * Math.trunc(this.time / 60));
        e.heading = Trig.atan2(this.x - px, this.z - pz);
        c.play(Game.run, 0, true);
        e.place();
        this.enemies.push(e);
        this.alive++;
    }

    tickEnemies(dt) {
        const n = this.enemies.length;
        // toward her, at 2.5 m/s, stopping where they touch
        for (const e of this.enemies) {
            e.character.update();
            if (e.state !== Enemy.ALIVE) continue;
            const dx = this.x - e.x, dz = this.z - e.z;
            const d = Math.sqrt(dx * dx + dz * dz);
            if (d > 0.001) {
                e.heading = Trig.atan2(dx, dz);
                const step = Math.min(ENEMY_SPEED * dt, Math.max(0, d - CONTACT * 0.8));
                e.x += dx / d * step;
                e.z += dz / d * step;
            }
            if (!this.dead && d < CONTACT) {
                this.hp -= CONTACT_DPS * dt * (1 - this.armor);
                if (this.hurtTimer <= 0) {
                    this.hurtTimer = 0.6;
                    Main.play(Assets.hit);
                    this.warden.playLayer(1, Game.hitClip, UPPER_BODY, FADE, false);
                }
            }
        }
        // pushed apart, so they don't overlap
        const gap = 2 * BODY_RADIUS;
        for (let i = 0; i < n; i++) {
            const a = this.enemies[i];
            if (a.state !== Enemy.ALIVE) continue;
            for (let j = i + 1; j < n; j++) {
                const b = this.enemies[j];
                if (b.state !== Enemy.ALIVE) continue;
                const dx = b.x - a.x, dz = b.z - a.z;
                if (Math.abs(dx) >= gap || Math.abs(dz) >= gap) continue;
                const d2 = dx * dx + dz * dz;
                if (d2 >= gap * gap) continue;
                const d = Math.sqrt(d2);
                const push = (gap - d) * 0.5;
                const ux = d > 0.0001 ? dx / d : 1.0, uz = d > 0.0001 ? dz / d : 0.0;
                a.x -= ux * push;
                a.z -= uz * push;
                b.x += ux * push;
                b.z += uz * push;
            }
        }
        let i = this.enemies.length;
        const edge = HALF - BODY_RADIUS;
        while (i-- > 0) {
            const e = this.enemies[i];
            if (e.state === Enemy.ALIVE) {
                e.x = Math.max(-edge, Math.min(edge, e.x));
                e.z = Math.max(-edge, Math.min(edge, e.z));
                if (e.flash > 0) {
                    e.flash -= dt;
                    e.character.setFlash(e.flash > 0);
                }
            } else {
                e.timer += dt;
                if (e.timer > deathTime) e.y -= 1.0 * dt; // then sinks into the ground and is gone
                if (e.y < -2.2) {
                    e.character.destroy();
                    this.enemies.splice(i, 1);
                    continue;
                }
            }
            e.place();
        }
        if (!this.dead && this.hp <= 0) {
            this.hp = 0;
            this.dead = true;
            this.warden.stopLayer(0, FADE);
            this.warden.stopLayer(1, FADE);
            this.baseClip = Game.death;
            this.warden.play(Game.death, FADE, false);
        }
    }

    // ---- gems and levels --------------------------------------------------------------------

    dropGem(px, pz) {
        const m = Model.create(Fx.gemMesh);
        Model.setMaterial(m, -1, Fx.gemMaterial);
        Actor.setParent(m, this.world);
        this.gems.push(new Gem(m, px, pz));
    }

    tickGems(dt) {
        let i = this.gems.length;
        while (i-- > 0) {
            const g = this.gems[i];
            g.spin += dt * 3.0;
            const dx = this.x - g.x, dz = this.z - g.z;
            const d = Math.sqrt(dx * dx + dz * dz);
            if (d < this.pull) g.flying = true;
            if (g.flying) {
                const step = Math.min(d, GEM_SPEED * dt);
                if (d > 0.0001) {
                    g.x += dx / d * step;
                    g.z += dz / d * step;
                }
                if (d < 0.45) {
                    Actor.destroy(g.model, ActorDestroy.DESTROY_CHILDREN);
                    this.gems.splice(i, 1);
                    Main.play(Assets.gem);
                    this.gainXp();
                    continue;
                }
            }
            Actor.setTransform(g.model, g.x, 0.55 + 0.1 * Trig.sin(g.spin * 1.3), g.z, 0, g.spin, 0, 1, 1.7, 1);
        }
    }

    xpToNext() {
        return 5 * this.level; // level 2 at 5, each level after 5 more than the last
    }

    gainXp() {
        this.xp++;
        if (this.xp >= this.xpToNext()) {
            this.xp -= this.xpToNext();
            this.level++;
            this.levelUps++;
            Main.play(Assets.level);
        }
    }

    // ---- cards ------------------------------------------------------------------------------

    /** Three different cards drawn for a level up. */
    drawCards() {
        const pool = [Card.SHARPER, Card.QUICK, Card.REACH];
        if (!this.hasGun) pool.push(Card.GUN);
        else pool.push(Card.BULLETS);
        pool.push(this.gearCard());
        const out = [];
        while (out.length < 3 && pool.length > 0) out.push(pool.splice(Random.nextInt(this.cards, 0, pool.length - 1), 1)[0]);
        return out;
    }

    /** A random part from an outfit she isn't wearing. */
    gearCard() {
        const slot = Random.nextInt(this.cards, 0, 3);
        const choices = [];
        for (let o = 0; o < Assets.OUTFITS.length; o++)
            if (this.warden.outfits.indexOf(o) < 0) choices.push(o);
        if (choices.length === 0)
            for (let o = 0; o < Assets.OUTFITS.length; o++)
                if (o !== this.warden.outfits[slot]) choices.push(o);
        return Card.gear(slot, choices[Random.nextInt(this.cards, 0, choices.length - 1)]);
    }

    apply(card) {
        switch (card.kind) {
            case Card.KIND_SHARPER:
                this.swordDamage += 5;
                break;
            case Card.KIND_QUICK:
                this.quickness *= 0.85;
                break;
            case Card.KIND_REACH:
                this.swordReach += 0.5;
                break;
            case Card.KIND_GUN:
                this.hasGun = true;
                this.holding = GUN; // the one picked last
                this.holdWeapon();
                break;
            case Card.KIND_BULLETS:
                this.gunShots++;
                break;
            case Card.KIND_GEAR:
                this.warden.swap(card.slot, card.outfit);
                switch (card.slot) {
                    case Character.HEAD:
                        this.maxHp += 10;
                        this.hp += 10;
                        break;
                    case Character.BODY:
                        this.armor = Math.min(0.9, this.armor + 0.1);
                        break;
                    case Character.LEGS:
                        this.speed += 0.5;
                        break;
                    case Character.FEET:
                        this.pull += 1;
                        break;
                }
                break;
        }
        this.levelUps--;
    }
}
