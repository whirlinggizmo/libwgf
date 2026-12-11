#include <stdbool.h>
#include <stddef.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_font.h"
#include "wgf_keyboard.h"
#include "wgf_layer2d.h"
#include "wgf_layer3d.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_shape3d.h"
#include "wgf_text.h"
#include "wgf_window.h"

/* Text with an outline, a shadow, and both, over a light and a dark ground: on a 2D layer in a
 * TrueType and a bitmap font, and on a 3D one above a cube that turns.
 *
 *   Esc   quit, where quitting means anything */

#define FONT_PATH "fonts/JetBrainsMono/JetBrainsMono-Regular.ttf"
#define BITMAP_PATH "fonts/gizmo5/gizmo5.fnt"

static wgf_actor_t layer3d, layer2d, cube;

static wgf_actor_t add_text(wgf_actor_t layer, wgf_font_t font, const char *string, float size, float x, float y)
{
    const wgf_actor_t text = wgf_text_create(font);
    wgf_text_set_string(text, string);
    wgf_text_set_font_size(text, size);
    wgf_actor_set_position(text, x, y, 0);
    wgf_actor_set_parent(text, layer);
    return text;
}

static void init(void *user)
{
    wgf_font_t font, bitmap;
    wgf_actor_t camera, text;
    (void)user;
    wgf_app_enable_bitmap_fonts();
    wgf_asset_set_host("../assets"); /* the examples' files: one level above every application */
    wgf_render_set_clear_color(wgf_color_make(200, 190, 160, 255));
    font = wgf_font_create(FONT_PATH);
    bitmap = wgf_font_create(BITMAP_PATH);

    layer3d = wgf_layer3d_create();
    camera = wgf_camera3d_create();
    wgf_actor_set_position(camera, 0, 1.5f, 8);
    wgf_actor_look_at(camera, 0, 1, 0, 0, 1, 0);
    wgf_actor_set_parent(camera, layer3d);
    wgf_layer3d_set_camera(layer3d, camera);
    cube = wgf_shape3d_create();
    wgf_shape3d_set_cube(cube, 1.5f, 1.5f, 1.5f);
    wgf_shape3d_set_color(cube, wgf_color_make(60, 90, 140, 255));
    wgf_actor_set_position(cube, 2, 0, 0);
    wgf_actor_set_parent(cube, layer3d);
    text = add_text(layer3d, font, "in the world", 0.6f, 2, 1.8f);
    wgf_text_set_align(text, WGF_TEXT_HALIGN_CENTER, WGF_TEXT_VALIGN_MIDDLE);
    wgf_text_set_outline_width(text, 0.04f);
    wgf_text_set_shadow_offset(text, 0.06f, 0.06f);
    wgf_text_set_shadow_color(text, wgf_color_make(120, 30, 30, 255));

    layer2d = wgf_layer2d_create();
    add_text(layer2d, font, "plain", 40, 40, 30);
    text = add_text(layer2d, font, "an outline of 2", 40, 40, 90);
    wgf_text_set_outline_width(text, 2);
    text = add_text(layer2d, font, "an outline of 6", 40, 40, 150);
    wgf_text_set_outline_width(text, 6);
    wgf_text_set_outline_color(text, wgf_color_make(180, 40, 60, 255));
    text = add_text(layer2d, font, "a shadow", 40, 40, 220);
    wgf_text_set_shadow_offset(text, 3, 3);
    wgf_text_set_shadow_color(text, wgf_color_make(0, 0, 0, 120));
    text = add_text(layer2d, font, "both", 40, 40, 280);
    wgf_text_set_color(text, WGF_COLOR_GOLD);
    wgf_text_set_outline_width(text, 2);
    wgf_text_set_shadow_offset(text, 5, 5);
    wgf_text_set_shadow_color(text, wgf_color_make(90, 60, 20, 255));
    text = add_text(layer2d, font, "small text, an outline of 1", 16, 40, 350);
    wgf_text_set_outline_width(text, 1);
    text = add_text(layer2d, bitmap, "a bitmap font", 40, 40, 390);
    wgf_text_set_outline_width(text, 4);
    wgf_resource_release(font); /* the texts retain their own references */
    wgf_resource_release(bitmap);
}

static void tick(void *user)
{
    static float turned;
    (void)user;
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
    turned += 0.01f;
    wgf_actor_set_rotation(cube, 0, turned, 0);
}

static void frame(void *user)
{
    (void)user;
    wgf_layer3d_draw(layer3d);
    wgf_layer2d_draw(layer2d);
}

int main(void)
{
    wgf_window_set_size(800, 600);
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_window_set_title("libwgf text outlines and shadows");
    wgf_app_run(init, tick, frame, NULL, NULL);
    return 0;
}
