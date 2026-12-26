#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <GL/gl.h>

#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_emitter3d.h"
#include "wgf_gfx_enable_priv.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_material.h"
#include "wgf_render.h"
#include "wgf_window.h"

/* Lit particles in a window (tools/run_in_xvfb.py, OpenGL on a virtual display): a gray particle on each side of
 * the middle, before a camera looking along -z. Unlit they are their own color; lit, dark in the dark, and by the
 * ambient light, a lamp in front of or behind them, one of two lamps each, a spot, and a sun; never brighter than
 * their color; half lit, between the two; and by the lights of their layers alone. */

#define SIZE 256
#define GRAY 200

static int failures, frames;
static wgf_actor_t layer, dust, red, green, spot, sun;
static unsigned char pixels[SIZE * SIZE * 4];

static void draw(void)
{
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    wgf_gfx_priv_end_frame();
    glReadPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

/* The middle of the particle on the left (0) or the right (1). */
static const unsigned char *side(int right)
{
    return &pixels[(SIZE / 2 * SIZE + (right ? SIZE * 3 / 4 : SIZE / 4)) * 4];
}

static bool about(const unsigned char *p, int r, int g, int b)
{
    return abs(p[0] - r) <= 2 && abs(p[1] - g) <= 2 && abs(p[2] - b) <= 2;
}

static void expect(bool ok, const char *what)
{
    if (ok) return;
    printf("FAIL: %s: left %d %d %d, right %d %d %d\n", what, side(0)[0], side(0)[1], side(0)[2], side(1)[0],
           side(1)[1], side(1)[2]);
    failures++;
}

static void show(wgf_actor_t light, float x, float y, float z, float intensity)
{
    wgf_actor_set_visible(light, intensity > 0.0f);
    wgf_actor_set_position(light, x, y, z);
    wgf_light_set_intensity(light, intensity);
}

static void on_frame(void *user)
{
    unsigned char front[3];
    (void)user;
    if (++frames < 2) return;
    wgf_emitter3d_burst_at(dust, 1, -1, 0, 0);
    wgf_emitter3d_burst_at(dust, 1, 1, 0, 0);
    show(red, -1, 0, 1.5f, 6);
    draw();
    expect(about(side(0), GRAY, GRAY, GRAY) && about(side(1), GRAY, GRAY, GRAY), "unlit, their own color");
    wgf_emitter3d_set_lit(dust, 1);
    show(red, 0, 0, 0, 0);
    draw();
    expect(about(side(0), 0, 0, 0) && about(side(1), 0, 0, 0), "lit, dark in the dark");
    wgf_layer3d_set_ambient(layer, WGF_COLOR_WHITE, 0.25f); /* a quarter of 200's light: 106 */
    draw();
    expect(about(side(0), 106, 106, 106) && about(side(1), 106, 106, 106), "the ambient light");
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 1); /* twice it: 146 */
    draw();
    expect(about(side(0), 146, 146, 146), "and the layer's exposure");
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 0);
    wgf_layer3d_set_ambient(layer, WGF_COLOR_WHITE, 0);
    show(red, -1, 0, 1.5f, 6);
    draw();
    expect(side(0)[0] > 60 && side(0)[1] == 0 && side(0)[0] > side(1)[0] + 20, "a red lamp before the left one");
    memcpy(front, side(0), 3);
    show(red, -1, 0, -1.5f, 6);
    draw();
    expect(about(side(0), front[0], front[1], front[2]), "as much from behind it");
    wgf_emitter3d_set_lit(dust, 0.5f);
    draw();
    expect(about(side(0), (GRAY + front[0]) / 2, GRAY / 2, GRAY / 2), "half lit, halfway");
    wgf_emitter3d_set_lit(dust, 1);
    show(red, -1, 0, 0.2f, 500);
    draw();
    expect(about(side(0), GRAY, 0, 0), "never brighter than its own color");
    wgf_light_set_range(red, 1.5f);
    wgf_light_set_range(green, 1.5f);
    show(red, -1, 0, 1, 6);
    show(green, 1, 0, 1, 6);
    draw();
    expect(side(0)[0] > 60 && side(0)[1] == 0 && side(1)[1] > 60 && side(1)[0] == 0,
           "one emitter's two, each by the lamp in reach of it");
    wgf_emitter3d_set_light_layer(dust, 2);
    wgf_light_set_light_mask(red, 1);
    draw();
    expect(about(side(0), 0, 0, 0) && side(1)[1] > 60, "not by a lamp that leaves their light layer out");
    wgf_emitter3d_set_light_layer(dust, 1);
    show(red, 0, 0, 0, 0);
    show(green, 0, 0, 0, 0);
    show(spot, 1, 0, 3, 60);
    draw();
    expect(about(side(0), 0, 0, 0) && side(1)[2] > 60 && side(1)[0] == 0, "a spot, in its cone alone");
    show(spot, 0, 0, 0, 0);
    show(sun, 0, 0, 0, 1.570796f); /* 1 / (2 pi) of it: a quarter, as the ambient light */
    draw();
    expect(about(side(0), 106, 106, 0) && about(side(1), 106, 106, 0), "a sun");
    exit(failures == 0 ? 0 : 1);
}

static wgf_actor_t add_light(wgf_light_type_t type, wgf_color_t color)
{
    const wgf_actor_t light = wgf_light_create(type);
    wgf_light_set_color(light, color);
    wgf_actor_set_parent(light, layer);
    wgf_actor_set_visible(light, false);
    return light;
}

static void on_init(void *user)
{
    wgf_actor_t camera;
    (void)user;
    layer = wgf_layer3d_create();
    wgf_layer3d_set_ambient(layer, WGF_COLOR_WHITE, 0);
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 0);
    camera = wgf_camera3d_create();
    wgf_camera3d_set_orthographic(camera, true);
    wgf_camera3d_set_ortho_height(camera, 4);
    wgf_actor_set_position(camera, 0, 0, 5);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    dust = wgf_emitter3d_create();
    wgf_emitter3d_set_alpha_mode(dust, WGF_ALPHA_MODE_BLEND, 0.5f);
    wgf_emitter3d_set_color(dust, wgf_color_make(GRAY, GRAY, GRAY, 255), wgf_color_make(GRAY, GRAY, GRAY, 255));
    wgf_emitter3d_set_life(dust, 1000, 1000);
    wgf_emitter3d_set_size(dust, 1, 1, 0);
    wgf_actor_set_parent(dust, layer);
    red = add_light(WGF_LIGHT_TYPE_POINT, wgf_color_make(255, 0, 0, 255));
    green = add_light(WGF_LIGHT_TYPE_POINT, wgf_color_make(0, 255, 0, 255));
    spot = add_light(WGF_LIGHT_TYPE_SPOT, wgf_color_make(0, 0, 255, 255));
    wgf_light_set_spot_cone(spot, 0.1f, 0.2f);
    sun = add_light(WGF_LIGHT_TYPE_DIRECTIONAL, wgf_color_make(255, 255, 0, 255));
}

int main(void)
{
    wgf_window_set_size(SIZE, SIZE);
    wgf_render_set_clear_color(WGF_COLOR_BLACK);
    wgf_gfx_priv_enable_emitters();
    wgf_app_run(on_init, NULL, on_frame, NULL, NULL);
    return 0;
}
