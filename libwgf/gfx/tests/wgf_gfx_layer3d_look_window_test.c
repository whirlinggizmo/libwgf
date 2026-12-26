#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <GL/gl.h>

#include "layer/wgf_gfx_layer3d_look_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_draw.h"
#include "wgf_emitter3d.h"
#include "wgf_layer3d.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_shader.h"
#include "wgf_shape3d.h"
#include "wgf_window.h"

/* A 3D layer's bloom and grading in a window (tools/run_in_xvfb.py, OpenGL on a virtual display), its pixels
 * read back (wgf_layer3d_set_bloom and the rest). Unlit squares seen straight on, 100 pixels a unit: the layer
 * through an image of its own, changed too little to see, is as it is without, at each tone mapping and under a
 * screen effect; the glow around a square four times as bright as white, by its strength, its threshold, and its
 * radius, and none around a white one; the grading; and 2D under and over the layer as it was. */

#define SIZE 400

static int failures, frames;
static wgf_actor_t layer, camera, bright, red, glass, shape;
static wgf_material_t invert;
static unsigned char pixels[SIZE * SIZE * 4], before[SIZE * SIZE * 4];

static void expect(int ok, const char *what)
{
    if (ok) return;
    printf("FAIL: %s\n", what);
    failures++;
}

static void draw(void)
{
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();
    wgf_gfx_priv_begin_frame();
    wgf_draw_rectangle(0, 300, 400, 100, wgf_color_make(0, 60, 120, 255)); /* under the layer, at the bottom */
    wgf_layer3d_draw(layer);
    wgf_draw_rectangle(380, 0, 20, 20, WGF_COLOR_WHITE); /* and over it */
    wgf_gfx_priv_end_frame();
    glReadPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

/* The pixel at (x, y) from the top left. */
static const unsigned char *at(int x, int y)
{
    return &pixels[((SIZE - 1 - y) * SIZE + x) * 4];
}

/* How many pixels of what was drawn aren't `before`'s, within `slack`: the edges too. */
static int differing(int slack)
{
    int i, count = 0;
    for (i = 0; i < SIZE * SIZE * 4; i++) count += i % 4 != 3 && abs(before[i] - pixels[i]) > slack;
    return count;
}

static void test_same(void)
{
    int mode;
    char what[64];
    for (mode = WGF_LAYER3D_TONEMAP_NONE; mode <= WGF_LAYER3D_TONEMAP_ACES; mode++) {
        wgf_layer3d_set_tonemap(layer, (wgf_layer3d_tonemap_t)mode, 0.5f);
        wgf_layer3d_set_saturation(layer, 1);
        draw();
        expect(wgf_gfx_priv_look_get_passes() == 0, "without a look, nothing of it is drawn");
        memcpy(before, pixels, sizeof(before));
        wgf_layer3d_set_saturation(layer, 1.0001f);
        draw();
        snprintf(what, sizeof(what), "the same through an image of its own, tone mapping %d", mode);
        expect(wgf_gfx_priv_look_get_passes() == 1 && differing(1) == 0, what);
    }
    wgf_render_set_3d_scale(0.5f);
    draw();
    expect(wgf_gfx_priv_look_get_passes() == 1 && at(100, 100)[0] > 200, "at a 3D scale, where it was");
    wgf_render_set_3d_scale(1);
}

static void test_effect(void)
{
    int i;
    wgf_layer3d_set_saturation(layer, 1);
    draw();
    for (i = 0; i < SIZE * SIZE * 4; i++) before[i] = (unsigned char)(255 - pixels[i]);
    wgf_render_add_effect(invert);
    wgf_layer3d_set_saturation(layer, 1.0001f);
    draw();
    expect(differing(1) == 0, "under a screen effect, the same way up");
    wgf_render_clear_effects();
    wgf_layer3d_set_saturation(layer, 1);
}

/* The square of 100 pixels in the middle alone, `exposure` stops brighter than white. */
static void test_bloom(void)
{
    const wgf_material_t lamp = wgf_model_get_material(bright, 0);
    int near_glow, far_glow, wide, strong, mirrored, mode, blue[3];
    wgf_actor_set_visible(red, false);
    wgf_actor_set_visible(glass, false);
    wgf_actor_set_visible(shape, false);
    wgf_actor_set_position(bright, 0, 0, 0);
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 0);
    wgf_layer3d_set_bloom(layer, 0.5f);
    draw();
    expect(at(262, 200)[0] == 0 && at(255, 200)[0] == 0, "what is white doesn't glow");
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 2);
    wgf_actor_set_visible(shape, true); /* a shape in front, whole, hides how bright the square is */
    wgf_shape3d_set_rectangle(shape, 1.2f, 1.2f);
    wgf_shape3d_set_color(shape, WGF_COLOR_WHITE);
    wgf_actor_set_position(shape, 0, 0, 1);
    draw();
    expect(at(275, 200)[0] == 0 && at(200, 200)[0] == 255, "nor does a white shape, or what is behind it");
    wgf_actor_set_visible(shape, false);
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 2);
    draw();
    near_glow = at(258, 200)[0], far_glow = at(330, 200)[0], mirrored = at(141, 200)[0];
    expect(near_glow > 40 && far_glow > 0 && near_glow > far_glow + 30, "what is brighter does, less farther away");
    expect(abs(near_glow - mirrored) <= 3 && abs(near_glow - at(200, 141)[0]) <= 3 &&
               abs(near_glow - at(200, 258)[0]) <= 3,
           "as much on each side");
    expect(at(390, 10)[1] == 255 && at(390, 10)[0] == 255, "2D over it is as it was");
    expect(at(200, 399)[2] >= 120 && at(200, 399)[1] >= 60, "2D under it shows, the glow added");
    wgf_layer3d_set_bloom(layer, 1);
    draw();
    strong = at(258, 200)[0];
    expect(strong > near_glow + 10, "stronger");
    wgf_layer3d_set_bloom(layer, 0.5f);
    wgf_layer3d_set_bloom_radius(layer, 1);
    draw();
    wide = at(330, 200)[0];
    expect(wide > far_glow + 5, "spread wider");
    wgf_layer3d_set_bloom_radius(layer, 0);
    draw();
    expect(at(258, 200)[0] > 0 && at(285, 200)[0] < 5, "and a rim");
    wgf_layer3d_set_bloom_radius(layer, 0.5f);
    wgf_layer3d_set_bloom_threshold(layer, 5);
    draw();
    expect(at(258, 200)[0] == 0, "not past the threshold: none");
    wgf_layer3d_set_bloom_threshold(layer, 1);
    for (mode = WGF_LAYER3D_TONEMAP_NEUTRAL; mode <= WGF_LAYER3D_TONEMAP_ACES; mode++) {
        /* a blue lamp, bleached as it is shown, glows as blue under each tone mapping */
        wgf_layer3d_set_tonemap(layer, (wgf_layer3d_tonemap_t)mode, 0);
        wgf_material_set_vec4(lamp, "base_color", 1, 2, 10, 1);
        draw();
        blue[mode] = at(262, 200)[2];
        expect(blue[mode] > 60 && at(262, 200)[0] * 3 < blue[mode] * 2 && abs(blue[mode] - blue[1]) < 25,
               "a glow of the light's own color");
    }
    wgf_material_set_vec4(lamp, "base_color", 1, 1, 1, 1);
    wgf_layer3d_set_bloom(layer, 0);
    wgf_actor_set_visible(red, true);
}

static void test_grading(void)
{
    const unsigned char *p;
    int plain;
    wgf_actor_set_position(bright, -1, 1, 0);
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 0);
    draw();
    plain = at(300, 100)[0];
    wgf_layer3d_set_saturation(layer, 0);
    draw();
    p = at(300, 100);
    expect(p[0] == p[1] && p[1] == p[2] && p[0] > 40 && p[0] < plain, "without color, a gray");
    wgf_layer3d_set_saturation(layer, 1);
    wgf_layer3d_set_color_filter(layer, wgf_color_make(255, 0, 0, 255));
    draw();
    expect(at(100, 100)[0] == 255 && at(100, 100)[1] == 0 && at(100, 100)[2] == 0, "white through a red glass");
    wgf_layer3d_set_color_filter(layer, WGF_COLOR_WHITE);
    wgf_layer3d_set_contrast(layer, 1.5f); /* the red is darker than middle gray */
    draw();
    p = at(300, 100);
    expect(p[0] < plain - 5 && p[1] < p[0] && at(100, 100)[0] == 255, "more contrast: dark darker, white white");
    wgf_layer3d_set_contrast(layer, 1);
}

static void on_frame(void *user)
{
    (void)user;
    if (++frames < 2 || wgf_resource_get_status(invert) == WGF_RESOURCE_STATUS_PENDING) {
        if (frames < 600) return;
        expect(0, "the effect's shader loads");
    }
    test_same();
    test_effect();
    test_bloom();
    test_grading();
    exit(failures == 0 ? 0 : 1);
}

static wgf_actor_t square(wgf_color_t color, float x, float y)
{
    const wgf_mesh_t mesh = wgf_mesh_create_cube(1, 1, 1);
    const wgf_material_t material = wgf_material_create(WGF_MATERIAL_SHADING_UNLIT);
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_material_set_color(material, "base_color", color);
    if (wgf_color_get_alpha(color) == 128) wgf_material_set_alpha_mode(material, WGF_ALPHA_MODE_BLEND, 0);
    wgf_model_set_material(model, 0, material);
    wgf_resource_release(material);
    wgf_resource_release(mesh);
    wgf_actor_set_position(model, x, y, 0);
    wgf_actor_set_parent(model, layer);
    return model;
}

static void on_init(void *user)
{
    wgf_shader_t shader;
    (void)user;
    wgf_asset_set_host(WGF_TEST_FILES);
    shader = wgf_shader_create("shaders/invert.wgfshader");
    invert = wgf_material_create_custom(shader);
    wgf_material_set_float(invert, "amount", 1.0f);
    wgf_resource_release(shader);
    layer = wgf_layer3d_create();
    camera = wgf_camera3d_create();
    wgf_camera3d_set_orthographic(camera, true);
    wgf_camera3d_set_ortho_height(camera, 4);
    wgf_actor_set_position(camera, 0, 0, 10);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    bright = square(WGF_COLOR_WHITE, -1, 1);
    red = square(wgf_color_make(110, 20, 30, 0), 1, 1); /* OPAQUE: drawn whole, whatever its alpha is */
    wgf_model_set_outline(red, WGF_OUTLINE_HIDDEN); /* its marks don't draw anything */
    glass = square(wgf_color_make(40, 200, 90, 128), 0.5f, -1.2f); /* over 2D alone */
    shape = wgf_shape3d_create();
    wgf_shape3d_set_rectangle(shape, 0.4f, 0.4f);
    wgf_shape3d_set_color(shape, WGF_COLOR_BLACK);
    wgf_actor_set_position(shape, 1, 1, 1);
    wgf_actor_set_parent(shape, layer);
}

int main(void)
{
    wgf_window_set_size(SIZE, SIZE);
    wgf_render_set_clear_color(WGF_COLOR_BLACK);
    wgf_app_run(on_init, NULL, on_frame, NULL, NULL);
    return 0;
}
