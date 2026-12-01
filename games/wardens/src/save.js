// The best time survived and the volume, stored between runs in `user:wardens.save` (natively
// under the user's data directory, by the application's identity; on the web in the browser's
// store), as two lines of text: `best=<seconds>` and `volume=<0 to 1>`.
import { Fs, FsTask, FsTaskStatus } from "./wgf-typed.js";

const PATH = "user:wardens.save";

let reading = 0;
const writing = [];

function parse(text) {
    for (const line of text.split("\n")) {
        const eq = line.indexOf("=");
        if (eq < 0) continue;
        const value = parseFloat(line.substring(eq + 1).trim());
        if (Number.isNaN(value)) continue;
        switch (line.substring(0, eq).trim()) {
            case "best":
                Save.best = Math.max(0, value);
                break;
            case "volume":
                Save.volume = Math.min(1, Math.max(0, value));
                break;
        }
    }
}

export const Save = {
    best: 0,
    volume: 0.8,
    /** Read, or found missing: what was saved is known. */
    loaded: false,

    load() {
        reading = Fs.read(PATH);
    },

    /** Once a frame: a read that has finished is taken in, writes that have finished are released. */
    update() {
        if (reading !== 0) {
            const status = FsTask.getStatus(reading);
            if (status !== FsTaskStatus.PENDING) {
                if (status === FsTaskStatus.DONE) parse(FsTask.getText(reading));
                FsTask.destroy(reading);
                reading = 0;
                Save.loaded = true;
            }
        }
        let i = writing.length;
        while (i-- > 0) {
            if (FsTask.getStatus(writing[i]) !== FsTaskStatus.PENDING) {
                FsTask.destroy(writing[i]);
                writing.splice(i, 1);
            }
        }
    },

    write() {
        const text = `best=${Save.best}\nvolume=${Save.volume}\n`;
        const task = Fs.write(PATH, new TextEncoder().encode(text));
        if (task !== 0) writing.push(task);
    },
};
