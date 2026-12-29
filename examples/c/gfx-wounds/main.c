#include <math.h>
#include <stdbool.h>
#include <stdio.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_debug.h"
#include "wgf_decal3d.h"
#include "wgf_draw.h"
#include "wgf_image.h"
#include "wgf_keyboard.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_mouse.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_vec3.h"
#include "wgf_window.h"

/* Wounds on a character that moves: decals (wgf_decal3d.h) under its joints, so each stays where it was made as
 * the clip plays. A click makes one where the pointer is, under the nearest joint. Each part of a model shows 8
 * decals at most, the last ones, so an older wound gives way. A wound is laid on whatever is in its box, which is
 * why the robots are on decal layers of their own: one's wounds don't show on the other.
 *
 *   CLICK   a wound where the pointer is
 *   N       the next clip
 *   SPACE   pause
 *   C       no wounds
 *   ESC     quit, where quitting means anything */

#define ROBOTS 2
#define MOST_WOUNDS 24

static const char *const clips[] = {"Robot_Walking", "Robot_Dance", "Robot_Punch", "Robot_Idle"};
static const char *const joints[] = {"Head",       "Torso",      "Hips",       "UpperArm.L", "UpperArm.R",
                                     "LowerArm.L", "LowerArm.R", "UpperLeg.L", "UpperLeg.R", "LowerLeg.L",
                                     "LowerLeg.R"};

static struct {
    wgf_actor_t layer, camera, robots[ROBOTS], wounds[MOST_WOUNDS];
    wgf_texture_t gash;
    int next, clip;
    bool begun, paused;
} g;

/* A gash: long, thin, ragged at its edges, and darker down its middle. */
static wgf_texture_t make_gash(void)
{
    const wgf_image_t image = wgf_image_create_color(128, 128, wgf_color_make(120, 6, 10, 0));
    wgf_texture_t texture;
    int x, y;
    for (y = 0; y < 128; y++) {
        for (x = 0; x < 128; x++) {
            const float u = (float)x / 63.5f - 1.0f, v = (float)y / 63.5f - 1.0f;
            const float half = 0.34f * (1.0f - u * u) + 0.05f * sinf(9.0f * u) + 0.04f * sinf(23.0f * u + 1.0f);
            const float in = fminf(fmaxf((half - fabsf(v)) * 9.0f, 0.0f), 1.0f);
            const float deep = fminf(fmaxf((half * 0.45f - fabsf(v)) * 14.0f, 0.0f), 1.0f);
            wgf_image_set_pixel(image, x, y, wgf_color_make(170 - (int)(130.0f * deep), 10, 14, (int)(in * 255.0f)));
        }
    }
    texture = wgf_texture_create_from_image(image);
    wgf_resource_release(image);
    return texture;
}

/* Where `joint`'s own x, y, and z are in the layer, each as long as one of its units: a probe under it, moved. */
static void axes_of(wgf_actor_t joint, wgf_vec3_t axes[3])
{
    const wgf_vec3_t from = wgf_actor_get_world_position(joint);
    const wgf_actor_t probe = wgf_actor_create();
    int i;
    wgf_actor_set_parent(probe, joint);
    for (i = 0; i < 3; i++) {
        wgf_actor_set_position(probe, i == 0 ? 1.0f : 0.0f, i == 1 ? 1.0f : 0.0f, i == 2 ? 1.0f : 0.0f);
        axes[i] = wgf_vec3_sub(wgf_actor_get_world_position(probe), from);
    }
    wgf_actor_destroy(probe, WGF_ACTOR_DESTROY_CHILDREN);
}

/* A wound at a point of robot `r`'s surface, `size` across, under the joint nearest to it. */
static void wound(int r, wgf_vec3_t point, wgf_vec3_t normal, float size)
{
    wgf_actor_t *slot = &g.wounds[g.next++ % MOST_WOUNDS], joint = 0;
    wgf_vec3_t axes[3], offset, turned;
    float nearest = 1e9f, unit;
    int i;
    for (i = 0; i < (int)(sizeof(joints) / sizeof(joints[0])); i++) {
        const wgf_actor_t found = wgf_model_find_node(g.robots[r], joints[i]);
        const float far = found != 0 ? wgf_vec3_distance(wgf_actor_get_world_position(found), point) : 1e9f;
        if (far < nearest) nearest = far, joint = found;
    }
    if (joint == 0) return; /* still loading */
    axes_of(joint, axes);
    unit = wgf_vec3_length(axes[0]);
    offset = wgf_vec3_sub(point, wgf_actor_get_world_position(joint));
    turned = wgf_vec3_make(wgf_vec3_dot(normal, axes[0]), wgf_vec3_dot(normal, axes[1]), wgf_vec3_dot(normal, axes[2]));
    if (*slot == 0) {
        *slot = wgf_decal3d_create(g.gash);
        wgf_decal3d_set_roughness(*slot, 0.15f);
    }
    wgf_actor_set_parent(*slot, joint);
    wgf_actor_set_visible(*slot, true);
    wgf_decal3d_set_decal_mask(*slot, 1 << (r + 1));
    wgf_decal3d_set_size(*slot, size / unit, size / unit, 0.6f * size / unit);
    offset = wgf_vec3_scale(offset, 1.0f / (unit * unit));
    wgf_actor_set_position(*slot, wgf_vec3_dot(offset, axes[0]), wgf_vec3_dot(offset, axes[1]),
                           wgf_vec3_dot(offset, axes[2]));
    /* its y axis out of the surface */
    wgf_actor_set_rotation(*slot, atan2f(sqrtf(turned.x * turned.x + turned.z * turned.z), turned.y),
                           atan2f(turned.x, turned.z), 0);
}

/* Three to begin with on the first robot: rays into it from the front. */
static void begin(void)
{
    static const float at[][2] = {{-0.15f, 2.6f}, {0.35f, 2.1f}, {0.1f, 3.7f}};
    int i;
    for (i = 0; i < 3; i++) {
        const wgf_vec3_t robot = wgf_actor_get_world_position(g.robots[0]);
        float hit[8];
        if (wgf_layer3d_pick_ray(g.layer, robot.x + at[i][0], at[i][1], robot.z + 6.0f, 0, 0, -1, hit, 8) != 0) {
            wound(0, wgf_vec3_make(hit[4], hit[5], hit[6]), wgf_vec3_make(hit[0], hit[1], hit[2]), 0.9f);
        }
    }
}

static void play(void)
{
    int r;
    for (r = 0; r < ROBOTS; r++) {
        wgf_model_play_animation(g.robots[r], wgf_model_find_animation(g.robots[r], clips[(g.clip + r) % 4]), 0.25f,
                                 true);
    }
}

static void init(void *user)
{
    const wgf_mesh_t ground = wgf_mesh_create_plane(30, 30, 0);
    const wgf_actor_t floor = wgf_model_create(ground), sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    wgf_mesh_t robot;
    int r;
    (void)user;
    wgf_asset_set_host("../assets");
    robot = wgf_mesh_create("models/robot.glb");
    wgf_render_set_clear_color(wgf_color_make(24, 26, 34, 255));
    g.layer = wgf_layer3d_create();
    g.camera = wgf_camera3d_create();
    wgf_actor_set_position(g.camera, 0, 4.0f, 10.0f);
    wgf_actor_look_at(g.camera, 0, 2.3f, 0, 0, 1, 0);
    wgf_layer3d_set_camera(g.layer, g.camera);
    wgf_layer3d_set_ambient(g.layer, WGF_COLOR_WHITE, 0.35f);
    wgf_model_set_tint(floor, wgf_color_make(90, 94, 104, 255));
    wgf_actor_set_parent(floor, g.layer);
    wgf_light_set_intensity(sun, 3.0f);
    wgf_actor_look_at(sun, 0.4f, -1.0f, -0.8f, 0, 1, 0);
    wgf_light_set_shadow_casting(sun, true);
    wgf_actor_set_parent(sun, g.layer);
    for (r = 0; r < ROBOTS; r++) {
        g.robots[r] = wgf_model_create(robot);
        wgf_model_set_decal_layer(g.robots[r], 1 << (r + 1)); /* a wound's mask is its own robot's */
        wgf_actor_set_position(g.robots[r], r == 0 ? -1.9f : 1.9f, 0, 0);
        wgf_actor_set_parent(g.robots[r], g.layer);
    }
    wgf_resource_release(robot);
    wgf_resource_release(ground);
    g.gash = make_gash();
}

static void frame(void *user)
{
    int i;
    (void)user;
    if (wgf_keyboard_is_pressed(WGF_KEY_ESCAPE) && wgf_app_can_quit()) wgf_app_quit();
    if (!g.begun && wgf_model_get_animation_count(g.robots[0]) > 0) {
        g.begun = true;
        play();
        begin();
    }
    if (wgf_keyboard_is_pressed(WGF_KEY_N)) {
        g.clip++;
        play();
    }
    if (wgf_keyboard_is_pressed(WGF_KEY_SPACE)) {
        g.paused = !g.paused;
        for (i = 0; i < ROBOTS; i++) {
            if (g.paused) wgf_model_pause_animation(g.robots[i]);
            else wgf_model_resume_animation(g.robots[i]);
        }
    }
    if (wgf_keyboard_is_pressed(WGF_KEY_C)) {
        for (i = 0; i < MOST_WOUNDS; i++) {
            if (g.wounds[i] != 0) wgf_actor_set_visible(g.wounds[i], false);
        }
    }
    if (g.begun && wgf_mouse_is_pressed(WGF_MOUSE_BUTTON_LEFT)) {
        const wgf_vec2_t at = wgf_mouse_get_position();
        float hit[8];
        if (wgf_layer3d_pick(g.layer, at.x, at.y, hit, 8) != 0 && hit[5] > 0.05f) { /* not the floor */
            const wgf_vec3_t point = wgf_vec3_make(hit[4], hit[5], hit[6]);
            wound(point.x < 0 ? 0 : 1, point, wgf_vec3_make(hit[0], hit[1], hit[2]), 0.9f);
        }
    }
    wgf_layer3d_draw(g.layer);
    wgf_draw_text(0, "libwgf decals on characters: a wound stays where it was made", 14, 40, 20, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0, "CLICK: a wound   N: the next clip   SPACE: pause   C: clean", 14, 70, 14, WGF_COLOR_LIGHTGRAY);
}

int main(void)
{
    wgf_window_set_size(1280, 720);
    wgf_window_set_title("libwgf: wounds");
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_debug_set_fps_visible(true);
    wgf_app_enable_gltf();
    wgf_app_enable_decals();
    wgf_app_enable_shadows();
    wgf_app_run(init, NULL, frame, NULL, NULL);
}
