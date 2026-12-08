#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <GLES3/gl3.h>
#include <emscripten.h>

#include "render/wgf_gfx_render_priv.h"
#include "text/wgf_gfx_glyph_priv.h"
#include "wgf_app.h"
#include "wgf_window.h"
#include "wgf.h"
#include "wgf_handle.h"
#include "wgf_layer2d.h"
#include "wgf_color.h"
#include "wgf_draw.h"
#include "wgf_actor.h"
#include "wgf_render.h"
#include "wgf_font.h"
#include "wgf_text.h"

/* Text, in a browser (tools/run_in_browser.py), in the built-in font on a 64 by 64
 * WebGL2 layer: where glyphs light pixels and where they don't, a centered and a
 * right-aligned block landing on the right sides (an actor's, and immediate text aligned
 * the same way), wrapping producing more lines, and a
 * shape drawn after text retaining its exact color. Glyph shapes aren't compared:
 * only where ink is. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

/* A frame of the test's own: the runtime's, under way, is ended first (it didn't draw
 * anything), and the test reads its pixels as soon as it ends, before the browser
 * shows them. */
static void begin_frame(void)
{
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();
    wgf_gfx_priv_begin_frame();
}

/* Lit pixels in the rectangle from (x0, y0) to (x1, y1), excluded, top-left
 * origin: any channel above 64 on a black frame. */
static int lit(int x0, int y0, int x1, int y1)
{
    static unsigned char pixels[64 * 64 * 4];
    int x, y, count = 0;
    glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++) {
            const unsigned char *p = &pixels[((63 - y) * 64 + x) * 4];
            if (p[0] > 64 || p[1] > 64 || p[2] > 64) count++;
        }
    }
    return count;
}

/* The frame's pixels, into `out` (64 by 64, RGBA, bottom row first). */
static void read_frame(unsigned char *out)
{
    glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, out);
}

/* Whether `a` shifted `dx` pixels right is `b`, every pixel's red within one. */
static bool shifted(const unsigned char *a, const unsigned char *b, int dx)
{
    int x, y;
    for (y = 0; y < 64; y++) {
        for (x = 0; x < 64; x++) {
            const int from = x - dx;
            const int was = from >= 0 && from < 64 ? a[(y * 64 + from) * 4] : 0;
            if (abs(was - b[(y * 64 + x) * 4]) > 1) return false;
        }
    }
    return true;
}

static void begin(void)
{
    wgf_render_set_clear_color(WGF_COLOR_BLACK);
    begin_frame();
}

static void run_test(void)
{
    wgf_handle_t layer, centered, right, wrapped;
    int one_line, three_lines;


    /* immediate text at the top-left, and a shape after it */
    begin();
    wgf_draw_text(0, "MMM", 2, 2, 16, WGF_COLOR_WHITE);
    wgf_draw_rectangle(48, 48, 8, 8, wgf_color_make(10, 200, 30, 255));
    wgf_gfx_priv_end_frame();
    expect(lit(2, 2, 40, 22) > 40, "draw_text lights pixels where it is");
    expect(lit(0, 26, 44, 64) == 0, "and none below its line");
    {
        unsigned char rgba[4];
        glReadPixels(52, 63 - 52, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        expect(rgba[0] == 10 && rgba[1] == 200 && rgba[2] == 30, "a shape drawn after text retains its exact color");
    }

    /* each glyph's corner on a pixel: text a fraction of a pixel along lights the same
       pixels as at the nearest whole one, not ones sampled between two */
    {
        static unsigned char whole[64 * 64 * 4], less[64 * 64 * 4], more[64 * 64 * 4];
        begin();
        wgf_draw_text(0, "Hi", 10, 4, 16, WGF_COLOR_WHITE);
        wgf_gfx_priv_end_frame();
        read_frame(whole);
        begin();
        wgf_draw_text(0, "Hi", 10.4f, 4.3f, 16, WGF_COLOR_WHITE);
        wgf_gfx_priv_end_frame();
        read_frame(less);
        begin();
        wgf_draw_text(0, "Hi", 10.6f, 4, 16, WGF_COLOR_WHITE);
        wgf_gfx_priv_end_frame();
        read_frame(more);
        expect(shifted(whole, less, 0), "snapped: at 10.4, 4.3 the pixels at 10, 4");
        expect(shifted(whole, more, 1), "and at 10.6 the same pixels one to the right");
    }

    /* text actors: centered on x 32, then right-aligned to x 60 */
    layer = wgf_layer2d_create();
    centered = wgf_text_create(0);
    wgf_text_set_string(centered, "MMMM");
    wgf_text_set_align(centered, WGF_TEXT_HALIGN_CENTER, WGF_TEXT_VALIGN_MIDDLE);
    wgf_actor_set_position(centered, 32, 32, 0);
    wgf_actor_set_parent(centered, layer);
    begin();
    wgf_layer2d_draw(layer);
    wgf_gfx_priv_end_frame();
    {
        const int left = lit(0, 20, 32, 44), right_half = lit(32, 20, 64, 44);
        expect(left > 20 && right_half > 20, "centered: ink on both sides of its position");
        expect(left * 2 > right_half && right_half * 2 > left, "and about evenly");
        expect(lit(0, 0, 64, 18) == 0 && lit(0, 46, 64, 64) == 0,
               "middle: about its position, nothing far above or below");
    }
    wgf_actor_set_visible(centered, false);
    right = wgf_text_create(0);
    wgf_text_set_string(right, "MM");
    wgf_text_set_align(right, WGF_TEXT_HALIGN_RIGHT, WGF_TEXT_VALIGN_TOP);
    wgf_actor_set_position(right, 60, 2, 0);
    wgf_actor_set_parent(right, layer);
    begin();
    wgf_layer2d_draw(layer);
    wgf_gfx_priv_end_frame();
    expect(lit(40, 2, 61, 22) > 20, "right-aligned: ink just left of its position");
    expect(lit(0, 0, 36, 64) == 0 && lit(62, 0, 64, 64) == 0, "and none far left of it, or right of it");

    /* draw_text_aligned: the immediate text, aligned to its point as a text actor is */
    begin();
    wgf_draw_text_aligned(0, "MMM", 60, 2, 16, WGF_COLOR_WHITE, WGF_TEXT_HALIGN_RIGHT, WGF_TEXT_VALIGN_TOP);
    wgf_gfx_priv_end_frame();
    expect(lit(30, 2, 61, 22) > 20 && lit(0, 0, 24, 64) == 0 && lit(62, 0, 64, 64) == 0,
           "draw_text_aligned, right: ink just left of its point, none far left or right of it");

    /* wrapping: the same string, then wrapped narrow, produces more lines */
    wgf_actor_set_visible(right, false);
    wrapped = wgf_text_create(0);
    wgf_text_set_string(wrapped, "MM MM MM");
    wgf_actor_set_position(wrapped, 2, 2, 0);
    wgf_actor_set_parent(wrapped, layer);
    begin();
    wgf_layer2d_draw(layer);
    wgf_gfx_priv_end_frame();
    one_line = lit(0, 22, 64, 64);
    wgf_text_set_wrap_width(wrapped, 24);
    begin();
    wgf_layer2d_draw(layer);
    wgf_gfx_priv_end_frame();
    three_lines = lit(0, 22, 64, 64);
    expect(one_line == 0, "unwrapped: one line, nothing below it");
    expect(three_lines > 40, "wrapped: more lines below the first");

    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
    emscripten_force_exit(failures == 0 ? 0 : 1);
}

static void on_frame(void *user)
{
    static int frames, ready;
    (void)user;
    /* text is measured at once, and drawn once the browser has the built-in font's face, a few
       updates in: the test runs a frame after, when the glyphs made blank are forgotten */
    if (++frames < 2) return;
    expect(wgf_font_measure(0, "A", 16.0f).x > 0.0f, "text measured before its face is in");
    if (!wgf_gfx_priv_face_any_pending() || frames == 600) ready++;
    if (ready == 2) run_test(); /* exits */
}

/* The page's layer, 64 by 64, through app's runtime: the test runs in a frame. */
int main(void)
{
    wgf_app_run(NULL, NULL, on_frame, NULL, NULL);
    return 0;
}
