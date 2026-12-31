#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <GL/gl.h>

#include "layer/wgf_gfx_layer3d_look_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_app.h"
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
#include "wgf_shape3d.h"
#include "wgf_sprite.h"
#include "wgf_text.h"
#include "wgf_texture.h"
#include "wgf_window.h"

/* The samples of 3D views and of render targets (wgf_render_set_3d_msaa_samples, wgf_render_set_target_msaa_samples)
 * in a window (tools/run_in_xvfb.py, OpenGL on a virtual display), its pixels read back; run twice, in a window
 * without MSAA and in one with it (WGF_TEST_MSAA). A turned square, white over black, whose edges have grays where they
 * are smoothed and don't where they aren't, with everything else a layer draws beside it, so that each of the
 * pipelines is applied in a pass of other samples (sokol_gfx's validation stops the test at one that doesn't fit).
 * With 4 and with 1, back and forth, at a 3D scale, with a look, and in a target. What is drawn on the window's own
 * samples is read back here as one of them, so its edges aren't seen smoothed. */

#define SIZE 400

static int failures, frames;
static wgf_actor_t layer, camera, square, others;
static wgf_texture_t target;
static unsigned char pixels[SIZE * SIZE * 4], first[2][SIZE * SIZE * 4];

static void expect(int ok, const char *what)
{
    if (ok) return;
    printf("FAIL: %s\n", what);
    failures++;
}

static void draw(bool in_target)
{
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();
    wgf_gfx_priv_begin_frame();
    if (in_target) {
        wgf_render_begin_target(target);
        wgf_layer3d_draw(layer);
        wgf_render_end_target();
        wgf_draw_texture(target, 0, 0, SIZE, SIZE, WGF_COLOR_WHITE);
    } else {
        wgf_layer3d_draw(layer);
    }
    wgf_draw_rectangle(380, 0, 20, 20, WGF_COLOR_WHITE); /* 2D over it */
    wgf_gfx_priv_end_frame();
    glReadPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

/* How many of the pixels around the square are neither white nor black. */
static int grays(void)
{
    int count = 0, x, y;
    for (y = 120; y < 280; y++) {
        for (x = 120; x < 280; x++) {
            const int red = pixels[(y * SIZE + x) * 4];
            count += red > 10 && red < 245;
        }
    }
    return count;
}

static bool in_place(void)
{
    return pixels[(200 * SIZE + 200) * 4] == 255 && pixels[(200 * SIZE + 130) * 4] == 0 &&
           pixels[((SIZE - 10) * SIZE + 390) * 4] == 255;
}

static void test_views(void)
{
    const int window = wgf_window_get_msaa_samples();
    int turn;
    expect(wgf_render_get_3d_msaa_samples() == window, "the window's by default");
    expect(!wgf_render_set_3d_msaa_samples(2) && !wgf_render_set_3d_msaa_samples(-1) &&
               !wgf_render_set_3d_msaa_samples(8) && wgf_render_get_3d_msaa_samples() == window,
           "0, 1, or 4 alone");
    draw(false);
    expect(grays() == 0 && in_place(), "not smoothed in a window without samples");
    for (turn = 0; turn < 4; turn++) { /* 4, 1, and again: the same pictures */
        const int samples = turn % 2 == 0 ? 4 : 1;
        expect(wgf_render_set_3d_msaa_samples(samples) && wgf_render_get_3d_msaa_samples() == samples, "set");
        draw(false);
        expect(samples == 1 ? grays() == 0 : grays() > 100 || window > 1,
               samples == 4 ? "4 smooth its edges" : "1 doesn't");
        expect(in_place(), "where it was");
        if (turn < 2) memcpy(first[turn], pixels, sizeof(pixels));
        else expect(memcmp(first[turn - 2], pixels, sizeof(pixels)) == 0, "the same again");
    }
    wgf_render_set_3d_msaa_samples(0);
    draw(false);
    expect(memcmp(first[window > 1 ? 0 : 1], pixels, sizeof(pixels)) == 0,
           "through a target of its own as it is on a screen of as many samples");
}

static void test_with_others(void)
{
    wgf_render_set_3d_msaa_samples(4);
    wgf_render_set_3d_scale(0.5f);
    draw(false);
    expect(wgf_render_get_3d_msaa_samples() == 4 && grays() > 100 && in_place(), "at a 3D scale");
    wgf_render_set_3d_scale(1);
    draw(false);
    expect(memcmp(first[0], pixels, sizeof(pixels)) == 0, "the scale set back, its samples stay");
    wgf_layer3d_set_saturation(layer, 1.0001f); /* a look, too slight to see */
    draw(false);
    expect(wgf_gfx_priv_look_get_passes() == 1 && grays() > 100 && in_place(), "with a look, 4");
    wgf_render_set_3d_msaa_samples(1);
    draw(false);
    expect(wgf_gfx_priv_look_get_passes() == 1 && grays() == 0 && in_place(), "with a look, 1");
    wgf_layer3d_set_saturation(layer, 1);
    wgf_render_set_3d_msaa_samples(0);
}

static void test_target(void)
{
    const int window = wgf_window_get_msaa_samples();
    const wgf_texture_t plain = wgf_texture_create_blank(4, 4);
    int turn;
    target = wgf_texture_create_target(SIZE, SIZE);
    expect(wgf_render_get_target_msaa_samples(target) == window, "a target has the window's");
    expect(!wgf_render_set_target_msaa_samples(target, 3) && !wgf_render_set_target_msaa_samples(plain, 4) &&
               !wgf_render_set_target_msaa_samples(0, 4) && wgf_render_get_target_msaa_samples(plain) == 0,
           "not 3, nor a texture that isn't a target");
    wgf_render_set_3d_msaa_samples(window > 1 ? 1 : 4); /* the views' aren't the target's */
    draw(true);
    expect((grays() > 100) == (window > 1) && in_place(), "a view in a target has the target's");
    for (turn = 0; turn < 4; turn++) {
        const int samples = turn % 2 == 0 ? 4 : 1;
        expect(wgf_render_set_target_msaa_samples(target, samples) &&
                   wgf_render_get_target_msaa_samples(target) == samples,
               "a target's set");
        draw(true);
        expect((samples == 4 ? grays() > 100 : grays() == 0) && in_place(), "a target's 4, and its 1");
    }
    expect(wgf_render_set_target_msaa_samples(target, 0) && wgf_render_get_target_msaa_samples(target) == window,
           "and back to the window's");
    wgf_render_set_3d_msaa_samples(0);
    wgf_resource_release(plain);
}

static void on_frame(void *user)
{
    (void)user;
    if (++frames < 5) return; /* the emitter has particles */
    test_views();
    test_with_others();
    test_target();
    if (failures == 0) printf("PASS\n");
    exit(failures == 0 ? 0 : 1);
}

static void on_init(void *user)
{
    const wgf_mesh_t mesh = wgf_mesh_create_cube(1, 1, 0.01f);
    const wgf_material_t white = wgf_material_create(WGF_MATERIAL_SHADING_UNLIT);
    const wgf_material_t glass = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    const wgf_texture_t blank = wgf_texture_create_blank(4, 4);
    wgf_actor_t child;
    (void)user;
    layer = wgf_layer3d_create();
    camera = wgf_camera3d_create();
    wgf_camera3d_set_orthographic(camera, true);
    wgf_camera3d_set_ortho_height(camera, 4);
    wgf_actor_set_position(camera, 0, 0, 10);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 0); /* white is white */
    square = wgf_model_create(mesh);
    wgf_model_set_material(square, 0, white);
    wgf_actor_set_rotation(square, 0, 0, 0.3f);
    wgf_actor_set_parent(square, layer);
    others = wgf_actor_create();
    wgf_actor_set_position(others, -1.4f, 1.4f, 0);
    wgf_actor_set_parent(others, layer);
    child = wgf_model_create(mesh);
    wgf_material_set_color(glass, "base_color", wgf_color_make(80, 90, 200, 128));
    wgf_material_set_alpha_mode(glass, WGF_ALPHA_MODE_BLEND, 0);
    wgf_model_set_material(child, 0, glass);
    wgf_model_set_outline(child, WGF_OUTLINE_VISIBLE);
    wgf_actor_set_scale(child, 0.3f, 0.3f, 0.3f);
    wgf_actor_set_parent(child, others);
    child = wgf_shape3d_create();
    wgf_shape3d_set_rectangle(child, 0.2f, 0.2f);
    wgf_actor_set_position(child, 0.4f, 0, 0);
    wgf_actor_set_parent(child, others);
    child = wgf_sprite_create(blank);
    wgf_sprite_set_size(child, 0.2f, 0.2f);
    wgf_actor_set_position(child, 0.4f, -0.3f, 0);
    wgf_actor_set_parent(child, others);
    child = wgf_text_create(0);
    wgf_text_set_string(child, "Ag");
    wgf_text_set_font_size(child, 0.2f);
    wgf_actor_set_position(child, 2.4f, 0, 0);
    wgf_actor_set_parent(child, others);
    child = wgf_emitter3d_create();
    wgf_emitter3d_set_life(child, 100, 100);
    wgf_emitter3d_set_size(child, 0.1f, 0.1f, 0);
    wgf_actor_set_parent(child, others);
    wgf_emitter3d_burst(child, 5);
    wgf_resource_release(blank);
    wgf_resource_release(white);
    wgf_resource_release(glass);
    wgf_resource_release(mesh);
}

int main(void)
{
    if (getenv("WGF_TEST_MSAA") != NULL) wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_app_enable_emitters();
    wgf_window_set_size(SIZE, SIZE);
    wgf_render_set_clear_color(WGF_COLOR_BLACK);
    wgf_app_run(on_init, NULL, on_frame, NULL, NULL);
    return 0;
}
