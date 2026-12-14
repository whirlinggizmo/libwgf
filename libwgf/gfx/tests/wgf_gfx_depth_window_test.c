#include <stdio.h>
#include <stdlib.h>

#include <GL/gl.h>

#include "render/wgf_gfx_render_priv.h"
#include "wgf_app.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_draw.h"
#include "wgf_layer3d.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_texture.h"
#include "wgf_window.h"

/* A layer over another, in a window (tools/run_in_xvfb.py, OpenGL on a virtual display), its
 * pixels read back: the world's red cube near its camera, and the weapon layer's green cube
 * farther from its own. Drawn after the world, the green is hidden behind the red; with the
 * weapon's depth cleared (wgf_layer3d_set_depth_cleared) it draws over it, the red still shown
 * around it. wgf_render_clear_depth under a clip clears only there; inside a render target, the
 * target's depth. */

static int failures;
static wgf_actor_t world, weapon;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

/* The pixel at (x, y) from the top-left of the 32-pixel-high canvas, exactly the color. */
static void expect_pixel(int x, int y, wgf_color_t color, const char *what)
{
    unsigned char rgba[4] = {0, 0, 0, 0};
    glReadPixels(x, 31 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    if (rgba[0] != wgf_color_get_red(color) || rgba[1] != wgf_color_get_green(color) ||
        rgba[2] != wgf_color_get_blue(color)) {
        printf("FAIL: %s: at %d, %d read %d %d %d, expected %d %d %d\n", what, x, y, rgba[0], rgba[1], rgba[2],
               wgf_color_get_red(color), wgf_color_get_green(color), wgf_color_get_blue(color));
        failures++;
    }
}

/* The world, then the weapon; between them, the depth cleared under a clip of x from 0 to 32
 * when `clip_half` (the left half). */
static void draw_frame(bool clip_half)
{
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(world);
    if (clip_half) {
        wgf_render_push_clip(0, 0, 32, 32);
        wgf_render_clear_depth();
        wgf_render_pop_clip();
    }
    wgf_layer3d_draw(weapon);
    wgf_gfx_priv_end_frame();
}

static int frames;

static void on_frame(void *user)
{
    (void)user;
    if (++frames != 2) return;

    expect(!wgf_layer3d_is_depth_cleared(weapon), "not cleared at first");
    draw_frame(false);
    expect_pixel(30, 16, WGF_COLOR_RED, "not cleared: the weapon hidden behind the nearer world");
    expect_pixel(34, 16, WGF_COLOR_RED, "and on its right");

    expect(wgf_layer3d_set_depth_cleared(weapon, true) && wgf_layer3d_is_depth_cleared(weapon),
           "the weapon's depth cleared");
    draw_frame(false);
    expect_pixel(30, 16, WGF_COLOR_GREEN, "cleared: the weapon drawn over the world");
    expect_pixel(34, 16, WGF_COLOR_GREEN, "and on its right");
    expect_pixel(23, 16, WGF_COLOR_RED, "the world still shown around it");
    expect_pixel(2, 2, WGF_COLOR_DARKGRAY, "the clear color past both");

    wgf_layer3d_set_depth_cleared(weapon, false);
    draw_frame(true);
    expect_pixel(30, 16, WGF_COLOR_GREEN, "the depth cleared under a clip: over the world inside it");
    expect_pixel(34, 16, WGF_COLOR_RED, "and hidden outside it");

    { /* into a render target: its own depth cleared; the target drawn over the screen to read it */
        const wgf_texture_t target = wgf_texture_create_target(64, 32);
        if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();
        wgf_gfx_priv_begin_frame();
        expect(wgf_render_begin_target(target), "a target begun");
        wgf_layer3d_draw(world);
        wgf_render_clear_depth();
        wgf_layer3d_draw(weapon);
        wgf_render_end_target();
        wgf_draw_texture(target, 0, 0, 64, 32, WGF_COLOR_WHITE);
        wgf_gfx_priv_end_frame();
        expect_pixel(30, 16, WGF_COLOR_GREEN, "in a target: the weapon over the world");
        expect_pixel(23, 16, WGF_COLOR_RED, "in a target: the world around it");
        wgf_resource_release(target);
    }

    expect(!wgf_layer3d_set_depth_cleared(wgf_camera3d_create(), true), "not a layer: refused");
    exit(failures == 0 ? 0 : 1);
}

/* A layer, its camera 5 in front of the origin, and an unlit cube 1.5 across at `z`, in `color`. */
static wgf_actor_t layer_with_cube(float z, wgf_color_t color)
{
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create();
    const wgf_material_t material = wgf_material_create(WGF_MATERIAL_SHADING_UNLIT);
    const wgf_actor_t cube = wgf_model_create(wgf_mesh_create_cube(1.5f, 1.5f, 1.5f));
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 0.0f);
    wgf_camera3d_set_fov(camera, 0.9f);
    wgf_actor_set_position(camera, 0.0f, 0.0f, 5.0f);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    wgf_material_set_color(material, "base_color", color);
    wgf_model_set_material(cube, 0, material);
    wgf_actor_set_position(cube, 0.0f, 0.0f, z);
    wgf_actor_set_parent(cube, layer);
    return layer;
}

int main(void)
{
    wgf_window_set_size(64, 32);
    wgf_render_set_clear_color(WGF_COLOR_DARKGRAY);
    world = layer_with_cube(3.0f, WGF_COLOR_RED);  /* 2 from its camera: a wall walked up to */
    weapon = layer_with_cube(0.0f, WGF_COLOR_GREEN); /* 5 from its own: behind the wall's depth */
    wgf_app_run(NULL, NULL, on_frame, NULL, NULL);
    return 0;
}
