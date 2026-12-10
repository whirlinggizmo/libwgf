// Behaviors, in JavaScript: a 2D scene whose actors are driven by components and behaviors.
//
// Components are data the ecs runs in C: motion moves an actor, bounds wrap it around the
// screen, a lifetime ends it, and a collider finds what it overlaps. Behaviors are this
// application's classes, one per kind of actor, extending the binding's Behavior. They only set
// intent.
//
// - A spinning square in the middle (Spawner) launches a ball every 0.4 seconds, from its tick.
// - A ball (Ball) flies by its motion, wraps at the edges, and lives 6 seconds. It bounces off
//   a bumper it meets, and takes the bumper's color.
// - A bumper (Bumper) spins by its motion. A ball that meets it counts a hit, flashes it, and
//   leaves a spark (Spark), a ring that grows and fades until its lifetime ends it.
// - Escape quits, where quitting means anything (not in a browser).
//
// The scene draws from libwgf's seeded random numbers (Rng.getGlobal()), so every run is the same.
// Its probes, for smoke.autopilot: behaviors.hits, behaviors.balls, and behaviors.actors.
import createWgfHost from "./wgf-host.js";
import {
    Actor, App, Behavior, Color, ColorStock, Component, Draw, Keyboard, KeyboardKey, Presentation, PresentationMode, Probe, Rng, Render, Shape2d, Layer2d, TextHalign, TextValign, Window, attach,
    WindowFlag,
} from "./wgf-typed.js";

const host = await createWgfHost({
    canvas: document.getElementById("canvas"),
    // libwgf logs every level to stderr: only its errors are the console's
    printErr: (text) => (/^\[(ERROR|FATAL)/.test(text) ? console.error : console.log)(text),
    // an autopilot run (tools/check_js_binding.py's), when one was passed to the page
    ...(typeof globalThis.wgfAutopilot === "string" ? { wgfAutopilot: globalThis.wgfAutopilot } : {}),
});
attach(host);

const WIDTH = 800, HEIGHT = 600;
// collider layers, as bits: a ball's mask has bumpers, and a bumper's has balls
const BUMPER_LAYER = 1, BALL_LAYER = 2;
const SPAWN_EVERY = 0.4, BALL_RADIUS = 9, BALL_LIFE = 6, SPARK_LIFE = 0.5;

let world = null;
let hits = 0;

/** A shape on the world at (x, y), in `color`: what every actor here is. */
function shape(x, y, color) {
    const actor = Shape2d.create();
    actor.setParent(world);
    actor.setPosition(x, y, 0);
    actor.setColor(color);
    return actor;
}

// ---- the behaviors ------------------------------------------------------------------

/** The spinning square: launches a ball from where it is, every SPAWN_EVERY seconds, from its tick. */
class Spawner extends Behavior {
    clock = SPAWN_EVERY; // the first ball at once
    at = { x: 0, y: 0, z: 0 };

    onTick(dt) {
        this.clock += dt;
        while (this.clock >= SPAWN_EVERY) {
            this.clock -= SPAWN_EVERY;
            const p = this.actor.getPosition(this.at); // fills `at`, so an object isn't created each tick
            const rng = Rng.getGlobal();
            spawnBall(p.x, p.y, rng.nextRange(0, Math.PI * 2), rng.nextRange(140, 220));
        }
    }
}

/** A ball at (x, y), heading `angle` radians at `speed` pixels a second. Its components fly, wrap, and end it. */
function spawnBall(x, y, angle, speed) {
    const ball = shape(x, y, Color.get(ColorStock.RAYWHITE));
    ball.setCircle(BALL_RADIUS);
    ball.addComponent(Component.MOTION);
    ball.motion.setVelocity(Math.cos(angle) * speed, Math.sin(angle) * speed, 0);
    ball.addComponent(Component.BOUNDS); // wraps, by default
    ball.bounds.setRect(0, 0, WIDTH, HEIGHT);
    ball.bounds.setMargin(BALL_RADIUS); // wholly off the screen first
    ball.addComponent(Component.LIFETIME);
    ball.lifetime.setSeconds(BALL_LIFE);
    ball.addComponent(Component.COLLIDER);
    ball.collider.setRadius(BALL_RADIUS);
    ball.collider.setCollisionLayer(BALL_LAYER);
    ball.collider.setCollisionMask(BUMPER_LAYER);
    ball.addBehavior("Ball");
    return ball;
}

/** A ball: bounces off a bumper it meets, and takes the bumper's color. */
class Ball extends Behavior {
    velocity = { x: 0, y: 0, z: 0 };
    position = { x: 0, y: 0, z: 0 };
    push = { x: 0, y: 0 };

    onTriggerEnter(other, layer) {
        if (layer !== BUMPER_LAYER) return;
        // The push parts the two along the way they meet: reflect the velocity across it.
        const p = this.actor.collider.getPush(other, this.push);
        const length = Math.hypot(p.x, p.y);
        if (length > 0) {
            const nx = p.x / length, ny = p.y / length;
            const v = this.actor.motion.getVelocity(this.velocity);
            const along = v.x * nx + v.y * ny;
            if (along < 0) this.actor.motion.setVelocity(v.x - 2 * along * nx, v.y - 2 * along * ny, 0);
            const at = this.actor.getPosition(this.position);
            this.actor.setPosition(at.x + p.x, at.y + p.y, 0);
        }
        this.actor.setColor(Behavior.of(other, "Bumper").color);
    }
}

/** A bumper: counts each ball that meets it, flashes, and leaves a spark where the ball was. */
class Bumper extends Behavior {
    color = 0; // its own color, the one it flashes from
    flash = 0; // 1 as a ball meets it, down to 0
    at = { x: 0, y: 0, z: 0 };

    onCreate() {
        this.color = this.actor.getColor();
    }

    onTriggerEnter(other, layer) {
        if (layer !== BALL_LAYER) return;
        hits++;
        this.flash = 1;
        const p = other.getPosition(this.at);
        spawnSpark(p.x, p.y, this.color);
    }

    // Each frame, the flash fades back to its color: a look, so the frame's and not the tick's.
    onFrame(dt) {
        if (this.flash <= 0) return;
        this.flash = Math.max(0, this.flash - dt * 3);
        this.actor.setColor(Color.lerp(this.color, Color.get(ColorStock.WHITE), this.flash));
    }
}

/** A spark at (x, y), in `color`: a ring its lifetime ends. */
function spawnSpark(x, y, color) {
    const spark = shape(x, y, color);
    spark.setCircle(10);
    spark.setOutline(3);
    spark.addComponent(Component.LIFETIME);
    spark.lifetime.setSeconds(SPARK_LIFE);
    spark.addBehavior("Spark");
    return spark;
}

/** A spark: grows and fades while its lifetime runs out. */
class Spark extends Behavior {
    color = 0;

    onCreate() {
        this.color = this.actor.getColor();
    }

    // Its scale is its transform, which a simulated actor sets at the tick rate.
    onTick(dt) {
        const left = this.actor.lifetime.getSeconds() / SPARK_LIFE; // 1 down to 0
        const grow = 1 + (1 - left) * 2.5;
        this.actor.setScale(grow, grow, 1);
        this.actor.setColor(Color.withAlpha(this.color, Math.trunc(255 * left)));
    }
}

// ---- the scene and the loop ---------------------------------------------------------

/** A bar that spins in place, `spin` radians a second, and meets balls. */
function bumper(x, y, spin, stock) {
    const bar = shape(x, y, Color.get(stock));
    bar.setRectangle(150, 22);
    bar.setCornerRadius(8);
    bar.addComponent(Component.MOTION);
    bar.motion.setSpin(0, 0, spin);
    bar.addComponent(Component.COLLIDER);
    bar.collider.setRectangle(150, 22); // it turns with its actor
    bar.collider.setCollisionLayer(BUMPER_LAYER);
    bar.collider.setCollisionMask(BALL_LAYER);
    bar.addBehavior("Bumper");
}

function init() {
    Render.setClearColor(Color.make(14, 16, 26, 255));
    Rng.getGlobal().setSeed(7);
    world = Layer2d.create();

    // Each behavior of this name is created as this class, before the next tick or frame.
    Behavior.register("Spawner", Spawner);
    Behavior.register("Ball", Ball);
    Behavior.register("Bumper", Bumper);
    Behavior.register("Spark", Spark);

    bumper(220, 170, 0.7, ColorStock.ORANGE);
    bumper(580, 170, -0.5, ColorStock.SKYBLUE);
    bumper(220, 430, -0.6, ColorStock.LIME);
    bumper(580, 430, 0.8, ColorStock.PINK);

    const spawner = shape(WIDTH / 2, HEIGHT / 2, Color.get(ColorStock.GOLD));
    spawner.setRectangle(36, 36);
    spawner.setOutline(3);
    spawner.addComponent(Component.MOTION);
    spawner.motion.setSpin(0, 0, 2);
    spawner.addBehavior("Spawner");
}

function tick() {
    Probe.setValue("behaviors.hits", hits);
    Probe.setValue("behaviors.balls", Actor.countWithBehavior("Ball"));
    Probe.setValue("behaviors.actors", Actor.getCount());
}

function frame() {
    if (App.canQuit() && Keyboard.isPressed(KeyboardKey.ESCAPE)) App.quit();
    world.draw();
    Draw.text(null, `hits: ${hits}`, 16, 14, 28, Color.get(ColorStock.RAYWHITE));
    Draw.text(null, `balls: ${Actor.countWithBehavior("Ball")}`, 16, 48, 18, Color.get(ColorStock.LIGHTGRAY));
    Draw.textAligned(null, "behaviors (JS)", WIDTH - 16, 16, 18, Color.get(ColorStock.GRAY), TextHalign.RIGHT,
                     TextValign.TOP);
}

Window.setTitle("libwgf behaviors (JS)");
Window.setFlags(WindowFlag.MSAA);
// the scene's 800 by 600, fitted to any window, so the balls wrap at its edges
Presentation.set(PresentationMode.FIT, WIDTH, HEIGHT);
App.run(init, tick, frame, null);
