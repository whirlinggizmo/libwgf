#include <stdio.h>
#include <stdlib.h>

#include "layer/wgf_gfx_environment_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "layer/wgf_gfx_layer3d_shader_priv.h"
#include "layer/wgf_gfx_light_cells_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_camera3d.h"
#include "wgf_core_priv.h"
#include "wgf_decal3d.h"
#include "wgf_gfx_enable_priv.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_light_volume.h"
#include "wgf_log.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_platform_priv.h"
#include "wgf_render.h"
#include "wgf_resource.h"

/* A layer's lights read by the pixel, on sokol's dummy backend (a headless build): the layer's setting, what shares a
 * draw, the shaders built ahead, and the shaders' texts. Its pixels: wgf_gfx_light_cells_window_test. */

static int failures;

static void check(int ok, const char *what, int line)
{
    if (ok) return;
    printf("FAIL: line %d: %s\n", line, what);
    failures++;
}

#define CHECK(c) check((c) ? 1 : 0, #c, __LINE__)

static int draw_calls(wgf_actor_t layer)
{
    wgf_platform_priv_set_size(64, 64);
    wgf_platform_priv_headless_set_dpi_scale(1.0f);
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    wgf_gfx_priv_end_frame();
    return wgf_render_get_draw_calls();
}

static wgf_actor_t add_layer(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create();
    wgf_actor_set_position(camera, 0, 20, 20);
    wgf_actor_look_at(camera, 0, 0, 0, 0, 1, 0);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    return layer;
}

static wgf_actor_t add_light(wgf_actor_t layer, wgf_light_type_t type, float x, float z)
{
    const wgf_actor_t light = wgf_light_create(type);
    wgf_light_set_range(light, 2);
    wgf_actor_set_position(light, x, 1, z);
    wgf_actor_set_parent(light, layer);
    return light;
}

static void test_state(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), model = wgf_model_create(0);
    CHECK(wgf_gfx_priv_light_cells == NULL);
    CHECK(wgf_layer3d_get_lighting(layer) == WGF_LAYER3D_LIGHTING_PER_MODEL);
    CHECK(wgf_layer3d_set_lighting(layer, WGF_LAYER3D_LIGHTING_PER_MODEL) && wgf_gfx_priv_light_cells == NULL);
    CHECK(wgf_layer3d_set_lighting(layer, WGF_LAYER3D_LIGHTING_PER_PIXEL) && wgf_gfx_priv_light_cells != NULL);
    CHECK(wgf_layer3d_get_lighting(layer) == WGF_LAYER3D_LIGHTING_PER_PIXEL);
    CHECK(!wgf_layer3d_set_lighting(layer, (wgf_layer3d_lighting_t)2) &&
          !wgf_layer3d_set_lighting(layer, (wgf_layer3d_lighting_t)-1) &&
          wgf_layer3d_get_lighting(layer) == WGF_LAYER3D_LIGHTING_PER_PIXEL);
    CHECK(!wgf_layer3d_set_lighting(model, WGF_LAYER3D_LIGHTING_PER_PIXEL) &&
          wgf_layer3d_get_lighting(model) == WGF_LAYER3D_LIGHTING_PER_MODEL);
    CHECK(!wgf_layer3d_set_lighting(0, WGF_LAYER3D_LIGHTING_PER_PIXEL));
    wgf_actor_destroy(model, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
}

/* 64 cubes, each beside a light of its own: a draw each per model, and one for all of them per pixel. */
static void test_runs(void)
{
    const wgf_actor_t layer = add_layer();
    const wgf_mesh_t cube = wgf_mesh_create_cube(0.5f, 0.5f, 0.5f);
    wgf_actor_t models[64];
    int i, by_model, by_pixel;
    for (i = 0; i < 64; i++) {
        const float x = (float)(i % 8) * 2.5f - 8.75f, z = (float)(i / 8) * 2.5f - 8.75f;
        models[i] = wgf_model_create(cube);
        wgf_actor_set_position(models[i], x, 0, z);
        wgf_actor_set_parent(models[i], layer);
        add_light(layer, WGF_LIGHT_TYPE_POINT, x, z);
    }
    by_model = draw_calls(layer);
    wgf_layer3d_set_lighting(layer, WGF_LAYER3D_LIGHTING_PER_PIXEL);
    by_pixel = draw_calls(layer);
    printf("64 cubes by 64 lights: %d draw calls per model, %d per pixel\n", by_model, by_pixel);
    CHECK(by_model - by_pixel == 63);
    wgf_model_set_max_lights(models[3], 2); /* lists of its own */
    CHECK(draw_calls(layer) == by_pixel + 1);
    wgf_model_set_max_lights(models[3], 0); /* and none */
    CHECK(draw_calls(layer) == by_pixel + 1);
    wgf_model_set_max_lights(models[3], 16); /* and of twice the room */
    CHECK(draw_calls(layer) == by_pixel + 1);
    wgf_model_set_max_lights(models[3], 8);
    for (i = 0; i < 20; i++) wgf_model_set_light_layer(models[i], 1 << i); /* more sets than there are */
    wgf_log_set_level(WGF_LOG_LEVEL_ERROR);
    CHECK(draw_calls(layer) > by_pixel && draw_calls(layer) <= by_pixel + 20);
    wgf_log_set_level(WGF_LOG_LEVEL_INFO);
    for (i = 0; i < 64; i++) wgf_actor_set_visible(models[i], false); /* nothing lit */
    draw_calls(layer);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_resource_release(cube);
}

/* The shaders built ahead: one per model of them, whatever highlights there are, and one more for the shadows. */
static void test_prepare(void)
{
    const wgf_actor_t layer = add_layer();
    const wgf_mesh_t cube = wgf_mesh_create_cube(1, 1, 1);
    const wgf_actor_t model = wgf_model_create(cube);
    wgf_actor_t lamp;
    int i;
    wgf_actor_set_parent(model, layer);
    wgf_layer3d_set_lighting(layer, WGF_LAYER3D_LIGHTING_PER_PIXEL);
    lamp = add_light(layer, WGF_LIGHT_TYPE_POINT, 0, 2);
    wgf_light_set_range(lamp, 9);
    CHECK(wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_NONE) == 1);
    CHECK(wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_HIGHLIGHTS) == 0);
    wgf_light_set_shadow_casting(lamp, true);
    CHECK(wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_NONE) == 1);
    for (i = 0; i < 12 && wgf_render_get_waiting_count() > 0; i++) draw_calls(layer);
    CHECK(wgf_render_get_waiting_count() == 0);
    CHECK(wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_NONE) == 0);
    CHECK(wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_SHADOWS) == 2); /* a sun's, and both kinds' */
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_resource_release(cube);
}

/* Each text that the layer has for its pixels' lights, and a light volume's reading put into it. */
static void test_patch(void)
{
    const wgf_actor_t volume = wgf_light_volume_create(1, 1, 1, 1), decal = wgf_decal3d_create(0);
    int unpatched = 0;
    const int patched = wgf_gfx_priv_layer3d_patch_all(&unpatched);
    CHECK(unpatched == 0);
#if defined(__EMSCRIPTEN__)
    (void)patched; /* the dummy backend's texts are OpenGL's, which a page's build doesn't have */
#else
    CHECK(patched == 2 * 5 * 24); /* with decals and without, by each form of the lights */
#endif
    CHECK(wgf_gfx_priv_light_cells->patch("void main(){gl=1.;}", false) == NULL);
    wgf_actor_destroy(decal, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(volume, WGF_ACTOR_DESTROY_CHILDREN);
}

int main(void)
{
    wgf_core_priv_init();
    wgf_gfx_priv_enable_shadows();
    wgf_gfx_priv_enable_decals();
    CHECK(wgf_gfx_priv_start());
    test_state();
    wgf_gfx_priv_layer3d_set_environment_texts(wgf_gfx_priv_environment_shader_text);
    test_prepare(); /* before any other draws with them */
    test_runs();
    test_patch();
    wgf_gfx_priv_stop();
    CHECK(wgf_gfx_priv_light_cells == NULL);
    wgf_core_priv_shutdown();
    printf("%s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
