#include <stdio.h>
#include <stdlib.h>

#include <GL/gl.h>

#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_clip2d.h"
#include "wgf_color.h"
#include "wgf_layer2d.h"
#include "wgf_render.h"
#include "wgf_shape2d.h"
#include "wgf_window.h"

/* 2D clips in a window (tools/run_in_xvfb.py, OpenGL on a virtual display): a red square filling
 * the window under a clip at (8, 8), 24 by 16, drawn only inside it; a clip under it, 16 to the
 * right, clipping to both; the clip hidden, still clipping; and a sibling after it, drawn
 * unclipped once the walk has left the clip's children. The pixels are read back from the
 * frame just drawn. */

#define SIZE 64

static int failures;
static wgf_actor_t layer, clip, inner, square, after;

/* The pixel at (x, y) from the top-left; GL counts rows from the bottom. */
static void expect_pixel(int x, int y, wgf_color_t color, const char *what)
{
    unsigned char rgba[4] = {0, 0, 0, 0};
    glReadPixels(x, SIZE - 1 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    if (rgba[0] != wgf_color_get_red(color) || rgba[1] != wgf_color_get_green(color) ||
        rgba[2] != wgf_color_get_blue(color)) {
        printf("FAIL: %s: at %d, %d read %d %d %d, expected %d %d %d\n", what, x, y, rgba[0], rgba[1], rgba[2],
               wgf_color_get_red(color), wgf_color_get_green(color), wgf_color_get_blue(color));
        failures++;
    }
}

static void draw(void)
{
    wgf_gfx_priv_begin_frame();
    wgf_layer2d_draw(layer);
    wgf_gfx_priv_end_frame();
}

static int frames;

static void on_frame(void *user)
{
    (void)user;
    if (++frames < 2) return;
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();

    draw();
    expect_pixel(10, 10, WGF_COLOR_RED, "inside the clip, drawn");
    expect_pixel(30, 22, WGF_COLOR_RED, "its far corner, drawn");
    expect_pixel(4, 4, WGF_COLOR_DARKGRAY, "left of it and above, clipped");
    expect_pixel(34, 10, WGF_COLOR_DARKGRAY, "right of it, clipped");
    expect_pixel(10, 26, WGF_COLOR_DARKGRAY, "below it, clipped");
    expect_pixel(60, 60, WGF_COLOR_GREEN, "the sibling after it, unclipped");

    wgf_actor_set_parent(square, inner);
    draw();
    expect_pixel(26, 10, WGF_COLOR_RED, "nested: inside both, drawn");
    expect_pixel(18, 10, WGF_COLOR_DARKGRAY, "inside the outer alone, clipped");
    expect_pixel(36, 10, WGF_COLOR_DARKGRAY, "inside the inner alone, clipped");

    wgf_actor_set_visible(clip, false);
    draw();
    expect_pixel(26, 10, WGF_COLOR_RED, "hidden: still drawn inside both");
    expect_pixel(36, 10, WGF_COLOR_DARKGRAY, "and still clipped");
    exit(failures == 0 ? 0 : 1);
}

static void on_init(void *user)
{
    (void)user;
    wgf_app_enable_clips();
    layer = wgf_layer2d_create();
    clip = wgf_clip2d_create();
    wgf_clip2d_set_size(clip, 24, 16);
    wgf_actor_set_position(clip, 8, 8, 0);
    wgf_actor_set_parent(clip, layer);
    inner = wgf_clip2d_create();
    wgf_clip2d_set_size(inner, 24, 24);
    wgf_actor_set_position(inner, 16, 0, 0);
    wgf_actor_set_parent(inner, clip);
    square = wgf_shape2d_create();
    wgf_shape2d_set_rectangle(square, 200, 200); /* centered on the clip's origin: past the window */
    wgf_shape2d_set_color(square, WGF_COLOR_RED);
    wgf_actor_set_parent(square, clip);
    after = wgf_shape2d_create();
    wgf_shape2d_set_rectangle(after, 16, 16);
    wgf_shape2d_set_color(after, WGF_COLOR_GREEN);
    wgf_actor_set_position(after, 60, 60, 0);
    wgf_actor_set_parent(after, layer);
}

int main(void)
{
    wgf_window_set_size(SIZE, SIZE);
    wgf_render_set_clear_color(WGF_COLOR_DARKGRAY);
    wgf_app_run(on_init, NULL, on_frame, NULL, NULL);
    return 0;
}
