#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_draw.h"
#include "wgf_keyboard.h"
#include "wgf_loop.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_shape3d.h"
#include "wgf_layer3d.h"
#include "wgf_texture.h"
#include "wgf_ui.h"
#include "wgf_window.h"

/* The UI pinned over a 3D world: a name tag and a health bar over each of five walkers, each
 * the screen's UI placed each frame where its head shows (wgf_camera3d_world_to_screen, then
 * wgf_ui_set_position), as a Unity game's screen-space canvas follows a world point. Each tag
 * is a panel and a bar skinned from Kenney's UI Pack (CC0, examples/assets/ui/kenney/): a
 * nine-sliced panel, the bar's rail and its fill with round caps, so it is as sharp and as
 * big at any distance. A head behind the camera hides its tag, and the nearer tags are drawn
 * over the farther. A hit's damage number rises from a walker in immediate mode, drawn at
 * its projected point (wgf_draw_text), the other way to draw 2D over 3D.
 *
 *   Escape   quit, where quitting means anything */

#define WALKERS 5

static const char *const names[WALKERS] = {"Ash", "Bram", "Cleo", "Dov", "Esme"};
static const uint32_t colors[WALKERS] = {0xE62937FFu, 0x0079F1FFu, 0xFDF900FFu, 0x00E430FFu, 0xC87AFFFFu}; /* RGBA */

static wgf_actor_t layer, camera, walkers[WALKERS];
static float health[WALKERS], t;
static struct {
    int walker;
    float age; /* seconds since the hit; past 1 it is gone */
    int amount;
} hit = {-1, 2.0f, 0};
static wgf_texture_t panel, rail, rail_fill;

static void init(void *user)
{
    int i;
    (void)user;
    wgf_asset_set_host("../assets");
    wgf_render_set_clear_color(wgf_color_make(24, 28, 36, 255));
    layer = wgf_layer3d_create();
    camera = wgf_camera3d_create();
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    for (i = 0; i < WALKERS; i++) {
        walkers[i] = wgf_shape3d_create();
        wgf_shape3d_set_cube(walkers[i], 0.8f, 1.8f, 0.8f);
        wgf_shape3d_set_color(walkers[i], wgf_color_make((uint8_t)(colors[i] >> 24), (uint8_t)(colors[i] >> 16),
                                                         (uint8_t)(colors[i] >> 8), 255));
        wgf_actor_set_parent(walkers[i], layer);
        health[i] = 0.35f + 0.15f * (float)i;
    }

    /* the tags' look: a nine-sliced panel, and a bar of a rail and its fill, each with caps */
    panel = wgf_texture_create("ui/kenney/panel.png");
    rail = wgf_texture_create("ui/kenney/rail.png");
    rail_fill = wgf_texture_create("ui/kenney/rail_fill.png");
    wgf_ui_set_skin(WGF_UI_WIDGET_PANEL, WGF_UI_PART_BASE, WGF_UI_STATE_NORMAL, panel, 0, 0, 0, 0);
    wgf_ui_set_skin_borders(WGF_UI_WIDGET_PANEL, WGF_UI_PART_BASE, WGF_UI_STATE_NORMAL, 12, 12, 12, 12);
    wgf_ui_set_skin(WGF_UI_WIDGET_PROGRESS, WGF_UI_PART_BASE, WGF_UI_STATE_NORMAL, rail, 0, 0, 0, 0);
    wgf_ui_set_skin_borders(WGF_UI_WIDGET_PROGRESS, WGF_UI_PART_BASE, WGF_UI_STATE_NORMAL, 16, 0, 16, 0);
    wgf_ui_set_skin(WGF_UI_WIDGET_PROGRESS, WGF_UI_PART_FILL, WGF_UI_STATE_NORMAL, rail_fill, 0, 0, 0, 0);
    wgf_ui_set_skin_borders(WGF_UI_WIDGET_PROGRESS, WGF_UI_PART_FILL, WGF_UI_STATE_NORMAL, 16, 0, 16, 0);
    wgf_ui_set_fill(WGF_UI_WIDGET_PROGRESS, WGF_UI_FILL_CLIPPED, WGF_UI_FROM_LEFT);
    wgf_ui_set_style_value(WGF_UI_VALUE_BAR_WIDTH, 96);
    wgf_ui_set_style_value(WGF_UI_VALUE_BAR_HEIGHT, 16);
    wgf_ui_set_style_value(WGF_UI_VALUE_PADDING, 8);
    wgf_ui_set_style_value(WGF_UI_VALUE_GAP, 4);
    wgf_ui_set_style_color(WGF_UI_COLOR_TEXT, wgf_color_make(60, 64, 76, 255));
    wgf_resource_release(panel); /* the style retains its own references */
    wgf_resource_release(rail);
    wgf_resource_release(rail_fill);
}

/* Where walker `i`'s head shows: x and y on the screen, and its depth (below 0 behind the
 * camera). */
static wgf_vec3_t head_of(int i)
{
    const wgf_vec3_t at = wgf_actor_get_position(walkers[i]);
    return wgf_camera3d_world_to_screen(camera, at.x, at.y + 1.2f, at.z);
}

static void walk(float dt)
{
    int i;
    for (i = 0; i < WALKERS; i++) {
        const float radius = 2.0f + 1.2f * (float)i, speed = 0.5f - 0.07f * (float)i;
        const float angle = t * speed + 1.3f * (float)i;
        wgf_actor_set_position(walkers[i], cosf(angle) * radius, 0.9f, sinf(angle) * radius);
        health[i] = fminf(1.0f, health[i] + dt * 0.03f); /* healing */
    }
    hit.age += dt;
    if (hit.age > 1.5f) { /* another hit, on the next walker */
        hit.walker = (hit.walker + 1) % WALKERS;
        hit.amount = 10 + (int)(fmodf(t * 37.0f, 30.0f));
        hit.age = 0.0f;
        health[hit.walker] = fmaxf(0.0f, health[hit.walker] - (float)hit.amount / 100.0f);
    }
}

/* The tags, farthest first, so the nearer are drawn over them. */
static void tags(void)
{
    int order[WALKERS], i, j;
    float depth[WALKERS];
    for (i = 0; i < WALKERS; i++) {
        order[i] = i;
        depth[i] = head_of(i).z;
    }
    for (i = 1; i < WALKERS; i++) { /* by depth, farthest first */
        for (j = i; j > 0 && depth[order[j]] > depth[order[j - 1]]; j--) {
            const int swap = order[j];
            order[j] = order[j - 1];
            order[j - 1] = swap;
        }
    }
    if (!wgf_ui_begin()) return;
    for (i = 0; i < WALKERS; i++) {
        const int w = order[i];
        const wgf_vec3_t head = head_of(w);
        char id[16];
        if (head.z < 0.0f || head.z > 1.0f) continue; /* behind the camera, or past its far plane */
        snprintf(id, sizeof(id), "tag%d", w);
        wgf_ui_begin_panel(id);
        wgf_ui_set_position(head.x, head.y, WGF_UI_ALIGN_CENTER, WGF_UI_ALIGN_END); /* its bottom middle there */
        wgf_ui_set_align(WGF_UI_ALIGN_CENTER, WGF_UI_ALIGN_CENTER);
        wgf_ui_label(names[w], 16);
        wgf_ui_progress(health[w]);
        wgf_ui_end_panel();
    }
    wgf_ui_end();
}

/* The last hit's damage, rising from the walker and fading: 2D in immediate mode, drawn at
 * its projected point. */
static void damage(void)
{
    wgf_vec3_t at;
    char text[16];
    float fade;
    if (hit.walker < 0 || hit.age > 1.0f) return;
    at = wgf_actor_get_position(walkers[hit.walker]);
    at = wgf_camera3d_world_to_screen(camera, at.x + 0.5f, at.y + 0.4f + hit.age * 0.8f, at.z);
    if (at.z < 0.0f || at.z > 1.0f) return;
    fade = 1.0f - hit.age;
    snprintf(text, sizeof(text), "-%d", hit.amount);
    wgf_draw_text(0, text, at.x, at.y, 24, wgf_color_make(255, 90, 60, (uint8_t)(255.0f * fade)));
}

static void frame(void *user)
{
    const float dt = wgf_loop_get_frame_delta_time();
    (void)user;
    t += dt;
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
    walk(dt);
    wgf_actor_set_position(camera, cosf(t * 0.15f) * 14.0f, 6.0f, sinf(t * 0.15f) * 14.0f);
    wgf_actor_look_at(camera, 0.0f, 1.0f, 0.0f, 0, 1, 0);

    wgf_draw_begin_3d(camera);
    wgf_draw_grid(24, 1.0f, WGF_COLOR_DARKGRAY);
    wgf_draw_end_3d();
    wgf_layer3d_draw(layer);
    damage();
    tags();
    wgf_draw_text(0, "libwgf UI pinned to the world", 12, 12, 24, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0, "each tag the screen's UI, placed where its walker's head shows", 12, 42, 16,
                  WGF_COLOR_LIGHTGRAY);
}

int main(void)
{
    wgf_window_set_title("libwgf UI pinned");
    wgf_window_set_size(900, 700);
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
