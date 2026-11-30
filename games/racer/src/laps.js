// Checkpoints in order and lap times. Each checkpoint is a collider (a trigger sphere
// across the track) with a Checkpoint behavior and its index as a parameter; the car
// passing it raises a trigger, and a checkpoint passed out of order counts for nothing.
// The race starts behind checkpoint 0, the line: the first pass of it starts lap 1's
// checkpoints, and each pass after all the others ends a lap.
import { Behavior, Body3d, Probe, Vehicle, Actor } from "./wgf-typed.js";
import { Track } from "./track.js";
import { Main, State } from "./main.js";

const probeAt = { x: 0, y: 0, z: 0 };
const probeSpin = { x: 0, y: 0, z: 0 };
const lpad2 = (n) => String(n).padStart(2, "0");

export const Laps = {
    LAPS: 3,
    lap: 1,
    next: 0, // the checkpoint wanted next
    passed: 0, // checkpoints passed in order since the start, the line's first pass too
    current: 0,
    last: 0,
    best: 0,

    farthest: 0, // m from the centerline the car has been, this race

    reset() {
        Laps.farthest = 0;
        Laps.lap = 1;
        Laps.next = 0;
        Laps.passed = 0;
        Laps.current = 0;
        Laps.last = 0;
    },

    pass(index) {
        if (index !== Laps.next) return;
        if (index === 0 && Laps.passed > 0) { // the line, after a whole lap
            Laps.last = Laps.current;
            Laps.best = Laps.best === 0 || Laps.current < Laps.best ? Laps.current : Laps.best;
            Laps.current = 0;
            Laps.lap++;
        }
        Laps.passed++;
        Laps.next = (Laps.next + 1) % Track.CHECKPOINTS;
    },

    /** Each tick: the lap's clock, and the probes an autopilot expects on. */
    tick(dt) {
        const c = Main.car;
        if (Main.state === State.RACING) Laps.current += dt;
        Probe.setValue("racer.state", Main.state);
        Probe.setValue("racer.lap", Laps.lap);
        Probe.setValue("racer.checkpoint", Laps.next);
        Probe.setValue("racer.passed", Laps.passed);
        Probe.setValue("racer.lap_time", Laps.current);
        Probe.setValue("racer.last", Laps.last);
        Probe.setValue("racer.best", Laps.best);
        Probe.setValue("racer.speed", c === null ? 0 : c.drive.speed);
        if (c !== null) {
            const car = c.actor;
            Probe.setValue("racer.y", Actor.getWorldPosition(car, probeAt).y);
            Probe.setValue("racer.heading", c.drive.heading);
            Probe.setValue("racer.yaw_rate", Body3d.getSpin(car, probeSpin).y);
            Probe.setValue("racer.gear", Vehicle.getGear(car));
            Probe.setValue("racer.rpm", Vehicle.getRpm(car));
            for (let w = 0; w < 4; w++) Probe.setValue(`racer.slip${w}`, Vehicle.getWheelSlip(car, w));
            Probe.setValue("racer.slip", Math.max(Vehicle.getWheelSlip(car, 2), Vehicle.getWheelSlip(car, 3)));
        }
        Probe.setValue("racer.steer", c === null ? 0 : c.steer);
        if (c !== null) {
            // where the car is across the track (m from the centerline), the farthest it has been
            // out this race, and which way up it is (1 on its wheels): the barriers hold it in
            const across = c.drive.across;
            if (Main.state === State.RACING) Laps.farthest = Math.max(Laps.farthest, Math.abs(across));
            Probe.setValue("racer.across", across);
            Probe.setValue("racer.farthest", Laps.farthest);
            Probe.setValue("racer.upright", c.drive.upright);
        }
        Probe.setValue("racer.grass", c !== null && c.drive.onGrass ? 1 : 0);
    },

    format(seconds) {
        const whole = Math.trunc(seconds);
        const hundredths = Math.trunc((seconds - whole) * 100);
        return `${Math.trunc(whole / 60)}:${lpad2(whole % 60)}.${lpad2(hundredths)}`;
    },
};

export class Checkpoint extends Behavior {
    index = 0;

    onCreate() {
        this.index = Math.trunc(this.getParamNumber("index"));
    }

    onTriggerEnter(other, layer) {
        if (Main.car !== null && other === Main.car.actor) Laps.pass(this.index);
    }
}
