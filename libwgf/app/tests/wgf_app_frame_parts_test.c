#include <stdio.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_arcade3d.h"
#include "wgf_camera3d.h"
#include "wgf_collider.h"
#include "wgf_component.h"
#include "wgf_debug.h"
#include "wgf_layer3d.h"
#include "wgf_loop.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_resource.h"
#include "wgf_time.h"

/* The parts of a frame's work, timed, through the loop with no window (a headless build): 0 until
 * a frame timed has ended; then the application's tick and frame callbacks, each made to wait, in
 * the app's part; a 3D arcade body over a box collider in physics; a layer of 2,000 cubes, drawn
 * in the frame callback, in drawing and not in the app's part; the ticks each frame ran, as the
 * tick callback counted them; and the parts within the frame's cost. */

#define TICK_WAIT 0.002  /* seconds each tick waits */
#define FRAME_WAIT 0.003 /* seconds each frame callback waits */

static int apart; /* the frames whose drawing isn't in the app's part */
static int failures;
static int frame;
static int ticks; /* the tick callbacks since the last frame callback */
static int last_ticks; /* those of the frame before */
static wgf_actor_t layer;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static void spin(double seconds)
{
    const double until = wgf_time_get_seconds() + seconds;
    while (wgf_time_get_seconds() < until) {
    }
}

static float part(wgf_frame_part_t p)
{
    return wgf_debug_get_frame_part_time(p);
}

static void on_init(void *user)
{
    const wgf_mesh_t cube = wgf_mesh_create_cube(1, 1, 1);
    const wgf_actor_t ground = wgf_actor_create();
    const wgf_actor_t body = wgf_actor_create();
    const wgf_actor_t camera = wgf_camera3d_create();
    int i;
    (void)user;
    layer = wgf_layer3d_create();
    wgf_layer3d_set_camera(layer, camera);
    wgf_actor_set_parent(camera, layer);
    wgf_actor_set_position(camera, 0, 10, 20);
    for (i = 0; i < 2000; i++) { /* enough that drawing them takes a measurable time */
        const wgf_actor_t model = wgf_model_create(cube);
        wgf_actor_set_position(model, (float)(i % 50) - 25.0f, 0.5f, -(float)(i / 50) - 5.0f);
        wgf_actor_set_parent(model, layer);
    }
    wgf_resource_release(cube);
    wgf_actor_set_parent(ground, layer);
    wgf_actor_set_parent(body, layer);
    wgf_actor_add_component(ground, WGF_COMPONENT_COLLIDER);
    wgf_collider_set_box(ground, 20, 1, 20);
    wgf_actor_set_position(ground, 0, -0.5f, 0);
    wgf_actor_set_position(body, 0, 2, 0);
    wgf_actor_add_component(body, WGF_COMPONENT_ARCADE3D);
    wgf_arcade3d_set_capsule(body, 0.4f, 1.8f);
}

static void on_tick(void *user)
{
    (void)user;
    ticks++;
    spin(TICK_WAIT);
}

static void on_frame(void *user)
{
    const int ran = last_ticks; /* the frame before's, which the calls report */
    (void)user;
    frame++;
    last_ticks = ticks;
    ticks = 0;
    if (frame <= 2) {
        expect(part(WGF_FRAME_PART_APP) == 0.0f, "0 in the frame of the first call, and the next");
    } else if (frame <= 12) {
        const float app = part(WGF_FRAME_PART_APP);
        const int frame_ticks = wgf_debug_get_frame_ticks();
        float sum = 0.0f;
        int p;
        expect(frame_ticks == ran, "the ticks the last frame ran, as its tick callback counted them");
        expect(app >= (float)(FRAME_WAIT + frame_ticks * TICK_WAIT) * 0.99f,
               "the app's part: its frame callback's and its ticks' waits");
        expect(part(WGF_FRAME_PART_DRAW) > 0.0f, "the layer drawn, in drawing");
        /* the app's own work beside its waits is microseconds, the layer's drawing a millisecond or so; more in a
           frame a busy machine stops, but in each one where the drawing is counted */
        if (app - (float)(FRAME_WAIT + frame_ticks * TICK_WAIT) < part(WGF_FRAME_PART_DRAW) * 0.5f) apart++;
        expect(frame_ticks == 0 || part(WGF_FRAME_PART_PHYSICS) > 0.0f, "an arcade body moved, in a frame with ticks");
        expect(frame_ticks > 0 || part(WGF_FRAME_PART_PHYSICS) == 0.0f, "no physics in a frame without ticks");
        expect(part(WGF_FRAME_PART_SKINNING) == 0.0f, "no skin, no skinning");
        for (p = WGF_FRAME_PART_PHYSICS; p <= WGF_FRAME_PART_APP; p++) sum += part((wgf_frame_part_t)p);
        expect(sum <= wgf_loop_get_frame_cost(), "the parts within the frame's cost");
        expect(part((wgf_frame_part_t)5) == 0.0f && part((wgf_frame_part_t)-1) == 0.0f, "a part that isn't one is 0");
    } else {
        expect(apart > 0, "and not much more: the layer, drawn in the frame callback, not counted in it");
        wgf_app_quit();
        return;
    }
    wgf_layer3d_draw(layer);
    spin(FRAME_WAIT);
}

int main(void)
{
    wgf_loop_set_tick_rate(120); /* more ticks than frames now and then */
    wgf_app_enable_arcade3d();
    wgf_app_run(on_init, on_tick, on_frame, NULL, NULL);
    if (failures == 0) printf("wgf_app_frame_parts_test: all passed\n");
    return failures == 0 ? 0 : 1;
}
