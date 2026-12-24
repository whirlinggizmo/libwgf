#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_actor.h"
#include "wgf_body2d.h"
#include "wgf_component.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_priv.h"
#include "wgf_fs.h"
#include "wgf_joint2d.h"
#include "wgf_log.h"
#include "wgf_physics2d.h"
#include "wgf_scene_file.h"
#include "wgf_layer2d.h"
#include "wgf_resource.h"
#include "wgf_time.h"
#include "wgf_world.h"
#include "render/wgf_gfx_render_priv.h"
#include "wgf_physics2d_enable_priv.h"

/* 2D physics, headless: refused before it starts; a ball falling onto a floor (y down) and coming
 * to rest, its actor set where the world placed it; asleep; placed somewhere new and pushed; a
 * sensor notifying both of an overlap; layers and masks; a kinematic body pushing a dynamic one;
 * a chain's one side; the queries; contacts; a scene file's body2d line and the dump writing it back;
 * joints; a character; and a pile of turned boxes the same to the bit on every target. */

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

static wgf_actor_t put(wgf_actor_t parent, float x, float y)
{
    const wgf_actor_t actor = wgf_actor_create();
    wgf_actor_set_parent(actor, parent);
    wgf_actor_set_position(actor, x, y, 0.0f);
    return actor;
}

static wgf_actor_t body(wgf_actor_t parent, float x, float y, wgf_body2d_type_t type, wgf_body2d_shape_t shape,
                        float sx, float sy)
{
    const wgf_actor_t actor = put(parent, x, y);
    wgf_actor_add_component(actor, WGF_COMPONENT_BODY2D);
    wgf_body2d_set_type(actor, type);
    wgf_body2d_set_shape(actor, shape, sx, sy);
    return actor;
}

static void show(const char *what, wgf_actor_t a)
{
    if (getenv("WGF_TEST_SHOW")) {
        const wgf_vec3_t p = wgf_actor_get_position(a);
        const wgf_vec2_t v = wgf_body2d_get_velocity(a);
        printf("%s: %.3f, %.3f v %.3f, %.3f grounded %d\n", what, p.x, p.y, v.x, v.y, wgf_body2d_is_grounded(a));
    }
}

static int events[4 * 512];
static int event_count;

static void take(void)
{
    event_count = wgf_world_pop_events(events, 4 * 512) / 4;
}

static bool told(wgf_world_event_t event, wgf_actor_t a, wgf_actor_t b)
{
    int i;
    for (i = 0; i < event_count; i++) {
        if (events[4 * i] == (int)event && events[4 * i + 1] == (int)a && events[4 * i + 2] == (int)b) return true;
    }
    return false;
}

/* Steps until `event` of `a` by `b` is told, up to `most` ticks: whether it was. */
static bool wait_for(wgf_world_event_t event, wgf_actor_t a, wgf_actor_t b, int most)
{
    int i;
    for (i = 0; i < most; i++) {
        step(1);
        take();
        if (told(event, a, b)) return true;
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

static const char *ramp =
    "wgf-scene 2\n"
    "actor ramp\n"
    "  transform position=40,0,0\n"
    "  body2d type=static shape=chain points=-4,0,0,1,4,1 friction=0.3 collision_layer=2 collision_mask=3\n"
    "end\n"
    "actor hinge\n"
    "  transform position=60,-20,0\n"
    "  body2d type=static shape=box size=0.2,0.2\n"
    "end\n"
    "actor flap\n"
    "  transform position=61,-20,0\n"
    "  body2d shape=box size=2,0.2\n"
    "  joint2d type=revolute target=hinge anchor=-1,0 limits=-0.5,0.5 spring=2,0.5 break_force=1000\n"
    "end\n"
    "actor crate\n"
    "  transform position=40,-3,0\n"
    "  body2d shape=polygon points=-0.5,-0.5,0.5,-0.5,0,0.5 mass=3 bounce=0.25 rolling_resistance=0.5 damping=0.1,0.2 "
    "gravity_scale=2 "
    "fixed_rotation=true bullet=true\n"
    "end\n";

static uint32_t bits(float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof(u));
    return u;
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

/* Bodies whose actors are paused and disabled (y down, gravity 9.81): a paused one stays, solid, its
 * contacts kept, and goes on as it was; a disabled one is out of the world until it is enabled. */
static void stopped(wgf_actor_t layer)
{
    const wgf_actor_t level = put(layer, 0, 0);
    const wgf_actor_t floor = body(level, 900, 10, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 60, 1);
    wgf_actor_t a, b, gate, lift, hero, found[4];
    float was;
    wgf_physics2d_set_gravity(0, 9.81f);

    /* paused in the air: still, its velocity retained, solid under another; then on as it was */
    a = body(level, 880, -5, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_BOX, 2, 1);
    step(20);
    was = wgf_body2d_get_velocity(a).y;
    wgf_actor_set_paused(a, true);
    step(1);
    expect(was > 3.0f && wgf_body2d_get_velocity(a).y == was, "paused: its velocity retained");
    was = y_of(a);
    b = body(level, 880, was - 2, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_BOX, 1, 1);
    wgf_body2d_set_mass(b, 500);
    step(120);
    expect(y_of(a) == was && wgf_actor_get_position(a).x == 880.0f, "it stays, struck by a heavy one");
    expect(fabsf(y_of(b) - (was - 1.0f)) < 0.05f, "which rests on it");
    expect(wgf_body2d_add_impulse(a, 2, 0) && wgf_body2d_get_velocity(a).x == 0.0f, "a push waits");
    wgf_actor_set_paused(a, false);
    step(1);
    expect(wgf_body2d_get_velocity(a).y > 2.0f && fabsf(wgf_body2d_get_velocity(a).x - 1.0f) < 0.2f,
           "resumed: falling as it was, and pushed");
    step(200);
    expect(y_of(a) > 8.4f, "to the floor");
    wgf_actor_destroy(b, WGF_ACTOR_DESTROY_CHILDREN);
    step(60);

    /* resting, paused and resumed: its contact neither ends nor begins again */
    drain();
    wgf_actor_set_paused(a, true);
    step(30);
    wgf_actor_set_paused(a, false);
    step(30);
    take();
    expect(!told(WGF_WORLD_EVENT_CONTACT_END, a, floor) && !told(WGF_WORLD_EVENT_CONTACT_BEGIN, a, floor),
           "paused at rest, its contact goes on");

    /* disabled: what rested on it falls, nothing finds it; and back where it was placed meanwhile */
    b = body(level, wgf_actor_get_position(a).x, y_of(a) - 1.0f, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_BOX, 1, 1);
    step(200);
    expect(wgf_body2d_is_sleeping(b), "asleep on it");
    drain();
    was = y_of(b);
    wgf_actor_set_enabled(a, false);
    step(60);
    take();
    expect(told(WGF_WORLD_EVENT_CONTACT_END, a, b) && told(WGF_WORLD_EVENT_CONTACT_END, a, floor),
           "disabled: its contacts end");
    expect(y_of(b) > was + 0.9f, "what rested on it falls");
    expect(wgf_physics2d_cast_ray(wgf_actor_get_position(a).x, 0, 0, 1, 20, 0x7FFF, found, 4, NULL, 0) >= 1 &&
               found[0] == b,
           "a ray passes it");
    wgf_actor_set_position(a, 890, 0, 0);
    wgf_body2d_set_velocity(a, 0, -3);
    step(10);
    expect(y_of(a) == 0.0f, "it isn't moved");
    wgf_actor_set_enabled(a, true);
    step(1);
    expect(fabsf(wgf_actor_get_position(a).x - 890.0f) < 0.01f && wgf_body2d_get_velocity(a).y < -2.5f,
           "enabled: where it was placed, at the velocity set meanwhile");
    step(200);
    expect(fabsf(y_of(a) - 9.0f) < 0.05f, "and falls to the floor");

    /* a setting changed, and its actor destroyed, while it is stopped; and one never yet created */
    wgf_actor_set_enabled(a, false);
    step(2);
    wgf_body2d_set_shape(a, WGF_BODY2D_SHAPE_CIRCLE, 0.5f, 0);
    step(2);
    wgf_actor_set_enabled(a, true);
    step(30);
    expect(fabsf(y_of(a) - 9.0f) < 0.05f, "created again once it is enabled");
    wgf_actor_set_paused(a, true);
    step(2);
    wgf_body2d_set_shape(a, WGF_BODY2D_SHAPE_CIRCLE, 0.25f, 0);
    step(30);
    expect(fabsf(y_of(a) - 9.0f) < 0.05f, "created again while it is paused, it stays");
    wgf_actor_destroy(a, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_set_enabled(b, false);
    step(2);
    wgf_actor_destroy(b, WGF_ACTOR_DESTROY_CHILDREN);
    a = body(level, 895, 0, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_BOX, 1, 1);
    wgf_actor_set_enabled(a, false);
    step(10);
    expect(y_of(a) == 0.0f, "disabled before its first tick, it doesn't fall");
    wgf_actor_set_enabled(a, true);
    step(10);
    expect(y_of(a) > 0.05f, "until it is enabled");
    wgf_actor_set_position(a, 895, 9, 0);

    /* a kinematic body by its velocity, and a sensor */
    lift = body(level, 910, 5, WGF_BODY2D_TYPE_KINEMATIC, WGF_BODY2D_SHAPE_BOX, 3, 0.5f);
    wgf_body2d_set_velocity(lift, 0, -1);
    step(60);
    was = y_of(lift);
    wgf_actor_set_paused(lift, true);
    step(60);
    expect(y_of(lift) == was && wgf_body2d_get_velocity(lift).y == -1.0f, "a kinematic body paused stands");
    wgf_actor_set_paused(lift, false);
    step(60);
    expect(fabsf(y_of(lift) - (was - 1.0f)) < 0.05f, "and goes on");
    wgf_actor_set_enabled(lift, false);
    step(5);
    wgf_actor_set_position(lift, 912, 3, 0);
    wgf_actor_set_enabled(lift, true);
    step(1);
    expect(fabsf(y_of(lift) - 3.0f) < 0.05f && wgf_actor_get_position(lift).x == 912.0f,
           "enabled elsewhere, it is there");
    gate = body(level, 895, 9, WGF_BODY2D_TYPE_SENSOR, WGF_BODY2D_SHAPE_BOX, 3, 3);
    step(5);
    drain();
    wgf_actor_set_enabled(gate, false);
    step(5);
    take();
    expect(told(WGF_WORLD_EVENT_TRIGGER_EXIT, gate, a), "a sensor disabled: what was in it leaves");
    wgf_actor_set_enabled(gate, true);
    step(5);
    take();
    expect(told(WGF_WORLD_EVENT_TRIGGER_ENTER, gate, a), "and enters again");

    /* a character */
    hero = body(level, 920, 8, WGF_BODY2D_TYPE_CHARACTER, WGF_BODY2D_SHAPE_CAPSULE, 0.3f, 1.8f);
    step(60);
    wgf_body2d_set_velocity(hero, 2, 0);
    wgf_actor_set_paused(hero, true);
    was = wgf_actor_get_position(hero).x;
    step(30);
    expect(wgf_actor_get_position(hero).x == was && wgf_body2d_get_velocity(hero).x == 2.0f,
           "a character paused stands");
    wgf_actor_set_paused(hero, false);
    drain();
    step(30);
    expect(wgf_actor_get_position(hero).x > was + 0.9f, "and walks on");
    wgf_actor_set_enabled(hero, false);
    step(5);
    take();
    expect(told(WGF_WORLD_EVENT_CONTACT_END, hero, floor), "disabled, its contacts end");
    expect(wgf_physics2d_cast_ray(wgf_actor_get_position(hero).x, 0, 0, 1, 20, 0x7FFF, found, 4, NULL, 0) == 1 &&
               found[0] == floor,
           "a ray passes it");
    wgf_actor_set_enabled(hero, true);
    step(5);
    expect(wgf_body2d_is_grounded(hero), "enabled, it stands again");

    /* a joint to a body disabled lets go of the other until it is back */
    b = body(level, 905, 0, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 1, 1);
    hero = body(level, 906, 0, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_CIRCLE, 0.25f, 0);
    wgf_actor_add_component(hero, WGF_COMPONENT_JOINT2D);
    wgf_joint2d_set_type(hero, WGF_JOINT2D_TYPE_WELD);
    wgf_joint2d_set_target(hero, b);
    step(60);
    expect(fabsf(y_of(hero)) < 0.1f, "welded");
    wgf_actor_set_paused(hero, true);
    step(10);
    wgf_actor_set_paused(hero, false);
    step(60);
    expect(fabsf(y_of(hero)) < 0.1f, "welded still, once paused");
    wgf_actor_set_enabled(b, false);
    step(15);
    expect(y_of(hero) > 0.2f, "loose, its target disabled");
    wgf_actor_set_enabled(b, true);
    step(300);
    expect(fabsf(y_of(hero)) < 0.2f, "and welded again");
    wgf_actor_destroy(level, WGF_ACTOR_DESTROY_CHILDREN);
    step(2);
}

int main(void)
{
    wgf_actor_t layer, floor_actor, ball, gate, pusher, crate, ground = 0, found[8];
    wgf_vec2_t at;
    float hits[10];
    int i;

    wgf_core_priv_init();
    wgf_log_set_level(WGF_LOG_LEVEL_ERROR); /* the refusals log, on purpose */
    expect(wgf_gfx_priv_start(), "gfx");
    layer = wgf_layer2d_create();

    /* before physics is enabled, then before it starts */
    ball = put(layer, 0, -5);
    expect(!wgf_actor_add_component(ball, WGF_COMPONENT_BODY2D) && !wgf_actor_has_component(ball, WGF_COMPONENT_BODY2D),
           "a body before physics is enabled: refused");
    expect(!wgf_physics2d_set_gravity(0, 9.81f) && !wgf_physics2d_set_units_per_meter(2.0f),
           "as a set of its gravity or its units is");
    wgf_physics2d_priv_enable();
    expect(wgf_physics2d_get_units_per_meter() == 1.0f && wgf_physics2d_get_gravity().y == 9.81f,
           "its units and gravity, as it will start");
    expect(!wgf_physics2d_set_units_per_meter(0.0f) && !wgf_physics2d_set_units_per_meter(NAN) &&
               wgf_physics2d_set_units_per_meter(2.0f) && wgf_physics2d_get_gravity().y == 19.62f &&
               wgf_physics2d_set_units_per_meter(1.0f),
           "units a meter: refused for none, the default gravity in them");

    /* started; a ball onto a floor, y down */
    expect(wgf_physics2d_set_gravity(0, 9.81f) && wgf_physics2d_get_gravity().y == 9.81f, "started, by its gravity");
    expect(!wgf_physics2d_set_units_per_meter(32.0f), "units after it started: refused");
    floor_actor = body(layer, 0, 0.5f, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 200, 1);
    expect(wgf_actor_has_component(floor_actor, WGF_COMPONENT_BODY2D), "a static floor");
    expect(wgf_actor_add_component(ball, WGF_COMPONENT_BODY2D) &&
               wgf_body2d_set_shape(ball, WGF_BODY2D_SHAPE_CIRCLE, 0.5f, 0),
           "a dynamic ball");
    expect(wgf_body2d_get_type(ball) == WGF_BODY2D_TYPE_DYNAMIC &&
               wgf_body2d_get_shape(ball) == WGF_BODY2D_SHAPE_CIRCLE &&
               wgf_body2d_get_size(ball).x == 0.5f && wgf_body2d_get_friction(ball) == 0.6f &&
               wgf_body2d_get_collision_mask(ball) == 0x7FFF && wgf_body2d_get_collision_layer(ball) == 1 &&
               wgf_body2d_get_gravity_scale(ball) == 1.0f && !wgf_body2d_is_fixed_rotation(ball) &&
               !wgf_body2d_is_bullet(ball) && wgf_body2d_get_rolling_resistance(ball) == 0.0f,
           "its settings, its defaults");
    expect(!wgf_body2d_set_collision_layer(ball, 0) && !wgf_body2d_set_collision_mask(ball, 0x8000) &&
               !wgf_body2d_set_type(ball, (wgf_body2d_type_t)9) && !wgf_body2d_set_mass(ball, -1.0f) &&
               !wgf_body2d_set_shape(ball, (wgf_body2d_shape_t)7, 1, 1),
           "a layer, a mask, a type, a mass, a shape that isn't one: refused");
    expect(!wgf_body2d_is_sleeping(ball), "not yet created: not asleep");
    wgf_core_priv_set_suspended(true); /* the game suspended (wgf_loop_set_suspended): no steps */
    step(30);
    expect(wgf_actor_get_position(ball).y == -5.0f, "suspended: not fallen");
    wgf_core_priv_set_suspended(false);
    step(2);
    expect(wgf_actor_get_position(ball).y > -5.0f && !wgf_body2d_is_sleeping(ball), "falling down the screen");
    step(180);
    at = wgf_vec2_make(wgf_actor_get_position(ball).x, wgf_actor_get_position(ball).y);
    expect(fabsf(at.y + 0.5f) < 0.02f && fabsf(at.x) < 0.01f, "at rest on the floor");
    expect(fabsf(wgf_body2d_get_velocity(ball).y) < 0.05f, "still");
    step(90);
    expect(wgf_body2d_is_sleeping(ball) && !wgf_body2d_is_sleeping(floor_actor) && !wgf_body2d_is_sleeping(layer),
           "still for a while: asleep; a static body, and no body, are not");

    /* placed somewhere new by the application, and pushed */
    wgf_actor_set_position(ball, 3, -2, 0);
    step(1);
    expect(fabsf(wgf_actor_get_position(ball).x - 3.0f) < 0.01f && wgf_actor_get_position(ball).y > -2.0f,
           "set by the application: the body there, falling");
    expect(wgf_body2d_add_impulse(ball, 5, 0), "an impulse");
    step(1);
    expect(wgf_body2d_get_velocity(ball).x > 1.0f && !wgf_body2d_is_sleeping(ball), "an impulse pushed it, awake");
    wgf_body2d_set_velocity(ball, 0, 0);
    wgf_body2d_set_spin(ball, 0);
    expect(fabsf(wgf_body2d_get_velocity(ball).x) < 1e-4f && wgf_body2d_get_spin(ball) == 0.0f, "its velocity set");

    /* a sensor, telling both */
    gate = body(layer, -6, -2, WGF_BODY2D_TYPE_SENSOR, WGF_BODY2D_SHAPE_BOX, 2, 1);
    wgf_body2d_set_collision_layer(gate, 8);
    wgf_world_pop_events(NULL, 0);
    step(1);
    wgf_actor_set_position(ball, -6, -4, 0);
    wgf_body2d_set_collision_layer(ball, 2);
    expect(wait_for(WGF_WORLD_EVENT_TRIGGER_ENTER, gate, ball, 90) && told(WGF_WORLD_EVENT_TRIGGER_ENTER, ball, gate),
           "a ball falling into a sensor: both notified");
    for (i = 0; i < event_count; i++) {
        if (events[4 * i + 1] == (int)gate && events[4 * i] == WGF_WORLD_EVENT_TRIGGER_ENTER)
            expect(events[4 * i + 3] == 2, "the gate informed of the ball's layer");
    }
    expect(!told(WGF_WORLD_EVENT_TRIGGER_ENTER, gate, floor_actor), "a sensor doesn't report a static body");
    expect(wait_for(WGF_WORLD_EVENT_TRIGGER_EXIT, gate, ball, 120), "and left");

    /* layers and masks: two bodies meet when either one's mask has the other's layer */
    {
        int pass;
        for (pass = 0; pass < 3; pass++) { /* the gate's mask alone, the ball's alone, neither */
            bool entered;
            wgf_body2d_set_collision_mask(gate, pass == 0 ? 2 : 1);
            wgf_body2d_set_collision_mask(ball, pass == 1 ? 8 : 1);
            wgf_actor_set_position(ball, -6, -4, 0);
            wgf_body2d_set_velocity(ball, 0, 0);
            wgf_world_pop_events(NULL, 0);
            entered = wait_for(WGF_WORLD_EVENT_TRIGGER_ENTER, gate, ball, 90);
            expect(entered == (pass < 2), pass == 0   ? "the gate's mask has the ball's layer: they meet"
                                          : pass == 1 ? "the ball's mask has the gate's layer: they meet"
                                                      : "neither mask has the other's layer: they don't meet");
            wait_for(WGF_WORLD_EVENT_TRIGGER_EXIT, gate, ball, 120);
        }
        wgf_body2d_set_collision_mask(ball, 0x7FFF);
    }

    /* contacts: a ball landing on the floor, reported to both, and lifted off */
    wgf_actor_set_position(ball, 10, -3, 0);
    wgf_body2d_set_velocity(ball, 0, 0);
    wgf_world_pop_events(NULL, 0);
    expect(wait_for(WGF_WORLD_EVENT_CONTACT_BEGIN, ball, floor_actor, 120) &&
               told(WGF_WORLD_EVENT_CONTACT_BEGIN, floor_actor, ball),
           "a ball landing on the floor: a contact, reported to both");
    wgf_actor_set_position(ball, 10, -6, 0);
    expect(wait_for(WGF_WORLD_EVENT_CONTACT_END, ball, floor_actor, 30), "lifted off: the contact ended");

    /* a kinematic body pushing a dynamic one */
    pusher = body(layer, 16, -0.5f, WGF_BODY2D_TYPE_KINEMATIC, WGF_BODY2D_SHAPE_BOX, 1, 1);
    crate = body(layer, 18, -0.5f, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_BOX, 1, 1);
    step(30);
    for (i = 0; i < 60; i++) {
        wgf_actor_set_position(pusher, 16.0f + 3.0f * (float)(i + 1) / 60.0f, -0.5f, 0);
        step(1);
    }
    expect(wgf_actor_get_position(pusher).x == 19.0f && wgf_actor_get_position(crate).x > 19.9f,
           "the kinematic body went where it was moved, pushing the crate");

    /* a kinematic body moved by its velocity, its actor following; moved by its actor between, then by its
       velocity again; a sensor by its velocity; a static body refusing one */
    expect(wgf_body2d_set_velocity(pusher, 2, 0) && wgf_body2d_get_velocity(pusher).x == 2.0f, "a kinematic velocity");
    step(30);
    expect(fabsf(wgf_actor_get_position(pusher).x - 20.0f) < 0.01f && wgf_actor_get_position(crate).x > 20.4f,
           "moved by it, its actor following, pushing the crate");
    wgf_actor_set_position(pusher, 30, -0.5f, 0);
    step(1);
    expect(fabsf(wgf_actor_get_position(pusher).x - 30.0f) < 0.01f && wgf_body2d_get_velocity(pusher).x == 2.0f,
           "moved by its actor for a tick, its velocity given back");
    step(30);
    expect(fabsf(wgf_actor_get_position(pusher).x - 31.0f) < 0.01f, "then by its velocity again");
    wgf_body2d_set_velocity(pusher, 0, 0);
    step(10);
    expect(fabsf(wgf_actor_get_position(pusher).x - 31.0f) < 0.01f, "stopped");
    {
        const wgf_actor_t zone = body(layer, 40, -10, WGF_BODY2D_TYPE_SENSOR, WGF_BODY2D_SHAPE_BOX, 1, 1);
        expect(wgf_body2d_set_velocity(zone, 0, 3), "a sensor's velocity, before it is created");
        step(60);
        expect(fabsf(wgf_actor_get_position(zone).y + 7.05f) < 0.06f, "a sensor moved by it");
        wgf_actor_destroy(zone, WGF_ACTOR_DESTROY_CHILDREN);
    }
    expect(!wgf_body2d_set_velocity(floor_actor, 1, 0) && !wgf_body2d_set_spin(floor_actor, 1) &&
               wgf_body2d_get_velocity(floor_actor).x == 0.0f,
           "a static body: refused");

    /* a chain, one-sided: listed left to right, its top is solid */
    {
        const float line[] = {20, 0, 30, 0};
        ground = body(layer, 0, -10, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_CHAIN, 1, 1);
        expect(!wgf_body2d_set_points(ground, line, 3) && !wgf_body2d_set_points(ground, line, 2) &&
                   wgf_body2d_set_points(ground, line, 4) && wgf_body2d_get_points(ground, NULL, 0) == 4,
               "a chain's points, an odd count and too few refused");
        wgf_actor_set_position(ball, 25, -13, 0);
        wgf_body2d_set_velocity(ball, 0, 0);
        step(120);
        expect(fabsf(wgf_actor_get_position(ball).y + 10.5f) < 0.02f, "a ball landing on the chain's top");
        wgf_actor_set_position(ball, 25, -9.4f, 0);
        wgf_body2d_set_velocity(ball, 0, -12);
        step(30);
        expect(wgf_actor_get_position(ball).y < -10.6f, "and passing up through it from below");
        step(120);
        expect(fabsf(wgf_actor_get_position(ball).y + 10.5f) < 0.02f, "landing on it again");
    }

    /* queries: the world as its last tick left it */
    {
        const int n = wgf_physics2d_cast_ray(25, -20, 0, 1, 30, 0x7FFF, found, 8, hits, 10);
        expect(n >= 2 && found[0] == ball && found[1] == ground && fabsf(hits[1] + 11.0f) < 0.03f &&
                   fabsf(hits[3] + 1.0f) < 1e-3f && fabsf(hits[4] - 9.0f) < 0.03f,
               "a ray down: the ball first, its top, an up normal, its distance; then the chain");
        expect(wgf_physics2d_cast_ray(25, -20, 0, 1, 30, 4, found, 8, NULL, 0) == 0, "a mask meeting none: none");
        expect(wgf_physics2d_cast_ray(-6, -10, 0, 1, 20, 0x7FFF, found, 8, NULL, 0) == 1 && found[0] == floor_actor,
               "a ray through the gate meets the floor, never a sensor");
        expect(wgf_physics2d_cast_circle(22, -10.5f, 0.25f, 1, 0, 10, 0x7FFF, found, 8, hits, 10) >= 1 &&
                   found[0] == ball && fabsf(hits[4] - 2.25f) < 0.05f,
               "a circle swept across meets the ball");
        expect(wgf_physics2d_overlap_circle(25, -10.5f, 1, 0x7FFF, found, 8) == 2 &&
                   found[0] == (ball < ground ? ball : ground),
               "the bodies overlapping a circle, in order of handle");
        expect(wgf_physics2d_overlap_box(18, -0.5f, 30, 0.2f, 0x7FFF, found, 1) == 1, "as many as fit");
        expect(wgf_physics2d_overlap_box(25, -50, 1, 1, 0x7FFF, found, 8) == 0 &&
                   wgf_physics2d_cast_ray(25, -20, 0, 0, 30, 0x7FFF, found, 8, NULL, 0) == 0 &&
                   wgf_physics2d_overlap_circle(25, -10.5f, 0, 0x7FFF, found, 8) == 0,
               "nothing there, no direction, no size: none");
    }

    /* a scene file's body2d lines, and the dump writing them back */
    {
        wgf_scene_file_t scene_file;
        wgf_actor_t ramp_actor, scene_crate;
        const char *dump;
        float points[8];
        double began;
        write_file("scenes/ramp.scene", ramp);
        scene_file = wgf_scene_file_create("scenes/ramp.scene");
        began = wgf_time_get_seconds();
        while (wgf_resource_get_status(scene_file) == WGF_RESOURCE_STATUS_PENDING &&
               wgf_time_get_seconds() - began < 30.0) {
            wgf_core_priv_update();
        }
        expect(wgf_scene_file_spawn(scene_file, layer) == 4,
               "a scene file's ramp, flap and its hinge, and crate");
        ramp_actor = wgf_layer2d_find_actor(layer, "ramp");
        scene_crate = wgf_layer2d_find_actor(layer, "crate");
        expect(wgf_body2d_get_type(ramp_actor) == WGF_BODY2D_TYPE_STATIC &&
                   wgf_body2d_get_shape(ramp_actor) == WGF_BODY2D_SHAPE_CHAIN &&
                   wgf_body2d_get_points(ramp_actor, points, 8) == 6 && points[3] == 1.0f &&
                   wgf_body2d_get_collision_layer(ramp_actor) == 2 && wgf_body2d_get_collision_mask(ramp_actor) == 3 &&
                   fabsf(wgf_body2d_get_friction(ramp_actor) - 0.3f) < 1e-6f,
               "a chain from a scene file line");
        expect(wgf_body2d_get_shape(scene_crate) == WGF_BODY2D_SHAPE_POLYGON &&
                   wgf_body2d_get_mass(scene_crate) == 3.0f &&
                   wgf_body2d_get_bounce(scene_crate) == 0.25f && wgf_body2d_get_damping(scene_crate).y == 0.2f &&
                   wgf_body2d_get_rolling_resistance(scene_crate) == 0.5f &&
                   wgf_body2d_get_gravity_scale(scene_crate) == 2.0f && wgf_body2d_is_fixed_rotation(scene_crate) &&
                   wgf_body2d_is_bullet(scene_crate),
               "a polygon from a scene file line, every key");
        step(2);
        expect(wgf_joint2d_get_target(wgf_layer2d_find_actor(layer, "flap")) == wgf_layer2d_find_actor(layer,
               "hinge") &&
                   wgf_joint2d_get_limits(wgf_layer2d_find_actor(layer, "flap")).y == 0.5f,
               "a joint from a scene file line, its target found by name");
        dump = wgf_world_dump();
        if (getenv("WGF_TEST_SHOW")) printf("%s", dump);
        expect(strstr(dump, "body2d type=static shape=chain points=-4,0,0,1,4,1 mass=0 friction=0.300000012") != NULL &&
                   strstr(dump, "collision_layer=2 collision_mask=3") != NULL &&
                   strstr(dump, "rolling_resistance=0.5 gravity_scale=2 fixed_rotation=true bullet=true") != NULL &&
                   strstr(dump, "joint2d type=revolute target=hinge anchor=-1,0 limits=-0.5,0.5 limited=true "
                                "spring=2,0.5 break_force=1000") != NULL,
               "the dump writes them back");
        wgf_actor_destroy(ramp_actor, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(scene_crate, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(wgf_layer2d_find_actor(layer, "flap"), WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(wgf_layer2d_find_actor(layer, "hinge"), WGF_ACTOR_DESTROY_CHILDREN);
    }

    /* a body destroyed while it touches: the contact ended to the other */
    wgf_world_pop_events(NULL, 0);
    wgf_actor_destroy(crate, WGF_ACTOR_DESTROY_CHILDREN);
    step(1);
    take();
    expect(told(WGF_WORLD_EVENT_CONTACT_END, floor_actor, crate), "a crate destroyed on the floor: its contact ended");

    /* joints */
    {
        wgf_actor_t bob, door, spinner, hanging, lift, chassis, wheels[2], welded, weak, plank, post;
        float d;
        /* a pendulum: held to the world 5 to its left, swinging down */
        bob = body(layer, 205, -30, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_CIRCLE, 0.5f, 0);
        expect(!wgf_joint2d_set_type(bob, WGF_JOINT2D_TYPE_WELD), "a joint before the component: refused");
        expect(wgf_actor_add_component(bob, WGF_COMPONENT_JOINT2D) &&
                   wgf_joint2d_get_type(bob) == WGF_JOINT2D_TYPE_REVOLUTE && wgf_joint2d_get_target(bob) == 0 &&
                   !wgf_joint2d_is_limited(bob) && wgf_joint2d_get_motor(bob).y == 0.0f && !wgf_joint2d_is_broken(bob),
               "a joint, its defaults");
        expect(wgf_joint2d_set_anchor(bob, -5, 0) && wgf_joint2d_get_anchor(bob).x == -5.0f &&
                   !wgf_joint2d_set_target(bob, bob) && !wgf_joint2d_set_type(bob, (wgf_joint2d_type_t)5) &&
                   !wgf_joint2d_set_limits(bob, 1, 0) && !wgf_joint2d_set_motor(bob, 1, -1) &&
                   !wgf_joint2d_set_spring(bob, -1, 0) && !wgf_joint2d_set_break_force(bob, -1),
               "its anchor; itself, a type, limits, a motor, a spring, a force that aren't: refused");
        step(40);
        at = wgf_vec2_make(wgf_actor_get_position(bob).x, wgf_actor_get_position(bob).y);
        d = sqrtf((at.x - 200) * (at.x - 200) + (at.y + 30) * (at.y + 30));
        expect(fabsf(d - 5.0f) < 0.05f && at.y > -28.0f && wgf_joint2d_get_angle(bob) > 0.3f,
               "a pendulum swinging down on its arm, its angle measured");

        /* a door, limited to a quarter turn */
        door = body(layer, 220, -30, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_BOX, 2, 0.2f);
        wgf_actor_add_component(door, WGF_COMPONENT_JOINT2D);
        wgf_joint2d_set_anchor(door, -1, 0);
        expect(wgf_joint2d_set_limits(door, 0, 0.7853982f) && wgf_joint2d_is_limited(door) &&
                   wgf_joint2d_get_limits(door).y == 0.7853982f,
               "a door's limits");
        step(90);
        expect(wgf_joint2d_get_angle(door) > 0.7f && wgf_joint2d_get_angle(door) < 0.80f, "it swings to its limit");

        /* a motor driving a wheel in the air */
        spinner = body(layer, 230, -30, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_CIRCLE, 0.5f, 0);
        wgf_body2d_set_gravity_scale(spinner, 0);
        wgf_actor_add_component(spinner, WGF_COMPONENT_JOINT2D);
        expect(wgf_joint2d_set_motor(spinner, 3, 100) && wgf_joint2d_get_motor(spinner).x == 3.0f, "a motor");
        step(60);
        expect(fabsf(wgf_body2d_get_spin(spinner) - 3.0f) < 0.05f, "turning at its speed");
        wgf_joint2d_set_motor(spinner, -2, 100); /* at once, the joint not created again */
        step(30);
        expect(fabsf(wgf_body2d_get_spin(spinner) + 2.0f) < 0.05f, "driven the other way at once");

        /* a rope: a distance joint of 3 to a point in the world */
        hanging = body(layer, 241, -30, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_CIRCLE, 0.3f, 0);
        wgf_actor_add_component(hanging, WGF_COMPONENT_JOINT2D);
        expect(wgf_joint2d_set_type(hanging, WGF_JOINT2D_TYPE_DISTANCE) &&
                   wgf_joint2d_set_target_anchor(hanging, 240, -30) &&
                   wgf_joint2d_set_length(hanging, 3) && wgf_joint2d_get_length(hanging) == 3.0f &&
                   wgf_joint2d_get_target_anchor(hanging).x == 240.0f,
               "a rope");
        wgf_body2d_set_damping(hanging, 0.5f, 0);
        step(300);
        at = wgf_vec2_make(wgf_actor_get_position(hanging).x, wgf_actor_get_position(hanging).y);
        d = sqrtf((at.x - 240) * (at.x - 240) + (at.y + 30) * (at.y + 30));
        expect(fabsf(d - 3.0f) < 0.05f && at.y > -27.2f &&
                   fabsf(wgf_joint2d_get_translation(hanging) - 3.0f) < 0.05f,
               "swung down, hanging 3 from its point, its length measured");

        /* a lift: prismatic, up its axis at its motor's speed, to its limit */
        lift = body(layer, 250, -30, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_BOX, 2, 0.3f);
        wgf_actor_add_component(lift, WGF_COMPONENT_JOINT2D);
        expect(wgf_joint2d_set_type(lift, WGF_JOINT2D_TYPE_PRISMATIC) && wgf_joint2d_get_axis(lift).x == 1.0f &&
                   wgf_joint2d_set_axis(lift, 0, -2) && wgf_joint2d_get_axis(lift).y == -1.0f &&
                   wgf_joint2d_set_limits(lift, 0, 4) && wgf_joint2d_set_motor(lift, 2, 1000),
               "a lift, its axis up");
        step(60);
        expect(fabsf(wgf_joint2d_get_translation(lift) - 2.0f) < 0.1f &&
                   fabsf(wgf_actor_get_position(lift).y + 32.0f) < 0.1f &&
                   fabsf(wgf_actor_get_position(lift).x - 250) < 0.01f,
               "risen 2 in a second, straight up");
        step(120);
        expect(fabsf(wgf_joint2d_get_translation(lift) - 4.0f) < 0.05f, "stopped at its limit");

        /* a car: two wheels on wheel joints, their springs its suspension, driven along the floor */
        chassis = body(layer, 50, -1.4f, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_BOX, 3, 0.5f);
        for (i = 0; i < 2; i++) {
            wheels[i] = body(layer, i == 0 ? 49.0f : 51.0f, -0.8f, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_CIRCLE,
                             0.4f, 0);
            wgf_body2d_set_friction(wheels[i], 1.0f);
            wgf_actor_add_component(wheels[i], WGF_COMPONENT_JOINT2D);
            wgf_joint2d_set_type(wheels[i], WGF_JOINT2D_TYPE_WHEEL);
            wgf_joint2d_set_target(wheels[i], chassis);
            wgf_joint2d_set_spring(wheels[i], 5, 0.7f);
            wgf_joint2d_set_motor(wheels[i], 8, 50);
        }
        expect(wgf_joint2d_get_target(wheels[0]) == chassis && wgf_joint2d_get_axis(wheels[0]).y == 1.0f &&
                   wgf_joint2d_get_spring(wheels[0]).x == 5.0f,
               "a car's wheels, their axis down");
        step(120);
        expect(wgf_actor_get_position(chassis).x > 55.0f && wgf_actor_get_position(chassis).y < -0.8f &&
                   fabsf(wgf_actor_get_position(wheels[0]).y + 0.4f) < 0.1f,
               "driven right along the floor on its wheels");

        /* a weld: held where it was created */
        welded = body(layer, 260, -30, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_BOX, 1, 1);
        wgf_actor_add_component(welded, WGF_COMPONENT_JOINT2D);
        wgf_joint2d_set_type(welded, WGF_JOINT2D_TYPE_WELD);
        step(60);
        expect(fabsf(wgf_actor_get_position(welded).y + 30.0f) < 0.02f, "welded to the world: held up");

        /* a joint pulled past its break force: broken, its event raised, the box falling */
        weak = body(layer, 270, -30, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_BOX, 1, 1);
        wgf_actor_add_component(weak, WGF_COMPONENT_JOINT2D);
        expect(wgf_joint2d_set_type(weak, WGF_JOINT2D_TYPE_WELD) && wgf_joint2d_set_break_force(weak, 20) &&
                   wgf_joint2d_get_break_force(weak) == 20.0f,
               "a weld that breaks at 20");
        wgf_world_pop_events(NULL, 0);
        step(30);
        take();
        expect(!wgf_joint2d_is_broken(weak) && fabsf(wgf_actor_get_position(weak).y + 30.0f) < 0.02f,
               "its weight under the force: held");
        wgf_body2d_set_mass(weak, 5);
        expect(wait_for(WGF_WORLD_EVENT_JOINT_BREAK, weak, 0, 30) && wgf_joint2d_is_broken(weak),
               "made heavier: broken, raised to it with the world");
        step(30);
        expect(wgf_actor_get_position(weak).y > -29.0f, "falling once broken");

        /* a target destroyed: the joint waits */
        post = body(layer, 280, -30, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 0.2f, 0.2f);
        plank = body(layer, 281, -30, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_BOX, 2, 0.2f);
        wgf_actor_add_component(plank, WGF_COMPONENT_JOINT2D);
        wgf_joint2d_set_target(plank, post);
        wgf_joint2d_set_anchor(plank, -1, 0);
        step(30);
        at = wgf_vec2_make(wgf_actor_get_position(plank).x, wgf_actor_get_position(plank).y);
        d = sqrtf((at.x - 280) * (at.x - 280) + (at.y + 30) * (at.y + 30));
        expect(fabsf(d - 1.0f) < 0.02f && at.y > -29.9f, "a plank swinging down from its post, held at its end");
        wgf_actor_destroy(post, WGF_ACTOR_DESTROY_CHILDREN);
        step(30);
        expect(wgf_actor_get_position(plank).y > -27.0f, "its post destroyed: let go");
        wgf_actor_destroy(plank, WGF_ACTOR_DESTROY_CHILDREN);
    }

    /* a pile of turned boxes, dropped, and settled, their poses hashed and held to one number on
       every target (Box2D's cross-platform determinism, and libwgf's own trigonometry) */
    {
        /* boxes alone: with balls among them, a box balanced on a ball rocks without end (in Box2D
           alone too), and keeps the pile awake */
        enum { BOXES = 40 };
        wgf_actor_t pile_layer = wgf_layer2d_create(), boxes[BOXES], pile_floor;
        uint32_t seed = 12345u, hash = 2166136261u;
        pile_floor = body(pile_layer, 100, 1, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 20, 2);
        body(pile_floor, -10.5f, -11, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 1, 20); /* walls, under it */
        body(pile_floor, 10.5f, -11, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 1, 20);
        for (i = 0; i < BOXES; i++) {
            float r[3];
            int k;
            for (k = 0; k < 3; k++) {
                seed = seed * 1664525u + 1013904223u;
                r[k] = (float)(seed >> 8) / 16777216.0f;
            }
            boxes[i] = body(pile_layer, 96.0f + 8.0f * r[0], -2.0f - 1.2f * (float)i, WGF_BODY2D_TYPE_DYNAMIC,
                            WGF_BODY2D_SHAPE_BOX, 0.4f + 0.4f * r[1], 0.6f);
            wgf_actor_set_rotation(boxes[i], 0, 0, 3.0f * r[2]);
        }
        step(600);
        {
            int asleep = 0;
            for (i = 0; i < BOXES; i++) asleep += wgf_body2d_is_sleeping(boxes[i]) ? 1 : 0;
            expect(asleep == BOXES, "the pile settled: every box asleep");
        }
        for (i = 0; i < BOXES; i++) {
            const wgf_vec3_t p = wgf_actor_get_position(boxes[i]), q = wgf_actor_get_rotation(boxes[i]);
            const uint32_t u[3] = {bits(p.x), bits(p.y), bits(q.z)};
            int k;
            for (k = 0; k < 3; k++) hash = (hash ^ u[k]) * 16777619u;
        }
        if (getenv("WGF_TEST_SHOW")) printf("pile hash %08x\n", (unsigned)hash);
        expect(hash == 0xA160F9E8u, "a settled pile of turned boxes: the same to the bit on every target");
    }

    /* the same pile with balls among it: settled with a little rolling resistance on them (without
       it, a box balanced on a ball rocks on, and the pile stays awake) */
    {
        enum { BODIES = 40 };
        wgf_actor_t pile_layer = wgf_layer2d_create(), bodies[BODIES], pile_floor;
        uint32_t seed = 12345u;
        int asleep = 0;
        pile_floor = body(pile_layer, 300, 1, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 20, 2);
        body(pile_floor, -10.5f, -11, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 1, 20);
        body(pile_floor, 10.5f, -11, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 1, 20);
        for (i = 0; i < BODIES; i++) {
            float r[3];
            int k;
            for (k = 0; k < 3; k++) {
                seed = seed * 1664525u + 1013904223u;
                r[k] = (float)(seed >> 8) / 16777216.0f;
            }
            bodies[i] = body(pile_layer, 296.0f + 8.0f * r[0], -2.0f - 1.2f * (float)i, WGF_BODY2D_TYPE_DYNAMIC,
                             i % 3 == 0 ? WGF_BODY2D_SHAPE_CIRCLE : WGF_BODY2D_SHAPE_BOX, 0.4f + 0.4f * r[1], 0.6f);
            wgf_actor_set_rotation(bodies[i], 0, 0, 3.0f * r[2]);
            if (i % 3 == 0) expect(wgf_body2d_set_rolling_resistance(bodies[i], 0.1f), "a ball's rolling resistance");
        }
        expect(!wgf_body2d_set_rolling_resistance(bodies[0], -1.0f), "a negative one refused");
        step(600);
        for (i = 0; i < BODIES; i++) asleep += wgf_body2d_is_sleeping(bodies[i]) ? 1 : 0;
        expect(asleep == BODIES, "a pile with balls, a little rolling resistance on them: settled, every body asleep");
    }

    /* a character: landing, walking, up a step and down it, stopped by a wall, jumping, stopped
       by a ceiling, up a slope and down one too steep, pushing a crate, riding a lift, through a
       sensor and a layer it doesn't meet, found by a ray, pushed by an impulse, and its dump */
    {
        wgf_actor_t level = wgf_layer2d_create(), ground_actor, hero, wall, ramp_actor, box, lift, goal, ghost;
        const float slope[] = {-5, 0, 5, 0, 5, -5.7735027f}; /* 30 degrees */
        const char *dump;
        ground_actor = body(level, 450, 0.5f, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 200, 1);
        hero = body(level, 400, -3, WGF_BODY2D_TYPE_CHARACTER, WGF_BODY2D_SHAPE_CAPSULE, 0.3f, 1.8f);
        expect(wgf_body2d_get_type(hero) == WGF_BODY2D_TYPE_CHARACTER && wgf_body2d_get_step_height(hero) == 0.3f &&
                   fabsf(wgf_body2d_get_max_slope(hero) - 0.8726646f) < 1e-6f && !wgf_body2d_is_grounded(hero) &&
                   wgf_body2d_get_ground_normal(hero).y == 0.0f,
               "a character, its defaults, not yet standing");
        {
            const wgf_actor_t person = put(level, 380, -3);
            wgf_actor_add_component(person, WGF_COMPONENT_BODY2D);
            expect(wgf_body2d_set_type(person, WGF_BODY2D_TYPE_CHARACTER) &&
                       wgf_body2d_get_shape(person) == WGF_BODY2D_SHAPE_CAPSULE &&
                       fabsf(wgf_body2d_get_size(person).x - 0.3f) < 1e-6f &&
                       fabsf(wgf_body2d_get_size(person).y - 1.8f) < 1e-6f &&
                       wgf_body2d_get_size(hero).y == 1.8f &&
                       wgf_body2d_get_shape(ground_actor) == WGF_BODY2D_SHAPE_BOX,
                   "a character without a shape set: a person's capsule; one set kept");
            wgf_actor_destroy(person, WGF_ACTOR_DESTROY_CHILDREN);
        }
        expect(!wgf_body2d_set_step_height(hero, -1) && !wgf_body2d_set_step_height(hero, NAN) &&
                   !wgf_body2d_set_max_slope(hero, 2) && !wgf_body2d_set_max_slope(hero, -0.1f) &&
                   !wgf_body2d_is_grounded(ground_actor),
               "a step height and a slope that aren't: refused; a static body doesn't stand");
        wgf_world_pop_events(NULL, 0);
        expect(wait_for(WGF_WORLD_EVENT_CONTACT_BEGIN, hero, ground_actor, 90) &&
                   told(WGF_WORLD_EVENT_CONTACT_BEGIN, ground_actor, hero),
               "landing on the ground: a contact, reported to both");
        step(30);
        expect(wgf_body2d_is_grounded(hero) && fabsf(wgf_actor_get_position(hero).y + 0.9f) < 0.03f &&
                   wgf_body2d_get_ground_normal(hero).y < -0.99f && wgf_body2d_get_velocity(hero).y == 0.0f &&
                   !wgf_body2d_is_sleeping(hero),
               "standing on the ground, its feet on it, its up part 0");

        /* walking right, up a step of 0.2 and down it, to a wall */
        body(level, 409, -0.1f, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 2, 0.2f);
        wall = body(level, 414, -1, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 1, 2);
        expect(wgf_body2d_set_velocity(hero, 4, 0) && wgf_body2d_get_velocity(hero).x == 4.0f, "a walk");
        step(60);
        expect(fabsf(wgf_actor_get_position(hero).x - 404.0f) < 0.15f && wgf_body2d_is_grounded(hero) &&
                   fabsf(wgf_actor_get_position(hero).y + 0.9f) < 0.03f,
               "walked 4 in a second, on the ground");
        step(75);
        show("up the step", hero);
        expect(fabsf(wgf_actor_get_position(hero).y + 1.1f) < 0.03f && wgf_body2d_is_grounded(hero), "up the step");
        step(120);
        show("down it, and stopped by the wall, its walk as set", hero);
        expect(fabsf(wgf_actor_get_position(hero).x - 413.2f) < 0.05f && wgf_body2d_is_grounded(hero) &&
                   fabsf(wgf_actor_get_position(hero).y + 0.9f) < 0.03f && wgf_body2d_get_velocity(hero).x == 4.0f,
               "down it, and stopped by the wall, its walk as set");

        /* a jump, and landing */
        wgf_body2d_set_velocity(hero, 0, -6);
        step(5);
        expect(!wgf_body2d_is_grounded(hero) && wgf_actor_get_position(hero).y < -1.2f, "a jump");
        step(90);
        show("landed", hero);
        expect(wgf_body2d_is_grounded(hero) && fabsf(wgf_actor_get_position(hero).y + 0.9f) < 0.03f, "landed");

        /* a ceiling stops it rising */
        body(level, 420, -2.6f, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 4, 0.4f);
        wgf_actor_set_position(hero, 420, -0.9f, 0);
        step(2);
        wgf_body2d_set_velocity(hero, 0, -8);
        step(8);
        expect(wgf_body2d_get_velocity(hero).y >= 0.0f && wgf_actor_get_position(hero).y > -1.55f,
               "a jump into a ceiling: stopped, falling");
        step(60);
        expect(wgf_body2d_is_grounded(hero), "and down again");

        /* up a slope of 30 degrees; on it, with a max slope under that, sliding off */
        ramp_actor = body(level, 435, 0, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_POLYGON, 1, 1);
        wgf_body2d_set_points(ramp_actor, slope, 6);
        wgf_actor_set_position(hero, 428, -0.9f, 0);
        wgf_body2d_set_velocity(hero, 3, 0);
        step(100);
        show("walked up the slope, standing on it", hero);
        expect(wgf_body2d_is_grounded(hero) && wgf_actor_get_position(hero).y < -2.0f &&
                   wgf_body2d_get_ground_normal(hero).x < -0.45f,
               "walked up the slope, standing on it");
        wgf_body2d_set_velocity(hero, 0, 0);
        expect(wgf_body2d_set_max_slope(hero, 0.4f) && wgf_body2d_get_max_slope(hero) == 0.4f, "a max slope");
        step(30);
        expect(!wgf_body2d_is_grounded(hero), "on a slope steeper than its max: not standing");
        step(90);
        show("slid down it", hero);
        expect(wgf_actor_get_position(hero).x < 430.0f, "slid down it");
        wgf_body2d_set_max_slope(hero, 0.8726646f);

        /* pushing a crate */
        box = body(level, 462, -0.5f, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_BOX, 1, 1);
        wgf_actor_set_position(hero, 459, -0.9f, 0);
        wgf_body2d_set_velocity(hero, 3, 0);
        wgf_world_pop_events(NULL, 0);
        expect(wait_for(WGF_WORLD_EVENT_CONTACT_BEGIN, hero, box, 90), "reaching a crate: a contact");
        step(60);
        show("pushed it along", hero);
        expect(wgf_actor_get_position(box).x > 463.5f &&
                   wgf_actor_get_position(hero).x < wgf_actor_get_position(box).x - 0.75f &&
                   wgf_body2d_is_grounded(hero),
               "pushed it along");

        /* riding a lift */
        lift = body(level, 480, -0.25f, WGF_BODY2D_TYPE_KINEMATIC, WGF_BODY2D_SHAPE_BOX, 4, 0.5f);
        wgf_body2d_set_velocity(hero, 0, 0);
        wgf_actor_set_position(hero, 480, -1.5f, 0);
        step(30);
        expect(wgf_body2d_is_grounded(hero), "on the lift");
        for (i = 0; i < 60; i++) {
            wgf_actor_set_position(lift, 480, -0.25f - 2.0f * (float)(i + 1) / 60.0f, 0);
            step(1);
        }
        step(1);
        expect(wgf_body2d_is_grounded(hero) && fabsf(wgf_actor_get_position(hero).y + 3.4f) < 0.06f,
               "carried up 2 on it");
        wgf_body2d_set_velocity(lift, 0, -1);
        step(60);
        wgf_body2d_set_velocity(lift, 0, 0);
        step(2);
        expect(wgf_body2d_is_grounded(hero) && fabsf(wgf_actor_get_position(lift).y + 3.25f) < 0.02f &&
                   fabsf(wgf_actor_get_position(hero).y + 4.4f) < 0.06f,
               "carried up 1 more, the lift moved by its velocity");

        /* through a sensor, which reports it, and a wall of a layer it doesn't meet */
        goal = body(level, 492, -1, WGF_BODY2D_TYPE_SENSOR, WGF_BODY2D_SHAPE_BOX, 2, 2);
        ghost = body(level, 496, -1, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 1, 2);
        wgf_body2d_set_collision_layer(ghost, 4);
        wgf_body2d_set_collision_mask(ghost, 4);
        expect(wgf_body2d_set_collision_mask(hero, 0x7FFF & ~4) &&
               wgf_body2d_set_collision_layer(hero, 2), "its layer and mask");
        wgf_actor_set_position(hero, 488, -0.9f, 0);
        wgf_body2d_set_velocity(hero, 4, 0);
        wgf_world_pop_events(NULL, 0);
        expect(wait_for(WGF_WORLD_EVENT_TRIGGER_ENTER, goal, hero, 90), "a sensor reports it");
        step(120);
        show("through the sensor, and the wall it doesn't meet", hero);
        expect(wgf_actor_get_position(hero).x > 498.0f, "through the sensor, and the wall it doesn't meet");
        expect(wgf_physics2d_cast_ray(wgf_actor_get_position(hero).x, -5, 0, 1, 10, 0x7FFF, found, 8, hits, 10) >= 1 &&
                   found[0] == hero && fabsf(hits[1] + 1.8f) < 0.03f,
               "a ray finds it, its capsule's top");

        /* an impulse changes its velocity by its mass */
        wgf_body2d_set_velocity(hero, 0, 0);
        expect(wgf_body2d_set_mass(hero, 2) && wgf_body2d_add_impulse(hero, 3, 0) &&
                   fabsf(wgf_body2d_get_velocity(hero).x - 1.5f) < 1e-5f && wgf_body2d_get_spin(hero) == 0.0f,
               "an impulse of 3 on 2 kilograms: 1.5 a second");
        wgf_body2d_set_step_height(hero, 0.5f);
        dump = wgf_world_dump();
        expect(strstr(dump, "type=character shape=capsule radius=0.300000012 height=1.79999995") != NULL &&
                   strstr(dump, "step_height=0.5 max_slope=0.872664571") != NULL,
               "the dump writes a character's keys");
        (void)wall;
        wgf_actor_destroy(level, WGF_ACTOR_DESTROY_CHILDREN);
    }

    stopped(layer);

    wgf_gfx_priv_stop();
    expect(!wgf_actor_has_component(ball, WGF_COMPONENT_BODY2D), "stopped with gfx");
    wgf_core_priv_shutdown();
    return failures == 0 ? 0 : 1;
}
