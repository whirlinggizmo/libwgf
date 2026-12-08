// The circuit, written by tools/gen_track.py from its layout of Kenney's Racing Kit pieces:
// its collision and checkpoints (assets/scenes/track.scene, placing track/collision.glb),
// its drawn pieces in sections (assets/track/section_<n>.scene, Stream's to load), and its
// centerline (TrackData), what the game drives by: the grid, the grass, recovery, and the
// driver's telemetry.
import { Actor, Trig } from "./wgf-typed.js";
import { TrackData } from "./track-data.js";

export const Track = {
    WIDTH: TrackData.WIDTH,
    STEP: TrackData.STEP,
    CHECKPOINTS: TrackData.CHECKPOINTS,
    BARRIER_OFFSET: TrackData.BARRIER_OFFSET,

    xs: TrackData.xs,
    zs: TrackData.zs,
    headings: TrackData.headings,

    /** The index of the sample nearest (x, z), searched near `hint` (the last answer). */
    nearest(x, z, hint) {
        const xs = Track.xs, zs = Track.zs, count = xs.length;
        let best = hint, bestD = 1e18;
        for (let k = -12; k < 13; k++) {
            const i = (hint + k + count) % count;
            const d = (xs[i] - x) * (xs[i] - x) + (zs[i] - z) * (zs[i] - z);
            if (d < bestD) {
                bestD = d;
                best = i;
            }
        }
        return best;
    },

    /** The index of the sample nearest (x, z), searched all the way round: after a jump. */
    nearestAnywhere(x, z) {
        const xs = Track.xs, zs = Track.zs;
        let best = 0, bestD = 1e18;
        for (let i = 0; i < xs.length; i++) {
            const d = (xs[i] - x) * (xs[i] - x) + (zs[i] - z) * (zs[i] - z);
            if (d < bestD) {
                bestD = d;
                best = i;
            }
        }
        return best;
    },

    /** How far (x, z) is across the track from sample `i`, right positive. */
    offset(x, z, i) {
        // the right of heading h is (-cos h, sin h) on x and z
        const h = Track.headings[i];
        return -(x - Track.xs[i]) * Trig.cos(h) + (z - Track.zs[i]) * Trig.sin(h);
    },

    /** The sample checkpoint `index` sits on. */
    checkpointSample(index) {
        return TrackData.checkpoints[index];
    },

    /** The section sample `i` is in. */
    sectionOf(i) {
        let n = 0;
        for (let k = 0; k < TrackData.SECTIONS; k++)
            if (i >= TrackData.sectionStarts[k]) n = k;
        return n;
    },

    /**
     * Whether the collision file's nodes are created, and with them the track's bodies (its
     * scene file hides the road and walls: visible=false).
     */
    collisionPlaced(layer) {
        return Actor.find(layer, "track/road") !== 0 && Actor.find(layer, "track/walls") !== 0;
    },
};
