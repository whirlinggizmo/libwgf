// The trim step's check under node (tools/check_js_binding.py): node check.mjs <dir>, where <dir>
// holds main.js's typed layer and raw binding trimmed as a release export trims them. Each member
// main.js reaches is there, and each it doesn't is left out. Exits 1 naming each that isn't so.
import { pathToFileURL } from "node:url";
import { resolve } from "node:path";

const layer = await import(pathToFileURL(resolve(process.argv[2], "wgf-typed.js")).href);
const { Actor, App, Collider, Color, Draw, Keyboard, KeyboardKey, Sprite, Texture } = layer;
const getter = (type, name) => type && Object.getOwnPropertyDescriptor(type.prototype, name)?.get;
const kept = {
    "Sprite.create": Sprite?.create,
    "Texture.create": Texture?.create,
    "actor.setPosition": Actor?.prototype.setPosition,
    "actor.setRotation (a behavior's)": Actor?.prototype.setRotation,
    "actor.collider": getter(Actor, "collider"),
    "collider.setRadius": Collider?.prototype.setRadius,
    "Draw.text": Draw?.text,
    "Color.RED": Color && Object.getOwnPropertyDescriptor(Color, "RED")?.get,
    "KeyboardKey.SPACE": KeyboardKey?.SPACE,
    "Keyboard.isPressed": Keyboard?.isPressed,
    "App.run": App?.run,
    "Behavior": layer.Behavior,
    "Actor.from": Actor?.from,
};
const dropped = {
    "Voice (notes.push names a voice's push, but no voice is reachable)": layer.Voice,
    "actor.find": Actor?.prototype.find,
    "sprite.setTexture": Sprite?.prototype.setTexture,
    "actor.motion": getter(Actor, "motion"),
    "collider.setBox": Collider?.prototype.setBox,
    "Draw.rectangle": Draw?.rectangle,
    "Color.BLUE": Color && Object.getOwnPropertyDescriptor(Color, "BLUE"),
    "KeyboardKey.UP": KeyboardKey?.UP,
    "Texture.createBlank": Texture?.createBlank,
    "Actor.create (Sprite.create is the sprite's own)": Actor && Object.hasOwn(Actor, "create") ? Actor.create : undefined,
};
const problems = [
    ...Object.entries(kept).filter(([, value]) => value === undefined).map(([name]) => `lost ${name}`),
    ...Object.entries(dropped).filter(([, value]) => value !== undefined).map(([name]) => `retained ${name}`),
];
for (const problem of problems) console.log(`trim: ${problem}`);
process.exit(problems.length ? 1 : 0);
