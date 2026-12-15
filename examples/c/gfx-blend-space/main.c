#include <math.h>
#include <stdbool.h>
#include <stdio.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_blend_space.h"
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
#include "wgf_window.h"

/* A blend space and animation events: Quaternius's Adventurer (its four parts merged on the
 * body's skeleton) runs a circle at a speed that rises and falls, while it turns to face its own
 * way at another pace, so it runs forward, strafes, and runs backwards in turn. A blend space of
 * Idle and its four runs is placed each frame by its way relative to its facing, times its
 * speed, so its feet keep pace with the ground. Its runs have an event at each footfall, and its
 * sword slash, played on its upper body every three seconds (SPACE now) while its legs run on, an
 * event as it strikes: the footsteps are counted, and the strike flashes the floor.
 *
 *   SPACE  slash now
 *   ESC    quit */

#define CLIPS_PATH "models/characters/Animations.glb"
#define PARTS 4
#define RADIUS 4.0f
#define RUN_SPEED 6.0f /* metres a second at the runs' pace, the character scaled 2 */
#define STEP 1        /* the events' numbers */
#define STRIKE 2

static const char *const part_paths[PARTS] = {"models/characters/Adventurer_Body.glb",
                                              "models/characters/Adventurer_Legs.glb",
                                              "models/characters/Adventurer_Head.glb",
                                              "models/characters/Adventurer_Feet.glb"};
static const char *const runs[] = {"CharacterArmature|Run", "CharacterArmature|Run_Back", "CharacterArmature|Run_Left",
                                   "CharacterArmature|Run_Right"};

static struct {
    wgf_actor_t camera, layer, hero;
    wgf_mesh_t clips;
    wgf_blend_space_t space;
    wgf_material_t ground;
    bool started;
    float time, around, facing, since, flash;
    int steps, strikes, slash;
} g;

static void init(void *user)
{
    wgf_mesh_t mesh, pieces[PARTS];
    wgf_actor_t sun, floor;
    int i;
    (void)user;
    wgf_asset_set_host("../assets");
    wgf_render_set_clear_color(wgf_color_make(24, 26, 34, 255));
    g.camera = wgf_camera3d_create();
    g.layer = wgf_layer3d_create();
    wgf_layer3d_set_camera(g.layer, g.camera);
    wgf_layer3d_set_ambient(g.layer, WGF_COLOR_WHITE, 0.35f);
    sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    wgf_actor_look_at(sun, -0.4f, -1.0f, -0.6f, 0, 1, 0);
    wgf_light_set_intensity(sun, 2.5f);
    wgf_light_set_shadow_casting(sun, true);
    wgf_light_set_shadow_distance(sun, 30.0f);
    wgf_actor_set_parent(sun, g.layer);

    mesh = wgf_mesh_create_plane(30.0f, 30.0f, 0);
    floor = wgf_model_create(mesh);
    wgf_resource_release(mesh);
    g.ground = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_float(g.ground, "roughness", 0.9f);
    wgf_model_set_material(floor, -1, g.ground);
    wgf_actor_set_parent(floor, g.layer);

    for (i = 0; i < PARTS; i++) pieces[i] = wgf_mesh_create(part_paths[i]);
    mesh = wgf_mesh_create_merged(pieces, PARTS, pieces[0]);
    for (i = 0; i < PARTS; i++) wgf_resource_release(pieces[i]); /* the merge retains them until it is made */
    g.hero = wgf_model_create(mesh);
    wgf_resource_release(mesh);
    g.clips = wgf_mesh_create(CLIPS_PATH);
    wgf_model_set_animations(g.hero, g.clips); /* the model retains them; so does `g.clips`, for the events */
    wgf_actor_set_scale(g.hero, 2.0f, 2.0f, 2.0f);
    wgf_actor_set_parent(g.hero, g.layer);

    g.space = wgf_blend_space_create(); /* shared by every model that plays it: names, not clips */
    wgf_blend_space_add(g.space, "CharacterArmature|Idle", 0, 0);
    wgf_blend_space_add(g.space, "CharacterArmature|Run", 0, 1);
    wgf_blend_space_add(g.space, "CharacterArmature|Run_Back", 0, -1);
    wgf_blend_space_add(g.space, "CharacterArmature|Run_Left", -1, 0);
    wgf_blend_space_add(g.space, "CharacterArmature|Run_Right", 1, 0);
}

/* Once the clips are READY: a footfall event at each half of every run, a strike in the slash,
 * and the blend space played. */
static void start(void)
{
    int i;
    for (i = 0; i < 4; i++) {
        const int run = wgf_model_find_animation(g.hero, runs[i]);
        const float length = wgf_model_get_animation_duration(g.hero, run);
        wgf_mesh_set_animation_event(g.clips, run, 0.0f, STEP);
        wgf_mesh_set_animation_event(g.clips, run, length * 0.5f, STEP);
    }
    g.slash = wgf_model_find_animation(g.hero, "CharacterArmature|Sword_Slash");
    wgf_mesh_set_animation_event(g.clips, g.slash, 0.45f, STRIKE);
    wgf_model_play_blend_space(g.hero, g.space, 0.0f);
    g.started = true;
}

static void frame(void *user)
{
    const float dt = wgf_loop_get_frame_delta_time();
    char line[160];
    int events[16], n, i;
    (void)user;
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
    if (!g.started && wgf_resource_get_status(g.clips) == WGF_RESOURCE_STATUS_READY &&
        wgf_resource_get_status(wgf_model_get_mesh(g.hero)) == WGF_RESOURCE_STATUS_READY) {
        start();
    }
    if (g.started) {
        /* its speed rises and falls, to a stop; it runs the circle while turning at its own pace */
        const float speed = 0.5f - 0.5f * cosf(g.time * 0.5f); /* 0 to 1 of a run */
        const float way_x = -sinf(g.around), way_z = cosf(g.around); /* the circle's tangent */
        const float ahead_x = sinf(g.facing), ahead_z = cosf(g.facing); /* the model faces +z */
        g.time += dt;
        g.around += speed * RUN_SPEED / RADIUS * dt;
        g.facing += 0.35f * dt;
        wgf_actor_set_position(g.hero, RADIUS * cosf(g.around), 0.0f, RADIUS * sinf(g.around));
        wgf_actor_set_rotation(g.hero, 0.0f, g.facing, 0.0f);
        /* its way relative to its facing: x to its right (-x when it faces +z), y ahead */
        wgf_model_set_blend_position(g.hero, (way_x * -ahead_z + way_z * ahead_x) * speed,
                                     (way_x * ahead_x + way_z * ahead_z) * speed);
        g.since += dt;
        if (wgf_keyboard_is_pressed(WGF_KEY_SPACE) || g.since >= 3.0f) {
            wgf_model_play_layer_animation(g.hero, 0, g.slash, "Torso", 0.15f, false); /* the legs run on */
            g.since = 0.0f;
        }
        n = wgf_model_pop_animation_events(g.hero, events, 16);
        for (i = 0; i < n; i++) {
            if (events[i] == STEP) g.steps++;
            if (events[i] == STRIKE) {
                g.strikes++;
                g.flash = 1.0f;
            }
        }
    }
    g.flash = g.flash > dt * 4.0f ? g.flash - dt * 4.0f : 0.0f;
    wgf_material_set_vec4(g.ground, "base_color", 0.18f + 0.5f * g.flash, 0.2f + 0.3f * g.flash, 0.24f, 1.0f);
    wgf_actor_set_position(g.camera, 0.0f, 13.0f, 13.0f);
    wgf_actor_look_at(g.camera, 0, 0.5f, 0, 0, 1, 0);

    wgf_layer3d_draw(g.layer);
    if (g.started) {
        const wgf_vec2_t at = wgf_model_get_blend_position(g.hero);
        snprintf(line, sizeof(line), "libwgf blend space: %s weighs most at (%.2f, %.2f); footsteps %d, strikes %d",
                 wgf_model_get_animation_name(g.hero, wgf_model_get_animation(g.hero)), (double)at.x, (double)at.y,
                 g.steps, g.strikes);
    } else {
        snprintf(line, sizeof(line), "libwgf blend space: loading %s", CLIPS_PATH);
    }
    wgf_draw_text(0, line, 12, 36, 20, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0, wgf_app_can_quit() ? "SPACE: slash   ESC: quit" : "SPACE: slash", 12, 64, 16, WGF_COLOR_LIGHTGRAY);
}

int main(void)
{
    wgf_window_set_title("libwgf blend space");
    wgf_window_set_size(1000, 600);
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_window_set_resizable(true);
    wgf_debug_set_fps_visible(true);
    wgf_app_enable_gltf();
    wgf_app_enable_shadows();
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
