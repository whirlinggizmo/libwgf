#include <math.h>
#include <stdio.h>
#include <string.h>

#include "wgf_core_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_platform_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "jetbrains_mono_ascii.h"
#include "text/wgf_gfx_font_priv.h"
#include "sokol_gfx.h" /* sokol_gl requires it first */
#include "util/sokol_gl.h"
#include "wgf.h"
#include "wgf_asset.h"
#include "wgf_resource.h"
#include "wgf_fs.h"
#include "wgf_handle.h"
#include "wgf_time.h"
#include "wgf_layer2d.h"
#include "wgf_layer3d.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_draw.h"
#include "wgf_font.h"
#include "wgf_presentation.h"
#include "wgf_actor.h"
#include "wgf_text.h"

/* Fonts and text on sokol's dummy backend (a headless build): the built-in font,
 * loading, failure falling back, the default, parking, layout, the text actor, and
 * what is recorded. Pixels: wgf_gfx_text_web_test. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

/* A frame at a size and DPI scale: the headless window's, as the runtime begins one. */
static void begin_frame(int width, int height, float dpi_scale)
{
    wgf_platform_priv_set_size(width, height);
    wgf_platform_priv_headless_set_dpi_scale(dpi_scale);
    wgf_gfx_priv_begin_frame();
}

/* A worker decodes it: wait on time, not on a count of updates. */
static void settle_font(wgf_handle_t font)
{
    const double start = wgf_time_get_seconds();
    while (wgf_resource_get_status(font) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - start < 30.0)
        wgf_core_priv_update();
}

/* Update until `font` has loaded again (wgf_asset_reload). */
static void settle_reload(wgf_handle_t font)
{
    const double start = wgf_time_get_seconds();
    while (wgf_core_priv_resource_is_reloading(font) && wgf_time_get_seconds() - start < 30.0) wgf_core_priv_update();
}

static void write_file(const char *path, const unsigned char *data, int size)
{
    const wgf_handle_t task = wgf_fs_write(path, data, size);
    int i;
    for (i = 0; i < 1000 && wgf_fs_task_get_status(task) == WGF_FS_TASK_STATUS_PENDING; i++) wgf_core_priv_update();
    wgf_fs_task_destroy(task);
}

int main(void)
{
    wgf_handle_t font, broken, again, text;
    wgf_vec2_t one, two, loaded;
    char source[32] = "hello";

    wgf_core_priv_init();
    wgf_asset_enable_reload(); /* what wgf serve does, to load its files again */
    expect(wgf_font_measure(0, "x", 16).x == 0, "measuring doesn't work before setup");
    expect(wgf_gfx_priv_start(), "setup");

    /* the built-in font, with no file */
    one = wgf_font_measure(0, "Hello", 16);
    two = wgf_font_measure(0, "Hello\nWorld!", 16);
    expect(one.x > 0 && one.y > 0, "the built-in font measures");
    expect(fabsf(two.y - 2 * one.y) < 0.01f && two.x > one.x, "two lines: twice as tall, as wide as the widest");
    expect(wgf_font_measure(0, "Hello", 32).x > one.x * 1.9f, "twice the size, about twice as wide");
    expect(wgf_font_get_default() == 0, "the default is the built-in font");

    /* layout, as wgrender's */
    {
        const wgf_vec2_t word = wgf_font_measure(0, "abcdefghijkl", 16);
        float left, top, width, height;
        expect(wgf_font_measure(0, "", 16).x == 0 && wgf_font_measure(0, "", 16).y == 0, "empty text is 0 by 0");
        expect(wgf_font_measure(0, " ", 16).x > 0, "a line retains its spaces: a space measures its advance");
        {
            const wgf_vec2_t plain = wgf_font_measure(0, "Hello\nWorld", 16);
            wgf_vec2_t spaced;
            wgf_draw_set_text_spacing(2, 10);
            spaced = wgf_font_measure(0, "Hello\nWorld", 16);
            expect(fabsf(spaced.x - (plain.x + 8)) < 0.5f && fabsf(spaced.y - (plain.y + 20)) < 0.5f,
                   "spaced: two pixels wider a gap between letters (four in Hello), ten deeper a line");
            expect(wgf_draw_get_text_spacing().x == 2 && wgf_draw_get_text_spacing().y == 10, "the spacing read back");
            wgf_draw_set_text_spacing(NAN, 0);
            expect(wgf_draw_get_text_spacing().x == 0 &&
                       fabsf(wgf_font_measure(0, "Hello\nWorld", 16).x - plain.x) < 0.01f,
                   "back to none (a number that isn't: 0)");
        }
        expect(wgf_font_measure(0, "Hello", 0).x == one.x && wgf_font_measure(0, "Hello", -2).x == one.x,
               "a size of 0 or less is the default size, 16");
        expect(wgf_gfx_priv_font_block_bounds(0, "Hello\tWorld", 16, one.x + 1, WGF_TEXT_HALIGN_LEFT,
                                              WGF_TEXT_VALIGN_TOP, &left, &top, &width, &height) &&
                   fabsf(height - 2 * one.y) < 0.01f,
               "tabs wrap as spaces do");
        expect(wgf_gfx_priv_font_block_bounds(0, "Hi", 16, 200, WGF_TEXT_HALIGN_CENTER, WGF_TEXT_VALIGN_MIDDLE, &left,
                                              &top, &width, &height) &&
                   width == 200 && left == -100 && top == -height * 0.5f,
               "a wrapped block is its wrap width wide, aligned by it");
        expect(wgf_gfx_priv_font_block_bounds(0, "abcdefghijkl", 16, 10, WGF_TEXT_HALIGN_RIGHT, WGF_TEXT_VALIGN_TOP,
                                              &left, &top, &width, &height) &&
                   fabsf(width - word.x) < 0.01f && fabsf(left + word.x) < 0.01f,
               "a word wider than the wrap width widens the block");
        expect(!wgf_gfx_priv_font_block_bounds(0, "", 16, 0, WGF_TEXT_HALIGN_LEFT, WGF_TEXT_VALIGN_TOP, &left, &top,
                                               &width, &height),
               "empty text doesn't have a block");
        /* a dense display: laid out at twice the pixels, as it is drawn there (fontstash
           rounds advances at the size it rasterizes, so this isn't one's width) */
        {
            const wgf_vec2_t twice = wgf_font_measure(0, "Hello", 32);
            begin_frame(64, 64, 2.0f);
            expect(wgf_font_measure(0, "Hello", 16).x == twice.x / 2 &&
                       wgf_font_measure(0, "Hello", 16).y == twice.y / 2,
                   "measured at the density it is drawn, in logical pixels");
        }
        wgf_gfx_priv_end_frame();
        /* a design scaled up to the window: rasterized at the presentation's scale, so a
           larger window isn't the design's glyphs magnified; stepped to a whole pixel of
           the glyphs' size; and held to 512 pixels a glyph, past which it is magnified */
        {
            wgf_vec2_t twice, stepped, most;
            int frame;
            for (frame = 0; frame < 3; frame++) { /* a 512-pixel glyph grows the atlas, at a frame's end, twice */
                begin_frame(64, 64, 1.0f);           /* measured at one pixel a pixel */
                most = wgf_font_measure(0, "Hello", 512);
                wgf_gfx_priv_end_frame();
            }
            begin_frame(64, 64, 1.0f);
            twice = wgf_font_measure(0, "Hello", 32);
            stepped = wgf_font_measure(0, "Hello", 37);
            wgf_gfx_priv_end_frame();
            wgf_presentation_set(WGF_PRESENTATION_MODE_FIT, 100, 100);
            begin_frame(200, 200, 1.0f);
            expect(wgf_font_measure(0, "Hello", 16).x == twice.x / 2, "under FIT at twice: drawn at twice");
            wgf_gfx_priv_end_frame();
            begin_frame(230, 230, 1.0f);
            expect(fabsf(wgf_font_measure(0, "Hello", 16).x - stepped.x * 16.0f / 37.0f) < 0.001f,
                   "at 2.3 times: 16 pixels drawn at 37, 36.8 to the nearest whole pixel");
            expect(fabsf(wgf_font_measure(0, "Hello", 400).x - most.x * 400.0f / 512.0f) < 0.01f,
                   "a glyph past 512 pixels: drawn at 512, magnified");
            wgf_gfx_priv_end_frame();
            wgf_presentation_set(WGF_PRESENTATION_MODE_NONE, 0, 0);
        }
        begin_frame(64, 64, 1.0f); /* back to one pixel a pixel */
        wgf_gfx_priv_end_frame();
    }

    /* a font from a file */
    write_file("text_test/mono.ttf", jetbrains_mono_ascii_ttf, (int)sizeof(jetbrains_mono_ascii_ttf));
    write_file("text_test/broken.ttf", (const unsigned char *)"not a font", 10);
    write_file("text_test/cut.ttf", jetbrains_mono_ascii_ttf, 300); /* a real font's start, cut short */
    font = wgf_font_create("text_test/mono.ttf");
    broken = wgf_font_create("text_test/broken.ttf");
    expect(wgf_resource_get_status(font) == WGF_RESOURCE_STATUS_PENDING, "pending at once");
    settle_font(font);
    settle_font(broken);
    expect(wgf_resource_get_status(font) == WGF_RESOURCE_STATUS_READY, "loaded");
    expect(wgf_resource_get_status(broken) == WGF_RESOURCE_STATUS_FAILED, "a file that isn't a font fails");
    expect(strcmp(wgf_resource_get_path(font), "text_test/mono.ttf") == 0 &&
               strcmp(wgf_resource_get_path(0), "") == 0 &&
               strcmp(wgf_resource_get_path(12345), "") == 0,
           "its path; none for the default font, or what isn't a font");
    {
        const wgf_handle_t cut = wgf_font_create("text_test/cut.ttf");
        settle_font(cut);
        expect(wgf_resource_get_status(cut) == WGF_RESOURCE_STATUS_FAILED,
               "a font cut short fails, without being read past");
        wgf_resource_release(cut);
    }
    loaded = wgf_font_measure(font, "Hello", 16);
    expect(fabsf(loaded.x - one.x) < 0.01f, "the same typeface measures the same");
    expect(fabsf(wgf_font_measure(broken, "Hello", 16).x - one.x) < 0.01f, "a failed font draws as the default");
    expect(wgf_font_create("text_test\\mono.ttf") == font, "one font per file");
    wgf_resource_release(font);

    /* the default retains its reference */
    expect(wgf_font_set_default(font) && wgf_font_get_default() == font, "a default of our own");
    expect(!wgf_font_set_default(12345), "a default that isn't a font is refused");
    wgf_resource_release(font); /* ours */
    expect(wgf_resource_get_status(font) == WGF_RESOURCE_STATUS_READY, "the default retains it");
    expect(wgf_font_set_default(0) && wgf_resource_get_status(font) == WGF_RESOURCE_STATUS_NONE,
           "back to the built-in font: the last reference gone");
    again = wgf_font_create("text_test/mono.ttf");
    expect(wgf_resource_get_status(again) == WGF_RESOURCE_STATUS_READY,
           "a font released earlier comes back ready at once");

    /* loaded again in place: another typeface under the same handle, then a broken file kept,
       then the first again */
    {
        static unsigned char other[512 * 1024];
        const unsigned atlas = wgf_gfx_priv_font_atlas_version(), reloads = wgf_gfx_priv_font_reloads();
        FILE *file = fopen(WGF_TEST_ASSETS "/fonts/Komika/KOMIKAH_.ttf", "rb");
        const int size = file != NULL ? (int)fread(other, 1, sizeof(other), file) : 0;
        wgf_vec2_t changed;
        if (file != NULL) fclose(file);
        expect(size > 0 && size < (int)sizeof(other), "the examples' other font read");
        write_file("text_test/mono.ttf", other, size);
        expect(wgf_asset_can_reload("text_test/mono.ttf") && wgf_asset_reload("text_test/mono.ttf") == 1,
               "a font loads again");
        settle_reload(again);
        changed = wgf_font_measure(again, "Hello", 16);
        expect(wgf_resource_get_status(again) == WGF_RESOURCE_STATUS_READY && fabsf(changed.x - one.x) > 0.5f,
               "in place: the same handle, measuring as the new typeface");
        expect(wgf_gfx_priv_font_atlas_version() != atlas && wgf_gfx_priv_font_reloads() == reloads + 1,
               "what laid text out in it is notified");
        begin_frame(64, 64, 1.0f);
        wgf_draw_text(again, "Hello", 0, 0, 16, WGF_COLOR_WHITE);
        expect(sgl_num_vertices() == 5 * 6, "and drawn in it");
        wgf_gfx_priv_end_frame();
        write_file("text_test/mono.ttf", (const unsigned char *)"not a font", 10);
        expect(wgf_asset_reload("text_test/mono.ttf") == 1, "a broken file, loading again");
        settle_reload(again);
        expect(wgf_resource_get_status(again) == WGF_RESOURCE_STATUS_READY &&
                   wgf_font_measure(again, "Hello", 16).x == changed.x,
               "what it had is retained");
        write_file("text_test/mono.ttf", jetbrains_mono_ascii_ttf, (int)sizeof(jetbrains_mono_ascii_ttf));
        expect(wgf_asset_reload("text_test/mono.ttf") == 1, "the first file again");
        settle_reload(again);
        expect(fabsf(wgf_font_measure(again, "Hello", 16).x - one.x) < 0.01f, "measures as it did");
    }

    /* the text actor */
    text = wgf_text_create(again);
    expect(wgf_actor_get_kind(text) == WGF_ACTOR_KIND_TEXT && wgf_text_get_font(text) == again, "a text actor");
    expect(wgf_text_create(12345) == 0, "a text actor in something that isn't a font is refused");
    expect(strcmp(wgf_text_get_string(text), "") == 0 && wgf_text_get_font_size(text) == 16 &&
               wgf_text_get_color(text) == WGF_COLOR_WHITE && wgf_text_get_wrap_width(text) == 0 &&
               wgf_text_get_halign(text) == WGF_TEXT_HALIGN_LEFT && wgf_text_get_valign(text) == WGF_TEXT_VALIGN_TOP,
           "defaults");
    expect(wgf_text_set_string(text, source), "a string");
    strcpy(source, "changed");
    expect(strcmp(wgf_text_get_string(text), "hello") == 0, "copied, not retained");
    expect(wgf_text_set_font_size(text, 24) && wgf_text_get_font_size(text) == 24, "a font size");
    expect(wgf_text_set_font_size(text, -3) && wgf_text_get_font_size(text) == 16, "0 or less unsets it: 16");
    wgf_text_set_font_size(text, 24);
    expect(wgf_text_set_color(text, WGF_COLOR_RED) && wgf_text_get_color(text) == WGF_COLOR_RED, "a color");
    expect(wgf_text_set_wrap_width(text, 100) && wgf_text_get_wrap_width(text) == 100, "a wrap width");
    expect(wgf_text_get_spacing(text).x == 0 && wgf_text_set_spacing(text, 1.5f, -2) &&
               wgf_text_get_spacing(text).x == 1.5f && wgf_text_get_spacing(text).y == -2 &&
               !wgf_text_set_spacing(text, INFINITY, 0) && !wgf_text_set_spacing(12345, 0, 0),
           "a text actor's own spacing; numbers that aren't, or not a text: refused");
    expect(wgf_text_get_outline_width(text) == 0 && wgf_text_get_outline_color(text) == WGF_COLOR_BLACK &&
               wgf_text_set_outline_width(text, 2) && wgf_text_set_outline_color(text, WGF_COLOR_RED) &&
               wgf_text_get_outline_width(text) == 2 && wgf_text_get_outline_color(text) == WGF_COLOR_RED &&
               !wgf_text_set_outline_width(text, -1) && !wgf_text_set_outline_width(text, NAN) &&
               !wgf_text_set_outline_color(12345, 0),
           "an outline: none, then set; a width below 0, or not a number: refused");
    expect(wgf_text_get_shadow_offset(text).x == 0 && wgf_text_get_shadow_color(text) == WGF_COLOR_BLACK &&
               wgf_text_set_shadow_offset(text, 1, 3) && wgf_text_set_shadow_color(text, WGF_COLOR_BLUE) &&
               wgf_text_get_shadow_offset(text).x == 1 && wgf_text_get_shadow_offset(text).y == 3 &&
               wgf_text_get_shadow_color(text) == WGF_COLOR_BLUE && !wgf_text_set_shadow_offset(text, INFINITY, 0) &&
               !wgf_text_set_shadow_color(12345, 0),
           "a shadow: none, then set; an offset that isn't finite: refused");
    expect(!wgf_text_set_wrap_width(text, -1), "a negative wrap width is refused");
    expect(wgf_text_set_align(text, WGF_TEXT_HALIGN_CENTER, WGF_TEXT_VALIGN_BOTTOM) &&
               wgf_text_get_halign(text) == WGF_TEXT_HALIGN_CENTER &&
               wgf_text_get_valign(text) == WGF_TEXT_VALIGN_BOTTOM,
           "an alignment");
    expect(!wgf_text_set_align(text, (wgf_text_halign_t)7, WGF_TEXT_VALIGN_TOP), "an alignment that isn't one");
    expect(!wgf_text_set_font(text, 12345) && wgf_text_set_font(text, 0) && wgf_text_get_font(text) == 0,
           "fonts: refused, then the default");
    expect(wgf_resource_get_status(again) == WGF_RESOURCE_STATUS_READY, "still ours");
    expect(wgf_text_set_font(text, again), "and back");

    /* what is recorded */
    { /* texts one after another share a draw, each at its own place, size, color, and turn */
        const wgf_handle_t layer = wgf_layer2d_create();
        int i, commands, vertices;
        for (i = 0; i < 3; i++) {
            const wgf_handle_t label = wgf_text_create(0);
            wgf_text_set_string(label, "turned");
            wgf_actor_set_position(label, 20.0f * (float)i, 30.0f, 0.0f);
            wgf_actor_set_rotation(label, 0.0f, 0.0f, 0.5f * (float)i);
            wgf_actor_set_parent(label, layer);
        }
        begin_frame(640, 480, 1.0f);
        for (i = 0; i < 50; i++) wgf_draw_rectangle((float)i, 0, 4, 4, WGF_COLOR_RED);
        commands = sgl_num_commands();
        vertices = sgl_num_vertices();
        for (i = 0; i < 50; i++) {
            wgf_draw_text_aligned(0, "label", (float)i, (float)i, 10.0f + (float)(i % 3),
                                  i % 2 ? WGF_COLOR_RED : WGF_COLOR_BLUE, WGF_TEXT_HALIGN_CENTER,
                                  WGF_TEXT_VALIGN_MIDDLE);
        }
        expect(sgl_num_commands() == commands + 1, "50 labels: one draw");
        wgf_layer2d_draw(layer);
        expect(sgl_num_commands() == commands + 2, "a layer's three texts, turned: one draw");
        expect(sgl_num_vertices() - vertices == (50 * 5 + 3 * 6) * 6, "every glyph of each recorded");
        wgf_draw_rectangle(0, 0, 4, 4, WGF_COLOR_RED);
        expect(sgl_num_commands() == commands + 3, "a rectangle after them: another");
        wgf_gfx_priv_end_frame();
        wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
    }
    {
        const wgf_handle_t layer = wgf_layer2d_create(), empty = wgf_text_create(0);
        int before, after_text, after_empty;
        wgf_actor_set_parent(text, layer);
        wgf_actor_set_parent(empty, layer);
        wgf_draw_text(0, "outside", 0, 0, 16, WGF_COLOR_WHITE); /* outside a frame */
        begin_frame(64, 64, 1.0f);
        expect(sgl_num_vertices() == 0, "text outside a frame doesn't record anything");
        wgf_draw_text(0, "Hi", 0, 0, 16, WGF_COLOR_WHITE);
        expect(sgl_num_vertices() > 0, "draw_text records glyphs");
        before = sgl_num_vertices();
        wgf_actor_set_visible(empty, true);
        wgf_actor_set_visible(text, false);
        wgf_layer2d_draw(layer);
        after_empty = sgl_num_vertices();
        wgf_actor_set_visible(text, true);
        wgf_layer2d_draw(layer);
        after_text = sgl_num_vertices();
        wgf_gfx_priv_end_frame();
        expect(after_empty == before, "an empty or hidden text actor doesn't draw anything");
        expect(after_text > after_empty, "a text actor on a 2D layer draws its string");
        wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
    }
    { /* on a 3D layer: libwgt's, a block facing as it is told, each in a side layer of its own */
        const wgf_actor_t world = wgf_layer3d_create(), camera = wgf_camera3d_create();
        const wgf_actor_t sign = wgf_text_create(0), other = wgf_text_create(0);
        int alone, both, culled;
        wgf_actor_set_position(camera, 0, 0, 20);
        wgf_actor_set_parent(camera, world);
        wgf_layer3d_set_camera(world, camera);
        wgf_actor_set_parent(sign, world);
        expect(wgf_text_get_font_size(sign) == 1, "unset on a 3D layer: one unit a line");
        expect(wgf_text_get_facing(sign) == WGF_SPRITE_FACING_CAMERA &&
                   wgf_text_set_facing(sign, WGF_SPRITE_FACING_CAMERA_FIXED_Y) &&
                   wgf_text_get_facing(sign) == WGF_SPRITE_FACING_CAMERA_FIXED_Y &&
                   !wgf_text_set_facing(sign, (wgf_sprite_facing_t)4) &&
                   !wgf_text_set_facing(camera, WGF_SPRITE_FACING_FREE),
               "a facing: the camera by default, one that isn't refused");
        expect(wgf_text_get_depth_offset(sign) == 0 && wgf_text_set_depth_offset(sign, 0.05f) &&
                   wgf_text_get_depth_offset(sign) == 0.05f && !wgf_text_set_depth_offset(sign, NAN) &&
                   !wgf_text_set_depth_offset(camera, 1) && wgf_text_set_depth_offset(sign, 0),
               "a depth offset: none by default, one that isn't finite refused");
        begin_frame(320, 240, 1.0f);
        wgf_layer3d_draw(world);
        expect(sgl_num_vertices() == 0, "no string: nothing");
        wgf_gfx_priv_end_frame();
        wgf_text_set_string(sign, "START");
        wgf_text_set_align(sign, WGF_TEXT_HALIGN_CENTER, WGF_TEXT_VALIGN_MIDDLE);
        begin_frame(320, 240, 1.0f);
        wgf_layer3d_draw(world);
        alone = sgl_num_vertices();
        wgf_gfx_priv_end_frame();
        expect(alone == 5 * 6, "its glyphs, a quad each");
        wgf_text_set_string(other, "GO");
        wgf_actor_set_position(other, 0, 2, -5);
        wgf_actor_set_parent(other, world);
        begin_frame(320, 240, 1.0f);
        wgf_layer3d_draw(world);
        both = sgl_num_vertices();
        wgf_gfx_priv_end_frame();
        expect(both == 7 * 6, "two texts, both drawn");
        wgf_actor_set_position(other, 0, 0, 40); /* behind the camera */
        begin_frame(320, 240, 1.0f);
        wgf_layer3d_draw(world);
        culled = sgl_num_vertices();
        wgf_gfx_priv_end_frame();
        expect(culled == alone, "one behind the camera: culled");
        wgf_actor_destroy(world, WGF_ACTOR_DESTROY_CHILDREN);
    }
    wgf_resource_release(again);
    expect(wgf_resource_get_status(again) == WGF_RESOURCE_STATUS_NONE, "the text actor's reference went with it");
    wgf_resource_release(broken);

    wgf_gfx_priv_stop();
    {
        const wgf_handle_t task = wgf_fs_rmdir("text_test");
        int i;
        for (i = 0; i < 1000 && wgf_fs_task_get_status(task) == WGF_FS_TASK_STATUS_PENDING; i++) wgf_core_priv_update();
        wgf_fs_task_destroy(task);
    }
    wgf_core_priv_shutdown();
    return failures == 0 ? 0 : 1;
}
