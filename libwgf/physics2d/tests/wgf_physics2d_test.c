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
#include "wgf_log.h"
#include "wgf_physics2d.h"
#include "wgf_scene.h"
#include "wgf_stage2d.h"
#include "wgf_resource.h"
#include "wgf_time.h"
#include "wgf_world.h"
#include "render/wgf_gfx_render_priv.h"

/* 2D physics, headless: refused before it starts; a ball falling onto a floor (y down) and coming
 * to rest, its actor set where the world placed it; asleep; placed somewhere new and pushed; a
 * sensor notifying both of an overlap; layers and masks; a kinematic body pushing a dynamic one;
 * a chain's one side; the queries; contacts; a scene's body2d line and the dump writing it back;
 * and a pile of turned boxes the same to the bit on every target. */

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
    "  body2d type=static shape=chain points=-4,0,0,1,4,1 friction=0.3 layer=2 mask=3\n"
    "end\n"
    "actor crate\n"
    "  transform position=40,-3,0\n"
    "  body2d shape=polygon points=-0.5,-0.5,0.5,-0.5,0,0.5 mass=3 bounce=0.25 damping=0.1,0.2 gravity_scale=2 "
    "fixed_rotation=true bullet=true\n"
    "end\n";

static uint32_t bits(float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof(u));
    return u;
}

int main(void)
{
    wgf_actor_t stage, floor_actor, ball, gate, pusher, crate, ground = 0, found[8];
    wgf_vec2_t at;
    float hits[10];
    int i;

    wgf_core_priv_init();
    wgf_log_set_level(WGF_LOG_LEVEL_ERROR); /* the refusals log, on purpose */
    expect(wgf_gfx_priv_start(), "gfx");
    stage = wgf_stage2d_create();

    /* before physics starts */
    ball = put(stage, 0, -5);
    expect(!wgf_actor_add_component(ball, WGF_COMPONENT_BODY2D) && !wgf_actor_has_component(ball, WGF_COMPONENT_BODY2D),
           "a body before physics starts: refused");
    expect(wgf_physics2d_get_units_per_meter() == 1.0f && wgf_physics2d_get_gravity().y == 9.81f,
           "its units and gravity, as it will start");
    expect(!wgf_physics2d_set_units_per_meter(0.0f) && !wgf_physics2d_set_units_per_meter(NAN) &&
               wgf_physics2d_set_units_per_meter(2.0f) && wgf_physics2d_get_gravity().y == 19.62f &&
               wgf_physics2d_set_units_per_meter(1.0f),
           "units a meter: refused for none, the default gravity in them");

    /* started; a ball onto a floor, y down */
    expect(wgf_physics2d_set_gravity(0, 9.81f) && wgf_physics2d_get_gravity().y == 9.81f, "started, by its gravity");
    expect(!wgf_physics2d_set_units_per_meter(32.0f), "units after it started: refused");
    floor_actor = body(stage, 0, 0.5f, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 200, 1);
    expect(wgf_actor_has_component(floor_actor, WGF_COMPONENT_BODY2D), "a static floor");
    expect(wgf_actor_add_component(ball, WGF_COMPONENT_BODY2D) &&
               wgf_body2d_set_shape(ball, WGF_BODY2D_SHAPE_CIRCLE, 0.5f, 0),
           "a dynamic ball");
    expect(wgf_body2d_get_type(ball) == WGF_BODY2D_TYPE_DYNAMIC &&
               wgf_body2d_get_shape(ball) == WGF_BODY2D_SHAPE_CIRCLE &&
               wgf_body2d_get_size(ball).x == 0.5f && wgf_body2d_get_friction(ball) == 0.6f &&
               wgf_body2d_get_mask(ball) == 0x7FFF && wgf_body2d_get_layer(ball) == 1 &&
               wgf_body2d_get_gravity_scale(ball) == 1.0f && !wgf_body2d_is_fixed_rotation(ball) &&
               !wgf_body2d_is_bullet(ball),
           "its settings, its defaults");
    expect(!wgf_body2d_set_layer(ball, 0) && !wgf_body2d_set_mask(ball, 0x8000) &&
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
    expect(wgf_body2d_is_sleeping(ball) && !wgf_body2d_is_sleeping(floor_actor) && !wgf_body2d_is_sleeping(stage),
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
    gate = body(stage, -6, -2, WGF_BODY2D_TYPE_SENSOR, WGF_BODY2D_SHAPE_BOX, 2, 1);
    wgf_body2d_set_layer(gate, 8);
    wgf_world_pop_events(NULL, 0);
    step(1);
    wgf_actor_set_position(ball, -6, -4, 0);
    wgf_body2d_set_layer(ball, 2);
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
            wgf_body2d_set_mask(gate, pass == 0 ? 2 : 1);
            wgf_body2d_set_mask(ball, pass == 1 ? 8 : 1);
            wgf_actor_set_position(ball, -6, -4, 0);
            wgf_body2d_set_velocity(ball, 0, 0);
            wgf_world_pop_events(NULL, 0);
            entered = wait_for(WGF_WORLD_EVENT_TRIGGER_ENTER, gate, ball, 90);
            expect(entered == (pass < 2), pass == 0   ? "the gate's mask has the ball's layer: they meet"
                                          : pass == 1 ? "the ball's mask has the gate's layer: they meet"
                                                      : "neither mask has the other's layer: they don't meet");
            wait_for(WGF_WORLD_EVENT_TRIGGER_EXIT, gate, ball, 120);
        }
        wgf_body2d_set_mask(ball, 0x7FFF);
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
    pusher = body(stage, 16, -0.5f, WGF_BODY2D_TYPE_KINEMATIC, WGF_BODY2D_SHAPE_BOX, 1, 1);
    crate = body(stage, 18, -0.5f, WGF_BODY2D_TYPE_DYNAMIC, WGF_BODY2D_SHAPE_BOX, 1, 1);
    step(30);
    for (i = 0; i < 60; i++) {
        wgf_actor_set_position(pusher, 16.0f + 3.0f * (float)(i + 1) / 60.0f, -0.5f, 0);
        step(1);
    }
    expect(wgf_actor_get_position(pusher).x == 19.0f && wgf_actor_get_position(crate).x > 19.9f,
           "the kinematic body went where it was moved, pushing the crate");

    /* a chain, one-sided: listed left to right, its top is solid */
    {
        const float line[] = {20, 0, 30, 0};
        ground = body(stage, 0, -10, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_CHAIN, 1, 1);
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

    /* a scene's body2d lines, and the dump writing them back */
    {
        wgf_scene_t scene;
        wgf_actor_t ramp_actor, scene_crate;
        const char *dump;
        float points[8];
        double began;
        write_file("scenes/ramp.scene", ramp);
        scene = wgf_scene_create("scenes/ramp.scene");
        began = wgf_time_get_seconds();
        while (wgf_resource_get_status(scene) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - began < 30.0) {
            wgf_core_priv_update();
        }
        expect(wgf_scene_instantiate(scene, stage) == 2, "a scene's ramp and crate");
        ramp_actor = wgf_stage2d_find(stage, "ramp");
        scene_crate = wgf_stage2d_find(stage, "crate");
        expect(wgf_body2d_get_type(ramp_actor) == WGF_BODY2D_TYPE_STATIC &&
                   wgf_body2d_get_shape(ramp_actor) == WGF_BODY2D_SHAPE_CHAIN &&
                   wgf_body2d_get_points(ramp_actor, points, 8) == 6 && points[3] == 1.0f &&
                   wgf_body2d_get_layer(ramp_actor) == 2 && wgf_body2d_get_mask(ramp_actor) == 3 &&
                   fabsf(wgf_body2d_get_friction(ramp_actor) - 0.3f) < 1e-6f,
               "a chain from a scene line");
        expect(wgf_body2d_get_shape(scene_crate) == WGF_BODY2D_SHAPE_POLYGON &&
                   wgf_body2d_get_mass(scene_crate) == 3.0f &&
                   wgf_body2d_get_bounce(scene_crate) == 0.25f && wgf_body2d_get_damping(scene_crate).y == 0.2f &&
                   wgf_body2d_get_gravity_scale(scene_crate) == 2.0f && wgf_body2d_is_fixed_rotation(scene_crate) &&
                   wgf_body2d_is_bullet(scene_crate),
               "a polygon from a scene line, every key");
        dump = wgf_world_dump();
        if (getenv("WGF_TEST_SHOW")) printf("%s", dump);
        expect(strstr(dump, "body2d type=static shape=chain points=-4,0,0,1,4,1 mass=0 friction=0.300000012") != NULL &&
                   strstr(dump, "layer=2 mask=3") != NULL &&
                   strstr(dump, "gravity_scale=2 fixed_rotation=true bullet=true") != NULL,
               "the dump writes them back");
        wgf_actor_destroy(ramp_actor, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(scene_crate, WGF_ACTOR_DESTROY_CHILDREN);
    }

    /* a body destroyed while it touches: the contact ended to the other */
    wgf_world_pop_events(NULL, 0);
    wgf_actor_destroy(crate, WGF_ACTOR_DESTROY_CHILDREN);
    step(1);
    take();
    expect(told(WGF_WORLD_EVENT_CONTACT_END, floor_actor, crate), "a crate destroyed on the floor: its contact ended");

    /* a pile of turned boxes, dropped, and settled, their poses hashed and held to one number on
       every target (Box2D's cross-platform determinism, and libwgf's own trigonometry) */
    {
        enum { BOXES = 40 }; /* boxes: a circle wedged against one creeps on, and a pile with one never sleeps */
        wgf_actor_t pile_stage = wgf_stage2d_create(), boxes[BOXES], pile_floor;
        uint32_t seed = 12345u, hash = 2166136261u;
        pile_floor = body(pile_stage, 100, 1, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 20, 2);
        body(pile_floor, -10.5f, -11, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 1, 20); /* walls, under it */
        body(pile_floor, 10.5f, -11, WGF_BODY2D_TYPE_STATIC, WGF_BODY2D_SHAPE_BOX, 1, 20);
        for (i = 0; i < BOXES; i++) {
            float r[3];
            int k;
            for (k = 0; k < 3; k++) {
                seed = seed * 1664525u + 1013904223u;
                r[k] = (float)(seed >> 8) / 16777216.0f;
            }
            boxes[i] = body(pile_stage, 96.0f + 8.0f * r[0], -2.0f - 1.2f * (float)i, WGF_BODY2D_TYPE_DYNAMIC,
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

    wgf_gfx_priv_stop();
    expect(!wgf_actor_has_component(ball, WGF_COMPONENT_BODY2D), "stopped with gfx");
    wgf_core_priv_shutdown();
    return failures == 0 ? 0 : 1;
}
