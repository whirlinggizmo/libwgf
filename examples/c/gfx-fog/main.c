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
#include "wgf_text.h"
#include "wgf_window.h"

/* A 3D layer's fog (wgf_layer3d_set_linear_fog and the calls after it). A colonnade runs away from the camera over a
 * floor with a pit in it; fires burn along it, whose light fades with the rest. The clear color is the distance's
 * fog's, so the far end is lost in it.
 *
 *   1          linear fog, or none: clear up to 12 units, whole from 60 on
 *   2          exponential fog, or none: a haze
 *   3          floor fog, or none: a mist in the pit and over the floor
 *   UP, DOWN   how thick the floor's and the exponential are
 *   SPACE      the camera above, looking down, or on the floor
 *   ESC        quit, where quitting means anything */

#define PAIRS 14
#define FIRES 5

static const wgf_color_t far_color = 0x8E9BB0FFu, mist_color = 0x6F9C86FFu;

static struct {
    wgf_actor_t layer, camera, fires[FIRES];
    bool linear, exponential, floor, above;
    float thickness, height, time;
} g = {.linear = true, .floor = true, .thickness = 1.0f, .height = 2.2f};

static wgf_actor_t place(wgf_mesh_t mesh, wgf_material_t material, float x, float y, float z)
{
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_model_set_material(model, 0, material);
    wgf_actor_set_position(model, x, y, z);
    wgf_actor_set_parent(model, g.layer);
    return model;
}

static wgf_material_t stone(int r, int green, int b)
{
    const wgf_material_t material = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_color(material, "base_color", wgf_color_make(r, green, b, 255));
    wgf_material_set_float(material, "roughness", 0.8f);
    wgf_material_set_float(material, "metallic", 0.0f);
    return material;
}

static wgf_actor_t fire(float x, float y, float z)
{
    const wgf_actor_t flame = wgf_emitter3d_create(), light = wgf_light_create(WGF_LIGHT_TYPE_POINT);
    wgf_emitter3d_set_rate(flame, 40);
    wgf_emitter3d_set_life(flame, 0.4f, 0.9f);
    wgf_emitter3d_set_velocity(flame, 0, 1.3f, 0, 0.25f, 0.4f);
    wgf_emitter3d_set_size(flame, 0.45f, 0.05f, 0.3f);
    wgf_emitter3d_set_color(flame, wgf_color_make(255, 140, 50, 255), wgf_color_make(160, 30, 0, 0));
    wgf_actor_set_position(flame, x, y, z);
    wgf_actor_set_parent(flame, g.layer);
    wgf_light_set_color(light, wgf_color_make(255, 150, 70, 255));
    wgf_light_set_intensity(light, 14);
    wgf_light_set_range(light, 9);
    wgf_actor_set_position(light, 0, 0.4f, 0);
    wgf_actor_set_parent(light, flame);
    return flame;
}

static void init(void *user)
{
    const wgf_mesh_t column = wgf_mesh_create_cylinder(0.45f, 4.6f, 24);
    const wgf_mesh_t capital = wgf_mesh_create_cube(1.3f, 0.3f, 1.3f), step = wgf_mesh_create_cube(5.0f, 0.4f, 3.0f);
    const wgf_mesh_t side = wgf_mesh_create_cube(20.0f, 2.2f, 90.0f), bed = wgf_mesh_create_plane(8, 90, 0);
    const wgf_material_t pale = stone(190, 180, 165), dark = stone(110, 104, 98);
    const wgf_actor_t sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL), sign = wgf_text_create(0);
    int i;
    (void)user;
    g.layer = wgf_layer3d_create();
    g.camera = wgf_camera3d_create();
    wgf_layer3d_set_camera(g.layer, g.camera);
    wgf_layer3d_set_ambient(g.layer, wgf_color_make(170, 185, 210, 255), 0.35f);
    wgf_light_set_intensity(sun, 1.2f);
    wgf_actor_look_at(sun, 0.5f, -1.0f, -0.4f, 0, 1, 0);
    wgf_actor_set_parent(sun, g.layer);
    /* a walk on each side, and between them a channel two units deep, crossed by steps */
    place(side, dark, -13, -1.1f, -35);
    place(side, dark, 13, -1.1f, -35);
    place(bed, dark, 0, -2.0f, -35);
    for (i = 0; i < 6; i++) place(step, pale, 0, -0.9f, -4.0f - 11.0f * (float)i);
    for (i = 0; i < PAIRS; i++) {
        const float z = 2.0f - 5.0f * (float)i;
        int k;
        for (k = -1; k <= 1; k += 2) {
            place(column, pale, 4.4f * (float)k, 2.3f, z);
            place(capital, pale, 4.4f * (float)k, 4.7f, z);
        }
    }
    for (i = 0; i < FIRES; i++) {
        g.fires[i] = fire(i % 2 ? 3.2f : -3.2f, 0.2f, -2.0f - 9.0f * (float)i);
    }
    wgf_text_set_string(sign, "the far end");
    wgf_text_set_font_size(sign, 1.1f);
    wgf_text_set_color(sign, WGF_COLOR_WHITE);
    wgf_text_set_align(sign, WGF_TEXT_HALIGN_CENTER, WGF_TEXT_VALIGN_MIDDLE);
    wgf_actor_set_position(sign, 0, 3.2f, -22);
    wgf_actor_set_parent(sign, g.layer);

    wgf_layer3d_set_linear_fog(g.layer, far_color, 12, 60);
    wgf_layer3d_set_linear_fog_enabled(g.layer, g.linear);
    wgf_layer3d_set_floor_fog_enabled(g.layer, g.floor);
    wgf_layer3d_prepare_shaders(g.layer, WGF_LAYER3D_CHANGE_FOG); /* it is turned on and off below */
    wgf_resource_release(column);
    wgf_resource_release(capital);
    wgf_resource_release(step);
    wgf_resource_release(side);
    wgf_resource_release(bed);
    wgf_resource_release(pale);
    wgf_resource_release(dark);
}

static void frame(void *user)
{
    const float dt = wgf_loop_get_frame_delta_time();
    char text[160];
    (void)user;
    if (wgf_keyboard_is_pressed(WGF_KEY_ESCAPE) && wgf_app_can_quit()) wgf_app_quit();
    if (wgf_keyboard_is_pressed(WGF_KEY_1)) g.linear = !g.linear;
    if (wgf_keyboard_is_pressed(WGF_KEY_2)) g.exponential = !g.exponential;
    if (wgf_keyboard_is_pressed(WGF_KEY_3)) g.floor = !g.floor;
    if (wgf_keyboard_is_pressed(WGF_KEY_SPACE)) g.above = !g.above;
    if (wgf_keyboard_is_down(WGF_KEY_UP)) g.thickness = fminf(g.thickness + dt, 4.0f);
    if (wgf_keyboard_is_down(WGF_KEY_DOWN)) g.thickness = fmaxf(g.thickness - dt, 0.0f);
    g.time += dt;
    g.height += ((g.above ? 13.0f : 2.2f) - g.height) * fminf(3.0f * dt, 1.0f);
    wgf_actor_set_position(g.camera, 1.6f * sinf(0.25f * g.time), g.height, 9);
    wgf_actor_look_at(g.camera, 0, g.above ? 0.0f : 1.4f, g.above ? -3.0f : -12.0f, 0, 1, 0);

    wgf_layer3d_set_exponential_fog(g.layer, far_color, 0.03f * g.thickness);
    wgf_layer3d_set_floor_fog(g.layer, mist_color, 0.35f * g.thickness, -1.2f, 0.7f);
    wgf_layer3d_set_linear_fog_enabled(g.layer, g.linear);
    wgf_layer3d_set_exponential_fog_enabled(g.layer, g.exponential);
    wgf_layer3d_set_floor_fog_enabled(g.layer, g.floor);
    wgf_layer3d_draw(g.layer);

    snprintf(text, sizeof(text), "1: linear %s   2: exponential %s   3: floor %s   UP, DOWN: thickness %.1f   "
             "SPACE: %s",
             g.linear ? "on" : "off", g.exponential ? "on" : "off", g.floor ? "on" : "off", (double)g.thickness,
             g.above ? "down to the floor" : "up above");
    wgf_draw_text(0, "libwgf fog: linear, exponential, and on the floor", 14, 40, 20, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0, text, 14, 70, 14, WGF_COLOR_RAYWHITE);
}

int main(void)
{
    wgf_window_set_size(1280, 720);
    wgf_window_set_title("libwgf: fog");
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_render_set_clear_color(far_color);
    wgf_debug_set_fps_visible(true);
    wgf_app_enable_emitters();
    wgf_app_run(init, NULL, frame, NULL, NULL);
}
