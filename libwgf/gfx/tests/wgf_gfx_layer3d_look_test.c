#include <math.h>
#include <stdio.h>

#include "layer/wgf_gfx_layer3d_look_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_core_priv.h"
#include "wgf_emitter3d.h"
#include "wgf_gfx_enable_priv.h"
#include "wgf_layer3d.h"
#include "wgf_log.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_platform_priv.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_shape3d.h"
#include "wgf_texture.h"
#include "wgf_trail3d.h"

/* A 3D layer's bloom and grading on sokol's dummy backend (a headless build): what a layer is set to, which of
 * it is drawn by an image of its own, and in how many passes; sokol's checks hold each pipeline applied there
 * to the image's format. Pixels: wgf_gfx_layer3d_look_window_test. */

static int failures;

static void check(int ok, const char *what, int line)
{
    if (ok) return;
    printf("FAIL: line %d: %s\n", line, what);
    failures++;
}
#define CHECK(c) check((c) ? 1 : 0, #c, __LINE__)

static int passes(wgf_actor_t layer)
{
    wgf_platform_priv_set_size(640, 480);
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    wgf_gfx_priv_end_frame();
    return wgf_gfx_priv_look_get_passes();
}

static void test_settings(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create();
    CHECK(wgf_layer3d_get_bloom(layer) == 0.0f && wgf_layer3d_get_bloom_threshold(layer) == 1.0f);
    CHECK(wgf_layer3d_get_bloom_radius(layer) == 0.5f && wgf_layer3d_get_contrast(layer) == 1.0f);
    CHECK(wgf_layer3d_get_saturation(layer) == 1.0f && wgf_layer3d_get_color_filter(layer) == WGF_COLOR_WHITE);
    CHECK(wgf_layer3d_set_bloom(layer, 0.7f) && wgf_layer3d_get_bloom(layer) == 0.7f);
    CHECK(wgf_layer3d_set_bloom(layer, -1) && wgf_layer3d_get_bloom(layer) == 0.0f);
    CHECK(!wgf_layer3d_set_bloom(layer, NAN) && !wgf_layer3d_set_bloom(layer, INFINITY));
    CHECK(wgf_layer3d_set_bloom_threshold(layer, 2) && wgf_layer3d_get_bloom_threshold(layer) == 2.0f);
    CHECK(wgf_layer3d_set_bloom_radius(layer, 3) && wgf_layer3d_get_bloom_radius(layer) == 1.0f);
    CHECK(wgf_layer3d_set_contrast(layer, 1.5f) && wgf_layer3d_get_contrast(layer) == 1.5f);
    CHECK(wgf_layer3d_set_saturation(layer, 0) && wgf_layer3d_get_saturation(layer) == 0.0f);
    CHECK(wgf_layer3d_set_color_filter(layer, WGF_COLOR_GOLD));
    CHECK(wgf_layer3d_get_color_filter(layer) == WGF_COLOR_GOLD);
    CHECK(!wgf_layer3d_set_bloom(camera, 1) && !wgf_layer3d_set_bloom_threshold(0, 1));
    CHECK(!wgf_layer3d_set_bloom_radius(camera, 1) && !wgf_layer3d_set_contrast(camera, 1));
    CHECK(!wgf_layer3d_set_saturation(camera, 1) && !wgf_layer3d_set_color_filter(camera, 0));
    CHECK(wgf_layer3d_get_bloom(camera) == 0.0f && wgf_layer3d_get_contrast(0) == 0.0f);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(camera, WGF_ACTOR_DESTROY_CHILDREN);
}

/* A layer of a model, an outlined one, a shape, particles, and a trail: each kind of pipeline there is. */
static void test_passes(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create(), shape = wgf_shape3d_create();
    const wgf_actor_t emitter = wgf_emitter3d_create(), trail = wgf_trail3d_create();
    const wgf_mesh_t cube = wgf_mesh_create_cube(1, 1, 1);
    const wgf_actor_t model = wgf_model_create(cube), outlined = wgf_model_create(cube);
    wgf_texture_t target;
    int all, i;
    wgf_actor_set_position(camera, 0, 0, 10);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    wgf_actor_set_parent(model, layer);
    wgf_actor_set_position(outlined, 2, 0, 0);
    wgf_model_set_outline(outlined, WGF_OUTLINE_BOTH);
    wgf_actor_set_parent(outlined, layer);
    wgf_shape3d_set_sphere(shape, 1);
    wgf_actor_set_parent(shape, layer);
    wgf_emitter3d_burst(emitter, 10);
    wgf_actor_set_parent(emitter, layer);
    wgf_trail3d_set_edge(trail, 0, -1, 0, 0, 1, 0);
    wgf_trail3d_set_emitting(trail, true);
    wgf_actor_set_parent(trail, layer);

    CHECK(passes(layer) == 0);
    wgf_layer3d_set_bloom_threshold(layer, 0.5f); /* without a strength: nothing yet */
    CHECK(passes(layer) == 0);
    wgf_layer3d_set_saturation(layer, 0.5f);
    CHECK(passes(layer) == 1); /* the picture onto the screen */
    wgf_layer3d_set_bloom(layer, 0.5f);
    all = passes(layer);
    CHECK(all == 5 + 4 + 1); /* of 240, 120, 60, 30, and 15 pixels, back up four of them, and the screen */
    for (i = 0; i < 4; i++) {
        wgf_actor_set_position(trail, (float)i, 0, 0);
        CHECK(passes(layer) == all);
    }
    wgf_render_set_3d_scale(0.5f); /* a level fewer */
    CHECK(passes(layer) == all - 2);
    wgf_render_set_3d_scale(1.0f);
    CHECK(wgf_render_get_3d_scale() == 1.0f);

    target = wgf_texture_create_target(64, 64); /* the application's own target: as it is */
    wgf_gfx_priv_begin_frame();
    wgf_render_begin_target(target);
    wgf_layer3d_draw(layer);
    wgf_render_end_target();
    wgf_gfx_priv_end_frame();
    CHECK(wgf_gfx_priv_look_get_passes() == 0);
    wgf_resource_release(target);

    wgf_platform_priv_set_size(640, 480); /* two views of it in a frame, each with images of its own */
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    wgf_layer3d_draw(layer);
    wgf_gfx_priv_end_frame();
    CHECK(wgf_gfx_priv_look_get_passes() == all * 2);
    CHECK(passes(layer) == all);

    wgf_layer3d_set_bloom(layer, 0);
    wgf_layer3d_set_saturation(layer, 1);
    CHECK(passes(layer) == 0);
    wgf_layer3d_set_color_filter(layer, wgf_color_make(255, 255, 255, 0)); /* white, whatever its alpha */
    CHECK(passes(layer) == 0);
    wgf_layer3d_set_color_filter(layer, WGF_COLOR_RED);
    CHECK(passes(layer) == 1);
    wgf_resource_release(cube);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
}

int main(void)
{
    int i;
    wgf_core_priv_init();
    wgf_gfx_priv_enable_trails();
    for (i = 0; i < 2; i++) { /* the second time, all of it made again */
        CHECK(wgf_gfx_priv_start());
        test_settings();
        test_passes();
        wgf_gfx_priv_stop();
    }
    wgf_core_priv_shutdown();
    printf("%s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
