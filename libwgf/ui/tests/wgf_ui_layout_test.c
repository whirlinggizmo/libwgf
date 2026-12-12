#include <stdio.h>
#include <string.h>

#include "sokol_gfx.h" /* sokol_gl requires it first */
#include "util/sokol_gl.h"
#include "wgf_app.h"
#include "wgf_color.h"
#include "wgf_log.h"
#include "wgf_texture.h"
#include "wgf_ui.h"
#include "wgf_ui_priv.h"
#include "wgf_window.h"

/* The UI's layout, which starts small and grows, headless, frame by frame: a UI of a few boxes
 * contained in its first 128 elements; one of 300 outgrows it, isn't drawn that frame, and doesn't log an
 * error; the next frame's layout fits it, drawn whole, a scroll area in it scrolled where it
 * was; text of more words than Clay's cache contains grows that too; a render target's own UI
 * starts small, apart from the screen's. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static int frame_number, boxes = 4, words;
static wgf_texture_t target;

/* The UI: a scroll area of 20 boxes, then `boxes` more, then a label of `words` words, each
 * its own; the vertices drawn. */
static int ui_frame(void)
{
    const int before = sgl_num_vertices();
    static char text[8192];
    int i, at = 0;
    expect(wgf_ui_begin(), "begun");
    if (wgf_ui_begin_scroll("area", 200, 100)) {
        for (i = 0; i < 20; i++) {
            char id[16];
            snprintf(id, sizeof(id), "row%d", i);
            wgf_ui_begin_box(id, WGF_UI_DIRECTION_ROW);
            wgf_ui_set_height(WGF_UI_SIZING_FIXED, 20);
            wgf_ui_set_width(WGF_UI_SIZING_FIXED, 150);
            wgf_ui_set_color(WGF_COLOR_GRAY);
            wgf_ui_end_box();
        }
        wgf_ui_end_scroll();
    }
    for (i = 0; i < boxes; i++) {
        char id[16];
        snprintf(id, sizeof(id), "box%d", i);
        wgf_ui_begin_box(id, WGF_UI_DIRECTION_ROW);
        wgf_ui_set_color(WGF_COLOR_BLUE);
        wgf_ui_spacer(2);
        wgf_ui_end_box();
    }
    for (i = 0; i < words && at < (int)sizeof(text) - 16; i++) {
        at += snprintf(text + at, sizeof(text) - (size_t)at, "w%d ", i);
    }
    if (words > 0) wgf_ui_label(text, 0);
    expect(wgf_ui_end(), "ended");
    return sgl_num_vertices() - before;
}

static bool errors_logged(void)
{
    int i;
    for (i = 0; i < wgf_log_get_history_count(); i++) {
        if (wgf_log_get_history_level(i) >= WGF_LOG_LEVEL_ERROR) return true;
    }
    return false;
}

static void on_init(void *user)
{
    (void)user;
    target = wgf_texture_create_target(64, 64);
    wgf_log_set_history(256);
}

static void on_frame(void *user)
{
    int elements = 0, held_words = 0;
    (void)user;
    switch (frame_number++) {
    case 0:
        expect(ui_frame() > 0, "a small UI drawn");
        wgf_ui_priv_get_layout_size(&elements, &held_words);
        expect(elements == 128 && held_words == 512, "its layout as small as it starts");
        expect(wgf_ui_set_scroll("area", 0, 150), "the area scrolled");
        expect(wgf_ui_get_scroll("area").y > 100.0f, "held to its content, there is room");
        break;
    case 1:
        expect(ui_frame() > 0 && wgf_ui_get_scroll("area").y > 100.0f, "drawn, its area scrolled");
        boxes = 300;
        break;
    case 2:
        wgf_log_clear_history();
        expect(ui_frame() == 0, "300 boxes outgrow it: that frame not drawn");
        expect(!errors_logged(), "and nothing logged as an error");
        break;
    case 3:
        expect(ui_frame() > 0, "the next frame drawn");
        wgf_ui_priv_get_layout_size(&elements, &held_words);
        expect(elements >= 330 && held_words >= elements * 4, "its layout grown to fit, its words with it");
        expect(wgf_ui_get_bounds("box299").z > 0.0f && wgf_ui_get_bounds("row19").w > 0.0f, "every box laid out");
        expect(wgf_ui_get_scroll("area").y > 100.0f, "the area scrolled where it was");
        words = elements * 4 + 200; /* more words than its cache contains */
        break;
    case 4:
        wgf_log_clear_history();
        ui_frame();
        expect(!errors_logged(), "a cache of words outgrown: nothing logged as an error");
        break;
    case 5: {
        int before_words = 0, after = 0;
        wgf_ui_priv_get_layout_size(&elements, &before_words);
        expect(ui_frame() > 0, "drawn once its cache grows");
        wgf_ui_priv_get_layout_size(&elements, &after);
        expect(after >= before_words, "its words retained");
        expect(wgf_ui_begin_target(target), "a target's UI");
        wgf_ui_priv_get_layout_size(&elements, &held_words);
        expect(elements == 128, "a target's layout small, apart from the screen's");
        wgf_ui_label("panel", 0);
        expect(wgf_ui_end(), "ended");
        wgf_app_quit();
        break;
    }
    default: break;
    }
}

int main(void)
{
    wgf_window_set_size(800, 600);
    wgf_app_start(on_init, NULL, on_frame, NULL, NULL);
    while (wgf_app_step()) {
    }
    expect(frame_number >= 6, "every frame ran");
    return failures == 0 ? 0 : 1;
}
