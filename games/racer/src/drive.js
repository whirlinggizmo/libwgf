// How the car drives: the one place that turns the driver's intent into the vehicle's.
// The car is a Jolt wheeled vehicle (its body and vehicle lines in racer.scene: engine,
// gears, springs, tires); this only sets its input each tick and reads back what it does.
// The driver aids an arcade racer has are here too: steering that narrows with speed, and
// grass that drags.
import { Actor, Trig, Vehicle } from "./wgf-typed.js";
import { Track } from "./track.js";

const LOCK_SPEED = 19.0; // m/s: full lock below, less above

export class Drive {
    heading = 0; // yaw: the car's +z as (sin, cos) on x and z
    onGrass = false;
    across = 0; // m from the centerline, right positive
    upright = 1; // the car's up, its y: 1 on its wheels, below 0 on its roof
    height = 0;

    trackHint = 0;
    position = { x: 0, y: 0, z: 0 };
    ahead = { x: 0, y: 0, z: 0 };
    up = { x: 0, y: 0, z: 0 };

    constructor(car) {
        this.car = car;
    }

    /** Along the car's +z, m/s. */
    get speed() {
        return Vehicle.getSpeed(this.car);
    }

    /** The centerline's sample nearest the car. */
    get sample() {
        return this.trackHint;
    }

    /** Put the car at (x, z), turned to `heading`, at rest on its wheels. */
    place(x, z, heading) {
        Actor.setTransform(this.car, x, 0.6, z, 0, heading, 0, 1, 1, 1);
        Vehicle.reset(this.car);
        Actor.snap(this.car);
        this.heading = heading;
        this.trackHint = Track.nearestAnywhere(x, z);
        this.across = 0;
        this.upright = 1;
    }

    /** Held: brakes and the hand brake on, no throttle (the grid, before the start). */
    hold() {
        Vehicle.setInput(this.car, 0, 1, 0, true);
        this.observe();
    }

    /**
     * One tick of driving: throttle and brake 0 to 1, steer -1 (left) to 1 (right), the
     * hand brake held or not. The brake, once stopped, backs up.
     */
    update(throttle, brake, steer, handbrake) {
        const s = this.speed;
        // the grass drags: a light brake, and less of the throttle (a soft ground's rolling
        // resistance, which a friction alone doesn't provide: it only takes the grip)
        if (this.onGrass && s > 8) {
            throttle *= 0.5;
            brake = Math.max(brake, 0.12);
        }
        // steering that narrows with speed: past LOCK_SPEED, the lock that turns the car about as
        // hard as its tires hold (wheelbase x grip / speed²), with some to spare, so full lock
        // from a key is a hard corner, not a spin
        const lock = Math.min(1, LOCK_SPEED * LOCK_SPEED / Math.max(s * s, 1));
        steer *= lock;
        if (brake > 0 && s < 0.5 && throttle === 0) Vehicle.setInput(this.car, -brake, 0, steer, handbrake);
        else Vehicle.setInput(this.car, throttle, s < 0.5 ? 0 : brake, steer, handbrake);
        this.observe();
    }

    /** Where it is on the track, and which way it points: the simulation's, this tick. */
    observe() {
        const at = Actor.getWorldPosition(this.car, this.position);
        this.trackHint = Track.nearest(at.x, at.z, this.trackHint);
        this.across = Track.offset(at.x, at.z, this.trackHint);
        this.onGrass = Math.abs(this.across) > Track.WIDTH / 2 + 1;
        this.height = at.y;
        this.upright = Actor.getWorldDirection(this.car, 0, 1, 0, this.up).y;
        const d = Actor.getWorldDirection(this.car, 0, 0, 1, this.ahead);
        this.heading = Trig.atan2(d.x, d.z);
    }
}
