// The binding's declarations, checked by TypeScript (tsc --noEmit --strict; tools/
// check_js_binding.py): what an application should be able to write compiles, and each line
// marked as an expected error is a mistake the types must catch. Checked, never run.
import * as wgf from '../wgf.js';
import { Actor, ActorDestroy, ActorHandle, App, Vec3, Behavior, Color, Draw, Handle, Log, Prefab, Resource, Rng, SceneFile, Texture, Sprite, World, Presentation,
    KeyboardKey, Keyboard, getHeldObjectCount } from '../wgf-typed.js';

export function frame(): void {
    // handles are typed by kind: a texture is not an actor, and 0 is none of any kind
    const texture: wgf.wgf_texture_t = wgf.wgf_texture_create('sprites/logo.png');
    const sprite: wgf.wgf_actor_t = wgf.wgf_sprite_create(texture);
    const moved: boolean = wgf.wgf_actor_set_position(sprite, 1, 2, 3);
    const parentless: wgf.wgf_actor_t = wgf.wgf_actor_create();
    const kind: string = wgf.wgf_handle_get_kind_name(sprite);

    // a vector comes back as an object, or into one the caller retains, or into an array
    const where: wgf.wgf_vec3_t = wgf.wgf_actor_get_position(sprite);
    const kept = { x: 0, y: 0, z: 0 };
    const again: wgf.wgf_vec3_t = wgf.wgf_actor_get_position(sprite, kept);
    const flat: Float32Array = wgf.wgf_actor_get_position(sprite, new Float32Array(3));
    const sum: number = where.x + again.y + flat[2];

    // array calls accept arrays or typed arrays, and fill the ones C writes
    const found = [parentless];
    const filled: number = wgf.wgf_actor_find_with_component(wgf.WGF_COMPONENT_MOTION, found);
    const points = new Float32Array(6);
    const set: boolean = wgf.wgf_shape2d_set_polygon(wgf.wgf_shape2d_create(), [0, 0, 10, 0, 10, 10]);
    const read: number = wgf.wgf_shape2d_get_points(wgf.wgf_shape2d_create(), points);

    // enums are their values; a color is a number
    const status: wgf.wgf_resource_status_t = wgf.wgf_resource_get_status(texture);
    const ready: boolean = status === wgf.WGF_RESOURCE_STATUS_READY;
    wgf.wgf_render_set_clear_color(wgf.wgf_color_get(wgf.WGF_COLOR_STOCK_RAYWHITE));
    const bytes: Uint8Array = wgf.wgf_fs_task_get_data(wgf.wgf_fs_read('save.txt'));

    // @ts-expect-error a texture is not an actor
    wgf.wgf_actor_set_position(texture, 1, 2, 3);
    // @ts-expect-error a plain number is not a handle (only 0, none, is)
    wgf.wgf_actor_set_position(42, 1, 2, 3);
    // @ts-expect-error a string is not a handle
    wgf.wgf_actor_set_position('sprite', 1, 2, 3);
    // @ts-expect-error too few arguments
    wgf.wgf_actor_set_position(sprite, 1, 2);
    // @ts-expect-error 42 is not a wgf_resource_status_t
    const wrong: wgf.wgf_resource_status_t = 42;
    // @ts-expect-error a vector doesn't have a w
    where.w;
    // @ts-expect-error an array of strings is not one of actors
    wgf.wgf_actor_find_with_component(wgf.WGF_COMPONENT_MOTION, ['a']);

    void [moved, kind, sum, filled, set, read, ready, bytes, wrong];
}

// the run accepts JS functions, any of them null
const running: boolean = wgf.wgf_app_run(null, null, frame, null);
void running;
// App.run declared in the typed layer itself, not by the raw one's name
const runningTyped: boolean = App.run(null, null, frame, null);
void runningTyped;
// @ts-expect-error a callback is a function, not a number
App.run(null, null, 1, null);

// the typed layer: an object for each handle, its calls its methods, a create a static
export function typed(): void {
    const texture: Texture | null = Texture.create('sprites/logo.png');
    const width: number = texture ? texture.getWidth() : 0;
    const sprite = Sprite.create(texture);
    if (!sprite) return;
    const moved: boolean = sprite.setPosition(1, 2, 3);
    const tinted: boolean = sprite.setTint(Color.RED);
    const alive: boolean = sprite.isAlive();
    const number: wgf.wgf_actor_t = sprite.handle;
    const named: ActorHandle = sprite.handle;  // the layer's name for the same type
    void named;
    const again: Actor | null = Actor.from(number);
    const anyKind: Handle | null = Handle.from(number);
    const asSprite: Sprite | null = again instanceof Sprite ? again : null;
    // a component is a facet: an object of its calls, reached from the actor
    const circled: boolean = sprite.collider.setRadius(8);
    const owner: Actor = sprite.collider.actor;
    sprite.motion.setVelocity(1, 0, 0);
    const sceneFile = SceneFile.create('scenes/field.scene');
    if (!sceneFile) return;
    const rock: Prefab | null = sceneFile.findPrefab('rock');
    const spawned: Actor | null = rock ? rock.spawnAt(sprite, 1, 2, 0, 0.5) : null;
    const once: Actor | null = sceneFile.spawnPrefab('rock', sprite);
    const placed: Actor | null = sceneFile.spawnPrefab('rock', null, 1, 2, 0, 0.5);
    const found: number[] = [0, 0, 0];
    const filled: number = Actor.findWithBehavior('Rock', found);
    const first: Actor | null = Actor.from(found[0]);
    const events: number = World.popEvents(new Int32Array(64));
    Presentation.setBarColor(0xff000000);
    const pressed: boolean = Keyboard.isPressed(KeyboardKey.SPACE);
    // an enum's type is the union of its values, declared in the typed layer, the raw one's the same
    const space: KeyboardKey = KeyboardKey.SPACE;
    const rawSpace: wgf.wgf_keyboard_key_t = space;
    // @ts-expect-error a number that isn't one of its values
    const notKey: KeyboardKey = 100000;
    const roll: number = Rng.GLOBAL.nextInt(0, 3);
    const where: Vec3 = sprite.getPosition();
    const into: Float32Array = sprite.getPosition(new Float32Array(3));
    Draw.texture(texture, 0, 0, 16, 16, Color.WHITE);
    Resource.release(texture);
    // a header's constants: a number its literal, a call's constant its result's type
    // the typed layer's own names for a vector and a color
    const red: Color = Color.RED;
    const longest: 2048 = Log.FORMAT_MAX;
    const sameLongest: 2048 = wgf.WGF_LOG_FORMAT_MAX;
    const held: number = getHeldObjectCount();
    // @ts-expect-error a constant is read-only
    Color.RED = 0;
    // @ts-expect-error a handle's number is read-only
    sprite.handle = number;
    // @ts-expect-error an actor is not a prefab
    if (rock) rock.spawn(rock);
    // @ts-expect-error a texture is not an actor
    sprite.setParent(texture);
    // @ts-expect-error a handle's number is not its object
    sprite.setParent(number);
    // @ts-expect-error a sprite's method isn't a plain actor's
    if (spawned) spawned.setTexture(texture);
    // @ts-expect-error a facet is not an actor
    sprite.setParent(sprite.collider);
    // @ts-expect-error the static form is gone
    Actor.setPosition(sprite, 1, 2, 3);
    // @ts-expect-error a facet's methods aren't the actor's own
    sprite.setRadius(8);
    void [width, moved, tinted, alive, asSprite, circled, owner, once, placed, filled, first, events, pressed, roll,
          where, into, red, longest, sameLongest, held, anyKind];
}

// a behavior: a class the run creates for each behavior of its name, and notifies of its actor's events
class Rock extends Behavior {
    hits = 0;
    onTick(dt: number): void { this.hits += dt; this.actor.setPosition(0, 0, 0); }
    onTriggerEnter(other: Actor, layer: number): void { this.hits += layer; other.destroy(ActorDestroy.DESTROY_CHILDREN); }
    onSceneEnter(from: Actor | null): void { if (from) from.isAlive(); }
}
export function behaviors(actor: Actor): void {
    Behavior.register('Rock', Rock);
    Behavior.tag('Bullet');
    const rock: Rock | null = Behavior.of<Rock>(actor, 'Rock');
    const size: number = rock ? rock.getParamNumber('size') : 0;
    const target: Actor | null = rock ? rock.getParamActor('target') : null;
    const on: Actor | undefined = rock?.actor;
    const live: number = Behavior.count() + Behavior.all(actor).length;
    // @ts-expect-error a class that isn't a behavior
    Behavior.register('Date', Date);
    // @ts-expect-error a behavior's actor is read only
    if (rock) rock.actor = actor;
    void [size, target, on, live];
}
