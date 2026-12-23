#include <math.h>
#include <stdio.h>
#include <string.h>

#include "render/wgf_gfx_render_priv.h"
#include "wgf_behavior.h"
#include "wgf_arcade2d.h"
#include "wgf_arcade3d.h"
#include "wgf_bounds.h"
#include "wgf_layer2d.h"
#include "wgf_collider.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_priv.h"
#include "wgf_world.h"
#include "wgf_component.h"
#include "actor/wgf_gfx_actor_priv.h"
#include "wgf_handle.h"
#include "wgf_lifetime.h"
#include "wgf_motion.h"
#include "wgf_actor.h"
#include "wgf_platform_priv.h"
#include "wgf_presentation.h"
#include "wgf_probe.h"
#include "wgf_ecs_enable_priv.h"

/* The systems, headless, ticked as app's runtime ticks them (core's part list): motion
 * with damping and a top speed, bounds wrapping, clamping and destroying, lifetimes,
 * colliders' enter and exit by layer and mask and parent, the probes, and the actors drawn
 * between the last two ticks -- a wrap drawn moving on, not across the screen. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static bool near(float a, float b) { return fabsf(a - b) < 1e-3f; }

static void step(float dt)
{
    wgf_core_priv_part_tick_begin();
    wgf_core_priv_part_tick(dt);
}

static void draw(float fraction)
{
    wgf_core_priv_part_set_fraction(fraction);
    wgf_core_priv_part_update(0.0f);
}

/* A plain actor under `parent`. */
static wgf_actor_t make(wgf_actor_t parent)
{
    const wgf_actor_t actor = wgf_actor_create();
    wgf_actor_set_parent(actor, parent);
    return actor;
}

/* Where it is drawn, across: its world matrix's, a child of a 2D layer at the origin. */
static float drawn_x(wgf_actor_t actor)
{
    const wgf_mat4_t world = wgf_gfx_priv_actor_get_world_matrix(actor);
    return world.m[12];
}

static wgf_actor_t mover(wgf_actor_t parent, float x, float y)
{
    const wgf_actor_t e = make(parent);
    wgf_actor_set_position(e, x, y, 0);
    wgf_actor_add_component(e, WGF_COMPONENT_MOTION);
    return e;
}

/* The events waiting, and how many of `kind` for `actor` meeting `other`. */
static int count_events(int kind, wgf_actor_t actor, wgf_actor_t other)
{
    int out[4 * 64], n, i, found = 0;
    n = wgf_world_pop_events(out, 4 * 64) / 4;
    for (i = 0; i < n; i++) {
        if (out[4 * i] == kind && (wgf_actor_t)out[4 * i + 1] == actor && (wgf_actor_t)out[4 * i + 2] == other)
            found++;
    }
    return found;
}

int main(void)
{
    wgf_actor_t layer, other_layer;
    wgf_actor_t e, a, b, c;

    wgf_core_priv_init();
    wgf_ecs_priv_enable_arcade2d();
    wgf_ecs_priv_enable_arcade3d();
    expect(wgf_gfx_priv_start(), "gfx");
    layer = wgf_layer2d_create();
    other_layer = wgf_layer2d_create();

    /* motion */
    e = mover(layer, 0, 0);
    wgf_motion_set_velocity(e, 60, 0, 0);
    wgf_motion_set_spin(e, 0, 0, 1);
    step(0.5f);
    expect(near(wgf_actor_get_position(e).x, 30) && near(wgf_actor_get_rotation(e).z, 0.5f), "moved and turned");
    wgf_motion_set_max_speed(e, 10);
    step(1.0f);
    expect(near(wgf_motion_get_velocity(e).x, 10) && near(wgf_actor_get_position(e).x, 40), "held to its top speed");
    wgf_motion_set_max_speed(e, 0);
    expect(wgf_motion_set_damping(e, 2) && wgf_motion_get_damping(e) == 1, "damping clamped to 1");
    wgf_motion_set_damping(e, 0.75f);
    step(1.0f);
    expect(near(wgf_motion_get_velocity(e).x, 2.5f), "damped: a quarter retained a second");
    expect(!wgf_motion_set_velocity(make(layer), 1, 0, 0), "no motion: refused");
    {
        /* a spin about y past a quarter turn goes on turning (it once read its angles back,
         * which there aren't the ones set, and turned back) */
        int i;
        wgf_vec3_t heading;
        e = mover(layer, 0, 0);
        wgf_motion_set_spin(e, 0, 1, 0);
        for (i = 0; i < 6; i++) step(0.5f); /* 3 radians */
        heading = wgf_actor_get_world_direction(e, 0, 0, 1);
        expect(near(heading.x, sinf(3.0f)) && near(heading.z, cosf(3.0f)),
               "a y spin turns steadily past a quarter turn");
    }
    wgf_world_clear();

    /* bounds: wrapping, drawn moving on */
    e = mover(layer, 95, 50);
    wgf_actor_add_component(e, WGF_COMPONENT_BOUNDS);
    expect(wgf_bounds_set_rect(e, 0, 0, 100, 100) && !wgf_bounds_set_rect(e, 0, 0, -1, 1), "a rectangle");
    wgf_motion_set_velocity(e, 10, 0, 0);
    step(1.0f);
    expect(near(wgf_actor_get_position(e).x, 5), "wrapped to the other side");
    draw(0.5f);
    expect(near(drawn_x(e), 0) ||
               near(drawn_x(e), 100),
           "drawn halfway: at the edge, not back across");
    draw(1.0f);
    expect(near(drawn_x(e), 5), "drawn at the tick: where it is");
    expect(wgf_bounds_set_margin(e, 10) && wgf_bounds_get_margin(e) == 10, "a margin");
    wgf_actor_set_position(e, -8, 50, 0);
    wgf_motion_set_velocity(e, 0, 0, 0);
    step(1.0f);
    expect(near(wgf_actor_get_position(e).x, -8), "within the margin: retained");

    /* clamping */
    expect(wgf_bounds_set_mode(e, WGF_BOUNDS_MODE_CLAMP) && !wgf_bounds_set_mode(e, (wgf_bounds_mode_t)7), "clamping");
    wgf_bounds_set_margin(e, 0);
    wgf_motion_set_velocity(e, -5, 3, 0);
    step(1.0f);
    expect(near(wgf_actor_get_position(e).x, 0) && near(wgf_motion_get_velocity(e).x, 0) &&
               near(wgf_motion_get_velocity(e).y, 3),
           "held at the edge, its velocity across stopped and along retained");

    /* bouncing */
    expect(wgf_bounds_set_mode(e, WGF_BOUNDS_MODE_BOUNCE) && wgf_bounds_get_mode(e) == WGF_BOUNDS_MODE_BOUNCE,
           "bouncing");
    wgf_actor_set_position(e, 2, 50, 0);
    wgf_motion_set_velocity(e, -5, 3, 0);
    step(1.0f);
    expect(near(wgf_actor_get_position(e).x, 3) && near(wgf_motion_get_velocity(e).x, 5) &&
               near(wgf_motion_get_velocity(e).y, 3),
           "put back in by as far as it went out, its velocity across reversed and along retained");
    wgf_actor_set_position(e, -2, 50, 0);
    step(0.0f);
    expect(near(wgf_actor_get_position(e).x, 2) && near(wgf_motion_get_velocity(e).x, 5),
           "put outside while heading in: back in, its velocity retained");
    wgf_motion_set_velocity(e, 0, 0, 0);

    /* destroying */
    /* the visible area as the rectangle: a fit 100 by 100 over a 200 by 100 framebuffer
       shows the design's 100 by 100, so a position past 100 wraps */
    wgf_bounds_set_mode(e, WGF_BOUNDS_MODE_WRAP);
    wgf_platform_priv_headless_set_framebuffer(200, 100);
    wgf_presentation_set(WGF_PRESENTATION_MODE_FIT, 100, 100);
    expect(!wgf_bounds_is_visible_area(e) && wgf_bounds_set_visible_area(e, true) && wgf_bounds_is_visible_area(e),
           "bounds following the visible area");
    expect(near(wgf_bounds_get_rect(e).z, 100) && near(wgf_bounds_get_rect(e).w, 100),
           "its rectangle, read back as it is now");
    wgf_actor_set_position(e, 130, 50, 0);
    step(0.0f);
    expect(near(wgf_actor_get_position(e).x, 30), "past the visible area's edge: wrapped there");
    wgf_presentation_set(WGF_PRESENTATION_MODE_EXPAND, 100, 100); /* wider than the design: -50 to 150 */
    wgf_actor_set_position(e, 130, 50, 0);
    step(0.0f);
    expect(near(wgf_actor_get_position(e).x, 130), "expanded past the design: no wrap until the window's edge");
    expect(wgf_bounds_set_rect(e, 0, 0, 100, 100) &&
           !wgf_bounds_is_visible_area(e), "a rectangle of its own turns it off");
    wgf_presentation_set(WGF_PRESENTATION_MODE_NONE, 0, 0);

    wgf_bounds_set_mode(e, WGF_BOUNDS_MODE_DESTROY);
    wgf_actor_set_position(e, 200, 0, 0);
    step(0.0f);
    expect(wgf_actor_get_kind(e) == WGF_ACTOR_KIND_NONE, "outside: destroyed");

    /* lifetimes */
    e = make(layer);
    wgf_actor_add_component(e, WGF_COMPONENT_LIFETIME);
    expect(wgf_lifetime_set_seconds(e, 1) && !wgf_lifetime_set_seconds(e, -1) && !wgf_lifetime_set_seconds(e, NAN),
           "a lifetime");
    step(0.75f);
    expect(wgf_actor_get_kind(e) != WGF_ACTOR_KIND_NONE && near(wgf_lifetime_get_seconds(e), 0.25f), "counted down");
    step(0.25f);
    expect(wgf_actor_get_kind(e) == WGF_ACTOR_KIND_NONE, "at 0: destroyed");
    wgf_world_clear();

    /* colliders */
    a = make(layer);
    b = make(layer);
    c = make(other_layer);
    wgf_actor_add_component(a, WGF_COMPONENT_COLLIDER);
    wgf_actor_add_component(b, WGF_COMPONENT_COLLIDER);
    wgf_actor_add_component(c, WGF_COMPONENT_COLLIDER);
    wgf_collider_set_radius(a, 5);
    wgf_collider_set_radius(b, 5);
    expect(!wgf_collider_set_radius(a, -1), "a radius below 0 refused");
    wgf_actor_set_position(b, 20, 0, 0);
    wgf_world_pop_events(NULL, 0);
    step(0.0f);
    {
        int out[64];
        expect(wgf_world_pop_events(out, 64) == 0, "apart: nothing");
    }
    wgf_actor_set_position(b, 9, 0, 0);
    step(0.0f);
    expect(wgf_world_get_event_count() == 2, "two events");
    {
        int out[8];
        expect(wgf_world_pop_events(out, 8) == 8 &&
                   ((out[0] == WGF_WORLD_EVENT_TRIGGER_ENTER && (wgf_actor_t)out[1] == a && (wgf_actor_t)out[2] == b) ||
                    (out[0] == WGF_WORLD_EVENT_TRIGGER_ENTER && (wgf_actor_t)out[1] == b &&
                     (wgf_actor_t)out[2] == a)) &&
                   out[4] == WGF_WORLD_EVENT_TRIGGER_ENTER && (wgf_actor_t)out[5] == (wgf_actor_t)out[2],
               "overlapping: entered, reported to each");
        expect(out[3] == wgf_collider_get_collision_layer((wgf_actor_t)out[2]) &&
                   out[7] == wgf_collider_get_collision_layer((wgf_actor_t)out[6]),
               "each informed of the other's layer");
    }
    wgf_actor_set_position(b, 9, 0, 20); /* the same x and y, far in z: spheres, not circles */
    step(0.0f);
    expect(count_events(WGF_WORLD_EVENT_TRIGGER_EXIT, a, b) == 1, "apart in z: exited");
    wgf_actor_set_position(b, 9, 0, 3);
    step(0.0f);
    expect(count_events(WGF_WORLD_EVENT_TRIGGER_ENTER, a, b) == 1, "near in z: entered again");
    {
        wgf_actor_t overlaps[4];
        expect(wgf_collider_get_overlaps(a, overlaps, 4) == 1 && overlaps[0] == b, "a overlaps b");
    }
    step(0.0f);
    expect(wgf_world_get_event_count() == 0, "still overlapping: nothing new");
    wgf_actor_set_scale(b, 0.5f, 0.5f, 1);
    step(0.0f);
    expect(count_events(WGF_WORLD_EVENT_TRIGGER_EXIT, a, b) == 1, "b scaled smaller, out of reach: exited");
    wgf_actor_set_scale(b, 1, 1, 1);
    wgf_collider_set_collision_layer(b, 2);
    wgf_collider_set_collision_mask(b, 2);
    wgf_collider_set_collision_mask(a, 1);
    step(0.0f);
    expect(wgf_world_get_event_count() == 0, "layers that don't meet: nothing");
    wgf_collider_set_collision_mask(a, 2);
    step(0.0f);
    expect(count_events(WGF_WORLD_EVENT_TRIGGER_ENTER, b, a) == 1, "a's mask meeting b's layer: entered");
    wgf_collider_set_collision_mask(a, 0);
    wgf_collider_set_collision_mask(b, 1);
    step(0.0f);
    expect(wgf_world_get_event_count() == 0, "a's mask cleared, b's meeting a's layer: still met (either side)");
    expect(wgf_actor_is_collidable(a) && wgf_actor_set_collidable(a, false) && !wgf_actor_is_collidable(a),
           "a collider switched off");
    step(0.0f);
    expect(count_events(WGF_WORLD_EVENT_TRIGGER_EXIT, a, b) == 1, "switched off: its pair ended");
    step(0.0f);
    expect(wgf_world_get_event_count() == 0, "switched off: doesn't meet anything, from either side");
    expect(wgf_collider_get_radius(a) == 5 && wgf_collider_get_collision_layer(a) == 1 &&
           wgf_collider_get_collision_mask(a) == 0,
           "switched off: its settings retained");
    wgf_actor_set_collidable(a, true);
    step(0.0f);
    expect(count_events(WGF_WORLD_EVENT_TRIGGER_ENTER, a, b) == 1, "switched on again: met as its settings specify");
    expect(!wgf_actor_set_collidable(c + 999, false) && !wgf_actor_is_collidable(c + 999), "not a collider: false");
    wgf_actor_set_position(c, 0, 0, 0);
    step(0.0f);
    expect(wgf_world_get_event_count() == 0, "under another parent: not compared");
    wgf_actor_destroy(b, WGF_ACTOR_DESTROY_CHILDREN);
    step(0.0f);
    expect(wgf_world_get_event_count() == 0, "one destroyed: its pairs forgotten, no exit");

    { /* shapes: rectangles, a turned one, a polygon, a segment, an offset; pushes */
        const wgf_actor_t p = make(layer), q = make(layer);
        const float triangle[6] = {0, -5, 5, 5, -5, 5}, two[4] = {0, 0, 1, 1}, odd[7] = {0, 0, 1, 0, 1, 1, 0};
        float points[8];
        wgf_actor_t met[2];
        wgf_vec2_t push;
        wgf_actor_add_component(p, WGF_COMPONENT_COLLIDER);
        wgf_actor_add_component(q, WGF_COMPONENT_COLLIDER);
        wgf_actor_set_position(p, 500, 500, 0); /* clear of a */
        expect(wgf_collider_set_rectangle(p, 10, 10) && wgf_collider_get_shape(p) == WGF_COLLIDER_SHAPE_RECTANGLE &&
                   near(wgf_collider_get_size(p).x, 10) && wgf_collider_get_radius(p) == 0,
               "a rectangle, its size; no radius");
        wgf_collider_set_rectangle(q, 10, 10);
        wgf_actor_set_position(q, 508, 500, 0);
        count_events(0, 0, 0);
        step(0.0f);
        push = wgf_collider_get_push(p, q);
        expect(count_events(WGF_WORLD_EVENT_TRIGGER_ENTER, p, q) == 1 && near(push.x, -2) && near(push.y, 0) &&
                   near(wgf_collider_get_push(q, p).x, 2),
               "rectangles overlapping: entered, each pushed out of the other by the overlap");
        wgf_collider_set_radius(q, 2);
        wgf_actor_set_position(q, 506, 500, 0);
        step(0.0f);
        push = wgf_collider_get_push(q, p);
        expect(near(push.x, 1) && near(push.y, 0) && near(wgf_collider_get_push(p, q).x, -1),
               "a circle against a rectangle: out of its side");
        wgf_collider_set_rectangle(q, 2, 2);
        wgf_actor_set_position(q, 507.5f, 500, 0);
        step(0.0f);
        expect(count_events(WGF_WORLD_EVENT_TRIGGER_EXIT, p, q) == 1, "past the rectangle's side: exited");
        wgf_actor_set_rotation(p, 0, 0, 0.785398f);
        step(0.0f);
        expect(count_events(WGF_WORLD_EVENT_TRIGGER_ENTER, p, q) == 1, "the rectangle turned, its corner reaching it");
        wgf_actor_set_rotation(p, 0, 0, 0);
        expect(wgf_collider_set_polygon(p, triangle, 6) && wgf_collider_get_shape(p) == WGF_COLLIDER_SHAPE_POLYGON &&
                   wgf_collider_get_points(p, points, 8) == 6 && points[3] == 5,
               "a polygon, its points");
        expect(!wgf_collider_set_polygon(p, two, 4) && !wgf_collider_set_polygon(p, odd, 7) &&
                   !wgf_collider_set_polygon(p, NULL, 6) && !wgf_collider_set_polygon(p, triangle, 34),
               "too few points, an odd count, none, too many: refused");
        wgf_collider_set_radius(q, 2);
        wgf_actor_set_position(q, 500, 508, 0);
        step(0.0f);
        expect(wgf_collider_get_overlaps(q, met, 2) == 0 && near(wgf_collider_get_push(q, p).y, 0),
               "a circle below the triangle's base, clear");
        wgf_actor_set_position(q, 500, 506.5f, 0);
        step(0.0f);
        push = wgf_collider_get_push(q, p);
        expect(near(push.x, 0) && near(push.y, 0.5f), "a circle into its base: out of it, down");
        expect(wgf_collider_set_segment(p, -10, 0, 10, 0) && wgf_collider_get_shape(p) == WGF_COLLIDER_SHAPE_SEGMENT &&
                   wgf_collider_get_points(p, points, 8) == 4,
               "a segment, its points");
        wgf_actor_set_position(q, 500, 501, 0);
        step(0.0f);
        push = wgf_collider_get_push(q, p);
        expect(near(push.x, 0) && near(push.y, 1), "a circle on a segment: out of it");
        wgf_collider_set_radius(p, 1);
        wgf_collider_set_radius(q, 1);
        wgf_actor_set_position(q, 521, 500, 0);
        step(0.0f);
        expect(wgf_collider_get_overlaps(q, met, 2) == 0, "apart");
        count_events(0, 0, 0); /* what came before, taken */
        expect(wgf_collider_set_offset(p, 20, 0) && near(wgf_collider_get_offset(p).x, 20), "an offset");
        step(0.0f);
        expect(count_events(WGF_WORLD_EVENT_TRIGGER_ENTER, p, q) == 1, "moved by its offset, it meets");
        wgf_actor_set_scale(p, 0.5f, 0.5f, 1);
        step(0.0f);
        expect(count_events(WGF_WORLD_EVENT_TRIGGER_EXIT, p, q) == 1, "its offset scaled with it: apart again");
        expect(!wgf_collider_set_rectangle(p, -1, 1) && !wgf_collider_set_offset(p, NAN, 0) &&
                   !wgf_collider_set_segment(p, 0, 0, INFINITY, 0),
               "a size below 0, numbers that aren't: refused");
        wgf_actor_destroy(p, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(q, WGF_ACTOR_DESTROY_CHILDREN);
        step(0.0f);
        wgf_world_pop_events(NULL, 0);
    }

    { /* boxes, for 3D: against boxes and spheres, with z, never turned; not against the plane's shapes */
        const wgf_actor_t p = make(layer), q = make(layer);
        wgf_actor_t met[2];
        wgf_vec3_t push;
        wgf_actor_add_component(p, WGF_COMPONENT_COLLIDER);
        wgf_actor_add_component(q, WGF_COMPONENT_COLLIDER);
        wgf_actor_set_position(p, 700, 700, 50);
        expect(wgf_collider_set_box(p, 10, 10, 10) && wgf_collider_get_shape(p) == WGF_COLLIDER_SHAPE_BOX &&
                   near(wgf_collider_get_box(p).z, 10) && near(wgf_collider_get_size(p).x, 0) &&
                   near(wgf_collider_get_box(q).x, 0),
               "a box, its size; not a rectangle's; another shape's 0");
        wgf_collider_set_box(q, 10, 10, 10);
        wgf_actor_set_position(q, 700, 700, 58);
        count_events(0, 0, 0);
        step(0.0f);
        push = wgf_collider_get_push_3d(p, q);
        expect(count_events(WGF_WORLD_EVENT_TRIGGER_ENTER, p, q) == 1 && near(push.z, -2) && near(push.x, 0) &&
                   near(wgf_collider_get_push_3d(q, p).z, 2) && near(wgf_collider_get_push(p, q).x, 0),
               "boxes overlapping along z: entered, each pushed out along z");
        wgf_actor_set_position(q, 700, 700, 61);
        step(0.0f);
        expect(count_events(WGF_WORLD_EVENT_TRIGGER_EXIT, p, q) == 1, "apart along z: exited");
        wgf_actor_set_rotation(p, 0, 0, 0.785398f);
        wgf_actor_set_position(q, 707, 700, 50);
        step(0.0f);
        expect(count_events(WGF_WORLD_EVENT_TRIGGER_ENTER, p, q) == 1 && near(wgf_collider_get_push_3d(q, p).x, 3),
               "turned, it stays axis-aligned: out of its side");
        wgf_actor_set_rotation(p, 0, 0, 0);
        wgf_collider_set_radius(q, 2);
        wgf_actor_set_position(q, 700, 706.5f, 50);
        step(0.0f);
        push = wgf_collider_get_push_3d(q, p);
        expect(near(push.y, 0.5f) && near(push.z, 0) && near(wgf_collider_get_push_3d(p, q).y, -0.5f),
               "a sphere into its face: out of it");
        wgf_actor_set_position(q, 700, 700, 56.5f);
        step(0.0f);
        expect(near(wgf_collider_get_push_3d(q, p).z, 0.5f), "a sphere into its far side: out along z");
        wgf_actor_set_scale(p, 1, 1, 0.5f);
        step(0.0f);
        expect(wgf_collider_get_overlaps(q, met, 2) == 0 && near(wgf_collider_get_push_3d(q, p).z, 0),
               "scaled along z: shorter, clear of the sphere");
        wgf_actor_set_scale(p, 1, 1, 1);
        wgf_collider_set_rectangle(q, 10, 10);
        wgf_actor_set_position(q, 700, 700, 50);
        count_events(0, 0, 0);
        step(0.0f);
        expect(count_events(WGF_WORLD_EVENT_TRIGGER_ENTER, p, q) == 0, "a rectangle, of the plane: not met");
        expect(!wgf_collider_set_box(p, 1, -1, 1) && !wgf_collider_set_box(p, 1, 1, NAN) &&
                   near(wgf_collider_get_push_3d(p + 999, q).x, 0),
               "a size below 0, a number that isn't: refused; not a collider: 0");
        wgf_actor_destroy(p, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(q, WGF_ACTOR_DESTROY_CHILDREN);
        step(0.0f);
        wgf_world_pop_events(NULL, 0);
    }

    { /* paused: an actor and everything under it stopped, its systems leaving it */
        const wgf_actor_t level = make(layer), mover = make(level), dying = make(level), faller = make(level);
        int i;
        wgf_actor_add_component(mover, WGF_COMPONENT_MOTION);
        wgf_motion_set_velocity(mover, 60, 0, 0);
        wgf_actor_add_component(dying, WGF_COMPONENT_LIFETIME);
        wgf_lifetime_set_seconds(dying, 0.5f);
        wgf_actor_add_component(faller, WGF_COMPONENT_ARCADE2D);
        wgf_arcade2d_set_gravity(faller, 100);
        expect(wgf_actor_set_paused(level, true) && wgf_actor_is_paused(level) && !wgf_actor_is_paused(mover) &&
                   wgf_actor_is_paused_in_tree(mover) && !wgf_actor_is_paused_in_tree(layer),
               "paused: its own flag, paused in the tree under it");
        for (i = 0; i < 60; i++) step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(mover).x, 0) && wgf_handle_is_alive(dying) &&
                   near(wgf_lifetime_get_seconds(dying), 0.5f) && near(wgf_actor_get_position(faller).y, 0),
               "paused a second: not moved, not counted down, not fallen");
        wgf_actor_set_paused(level, false);
        for (i = 0; i < 60; i++) step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(mover).x, 60) && !wgf_handle_is_alive(dying) &&
                   wgf_actor_get_position(faller).y > 1,
               "resumed: moved, counted down, fallen");
        expect(!wgf_actor_set_paused(0, true) && !wgf_actor_is_paused(0) && !wgf_actor_is_paused_in_tree(0),
               "no actor: false");
        { /* what reaches an actor is retained on it (paused in the tree, not suspendable in the tree),
             right through a pause set twice, a paused actor destroyed, reparenting in and out
             of a paused tree, and a paused parent destroyed retaining its children */
            const wgf_actor_t other = make(layer), under = make(other), gone = make(layer);
            wgf_actor_set_paused(other, true);
            wgf_actor_set_paused(other, true);
            wgf_actor_set_paused(gone, true);
            wgf_actor_destroy(gone, WGF_ACTOR_DESTROY_CHILDREN);
            step(0.0f);
            expect(wgf_actor_is_paused_in_tree(under) && !wgf_actor_is_paused_in_tree(mover),
                   "one still paused: paused in the tree under it alone");
            {
                const wgf_actor_t loose = make(layer), deep = make(loose), holder = make(layer);
                const wgf_actor_t kept = make(holder);
                wgf_actor_set_parent(loose, under);
                expect(wgf_actor_is_paused_in_tree(loose) && wgf_actor_is_paused_in_tree(deep),
                       "moved under a paused tree: paused in it, and everything under it");
                wgf_actor_set_parent(loose, layer);
                expect(!wgf_actor_is_paused_in_tree(loose) && !wgf_actor_is_paused_in_tree(deep),
                       "moved out: running again, all of it");
                wgf_actor_set_suspendable(holder, false);
                wgf_actor_set_paused(holder, true);
                wgf_core_priv_set_suspended(true);
                expect(wgf_actor_is_paused_in_tree(kept), "under a paused parent: paused in the tree");
                wgf_actor_set_paused(holder, false);
                expect(!wgf_actor_is_paused_in_tree(kept), "under an unsuspendable one: not suspended");
                wgf_actor_set_paused(holder, true);
                wgf_actor_destroy(holder, WGF_ACTOR_KEEP_CHILDREN);
                expect(wgf_actor_is_paused_in_tree(kept) && wgf_actor_is_paused_in_tree(deep),
                       "that parent destroyed retaining its children: the child suspended with the rest");
                wgf_core_priv_set_suspended(false);
                expect(!wgf_actor_is_paused_in_tree(kept), "nor paused by the parent that went");
                wgf_actor_destroy(loose, WGF_ACTOR_DESTROY_CHILDREN);
                wgf_actor_destroy(kept, WGF_ACTOR_DESTROY_CHILDREN);
            }
            wgf_actor_set_paused(other, false);
            expect(!wgf_actor_is_paused_in_tree(under), "none paused: nothing paused in the tree");
            wgf_actor_set_paused(level, true);
            expect(wgf_actor_is_paused_in_tree(mover), "paused again: paused in the tree under it");
            wgf_actor_set_paused(level, false);
            wgf_actor_destroy(other, WGF_ACTOR_DESTROY_CHILDREN);
        }
        { /* the game suspended (wgf_loop_set_suspended): every actor paused in the tree but those
             not suspendable and under them; an actor paused under one of those paused all the same */
            const wgf_actor_t menu = make(layer), spinner = make(menu), still = make(menu);
            const float x = wgf_actor_get_position(mover).x;
            wgf_actor_add_component(spinner, WGF_COMPONENT_MOTION);
            wgf_motion_set_velocity(spinner, 60, 0, 0);
            wgf_actor_add_component(still, WGF_COMPONENT_MOTION);
            wgf_motion_set_velocity(still, 60, 0, 0);
            wgf_actor_set_paused(still, true);
            expect(wgf_actor_set_suspendable(menu, false) && !wgf_actor_is_suspendable(menu) &&
                       wgf_actor_is_suspendable(spinner) && !wgf_actor_set_suspendable(0, false),
                   "not suspendable: its own flag (suspendable by default); no actor refused");
            wgf_core_priv_set_suspended(true);
            expect(wgf_actor_is_paused_in_tree(mover) && wgf_actor_is_paused_in_tree(layer) &&
                       !wgf_actor_is_paused_in_tree(menu) &&
                       !wgf_actor_is_paused_in_tree(spinner) && wgf_actor_is_paused_in_tree(still),
                   "suspended: paused in the tree, but what isn't suspendable and under it; paused, all the same");
            for (i = 0; i < 60; i++) step(1.0f / 60.0f);
            expect(near(wgf_actor_get_position(mover).x, x) && near(wgf_actor_get_position(spinner).x, 60) &&
                       near(wgf_actor_get_position(still).x, 0),
                   "suspended a second: the mover stays, the menu's spinner moves");
            wgf_core_priv_set_suspended(false);
            for (i = 0; i < 60; i++) step(1.0f / 60.0f);
            expect(near(wgf_actor_get_position(mover).x, x + 60), "resumed: the mover moves on");
            wgf_actor_destroy(menu, WGF_ACTOR_DESTROY_CHILDREN);
        }
        wgf_actor_destroy(level, WGF_ACTOR_DESTROY_CHILDREN);
        step(0.0f);
        count_events(0, 0, 0);
    }

    { /* disabled: an actor and everything under it passed by, by every system and every collider */
        const wgf_actor_t level = make(layer), mover = make(level), dying = make(level), faller = make(level);
        const wgf_actor_t capsule = make(level), left = make(level), right = make(level);
        int i;
        wgf_actor_add_component(mover, WGF_COMPONENT_MOTION);
        wgf_motion_set_velocity(mover, 60, 0, 0);
        wgf_actor_add_component(dying, WGF_COMPONENT_LIFETIME);
        wgf_lifetime_set_seconds(dying, 0.5f);
        wgf_actor_add_component(faller, WGF_COMPONENT_ARCADE2D);
        wgf_arcade2d_set_gravity(faller, 100);
        wgf_actor_add_component(capsule, WGF_COMPONENT_ARCADE3D);
        wgf_arcade3d_set_capsule(capsule, 0.5f, 2);
        wgf_arcade3d_set_gravity(capsule, 10);
        wgf_actor_add_component(left, WGF_COMPONENT_COLLIDER);
        wgf_collider_set_rectangle(left, 20, 20);
        wgf_actor_add_component(right, WGF_COMPONENT_COLLIDER);
        wgf_collider_set_rectangle(right, 20, 20);
        wgf_actor_set_position(left, 900, 900, 0);
        wgf_actor_set_position(right, 905, 900, 0);
        step(0.0f);
        expect(count_events(WGF_WORLD_EVENT_TRIGGER_ENTER, left, right) == 1, "enabled: the two meet");
        expect(wgf_actor_set_enabled(level, false) && wgf_actor_is_enabled(mover) &&
                   !wgf_actor_is_enabled_in_tree(mover) && !wgf_actor_is_paused_in_tree(mover) &&
                   wgf_actor_is_enabled_in_tree(layer),
               "disabled: its own flag, disabled in the tree under it, and not paused");
        for (i = 0; i < 60; i++) step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(mover).x, 0) && wgf_handle_is_alive(dying) &&
                   near(wgf_lifetime_get_seconds(dying), 0.5f) && near(wgf_actor_get_position(faller).y, 0) &&
                   near(wgf_actor_get_position(capsule).y, 0),
               "disabled a second: not moved, not counted down, neither body fallen");
        expect(count_events(WGF_WORLD_EVENT_TRIGGER_EXIT, left, right) == 1, "disabled: the two no longer meet");
        wgf_actor_set_parent(mover, layer);
        expect(wgf_actor_is_enabled_in_tree(mover), "moved out of a disabled tree: enabled in the tree");
        wgf_actor_set_parent(mover, level);
        expect(!wgf_actor_is_enabled_in_tree(mover), "and moved in: disabled in it");
        wgf_actor_set_enabled(level, true);
        for (i = 0; i < 60; i++) step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(mover).x, 60) && !wgf_handle_is_alive(dying) &&
                   wgf_actor_get_position(faller).y > 1 && wgf_actor_get_position(capsule).y < -1,
               "enabled again: moved, counted down, both bodies fallen");
        expect(count_events(WGF_WORLD_EVENT_TRIGGER_ENTER, left, right) == 1, "enabled again: the two meet again");
        wgf_actor_destroy(level, WGF_ACTOR_DESTROY_CHILDREN);
        step(0.0f);
        count_events(0, 0, 0);
    }

    { /* 2D bodies: falling onto a floor, walking into a wall, a jump to a ceiling, a grid */
        const wgf_actor_t floor = make(layer), wall = make(layer), roof = make(layer), hero = make(layer);
        const int cells[8] = {0, 0, 0, 0, 1, 1, 1, 1}; /* two rows of four: the lower solid */
        int i;
        wgf_actor_add_component(floor, WGF_COMPONENT_COLLIDER);
        wgf_collider_set_rectangle(floor, 400, 20);
        wgf_actor_set_position(floor, 1000, 1100, 0); /* its top at 1090 */
        wgf_actor_add_component(wall, WGF_COMPONENT_COLLIDER);
        wgf_collider_set_rectangle(wall, 20, 200);
        wgf_actor_set_position(wall, 1060, 1000, 0); /* its left at 1050 */
        wgf_actor_add_component(roof, WGF_COMPONENT_COLLIDER);
        wgf_collider_set_rectangle(roof, 400, 20);
        wgf_actor_set_position(roof, 1000, 1000, 0); /* its bottom at 1010 */
        wgf_actor_add_component(hero, WGF_COMPONENT_ARCADE2D);
        expect(near(wgf_arcade2d_get_size(hero).x, 1) && wgf_arcade2d_get_solid_mask(hero) == -1 &&
                   wgf_arcade2d_get_gravity(hero) == 0 && wgf_arcade2d_get_max_fall_speed(hero) == 0,
               "a body: 1 by 1, no gravity, every layer solid");
        expect(wgf_arcade2d_set_size(hero, 10, 10) && wgf_arcade2d_set_gravity(hero, 1000) &&
                   wgf_arcade2d_set_max_fall_speed(hero, 400) && near(wgf_arcade2d_get_max_fall_speed(hero), 400),
               "its size, gravity, and fastest fall");
        wgf_actor_set_position(hero, 1000, 1040, 0);
        for (i = 0; i < 120; i++) step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(hero).y, 1085) && wgf_arcade2d_is_grounded(hero) &&
                   near(wgf_arcade2d_get_velocity(hero).y, 0) && wgf_arcade2d_get_air_time(hero) == 0,
               "fallen onto the floor: standing on it, its fall stopped");
        expect(wgf_arcade2d_set_velocity(hero, 300, 0), "walking right");
        for (i = 0; i < 30; i++) { /* held: pushing on each tick, as a key held down */
            wgf_arcade2d_set_velocity(hero, 300, wgf_arcade2d_get_velocity(hero).y);
            step(1.0f / 60.0f);
        }
        expect(near(wgf_actor_get_position(hero).x, 1045) && wgf_arcade2d_is_blocked_right(hero) &&
                   near(wgf_arcade2d_get_velocity(hero).x, 0) && wgf_arcade2d_is_grounded(hero),
               "pushing against the wall: stopped by it, still standing");
        wgf_arcade2d_set_velocity(hero, 0, -2000);
        step(1.0f / 60.0f);
        expect(!wgf_arcade2d_is_grounded(hero) && wgf_arcade2d_get_air_time(hero) > 0, "jumped: in the air");
        for (i = 0; i < 10 && !wgf_arcade2d_is_blocked_above(hero); i++) step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(hero).y, 1015) && near(wgf_arcade2d_get_velocity(hero).y, 0),
               "its head against the roof: stopped");
        wgf_arcade2d_set_velocity(hero, 0, 0);
        wgf_arcade2d_set_gravity(hero, 100000);
        step(1.0f / 60.0f);
        expect(near(wgf_arcade2d_get_velocity(hero).y, 400), "its fall held to its fastest");
        expect(wgf_arcade2d_set_solid_mask(hero, 2), "the colliders' layer 1 not solid to it");
        for (i = 0; i < 30; i++) step(1.0f / 60.0f);
        expect(wgf_actor_get_position(hero).y > 1100 && !wgf_arcade2d_is_grounded(hero), "through the floor");

        /* a grid of cells: under another parent */
        wgf_arcade2d_set_solid_mask(hero, -1);
        wgf_actor_set_parent(hero, other_layer);
        wgf_actor_set_position(hero, 20, 0, 0);
        wgf_arcade2d_set_gravity(hero, 1000);
        expect(wgf_arcade2d_set_grid(other_layer, cells, 8, 4, 16, 0, 0) &&
                   wgf_arcade2d_get_grid_cell(other_layer, 1, 1) == 1 &&
                   wgf_arcade2d_get_grid_cell(other_layer, 1, 0) == 0 &&
                   wgf_arcade2d_get_grid_cell(other_layer, 9, 9) == 0,
               "a grid, its cells read");
        for (i = 0; i < 60; i++) step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(hero).y, 11) && wgf_arcade2d_is_grounded(hero),
               "standing on the grid's solid row");
        expect(wgf_arcade2d_set_grid_cell(other_layer, 1, 1, 0) && wgf_arcade2d_set_grid_cell(other_layer, 0, 1, 0) &&
                   !wgf_arcade2d_set_grid_cell(other_layer, 4, 0, 1),
               "cells under it opened; one outside refused");
        for (i = 0; i < 30; i++) step(1.0f / 60.0f);
        expect(wgf_actor_get_position(hero).y > 40, "fallen through the opening");
        expect(wgf_arcade2d_clear_grid(other_layer) && wgf_arcade2d_get_grid_cell(other_layer, 2, 1) == 0 &&
                   !wgf_arcade2d_clear_grid(other_layer),
               "the grid cleared");
        expect(!wgf_arcade2d_set_size(hero, -1, 1) && !wgf_arcade2d_set_velocity(hero, NAN, 0) &&
                   !wgf_arcade2d_set_gravity(hero, INFINITY) &&
                   !wgf_arcade2d_set_grid(other_layer, cells, 8, 0, 16, 0, 0) &&
                   !wgf_arcade2d_set_grid(other_layer, NULL, 8, 4, 16, 0, 0) &&
                   !wgf_arcade2d_set_grid(12345, cells, 8, 4, 16, 0, 0) &&
                   !wgf_arcade2d_set_grid(other_layer, cells, 8, 4, 0, 0, 0),
               "refusals");
        expect(!wgf_arcade2d_set_size(floor, 1, 1) && !wgf_arcade2d_is_grounded(floor), "no body: false");
        wgf_actor_destroy(floor, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(wall, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(roof, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(hero, WGF_ACTOR_DESTROY_CHILDREN);
        step(0.0f);
        count_events(0, 0, 0);
    }

    { /* 2D bodies on moving platforms: carried across, up, and down, and pushed up by one rising */
        const wgf_actor_t platform = make(layer), wall = make(layer), hero = make(layer), lift = make(layer);
        int i;
        wgf_actor_add_component(platform, WGF_COMPONENT_COLLIDER);
        wgf_collider_set_rectangle(platform, 100, 20);
        wgf_actor_set_position(platform, 2000, 2100, 0); /* its top at 2090 */
        wgf_actor_add_component(wall, WGF_COMPONENT_COLLIDER);
        wgf_collider_set_rectangle(wall, 20, 200);
        wgf_actor_set_position(wall, 2140, 2000, 0); /* its left at 2130 */
        wgf_actor_add_component(hero, WGF_COMPONENT_ARCADE2D);
        wgf_arcade2d_set_size(hero, 10, 10);
        wgf_arcade2d_set_gravity(hero, 1000);
        wgf_actor_set_position(hero, 2000, 2070, 0);
        for (i = 0; i < 60; i++) step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(hero).y, 2085) && wgf_arcade2d_is_grounded(hero), "on the platform");
        wgf_actor_add_component(platform, WGF_COMPONENT_MOTION);
        wgf_motion_set_velocity(platform, 60, 0, 0);
        for (i = 0; i < 30; i++) step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(hero).x, 2030) && near(wgf_actor_get_position(hero).y, 2085) &&
                   wgf_arcade2d_is_grounded(hero) && near(wgf_arcade2d_get_velocity(hero).x, 0),
               "carried across by its motion, its own velocity still 0");
        for (i = 0; i < 120; i++) step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(hero).x, 2125) && wgf_arcade2d_is_grounded(hero),
               "the wall stops it; the platform slides on under it");
        wgf_motion_set_velocity(platform, 0, 0, 0);
        wgf_actor_set_position(platform, 2000, 2100, 0);
        step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(hero).x, 1975), "the platform put back by the game: carried back with it");
        wgf_actor_set_position(hero, 2000, 2085, 0);
        step(1.0f / 60.0f);
        for (i = 0; i < 30; i++) { /* moved by the game each tick */
            const wgf_vec3_t at = wgf_actor_get_position(platform);
            wgf_actor_set_position(platform, at.x, at.y - 2, 0);
            step(1.0f / 60.0f);
        }
        expect(near(wgf_actor_get_position(hero).y, 2025) && wgf_arcade2d_is_grounded(hero),
               "carried up as the game raises it, standing on it");
        for (i = 0; i < 30; i++) {
            const wgf_vec3_t at = wgf_actor_get_position(platform);
            wgf_actor_set_position(platform, at.x, at.y + 3, 0);
            step(1.0f / 60.0f);
            expect(wgf_arcade2d_is_grounded(hero), "carried down, grounded every tick");
        }
        expect(near(wgf_actor_get_position(hero).y, 2115), "carried down with it");
        wgf_arcade2d_set_velocity(hero, 0, -300);
        step(1.0f / 60.0f);
        {
            const wgf_vec3_t at = wgf_actor_get_position(platform);
            wgf_actor_set_position(platform, at.x + 50, at.y, 0);
        }
        step(1.0f / 60.0f);
        expect(!wgf_arcade2d_is_grounded(hero) && near(wgf_actor_get_position(hero).x, 2000),
               "jumped off: no longer carried");
        wgf_actor_add_component(lift, WGF_COMPONENT_COLLIDER);
        wgf_collider_set_rectangle(lift, 40, 20);
        wgf_actor_set_position(lift, 2300, 2100, 0);
        wgf_arcade2d_set_velocity(hero, 0, 0);
        wgf_arcade2d_set_gravity(hero, 0); /* floating just above it */
        wgf_actor_set_position(hero, 2300, 2080, 0);
        step(1.0f / 60.0f);
        wgf_actor_set_position(lift, 2300, 2092, 0); /* its top at 2082, into the box (bottom 2085) */
        wgf_arcade2d_set_gravity(hero, 1000);
        step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(hero).y, 2077) && wgf_arcade2d_is_grounded(hero),
               "a solid rising into it pushes it up onto it");
        wgf_actor_destroy(platform, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(wall, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(lift, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(hero, WGF_ACTOR_DESTROY_CHILDREN);
        step(0.0f);
        count_events(0, 0, 0);
    }

    { /* 3D bodies: a floor, a wall, a ceiling, along z, a heightmap's grid, a moving platform, a push */
        const wgf_actor_t floor = make(layer), wall = make(layer), roof = make(layer), hero = make(layer);
        const wgf_actor_t lift = make(layer);
        const int heights[6] = {1, 1, 2, 1, 1, 1}; /* two rows of three: column 2 of row 0 a step higher */
        wgf_vec3_t blocked;
        int i;
        wgf_actor_add_component(floor, WGF_COMPONENT_COLLIDER);
        wgf_collider_set_box(floor, 40, 2, 40);
        wgf_actor_set_position(floor, 0, -1, 0); /* its top at 0 */
        wgf_actor_add_component(wall, WGF_COMPONENT_COLLIDER);
        wgf_collider_set_box(wall, 2, 10, 40);
        wgf_actor_set_position(wall, 6, 5, 0); /* its -x side at 5 */
        wgf_actor_add_component(roof, WGF_COMPONENT_COLLIDER);
        wgf_collider_set_box(roof, 40, 2, 40);
        wgf_actor_set_position(roof, 0, 11, 0); /* its bottom at 10 */
        wgf_actor_add_component(hero, WGF_COMPONENT_ARCADE3D);
        expect(near(wgf_arcade3d_get_size(hero).z, 1) && wgf_arcade3d_get_solid_mask(hero) == -1 &&
                   wgf_arcade3d_get_gravity(hero) == 0 && wgf_arcade3d_get_max_fall_speed(hero) == 0,
               "a 3D body: 1 by 1 by 1, no gravity, every layer solid");
        expect(wgf_arcade3d_set_size(hero, 1, 2, 1) && wgf_arcade3d_set_gravity(hero, 30) &&
                   wgf_arcade3d_set_max_fall_speed(hero, 40) && near(wgf_arcade3d_get_max_fall_speed(hero), 40),
               "its size, gravity, and fastest fall");
        wgf_actor_set_position(hero, 0, 3, 0);
        for (i = 0; i < 120; i++) step(1.0f / 60.0f);
        blocked = wgf_arcade3d_get_blocked(hero);
        expect(near(wgf_actor_get_position(hero).y, 1) && wgf_arcade3d_is_grounded(hero) && blocked.y == -1 &&
                   near(wgf_arcade3d_get_velocity(hero).y, 0) && wgf_arcade3d_get_air_time(hero) == 0,
               "fallen onto the floor: standing on it, its fall stopped");
        for (i = 0; i < 60; i++) {
            wgf_arcade3d_set_velocity(hero, 5, wgf_arcade3d_get_velocity(hero).y, 0);
            step(1.0f / 60.0f);
        }
        blocked = wgf_arcade3d_get_blocked(hero);
        expect(near(wgf_actor_get_position(hero).x, 4.5f) && blocked.x == 1 && wgf_arcade3d_is_grounded(hero),
               "into the wall: stopped at its side, still standing");
        for (i = 0; i < 60; i++) {
            wgf_arcade3d_set_velocity(hero, 0, wgf_arcade3d_get_velocity(hero).y, -3);
            step(1.0f / 60.0f);
        }
        expect(near(wgf_actor_get_position(hero).z, -3) && wgf_arcade3d_get_blocked(hero).z == 0,
               "along z, open: three units");
        wgf_arcade3d_set_velocity(hero, 0, 30, 0);
        step(1.0f / 60.0f);
        expect(!wgf_arcade3d_is_grounded(hero) && wgf_arcade3d_get_air_time(hero) > 0, "jumped: in the air");
        for (i = 0; i < 60 && wgf_arcade3d_get_blocked(hero).y != 1; i++) step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(hero).y, 9) && near(wgf_arcade3d_get_velocity(hero).y, 0),
               "its head against the roof: stopped");
        wgf_arcade3d_set_gravity(hero, 100000);
        step(1.0f / 60.0f);
        expect(near(wgf_arcade3d_get_velocity(hero).y, -40), "its fall held to its fastest");
        wgf_arcade3d_set_gravity(hero, 30);
        for (i = 0; i < 60; i++) step(1.0f / 60.0f);

        /* a moving platform: carried across by its motion, then up by the game; a push from below */
        wgf_actor_add_component(lift, WGF_COMPONENT_COLLIDER);
        wgf_collider_set_box(lift, 4, 1, 4);
        wgf_actor_set_position(lift, -10, 0.5f, 0); /* its top at 1 */
        wgf_actor_set_position(hero, -10, 2, 0);
        for (i = 0; i < 30; i++) step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(hero).y, 2) && wgf_arcade3d_is_grounded(hero), "on the platform");
        wgf_actor_add_component(lift, WGF_COMPONENT_MOTION);
        wgf_motion_set_velocity(lift, 0, 0, 6);
        for (i = 0; i < 30; i++) step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(hero).z, 3) && near(wgf_arcade3d_get_velocity(hero).z, 0) &&
                   wgf_arcade3d_is_grounded(hero),
               "carried along z by its motion, its own velocity still 0");
        wgf_motion_set_velocity(lift, 0, 0, 0);
        for (i = 0; i < 30; i++) {
            const wgf_vec3_t at = wgf_actor_get_position(lift);
            wgf_actor_set_position(lift, at.x, at.y + 0.1f, at.z);
            step(1.0f / 60.0f);
        }
        expect(near(wgf_actor_get_position(hero).y, 5) && wgf_arcade3d_is_grounded(hero),
               "carried up as the game raises it, standing on it");
        wgf_actor_set_position(lift, -10, 0.5f, 3);
        wgf_actor_set_position(hero, -10, 3, 3);
        wgf_arcade3d_set_gravity(hero, 0);
        wgf_arcade3d_set_velocity(hero, 0, 0, 0);
        step(1.0f / 60.0f);
        wgf_actor_set_position(lift, -10, 1.75f, 3); /* its top at 2.25, into the box (bottom 2) */
        wgf_arcade3d_set_gravity(hero, 30);
        step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(hero).y, 3.25f) && wgf_arcade3d_is_grounded(hero),
               "a box rising into it pushes it up onto it");

        /* a heightmap's grid: under another parent */
        wgf_actor_set_parent(hero, other_layer);
        wgf_actor_set_position(hero, 0.5f, 4, 0.5f);
        wgf_arcade3d_set_size(hero, 0.5f, 1, 0.5f);
        expect(wgf_arcade3d_set_grid_from_heights(other_layer, heights, 6, 3, 1, 0, 0, 0) &&
                   wgf_arcade3d_get_grid_cell(other_layer, 2, 0, 1) == 1 &&
                   wgf_arcade3d_get_grid_cell(other_layer, 0, 0, 1) == 0 &&
                   wgf_arcade3d_get_grid_cell(other_layer, 1, 1, 0) == 1 &&
                   wgf_arcade3d_get_grid_cell(other_layer, 9, 0, 0) == 0,
               "a grid from heights, its cells read");
        for (i = 0; i < 60; i++) step(1.0f / 60.0f);
        expect(near(wgf_actor_get_position(hero).y, 1.5f) && wgf_arcade3d_is_grounded(hero),
               "standing on the ground's top, a cell up");
        for (i = 0; i < 60; i++) {
            wgf_arcade3d_set_velocity(hero, 3, wgf_arcade3d_get_velocity(hero).y, 0);
            step(1.0f / 60.0f);
        }
        expect(near(wgf_actor_get_position(hero).x, 1.75f) && wgf_arcade3d_get_blocked(hero).x == 1,
               "into the higher column: stopped at its side");
        expect(wgf_arcade3d_set_grid_cell(other_layer, 1, 0, 0, 0) &&
                   wgf_arcade3d_set_grid_cell(other_layer, 0, 0, 0, 0) &&
                   !wgf_arcade3d_set_grid_cell(other_layer, 3, 0, 0, 1),
               "cells under it opened; one outside refused");
        wgf_arcade3d_set_velocity(hero, 0, 0, 0);
        for (i = 0; i < 60; i++) step(1.0f / 60.0f);
        expect(wgf_actor_get_position(hero).y < -1, "fallen through the opening");
        expect(wgf_arcade3d_clear_grid(other_layer) && wgf_arcade3d_get_grid_cell(other_layer, 2, 0, 1) == 0 &&
                   !wgf_arcade3d_clear_grid(other_layer),
               "the grid cleared");
        expect(!wgf_arcade3d_set_size(hero, -1, 1, 1) && !wgf_arcade3d_set_velocity(hero, 0, NAN, 0) &&
                   !wgf_arcade3d_set_gravity(hero, INFINITY) &&
                   !wgf_arcade3d_set_grid(other_layer, heights, 6, 3, 0, 1, 0, 0, 0) &&
                   !wgf_arcade3d_set_grid(other_layer, heights, 5, 3, 2, 1, 0, 0, 0) &&
                   !wgf_arcade3d_set_grid(other_layer, NULL, 6, 3, 2, 1, 0, 0, 0) &&
                   !wgf_arcade3d_set_grid(12345, heights, 6, 3, 2, 1, 0, 0, 0) &&
                   !wgf_arcade3d_set_grid_from_heights(other_layer, heights, 5, 3, 1, 0, 0, 0) &&
                   !wgf_arcade3d_set_grid_from_heights(other_layer, heights, 6, 3, 0, 0, 0, 0),
               "refusals");
        expect(!wgf_arcade3d_set_size(floor, 1, 1, 1) && !wgf_arcade3d_is_grounded(floor) &&
                   near(wgf_arcade3d_get_blocked(floor).y, 0),
               "no body: false");
        wgf_actor_destroy(floor, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(wall, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(roof, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(lift, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(hero, WGF_ACTOR_DESTROY_CHILDREN);
        step(0.0f);
        count_events(0, 0, 0);
    }

    { /* the colliders' query: what is within a radius, what a ray meets */
        const wgf_actor_t room = make(layer), ball = make(room), plank = make(room), rail = make(room),
                          crate = make(room), tri = make(room);
        const float triangle[6] = {0, -5, 5, 5, -5, 5};
        wgf_actor_t found[8];
        float hits[14];
        wgf_actor_add_component(ball, WGF_COMPONENT_COLLIDER); /* a circle at 10, 0, 0, radius 1 */
        wgf_actor_set_position(ball, 10, 0, 0);
        wgf_actor_add_component(plank, WGF_COMPONENT_COLLIDER); /* a rectangle 4 by 2 about 0, 10: y 9 to 11 */
        wgf_collider_set_rectangle(plank, 4, 2);
        wgf_actor_set_position(plank, 0, 10, 0);
        wgf_actor_add_component(rail, WGF_COMPONENT_COLLIDER); /* a segment along y -10 */
        wgf_collider_set_segment(rail, -5, -10, 5, -10);
        wgf_actor_add_component(crate, WGF_COMPONENT_COLLIDER); /* a box 2 on a side about 0, 0, 10 */
        wgf_collider_set_box(crate, 2, 2, 2);
        wgf_actor_set_position(crate, 0, 0, 10);
        wgf_actor_add_component(tri, WGF_COMPONENT_COLLIDER); /* a triangle, its top at 20, 15 */
        wgf_collider_set_polygon(tri, triangle, 6);
        wgf_actor_set_position(tri, 20, 20, 0);
        expect(wgf_collider_overlap_sphere(room, 0, 0, 0, 11, -1, found, 8) == 4,
               "within 11: the circle, the rectangle, the segment, the box; not the triangle");
        expect(wgf_collider_overlap_sphere(room, 0, 0, 0, 9.2f, -1, found, 8) == 3,
               "within 9.2: the circle (as a sphere), the rectangle, the box; not the segment");
        wgf_collider_set_collision_layer(ball, 2);
        expect(wgf_collider_overlap_sphere(room, 0, 0, 0, 9.2f, 1, found, 8) == 2 &&
                   wgf_collider_overlap_sphere(room, 0, 0, 0, 9.2f, 2, found, 8) == 1 && found[0] == ball,
               "by layer: the circle on layer 2 found by its mask alone");
        expect(wgf_collider_overlap_sphere(room, 0, 0, 0, 11, -1, found, 2) == 2, "as many as fit");
        expect(wgf_collider_cast_ray(room, -20, 0, 0, 3, 0, 0, 100, -1, found, 8, hits, 14) == 1 && found[0] == ball &&
                   near(hits[0], 9) && near(hits[3], -1) && near(hits[6], 29),
               "a ray across: the circle's near side, 29 along, its normal facing back");
        expect(wgf_collider_cast_ray(room, 0, -20, 0, 0, 1, 0, 100, -1, found, 8, hits, 14) == 2 && found[0] == rail &&
                   found[1] == plank && near(hits[6], 10) && near(hits[4], -1) && near(hits[13], 29),
               "a ray up: the segment, then the rectangle, nearest first");
        expect(wgf_collider_cast_ray(room, 0, -20, 0, 0, 1, 0, 100, -1, found, 1, NULL, 0) == 1 && found[0] == rail,
               "as many as fit: the nearest");
        expect(wgf_collider_cast_ray(room, 0, -20, 0, 0, 1, 0, 5, -1, found, 8, NULL, 0) == 0, "too short: none");
        expect(wgf_collider_cast_ray(room, 20, 0, 0, 0, 1, 0, 100, -1, found, 8, hits, 14) == 1 && found[0] == tri &&
                   near(hits[6], 15),
               "the triangle's top");
        expect(wgf_collider_cast_ray(room, 0, 0, 0, 0, 0, 1, 100, -1, found, 8, hits, 14) == 1 && found[0] == crate &&
                   near(hits[5], -1) && near(hits[6], 9),
               "a ray along z: the box, not the shapes of the plane");
        expect(wgf_collider_cast_ray(room, 0, 10, 0, 0, 0, 1, 100, -1, found, 8, hits, 14) == 1 && found[0] == plank &&
                   near(hits[6], 0) && near(hits[4], 0),
               "along z, starting inside the rectangle: at once, without a normal");
        expect(wgf_collider_cast_ray(room, 0, 0, 0, 0, 0, 0, 100, -1, found, 8, NULL, 0) == 0 &&
                   wgf_collider_cast_ray(room, 0, 0, 0, 1, 0, 0, 0, -1, found, 8, NULL, 0) == 0 &&
                   wgf_collider_cast_ray(room, 0, 0, 0, 1, 0, 0, 10, -1, NULL, 8, NULL, 0) == 0 &&
                   wgf_collider_overlap_sphere(room, 0, 0, 0, -1, -1, found, 8) == 0 &&
                   wgf_collider_overlap_sphere(room, 0, 0, 0, 5, -1, NULL, 8) == 0,
               "refusals: no direction, no distance, no array, a radius below 0");
        wgf_actor_destroy(room, WGF_ACTOR_DESTROY_CHILDREN);
        step(0.0f);
        count_events(0, 0, 0);
    }

    /* the probes */
    wgf_actor_add_behavior(a, "Rock");
    wgf_actor_add_behavior(a, "Rock"); /* two of a name: the actor counted once */
    step(0.0f);
    expect(wgf_probe_get_value("ecs.entities") == 2 && wgf_probe_get_value("ecs.behavior.Rock") == 1, "probes");
    wgf_actor_destroy(a, WGF_ACTOR_DESTROY_CHILDREN);
    step(0.0f);
    expect(wgf_probe_get_value("ecs.entities") == 1 && wgf_probe_has_value("ecs.behavior.Rock") &&
               wgf_probe_get_value("ecs.behavior.Rock") == 0,
           "a behavior gone: 0, not missing");

    /* interpolation */
    wgf_world_clear();
    e = mover(layer, 0, 0);
    wgf_motion_set_velocity(e, 10, 0, 0);
    wgf_actor_set_rotation(e, 0, 0, 3.0f);
    wgf_motion_set_spin(e, 0, 0, 0.5f);
    step(1.0f);
    draw(0.5f);
    expect(near(drawn_x(e), 5), "drawn halfway between the ticks");
    wgf_actor_snap(e);
    draw(0.5f);
    expect(near(drawn_x(e), 10), "snapped: drawn where it is");

    wgf_world_clear();
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(other_layer, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_gfx_priv_stop();
    wgf_core_priv_shutdown();
    return failures == 0 ? 0 : 1;
}
