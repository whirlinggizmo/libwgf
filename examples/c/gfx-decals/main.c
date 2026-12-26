#include <math.h>
#include <stdbool.h>
#include <stdio.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_debug.h"
#include "wgf_decal3d.h"
#include "wgf_draw.h"
#include "wgf_image.h"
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
#include "wgf_window.h"

/* Decals (wgf_decal3d.h): paint splashed on a floor of tiles and on what stands on it, wet, so that the lamps
 * glint in it; and a marker that circles, giving off a light of its own, laid over whatever it passes. The
 * pictures are made here.
 *
 *   CLICK   a splash where the pointer is, on what is there, out of its surface
 *   M       how they are drawn: FULL, SIMPLE, or not
 *   C       no splashes
 *   ESC     quit, where quitting means anything */

#define TILES 5
#define MOST_SPLASHES 60

static struct {
    wgf_actor_t layer, camera, marker, splashes[MOST_SPLASHES];
    wgf_texture_t splash, rune;
    wgf_decal_mode_t mode;
    int next;
    float time;
} g = {.mode = WGF_DECAL_MODE_FULL};

static const wgf_color_t paints[] = {0xC01028FFu, 0x1060D0FFu, 0xD0A010FFu, 0x208040FFu};

/* A splash: a blot of an uneven edge, and drops around it. */
static wgf_texture_t make_splash(void)
{
    static const float drops[][3] = {{0.8f, 0.25f, 0.05f}, {0.15f, 0.3f, 0.04f}, {0.85f, 0.7f, 0.035f},
                                     {0.3f, 0.88f, 0.05f}, {0.62f, 0.9f, 0.025f}, {0.12f, 0.62f, 0.03f},
                                     {0.55f, 0.08f, 0.04f}};
    const wgf_image_t image = wgf_image_create_color(256, 256, wgf_color_make(255, 255, 255, 0));
    wgf_texture_t texture;
    int x, y, i;
    for (y = 0; y < 256; y++) {
        for (x = 0; x < 256; x++) {
            const float u = (float)x / 255.0f, v = (float)y / 255.0f, dx = u - 0.5f, dy = v - 0.5f;
            const float turn = atan2f(dy, dx);
            const float edge = 0.27f + 0.035f * sinf(3.0f * turn + 1.0f) + 0.03f * sinf(7.0f * turn) +
                               0.02f * sinf(13.0f * turn + 2.0f);
            float in = (edge - sqrtf(dx * dx + dy * dy)) * 60.0f;
            for (i = 0; i < (int)(sizeof(drops) / sizeof(drops[0])); i++) {
                const float ox = u - drops[i][0], oy = v - drops[i][1];
                in = fmaxf(in, (drops[i][2] - sqrtf(ox * ox + oy * oy)) * 90.0f);
            }
            in = in < 0.0f ? 0.0f : (in > 1.0f ? 1.0f : in);
            wgf_image_set_pixel(image, x, y, wgf_color_make(255, 255, 255, (int)(in * 255.0f)));
        }
    }
    texture = wgf_texture_create_from_image(image);
    wgf_resource_release(image);
    return texture;
}

/* A spell's marker: two rings, and rays between them. */
static wgf_texture_t make_rune(void)
{
    const wgf_image_t image = wgf_image_create_color(256, 256, wgf_color_make(255, 255, 255, 0));
    wgf_texture_t texture;
    int x, y;
    for (y = 0; y < 256; y++) {
        for (x = 0; x < 256; x++) {
            const float dx = (float)x / 127.5f - 1.0f, dy = (float)y / 127.5f - 1.0f;
            const float out = sqrtf(dx * dx + dy * dy), turn = atan2f(dy, dx);
            float in = fmaxf(1.0f - fabsf(out - 0.92f) * 30.0f, 1.0f - fabsf(out - 0.6f) * 40.0f);
            if (out > 0.6f && out < 0.92f) in = fmaxf(in, 1.0f - (1.0f - cosf(turn * 9.0f)) * 14.0f);
            if (out < 0.6f) in = fmaxf(in, 1.0f - fabsf(cosf(turn * 1.5f) * out) * 25.0f);
            in = in < 0.0f ? 0.0f : (in > 1.0f ? 1.0f : in);
            wgf_image_set_pixel(image, x, y, wgf_color_make(255, 255, 255, (int)(in * 255.0f)));
        }
    }
    texture = wgf_texture_create_from_image(image);
    wgf_resource_release(image);
    return texture;
}

static wgf_actor_t place(wgf_mesh_t mesh, wgf_color_t color, float x, float y, float z)
{
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_model_set_tint(model, color);
    wgf_actor_set_position(model, x, y, z);
    wgf_actor_set_parent(model, g.layer);
    return model;
}

/* A splash at a point of a surface, out of it: its box's y axis along the normal. */
static void splash(float x, float y, float z, float nx, float ny, float nz)
{
    wgf_actor_t *slot = &g.splashes[g.next % MOST_SPLASHES];
    const float size = 2.1f + 0.6f * sinf(2.4f * (float)g.next);
    const float across = sqrtf(nx * nx + nz * nz);
    if (*slot == 0) {
        *slot = wgf_decal3d_create(g.splash);
        wgf_decal3d_set_roughness(*slot, 0.12f);
        wgf_actor_set_parent(*slot, g.layer);
    }
    wgf_actor_set_visible(*slot, true);
    wgf_decal3d_set_tint(*slot, paints[g.next % 4]);
    wgf_decal3d_set_size(*slot, size, 0.5f, size);
    wgf_actor_set_position(*slot, x, y, z);
    if (across < 0.01f) wgf_actor_set_rotation(*slot, 0, 1.7f * (float)g.next, 0);
    else wgf_actor_set_rotation(*slot, atan2f(across, ny), atan2f(nx, nz), 0);
    g.next++;
}

static void init(void *user)
{
    static const float first[][2] = {{-2.2f, 0.8f},  {0.4f, 1.9f},  {2.6f, 0.2f},
                                      {-0.9f, -1.2f}, {1.6f, -2.0f}, {-3.4f, -2.1f}};
    static const wgf_color_t lamps[] = {0xFFB060FFu, 0x80A0FFFFu, 0xFF7050FFu};
    const wgf_mesh_t tile = wgf_mesh_create_cube(2.96f, 0.2f, 2.96f), crate = wgf_mesh_create_cube(1, 1, 1);
    const wgf_mesh_t ball = wgf_mesh_create_sphere(0.7f, 24, 32);
    int x, z, i;
    (void)user;
    wgf_render_set_clear_color(wgf_color_make(10, 12, 18, 255));
    g.layer = wgf_layer3d_create();
    g.camera = wgf_camera3d_create();
    wgf_actor_set_position(g.camera, 0, 6.5f, 7.5f);
    wgf_actor_look_at(g.camera, 0, 0, 0.3f, 0, 1, 0);
    wgf_layer3d_set_camera(g.layer, g.camera);
    wgf_layer3d_set_ambient(g.layer, wgf_color_make(150, 170, 220, 255), 0.3f);
    wgf_layer3d_set_bloom(g.layer, 0.8f);
    for (z = 0; z < TILES; z++) { /* a floor in pieces: each shows 8 decals of its own */
        for (x = 0; x < TILES; x++) {
            (void)place(tile, (x + z) % 2 == 0 ? wgf_color_make(120, 116, 110, 255) : wgf_color_make(96, 94, 92, 255),
                        3.0f * (float)(x - TILES / 2), -0.1f, 3.0f * (float)(z - TILES / 2));
        }
    }
    wgf_actor_set_rotation(place(crate, wgf_color_make(150, 110, 70, 255), -1.9f, 0.5f, -0.4f), 0, 0.5f, 0);
    wgf_actor_set_rotation(place(crate, wgf_color_make(150, 110, 70, 255), 2.4f, 0.5f, 1.2f), 0, -0.3f, 0);
    (void)place(ball, wgf_color_make(170, 170, 176, 255), 0.6f, 0.7f, -0.8f);
    for (i = 0; i < 3; i++) {
        const wgf_actor_t lamp = wgf_light_create(WGF_LIGHT_TYPE_POINT);
        wgf_light_set_color(lamp, lamps[i]);
        wgf_light_set_intensity(lamp, 45);
        wgf_light_set_range(lamp, 14);
        wgf_actor_set_position(lamp, 4.0f * (float)(i - 1), 2.6f, i == 1 ? -4.0f : 1.0f);
        wgf_light_set_shadow_casting(lamp, true);
        wgf_actor_set_parent(lamp, g.layer);
    }
    wgf_resource_release(tile);
    wgf_resource_release(crate);
    wgf_resource_release(ball);
    g.splash = make_splash();
    g.rune = make_rune();
    for (i = 0; i < (int)(sizeof(first) / sizeof(first[0])); i++) splash(first[i][0], 0, first[i][1], 0, 1, 0);
    g.marker = wgf_decal3d_create(g.rune);
    wgf_decal3d_set_size(g.marker, 2.2f, 3.0f, 2.2f);
    wgf_decal3d_set_tint(g.marker, wgf_color_make(120, 230, 255, 255));
    wgf_decal3d_set_emissive(g.marker, WGF_COLOR_WHITE, 3.0f);
    wgf_actor_set_parent(g.marker, g.layer);
}

static void frame(void *user)
{
    static const char *const names[] = {"none", "simple", "full"};
    char text[96];
    int i;
    (void)user;
    if (wgf_keyboard_is_pressed(WGF_KEY_ESCAPE) && wgf_app_can_quit()) wgf_app_quit();
    if (wgf_keyboard_is_pressed(WGF_KEY_M)) {
        g.mode = g.mode == WGF_DECAL_MODE_FULL     ? WGF_DECAL_MODE_SIMPLE
                 : g.mode == WGF_DECAL_MODE_SIMPLE ? WGF_DECAL_MODE_NONE
                                                   : WGF_DECAL_MODE_FULL;
        wgf_layer3d_set_decal_mode(g.layer, g.mode);
    }
    if (wgf_keyboard_is_pressed(WGF_KEY_C)) {
        for (i = 0; i < MOST_SPLASHES; i++) {
            if (g.splashes[i] != 0) wgf_actor_set_visible(g.splashes[i], false);
        }
    }
    if (wgf_mouse_is_pressed(WGF_MOUSE_BUTTON_LEFT)) {
        const wgf_vec2_t at = wgf_mouse_get_position();
        float hit[8];
        if (wgf_layer3d_pick(g.layer, at.x, at.y, hit, 8) != 0) splash(hit[4], hit[5], hit[6], hit[0], hit[1], hit[2]);
    }
    g.time += wgf_loop_get_frame_delta_time();
    wgf_actor_set_position(g.marker, 2.6f * cosf(0.5f * g.time), 0.4f, 1.6f * sinf(0.5f * g.time) + 0.4f);
    wgf_actor_set_rotation(g.marker, 0, g.time, 0);
    wgf_layer3d_draw(g.layer);
    snprintf(text, sizeof(text), "CLICK: a splash   M: %s   C: clean", names[g.mode]);
    wgf_draw_text(0, "libwgf decals: wet paint, and a marker of light", 14, 40, 20, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0, text, 14, 70, 14, WGF_COLOR_LIGHTGRAY);
}

int main(void)
{
    wgf_window_set_size(1280, 720);
    wgf_window_set_title("libwgf: decals");
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_debug_set_fps_visible(true);
    wgf_app_enable_decals();
    wgf_app_enable_shadows();
    wgf_app_run(init, NULL, frame, NULL, NULL);
}
