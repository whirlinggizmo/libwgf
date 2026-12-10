// The track's files, streamed. The start loads what the grid requires behind the loading
// screen: the scene files (the car's, and the track's collision and checkpoints), the collision
// file, the sky, and the first FIRST sections of kit pieces (TrackData: the grid's and the
// next). The rest come once the race is started, a section at a time, nearest first, each
// once its start is within LOOKAHEAD m ahead of the car: its files (its scene file and the kit
// pieces it places first) fetched as one asset group, then its scene file loaded and placed,
// and it is ready once every piece it shows has loaded. The manifest (main.js's init) makes a
// second visit read all of it from the cache.
//
// Its probes: racer.stream_ready and racer.stream_pending (sections), racer.stream_late
// (sections the car drove into before they were ready: 0 is the goal), and
// racer.stream_pending_at_start (what was still to come when the race first started).
import { Asset, AssetTask, AssetTaskStatus, Log, LogLevel, Mesh, Probe, Resource, ResourceStatus, SceneFile,
    Texture } from "./wgf-typed.js";
import { Track } from "./track.js";
import { TrackData } from "./track-data.js";

const FIRST = 2;
const LOOKAHEAD = 280.0;

const START_FILES = ["scenes/racer.scene", "scenes/track.scene", "track/collision.glb", "sky/sky.hdr", "fx/puff.png"];

// A section's status.
const WAITING = 0; // not requested yet
const FETCHING = 1; // its files on their way
const LOADING = 2; // its scene file loading
const PLACED = 3; // its scene file's actors created, their pieces loading
const READY = 4;

const count = TrackData.SECTIONS;
const status = new Array(count).fill(WAITING);
const files = new Array(count).fill(0);
const sceneFiles = new Array(count).fill(0);
const reached = new Array(count).fill(false);
const held = new Map(); // each section's kit pieces and textures, by path
let layer = 0;

export const Stream = {
    loading: 0, // the start's files, as one group
    started: false, // the race begun: the rest may come
    ready: 0,
    late: 0,

    /** Request the start's files: the loading screen's bar is their progress. */
    begin(on) {
        layer = on;
        Stream.loading = Asset.createGroup();
        for (const path of START_FILES) Asset.addToGroup(Stream.loading, Asset.ensure(path, null, 0));
        for (let n = 0; n < FIRST; n++) {
            for (const path of TrackData.sectionFiles[n]) Asset.addToGroup(Stream.loading, Asset.ensure(path, null, 0));
            status[n] = FETCHING;
        }
        publish();
    },

    /** The start's files local: the sections among them loaded (main.js loads the rest). */
    filesLocal() {
        if (Stream.loading === 0 || AssetTask.getStatus(Stream.loading) === AssetTaskStatus.PENDING) return false;
        for (let n = 0; n < FIRST; n++)
            if (status[n] === FETCHING) load(n);
        return true;
    },

    /** How far the start has come, 0 to 1: its files, then the sections' pieces loading. */
    progress() {
        if (Stream.loading === 0) return 0;
        const fraction = AssetTask.getProgress(Stream.loading);
        if (AssetTask.getStatus(Stream.loading) === AssetTaskStatus.PENDING) return 0.7 * fraction;
        let done = 0, all = 0;
        for (const resource of held.values()) {
            all++;
            if (Resource.getStatus(resource) !== ResourceStatus.PENDING) done++;
        }
        return 0.7 + 0.3 * (all === 0 ? 0 : done / all);
    },

    /** Whether the grid's sections are placed and drawn. */
    gridReady() {
        for (let n = 0; n < FIRST; n++)
            if (status[n] !== READY) return false;
        return true;
    },

    /** The start is pressed: what's still to come may be fetched from now on. */
    start() {
        Stream.started = true;
    },

    /** The race is under way (the countdown over): what is still to come then, published once. */
    raced() {
        if (!Probe.hasValue("racer.stream_pending_at_start"))
            Probe.setValue("racer.stream_pending_at_start", count - Stream.ready);
    },

    /** Each tick: move each section on, and start the nearest one wanted, from `sample`, the car's. */
    update(sample) {
        let busy = false;
        for (let n = 0; n < count; n++) {
            switch (status[n]) {
                case FETCHING:
                    busy = true;
                    if (n >= FIRST && AssetTask.getStatus(files[n]) !== AssetTaskStatus.PENDING) {
                        if (AssetTask.getStatus(files[n]) === AssetTaskStatus.FAILED)
                            Log.message(LogLevel.WARN, `racer: section ${n}'s files failed; its scene file tried anyway`);
                        AssetTask.destroy(files[n]);
                        files[n] = 0;
                        load(n);
                    }
                    break;
                case LOADING: {
                    busy = true;
                    const s = Resource.getStatus(sceneFiles[n]);
                    if (s === ResourceStatus.READY) {
                        SceneFile.spawn(sceneFiles[n], layer);
                        status[n] = PLACED;
                    } else if (s === ResourceStatus.FAILED) {
                        status[n] = READY; // nothing to wait for: the collision is whole without it
                        Stream.ready++;
                    }
                    break;
                }
                case PLACED:
                    if (piecesLoaded(n)) {
                        status[n] = READY;
                        Stream.ready++;
                    }
                    break;
                default:
            }
        }
        if (Stream.started && !busy) {
            const next = nearestWanted(sample);
            if (next >= 0) {
                const group = Asset.createGroup();
                for (const path of TrackData.sectionFiles[next]) Asset.addToGroup(group, Asset.ensure(path, null, 0));
                files[next] = group;
                status[next] = FETCHING;
            }
        }
        // the car in a section not ready yet: late (once a section)
        const here = Track.sectionOf(sample);
        if (Stream.started && !reached[here]) {
            reached[here] = true;
            if (status[here] !== READY) Stream.late++;
        }
        publish();
    },

    /** Whether section `n` is ready: placed, and every piece it shows loaded. */
    isReady(n) {
        return status[n] === READY;
    },
};

function load(n) {
    const sectionFiles = TrackData.sectionFiles[n];
    sceneFiles[n] = SceneFile.create(sectionFiles[0]);
    // retain each kit piece's mesh and each texture it brings (shared by path with the
    // models and sprites its scene file creates), so that they are observed loaded
    for (let k = 1; k < sectionFiles.length; k++) {
        const path = sectionFiles[k];
        held.set(path, path.endsWith(".png") ? Texture.create(path) : Mesh.create(path));
    }
    status[n] = LOADING;
}

function piecesLoaded(n) {
    // a section shows the pieces it brings and those of the sections before it in the loop
    for (let k = 0; k < n + 1; k++)
        for (let i = 1; i < TrackData.sectionFiles[k].length; i++)
            if (Resource.getStatus(held.get(TrackData.sectionFiles[k][i])) === ResourceStatus.PENDING) return false;
    return true;
}

/** The waiting section nearest ahead of `sample` within LOOKAHEAD m (its own first), or -1. */
function nearestWanted(sample) {
    const samples = Track.xs.length;
    const here = Track.sectionOf(sample);
    let best = -1, bestAhead = LOOKAHEAD;
    for (let n = 0; n < count; n++) {
        if (status[n] !== WAITING) continue;
        const ahead = n === here ? 0 : ((TrackData.sectionStarts[n] - sample + samples) % samples) * Track.STEP;
        if (ahead <= bestAhead) {
            best = n;
            bestAhead = ahead;
        }
    }
    return best;
}

function publish() {
    Probe.setValue("racer.stream_ready", Stream.ready);
    Probe.setValue("racer.stream_pending", count - Stream.ready);
    Probe.setValue("racer.stream_late", Stream.late);
}
