#include <math.h>
#include <stdbool.h>
#include <stdio.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_debug.h"
#include "wgf_draw.h"
#include "wgf_emitter3d.h"
#include "wgf_keyboard.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_loop.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_mouse.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_texture.h"
#include "wgf_window.h"

/* Lit particles (wgf_emitter3d_set_lit): gray smoke that has the color of the lamp beside it, in a dark room.
 * Three columns rise from the floor, an emitter each. Two lamps, one warm and one blue, circle through them, and
 * each puff is lit by what is near it, from every side.
 *
 *   CLICK   a puff of dust in the middle, lit as the smoke
 *   L       how much of the light the smoke has: all of it, half, or none
 *   ESC     quit, where quitting means anything */

#define COLUMNS 3

static struct {
    wgf_actor_t layer, camera, columns[COLUMNS], dust, lamps[2], bulbs[2];
    float lit, time;
} g = {.lit = 1.0f};

static wgf_actor_t add_smoke(wgf_texture_t texture, float x, float z)
{
    const wgf_actor_t smoke = wgf_emitter3d_create();
    wgf_emitter3d_set_texture(smoke, texture);
    wgf_emitter3d_set_alpha_mode(smoke, WGF_ALPHA_MODE_BLEND, 0.5f);
    wgf_emitter3d_set_lit(smoke, g.lit);
    wgf_emitter3d_set_max(smoke, 128);
    wgf_emitter3d_set_rate(smoke, 14);
    wgf_emitter3d_set_life(smoke, 4, 5);
    wgf_emitter3d_set_spawn_ellipsoid(smoke, 0.15f, 0.15f, 0.15f);
    wgf_emitter3d_set_velocity(smoke, 0, 0.8f, 0, 0.2f, 0.2f);
    wgf_emitter3d_set_spin(smoke, -0.5f, 0.5f);
    wgf_emitter3d_set_size(smoke, 0.6f, 2.2f, 0.3f);
    wgf_emitter3d_clear_color_keys(smoke);
    wgf_emitter3d_add_color_key(smoke, 0, 0xB0B0B000u);
    wgf_emitter3d_add_color_key(smoke, 0.15f, 0xB0B0B070u);
    wgf_emitter3d_add_color_key(smoke, 1, 0xD0D0D000u);
    wgf_actor_set_position(smoke, x, 0.1f, z);
    wgf_actor_set_parent(smoke, g.layer);
    wgf_emitter3d_prewarm(smoke, 5);
    return smoke;
}

static void add_lamp(int i, wgf_color_t color, wgf_mesh_t bulb)
{
    const wgf_material_t glow = wgf_material_create(WGF_MATERIAL_SHADING_UNLIT);
    g.lamps[i] = wgf_light_create(WGF_LIGHT_TYPE_POINT);
    wgf_light_set_color(g.lamps[i], color);
    wgf_light_set_intensity(g.lamps[i], 14);
    wgf_light_set_range(g.lamps[i], 6);
    wgf_actor_set_parent(g.lamps[i], g.layer);
    g.bulbs[i] = wgf_model_create(bulb);
    wgf_model_set_material(g.bulbs[i], 0, glow);
    wgf_model_set_tint(g.bulbs[i], color);
    wgf_resource_release(glow);
    wgf_actor_set_parent(g.bulbs[i], g.lamps[i]); /* it goes where the lamp goes */
}

static void init(void *user)
{
    wgf_texture_t puff;
    wgf_mesh_t mesh;
    wgf_actor_t floor;
    int i;
    (void)user;
    wgf_asset_set_host("../assets"); /* the examples' files: one level above every application */
    wgf_render_set_clear_color(wgf_color_make(4, 5, 8, 255));
    g.layer = wgf_layer3d_create();
    wgf_layer3d_set_ambient(g.layer, WGF_COLOR_WHITE, 0.01f);
    g.camera = wgf_camera3d_create();
    wgf_actor_set_position(g.camera, 0, 3.2f, 8.5f);
    wgf_actor_look_at(g.camera, 0, 1.5f, 0, 0, 1, 0);
    wgf_actor_set_parent(g.camera, g.layer);
    wgf_layer3d_set_camera(g.layer, g.camera);
    mesh = wgf_mesh_create_plane(24, 24, 0);
    floor = wgf_model_create(mesh);
    wgf_actor_set_parent(floor, g.layer);
    wgf_resource_release(mesh);
    mesh = wgf_mesh_create_sphere(0.07f, 12, 16);
    add_lamp(0, wgf_color_make(255, 150, 60, 255), mesh);
    add_lamp(1, wgf_color_make(70, 120, 255, 255), mesh);
    wgf_resource_release(mesh);
    puff = wgf_texture_create("textures/particle.png");
    for (i = 0; i < COLUMNS; i++) g.columns[i] = add_smoke(puff, (float)(i - 1) * 2.6f, 0);
    g.dust = add_smoke(puff, 0, 1.5f); /* the same, thrown out low and at once */
    wgf_emitter3d_clear(g.dust);
    wgf_emitter3d_set_rate(g.dust, 0);
    wgf_emitter3d_set_life(g.dust, 0.8f, 1.6f);
    wgf_emitter3d_set_velocity(g.dust, 0, 1.2f, 0, 1.5f, 0.6f);
    wgf_emitter3d_set_drag(g.dust, 2);
    wgf_emitter3d_set_size(g.dust, 0.3f, 1.2f, 0.4f);
    wgf_resource_release(puff);
}

static void frame(void *user)
{
    char line[96];
    int i;
    (void)user;
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
    if (wgf_mouse_is_pressed(WGF_MOUSE_BUTTON_LEFT)) wgf_emitter3d_burst(g.dust, 40);
    if (wgf_keyboard_is_pressed(WGF_KEY_L)) {
        g.lit = g.lit == 1.0f ? 0.5f : g.lit == 0.5f ? 0.0f : 1.0f;
        for (i = 0; i < COLUMNS; i++) wgf_emitter3d_set_lit(g.columns[i], g.lit);
        wgf_emitter3d_set_lit(g.dust, g.lit);
    }
    g.time += wgf_loop_get_frame_delta_time();
    for (i = 0; i < 2; i++) {
        const float turn = g.time * 0.5f + 3.14159265f * (float)i;
        wgf_actor_set_position(g.lamps[i], 3.4f * cosf(turn), 1.3f + 0.5f * sinf(g.time * 0.8f + (float)i),
                               1.6f * sinf(turn));
    }
    wgf_layer3d_draw(g.layer);
    wgf_draw_text(0, "libwgf lit particles", 12, 36, 24, WGF_COLOR_RAYWHITE);
    snprintf(line, sizeof(line), "L: lit %d%%   click / tap: dust", (int)(g.lit * 100.0f));
    wgf_draw_text(0, line, 12, 70, 16, WGF_COLOR_LIGHTGRAY);
}

int main(void)
{
    wgf_window_set_title("libwgf lit particles");
    wgf_window_set_size(1000, 640);
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_debug_set_fps_visible(true);
    wgf_app_enable_emitters();
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
