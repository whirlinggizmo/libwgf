// Every file the game uses, requested once at the start and retained for the run, so a part put
// on, an enemy created, or a sound played later finds its file already loaded. The loading
// screen waits for all of them (`progress`).
import { Font, Mesh, Resource, ResourceStatus, Shader, Sound, Texture } from "./wgf-typed.js";

const all = [];

function keep(handle) {
    all.push(handle);
    return handle;
}

export const Assets = {
    /** The ten outfits, in icons.txt's order (its outfit icons are 5 to 14). */
    OUTFITS: ["Adventurer", "Casual", "Formal", "Medieval", "Punk", "SciFi", "Soldier", "Suit", "Witch", "Worker"],
    SLOTS: ["Head", "Body", "Legs", "Feet"],
    ADVENTURER: 0,

    /** parts[outfit][slot]: each a glTF file of one part on the shared skeleton. */
    parts: [],
    /** Animations.glb: the 24 clips every part plays, no meshes. */
    clips: null,
    sword: null,
    gun: null,

    wall: null,
    pillar: null,
    props: [],

    panel: null,
    button: null,
    icons: null,
    font: null,

    ringShader: null,
    warningShader: null,
    flashShader: null,

    slash: null,
    shot: null,
    hit: null,
    gem: null,
    level: null,
    music: null,

    load() {
        for (let o = 0; o < Assets.OUTFITS.length; o++) {
            const row = [];
            for (let s = 0; s < Assets.SLOTS.length; s++)
                row.push(keep(Mesh.create(`characters/${Assets.OUTFITS[o]}_${Assets.SLOTS[s]}.glb`)));
            Assets.parts.push(row);
        }
        Assets.clips = keep(Mesh.create("characters/Animations.glb"));
        Assets.sword = keep(Mesh.create("characters/Sword.glb"));
        Assets.gun = keep(Mesh.create("characters/Gun.glb"));
        Assets.wall = keep(Mesh.create("models/wall.glb"));
        Assets.pillar = keep(Mesh.create("models/pillar.glb"));
        Assets.props = ["barrel", "crates", "keg", "box", "chest"].map((name) => keep(Mesh.create(`models/${name}.glb`)));
        Assets.panel = keep(Texture.create("ui/panel.png"));
        Assets.button = keep(Texture.create("ui/button.png"));
        Assets.icons = keep(Texture.create("ui/icons.png"));
        Assets.font = keep(Font.create("ui/font.ttf"));
        Assets.ringShader = keep(Shader.create("shaders/ring.wgfshader"));
        Assets.warningShader = keep(Shader.create("shaders/warning.wgfshader"));
        Assets.flashShader = keep(Shader.create("shaders/flash.wgfshader"));
        Assets.slash = keep(Sound.create("sound/slash.wav"));
        Assets.shot = keep(Sound.create("sound/shot.wav"));
        Assets.hit = keep(Sound.create("sound/hit.wav"));
        Assets.gem = keep(Sound.create("sound/gem.wav"));
        Assets.level = keep(Sound.create("sound/level.wav"));
        Assets.music = keep(Sound.createStreamed("sound/music.ogg"));
        Assets.gem.setPolyphony(16);
        Assets.slash.setPolyphony(4);
        Assets.shot.setPolyphony(8);
    },

    /** How much has loaded, 0 to 1: a file that failed counts as done (libwgf has logged it, and draws a placeholder). */
    progress() {
        let done = 0;
        for (const h of all)
            if (Resource.getStatus(h) !== ResourceStatus.PENDING) done++;
        return all.length === 0 ? 0 : done / all.length;
    },

    partName(outfit, slot) {
        return `${Assets.OUTFITS[outfit]} ${Assets.SLOTS[slot]}`;
    },
};
