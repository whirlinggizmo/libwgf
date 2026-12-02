import helix.box2d.*;
import helix.box2d.Box2D.*;

/** The pile rows of tools/bench/physics2d/main.c on helix-box2d alone, for tools/bench/measure_physics2d.py
	--references: the same bin and crates, Box2D's units the same (32 a meter, in pixels, y down), stepped
	as libwgf steps it (a sixtieth of a second, 4 substeps), each step's body and contact events read, as a
	game drawing them would. A step's time runs from before b2World_Step to after the events are read.
	Prints "bench_physics2d: pile-N count=N ns=.. ms=.. settled=..", ns a crate a step, until every crate
	is asleep (settled, the step it was; measured to 600 steps if not). */
class Main {
	static inline var COLUMNS = 64;
	static inline var ROWS = 20;
	static inline var CELL = 32.0;
	static inline var CRATE = 28.0;
	static inline var GRAVITY = 1400.0;
	static inline var MEASURED = 600;

	static function main():Void {
		var count = Std.parseInt(Sys.args()[0]);
		Box2D.loadAsync(() -> {
			b2SetLengthUnitsPerMeter(32);
			var worldDef = b2DefaultWorldDef();
			worldDef.gravity = new B2Vec2(0, GRAVITY);
			var world = b2CreateWorld(worldDef);
			var left = -COLUMNS * CELL / 2, top = -ROWS * CELL / 2;
			var density = 1 / (32.0 * 32.0); // a kilogram a square meter, as libwgf's
			function wall(c0:Int, c1:Int, r:Int) {
				var def = b2DefaultBodyDef();
				def.position = new B2Vec2(left + (c0 + (c1 - c0 + 1) / 2) * CELL, top + (r + 0.5) * CELL);
				var shape = b2DefaultShapeDef();
				shape.density = density;
				b2CreatePolygonShape(b2CreateBody(world, def), shape, b2MakeBox((c1 - c0 + 1) * CELL / 2, CELL / 2));
			}
			wall(0, COLUMNS - 1, 0);
			wall(0, COLUMNS - 1, ROWS - 1);
			for (r in 1...ROWS - 1) {
				wall(0, 0, r);
				wall(COLUMNS - 1, COLUMNS - 1, r);
			}
			var across = 56;
			for (i in 0...count) {
				var column = i % across, row = Std.int(i / across);
				var def = b2DefaultBodyDef();
				def.type = b2_dynamicBody;
				def.position = new B2Vec2(left + 2 * CELL + column * (CRATE + 4) + (row % 2) * 8,
					-top - 1.5 * CELL - row * (CRATE + 3));
				def.rotation = b2MakeRot(((i * 7919) % 401 - 200) / 1000);
				var shape = b2DefaultShapeDef();
				shape.density = density;
				shape.enableSensorEvents = true;
				b2CreatePolygonShape(b2CreateBody(world, def), shape, b2MakeBox(CRATE / 2, CRATE / 2));
			}
			var bodyEvents = new B2BodyEvents(), contactEvents = new B2ContactEvents();
			var cost = 0.0, steps = 0, settled = 0;
			for (step in 1...MEASURED + 1) {
				var began = haxe.Timer.stamp();
				b2World_Step(world, 1 / 60, 4);
				b2World_GetBodyEvents(world, bodyEvents);
				b2World_GetContactEvents(world, contactEvents);
				cost += haxe.Timer.stamp() - began;
				steps++;
				if (b2World_GetAwakeBodyCount(world) == 0) {
					settled = step;
					break;
				}
			}
			Sys.println('bench_physics2d: pile-$count count=$count ns=${Math.round(cost / steps / count * 1e11) / 100} '
				+ 'ms=${Math.round(cost / steps * 1e7) / 1e4} settled=$settled');
			b2DestroyWorld(world);
		});
	}
}
