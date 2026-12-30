#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_asset.h"
#include "wgf_body3d.h"
#include "wgf_core_resource_priv.h"
#include "wgf_component.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_priv.h"
#include "wgf_fs.h"
#include "wgf_log.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_physics3d.h"
#include "wgf_resource.h"
#include "wgf_scene_file.h"
#include "wgf_layer3d.h"
#include "wgf_time.h"
#include "wgf_vehicle.h"
#include "wgf_world.h"
#include "wgf_gfx_enable_priv.h"
#include "wgf_physics3d_enable_priv.h"

/* Physics, headless: refused before it starts; a ball falling onto a floor and coming to
 * rest, its actor set where the world placed it; a sensor notifying both of an overlap; a body
 * placed somewhere new by the application; a kinematic body pushing a dynamic one; a car on four
 * wheels driven, steered, its wheels' actors moved, and reset; a scene file's body and vehicle
 * lines; the dump writing them back; and a mesh body of a glTF file's nodes. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static void step(int ticks)
{
    while (ticks-- > 0) {
        wgf_core_priv_part_tick_begin();
        wgf_core_priv_part_tick(1.0f / 60.0f);
    }
}

static wgf_actor_t put(wgf_actor_t parent, float x, float y, float z)
{
    const wgf_actor_t actor = wgf_actor_create();
    wgf_actor_set_parent(actor, parent);
    wgf_actor_set_position(actor, x, y, z);
    return actor;
}

/* The events since the last take: whether a trigger enter of `a` by `b` is among them. */
static int events[4 * 256];
static int event_count;

static void take(void)
{
    event_count = wgf_world_pop_events(events, 4 * 256) / 4;
}

static bool told(wgf_world_event_t event, wgf_actor_t a, wgf_actor_t b)
{
    int i;
    for (i = 0; i < event_count; i++) {
        if (events[4 * i] == (int)event && events[4 * i + 1] == (int)a && events[4 * i + 2] == (int)b) return true;
    }
    return false;
}

static void write_file(const char *path, const char *text)
{
    const wgf_fs_task_t task = wgf_fs_write_text(path, text);
    int i;
    for (i = 0; i < 1000 && wgf_fs_task_get_status(task) == WGF_FS_TASK_STATUS_PENDING; i++) wgf_core_priv_update();
    wgf_fs_task_destroy(task);
}

static wgf_scene_file_t load_scene(const char *path, const char *text)
{
    const double start = wgf_time_get_seconds();
    wgf_scene_file_t file;
    write_file(path, text);
    file = wgf_scene_file_create(path);
    while (wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - start < 30.0)
        wgf_core_priv_update();
    return file;
}

static const char *garage =
    "wgf-scene 2\n"
    "actor car\n"
    "  transform position=0,1,0\n"
    "  body3d type=dynamic shape=box size=1.8,0.6,4 mass=1200 friction=0.9 damping=0.1,0.2 collision_layer=2 "
    "collision_mask=3\n"
    "  vehicle wheels=wheel_fl,wheel_fr,wheel_rl,wheel_rr radius=0.34 width=0.22 suspension=0.3 stiffness=1.6 "
    "damping=0.5 steering=0.5 grip=1.2 engine_torque=420 max_rpm=7000 gears=3.2,2.1,1.5 drive=rear\n"
    "end\n"
    "actor car/wheel_fl\n  transform position=-0.8,-0.2,1.4\nend\n"
    "actor car/wheel_fr\n  transform position=0.8,-0.2,1.4\nend\n"
    "actor car/wheel_rl\n  transform position=-0.8,-0.2,-1.4\nend\n"
    "actor car/wheel_rr\n  transform position=0.8,-0.2,-1.4\nend\n";

static wgf_actor_t body(wgf_actor_t parent, float x, float y, float z, wgf_body3d_type_t type,
                        wgf_body3d_shape_t shape, float sx, float sy, float sz)
{
    const wgf_actor_t actor = put(parent, x, y, z);
    wgf_actor_add_component(actor, WGF_COMPONENT_BODY3D);
    wgf_body3d_set_type(actor, type);
    wgf_body3d_set_shape(actor, shape, sx, sy, sz);
    return actor;
}

static float y_of(wgf_actor_t actor)
{
    return wgf_actor_get_position(actor).y;
}

/* The events so far let go of. */
static void drain(void)
{
    do take();
    while (event_count > 0);
}

static int count_of(wgf_world_event_t event, wgf_actor_t a, wgf_actor_t b)
{
    int i, n = 0;
    for (i = 0; i < event_count; i++) {
        n += events[4 * i] == (int)event && events[4 * i + 1] == (int)a && events[4 * i + 2] == (int)b;
    }
    return n;
}

/* Two crates, one on the other, in a sensor, that come to rest and fall asleep: they touch still,
 * and are in it still, until they are moved. */
static void asleep(wgf_actor_t layer)
{
    const wgf_actor_t level = put(layer, 0, 0, 0);
    const wgf_actor_t floor =
        body(level, 700, -0.5f, 0, WGF_BODY3D_TYPE_STATIC, WGF_BODY3D_SHAPE_BOX, 50, 1, 50);
    const wgf_actor_t gate = body(level, 700, 1, 0, WGF_BODY3D_TYPE_SENSOR, WGF_BODY3D_SHAPE_BOX, 4, 4, 4);
    const wgf_actor_t crate = body(level, 700, 0.6f, 0, WGF_BODY3D_TYPE_DYNAMIC, WGF_BODY3D_SHAPE_BOX, 1, 1, 1);
    const wgf_actor_t top = body(level, 700, 1.7f, 0, WGF_BODY3D_TYPE_DYNAMIC, WGF_BODY3D_SHAPE_BOX, 1, 1, 1);
    wgf_actor_t late;
    drain();
    step(180);
    take();
    expect(wgf_body3d_is_sleeping(crate) && wgf_body3d_is_sleeping(top), "crates asleep");
    expect(count_of(WGF_WORLD_EVENT_TRIGGER_ENTER, gate, crate) == 1 &&
               count_of(WGF_WORLD_EVENT_CONTACT_BEGIN, crate, floor) == 1 &&
               count_of(WGF_WORLD_EVENT_CONTACT_BEGIN, crate, top) >= 1,
           "each began once");
    expect(count_of(WGF_WORLD_EVENT_TRIGGER_EXIT, gate, crate) == 0 &&
               count_of(WGF_WORLD_EVENT_CONTACT_END, crate, floor) == 0,
           "falling asleep ends nothing");
    wgf_body3d_add_impulse(crate, 0, 1, 0); /* woken where it is, and asleep again */
    step(1);
    expect(!wgf_body3d_is_sleeping(crate), "woken");
    step(180);
    take();
    expect(wgf_body3d_is_sleeping(crate) && count_of(WGF_WORLD_EVENT_TRIGGER_EXIT, gate, crate) == 0 &&
               count_of(WGF_WORLD_EVENT_TRIGGER_ENTER, gate, crate) == 0 &&
               count_of(WGF_WORLD_EVENT_CONTACT_END, crate, floor) == 0 &&
               count_of(WGF_WORLD_EVENT_CONTACT_BEGIN, crate, floor) == 0,
           "nor does waking begin anything");
    wgf_actor_set_position(top, 710, 0.5f, 0); /* taken from its sleep to somewhere else */
    step(5);
    take();
    expect(count_of(WGF_WORLD_EVENT_CONTACT_END, crate, top) == 1 &&
               count_of(WGF_WORLD_EVENT_TRIGGER_EXIT, gate, top) == 1 &&
               count_of(WGF_WORLD_EVENT_CONTACT_END, crate, floor) == 0,
           "one moved away in its sleep has left, once");
    step(120);
    late = body(level, 700, 0.5f, 0, WGF_BODY3D_TYPE_SENSOR, WGF_BODY3D_SHAPE_BOX, 2, 2, 2);
    step(5);
    take();
    expect(count_of(WGF_WORLD_EVENT_TRIGGER_ENTER, late, crate) == 1, "a sensor made over one asleep finds it");
    step(120);
    drain();
    wgf_actor_destroy(crate, WGF_ACTOR_DESTROY_CHILDREN);
    step(2);
    take();
    expect(count_of(WGF_WORLD_EVENT_TRIGGER_EXIT, gate, crate) == 1 &&
               count_of(WGF_WORLD_EVENT_CONTACT_END, floor, crate) == 1,
           "one destroyed in its sleep has left, once");
    wgf_actor_destroy(level, WGF_ACTOR_DESTROY_CHILDREN);
    step(2);
}

/* Bodies whose actors are paused and disabled: a paused one stays, solid, its contacts kept, and
 * goes on as it was; a disabled one is out of the world until it is enabled. Vehicles with them. */
static void stopped(wgf_actor_t layer)
{
    const wgf_actor_t level = put(layer, 0, 0, 0);
    const wgf_actor_t floor =
        body(level, 500, -0.5f, 0, WGF_BODY3D_TYPE_STATIC, WGF_BODY3D_SHAPE_BOX, 100, 1, 100);
    wgf_actor_t a, b, gate, lift, hero, car, wheels[4], found[4];
    wgf_vec3_t at;
    float was;
    int i;
    wgf_physics3d_set_gravity(0, -9.81f, 0);

    a = body(level, 480, 15, 0, WGF_BODY3D_TYPE_DYNAMIC, WGF_BODY3D_SHAPE_BOX, 2, 1, 2);
    wgf_body3d_set_mass(a, 10);
    step(20);
    was = wgf_body3d_get_velocity(a).y;
    wgf_actor_set_paused(a, true);
    step(1);
    expect(was < -3.0f && wgf_body3d_get_velocity(a).y == was, "paused: its velocity retained");
    was = y_of(a);
    b = body(level, 480, was + 2, 0, WGF_BODY3D_TYPE_DYNAMIC, WGF_BODY3D_SHAPE_BOX, 1, 1, 1);
    wgf_body3d_set_mass(b, 5000);
    step(120);
    expect(y_of(a) == was && wgf_actor_get_position(a).x == 480.0f, "it stays, struck by a heavy one");
    expect(fabsf(y_of(b) - (was + 1.0f)) < 0.05f, "which rests on it");
    expect(wgf_body3d_add_impulse(a, 10, 0, 0) && wgf_body3d_get_velocity(a).x == 0.0f, "a push waits");
    wgf_actor_set_paused(a, false);
    step(1);
    expect(wgf_body3d_get_velocity(a).y < -2.0f && wgf_body3d_get_velocity(a).x > 0.1f,
           "resumed: falling as it was, and pushed");
    wgf_actor_destroy(b, WGF_ACTOR_DESTROY_CHILDREN);
    step(300);
    expect(fabsf(y_of(a) - 0.5f) < 0.05f, "to the floor");

    drain();
    wgf_actor_set_paused(a, true);
    step(60);
    wgf_actor_set_paused(a, false);
    step(60);
    take();
    expect(!told(WGF_WORLD_EVENT_CONTACT_END, a, floor) && !told(WGF_WORLD_EVENT_CONTACT_BEGIN, a, floor),
           "paused at rest, its contact goes on");
    step(120);

    at = wgf_actor_get_position(a);
    b = body(level, at.x, 1.5f, at.z, WGF_BODY3D_TYPE_DYNAMIC, WGF_BODY3D_SHAPE_BOX, 1, 1, 1);
    step(240);
    expect(wgf_body3d_is_sleeping(b), "asleep on it");
    was = y_of(b);
    wgf_actor_set_enabled(a, false);
    step(60);
    expect(y_of(b) < was - 0.9f, "disabled, what rested on it asleep falls");
    wgf_actor_set_position(a, at.x, 0.5f, at.z + 5);
    wgf_actor_set_enabled(a, true);
    wgf_actor_set_position(b, at.x, 1.5f, at.z + 5);
    step(20);
    drain();
    wgf_actor_set_enabled(a, false);
    step(5);
    take();
    expect(told(WGF_WORLD_EVENT_CONTACT_END, a, b) && told(WGF_WORLD_EVENT_CONTACT_END, a, floor),
           "disabled: its contacts end");
    expect(wgf_physics3d_cast_ray(at.x + 0.8f, 5, at.z + 5, 0, -1, 0, 20, 0x7FFF, found, 4, NULL, 0) == 1 &&
               found[0] == floor,
           "a ray passes it");
    wgf_actor_set_position(a, 470, 8, 0);
    wgf_body3d_set_velocity(a, 0, 3, 0);
    step(10);
    expect(y_of(a) == 8.0f, "it isn't moved");
    wgf_actor_set_enabled(a, true);
    step(1);
    expect(fabsf(wgf_actor_get_position(a).x - 470.0f) < 0.01f && wgf_body3d_get_velocity(a).y > 2.5f,
           "enabled: where it was placed, at the velocity set meanwhile");
    step(300);
    expect(fabsf(y_of(a) - 0.5f) < 0.05f, "and falls to the floor");
    wgf_body3d_add_impulse(a, 0, 0.01f, 0);
    step(5);
    drain();
    wgf_actor_set_enabled(a, false);
    step(1);
    wgf_actor_set_enabled(a, true);
    step(5);
    take();
    expect(told(WGF_WORLD_EVENT_CONTACT_END, a, floor) && told(WGF_WORLD_EVENT_CONTACT_BEGIN, a, floor),
           "its contacts end and begin again, disabled for one tick");

    /* a setting changed, and its actor destroyed, while it is stopped; and one never yet created */
    wgf_actor_set_enabled(a, false);
    step(2);
    wgf_body3d_set_shape(a, WGF_BODY3D_SHAPE_SPHERE, 0.5f, 0, 0);
    step(2);
    wgf_actor_set_enabled(a, true);
    step(30);
    expect(fabsf(y_of(a) - 0.5f) < 0.05f, "created again once it is enabled");
    wgf_actor_set_paused(a, true);
    step(2);
    wgf_body3d_set_shape(a, WGF_BODY3D_SHAPE_SPHERE, 0.25f, 0, 0);
    step(30);
    expect(fabsf(y_of(a) - 0.5f) < 0.05f, "created again while it is paused, it stays");
    wgf_actor_destroy(a, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_set_enabled(b, false);
    step(2);
    wgf_actor_destroy(b, WGF_ACTOR_DESTROY_CHILDREN);
    a = body(level, 495, 5, 0, WGF_BODY3D_TYPE_DYNAMIC, WGF_BODY3D_SHAPE_BOX, 1, 1, 1);
    wgf_actor_set_enabled(a, false);
    step(10);
    expect(y_of(a) == 5.0f, "disabled before its first tick, it doesn't fall");
    wgf_actor_set_enabled(a, true);
    step(10);
    expect(y_of(a) < 4.95f, "until it is enabled");
    wgf_actor_set_position(a, 495, 0.5f, 0);

    lift = body(level, 510, 5, 0, WGF_BODY3D_TYPE_KINEMATIC, WGF_BODY3D_SHAPE_BOX, 3, 0.5f, 3);
    wgf_body3d_set_velocity(lift, 0, 1, 0);
    step(60);
    was = y_of(lift);
    wgf_actor_set_paused(lift, true);
    step(60);
    expect(y_of(lift) == was && wgf_body3d_get_velocity(lift).y == 1.0f, "a kinematic body paused stands");
    wgf_actor_set_paused(lift, false);
    step(60);
    expect(fabsf(y_of(lift) - (was + 1.0f)) < 0.05f, "and goes on");
    wgf_actor_set_enabled(lift, false);
    step(5);
    wgf_actor_set_position(lift, 512, 9, 0);
    wgf_actor_set_enabled(lift, true);
    step(1);
    expect(fabsf(y_of(lift) - 9.0f) < 0.05f && wgf_actor_get_position(lift).x == 512.0f,
           "enabled elsewhere, it is there");

    wgf_body3d_add_impulse(a, 0, 0.01f, 0);
    gate = body(level, 495, 1, 0, WGF_BODY3D_TYPE_SENSOR, WGF_BODY3D_SHAPE_BOX, 3, 3, 3);
    step(5);
    drain();
    wgf_actor_set_enabled(gate, false);
    step(5);
    take();
    expect(told(WGF_WORLD_EVENT_TRIGGER_EXIT, gate, a), "a sensor disabled: what was in it leaves");
    wgf_actor_set_enabled(gate, true);
    step(5);
    take();
    expect(told(WGF_WORLD_EVENT_TRIGGER_ENTER, gate, a) && !told(WGF_WORLD_EVENT_TRIGGER_ENTER, gate, floor),
           "and enters again");

    /* a character, and one that pushes against a paused body */
    hero = body(level, 520, 1, 0, WGF_BODY3D_TYPE_CHARACTER, WGF_BODY3D_SHAPE_CAPSULE, 0.4f, 1.8f, 0);
    step(60);
    wgf_body3d_set_velocity(hero, 2, 0, 0);
    wgf_actor_set_paused(hero, true);
    was = wgf_actor_get_position(hero).x;
    step(30);
    expect(wgf_actor_get_position(hero).x == was && wgf_body3d_get_velocity(hero).x == 2.0f,
           "a character paused stands");
    wgf_actor_set_paused(hero, false);
    step(30);
    expect(wgf_actor_get_position(hero).x > was + 0.9f, "and walks on");
    b = body(level, 523, 0.5f, 0, WGF_BODY3D_TYPE_DYNAMIC, WGF_BODY3D_SHAPE_BOX, 1, 1, 1);
    wgf_body3d_set_mass(b, 1);
    step(1);
    wgf_actor_set_paused(b, true);
    step(1);
    at = wgf_actor_get_position(b);
    step(120);
    expect(wgf_actor_get_position(b).x == at.x && y_of(b) == at.y, "a paused box isn't pushed by a character");
    expect(wgf_actor_get_position(hero).x < 522.2f, "which it stops");
    wgf_actor_set_paused(b, false);
    step(60);
    expect(wgf_actor_get_position(b).x > at.x + 0.3f, "until it runs again");
    wgf_actor_set_enabled(hero, false);
    step(5);
    at = wgf_actor_get_position(hero);
    expect(wgf_physics3d_cast_ray(at.x, 5, at.z, 0, -1, 0, 20, 0x7FFF, found, 4, NULL, 0) == 1 && found[0] == floor,
           "a character disabled: a ray passes it");
    wgf_actor_set_enabled(hero, true);
    wgf_body3d_set_velocity(hero, 0, 0, 0);
    step(10);
    expect(wgf_body3d_is_grounded(hero) &&
               wgf_physics3d_cast_ray(at.x, 5, at.z, 0, -1, 0, 20, 0x7FFF, found, 4, NULL, 0) >= 1 && found[0] == hero,
           "enabled, it stands, and is found");
    wgf_actor_set_enabled(hero, false);
    step(2);
    wgf_actor_destroy(hero, WGF_ACTOR_DESTROY_CHILDREN); /* out of the world as it goes */
    step(2);

    /* a car, driving */
    car = body(level, 480, 1.2f, -30, WGF_BODY3D_TYPE_DYNAMIC, WGF_BODY3D_SHAPE_BOX, 1.8f, 0.6f, 4);
    wgf_body3d_set_mass(car, 1200);
    for (i = 0; i < 4; i++) wheels[i] = put(car, (i & 1) ? 0.8f : -0.8f, -0.3f, i < 2 ? 1.3f : -1.3f);
    expect(wgf_actor_add_component(car, WGF_COMPONENT_VEHICLE) && wgf_vehicle_set_wheels(car, wheels, 4), "a car");
    step(60);
    wgf_vehicle_set_input(car, 1, 0, 0, false);
    step(120);
    was = wgf_vehicle_get_speed(car);
    at = wgf_actor_get_position(car);
    expect(was > 3.0f, "driving");
    wgf_actor_set_paused(car, true);
    step(60);
    expect(wgf_actor_get_position(car).z == at.z && y_of(car) == at.y, "a car paused stands");
    wgf_actor_set_paused(car, false);
    step(1);
    expect(fabsf(wgf_vehicle_get_speed(car) - was) < 0.5f, "and drives on");
    wgf_actor_set_enabled(car, false);
    at = wgf_actor_get_position(car);
    step(60);
    expect(wgf_actor_get_position(car).z == at.z, "disabled, it stands");
    wgf_actor_set_enabled(car, true);
    step(30);
    expect(wgf_actor_get_position(car).z > at.z + 1.0f, "enabled, it drives on");
    wgf_actor_set_enabled(car, false);
    step(2);
    wgf_actor_destroy(car, WGF_ACTOR_DESTROY_CHILDREN);
    step(2);

    /* some left stopped as physics stops */
    hero = body(level, 530, 1, 0, WGF_BODY3D_TYPE_CHARACTER, WGF_BODY3D_SHAPE_CAPSULE, 0.4f, 1.8f, 0);
    step(2);
    wgf_actor_set_enabled(hero, false);
    wgf_actor_set_enabled(a, false);
    wgf_actor_set_paused(b, true);
    step(2);
}

int main(void)
{
    wgf_actor_t layer, floor_actor, ball, gate, pusher, car, wheels[4];
    wgf_vec3_t at;
    int i;

    wgf_core_priv_init();
    wgf_gfx_priv_enable_gltf();
    wgf_asset_enable_reload(); /* what wgf serve does, to load its files again */
    wgf_log_set_level(WGF_LOG_LEVEL_ERROR); /* the refusals log, on purpose */
    expect(wgf_gfx_priv_start(), "gfx");
    layer = wgf_layer3d_create();

    /* before physics is enabled */
    ball = put(layer, 0, 5, 0);
    expect(!wgf_actor_add_component(ball, WGF_COMPONENT_BODY3D) && !wgf_actor_has_component(ball, WGF_COMPONENT_BODY3D),
           "a body before physics is enabled: refused");
    expect(!wgf_physics3d_set_gravity(0, -9.81f, 0), "as a set of its gravity is");
    expect(wgf_physics3d_get_gravity().y == -9.81f, "its gravity, as it will start");
    wgf_physics3d_priv_enable();
    wgf_physics3d_priv_enable_vehicles();

    /* started; a ball onto a floor */
    expect(wgf_physics3d_set_gravity(0, -9.81f, 0) && wgf_physics3d_get_gravity().y == -9.81f,
           "started, by its gravity");
    floor_actor = put(layer, 0, -0.5f, 0);
    expect(wgf_actor_add_component(floor_actor, WGF_COMPONENT_BODY3D) &&
               wgf_body3d_set_type(floor_actor, WGF_BODY3D_TYPE_STATIC) &&
               wgf_body3d_set_shape(floor_actor, WGF_BODY3D_SHAPE_BOX, 200, 1, 200),
           "a static floor");
    expect(wgf_actor_add_component(ball, WGF_COMPONENT_BODY3D) &&
               wgf_body3d_set_shape(ball, WGF_BODY3D_SHAPE_SPHERE, 0.5f, 0, 0),
           "a dynamic ball");
    expect(wgf_body3d_get_type(ball) == WGF_BODY3D_TYPE_DYNAMIC &&
               wgf_body3d_get_shape(ball) == WGF_BODY3D_SHAPE_SPHERE && wgf_body3d_get_size(ball).x == 0.5f &&
               wgf_body3d_get_friction(ball) == 0.5f && wgf_body3d_get_collision_mask(ball) == 0x7FFF,
           "its settings, its defaults");
    expect(!wgf_body3d_set_collision_layer(ball, 0) && !wgf_body3d_set_collision_mask(ball, 0x8000) &&
               !wgf_body3d_set_type(ball, (wgf_body3d_type_t)9),
           "a layer, a mask, a type that isn't one: refused");
    expect(!wgf_body3d_is_sleeping(ball), "not yet created: not asleep");
    wgf_core_priv_set_suspended(true); /* the game suspended (wgf_loop_set_suspended): no steps */
    step(30);
    expect(wgf_actor_get_position(ball).y == 5.0f, "suspended: not fallen");
    wgf_core_priv_set_suspended(false);
    step(1);
    expect(wgf_actor_get_position(ball).y < 5.0f && !wgf_body3d_is_sleeping(ball), "falling at the first tick");
    step(180);
    at = wgf_actor_get_position(ball);
    expect(fabsf(at.y - 0.5f) < 0.05f && fabsf(at.x) < 0.01f, "at rest on the floor");
    expect(fabsf(wgf_body3d_get_velocity(ball).y) < 0.05f, "still");
    step(60);
    expect(wgf_body3d_is_sleeping(ball) && !wgf_body3d_is_sleeping(floor_actor) && !wgf_body3d_is_sleeping(layer),
           "still for a while: asleep; a static body, and no body, are not");

    /* placed somewhere new by the application, and pushed */
    wgf_actor_set_position(ball, 3, 2, 0);
    step(1);
    expect(fabsf(wgf_actor_get_position(ball).x - 3.0f) < 0.01f && wgf_actor_get_position(ball).y < 2.0f,
           "set by the application: the body there, falling");
    wgf_body3d_add_impulse(ball, 0, 0, 500);
    step(1);
    expect(wgf_body3d_get_velocity(ball).z > 0.5f && !wgf_body3d_is_sleeping(ball), "an impulse pushed it, awake");
    wgf_body3d_set_velocity(ball, 0, 0, 0);
    expect(fabsf(wgf_body3d_get_velocity(ball).z) < 1e-4f, "its velocity set");

    /* a sensor, telling both */
    gate = put(layer, -6, 2, 0);
    wgf_actor_add_component(gate, WGF_COMPONENT_BODY3D);
    wgf_body3d_set_type(gate, WGF_BODY3D_TYPE_SENSOR);
    wgf_body3d_set_shape(gate, WGF_BODY3D_SHAPE_BOX, 2, 1, 2);
    wgf_body3d_set_collision_layer(gate, 8);
    wgf_world_pop_events(NULL, 0);
    step(1);
    take();
    wgf_actor_set_position(ball, -6, 4, 0);
    wgf_body3d_set_collision_layer(ball, 2);
    for (i = 0; i < 90; i++) {
        step(1);
        take();
        if (told(WGF_WORLD_EVENT_TRIGGER_ENTER, gate, ball)) break;
    }
    expect(told(WGF_WORLD_EVENT_TRIGGER_ENTER, gate, ball) && told(WGF_WORLD_EVENT_TRIGGER_ENTER, ball, gate),
           "a ball falling into a sensor: both notified");
    for (i = 0; i < 4 * event_count; i += 4) {
        if (events[i + 1] == (int)gate && events[i] == WGF_WORLD_EVENT_TRIGGER_ENTER)
            expect(events[i + 3] == 2, "the gate informed of the ball's layer");
    }
    for (i = 0; i < 120; i++) {
        step(1);
        take();
        if (told(WGF_WORLD_EVENT_TRIGGER_EXIT, gate, ball)) break;
    }
    expect(told(WGF_WORLD_EVENT_TRIGGER_EXIT, gate, ball), "and left");

    /* layers and masks: two bodies meet when either one's mask has the other's layer */
    {
        int pass;
        for (pass = 0; pass < 3; pass++) { /* the gate's mask alone, the ball's alone, neither */
            wgf_body3d_set_collision_mask(gate, pass == 0 ? 2 : 1);
            wgf_body3d_set_collision_mask(ball, pass == 1 ? 8 : 1);
            wgf_actor_set_position(ball, -6, 4, 0);
            wgf_body3d_set_velocity(ball, 0, 0, 0);
            wgf_world_pop_events(NULL, 0);
            for (i = 0; i < 90; i++) {
                step(1);
                take();
                if (told(WGF_WORLD_EVENT_TRIGGER_ENTER, gate, ball)) break;
            }
            expect(told(WGF_WORLD_EVENT_TRIGGER_ENTER, gate, ball) == (pass < 2),
                   pass == 0 ? "the gate's mask alone has the ball's layer: they meet"
                             : pass == 1 ? "the ball's mask alone has the gate's layer: they meet"
                                         : "the masks don't have each other's layer: they don't");
            for (i = 0; i < 120; i++) step(1); /* through, and settled on the floor */
            take();
        }
        wgf_body3d_set_collision_mask(gate, 0x7FFF);
        wgf_body3d_set_collision_mask(ball, 0x7FFF);
    }

    /* a shape off its actor, a center of mass off its shape, a setting taken at once */
    {
        const wgf_actor_t tipper = put(layer, -20, 0.5f, 0), slider = put(layer, -30, 0.5f, 0);
        wgf_quat_t before;
        wgf_actor_add_component(tipper, WGF_COMPONENT_BODY3D);
        expect(wgf_body3d_set_mass_offset(tipper, 0.8f, 0, 0) && wgf_body3d_get_mass_offset(tipper).x == 0.8f &&
                   wgf_body3d_set_offset(tipper, 0, 0, 0) && wgf_body3d_get_offset(tipper).y == 0.0f,
               "its offsets, set and read back");
        step(1);
        before = wgf_gfx_priv_actor_of(tipper)->rotation;
        step(120);
        expect(fabsf(wgf_gfx_priv_actor_of(tipper)->rotation.z - before.z) > 0.2f,
               "a box with its mass past its edge tipped over");
        wgf_actor_add_component(slider, WGF_COMPONENT_BODY3D);
        wgf_body3d_set_friction(slider, 0.0f);
        step(2);
        wgf_body3d_set_velocity(slider, 5, 0, 0);
        step(10);
        wgf_body3d_set_friction(slider, 0.3f);
        step(1);
        expect(wgf_body3d_get_velocity(slider).x > 3.0f && wgf_body3d_get_friction(slider) == 0.3f,
               "friction set as it slides: accepted at once, its motion preserved");
    }

    /* a kinematic body moved by the application, pushing */
    pusher = put(layer, 10, 0.5f, 0);
    wgf_actor_add_component(pusher, WGF_COMPONENT_BODY3D);
    wgf_body3d_set_type(pusher, WGF_BODY3D_TYPE_KINEMATIC);
    wgf_actor_set_position(ball, 11.2f, 0.5f, 0);
    step(10);
    for (i = 0; i < 30; i++) {
        wgf_actor_set_position(pusher, 10.0f + 0.05f * (float)(i + 1), 0.5f, 0);
        step(1);
    }
    expect(wgf_actor_get_position(ball).x > 11.6f, "a kinematic box pushed the ball along");

    /* a kinematic body moved by its velocity, its actor following; moved by its actor between, then by its
       velocity again; a static body refusing one */
    expect(wgf_body3d_set_velocity(pusher, 0, 0, 2) && wgf_body3d_get_velocity(pusher).z == 2.0f,
           "a kinematic velocity");
    step(30);
    expect(fabsf(wgf_actor_get_position(pusher).z - 1.0f) < 0.01f, "moved by it, its actor following");
    wgf_actor_set_position(pusher, 30, 0.5f, 0);
    step(1);
    expect(fabsf(wgf_actor_get_position(pusher).x - 30.0f) < 0.01f && wgf_body3d_get_velocity(pusher).z == 2.0f,
           "moved by its actor for a tick (too fast for Jolt: ended with a jump), its velocity given back");
    step(30);
    expect(fabsf(wgf_actor_get_position(pusher).z - 1.0f) < 0.01f, "then by its velocity again");
    wgf_body3d_set_velocity(pusher, 0, 0, 0);
    step(10);
    expect(fabsf(wgf_actor_get_position(pusher).z - 1.0f) < 0.01f, "stopped");
    expect(!wgf_body3d_set_velocity(floor_actor, 1, 0, 0) && !wgf_body3d_set_spin(floor_actor, 0, 1, 0) &&
               wgf_body3d_get_velocity(floor_actor).x == 0.0f,
           "a static body: refused");

    /* a car */
    car = put(layer, 0, 1, 20);
    wgf_actor_add_component(car, WGF_COMPONENT_BODY3D);
    wgf_body3d_set_shape(car, WGF_BODY3D_SHAPE_BOX, 1.8f, 0.6f, 4);
    wgf_body3d_set_mass(car, 1200);
    for (i = 0; i < 4; i++) wheels[i] = put(car, i % 2 ? 0.8f : -0.8f, -0.2f, i < 2 ? 1.4f : -1.4f);
    expect(!wgf_vehicle_set_input(car, 1, 0, 0, false), "no vehicle yet: refused");
    expect(wgf_actor_add_component(car, WGF_COMPONENT_VEHICLE), "a vehicle on it");
    expect(!wgf_vehicle_set_wheels(car, wheels, 3) && !wgf_vehicle_set_wheels(car, &ball, 2) &&
               wgf_vehicle_set_wheels(car, wheels, 4) && wgf_vehicle_get_wheel_count(car) == 4 &&
               wgf_vehicle_get_wheel(car, 2) == wheels[2] && wgf_vehicle_get_wheel(car, 4) == 0,
           "its wheels: pairs of its children");
    {
        const float gears[] = {3.2f, 2.1f, 1.5f, 1.15f, 0.92f};
        expect(wgf_vehicle_set_engine(car, 420, 7000) && wgf_vehicle_set_gears(car, gears, 5) &&
                   !wgf_vehicle_set_gears(car, gears, 0) && wgf_vehicle_set_drive(car, WGF_VEHICLE_DRIVE_REAR) &&
                   wgf_vehicle_set_wheel_size(car, 0.34f, 0.22f) && wgf_vehicle_set_suspension(car, 0.3f, 1.6f, 0.5f) &&
                   wgf_vehicle_set_steering(car, 0.5f) && wgf_vehicle_set_grip(car, 1.2f),
               "its settings");
        expect(wgf_vehicle_get_engine(car).y == 7000.0f && wgf_vehicle_get_gear_count(car) == 5 &&
                   wgf_vehicle_get_gear_ratio(car, 1) == 2.1f && wgf_vehicle_get_gear_ratio(car, 5) == 0.0f &&
                   wgf_vehicle_get_drive(car) == WGF_VEHICLE_DRIVE_REAR && wgf_vehicle_get_wheel_size(car).x == 0.34f &&
                   wgf_vehicle_get_suspension(car).y == 1.6f && wgf_vehicle_get_steering(car) == 0.5f &&
                   wgf_vehicle_get_grip(car) == 1.2f,
               "read back as set");
    }
    step(60); /* settled on its springs */
    expect(fabsf(wgf_vehicle_get_speed(car)) < 0.2f, "at rest");
    for (i = 0; i < 180; i++) {
        wgf_vehicle_set_input(car, 1, 0, 0, false);
        step(1);
    }
    expect(wgf_vehicle_get_speed(car) > 8.0f && wgf_actor_get_position(car).z > 25.0f, "the throttle took it forward");
    expect(wgf_vehicle_get_gear(car) >= 1 && wgf_vehicle_get_rpm(car) > 500.0f, "in gear, its engine turning");
    expect(fabsf(wgf_actor_get_position(wheels[0]).x + 0.8f) < 0.05f && wgf_actor_get_position(wheels[0]).y < -0.2f,
           "its wheel set where the wheel is, on its spring");
    {
        const float x = wgf_actor_get_position(car).x;
        for (i = 0; i < 60; i++) {
            wgf_vehicle_set_input(car, 0.5f, 0, 1, false);
            step(1);
        }
        expect(wgf_actor_get_position(car).x < x - 0.5f, "steered right: toward its -x, facing +z");
    }
    expect(wgf_vehicle_get_wheel_slip(car, 0) >= 0.0f && wgf_vehicle_get_wheel_slip(car, 7) == 0.0f, "a wheel's slip");
    expect(wgf_vehicle_set_anti_roll(car, 5000) && wgf_vehicle_get_anti_roll(car) == 5000.0f,
           "anti-roll, taken at once");
    {
        float front = 0.0f, rear = 0.0f;
        wgf_actor_set_transform(car, 30, 1, 60, 0, 0, 0, 1, 1, 1); /* back on its wheels, somewhere clear */
        wgf_vehicle_reset(car);
        step(60);
        for (i = 0; i < 60; i++) {
            wgf_vehicle_set_input(car, 1, 0, 0, false);
            step(1);
            front = wgf_vehicle_get_wheel_slip(car, 0) > front ? wgf_vehicle_get_wheel_slip(car, 0) : front;
            rear = wgf_vehicle_get_wheel_slip(car, 2) > rear ? wgf_vehicle_get_wheel_slip(car, 2) : rear;
        }
        if (getenv("WGF_TEST_SHOW")) printf("slip at launch: front %g, rear %g\n", front, rear);
        expect(front < 2.0f && rear > 5.0f,
               "at full throttle from rest the rolling front tire is near its grip, the driven rear spins");
    }
    expect(wgf_vehicle_reset(car) && fabsf(wgf_vehicle_get_speed(car)) < 1e-3f, "reset: at rest");

    /* a scene file's lines, and the dump */
    {
        wgf_scene_file_t scene_file;
        wgf_actor_t made;
        double start;
        const char *dump;
        write_file("scenes/garage.scene", garage);
        scene_file = wgf_scene_file_create("scenes/garage.scene");
        start = wgf_time_get_seconds();
        while (wgf_resource_get_status(scene_file) == WGF_RESOURCE_STATUS_PENDING &&
               wgf_time_get_seconds() - start < 30.0) {
            wgf_core_priv_update();
        }
        expect(wgf_scene_file_spawn(scene_file, layer) == 1, "a scene file's car");
        made = wgf_layer3d_find_actor(layer, "car");
        expect(wgf_actor_has_component(made, WGF_COMPONENT_BODY3D) && wgf_body3d_get_mass(made) == 1200.0f &&
                   wgf_body3d_get_collision_layer(made) == 2 && wgf_body3d_get_damping(made).y == 0.2f,
               "its body as the line specifies");
        step(2);
        expect(wgf_vehicle_get_wheel_count(made) == 4 &&
                   wgf_vehicle_get_wheel(made, 3) == wgf_actor_find(made, "wheel_rr"),
               "its vehicle's wheels found by name as it was created");
        dump = wgf_world_dump();
        if (getenv("WGF_TEST_SHOW")) printf("%s", dump);
        expect(strstr(dump, "body3d type=dynamic shape=box size=1.79999995,0.600000024,4 mass=1200 "
                            "friction=0.899999976") != NULL &&
                   strstr(dump, "vehicle wheels=_0,_1,_2,_3 ") != NULL &&
                   strstr(dump, "vehicle wheels=wheel_fl,wheel_fr,wheel_rl,wheel_rr radius=0.340000004") != NULL &&
                   strstr(dump, "gears=3.20000005,2.0999999,1.5 drive=rear") != NULL,
               "dumped as scene file lines");
        wgf_resource_release(scene_file);
    }

    /* gone */
    wgf_actor_destroy(car, WGF_ACTOR_DESTROY_CHILDREN);
    step(1);
    expect(wgf_actor_count_with_component(WGF_COMPONENT_VEHICLE) == 1 &&
               wgf_actor_count_with_component(WGF_COMPONENT_BODY3D) == 7,
           "a car destroyed: its body and vehicle with it");

    /* a mesh body of a glTF file's nodes, created while the file loads: it waits for the file,
       then obtains each node's own triangles where the node is, none of the file's root's */
    {
        wgf_mesh_t file;
        wgf_actor_t deck, on_deck, beside;
        double start;
        write_file("models/deck.gltf",
                   "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
                   "\"nodes\":[{\"name\":\"deck\",\"mesh\":0,\"translation\":[20,0,0]}],"
                   "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"indices\":1}]}],"
                   "\"buffers\":[{\"uri\":\"data:application/octet-stream;base64,"
                   "AACgwAAAAAAAAKDAAACgwAAAAAAAAKBAAACgQAAAAAAAAKBAAACgQAAAAAAAAKDAAAABAAIAAAACAAMA\","
                   "\"byteLength\":60}],\"bufferViews\":[{\"buffer\":0,\"byteLength\":48},"
                   "{\"buffer\":0,\"byteOffset\":48,\"byteLength\":12}],"
                   "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\","
                   "\"min\":[-5,0,-5],\"max\":[5,0,5]},"
                   "{\"bufferView\":1,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}]}");
        file = wgf_mesh_create("models/deck.gltf");
        deck = wgf_model_create(file);
        wgf_resource_release(file);
        wgf_actor_set_parent(deck, layer);
        wgf_actor_set_position(deck, -60, 3, -60); /* clear of the rest */
        expect(wgf_actor_add_component(deck, WGF_COMPONENT_BODY3D) &&
                   wgf_body3d_set_type(deck, WGF_BODY3D_TYPE_STATIC) &&
                   wgf_body3d_set_shape(deck, WGF_BODY3D_SHAPE_MESH, 0, 0, 0),
               "a mesh body on a file's root, the file loading");
        step(1);
        start = wgf_time_get_seconds();
        while (wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - start < 30.0)
            wgf_core_priv_update();
        expect(wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_READY, "the file loaded");
        on_deck = put(layer, -40, 6, -60);
        beside = put(layer, -60, 6, -60); /* where the file's mesh would be, unplaced */
        wgf_actor_add_component(on_deck, WGF_COMPONENT_BODY3D);
        wgf_body3d_set_shape(on_deck, WGF_BODY3D_SHAPE_SPHERE, 0.5f, 0, 0);
        wgf_actor_add_component(beside, WGF_COMPONENT_BODY3D);
        wgf_body3d_set_shape(beside, WGF_BODY3D_SHAPE_SPHERE, 0.5f, 0, 0);
        step(180);
        expect(fabsf(wgf_actor_get_position(on_deck).y - 3.5f) < 0.05f, "a ball rests on the file's node, where it is");
        if (getenv("WGF_TEST_SHOW"))
            printf("on the deck %g, beside %g\n", wgf_actor_get_position(on_deck).y, wgf_actor_get_position(beside).y);
        expect(fabsf(wgf_actor_get_position(beside).y - 0.5f) < 0.05f,
               "and it isn't anywhere else: one beside falls past");
        /* the file saved again, its node 2 lower, and loaded again: the body created again from it */
        write_file("models/deck.gltf",
                   "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
                   "\"nodes\":[{\"name\":\"deck\",\"mesh\":0,\"translation\":[20,-2,0]}],"
                   "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"indices\":1}]}],"
                   "\"buffers\":[{\"uri\":\"data:application/octet-stream;base64,"
                   "AACgwAAAAAAAAKDAAACgwAAAAAAAAKBAAACgQAAAAAAAAKBAAACgQAAAAAAAAKDAAAABAAIAAAACAAMA\","
                   "\"byteLength\":60}],\"bufferViews\":[{\"buffer\":0,\"byteLength\":48},"
                   "{\"buffer\":0,\"byteOffset\":48,\"byteLength\":12}],"
                   "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\","
                   "\"min\":[-5,0,-5],\"max\":[5,0,5]},"
                   "{\"bufferView\":1,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}]}");
        expect(wgf_asset_reload("models/deck.gltf") == 1, "the file loading again");
        start = wgf_time_get_seconds();
        while (wgf_core_priv_resource_is_reloading(file) && wgf_time_get_seconds() - start < 30.0)
            wgf_core_priv_update();
        step(180);
        if (getenv("WGF_TEST_SHOW")) printf("on the lowered deck %g\n", wgf_actor_get_position(on_deck).y);
        expect(fabsf(wgf_actor_get_position(on_deck).y - 1.5f) < 0.05f,
               "loaded again, the body is created again from its new place, and the ball asleep on it wakes and drops");
        wgf_actor_destroy(deck, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(on_deck, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(beside, WGF_ACTOR_DESTROY_CHILDREN);
    }
    /* the same to the bit natively and in a browser: a pile of boxes, each created turned (the
       rotations' trigonometry, wgf_trig.h, the same on every target), dropped onto a floor
       and settled, their poses hashed and held to one number on every target (the
       experiments' 1,000-box scene file came apart across targets before it) */
    {
        enum { SIDE = 5, BOXES = SIDE * SIDE * SIDE };
        wgf_actor_t pile[BOXES], ground;
        uint32_t seed = 12345u, hash = 2166136261u;
        int b, k;
        ground = put(layer, 300, -0.5f, 0);
        wgf_actor_add_component(ground, WGF_COMPONENT_BODY3D);
        wgf_body3d_set_type(ground, WGF_BODY3D_TYPE_STATIC);
        wgf_body3d_set_shape(ground, WGF_BODY3D_SHAPE_BOX, 40, 1, 40);
        for (b = 0; b < BOXES; b++) {
            float yaw;
            seed = seed * 1664525u + 1013904223u;
            yaw = ((float)(seed >> 8) / 16777216.0f - 0.5f) * 0.4f;
            pile[b] = put(layer, 300 + (float)(b % SIDE) * 0.65f, 3 + (float)(b / (SIDE * SIDE)) * 0.65f,
                          (float)((b / SIDE) % SIDE) * 0.65f);
            wgf_actor_set_rotation(pile[b], 0, yaw, 0);
            wgf_actor_add_component(pile[b], WGF_COMPONENT_BODY3D);
            wgf_body3d_set_shape(pile[b], WGF_BODY3D_SHAPE_BOX, 0.44f, 0.44f, 0.44f);
            wgf_body3d_set_friction(pile[b], 0.5f);
            wgf_body3d_set_damping(pile[b], 0.05f, 0.05f);
        }
        step(360);
        for (b = 0; b < BOXES; b++) {
            const wgf_gfx_priv_actor_t *box_ptr = wgf_gfx_priv_actor_of(pile[b]);
            const float values[7] = {box_ptr->position.x, box_ptr->position.y, box_ptr->position.z, box_ptr->rotation.x,
                                     box_ptr->rotation.y, box_ptr->rotation.z, box_ptr->rotation.w};
            for (k = 0; k < 7; k++) {
                uint32_t u;
                memcpy(&u, &values[k], sizeof(u));
                hash = (hash ^ u) * 16777619u;
            }
        }
        if (getenv("WGF_TEST_SHOW")) printf("pile hash %08x\n", (unsigned)hash);
#ifndef WGF_PRIV_STANDARD_TRIG /* a build with WGF_STANDARD_TRIG turns its boxes by the C library's */
        expect(hash == 0xCB7F927Cu, "a settled pile of turned boxes: the same to the bit on every target");
#endif
        for (b = 0; b < BOXES; b++) wgf_actor_destroy(pile[b], WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(ground, WGF_ACTOR_DESTROY_CHILDREN);
    }
    /* a file's root scaled (scene-stream's yard, the kit's pieces at four times): the body's
       triangles scaled with it, the deck (as saved last, its node at 20, -2, 0) twice as wide
       and its node twice as far; after the pile, whose hash holds the world as it was */
    {
        const wgf_mesh_t file = wgf_mesh_create("models/deck.gltf");
        const wgf_actor_t scaled = wgf_model_create(file);
        const wgf_actor_t on_scaled = put(layer, -152, 9, -60);
        const double start = wgf_time_get_seconds();
        wgf_resource_release(file);
        wgf_actor_set_parent(scaled, layer);
        wgf_actor_set_position(scaled, -200, 10, -60);
        wgf_actor_set_scale(scaled, 2, 2, 2);
        wgf_actor_add_component(scaled, WGF_COMPONENT_BODY3D);
        wgf_body3d_set_type(scaled, WGF_BODY3D_TYPE_STATIC);
        wgf_body3d_set_shape(scaled, WGF_BODY3D_SHAPE_MESH, 0, 0, 0);
        wgf_actor_add_component(on_scaled, WGF_COMPONENT_BODY3D);
        wgf_body3d_set_shape(on_scaled, WGF_BODY3D_SHAPE_SPHERE, 0.5f, 0, 0);
        while (wgf_actor_get_child_count(scaled) == 0 && wgf_time_get_seconds() - start < 30.0) wgf_core_priv_update();
        step(180);
        if (getenv("WGF_TEST_SHOW")) printf("on the scaled deck %g\n", wgf_actor_get_position(on_scaled).y);
        expect(fabsf(wgf_actor_get_position(on_scaled).y - 6.5f) < 0.05f,
               "a scaled root's mesh body scaled with it: a ball rests where only the scaled deck reaches");
    }
    { /* queries, contacts, and a character, at x 60 and beyond on the floor */
        const wgf_actor_t pillar = put(layer, 60, 1, 5), drop = put(layer, 64, 3, 0), walker = put(layer, 70, 3, 0);
        const wgf_actor_t wall = put(layer, 74, 1, 0);
        wgf_actor_t found[8];
        float hits[7 * 8];
        int n;
        wgf_actor_add_component(pillar, WGF_COMPONENT_BODY3D);
        wgf_body3d_set_type(pillar, WGF_BODY3D_TYPE_STATIC);
        wgf_body3d_set_shape(pillar, WGF_BODY3D_SHAPE_BOX, 1, 2, 1);
        wgf_body3d_set_collision_layer(pillar, 4);
        wgf_actor_add_component(wall, WGF_COMPONENT_BODY3D);
        wgf_body3d_set_type(wall, WGF_BODY3D_TYPE_STATIC);
        wgf_body3d_set_shape(wall, WGF_BODY3D_SHAPE_BOX, 1, 2, 4);
        step(1);
        n = wgf_physics3d_cast_ray(60, 10, 0, 0, -3, 0, 20, 0x7FFF, found, 8, hits, 7 * 8);
        expect(n == 1 && found[0] == floor_actor && fabsf(hits[1]) < 0.01f && fabsf(hits[4] - 1.0f) < 0.01f &&
                   fabsf(hits[6] - 10.0f) < 0.01f,
               "a ray down: the floor, its point, its normal up, its distance");
        expect(wgf_physics3d_cast_ray(60, 10, 0, 0, -1, 0, 20, 4, found, 8, NULL, 0) == 0,
               "a mask without the floor's layer: none");
        expect(wgf_physics3d_cast_ray(60, 10, 0, 0, -1, 0, 5, 0x7FFF, found, 8, NULL, 0) == 0, "too short: none");
        n = wgf_physics3d_cast_ray(60, 1, 0, 0, 0, 1, 20, 0x7FFF, found, 8, hits, 7 * 8);
        expect(n == 1 && found[0] == pillar && fabsf(hits[2] - 4.5f) < 0.01f && fabsf(hits[5] + 1.0f) < 0.01f,
               "a ray along z: the pillar's near face");
        n = wgf_physics3d_cast_sphere(60, 10, 5, 0.5f, 0, -1, 0, 20, 0x7FFF, found, 8, hits, 7 * 8);
        expect(n == 2 && found[0] == pillar && found[1] == floor_actor && fabsf(hits[6] - 7.5f) < 0.02f,
               "a sphere swept down: the pillar first, then the floor");
        n = wgf_physics3d_overlap_sphere(60, 1, 5, 0.2f, 0x7FFF, found, 8);
        expect(n == 1 && found[0] == pillar, "a sphere inside the pillar overlaps it alone");
        expect(wgf_physics3d_overlap_box(60, 0, 0, 1, 1, 1, 0x7FFF, found, 8) == 1 && found[0] == floor_actor,
               "a box on the floor overlaps it");
        expect(wgf_physics3d_overlap_sphere(60, 1, 5, 0, 0x7FFF, found, 8) == 0 &&
                   wgf_physics3d_cast_ray(60, 1, 0, 0, 0, 0, 20, 0x7FFF, found, 8, NULL, 0) == 0,
               "no size, no direction: none");

        wgf_actor_add_component(drop, WGF_COMPONENT_BODY3D);
        wgf_body3d_set_shape(drop, WGF_BODY3D_SHAPE_SPHERE, 0.5f, 0, 0);
        wgf_world_pop_events(NULL, 0);
        for (i = 0; i < 120; i++) {
            step(1);
            take();
            if (told(WGF_WORLD_EVENT_CONTACT_BEGIN, drop, floor_actor)) break;
        }
        expect(told(WGF_WORLD_EVENT_CONTACT_BEGIN, drop, floor_actor) &&
                   told(WGF_WORLD_EVENT_CONTACT_BEGIN, floor_actor, drop),
               "a ball landing on the floor: a contact, reported to both");
        wgf_actor_set_position(drop, 64, 6, 0);
        for (i = 0; i < 30; i++) {
            step(1);
            take();
            if (told(WGF_WORLD_EVENT_CONTACT_END, drop, floor_actor)) break;
        }
        expect(told(WGF_WORLD_EVENT_CONTACT_END, drop, floor_actor), "lifted off: the contact ended");

        wgf_actor_add_component(walker, WGF_COMPONENT_BODY3D);
        expect(!wgf_body3d_set_type(walker, WGF_BODY3D_TYPE_CHARACTER), "a character before they are enabled: refused");
        wgf_physics3d_priv_enable_characters();
        expect(wgf_body3d_set_type(walker, WGF_BODY3D_TYPE_CHARACTER) &&
                   wgf_body3d_get_type(walker) == WGF_BODY3D_TYPE_CHARACTER &&
                   wgf_body3d_set_shape(walker, WGF_BODY3D_SHAPE_CAPSULE, 0.4f, 1.8f, 0),
               "a character, a capsule");
        expect(fabsf(wgf_body3d_get_step_height(walker) - 0.3f) < 1e-6f && wgf_body3d_set_step_height(walker, 0.25f) &&
                   wgf_body3d_set_max_slope(walker, 0.7f) && fabsf(wgf_body3d_get_max_slope(walker) - 0.7f) < 1e-6f &&
                   !wgf_body3d_set_max_slope(walker, 2.0f) && !wgf_body3d_set_step_height(walker, -1.0f),
               "its step and slope, set and refused");
        step(120);
        at = wgf_actor_get_position(walker);
        expect(wgf_body3d_is_grounded(walker) && fabsf(at.y - 0.9f) < 0.05f &&
                   wgf_body3d_get_ground_normal(walker).y > 0.99f,
               "fallen to the floor, standing on it");
        wgf_body3d_set_velocity(walker, 2, 0, 0);
        step(60);
        at = wgf_actor_get_position(walker);
        expect(at.x > 71.8f && at.x < 72.2f && fabsf(at.y - 0.9f) < 0.05f, "walked 2 m in a second");
        step(120);
        at = wgf_actor_get_position(walker);
        expect(at.x < 73.2f && at.x > 72.9f, "stopped by the wall");
        expect(wgf_physics3d_cast_ray(70, 0.9f, 0, 1, 0, 0, 10, 0x7FFF, found, 8, NULL, 0) >= 1 && found[0] == walker,
               "a ray finds the character");
        wgf_body3d_set_velocity(walker, 0, 0, 0);
        wgf_actor_set_position(walker, 66, 0.9f, 3);
        step(1);
        expect(fabsf(wgf_actor_get_position(walker).z - 3.0f) < 0.05f, "placed somewhere new by the application");
        wgf_body3d_set_velocity(walker, 0, 5, 0);
        step(10);
        expect(!wgf_body3d_is_grounded(walker) && wgf_actor_get_position(walker).y > 1.3f,
               "a jump, away from the wall: in the air");
        step(90);
        expect(wgf_body3d_is_grounded(walker) && fabsf(wgf_actor_get_position(walker).y - 0.9f) < 0.05f &&
                   fabsf(wgf_body3d_get_velocity(walker).y) < 1e-4f,
               "and down again, still");
    }
    asleep(layer);
    stopped(layer);
    { /* a hull read from a model under its actor, by a scene file's line and by the call: a crate of 1 with a hidden
         one of 3 a side under it, resting on the floor as the hidden one would */
        const wgf_scene_file_t file = load_scene("scenes/crate.scene",
                                                 "wgf-scene 2\n"
                                                 "actor crate\n  model cube=1,1,1\n  transform position=70,4,-60\n"
                                                 "  body3d type=dynamic shape=convex model=\"@./a shape\"\nend\n"
                                                 "actor \"crate/a shape\"\n  model cube=3,3,3 visible=false\nend\n"
                                                 "actor bare\n  model cube=1,1,1\n  transform position=78,4,-60\n"
                                                 "  body3d type=dynamic shape=convex model=@./none\nend\n"
                                                 "actor small\n  model cube=5,1,5\n  transform position=88,4,-60\n"
                                                 "  body3d type=dynamic shape=convex\nend\n"
                                                 "actor small/post\n  model cube=1,2,1\nend\n");
        wgf_actor_t crate, shape, bare, small, post;
        expect(wgf_scene_file_spawn(file, layer) == 3, "crates from a scene file");
        crate = wgf_actor_find(layer, "crate");
        shape = wgf_actor_find(crate, "a shape");
        bare = wgf_actor_find(layer, "bare");
        small = wgf_actor_find(layer, "small");
        post = wgf_actor_find(small, "post");
        expect(wgf_body3d_get_model(crate) == shape, "a line's model, before its body is created");
        expect(wgf_body3d_get_model(small) == 0 && wgf_body3d_set_model(small, post) &&
                   wgf_body3d_get_model(small) == post && !wgf_body3d_set_model(small, 12345) &&
                   !wgf_body3d_set_model(post, small) && wgf_body3d_get_model(small) == post,
               "a body's model set; what isn't an actor, and an actor without a body: refused");
        step(240);
        if (getenv("WGF_TEST_SHOW"))
            printf("crate %g bare %g small %g\n", wgf_actor_get_position(crate).y, wgf_actor_get_position(bare).y,
                   wgf_actor_get_position(small).y);
        expect(wgf_body3d_get_model(crate) == shape && fabsf(wgf_actor_get_position(crate).y - 1.5f) < 0.06f,
               "a crate rests on the hidden model's hull");
        expect(fabsf(wgf_actor_get_position(bare).y - 0.5f) < 0.06f, "a model that isn't there: its own hull");
        expect(fabsf(wgf_actor_get_position(small).y - 1.0f) < 0.06f, "and one set by the call");
        expect(strstr(wgf_world_dump(), "body3d type=dynamic shape=convex model=\"@./a shape\" ") != NULL,
               "dumped as it is written");
        wgf_actor_destroy(shape, WGF_ACTOR_DESTROY_CHILDREN);
        expect(wgf_body3d_get_model(crate) == 0 && wgf_body3d_set_shape(crate, WGF_BODY3D_SHAPE_CONVEX, 0, 0, 0),
               "its model destroyed");
        step(240);
        expect(fabsf(wgf_actor_get_position(crate).y - 0.5f) < 0.06f, "created again from its own");
        wgf_actor_destroy(crate, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(bare, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(small, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_resource_release(file);
    }
    wgf_gfx_priv_stop();
    expect(!wgf_actor_has_component(ball, WGF_COMPONENT_BODY3D), "stopped with gfx");
    wgf_core_priv_shutdown();
    return failures == 0 ? 0 : 1;
}
