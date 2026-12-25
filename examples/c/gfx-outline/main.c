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
#include "wgf_keyboard.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_loop.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_mouse.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_window.h"

/* Outlines (wgf_model_set_outline). Two Adventurers run a loop around two walls; what a wall hides of one
 * shows as a line over it, and one line goes around both where they overlap. The crate under the pointer has
 * an outline in plain view.
 *
 *   1, 2, 3, 4   the runners' outline: none, where hidden, in plain view, both
 *   F            filled too, or a line alone
 *   UP, DOWN     the line's width
 *   ESC          quit, where quitting means anything */

#define CLIPS_PATH "models/characters/Animations.glb"
#define PARTS 4
static const char *const part_paths[PARTS] = {"models/characters/Adventurer_Body.glb",
                                              "models/characters/Adventurer_Legs.glb",
                                              "models/characters/Adventurer_Head.glb",
                                              "models/characters/Adventurer_Feet.glb"};
#define RUNNERS 2
#define CRATES 3

static struct {
    wgf_actor_t layer, runners[RUNNERS], crates[CRATES];
    wgf_outline_t when;
    float width, angle;
    bool filled, running;
} g = {.when = WGF_OUTLINE_HIDDEN, .width = 3.0f, .angle = 4.4f};

static wgf_actor_t box(float w, float h, float d, wgf_color_t color, float x, float z)
{
    const wgf_mesh_t mesh = wgf_mesh_create_cube(w, h, d);
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_resource_release(mesh);
    wgf_model_set_tint(model, color);
    wgf_actor_set_position(model, x, h * 0.5f, z);
    wgf_actor_set_parent(model, g.layer);
    return model;
}

static void init(void *user)
{
    wgf_mesh_t pieces[PARTS], merged, clips;
    wgf_actor_t camera, sun;
    int i;
    (void)user;
    wgf_asset_set_host("../assets");
    wgf_render_set_clear_color(wgf_color_make(18, 20, 28, 255));
    g.layer = wgf_layer3d_create();
    camera = wgf_camera3d_create();
    wgf_actor_set_position(camera, 0, 4.2f, 8.5f);
    wgf_actor_look_at(camera, 0, 0.7f, 0, 0, 1, 0);
    wgf_layer3d_set_camera(g.layer, camera);
    wgf_layer3d_set_ambient(g.layer, WGF_COLOR_WHITE, 0.35f);
    sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    wgf_actor_look_at(sun, -0.4f, -1.0f, -0.6f, 0, 1, 0);
    wgf_light_set_intensity(sun, 2.2f);
    wgf_light_set_shadow_casting(sun, true);
    wgf_light_set_shadow_distance(sun, 25.0f);
    wgf_actor_set_parent(sun, g.layer);
    (void)box(16, 0.02f, 12, wgf_color_make(90, 96, 110, 255), 0, 0);
    (void)box(2.6f, 1.8f, 0.3f, wgf_color_make(150, 120, 96, 255), -1.9f, 0);
    (void)box(2.6f, 1.1f, 0.3f, wgf_color_make(150, 120, 96, 255), 1.9f, 0);
    for (i = 0; i < CRATES; i++) {
        g.crates[i] = box(0.7f, 0.7f, 0.7f, wgf_color_make(170, 130, 70, 255), 2.2f * (float)(i - 1), 3.4f);
        wgf_actor_set_rotation(g.crates[i], 0, 0.4f * (float)i, 0);
        wgf_model_set_outline_color(g.crates[i], wgf_color_make(255, 220, 90, 255));
        wgf_model_set_outline_width(g.crates[i], 4);
    }

    for (i = 0; i < PARTS; i++) pieces[i] = wgf_mesh_create(part_paths[i]);
    merged = wgf_mesh_create_merged(pieces, PARTS, pieces[0]);
    clips = wgf_mesh_create(CLIPS_PATH);
    for (i = 0; i < RUNNERS; i++) {
        g.runners[i] = wgf_model_create(merged);
        wgf_model_set_animations(g.runners[i], clips);
        wgf_model_set_outline_color(g.runners[i], wgf_color_make(120, 220, 255, 255));
        wgf_actor_set_parent(g.runners[i], g.layer);
    }
    for (i = 0; i < PARTS; i++) wgf_resource_release(pieces[i]);
    wgf_resource_release(merged);
    wgf_resource_release(clips);
}

/* Once the clips are there. */
static void run(void)
{
    const int clip = wgf_model_find_animation(g.runners[0], "CharacterArmature|Run");
    int i;
    if (clip < 0) return;
    for (i = 0; i < RUNNERS; i++) {
        wgf_model_play_animation(g.runners[i], clip, 0);
        wgf_model_set_animation_loop(g.runners[i], true);
    }
    g.running = true;
}

static void frame(void *user)
{
    static const char *const names[] = {"none", "where hidden", "in plain view", "both"};
    const wgf_vec2_t mouse = wgf_mouse_get_position();
    const wgf_actor_t under = wgf_layer3d_pick(g.layer, mouse.x, mouse.y, NULL, 0);
    char text[128];
    int i;
    (void)user;
    if (wgf_keyboard_is_pressed(WGF_KEY_ESCAPE) && wgf_app_can_quit()) wgf_app_quit();
    if (wgf_keyboard_is_pressed(WGF_KEY_1)) g.when = WGF_OUTLINE_NONE;
    if (wgf_keyboard_is_pressed(WGF_KEY_2)) g.when = WGF_OUTLINE_HIDDEN;
    if (wgf_keyboard_is_pressed(WGF_KEY_3)) g.when = WGF_OUTLINE_VISIBLE;
    if (wgf_keyboard_is_pressed(WGF_KEY_4)) g.when = WGF_OUTLINE_BOTH;
    if (wgf_keyboard_is_pressed(WGF_KEY_F)) g.filled = !g.filled;
    if (wgf_keyboard_is_pressed(WGF_KEY_UP)) g.width = fminf(g.width + 1.0f, 12.0f);
    if (wgf_keyboard_is_pressed(WGF_KEY_DOWN)) g.width = fmaxf(g.width - 1.0f, 0.0f);
    if (!g.running) run();
    g.angle += 0.9f * wgf_loop_get_frame_delta_time();
    for (i = 0; i < RUNNERS; i++) {
        const float at = g.angle - 0.22f * (float)i, x = 3.6f * cosf(at), z = 1.7f * sinf(at);
        wgf_actor_set_position(g.runners[i], x, 0.02f, z);
        wgf_actor_set_rotation(g.runners[i], 0, atan2f(-3.6f * sinf(at), 1.7f * cosf(at)), 0);
        wgf_model_set_outline(g.runners[i], g.when);
        wgf_model_set_outline_width(g.runners[i], g.width);
        wgf_model_set_outline_fill_color(g.runners[i], wgf_color_make(60, 140, 200, g.filled ? 110 : 0));
    }
    for (i = 0; i < CRATES; i++) {
        wgf_model_set_outline(g.crates[i], g.crates[i] == under ? WGF_OUTLINE_VISIBLE : WGF_OUTLINE_NONE);
    }
    wgf_layer3d_draw(g.layer);
    snprintf(text, sizeof(text), "1 2 3 4: %s   F: %s   UP, DOWN: %d pixels", names[g.when],
             g.filled ? "filled" : "a line alone", (int)g.width);
    wgf_draw_text(0, "libwgf outlines: what a wall hides, and what the pointer is on", 14, 40, 20, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0, text, 14, 70, 14, WGF_COLOR_LIGHTGRAY);
}

int main(void)
{
    wgf_window_set_size(1280, 720);
    wgf_window_set_title("libwgf: outlines");
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_debug_set_fps_visible(true);
    wgf_app_enable_gltf();
    wgf_app_enable_shadows();
    wgf_app_run(init, NULL, frame, NULL, NULL);
}
