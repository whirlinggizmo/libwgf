#include <math.h>
#include <stdbool.h>
#include <stdio.h>

#include "wgf_actor.h"
#include "wgf_app.h"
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
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_window.h"

/* A 3D layer's bloom and grading (wgf_layer3d_set_bloom and the calls after it). Pillars stand in the dark
 * between lamps, each an emissive ball brighter than white, and a fire's sparks: what is brighter than white
 * glows, and the text, which is 2D, doesn't.
 *
 *   B            bloom, or none
 *   UP, DOWN     how strong
 *   LEFT, RIGHT  how far it spreads
 *   1, 2, 3, 4   the grading: none, night, old film, vivid
 *   ESC          quit, where quitting means anything */

#define LAMPS 5
#define PILLARS 7

static const struct {
    const char *name;
    float contrast, saturation;
    wgf_color_t filter;
} looks[] = {{"none", 1.0f, 1.0f, 0xFFFFFFFFu},
             {"night", 1.1f, 0.6f, 0x9FB8FFFFu},
             {"old film", 1.25f, 0.0f, 0xFFF0D8FFu},
             {"vivid", 1.1f, 1.6f, 0xFFFFFFFFu}};

static struct {
    wgf_actor_t layer, lamps[LAMPS];
    bool blooming;
    float strength, radius, time;
    int look;
} g = {.blooming = true, .strength = 0.6f, .radius = 0.6f};

static wgf_actor_t place(wgf_mesh_t mesh, wgf_material_t material, float x, float y, float z)
{
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_model_set_material(model, 0, material);
    wgf_actor_set_position(model, x, y, z);
    wgf_actor_set_parent(model, g.layer);
    return model;
}

static void init(void *user)
{
    static const wgf_color_t colors[LAMPS] = {0xFF9040FFu, 0x40A0FFFFu, 0xFF4060FFu, 0x60FF90FFu, 0xC070FFFFu};
    /* the same, as light: an emissive color past 1 is brighter than white, so it glows */
    static const float glow[LAMPS][3] = {
        {1.0f, 0.28f, 0.05f}, {0.05f, 0.35f, 1.0f}, {1.0f, 0.05f, 0.12f}, {0.12f, 1.0f, 0.28f}, {0.53f, 0.16f, 1.0f}};
    const wgf_mesh_t ball = wgf_mesh_create_sphere(0.18f, 16, 24), pillar = wgf_mesh_create_cube(0.5f, 2.6f, 0.5f);
    const wgf_mesh_t ground = wgf_mesh_create_plane(30, 30, 0);
    const wgf_material_t stone = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_actor_t camera, sparks;
    int i;
    (void)user;
    wgf_render_set_clear_color(wgf_color_make(4, 5, 9, 255));
    g.layer = wgf_layer3d_create();
    camera = wgf_camera3d_create();
    wgf_actor_set_position(camera, 0, 2.6f, 7.5f);
    wgf_actor_look_at(camera, 0, 1.0f, 0, 0, 1, 0);
    wgf_layer3d_set_camera(g.layer, camera);
    wgf_layer3d_set_ambient(g.layer, wgf_color_make(120, 140, 200, 255), 0.05f);
    wgf_material_set_color(stone, "base_color", wgf_color_make(150, 145, 140, 255));
    wgf_material_set_float(stone, "roughness", 0.55f);
    wgf_material_set_float(stone, "metallic", 0.0f);
    place(ground, stone, 0, 0, 0);
    for (i = 0; i < PILLARS; i++) place(pillar, stone, 1.8f * (float)(i - PILLARS / 2), 1.3f, -1.6f);
    for (i = 0; i < LAMPS; i++) {
        const wgf_material_t glass = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
        const wgf_actor_t light = wgf_light_create(WGF_LIGHT_TYPE_POINT);
        wgf_material_set_color(glass, "base_color", WGF_COLOR_BLACK);
        wgf_material_set_vec3(glass, "emissive", 8.0f * glow[i][0], 8.0f * glow[i][1], 8.0f * glow[i][2]);
        g.lamps[i] = place(ball, glass, 0, 0, 0);
        wgf_resource_release(glass);
        wgf_light_set_color(light, colors[i]);
        wgf_light_set_intensity(light, 9.0f);
        wgf_light_set_range(light, 6.0f);
        wgf_actor_set_parent(light, g.lamps[i]);
    }
    sparks = wgf_emitter3d_create();
    wgf_emitter3d_set_rate(sparks, 90);
    wgf_emitter3d_set_life(sparks, 0.5f, 1.2f);
    wgf_emitter3d_set_velocity(sparks, 0, 1.6f, 0, 0.35f, 0.5f);
    wgf_emitter3d_set_size(sparks, 0.14f, 0.02f, 0.4f);
    wgf_emitter3d_set_color(sparks, wgf_color_make(255, 150, 50, 255), wgf_color_make(200, 40, 0, 0));
    wgf_actor_set_position(sparks, 0, 0.1f, 1.4f);
    wgf_actor_set_parent(sparks, g.layer);
    wgf_resource_release(stone);
    wgf_resource_release(ball);
    wgf_resource_release(pillar);
    wgf_resource_release(ground);
}

static void frame(void *user)
{
    const float dt = wgf_loop_get_frame_delta_time();
    char text[128];
    int i;
    (void)user;
    if (wgf_keyboard_is_pressed(WGF_KEY_ESCAPE) && wgf_app_can_quit()) wgf_app_quit();
    if (wgf_keyboard_is_pressed(WGF_KEY_B)) g.blooming = !g.blooming;
    if (wgf_keyboard_is_down(WGF_KEY_UP)) g.strength = fminf(g.strength + dt, 3.0f);
    if (wgf_keyboard_is_down(WGF_KEY_DOWN)) g.strength = fmaxf(g.strength - dt, 0.0f);
    if (wgf_keyboard_is_down(WGF_KEY_RIGHT)) g.radius = fminf(g.radius + 0.5f * dt, 1.0f);
    if (wgf_keyboard_is_down(WGF_KEY_LEFT)) g.radius = fmaxf(g.radius - 0.5f * dt, 0.0f);
    if (wgf_keyboard_is_pressed(WGF_KEY_1)) g.look = 0;
    if (wgf_keyboard_is_pressed(WGF_KEY_2)) g.look = 1;
    if (wgf_keyboard_is_pressed(WGF_KEY_3)) g.look = 2;
    if (wgf_keyboard_is_pressed(WGF_KEY_4)) g.look = 3;
    g.time += dt;
    for (i = 0; i < LAMPS; i++) {
        const float at = 0.4f * g.time + 6.2832f * (float)i / (float)LAMPS;
        wgf_actor_set_position(g.lamps[i], 4.2f * cosf(at), 1.1f + 0.4f * sinf(2.0f * at), 2.4f * sinf(at) - 0.6f);
    }
    wgf_layer3d_set_bloom(g.layer, g.blooming ? g.strength : 0.0f);
    wgf_layer3d_set_bloom_radius(g.layer, g.radius);
    wgf_layer3d_set_contrast(g.layer, looks[g.look].contrast);
    wgf_layer3d_set_saturation(g.layer, looks[g.look].saturation);
    wgf_layer3d_set_color_filter(g.layer, looks[g.look].filter);
    wgf_layer3d_draw(g.layer);
    snprintf(text, sizeof(text), "B: %s   UP, DOWN: strength %.1f   LEFT, RIGHT: radius %.1f   1 2 3 4: grading %s",
             g.blooming ? "bloom" : "no bloom", (double)g.strength, (double)g.radius, looks[g.look].name);
    wgf_draw_text(0, "libwgf bloom: what is brighter than white glows", 14, 40, 20, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0, text, 14, 70, 14, WGF_COLOR_LIGHTGRAY);
}

int main(void)
{
    wgf_window_set_size(1280, 720);
    wgf_window_set_title("libwgf: bloom");
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_debug_set_fps_visible(true);
    wgf_app_enable_emitters();
    wgf_app_run(init, NULL, frame, NULL, NULL);
}
