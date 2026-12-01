#include <math.h>
#include <stdbool.h>
#include <stdio.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_draw.h"
#include "wgf_keyboard.h"
#include "wgf_loop.h"
#include "wgf_mouse.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_shape3d.h"
#include "wgf_sprite.h"
#include "wgf_stage3d.h"
#include "wgf_texture.h"
#include "wgf_ui.h"
#include "wgf_vec3.h"
#include "wgf_window.h"

/* UI in a 3D world, in the world's depth, so a wall hides it:
 *
 * - Over each of three walkers, a health bar of two sprites facing the camera: a rail and its
 *   fill from Kenney's UI Pack (CC0, examples/assets/ui/kenney/), each a nine-slice, so its
 *   round caps preserve their shape at any width (a texel 0.01 units). The fill shrinks from the
 *   right as health drops, drawn over the rail by its depth offset. Each is scaled by its
 *   actor, its caps with it. Its walker's name is
 *   immediate mode's text in 3D (wgf_draw_text_3d), above the bar.
 * - A terminal on a post: a sprite whose texture is a render target, containing a UI of the
 *   target's own (wgf_ui_begin_target), as Godot's SubViewport is. The pointer reaches it as
 *   in Godot's GUI in 3D demo: the ray under the mouse (wgf_camera3d_screen_to_origin and
 *   _direction) met with the terminal's plane, passed to its UI in the target's pixels
 *   (wgf_ui_set_pointer). Its button opens and closes the door, and its slider sets how fast
 *   the walkers go.
 *
 *   mouse    point at the terminal, and press its button or drag its slider
 *   Escape   quit, where quitting means anything */

#define WALKERS 3
#define BAR_WIDTH 1.2f
#define SCREEN_W 320
#define SCREEN_H 176

static const char *const names[WALKERS] = {"Ash", "Bram", "Cleo"};

static wgf_actor_t stage, camera, door, terminal;
static struct {
    wgf_actor_t body, rail, fill;
    float health;
} walkers[WALKERS];
static wgf_texture_t screen; /* the terminal's: a render target its UI draws into */
static bool open;
static float door_height, speed = 1.0f, t, walked;

/* A bar's part: a nine-slice of `path`, its caps 16 texels, facing the camera, its edges
 * cut out by alpha (drawn with the opaque parts, in the world's depth). */
static wgf_actor_t bar_part(const char *path, wgf_actor_t body)
{
    const wgf_texture_t texture = wgf_texture_create(path);
    const wgf_actor_t part = wgf_sprite_create(texture);
    wgf_resource_release(texture); /* the sprite retains its own reference */
    wgf_sprite_set_nine_slice(part, 16, 0, 16, 0);
    wgf_sprite_set_alpha_mode(part, WGF_ALPHA_MODE_MASK, 0.5f);
    wgf_actor_set_position(part, 0.0f, 1.4f, 0.0f); /* over its walker's head */
    wgf_actor_set_scale(part, 1.5f, 1.5f, 1.5f);      /* its caps too: a texel 0.015 units */
    wgf_actor_set_parent(part, body);
    return part;
}

static void init(void *user)
{
    wgf_actor_t wall, post, ground;
    int i;
    (void)user;
    wgf_asset_set_host("../assets");
    wgf_render_set_clear_color(wgf_color_make(24, 28, 36, 255));
    stage = wgf_stage3d_create();
    camera = wgf_camera3d_create();
    wgf_actor_set_parent(camera, stage);
    wgf_stage3d_set_camera(stage, camera);

    ground = wgf_shape3d_create();
    wgf_shape3d_set_cube(ground, 20.0f, 0.1f, 14.0f);
    wgf_shape3d_set_color(ground, wgf_color_make(52, 58, 70, 255));
    wgf_actor_set_position(ground, 0.0f, -0.05f, 0.0f);
    wgf_actor_set_parent(ground, stage);
    wall = wgf_shape3d_create(); /* the walkers pass behind it: their bars hidden with them */
    wgf_shape3d_set_cube(wall, 3.0f, 3.0f, 0.4f);
    wgf_shape3d_set_color(wall, wgf_color_make(120, 110, 100, 255));
    wgf_actor_set_position(wall, 0.0f, 1.5f, 1.0f);
    wgf_actor_set_parent(wall, stage);
    door = wgf_shape3d_create();
    wgf_shape3d_set_cube(door, 1.6f, 2.4f, 0.3f);
    wgf_shape3d_set_color(door, wgf_color_make(160, 90, 50, 255));
    wgf_actor_set_parent(door, stage);

    for (i = 0; i < WALKERS; i++) {
        walkers[i].body = wgf_shape3d_create();
        wgf_shape3d_set_cube(walkers[i].body, 0.7f, 1.6f, 0.7f);
        wgf_shape3d_set_color(walkers[i].body, i == 0   ? wgf_color_make(230, 41, 55, 255)
                                               : i == 1 ? wgf_color_make(0, 121, 241, 255)
                                                        : wgf_color_make(0, 228, 48, 255));
        wgf_actor_set_parent(walkers[i].body, stage);
        walkers[i].rail = bar_part("ui/kenney/rail.png", walkers[i].body);
        walkers[i].fill = bar_part("ui/kenney/rail_fill.png", walkers[i].body);
        wgf_sprite_set_depth_offset(walkers[i].fill, 0.02f); /* over its rail */
        walkers[i].health = 0.4f + 0.3f * (float)i;
    }

    /* the terminal: a screen on a post, turned toward the camera */
    post = wgf_shape3d_create();
    wgf_shape3d_set_cube(post, 0.2f, 1.2f, 0.2f);
    wgf_shape3d_set_color(post, WGF_COLOR_DARKGRAY);
    wgf_actor_set_position(post, -3.2f, 0.6f, 2.6f);
    wgf_actor_set_parent(post, stage);
    screen = wgf_texture_create_target(SCREEN_W, SCREEN_H);
    terminal = wgf_sprite_create(screen);
    wgf_sprite_set_size(terminal, 2.6f, 2.6f * SCREEN_H / SCREEN_W);
    wgf_sprite_set_facing(terminal, WGF_SPRITE_FACING_FREE); /* in its actor's x-y plane: a sign */
    wgf_sprite_set_alpha_mode(terminal, WGF_ALPHA_MODE_OPAQUE, 0.0f);
    wgf_actor_set_position(terminal, -3.2f, 1.9f, 2.6f);
    wgf_actor_set_rotation(terminal, 0.0f, 0.4f, 0.0f);
    wgf_actor_set_parent(terminal, stage);
}

/* Where the mouse meets the terminal, in its target's pixels: the ray under it met with the
 * terminal's plane. False when it misses. */
static bool pointer_on_terminal(float *x, float *y)
{
    const wgf_vec2_t mouse = wgf_mouse_get_position();
    const wgf_vec3_t from = wgf_camera3d_screen_to_origin(camera, mouse.x, mouse.y);
    const wgf_vec3_t toward = wgf_camera3d_screen_to_direction(camera, mouse.x, mouse.y);
    const wgf_vec3_t center = wgf_actor_get_world_position(terminal);
    const wgf_vec3_t right = wgf_actor_get_world_direction(terminal, 1.0f, 0.0f, 0.0f);
    const wgf_vec3_t up = wgf_actor_get_world_direction(terminal, 0.0f, 1.0f, 0.0f);
    const wgf_vec3_t facing = wgf_vec3_cross(right, up);
    const wgf_vec2_t size = wgf_sprite_get_size(terminal);
    const float meet = wgf_vec3_dot(toward, facing);
    wgf_vec3_t hit;
    float along, across, down;
    if (!wgf_mouse_is_over_window() || fabsf(meet) < 1e-6f) return false;
    along = wgf_vec3_dot(wgf_vec3_sub(center, from), facing) / meet;
    if (along <= 0.0f) return false; /* behind the camera */
    hit = wgf_vec3_sub(wgf_vec3_add(from, wgf_vec3_scale(toward, along)), center);
    across = wgf_vec3_dot(hit, right) / size.x + 0.5f; /* its pivot is its middle */
    down = 0.5f - wgf_vec3_dot(hit, up) / size.y;
    if (across < 0.0f || across > 1.0f || down < 0.0f || down > 1.0f) return false;
    *x = across * (float)SCREEN_W;
    *y = down * (float)SCREEN_H;
    return true;
}

/* The terminal's UI, drawn into its target. */
static void terminal_ui(void)
{
    float x, y;
    if (pointer_on_terminal(&x, &y)) wgf_ui_set_pointer(x, y);
    if (!wgf_ui_begin_target(screen)) return;
    wgf_ui_begin_panel("console");
    wgf_ui_set_width(WGF_UI_SIZING_GROW, 0);
    wgf_ui_set_height(WGF_UI_SIZING_GROW, 0);
    wgf_ui_set_align(WGF_UI_ALIGN_CENTER, WGF_UI_ALIGN_CENTER);
    wgf_ui_label("Door control", 24);
    if (wgf_ui_button("door", open ? "Close the door" : "Open the door")) open = !open;
    wgf_ui_label("Walkers' speed", 0);
    speed = wgf_ui_slider("speed", speed, 0.0f, 2.0f);
    wgf_ui_end_panel();
    wgf_ui_end();
}

static void walk(float dt)
{
    int i;
    walked += dt * speed;
    for (i = 0; i < WALKERS; i++) {
        const float phase = walked * 0.6f + 2.1f * (float)i;
        const float width = BAR_WIDTH * walkers[i].health;
        wgf_actor_set_position(walkers[i].body, sinf(phase) * 5.0f, 0.8f, -1.5f - 1.6f * (float)i);
        walkers[i].health = 0.55f + 0.45f * sinf(t * 0.7f + 2.0f * (float)i);
        /* the rail centered over the head; the fill from the rail's left edge, its own
           pivot that far left of the same point (a camera-facing bar doesn't have a world left) */
        wgf_sprite_set_size(walkers[i].rail, BAR_WIDTH, 0.16f);
        wgf_sprite_set_size(walkers[i].fill, fmaxf(width, 0.33f), 0.16f);
        wgf_sprite_set_pivot(walkers[i].fill, 0.5f * BAR_WIDTH / fmaxf(width, 0.33f), 0.5f);
    }
    door_height += ((open ? 2.3f : 0.0f) - door_height) * fminf(1.0f, dt * 4.0f);
    wgf_actor_set_position(door, 4.5f, 1.2f + door_height, 1.0f);
}

/* The walkers' names: immediate mode's text in 3D, depth tested as the bars are. */
static void names_over_heads(void)
{
    int i;
    wgf_draw_begin_3d(camera);
    for (i = 0; i < WALKERS; i++) {
        const wgf_vec3_t at = wgf_actor_get_position(walkers[i].body);
        wgf_draw_text_3d(0, names[i], at.x, at.y + 1.85f, at.z, 0.4f, WGF_COLOR_RAYWHITE);
    }
    wgf_draw_end_3d();
}

static void frame(void *user)
{
    const float dt = wgf_loop_get_frame_delta_time();
    (void)user;
    t += dt;
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
    walk(dt);
    wgf_actor_set_position(camera, sinf(t * 0.2f) * 1.5f, 4.5f, 9.5f);
    wgf_actor_look_at(camera, 0.0f, 1.2f, 0.0f, 0, 1, 0);

    terminal_ui(); /* into its target: drawn before the screen, so the stage shows it this frame */
    wgf_stage3d_draw(stage);
    names_over_heads();
    wgf_draw_text(0, "libwgf UI in the world", 12, 12, 24, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0, "bars of nine-sliced sprites, hidden by the wall; a terminal's own UI: point and click", 12,
                  42, 16, WGF_COLOR_LIGHTGRAY);
}

int main(void)
{
    wgf_window_set_title("libwgf UI in the world");
    wgf_window_set_size(900, 700);
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
