#include <math.h>
#include <stdio.h>
#include <stddef.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_clip2d.h"
#include "wgf_color.h"
#include "wgf_draw.h"
#include "wgf_keyboard.h"
#include "wgf_layer2d.h"
#include "wgf_loop.h"
#include "wgf_render.h"
#include "wgf_shape2d.h"
#include "wgf_text.h"
#include "wgf_window.h"

/* Clips (wgf_clip2d.h) on a 2D layer: a panel whose clip shows part of a list of twenty rows,
 * scrolling up by itself and coming round again (a list moved under the clip is all scrolling
 * is); its frame a border (wgf_draw_border); and a card turning, its clip's rectangle outlined
 * in white, what is under it drawn in the upright box around that (a clip is a scissor), and a
 * smaller clip inside it clipping to both. Escape quits where quitting means
 * anything. */

#define ROWS 20
#define ROW_HEIGHT 32.0f
#define PANEL_WIDTH 300.0f
#define PANEL_HEIGHT 220.0f

static wgf_actor_t layer, list, card;
static float time_passed;

static wgf_actor_t rectangle(float width, float height, wgf_color_t color, wgf_actor_t parent)
{
    const wgf_actor_t shape = wgf_shape2d_create();
    wgf_shape2d_set_rectangle(shape, width, height);
    wgf_shape2d_set_pivot(shape, 0, 0);
    wgf_shape2d_set_color(shape, color);
    wgf_actor_set_parent(shape, parent);
    return shape;
}

static void init(void *user)
{
    wgf_actor_t clip, inner, stripe, fill, outline;
    int i;
    (void)user;
    wgf_render_set_clear_color(wgf_color_make(14, 16, 26, 255));
    wgf_app_enable_clips();
    layer = wgf_layer2d_create();

    /* the panel: its clip, and the list under it */
    clip = wgf_clip2d_create();
    wgf_clip2d_set_size(clip, PANEL_WIDTH, PANEL_HEIGHT);
    wgf_actor_set_position(clip, 60, 120, 0);
    wgf_actor_set_parent(clip, layer);
    list = wgf_actor_create();
    wgf_actor_set_parent(list, clip);
    for (i = 0; i < ROWS; i++) {
        char line[32];
        const wgf_actor_t row = rectangle(PANEL_WIDTH, ROW_HEIGHT - 4.0f,
                                          i % 2 ? wgf_color_make(40, 48, 72, 255) : wgf_color_make(52, 62, 94, 255),
                                          list);
        const wgf_actor_t label = wgf_text_create(0);
        wgf_actor_set_position(row, 0, (float)i * ROW_HEIGHT, 0);
        snprintf(line, sizeof(line), "row %d of %d", i + 1, ROWS);
        wgf_text_set_string(label, line);
        wgf_text_set_font_size(label, 18);
        wgf_actor_set_position(label, 12, 4, 0);
        wgf_actor_set_parent(label, row);
    }

    /* the card: turned about its middle, its clip the box around it on the screen */
    card = wgf_actor_create();
    wgf_actor_set_position(card, 560, 230, 0);
    wgf_actor_set_parent(card, layer);
    clip = wgf_clip2d_create();
    wgf_clip2d_set_size(clip, 160, 160);
    wgf_actor_set_position(clip, -80, -80, 0);
    wgf_actor_set_parent(clip, card);
    fill = rectangle(400, 400, wgf_color_make(230, 150, 60, 255), clip); /* past it every way: the box filled */
    wgf_actor_set_position(fill, -120, -120, 0);
    inner = wgf_clip2d_create(); /* inside the card's clip: what is under it clipped to both */
    wgf_clip2d_set_size(inner, 120, 40);
    wgf_actor_set_position(inner, 100, 60, 0);
    wgf_actor_set_parent(inner, clip);
    stripe = rectangle(400, 400, wgf_color_make(90, 200, 255, 255), inner);
    wgf_actor_set_position(stripe, -200, -200, 0);
    outline = rectangle(160, 160, WGF_COLOR_WHITE, card); /* the clip's own rectangle, turned with it */
    wgf_shape2d_set_outline(outline, 2);
    wgf_actor_set_position(outline, -80, -80, 0);
}

static void frame(void *user)
{
    const float scroll = fmodf(time_passed * 40.0f, (float)ROWS * ROW_HEIGHT - PANEL_HEIGHT);
    (void)user;
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
    time_passed += wgf_loop_get_frame_delta_time();
    wgf_actor_set_position(list, 0, -scroll, 0);
    wgf_actor_set_rotation(card, 0, 0, time_passed * 0.5f);
    wgf_layer2d_draw(layer);
    /* the panel's frame, just outside its clip: thick at its foot, rounded on top */
    wgf_draw_border(52, 112, PANEL_WIDTH + 16, PANEL_HEIGHT + 20, 8, 8, 8, 12, 14, 14, 4, 4,
                    wgf_color_make(200, 210, 240, 255));
    wgf_draw_text(0, "gfx-scroll: a list scrolling under a clip, and a turning card's clip", 20, 20, 18,
                  WGF_COLOR_LIGHTGRAY);
}

int main(void)
{
    wgf_window_set_title("gfx-scroll");
    wgf_window_set_size(800, 450);
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
