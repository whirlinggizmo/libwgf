#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include <GL/gl.h>

#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_window.h"

/* A light's highlight in a window (tools/run_in_xvfb.py, OpenGL on a virtual display), its pixels read back
 * (wgf_light_set_specular). A smooth black wall faces the camera, a lamp where the camera sees its
 * reflection: black scatters nothing, so what shows is the highlight alone, all of it, half of it, and none.
 * Then a rough white wall under two lamps, one with a highlight and one without: each lights it, and both
 * together as the two added, so a light without a highlight is still a light, in the loop of its own. */

#define SIZE 64

static int failures, frames;
static wgf_actor_t layer, wall, lamp, other;
static wgf_material_t black, white;

/* The middle pixel's red, linear, 0..1. */
static float middle(void)
{
    unsigned char rgba[4] = {0, 0, 0, 0};
    float c;
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    wgf_gfx_priv_end_frame();
    glReadPixels(SIZE / 2, SIZE / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    c = (float)rgba[0] / 255.0f;
    return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

static void expect(int ok, const char *what, float a, float b, float c)
{
    if (ok) return;
    printf("FAIL: %s: %.4f, %.4f, %.4f\n", what, (double)a, (double)b, (double)c);
    failures++;
}

static void on_frame(void *user)
{
    float all, half, none, first, second, both;
    (void)user;
    if (++frames < 2) return;
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();

    all = middle();
    wgf_light_set_specular(lamp, 0.5f);
    half = middle();
    wgf_light_set_specular(lamp, 0.0f);
    none = middle();
    expect(all > 0.1f && all < 0.95f && fabsf(half - 0.5f * all) < 0.03f * all + 0.004f && none == 0.0f,
           "a highlight whole, at a half, and without", all, half, none);

    wgf_model_set_material(wall, 0, white);
    wgf_light_set_specular(lamp, 1.0f);
    wgf_light_set_intensity(lamp, 2.0f);
    wgf_actor_set_position(lamp, 1.5f, 0, 2); /* off to a side: a rough wall's highlight is faint there */
    first = middle();
    wgf_actor_set_visible(lamp, false);
    wgf_actor_set_visible(other, true);
    second = middle();
    wgf_actor_set_visible(lamp, true);
    both = middle();
    expect(first > 0.05f && second > 0.05f && both < 0.95f && fabsf(both - (first + second)) < 0.02f,
           "one with a highlight, one without, and both, the two added", first, second, both);
    wgf_light_set_specular(lamp, 0.0f); /* both in the second loop */
    expect(fabsf(middle() - (first + second)) < 0.03f, "both without one", middle(), first, second);
    exit(failures == 0 ? 0 : 1);
}

static void on_init(void *user)
{
    const wgf_actor_t camera = wgf_camera3d_create();
    const wgf_mesh_t plane = wgf_mesh_create_plane(8, 8, 0);
    (void)user;
    layer = wgf_layer3d_create();
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 0);
    wgf_layer3d_set_ambient(layer, WGF_COLOR_WHITE, 0);
    wgf_actor_set_position(camera, 0, 0, 4);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    black = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_color(black, "base_color", WGF_COLOR_BLACK);
    wgf_material_set_float(black, "roughness", 0.5f);
    wgf_material_set_float(black, "metallic", 0.0f);
    white = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_float(white, "roughness", 1.0f);
    wgf_material_set_float(white, "metallic", 0.0f);
    wall = wgf_model_create(plane);
    wgf_resource_release(plane);
    wgf_actor_set_rotation(wall, 1.5707963f, 0, 0); /* its top toward the camera */
    wgf_model_set_material(wall, 0, black);
    wgf_actor_set_parent(wall, layer);
    lamp = wgf_light_create(WGF_LIGHT_TYPE_POINT);
    wgf_light_set_intensity(lamp, 40.0f);
    wgf_actor_set_position(lamp, 0, 0, 4); /* at the camera: its reflection in the wall's middle */
    wgf_actor_set_parent(lamp, layer);
    other = wgf_light_create(WGF_LIGHT_TYPE_POINT);
    wgf_light_set_intensity(other, 2.0f);
    wgf_light_set_specular(other, 0.0f);
    wgf_actor_set_position(other, -1.5f, 0, 2);
    wgf_actor_set_visible(other, false);
    wgf_actor_set_parent(other, layer);
}

int main(void)
{
    wgf_window_set_size(SIZE, SIZE);
    wgf_render_set_clear_color(WGF_COLOR_BLACK);
    wgf_app_run(on_init, NULL, on_frame, NULL, NULL);
    return 0;
}
