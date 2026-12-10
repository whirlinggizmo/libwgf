// An application the trim step reads (tools/check_js_binding.py): what of the typed layer a
// release export retains for it, and what it leaves out. Never run; check.mjs states each.
import { App, Behavior, Color, Draw, Keyboard, KeyboardKey, Sprite, Texture, attach } from "./wgf-typed.js";

class Spin extends Behavior {
    onTick(dt) { this.actor.setRotation(0, 0, dt); }
}
Behavior.register("Spin", Spin);

const notes = [];
let ship = null;

function init() {
    ship = Sprite.create(Texture.create("ship.png"));
    ship.setPosition(1, 2, 0);
    ship.collider.setRadius(8);
    notes.push("made");
}

function frame() {
    if (Keyboard.isPressed(KeyboardKey.SPACE)) Draw.text(null, notes.join(", "), 0, 0, 16, Color.RED);
}

export function start(host) {
    attach(host);
    App.run(init, null, frame, null);
}
