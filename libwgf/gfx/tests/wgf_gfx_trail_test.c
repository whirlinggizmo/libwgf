#include <math.h>
#include <stdio.h>

#include "render/wgf_gfx_render_priv.h"
#include "trail/wgf_gfx_trail_priv.h"
#include "wgf_actor.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_priv.h"
#include "wgf_gfx_enable_priv.h"
#include "wgf_layer3d.h"
#include "wgf_log.h"
#include "wgf_platform_priv.h"
#include "wgf_trail3d.h"

/* 3D trails (wgf_trail3d.h) on sokol's dummy backend, by the triangles they record: refused until enabled;
 * the settings and their refusals; the ribbon of a blade swung at 30 frames a second, on its circle between
 * frames as at them, as long as its life and its colors blended over it; ended when it stops emitting, and
 * not joined when it starts again; where its hand is drawn, under a parent that moves; held while paused;
 * broken by a frame that isn't drawn, or hides it; cleared; one trail's beside another's; and gone with its
 * actor. */

static int failures;
static wgf_actor_t layer, hand, trail;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static int near(float a, float b, float within)
{
    return fabsf(a - b) <= within;
}

/* A frame: the parts' update, the layer drawn. Its corners in `*v`, and how many. */
static int frame(float dt, const wgf_gfx_priv_trail_vertex_t **v)
{
    static const wgf_gfx_priv_trail_vertex_t *unread;
    int count;
    wgf_gfx_priv_end_frame(); /* the last one, whose corners were read */
    wgf_core_priv_part_update(dt);
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    *(v != NULL ? v : &unread) = wgf_gfx_priv_trail_get_vertices(&count);
    return count;
}

/* `frames` of the hand turning `turn` radians each about z, 30 a second; the last one's corners. */
static int swing(int frames, float turn, const wgf_gfx_priv_trail_vertex_t **v)
{
    int count = 0, i;
    for (i = 0; i < frames; i++) {
        wgf_actor_set_rotation(hand, 0, 0, wgf_actor_get_rotation(hand).z + turn);
        wgf_actor_snap(hand);
        count = frame(1.0f / 30.0f, v);
    }
    return count;
}

/* The angle about z of a corner. */
static float angle_of(const wgf_gfx_priv_trail_vertex_t *v)
{
    return atan2f(v->y, v->x);
}

static void settings(void)
{
    wgf_vec3_t at;
    expect(wgf_actor_get_kind(trail) == WGF_ACTOR_KIND_TRAIL3D && !wgf_trail3d_is_emitting(trail) &&
               near(wgf_trail3d_get_life(trail), 0.2f, 1e-6f) && wgf_trail3d_get_edge_start(trail).y == 0.0f &&
               wgf_trail3d_get_edge_end(trail).y == 1.0f && wgf_trail3d_get_start_color(trail) == 0xFFFFFFFFu &&
               wgf_trail3d_get_end_color(trail) == 0xFFFFFF00u &&
               wgf_trail3d_get_alpha_mode(trail) == WGF_ALPHA_MODE_ADD,
           "a trail as it is created");
    expect(wgf_trail3d_set_edge(trail, 1, 0, 0, 2, 0, 0) && wgf_trail3d_get_edge_start(trail).x == 1.0f &&
               wgf_trail3d_get_edge_end(trail).x == 2.0f && !wgf_trail3d_set_edge(trail, NAN, 0, 0, 1, 1, 1) &&
               !wgf_trail3d_set_edge(trail, 0, 0, 0, 1, INFINITY, 1) && wgf_trail3d_get_edge_end(trail).x == 2.0f,
           "its edge, one that isn't finite refused");
    expect(!wgf_trail3d_set_life(trail, 0) && !wgf_trail3d_set_life(trail, -1) && !wgf_trail3d_set_life(trail, NAN) &&
               wgf_trail3d_set_life(trail, 0.2f),
           "its life, one that isn't above 0 refused");
    expect(!wgf_trail3d_set_alpha_mode(trail, WGF_ALPHA_MODE_OPAQUE) &&
               !wgf_trail3d_set_alpha_mode(trail, WGF_ALPHA_MODE_MASK) &&
               wgf_trail3d_set_alpha_mode(trail, WGF_ALPHA_MODE_BLEND) &&
               wgf_trail3d_get_alpha_mode(trail) == WGF_ALPHA_MODE_BLEND &&
               wgf_trail3d_set_alpha_mode(trail, WGF_ALPHA_MODE_ADD),
           "ADD or BLEND, no other");
    wgf_log_set_level(WGF_LOG_LEVEL_FATAL); /* a handle that isn't a trail warns, on purpose */
    at = wgf_trail3d_get_edge_end(hand);
    expect(!wgf_trail3d_set_emitting(hand, true) && !wgf_trail3d_is_emitting(hand) && !wgf_trail3d_clear(hand) &&
               !wgf_trail3d_set_life(hand, 1) && wgf_trail3d_get_life(hand) == 0.0f && at.y == 0.0f &&
               !wgf_trail3d_set_color(hand, 1, 2) && wgf_trail3d_get_start_color(hand) == 0,
           "an actor that isn't a trail refused");
    wgf_log_set_level(WGF_LOG_LEVEL_INFO);
}

static void swung(void)
{
    const wgf_gfx_priv_trail_vertex_t *v;
    int count, i, off = 0;
    float newest, oldest;
    expect(swing(5, 0.3f, &v) == 0, "nothing until it emits");
    expect(wgf_trail3d_set_color(trail, wgf_color_make(200, 100, 0, 255), wgf_color_make(0, 100, 200, 0)),
           "its colors");
    wgf_trail3d_set_emitting(trail, true);
    expect(swing(1, 0.3f, &v) == 0, "one place of the edge isn't a ribbon yet");
    count = swing(20, 0.3f, &v); /* 0.67 s: more than its life */
    expect(count > 0 && count % 6 == 0, "a ribbon of quads");
    for (i = 0; i < count; i++) { /* a chord of 0.3 radians is 1.1% inside its circle */
        const float r = sqrtf(v[i].x * v[i].x + v[i].y * v[i].y);
        if (!near(r, 1.0f, 0.001f) && !near(r, 2.0f, 0.002f)) off++;
    }
    expect(off == 0, "on the blade's circles between the frames too: no corners");
    newest = angle_of(&v[count - 1]), oldest = angle_of(&v[0]);
    expect(near(remainderf(newest - wgf_actor_get_rotation(hand).z, 6.2831853f), 0, 1e-3f), "it ends at the blade");
    expect(near(remainderf(newest - oldest, 6.2831853f), 0.2f * 30.0f * 0.3f, 0.02f), "and is as long as its life");
    expect(v[count - 1].color[0] == 200 && v[count - 1].color[3] == 255 && v[0].color[2] >= 198 && v[0].color[3] <= 2,
           "its colors blended from the blade to its oldest end");
    { /* the same swing, looked at later: the oldest part is cut where its life ends, not at a frame's */
        const wgf_gfx_priv_trail_vertex_t *later;
        const int more = frame(1.0f / 90.0f, &later);
        expect(more > 0 && later[0].color[3] <= 2, "its oldest end is wherever its life ends");
    }
    wgf_trail3d_set_emitting(trail, false);
    count = swing(3, 0.3f, &v);
    expect(count > 0 && v[count - 1].color[3] < 255, "off, what is left fades out where it is");
    expect(swing(5, 0.3f, &v) == 0, "and is gone after its life");
}

static void apart(void)
{
    const wgf_gfx_priv_trail_vertex_t *v;
    int count, i, longest = 0;
    wgf_trail3d_clear(trail);
    wgf_trail3d_set_life(trail, 10);
    wgf_trail3d_set_emitting(trail, true);
    swing(4, 0.1f, NULL);
    wgf_trail3d_set_emitting(trail, false);
    swing(4, 0.1f, NULL);
    wgf_trail3d_set_emitting(trail, true);
    count = swing(4, 0.1f, &v);
    for (i = 0; i < count; i += 6) { /* no quad across the gap */
        if (fabsf(remainderf(angle_of(&v[i + 2]) - angle_of(&v[i]), 6.2831853f)) > 0.11f) longest++;
    }
    expect(count == 2 * 3 * 8 * 6 && longest == 0, "on again: another ribbon, not joined to the last");

    /* held while its hand is paused, with the ribbon as it was */
    wgf_actor_set_paused(hand, true);
    expect(swing(30, 0.0f, &v) == count, "paused, it holds");
    wgf_actor_set_paused(hand, false);
    expect(swing(1, 0.1f, &v) == count + 8 * 6, "and goes on, joined to where it was");

    /* a frame it is hidden in, and one the layer isn't drawn in */
    wgf_actor_set_visible(trail, false);
    expect(swing(2, 0.1f, NULL) == 0, "hidden, nothing is drawn");
    wgf_actor_set_visible(trail, true);
    count = swing(1, 0.1f, &v);
    expect(swing(1, 0.1f, &v) == count + 8 * 6, "shown again, the part it was hidden for is left out");
    expect(wgf_trail3d_clear(trail) && swing(1, 0.1f, NULL) == 0 && swing(1, 0.1f, NULL) == 8 * 6,
           "cleared: gone, and begun again from here");
}

static void carried(void)
{
    const wgf_actor_t body = wgf_actor_create(), other = wgf_trail3d_create();
    const wgf_gfx_priv_trail_vertex_t *v;
    int count, before, i;
    wgf_actor_set_parent(body, layer);
    wgf_actor_set_position(body, 0, 5, 0);
    wgf_actor_set_scale(body, 2, 2, 2);
    wgf_actor_set_parent(other, body);
    wgf_trail3d_set_edge(other, 0, 0, 0, 0, 1, 0);
    wgf_trail3d_set_emitting(other, true);
    wgf_trail3d_set_emitting(trail, false);
    wgf_trail3d_clear(trail);
    for (i = 0; i < 3; i++) {
        wgf_actor_set_position(body, (float)i, 5, 0);
        wgf_actor_snap(body);
        frame(1.0f / 60.0f, NULL);
    }
    wgf_actor_set_position(body, 3, 5, 0);
    wgf_actor_snap(body);
    count = frame(1.0f / 60.0f, &v);
    expect(count == 3 * 4 * 6 && near(v[0].x, 0, 1e-4f) && near(v[0].y, 5, 1e-4f) && near(v[1].y, 7, 1e-4f) &&
               near(v[count - 1].x, 3, 1e-4f),
           "in the layer where its parent carried it, by its parent's scale");
    wgf_trail3d_set_life(trail, 0.2f);
    wgf_trail3d_set_emitting(trail, true);
    swing(2, 0.1f, NULL);
    before = swing(1, 0.1f, &v);
    wgf_actor_destroy(other, WGF_ACTOR_DESTROY_CHILDREN);
    count = swing(1, 0.1f, &v);
    expect(count > 0 && count < before, "two at once, and one gone with its actor");
    wgf_actor_destroy(body, WGF_ACTOR_DESTROY_CHILDREN);
}

int main(void)
{
    wgf_actor_t camera;
    wgf_core_priv_init();
    wgf_platform_priv_set_size(320, 240);
    expect(wgf_gfx_priv_start(), "gfx starts");
    wgf_log_set_level(WGF_LOG_LEVEL_FATAL); /* the refusal logs, on purpose */
    expect(wgf_trail3d_create() == 0, "a trail before trails are enabled: refused");
    wgf_log_set_level(WGF_LOG_LEVEL_INFO);
    wgf_gfx_priv_enable_trails();
    layer = wgf_layer3d_create();
    camera = wgf_camera3d_create();
    wgf_actor_set_position(camera, 0, 0, 10);
    wgf_layer3d_set_camera(layer, camera);
    hand = wgf_actor_create();
    wgf_actor_set_parent(hand, layer);
    trail = wgf_trail3d_create();
    wgf_actor_set_parent(trail, hand);
    wgf_gfx_priv_begin_frame();

    settings();
    swung();
    apart();
    carried();

    wgf_gfx_priv_end_frame();
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_gfx_priv_stop();
    wgf_core_priv_shutdown();
    if (failures == 0) printf("wgf_gfx_trail_test: all passed\n");
    return failures == 0 ? 0 : 1;
}
