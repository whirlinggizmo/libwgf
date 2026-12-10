// The player's car: the input, as named actions (bound once, in main.js's bindControls), turned
// into the drive's intent at the tick rate. How that moves the car is Drive's (the
// vehicle's) alone.
import { Action, Behavior, Color, ColorStock, Material, MaterialShading, Probe, Resource, Trig } from "./wgf-typed.js";
import { Drive } from "./drive.js";
import { Track } from "./track.js";
import { Main, State } from "./main.js";

const PAINT_ROUGHNESS = 0.22;
const GLASS_ROUGHNESS = 0.08;
const STEER_RATE = 4.0; // full lock in a quarter of a second, from keys
// put back on the track by itself after this long: on its roof or side, past the
// barriers (or fallen through the world), or not moving with the throttle or brake held
const UPSIDE_DOWN = 1.0;
const OFF_TRACK = 1.0;
const STUCK = 2.5;
// tire smoke: none below this slip (the vehicle's: 1 the tire's limit, smoke from about
// 1.5), then this many puffs a second for each unit above it, up to SMOKE_MAX
const SMOKE_FROM = 2.0;
const SMOKE_RATE = 20.0;
const SMOKE_MAX = 160.0;

export class Car extends Behavior {
    drive = null;
    steer = 0;

    /** Where the car is drawn this frame, and its heading there: what the camera follows. */
    drawn = { x: 0, y: 0, z: 0 };
    drawnHeading = 0;

    ahead = { x: 0, y: 0, z: 0 };
    smoke = [];
    upsideDown = 0;
    offTrack = 0;
    stuck = 0;

    onCreate() {
        this.drive = new Drive(this.actor);
        this.paint();
        for (const name of ["smoke_rl", "smoke_rr"]) this.smoke.push(this.actor.find(name));
        Main.carReady(this);
    }

    onTick(dt) {
        if (Main.state === State.RESULTS) { // past the line: coasting to a stop
            this.drive.update(0, 0.3, 0, false);
            this.smokeRates();
            return;
        }
        if (Main.state !== State.RACING) {
            this.drive.hold();
            this.smokeRates();
            return;
        }
        const want = Action.getAxis("steer"); // -1 to 1
        this.steer += Math.max(-STEER_RATE * dt, Math.min(STEER_RATE * dt, want - this.steer)); // keys ease in
        const throttle = Action.getValue("throttle"), brake = Action.getValue("brake");
        this.drive.update(throttle, brake, this.steer, Action.isDown("handbrake"));
        if (this.lost(dt, throttle > 0.1 || brake > 0.1)) Main.recover();
        this.smokeRates();
    }

    /** Each rear tire's smoke from its wheel's slip (wheels 2 and 3, as the vehicle lists them). */
    smokeRates() {
        let total = 0;
        for (let i = 0; i < this.smoke.length; i++) {
            const slip = this.actor.vehicle.getWheelSlip(2 + i);
            const rate = slip > SMOKE_FROM ? Math.min(SMOKE_MAX, SMOKE_RATE * (slip - SMOKE_FROM)) : 0;
            this.smoke[i].setRate(rate);
            total += rate;
        }
        Probe.setValue("racer.smoke_rate", total);
        Probe.setValue("racer.smoke", this.smoke[0].getCount() + this.smoke[1].getCount());
    }

    /** Whether the car has been upside down, off the track, or stuck long enough to be put back. */
    lost(dt, driving) {
        const drive = this.drive;
        this.upsideDown = drive.upright < 0.3 ? this.upsideDown + dt : 0;
        const off = Math.abs(drive.across) > Track.BARRIER_OFFSET + 1.5 || drive.height < -3;
        this.offTrack = off ? this.offTrack + dt : 0;
        this.stuck = driving && Math.abs(drive.speed) < 1 ? this.stuck + dt : 0;
        return this.upsideDown >= UPSIDE_DOWN || this.offTrack >= OFF_TRACK || this.stuck >= STUCK;
    }

    onFrame(dt) {
        this.actor.getDrawnPosition(this.drawn);
        const d = this.actor.getDrawnDirection(0, 0, 1, this.ahead);
        this.drawnHeading = Trig.atan2(d.x, d.z);
    }

    /**
     * The body's paint and the cabin's glass: glossy, so they reflect the sky (the scene's
     * generated cube has the mesh's own material, rough 0.5, shared by every cube of its size;
     * a scene line can tint a model but not set a material's numbers). Its own material, red
     * in the material, the model's tint white.
     */
    paint() {
        this.gloss("body", Color.make(200, 40, 44, 255), PAINT_ROUGHNESS);
        this.gloss("cabin", Color.make(22, 28, 38, 255), GLASS_ROUGHNESS); // dark glass: the sky shows in it
    }

    gloss(part, color, roughness) {
        const model = this.actor.find(part);
        const m = Material.create(MaterialShading.PBR);
        m.setColor("base_color", color);
        m.setFloat("metallic", 0);
        m.setFloat("roughness", roughness);
        model.setMaterial(-1, m);
        model.setTint(Color.get(ColorStock.WHITE));
        Resource.release(m); // the model retains its own
    }

    /** Back to `x, z`, turned to `heading`, at rest: the grid. */
    reset(x, z, heading) {
        this.drive.place(x, z, heading);
        for (const e of this.smoke) {
            e.setRate(0);
            e.skipTrail(); // a jump, not a slide: nothing spawned along the way
        }
        this.steer = 0;
        this.upsideDown = this.offTrack = this.stuck = 0;
        this.actor.getPosition(this.drawn);
        this.drawnHeading = heading;
    }
}
