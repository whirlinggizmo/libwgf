// Scenes and tweens, in JavaScript: a title, a play scene, and a pause scene over play.
//
// This is the C example ecs-scenes, through the JS binding's
// typed layer. The scenes are a stack (Scene). Each scene is an actor with a behavior on it
// (scenes.js: Title, Play, Pause), which builds its own 2D layer and hears when its scene
// comes to the top or leaves it. Tweens (Tween) move, turn, scale, and count, each on its own
// easing.
//
// - Enter, or a click or tap: from the title to play, through an iris.
// - P: pause, and resume. The pause scene opens at once, over play, and freezes it.
// - Escape: back to the title, through a fade. On the title, Escape quits, where quitting
//   means anything (not in a browser).
import createWgfHost from "./wgf-host.js";
import {
    Actor, App, Behavior, Color, ColorStock, Easing, Keyboard, KeyboardKey, Mouse, MouseButton,
    Presentation, PresentationMode, Probe, Render, Scene, Stage, Transition, Tween, Window,
    WindowFlag, attach,
} from "./wgf-typed.js";
import { HEIGHT, Pause, Play, Title, WIDTH } from "./scenes.js";

const host = await createWgfHost({
    canvas: document.getElementById("canvas"),
    // libwgf logs every level to stderr: only its errors are the console's
    printErr: (text) => (/^\[(ERROR|FATAL)/.test(text) ? console.error : console.log)(text),
    // an autopilot run (tools/check_js_binding.py's), when one was passed to the page
    ...(typeof globalThis.wgfAutopilot === "string" ? { wgfAutopilot: globalThis.wgfAutopilot } : {}),
});
attach(host);

let title = 0, play = 0, pause = 0;

function init() {
    Render.setClearColor(Color.get(ColorStock.BLACK));
    Behavior.register("Title", Title);
    Behavior.register("Play", Play);
    Behavior.register("Pause", Pause);
    title = makeScene("Title");
    play = makeScene("Play");
    pause = makeScene("Pause");
    Scene.setOpaque(pause, false); // play shows through it

    Stage.setTransitionColor(Color.make(12, 12, 20, 255));
    Stage.setTransitionEase(Easing.CUBIC_IN_OUT);
    Stage.pushScene(title); // a transition isn't set yet, so this happens at once
}

// A scene with the behavior `name` on it, which fills it.
function makeScene(name) {
    const scene = Scene.create();
    Actor.addBehavior(scene, name);
    return scene;
}

function frame() {
    if (!Stage.isChanging()) handleInput(); // a change is refused while one runs anyway
    Stage.draw();
    publishProbes();
}

// The numbers the autopilot checks (smoke.autopilot). They are set here, not in a behavior,
// as play's behavior doesn't get an onFrame while it is frozen.
const frozenAt = { y: 0, charge: 0, was: false };
const at = { x: 0, y: 0, z: 0 };

function publishProbes() {
    const top = Stage.getTopScene();
    Probe.setValue("scenes.current", top === title ? 0 : top === play ? 1 : top === pause ? 2 : -1);
    const game = Behavior.of(play, "Play");
    if (game === null) return; // created at the run's first poll of the ecs's events
    // While play is frozen, how far its ball and its meter moved since: it should stay 0.
    const y = Actor.getPosition(game.ball, at).y, charge = Tween.getValue(game.charge);
    const frozen = Actor.isPausedInTree(play);
    if (frozen && !frozenAt.was) Object.assign(frozenAt, { y, charge });
    frozenAt.was = frozen;
    Probe.setValue("scenes.charge", charge);
    Probe.setValue("scenes.paused", frozen ? 1 : 0);
    Probe.setValue("scenes.drift", frozen ? Math.abs(y - frozenAt.y) + Math.abs(charge - frozenAt.charge) : 0);
}

function handleInput() {
    const top = Stage.getTopScene();
    if (top === title) {
        if (Keyboard.isPressed(KeyboardKey.ENTER) || Mouse.isPressed(MouseButton.LEFT)) {
            Stage.setTransition(Transition.IRIS, 0.8);
            Stage.replaceScene(play);
        } else if (App.canQuit() && Keyboard.isPressed(KeyboardKey.ESCAPE)) {
            App.quit();
        }
    } else if (Keyboard.isPressed(KeyboardKey.P)) {
        Stage.setTransition(Transition.NONE, 0); // a pause opens and closes at once
        if (top === play) Stage.pushScene(pause);
        else Stage.popScene();
    } else if (Keyboard.isPressed(KeyboardKey.ESCAPE)) {
        if (top === pause) {
            Stage.setTransition(Transition.NONE, 0);
            Stage.popScene(); // at once, so the replace below is not refused
        }
        Stage.setTransition(Transition.FADE, 0.6);
        Stage.replaceScene(title);
    }
}

Window.setTitle("libwgf scenes (JS)");
// The design size, fitted to any window or page. A desktop window opens at this size.
Presentation.set(PresentationMode.FIT, WIDTH, HEIGHT);
Window.setFlags(WindowFlag.MSAA);
App.run(init, null, frame, null);
