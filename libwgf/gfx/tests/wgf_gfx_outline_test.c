#include <math.h>
#include <stdio.h>
#include <string.h>

#include "layer/wgf_gfx_outline_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_core_priv.h"
#include "wgf_fs.h"
#include "wgf_gfx_enable_priv.h"
#include "wgf_layer3d.h"
#include "wgf_log.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_platform_priv.h"
#include "wgf_resource.h"
#include "wgf_time.h"

/* Outlines on sokol's dummy backend (a headless build): what a model is set to, a file's nodes by its root,
 * and the draws that makes. Pixels: wgf_gfx_outline_window_test. */

static int failures;

static void check(int ok, const char *what, int line)
{
    if (ok) return;
    printf("FAIL: line %d: %s\n", line, what);
    failures++;
}
#define CHECK(c) check((c) ? 1 : 0, #c, __LINE__)

static int draws(wgf_actor_t layer)
{
    wgf_platform_priv_set_size(640, 480);
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    wgf_gfx_priv_end_frame();
    return wgf_gfx_priv_outline_get_draw_calls();
}

static wgf_actor_t add_model(wgf_actor_t layer, wgf_mesh_t mesh, float x)
{
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_actor_set_position(model, x, 0, 0);
    wgf_actor_set_parent(model, layer);
    return model;
}

static wgf_actor_t add_layer(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create();
    wgf_actor_set_position(camera, 0, 0, 10);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    return layer;
}

static void test_settings(void)
{
    const wgf_actor_t model = wgf_model_create(0), camera = wgf_camera3d_create();
    const wgf_color_t red = wgf_color_make(255, 0, 0, 128);
    CHECK(wgf_model_get_outline(model) == WGF_OUTLINE_NONE && wgf_model_get_outline_width(model) == 2.0f);
    CHECK(wgf_model_get_outline_color(model) == WGF_COLOR_WHITE);
    CHECK(wgf_color_get_alpha(wgf_model_get_outline_fill_color(model)) == 0);
    CHECK(wgf_model_set_outline_color(model, red) && wgf_model_get_outline_color(model) == red);
    CHECK(wgf_model_get_outline(model) == WGF_OUTLINE_NONE); /* a color alone doesn't show one */
    CHECK(wgf_model_set_outline(model, WGF_OUTLINE_BOTH) && wgf_model_get_outline(model) == WGF_OUTLINE_BOTH);
    CHECK(!wgf_model_set_outline(model, (wgf_outline_t)4) && wgf_model_get_outline(model) == WGF_OUTLINE_BOTH);
    CHECK(wgf_model_set_outline_fill_color(model, red) && wgf_model_get_outline_fill_color(model) == red);
    CHECK(wgf_model_set_outline_width(model, 0) && wgf_model_get_outline_width(model) == 0.0f);
    CHECK(!wgf_model_set_outline_width(model, -1) && !wgf_model_set_outline_width(model, NAN));
    CHECK(!wgf_model_set_outline_width(model, INFINITY) && wgf_model_get_outline_width(model) == 0.0f);
    CHECK(wgf_model_get_outline_priority(model) == 0 && wgf_model_set_outline_priority(model, -4));
    CHECK(wgf_model_get_outline_priority(model) == -4 && !wgf_model_set_outline_priority(camera, 1));
    CHECK(!wgf_model_set_outline(camera, WGF_OUTLINE_BOTH) && !wgf_model_set_outline_color(0, red));
    CHECK(!wgf_model_set_outline_width(camera, 1) && !wgf_model_set_outline_fill_color(camera, red));
    CHECK(wgf_model_get_outline(0) == WGF_OUTLINE_NONE && wgf_model_get_outline_width(camera) == 0.0f);
    wgf_actor_destroy(model, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(camera, WGF_ACTOR_DESTROY_CHILDREN);
}

/* Alike models are one draw a step; what wouldn't show isn't drawn. */
static void test_draws(void)
{
    const wgf_actor_t layer = add_layer();
    const wgf_mesh_t cube = wgf_mesh_create_cube(1, 1, 1);
    wgf_actor_t models[3];
    int i;
    for (i = 0; i < 3; i++) models[i] = add_model(layer, cube, 2.0f * (float)(i - 1));
    CHECK(draws(layer) == 0);
    for (i = 0; i < 3; i++) wgf_model_set_outline(models[i], WGF_OUTLINE_HIDDEN);
    CHECK(draws(layer) == 2);
    wgf_model_set_outline_color(models[2], wgf_color_make(255, 0, 0, 255)); /* one that differs, its own */
    CHECK(draws(layer) == 4);
    wgf_model_set_outline(models[2], WGF_OUTLINE_NONE);
    CHECK(draws(layer) == 2);
    wgf_model_set_outline_priority(models[1], -1); /* two priorities, drawn one after the other */
    CHECK(draws(layer) == 4);
    wgf_model_set_outline_priority(models[1], 0);
    for (i = 0; i < 2; i++) wgf_model_set_outline(models[i], WGF_OUTLINE_BOTH);
    CHECK(draws(layer) == 3); /* the shape, the line hidden, the line in view */
    for (i = 0; i < 2; i++) wgf_model_set_outline_width(models[i], 0);
    CHECK(draws(layer) == 0);
    for (i = 0; i < 2; i++) wgf_model_set_outline_fill_color(models[i], WGF_COLOR_WHITE);
    CHECK(draws(layer) == 3); /* what is in view marked, the fill hidden, the fill in view */
    wgf_actor_set_visible(models[0], false);
    wgf_actor_set_visible(models[1], false);
    CHECK(draws(layer) == 0);
    wgf_resource_release(cube);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
}

/* A file of a "body" showing a triangle and an "arm" under it showing it too. */
static void test_file_root(void)
{
    static const char gltf[] =
        "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
        "\"nodes\":[{\"name\":\"body\",\"mesh\":0,\"children\":[1]},"
        "{\"name\":\"arm\",\"mesh\":0,\"translation\":[0,1,0]}],"
        "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}],"
        "\"buffers\":[{\"uri\":\"data:application/octet-stream;base64,"
        "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA\",\"byteLength\":36}],"
        "\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],"
        "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","
        "\"min\":[0,0,0],\"max\":[1,1,0]}]}";
    const wgf_actor_t layer = add_layer();
    const wgf_fs_task_t write =
        wgf_fs_write("outline-test/two.gltf", (const unsigned char *)gltf, (int)sizeof(gltf) - 1);
    const double start = wgf_time_get_seconds();
    wgf_actor_t root, arm;
    wgf_mesh_t file;
    while (wgf_fs_task_get_status(write) == WGF_FS_TASK_STATUS_PENDING && wgf_time_get_seconds() - start < 10.0) {
        wgf_core_priv_update();
    }
    wgf_fs_task_destroy(write);
    file = wgf_mesh_create("outline-test/two.gltf");
    root = add_model(layer, file, 0);
    wgf_model_set_outline(root, WGF_OUTLINE_VISIBLE); /* before its nodes are there */
    wgf_model_set_outline_width(root, 5);
    while (wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - start < 30.0) {
        wgf_core_priv_update();
    }
    arm = wgf_actor_find(root, "body/arm");
    CHECK(arm != 0 && wgf_model_get_outline(arm) == WGF_OUTLINE_VISIBLE && wgf_model_get_outline_width(arm) == 5.0f);
    CHECK(draws(layer) == 2);
    CHECK(wgf_model_set_outline_width(arm, 1)); /* its own from here, begun as its root's */
    CHECK(wgf_model_get_outline(arm) == WGF_OUTLINE_VISIBLE && wgf_model_get_outline_width(root) == 5.0f);
    CHECK(draws(layer) == 4);
    wgf_model_set_outline(root, WGF_OUTLINE_NONE);
    CHECK(wgf_model_get_outline(arm) == WGF_OUTLINE_VISIBLE && draws(layer) == 2);
    wgf_resource_release(file);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
}

int main(void)
{
    wgf_core_priv_init();
    wgf_gfx_priv_enable_gltf();
    CHECK(wgf_gfx_priv_start());
    wgf_log_set_level(WGF_LOG_LEVEL_ERROR); /* the refusals warn on purpose */
    test_settings();
    wgf_log_set_level(WGF_LOG_LEVEL_INFO);
    test_draws();
    test_file_root();
    wgf_gfx_priv_stop();
    CHECK(wgf_gfx_priv_start()); /* and all of it made again */
    test_draws();
    wgf_gfx_priv_stop();
    wgf_core_priv_shutdown();
    printf("%s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
