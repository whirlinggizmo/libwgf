import wgf.*;

/**
	A game made for landscape that pauses the right way, in Haxe.

	Pausing: a thing is paused; the game is suspended. `Loop.setSuspended(true)` stops the whole game:
	- The program's tick isn't called; frames still run and draw, so the pause menu works.
	- The robot's animation and the sparks hold where they are, and so does the music.
	- What the menu needs runs on, because it is set not suspendable: its stage (a spinner, turned by
	  its motion component), its fade (a number's tween), and its click (a sound's plays).
	- Code in the frame callback that moves the game moves it by `Loop.getDeltaTime()`, which is 0
	  while suspended, as the camera here does. Nothing catches up on resume.

	Orientation: `Presentation.setOrientation(LANDSCAPE)` asks a phone for the landscape lock. Where
	there is none (iOS, or outside fullscreen), a phone held upright suspends the game just as the
	Pause button does, and libwgf draws a phone turning over the frame. The HUD sits in the safe area
	(`Presentation.getSafeVisible`), clear of a notch, and the UI lays out there by itself.

	Controls:
	- P, or the Pause button: pause or resume.
	- Escape: quit, where quitting means anything (not in a browser).

	Run it with `wgf serve` or `wgf run` from this folder.
**/
class Main {
	static var stage:Stage3d;
	static var camera:Camera3d;
	static var robot:Model;
	static var menu:Stage2d;
	static var spinner:Shape2d;
	static var fade:Tween = 0;
	static var music:Voice;
	static var click:Sound;
	static var started = false;
	static var angle = 0.0;
	static var ticks = 0;
	static var turns = 0;
	// What a suspended frame checks: what held still, and what ran on, since the suspension began.
	static var wasSuspended = false;
	static var heldAt = 0.0;
	static var spunAt = 0.0;
	static var ticksAt = 0;

	static function main() {
		Window.setTitle("libwgf orientation and pause (Haxe)");
		// The design, fitted to any window or page: it grows past 1000 by 560 to the screen's edges.
		Presentation.set(PresentationMode.EXPAND, 1000, 560);
		// Made for landscape: a phone held upright suspends the game, and shows which way to turn.
		Presentation.setOrientation(WindowOrientation.LANDSCAPE);
		Window.setFlags(WindowFlag.MSAA);
		Window.setResizable(true);
		Runtime.run(init, tick, frame, null);
	}

	static function init() {
		Asset.setHost("assets");
		Render.setClearColor(Color.make(24, 26, 34, 255));

		camera = Camera3d.create();
		stage = Stage3d.create();
		stage.setCamera(camera);
		stage.setAmbient(Color.get(ColorStock.WHITE), 0.35);
		final sun = Light.create(LightType.DIRECTIONAL);
		sun.lookAt(-0.4, -1.0, -0.6, 0, 1, 0);
		sun.setIntensity(2.5);
		sun.setShadowCasting(true);
		sun.setShadowDistance(20);
		sun.setParent(stage);
		final plane = Mesh.createPlane(40, 40, 0);
		final ground = Model.create(plane);
		Resource.release(plane);
		final material = Material.create(MaterialShading.PBR);
		material.setVec4("base_color", 0.18, 0.2, 0.24, 1.0);
		material.setFloat("roughness", 0.9);
		ground.setMaterial(-1, material);
		Resource.release(material);
		ground.setParent(stage);

		final mesh = Mesh.create("models/robot.glb");
		robot = Model.create(mesh);
		Resource.release(mesh);
		robot.setParent(stage);

		// Sparks beside the robot: they hold where they are while the game is suspended.
		final sparks = Emitter3d.create();
		sparks.setParent(stage);
		sparks.setPosition(2.2, 0.2, 0);
		sparks.setRate(60);
		sparks.setLife(0.6, 1.2);
		sparks.setVelocity(0, 4, 0, 0.5, 0.3);
		sparks.setGravity(0, -6, 0);
		sparks.setSize(0.12, 0.02, 0.02);
		sparks.setColor(Color.make(255, 210, 90, 255), Color.make(255, 90, 30, 0));
		sparks.setEmitting(true);

		// The pause menu's own stage, not suspendable: its spinner turns while the game is suspended.
		menu = Stage2d.create();
		menu.setSuspendable(false);
		spinner = Shape2d.create();
		spinner.setPolygon([0.0, -40, 12, -12, 40, 0, 12, 12, 0, 40, -12, 12, -40, 0, -12, -12]);
		spinner.setColor(Color.make(120, 180, 255, 255));
		spinner.setParent(menu);
		spinner.addComponent(Component.MOTION);
		(spinner : Motion).setSpin(0, 0, 2);

		// Music: held with the game. The click: its plays not suspendable, heard in the pause menu.
		music = Voice.create(Sound.createStreamed("music/a_hero_is_born.mp3"));
		music.setLoop(true);
		music.setVolume(0.4);
		music.play();
		click = Sound.create("sounds/click_004.ogg");
		click.setSuspendable(false);
	}

	/** The game's own tick: not called while it is suspended. **/
	static function tick() {
		ticks++;
	}

	static function togglePause() {
		Loop.setSuspended(!Loop.isSuspended());
		click.play(0.8, 1, 0);
		if (Loop.isSuspended()) {
			fade = Tween.create(0, 1, 0.25, Easing.QUAD_OUT);
			fade.setSuspendable(false); // a number's tween waits while suspended, unless it isn't suspendable
		}
	}

	static function frame() {
		if (App.canQuit() && Keyboard.isPressed(KeyboardKey.ESCAPE))
			App.quit();
		if (Window.isOrientationChanged())
			turns++;
		if (!started && Resource.getStatus(robot.getMesh()) == ResourceStatus.READY) {
			final dance = robot.findAnimation("Robot_Dance");
			robot.playAnimation(dance >= 0 ? dance : 0, 0);
			started = true;
		}
		if (Keyboard.isPressed(KeyboardKey.P))
			togglePause();

		// Frame code that moves the game moves it by the delta time: 0 while suspended, so the camera
		// stops with the rest, and picks up where it stopped.
		angle += Loop.getDeltaTime() * 0.15;
		final paused = Loop.isSuspended();
		final turned = !Presentation.isOrientationCorrect();
		final suspended = paused || turned;
		camera.setPosition(9 * Math.sin(angle), 4, 9 * Math.cos(angle));
		camera.lookAt(0, 1.8, 0, 0, 1, 0);
		stage.draw();

		// The HUD, in the safe area's corners.
		final safe = Presentation.getSafeVisible();
		final white = Color.get(ColorStock.RAYWHITE), gray = Color.get(ColorStock.LIGHTGRAY);
		Draw.text(0, 'ticks $ticks   turns $turns', safe.x + 12, safe.y + 10, 18, white);
		Draw.text(0, paused ? "paused" : (turned ? "suspended: turn the phone" : "running"), safe.x + 12, safe.y + 34, 16, gray);

		// The menu: its stage, faded in on its tween, under the UI's modal.
		if (paused) {
			final shown = Resource.getStatus(fade) != ResourceStatus.NONE ? fade.getValue() : 1.0;
			final visible = Presentation.getVisible();
			Draw.rectangle(visible.x, visible.y, visible.z, visible.w, Color.make(0, 0, 0, Std.int(120 * shown)));
			spinner.setPosition(safe.x + safe.z / 2, safe.y + safe.w / 2 - 120, 0);
			menu.draw();
		}

		// The UI: laid out in the safe area by itself. The Pause button sits at its top right.
		Ui.begin();
		Ui.beginBox("top", UiDirection.COLUMN);
		Ui.setWidth(UiSizing.GROW, 0);
		Ui.setHeight(UiSizing.GROW, 0);
		Ui.setAlign(UiAlign.END, UiAlign.START);
		if (!paused && Ui.button("pause", "Pause"))
			togglePause();
		Ui.endBox();
		if (paused) {
			Ui.beginModal("paused");
			Ui.label("Paused", 28);
			Ui.label("The robot, the sparks, the music, and the ticks wait.", 16);
			Ui.label("This menu's spinner, fade, and click run on.", 16);
			if (Ui.button("resume", "Resume") || Ui.isModalCancelled())
				togglePause();
			Ui.endModal();
		}
		Ui.end();

		// What a suspended frame shows: the robot's animation held, the menu's spinner turning, no ticks.
		final time = started ? robot.getAnimationTime() : 0.0;
		final spun = (spinner : Actor).getRotation().z;
		if (suspended && !wasSuspended) {
			heldAt = time;
			spunAt = spun;
			ticksAt = ticks;
		}
		wasSuspended = suspended;
		Probe.setValue("robot.loaded", started ? 1 : 0);
		Probe.setValue("loop.suspended", paused ? 1 : 0);
		Probe.setValue("suspended", suspended ? 1 : 0);
		Probe.setValue("robot.still", suspended && time == heldAt ? 1 : 0);
		Probe.setValue("menu.spinning", suspended && spun != spunAt ? 1 : 0);
		Probe.setValue("ticks.suspended", suspended ? ticks - ticksAt : 0);
		Probe.setValue("window.turns", turns);
	}
}
