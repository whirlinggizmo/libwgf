#include <stdio.h>
#include <stdlib.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include "wgf_web_canvas.h"
#define finish emscripten_force_exit
#else
#define finish exit
#endif

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_color.h"
#include "wgf_draw.h"
#include "wgf_image.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_sprite.h"
#include "wgf_layer2d.h"
#include "wgf_texture.h"
#include "wgf_window.h"

/* A view (wgf_texture_create_view) drawn shows its region alone: a texture red on its left
 * half and green on its right, its right half a view, drawn into a render target four ways
 * (a texture drawn, a 2D sprite, a nine-slice as the UI's art draws, a texture tiled) and
 * read back, each green, none of the red beside it. Sampled nearest, so a texel of the
 * left half isn't blended in. The halves are left and right, so a target drawn flipped (in a
 * window, tools/run_in_xvfb.py) reads the same. wgf_gfx_texture_view_web_test is this file
 * on WebGL2. */

#define WIDTH 64
#define HEIGHT 16

static int failures, frames;
static wgf_texture_t target, strip, half;
static wgf_actor_t layer;
static wgf_texture_read_t read;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static void expect_green(int x, const char *what)
{
    const unsigned char *rgba = wgf_texture_read_get_data(read) + ((size_t)(HEIGHT / 2) * WIDTH + (size_t)x) * 4u;
    if (rgba[0] > 2 || rgba[1] < 253 || rgba[2] > 2) {
        printf("FAIL: %s: at %d read %d %d %d, expected green\n", what, x, rgba[0], rgba[1], rgba[2]);
        failures++;
    }
}

static void on_frame(void *user)
{
    (void)user;
    frames++;
    if (frames == 2) { /* the first frame's drawing may wait on the window */
        wgf_render_begin_target(target);
        wgf_layer2d_draw(layer); /* the sprite, at 16 */
        wgf_draw_texture(half, 0, 0, 16, 16, WGF_COLOR_WHITE);
        wgf_draw_texture_nine_slice(half, 0, 0, 0, 0, 0.5f, 0.5f, 0.5f, 0.5f, 32, 0, 16, 16, WGF_COLOR_WHITE);
        wgf_draw_texture_tiled(half, 0, 0, 0, 0, 48, 0, 16, 16, 2.0f, WGF_COLOR_WHITE);
        wgf_render_end_target();
        read = wgf_texture_read(target);
    } else if (frames == 3) {
        expect(wgf_texture_read_get_status(read) == WGF_TEXTURE_READ_STATUS_DONE, "the target read");
        if (wgf_texture_read_get_data(read) != NULL) {
            int x;
            for (x = 1; x < WIDTH; x += 2) {
                expect_green(x, x < 16   ? "drawn"
                                : x < 32 ? "a sprite"
                                : x < 48 ? "a nine-slice"
                                         : "tiled");
            }
        }
        wgf_texture_read_destroy(read);
        finish(failures == 0 ? 0 : 1);
    }
}

static void init(void *user)
{
    const wgf_image_t image = wgf_image_create_color(4, 4, 0xFF0000FFu);
    wgf_actor_t sprite;
    int x, y;
    (void)user;
    for (y = 0; y < 4; y++) {
        for (x = 2; x < 4; x++) wgf_image_set_pixel(image, x, y, 0x00FF00FFu);
    }
    target = wgf_texture_create_target(WIDTH, HEIGHT);
    strip = wgf_texture_create_from_image(image);
    wgf_resource_release(image);
    expect(wgf_texture_set_sampling(strip, WGF_TEXTURE_WRAP_CLAMP, WGF_TEXTURE_WRAP_CLAMP, WGF_TEXTURE_FILTER_NEAREST),
           "sampled nearest");
    half = wgf_texture_create_view(strip, 2, 0, 2, 4);
    expect(half != 0 && wgf_texture_get_filter(half) == WGF_TEXTURE_FILTER_NEAREST, "a view, its texture's filter");
    layer = wgf_layer2d_create();
    sprite = wgf_sprite_create(half);
    wgf_sprite_set_pivot(sprite, 0, 0);
    wgf_sprite_set_size(sprite, 16, 16);
    wgf_actor_set_position(sprite, 16, 0, 0);
    wgf_actor_set_parent(sprite, layer);
}

int main(void)
{
    wgf_window_set_size(64, 32);
#ifdef __EMSCRIPTEN__
    web_canvas_set_size(64, 32); /* the page sizes the canvas */
#endif
    wgf_app_run(init, NULL, on_frame, NULL, NULL);
    return 0;
}
