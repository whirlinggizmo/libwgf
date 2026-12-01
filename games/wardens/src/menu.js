// The menus' widgets, drawn in immediate mode from the UI art in assets/ui/: panels and
// buttons as nine-slices (`panel.png`, margins 16; `button.png`, four 190 by 49 states each
// sliced alone, margins 14), so their corners never stretch. Each frame a screen lays out its
// widgets in order. One of them has the focus, moved by the arrow keys or a pad's d-pad, and
// taken by the pointer (a finger's tap is the pointer too: libwgf's touch drives the mouse).
// A widget is chosen by a click, a tap, Enter or Space, or a pad's south button.
import { Color, ColorStock, Draw, Font, Gamepad, GamepadButton, Keyboard, KeyboardKey, Mouse, MouseButton, TextHalign,
    TextValign } from "./wgf-typed.js";
import { Assets } from "./assets.js";

const BUTTON_W = 190;
const BUTTON_H = 49;
const BUTTON_MARGIN = 14;
const PANEL_MARGIN = 16;

let count = 0; // widgets laid out this frame
let lastCount = 0;
let screen = -1; // which screen: the focus starts again on a new one
let dragging = -1; // the slider held by the pointer
let mouseX = 0;
let mouseY = 0;
let confirm = false;
let clicked = false;
let mouseDown = false;
let pointerMoved = false;

const mouse = { x: 0, y: 0 };
const delta = { x: 0, y: 0 };
const measure = { x: 0, y: 0 };

function inside(x, y, w, h) {
    return mouseX >= x && mouseX < x + w && mouseY >= y && mouseY < y + h;
}

/** The next widget's index; the pointer moving over it receives the focus. */
function next(x, y, w, h) {
    const index = count++;
    if (inside(x, y, w, h) && (pointerMoved || clicked)) Menu.focus = index;
    return index;
}

export const Menu = {
    NORMAL: 0,
    FOCUSED: 1,
    PRESSED: 2,
    DISABLED: 3,

    focus: 0,
    white: 0,
    dark: 0,
    light: 0,

    /** A frame's menu: `id` names the screen, `across` lays its focus out left to right (the cards). */
    begin(id, across) {
        Menu.white = Color.get(ColorStock.WHITE);
        Menu.dark = Color.make(60, 40, 25, 255);
        Menu.light = Color.make(250, 240, 220, 255);
        if (id !== screen) {
            screen = id;
            Menu.focus = 0;
            dragging = -1;
        }
        lastCount = count;
        count = 0;
        Mouse.getPosition(mouse);
        Mouse.getDelta(delta);
        pointerMoved = delta.x !== 0 || delta.y !== 0;
        mouseX = mouse.x;
        mouseY = mouse.y;
        clicked = Mouse.isPressed(MouseButton.LEFT);
        mouseDown = Mouse.isDown(MouseButton.LEFT);
        if (!mouseDown) dragging = -1;
        const back = across ? KeyboardKey.LEFT : KeyboardKey.UP;
        const forward = across ? KeyboardKey.RIGHT : KeyboardKey.DOWN;
        if (lastCount > 0) {
            if (Keyboard.isPressed(back) || Menu.padPressed(across ? GamepadButton.DPAD_LEFT : GamepadButton.DPAD_UP))
                Menu.focus = (Menu.focus + lastCount - 1) % lastCount;
            if (Keyboard.isPressed(forward) || Menu.padPressed(across ? GamepadButton.DPAD_RIGHT : GamepadButton.DPAD_DOWN))
                Menu.focus = (Menu.focus + 1) % lastCount;
        }
        confirm = Keyboard.isPressed(KeyboardKey.ENTER) || Keyboard.isPressed(KeyboardKey.SPACE)
            || Menu.padPressed(GamepadButton.SOUTH);
    },

    padPressed(button) {
        for (let pad = 0; pad < 4; pad++)
            if (Gamepad.isPressed(pad, button)) return true;
        return false;
    },

    panel(x, y, w, h) {
        Draw.textureNineSlice(Assets.panel, 0, 0, 100, 100, PANEL_MARGIN, PANEL_MARGIN, PANEL_MARGIN, PANEL_MARGIN, x, y, w, h,
            Menu.white);
    },

    /** A button drawn in `state`, its text on it. */
    drawButton(text, x, y, w, h, state, size = 24) {
        // the pressed art is 45 rows of its cell, drawn 4 lower (Kenney's pressed button sits lower)
        const rows = state === Menu.PRESSED ? 45 : BUTTON_H;
        const top = state === Menu.PRESSED ? 4.0 : 0.0;
        Draw.textureNineSlice(Assets.button, 0, state * BUTTON_H, BUTTON_W, rows, BUTTON_MARGIN, BUTTON_MARGIN, BUTTON_MARGIN,
            BUTTON_MARGIN, x, y + top, w, h - top, Menu.white);
        const color = state === Menu.FOCUSED ? Menu.dark : state === Menu.DISABLED ? Color.make(150, 150, 150, 255) : Menu.light;
        Draw.textAligned(Assets.font, text, x + w / 2, y + top + (h - top) / 2, size, color, TextHalign.CENTER, TextValign.MIDDLE);
    },

    /** A button: true the frame it is chosen. */
    button(text, x, y, w, h, enabled = true) {
        const index = next(x, y, w, h);
        const over = inside(x, y, w, h);
        const state = !enabled ? Menu.DISABLED : over && mouseDown ? Menu.PRESSED : Menu.focus === index ? Menu.FOCUSED : Menu.NORMAL;
        Menu.drawButton(text, x, y, w, h, state);
        if (!enabled) return false;
        return (clicked && over) || (confirm && Menu.focus === index);
    },

    /** A slider from 0 to 1, dragged, tapped, or moved by left and right while it has the focus; the value after. */
    slider(label, value, x, y, w, h) {
        const index = next(x, y, w, h);
        const trackX = x + 24, trackW = w - 48;
        if (clicked && inside(x, y, w, h)) dragging = index;
        if (dragging === index && mouseDown) value = (mouseX - trackX) / trackW;
        if (Menu.focus === index) {
            if (Keyboard.isPressed(KeyboardKey.LEFT) || Keyboard.isRepeated(KeyboardKey.LEFT) || Menu.padPressed(GamepadButton.DPAD_LEFT))
                value -= 0.05;
            if (Keyboard.isPressed(KeyboardKey.RIGHT) || Keyboard.isRepeated(KeyboardKey.RIGHT)
                || Menu.padPressed(GamepadButton.DPAD_RIGHT))
                value += 0.05;
        }
        value = Math.round(Math.max(0, Math.min(1, value)) * 100) / 100;
        const state = Menu.focus === index ? Menu.FOCUSED : Menu.NORMAL;
        Draw.textAligned(Assets.font, `${label} ${Math.trunc(Math.round(value * 100))}%`, x + w / 2, y, 22,
            state === Menu.FOCUSED ? Menu.light : Color.make(230, 215, 190, 255), TextHalign.CENTER, TextValign.TOP);
        const barY = y + 34, barH = 16.0;
        Draw.rectangleRounded(trackX, barY, trackW, barH, 8, 0, Color.make(40, 26, 16, 255));
        Draw.rectangleRounded(trackX, barY, trackW * value, barH, 8, 0, Color.make(230, 180, 90, 255));
        const knobX = trackX + trackW * value;
        const knob = 30.0;
        Menu.drawButton("", knobX - knob / 2, barY + barH / 2 - knob / 2, knob, knob, state);
        return value;
    },

    /** A level-up card: a panel with its icon, name and text; true the frame it is picked. */
    card(card, x, y, w, h) {
        const index = next(x, y, w, h);
        const over = inside(x, y, w, h);
        const focused = Menu.focus === index;
        const lift = focused ? -10.0 : 0.0;
        Menu.panel(x, y + lift, w, h);
        if (focused)
            Draw.textureNineSlice(Assets.button, 0, Menu.FOCUSED * BUTTON_H, BUTTON_W, BUTTON_H, BUTTON_MARGIN, BUTTON_MARGIN,
                BUTTON_MARGIN, BUTTON_MARGIN, x + 14, y + lift + h - 64, w - 28, 50, Menu.white);
        Menu.icon(card.icon, x + w / 2 - 48, y + lift + 28, 96);
        Draw.textAligned(Assets.font, card.name, x + w / 2, y + lift + 142, 24, Menu.dark, TextHalign.CENTER, TextValign.TOP);
        Menu.wrapped(card.text, x + 24, y + lift + 184, w - 48, 18, Color.make(70, 50, 35, 255));
        if (focused)
            Draw.textAligned(Assets.font, "Pick", x + w / 2, y + lift + h - 39, 22, Menu.dark, TextHalign.CENTER, TextValign.MIDDLE);
        return (clicked && over) || (confirm && focused);
    },

    /** Icon `index` of icons.png (48 by 48, 8 a row), drawn `size` across. */
    icon(index, x, y, size, tint = -1) {
        Draw.textureRegion(Assets.icons, (index % 8) * 48, Math.trunc(index / 8) * 48, 48, 48, x, y, size, size,
            tint === -1 ? Color.get(ColorStock.WHITE) : tint);
    },

    /** Text broken into lines no wider than `w`, centered. */
    wrapped(text, x, y, w, size, color) {
        const words = text.split(" ");
        let line = "";
        let lineY = y;
        for (const word of words) {
            const tryLine = line === "" ? word : `${line} ${word}`;
            Font.measure(Assets.font, tryLine, size, measure);
            if (measure.x > w && line !== "") {
                Draw.textAligned(Assets.font, line, x + w / 2, lineY, size, color, TextHalign.CENTER, TextValign.TOP);
                lineY += size * 1.35;
                line = word;
            } else {
                line = tryLine;
            }
        }
        if (line !== "") Draw.textAligned(Assets.font, line, x + w / 2, lineY, size, color, TextHalign.CENTER, TextValign.TOP);
    },

    /** Text with a dark shadow under it, for the HUD over the world. */
    shadowed(text, x, y, size, color, h, v) {
        Draw.textAligned(Assets.font, text, x + 2, y + 2, size, Color.make(0, 0, 0, 180), h, v);
        Draw.textAligned(Assets.font, text, x, y, size, color, h, v);
    },

    clock(seconds) {
        const s = Math.trunc(seconds);
        const m = Math.trunc(s / 60);
        const r = s % 60;
        return `${m}:${r < 10 ? "0" : ""}${r}`;
    },
};
