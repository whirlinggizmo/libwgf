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
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_trail3d.h"
#include "wgf_window.h"

/* Ribbon trails (wgf_trail3d.h). The Adventurer swings a sword, a box under the joint of the right hand; a
 * trail under the same joint, its edge the blade, emits only while the blade cuts, so the ribbon is the
 * stroke's alone. Around the two of them a comet flies a loop, its trail covering what is behind it (BLEND)
 * where the sword's glows (ADD).
 *
 *   SPACE   pause or resume: the trails hold with what they are on
 *   S       the clip at its speed, or a quarter of it
 *   T       trails the whole clip, or while the blade cuts
 *   ESC     quit, where quitting means anything */

#define CLIPS_PATH "models/characters/Animations.glb"
#define PARTS 4
static const char *const part_paths[PARTS] = {"models/characters/Adventurer_Body.glb",
                                              "models/characters/Adventurer_Legs.glb",
                                              "models/characters/Adventurer_Head.glb",
                                              "models/characters/Adventurer_Feet.glb"};
/* the clip's seconds between which the blade cuts */
#define CUT_FROM 0.25f
#define CUT_TO 0.62f

static struct {
    wgf_actor_t layer, world, hero, sword_trail, comet, comet_trail;
    bool armed, slow, always;
    int clip;
    float angle;
} g;

static wgf_actor_t box(float w, float h, float d, wgf_color_t color, wgf_actor_t parent)
{
    const wgf_mesh_t mesh = wgf_mesh_create_cube(w, h, d);
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_resource_release(mesh);
    wgf_model_set_tint(model, color);
    wgf_actor_set_parent(model, parent);
    return model;
}

static void init(void *user)
{
    wgf_mesh_t pieces[PARTS], merged, clips, mesh;
    wgf_actor_t camera, sun, floor;
    int i;
    (void)user;
    wgf_asset_set_host("../assets");
    wgf_render_set_clear_color(wgf_color_make(18, 20, 28, 255));
    g.layer = wgf_layer3d_create();
    camera = wgf_camera3d_create();
    wgf_actor_set_position(camera, 1.2f, 2.0f, 4.6f);
    wgf_actor_look_at(camera, 0, 1.0f, 0, 0, 1, 0);
    wgf_layer3d_set_camera(g.layer, camera);
    wgf_layer3d_set_ambient(g.layer, WGF_COLOR_WHITE, 0.35f);
    sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    wgf_actor_look_at(sun, -0.4f, -1.0f, -0.6f, 0, 1, 0);
    wgf_light_set_intensity(sun, 2.2f);
    wgf_light_set_shadow_casting(sun, true);
    wgf_light_set_shadow_distance(sun, 15.0f);
    wgf_actor_set_parent(sun, g.layer);
    mesh = wgf_mesh_create_plane(12, 12, 0);
    floor = wgf_model_create(mesh);
    wgf_resource_release(mesh);
    wgf_model_set_tint(floor, wgf_color_make(90, 96, 110, 255));
    wgf_actor_set_parent(floor, g.layer);
    g.world = wgf_actor_create(); /* what SPACE pauses */
    wgf_actor_set_parent(g.world, g.layer);

    for (i = 0; i < PARTS; i++) pieces[i] = wgf_mesh_create(part_paths[i]);
    merged = wgf_mesh_create_merged(pieces, PARTS, pieces[0]);
    clips = wgf_mesh_create(CLIPS_PATH);
    g.hero = wgf_model_create(merged);
    wgf_model_set_animations(g.hero, clips);
    wgf_actor_set_parent(g.hero, g.world);
    for (i = 0; i < PARTS; i++) wgf_resource_release(pieces[i]);
    wgf_resource_release(merged);
    wgf_resource_release(clips);

    g.comet = box(0.14f, 0.14f, 0.14f, wgf_color_make(255, 150, 60, 255), g.world);
    g.comet_trail = wgf_trail3d_create();
    wgf_trail3d_set_edge(g.comet_trail, 0, -0.07f, 0, 0, 0.07f, 0);
    wgf_trail3d_set_life(g.comet_trail, 1.2f);
    wgf_trail3d_set_color(g.comet_trail, wgf_color_make(255, 140, 40, 230), wgf_color_make(120, 20, 60, 0));
    wgf_trail3d_set_alpha_mode(g.comet_trail, WGF_ALPHA_MODE_BLEND);
    wgf_trail3d_set_emitting(g.comet_trail, true);
    wgf_actor_set_parent(g.comet_trail, g.comet);
}

/* Once the character's joints are there: the sword, and its trail, in the right hand. */
static void arm(void)
{
    const wgf_actor_t hand = wgf_layer3d_find_actor(g.layer, "Wrist.R");
    wgf_actor_t blade, hilt;
    g.clip = wgf_model_find_animation(g.hero, "CharacterArmature|Sword_Slash");
    if (hand == 0 || g.clip < 0) return;
    hilt = box(0.05f, 0.05f, 0.22f, wgf_color_make(90, 60, 40, 255), hand);
    wgf_actor_set_position(hilt, 0, 0.09f, 0.02f);
    blade = box(0.025f, 0.07f, 0.95f, wgf_color_make(210, 220, 235, 255), hand);
    wgf_actor_set_position(blade, 0, 0.09f, 0.6f);
    g.sword_trail = wgf_trail3d_create();
    wgf_trail3d_set_edge(g.sword_trail, 0, 0.09f, 0.2f, 0, 0.09f, 1.075f);
    wgf_trail3d_set_color(g.sword_trail, wgf_color_make(112, 144, 192, 255), wgf_color_make(0, 64, 112, 0));
    wgf_actor_set_parent(g.sword_trail, hand);
    wgf_model_play_animation(g.hero, g.clip, 0);
    wgf_model_set_animation_loop(g.hero, true);
    g.armed = true;
}

static void frame(void *user)
{
    const float dt = wgf_loop_get_frame_delta_time();
    char text[96];
    (void)user;
    if (wgf_keyboard_is_pressed(WGF_KEY_ESCAPE) && wgf_app_can_quit()) wgf_app_quit();
    if (wgf_keyboard_is_pressed(WGF_KEY_SPACE)) wgf_actor_set_paused(g.world, !wgf_actor_is_paused(g.world));
    if (wgf_keyboard_is_pressed(WGF_KEY_S)) g.slow = !g.slow;
    if (wgf_keyboard_is_pressed(WGF_KEY_T)) g.always = !g.always;
    if (!g.armed) arm();
    if (!wgf_actor_is_paused(g.world)) g.angle += 1.9f * dt;
    wgf_actor_set_position(g.comet, 1.9f * cosf(g.angle), 1.1f + 0.5f * sinf(2.0f * g.angle), 1.3f * sinf(g.angle));
    wgf_actor_snap(g.comet);
    if (g.armed) {
        const float at = wgf_model_get_animation_time(g.hero);
        wgf_model_set_animation_time_scale(g.hero, g.slow ? 0.25f : 1.0f);
        wgf_trail3d_set_emitting(g.sword_trail, g.always || (at >= CUT_FROM && at < CUT_TO));
        wgf_trail3d_set_life(g.sword_trail, g.slow ? 0.8f : 0.2f);
    }
    wgf_layer3d_draw(g.layer);
    snprintf(text, sizeof(text), "SPACE: pause   S: %s   T: %s", g.slow ? "a quarter speed" : "full speed",
             g.always ? "the whole clip" : "the cut alone");
    wgf_draw_text(0, "libwgf trails: a sword's stroke, and a comet", 14, 40, 20, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0, text, 14, 70, 14, WGF_COLOR_LIGHTGRAY);
}

int main(void)
{
    wgf_window_set_size(1280, 720);
    wgf_window_set_title("libwgf: trails");
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_debug_set_fps_visible(true);
    wgf_app_enable_gltf();
    wgf_app_enable_shadows();
    wgf_app_enable_trails();
    wgf_app_run(init, NULL, frame, NULL, NULL);
}
