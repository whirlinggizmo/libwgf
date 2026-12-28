#include <math.h>
#include <stdio.h>

#include "layer/wgf_gfx_fog_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_core_priv.h"
#include "wgf_layer3d.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_platform_priv.h"
#include "wgf_resource.h"

/* A 3D layer's fog on sokol's dummy backend (a headless build): what a layer is set to and refuses, and that
 * nothing of the fog is reached before one is enabled. Pixels: wgf_gfx_fog_window_test. */

static int failures;

static void check(int ok, const char *what, int line)
{
    if (ok) return;
    printf("FAIL: line %d: %s\n", line, what);
    failures++;
}
#define CHECK(c) check((c) ? 1 : 0, #c, __LINE__)

static void test_settings(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), other = wgf_camera3d_create();
    CHECK(!wgf_layer3d_is_linear_fog_enabled(layer) && !wgf_layer3d_is_exponential_fog_enabled(layer) &&
          !wgf_layer3d_is_floor_fog_enabled(layer));
    CHECK(wgf_layer3d_get_linear_fog_start(layer) == 10 && wgf_layer3d_get_linear_fog_end(layer) == 100);
    CHECK(wgf_layer3d_get_exponential_fog_density(layer) == 0.02f && wgf_layer3d_get_floor_fog_density(layer) == 0.1f);
    CHECK(wgf_layer3d_get_floor_fog_height(layer) == 0 && wgf_layer3d_get_floor_fog_falloff(layer) == 2);
    CHECK(wgf_layer3d_set_linear_fog(layer, WGF_COLOR_GOLD, 0, 50) && !wgf_layer3d_is_linear_fog_enabled(layer));
    CHECK(wgf_layer3d_get_linear_fog_color(layer) == WGF_COLOR_GOLD && wgf_layer3d_get_linear_fog_end(layer) == 50);
    CHECK(!wgf_layer3d_set_linear_fog(layer, WGF_COLOR_RED, 50, 50)); /* refused: the swapped, and none left */
    CHECK(!wgf_layer3d_set_linear_fog(layer, WGF_COLOR_RED, 60, 20));
    CHECK(!wgf_layer3d_set_linear_fog(layer, WGF_COLOR_RED, -1, 20));
    CHECK(!wgf_layer3d_set_linear_fog(layer, WGF_COLOR_RED, 1, INFINITY));
    CHECK(wgf_layer3d_get_linear_fog_color(layer) == WGF_COLOR_GOLD && wgf_layer3d_get_linear_fog_start(layer) == 0);
    CHECK(wgf_layer3d_set_exponential_fog(layer, WGF_COLOR_BLUE, -3));
    CHECK(wgf_layer3d_get_exponential_fog_density(layer) == 0);
    CHECK(wgf_layer3d_get_exponential_fog_color(layer) == WGF_COLOR_BLUE);
    CHECK(!wgf_layer3d_set_exponential_fog(layer, WGF_COLOR_RED, NAN));
    CHECK(wgf_layer3d_set_floor_fog(layer, WGF_COLOR_GREEN, 0.3f, -4, -1));
    CHECK(wgf_layer3d_get_floor_fog_color(layer) == WGF_COLOR_GREEN && wgf_layer3d_get_floor_fog_height(layer) == -4);
    CHECK(wgf_layer3d_get_floor_fog_density(layer) == 0.3f && wgf_layer3d_get_floor_fog_falloff(layer) == 0);
    CHECK(!wgf_layer3d_set_floor_fog(layer, WGF_COLOR_GREEN, 0.3f, NAN, 1));
    CHECK(wgf_gfx_priv_fog == NULL);
    CHECK(wgf_layer3d_set_floor_fog_enabled(layer, true) && wgf_layer3d_is_floor_fog_enabled(layer));
    CHECK(wgf_gfx_priv_fog != NULL);
    CHECK(wgf_layer3d_set_floor_fog_enabled(layer, false) && !wgf_layer3d_is_floor_fog_enabled(layer));
    CHECK(wgf_layer3d_get_floor_fog_density(layer) == 0.3f);
    CHECK(!wgf_layer3d_set_linear_fog(other, WGF_COLOR_GOLD, 0, 50));
    CHECK(!wgf_layer3d_set_linear_fog_enabled(other, true));
    CHECK(!wgf_layer3d_is_linear_fog_enabled(other) && wgf_layer3d_get_linear_fog_end(other) == 0);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(other, WGF_ACTOR_DESTROY_CHILDREN);
}

/* A model drawn with fog, and its shaders built ahead with and without. */
static void test_draws(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create();
    const wgf_mesh_t mesh = wgf_mesh_create_cube(1, 1, 1);
    const wgf_actor_t model = wgf_model_create(mesh);
    int alone;
    wgf_actor_set_position(camera, 0, 0, 5);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    wgf_actor_set_parent(model, layer);
    alone = wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_NONE);
    CHECK(alone > 0 && wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_FOG) == alone);
    CHECK(wgf_layer3d_set_linear_fog(layer, WGF_COLOR_GOLD, 0, 50) && wgf_layer3d_set_linear_fog_enabled(layer, true));
    CHECK(wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_NONE) == 0); /* as named before */
    wgf_platform_priv_set_size(640, 480);
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    wgf_gfx_priv_end_frame();
    CHECK(wgf_gfx_priv_layer3d_get_draw_calls() == 1);
    CHECK(wgf_gfx_priv_fog_now == NULL);
    wgf_resource_release(mesh);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
}

int main(void)
{
    wgf_core_priv_init();
    CHECK(wgf_gfx_priv_start());
    test_settings();
    test_draws();
    wgf_gfx_priv_stop();
    CHECK(wgf_gfx_priv_fog == NULL);
    wgf_core_priv_shutdown();
    return failures == 0 ? 0 : 1;
}
