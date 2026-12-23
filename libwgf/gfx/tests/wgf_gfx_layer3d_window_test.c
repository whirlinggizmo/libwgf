#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include <GL/gl.h>
#include <stdlib.h>

#include "render/wgf_gfx_render_priv.h"
#include "wgf_app.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_image.h"
#include "wgf_draw.h"
#include "wgf_light.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_presentation.h"
#include "wgf_resource.h"
#include "wgf_render.h"
#include "wgf_shape3d.h"
#include "wgf_texture.h"
#include "wgf_layer3d.h"
#include "wgf_window.h"

/* A layer, in a window (tools/run_in_xvfb.py, OpenGL on a virtual display), its pixels
 * read back: an unlit red cube in front of the camera, its color exact (no tone
 * mapping of an unlit color: NONE), with a green 3D shape (unlit) above it; a lit white
 * cube beside it, black with no light, then lit by a sun facing it; a see-through blue
 * plane in front of the red, blended over it; and 2D drawn before and after the layer,
 * under and over it. Then under a presentation (FIT, 32 by 32 on 64 by 32): the layer
 * fills the design area, between the bars. */

static int failures;
static wgf_actor_t layer, camera, lit, glass, sun;
static wgf_actor_t unlit; /* the red cube */

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

/* The pixel at (x, y) from the top-left of the 32-pixel-high canvas, its channels
 * within `slack` of the color's. */
static void expect_pixel(int x, int y, wgf_color_t color, int slack, const char *what)
{
    unsigned char rgba[4] = {0, 0, 0, 0};
    glReadPixels(x, 31 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    if (abs(rgba[0] - (int)wgf_color_get_red(color)) > slack ||
        abs(rgba[1] - (int)wgf_color_get_green(color)) > slack ||
        abs(rgba[2] - (int)wgf_color_get_blue(color)) > slack) {
        printf("FAIL: %s: at %d, %d read %d %d %d, expected %d %d %d\n", what, x, y, rgba[0], rgba[1], rgba[2],
               wgf_color_get_red(color), wgf_color_get_green(color), wgf_color_get_blue(color));
        failures++;
    }
}

static void draw_frame(void)
{
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();
    wgf_gfx_priv_begin_frame();
    wgf_draw_rectangle(0, 28, 64, 4, WGF_COLOR_YELLOW); /* under the layer, where the layer doesn't cover it */
    wgf_layer3d_draw(layer);
    wgf_draw_rectangle(0, 0, 2, 2, WGF_COLOR_WHITE); /* after it, over it */
    wgf_gfx_priv_end_frame();
}

static wgf_texture_t mask; /* a tint mask, created on the first frame, drawn from the next */
static int frames;

static void on_frame(void *user)
{
    (void)user;
    if (++frames == 1) {
        mask = wgf_texture_create_from_image(wgf_image_create_color(2, 2, wgf_color_make(255, 0, 128, 255)));
    }
    if (frames != 2) return;
    draw_frame();
    expect_pixel(24, 16, WGF_COLOR_RED, 0, "the unlit cube: its color as it is");
    expect_pixel(40, 16, WGF_COLOR_BLACK, 0, "the lit cube, with no light: black");
    expect_pixel(1, 30, WGF_COLOR_YELLOW, 0, "2D drawn before the layer, where it doesn't draw anything");
    expect_pixel(1, 1, WGF_COLOR_WHITE, 0, "2D drawn after it, over it");
    expect_pixel(60, 4, WGF_COLOR_DARKGRAY, 0, "the clear color past the models");
    expect_pixel(32, 4, WGF_COLOR_GREEN, 0, "a 3D shape on the layer");

    /* one model's instance value: the built-in shading flashes it toward white, it alone */
    expect(wgf_model_set_instance_value(unlit, 1.0f) && wgf_model_get_instance_value(unlit) == 1.0f &&
               !wgf_model_set_instance_value(layer, 1.0f) && !wgf_model_set_instance_value(unlit, 1.0f / 0.0f * 0.0f),
           "an instance value set; not a model, or not finite, refused");
    draw_frame();
    expect_pixel(24, 16, WGF_COLOR_WHITE, 0, "an instance value of 1: the cube white");
    expect_pixel(40, 16, WGF_COLOR_BLACK, 0, "the cube beside it as it was");
    wgf_model_set_instance_value(unlit, 0.5f);
    draw_frame();
    expect_pixel(24, 16,
                 wgf_color_make((wgf_color_get_red(WGF_COLOR_RED) + 255) / 2,
                                (wgf_color_get_green(WGF_COLOR_RED) + 255) / 2,
                                (wgf_color_get_blue(WGF_COLOR_RED) + 255) / 2, 255),
                 2, "of a half: halfway from its red to white");
    wgf_model_set_instance_value(unlit, 0.0f);

    wgf_actor_set_parent(sun, layer); /* the sun, from behind the camera */
    draw_frame();
    {
        unsigned char rgba[4];
        glReadPixels(40, 15, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        expect(rgba[0] > 150 && rgba[0] == rgba[1] && rgba[1] == rgba[2], "lit by the sun: bright, and white");
    }

    { /* a mask tint: the model's, by a channel of its material's mask (red 255, green 0, blue 128) */
        const wgf_material_t red = wgf_model_get_material(unlit, 0);
        const wgf_material_t white = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
        const float full = powf(((float)wgf_color_get_red(WGF_COLOR_RED) / 255.0f + 0.055f) / 1.055f, 2.4f);
        const float half = 1.055f * powf(full * 127.0f / 255.0f, 1.0f / 2.4f) - 0.055f; /* of its light */
        unsigned char rgba[4];
        expect(red != 0 && wgf_model_get_mask_tint(unlit) == WGF_COLOR_WHITE &&
                   wgf_model_set_mask_tint(unlit, WGF_COLOR_BLACK) &&
                   wgf_model_get_mask_tint(unlit) == WGF_COLOR_BLACK &&
                   !wgf_model_set_mask_tint(layer, WGF_COLOR_BLACK),
               "a mask tint set, white until then; not a model, refused");
        draw_frame();
        expect_pixel(24, 16, WGF_COLOR_RED, 0, "a mask tint without a mask: the cube as it was");
        expect(wgf_material_set_texture(red, "tint_mask_texture", mask) &&
                   wgf_material_get_int(red, "tint_mask_channel") == 0 &&
                   !wgf_material_set_int(red, "tint_mask_channel", 4) &&
                   !wgf_material_set_int(red, "tint_mask_texture_texcoord", 2),
               "a mask set, by its red until a channel is; one past alpha refused");
        draw_frame();
        expect_pixel(24, 16, WGF_COLOR_BLACK, 0, "all of it where the mask is 1");
        wgf_material_set_int(red, "tint_mask_channel", 1);
        draw_frame();
        expect_pixel(24, 16, WGF_COLOR_RED, 0, "none of it where the mask is 0");
        wgf_material_set_int(red, "tint_mask_channel", 2);
        draw_frame();
        glReadPixels(24, 15, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        expect(abs(rgba[0] - (int)(255.0f * half + 0.5f)) <= 2, "half of it where the mask is a half");
        wgf_material_set_int(red, "tint_mask_channel", 3);
        wgf_model_set_mask_tint(unlit, wgf_color_make(255, 255, 255, 0));
        draw_frame();
        expect_pixel(24, 16, WGF_COLOR_RED, 0, "a white one, by the mask's alpha: as it was, its own alpha unread");
        wgf_model_set_mask_tint(unlit, WGF_COLOR_BLACK);
        wgf_model_set_instance_value(unlit, 1.0f);
        draw_frame();
        expect_pixel(24, 16, WGF_COLOR_WHITE, 0, "flashed white over it, all of it");
        wgf_model_set_instance_value(unlit, 0.0f);
        /* the lit shader's, a color whose three channels differ */
        wgf_material_set_float(white, "metallic", 0.0f);
        wgf_material_set_texture(white, "tint_mask_texture", mask);
        wgf_model_set_material(lit, 0, white);
        wgf_model_set_mask_tint(lit, wgf_color_make(0, 120, 255, 255));
        draw_frame();
        glReadPixels(40, 15, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        expect(rgba[2] > 150 && rgba[1] > 40 && rgba[1] + 40 < rgba[2] && rgba[0] + 40 < rgba[1],
               "the lit cube in its mask tint's color");
        expect_pixel(24, 16, WGF_COLOR_BLACK, 0, "and the other in its own");
        wgf_model_set_material(lit, 0, 0);
        wgf_resource_release(white);
        wgf_model_set_mask_tint(lit, WGF_COLOR_WHITE);
        wgf_material_set_texture(red, "tint_mask_texture", 0);
        draw_frame();
        expect_pixel(24, 16, WGF_COLOR_RED, 0, "the mask taken away: as it was");
        wgf_model_set_mask_tint(unlit, WGF_COLOR_WHITE);
    }

    wgf_actor_set_visible(glass, true); /* half see-through blue, in front of the red */
    draw_frame();
    expect_pixel(24, 15,
                 wgf_color_make((wgf_color_get_red(WGF_COLOR_RED) + wgf_color_get_red(WGF_COLOR_BLUE)) / 2,
                                (wgf_color_get_green(WGF_COLOR_RED) + wgf_color_get_green(WGF_COLOR_BLUE)) / 2,
                                (wgf_color_get_blue(WGF_COLOR_RED) + wgf_color_get_blue(WGF_COLOR_BLUE)) / 2, 255),
                 2, "the glass blended over the red, half and half");

    wgf_presentation_set(WGF_PRESENTATION_MODE_FIT, 32, 32);
    wgf_actor_set_visible(glass, false);
    draw_frame();
    expect_pixel(4, 16, WGF_COLOR_BLUE, 0, "fit: the bar, nothing of the layer in it");
    expect_pixel(17, 1, WGF_COLOR_WHITE, 0, "fit: 2D at the design's corner");
    expect_pixel(22, 16, WGF_COLOR_RED, 0, "fit: the unlit cube in the design area");
    exit(failures == 0 ? 0 : 1);
}

int main(void)
{
    wgf_mesh_t cube;
    wgf_material_t red, blue;
    wgf_actor_t model;

    wgf_window_set_size(64, 32);
    wgf_render_set_clear_color(WGF_COLOR_DARKGRAY);
    wgf_presentation_set_bar_color(WGF_COLOR_BLUE);
    layer = wgf_layer3d_create();
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 0.0f);
    camera = wgf_camera3d_create();
    wgf_camera3d_set_fov(camera, 0.9f);
    wgf_actor_set_position(camera, 0.0f, 0.0f, 5.0f);
    wgf_layer3d_set_camera(layer, camera);
    cube = wgf_mesh_create_cube(1.5f, 1.5f, 1.5f);

    red = wgf_material_create(WGF_MATERIAL_SHADING_UNLIT);
    wgf_material_set_color(red, "base_color", WGF_COLOR_RED);
    model = wgf_model_create(cube);
    unlit = model;
    wgf_model_set_material(model, 0, red);
    wgf_actor_set_position(model, -1.5f, 0.0f, 0.0f);
    wgf_actor_set_parent(model, layer);

    lit = wgf_model_create(cube); /* the mesh's own material: white, lit */
    wgf_actor_set_position(lit, 1.5f, 0.0f, 0.0f);
    wgf_actor_set_parent(lit, layer);

    blue = wgf_material_create(WGF_MATERIAL_SHADING_UNLIT);
    wgf_material_set_color(blue, "base_color", WGF_COLOR_BLUE);
    glass = wgf_model_create(wgf_mesh_create_plane(2.0f, 2.0f, 0));
    wgf_model_set_material(glass, 0, blue);
    wgf_model_set_tint(glass, wgf_color_make(255, 255, 255, 128));
    wgf_actor_set_rotation(glass, 1.5707963f, 0.0f, 0.0f); /* facing the camera */
    wgf_actor_set_position(glass, -1.5f, 0.0f, 1.5f);
    wgf_actor_set_visible(glass, false);
    wgf_actor_set_parent(glass, layer);

    {
        const wgf_actor_t marker = wgf_shape3d_create();
        wgf_shape3d_set_cube(marker, 0.8f, 0.6f, 0.8f);
        wgf_shape3d_set_color(marker, WGF_COLOR_GREEN);
        wgf_actor_set_position(marker, 0.0f, 1.6f, 0.0f);
        wgf_actor_set_parent(marker, layer);
    }

    sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    wgf_light_set_intensity(sun, 3.14159265f);
    wgf_actor_set_position(sun, 0.0f, 0.0f, 10.0f);
    wgf_actor_look_at(sun, 0, 0, 0, 0, 1, 0);

    wgf_app_run(NULL, NULL, on_frame, NULL, NULL);
    return 0;
}
