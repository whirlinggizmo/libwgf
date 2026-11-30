// A camera behind and above the car, looking a little ahead of where the car is going.
// Its yaw follows the car's heading through a critically damped spring, so it swings
// wide into a corner and settles behind on a straight; its distance stays fixed, so it
// never falls behind at speed (a spring on its position would trail by twice the speed
// over its frequency). Per frame, from where the car is drawn (Car's drawn), so it is
// smooth at any frame rate.
import { Actor, Camera3d, Stage3d, Trig } from "./wgf-typed.js";

const BEHIND = 8.5;
const ABOVE = 3.4;
const AHEAD = 6.0;
const STIFFNESS = 36.0;

export class ChaseCamera {
    yaw = 0;
    yawVelocity = 0;

    constructor(stage) {
        this.camera = Camera3d.create();
        Camera3d.setFov(this.camera, 65 * Math.PI / 180);
        Camera3d.setClip(this.camera, 0.1, 800);
        Stage3d.setCamera(stage, this.camera);
    }

    /** Behind the car at once, no spring: the race's start. */
    snap(car) {
        this.yaw = car.drawnHeading;
        this.yawVelocity = 0;
        this.place(car);
    }

    update(car, dt) {
        // the spring stepped exactly (critically damped), on the shortest way round
        let d = this.yaw - car.drawnHeading;
        while (d > Math.PI) d -= 2 * Math.PI;
        while (d < -Math.PI) d += 2 * Math.PI;
        const w = Math.sqrt(STIFFNESS), t = Math.min(dt, 0.1);
        const e = Math.exp(-w * t), c = this.yawVelocity + w * d;
        this.yaw = car.drawnHeading + (d + c * t) * e;
        this.yawVelocity = (c - w * (d + c * t)) * e;
        this.place(car);
    }

    place(car) {
        const p = car.drawn;
        const bx = Trig.sin(this.yaw), bz = Trig.cos(this.yaw);
        Actor.setPosition(this.camera, p.x - bx * BEHIND, p.y + ABOVE, p.z - bz * BEHIND);
        const fx = Trig.sin(car.drawnHeading), fz = Trig.cos(car.drawnHeading);
        Actor.lookAt(this.camera, p.x + fx * AHEAD, p.y + 0.8, p.z + fz * AHEAD, 0, 1, 0);
    }
}
