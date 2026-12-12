#include <math.h>
#include <stdio.h>
#include <string.h>

#include "wgf_app.h"
#include "wgf_log.h"
#include "wgf_platform_priv.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_texture.h"
#include "wgf_ui.h"
#include "wgf_window.h"

/* A UI in and over the world, headless, frame by frame through the runtime: a box placed at
 * a point, by the point of it given; a render target's own UI, laid out at its size, its
 * button pressed by the pointer given it while the screen's UI, in the same frame, isn't;
 * the screen's button pressed while a target's UI shares its frame; a target's UI with no
 * pointer given answering none; its focus its own; nine more targets' UIs, a gone one's
 * slot taken by the next; and every refusal. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static void mouse(sapp_event_type type, float x, float y)
{
    sapp_event event;
    memset(&event, 0, sizeof(event));
    event.type = type;
    event.mouse_button = SAPP_MOUSEBUTTON_LEFT;
    event.mouse_x = x;
    event.mouse_y = y;
    wgf_platform_priv_headless_push_event(&event);
}

static void click_at(float x, float y)
{
    mouse(SAPP_EVENTTYPE_MOUSE_MOVE, x, y);
    mouse(SAPP_EVENTTYPE_MOUSE_DOWN, x, y);
    mouse(SAPP_EVENTTYPE_MOUSE_UP, x, y);
}

static wgf_texture_t panel, others[8], plain, plain_target;
static int frame_number;
static wgf_vec4_t panel_button; /* where the panel's button was laid out, in its pixels */

/* The screen's UI: a name tag placed over a head at (100, 50), its bottom middle there. */
static bool screen_ui(void)
{
    bool pressed;
    expect(wgf_ui_begin(), "the screen's UI begun");
    wgf_ui_begin_box("tag", WGF_UI_DIRECTION_COLUMN);
    expect(wgf_ui_set_position(100.0f, 50.0f, WGF_UI_ALIGN_CENTER, WGF_UI_ALIGN_END), "placed at a point");
    pressed = wgf_ui_button("hud", "Hud");
    wgf_ui_end_box();
    expect(wgf_ui_end(), "the screen's UI ended");
    return pressed;
}

/* The panel's UI, in its target: its button, where it was laid out the frame before. */
static bool panel_ui(void)
{
    bool pressed;
    expect(wgf_ui_begin_target(panel), "the panel's UI begun");
    wgf_ui_begin_panel("terminal");
    pressed = wgf_ui_button("open", "Open the door");
    wgf_ui_end_panel();
    panel_button = wgf_ui_get_bounds("open"); /* its own layout's: the frame before */
    expect(wgf_ui_end(), "the panel's UI ended");
    return pressed;
}

static void on_init(void *user)
{
    int i;
    (void)user;
    panel = wgf_texture_create_target(256, 128);
    plain = wgf_texture_create_blank(16, 16);
    for (i = 0; i < 8; i++) others[i] = wgf_texture_create_target(8, 8);
    plain_target = wgf_texture_create_target(8, 8);
}

static void on_frame(void *user)
{
    wgf_vec4_t tag;
    (void)user;
    switch (frame_number++) {
    case 0:
        expect(panel != 0, "a target made");
        wgf_log_set_level(WGF_LOG_LEVEL_FATAL); /* each logs, on purpose */
        expect(!wgf_ui_set_position(0, 0, WGF_UI_ALIGN_START, WGF_UI_ALIGN_START), "no UI begun: refused");
        expect(!wgf_ui_begin_target(plain), "a texture that isn't a target: refused");
        expect(wgf_render_begin_target(panel), "a target begun");
        expect(!wgf_ui_begin_target(panel), "a target's UI inside a target: refused");
        wgf_render_end_target();
        expect(!wgf_ui_set_pointer(NAN, 0.0f) && !wgf_ui_set_pointer(0.0f, INFINITY), "a pointer not finite: refused");
        expect(wgf_ui_begin(), "begun");
        expect(!wgf_ui_begin_target(panel), "a UI begun: refused");
        expect(!wgf_ui_set_position(0, 0, WGF_UI_ALIGN_START, WGF_UI_ALIGN_START), "no box open: refused");
        wgf_ui_begin_box("b", WGF_UI_DIRECTION_ROW);
        expect(!wgf_ui_set_position(0, 0, (wgf_ui_align_t)3, WGF_UI_ALIGN_START) &&
                   !wgf_ui_set_position(0, 0, WGF_UI_ALIGN_START, (wgf_ui_align_t)-1) &&
                   !wgf_ui_set_position(NAN, 0, WGF_UI_ALIGN_START, WGF_UI_ALIGN_START),
               "an alignment that isn't one, or a place not finite: refused");
        wgf_ui_label("x", 0);
        expect(!wgf_ui_set_position(0, 0, WGF_UI_ALIGN_START, WGF_UI_ALIGN_START), "after its first child: refused");
        wgf_ui_end_box();
        wgf_ui_end();
        wgf_log_set_level(WGF_LOG_LEVEL_INFO);
        break;
    case 1:
        screen_ui();
        tag = wgf_ui_get_bounds("tag");
        expect(tag.z > 0 && fabsf(tag.x + tag.z * 0.5f - 100.0f) < 0.5f && fabsf(tag.y + tag.w - 50.0f) < 0.5f,
               "the tag's bottom middle on its point");
        panel_ui();
        expect(wgf_ui_get_bounds("open").z == 0, "the panel's layout its own: not the screen's");
        expect(wgf_ui_get_bounds("tag").z > 0, "the screen's layout back once it ends");
        break;
    case 2:
        expect(!screen_ui(), "nothing pressed yet");
        expect(!panel_ui(), "nor the panel");
        expect(panel_button.z > 0 && panel_button.x + panel_button.z <= 256.0f &&
                   panel_button.y + panel_button.w <= 128.0f,
               "the panel's button laid out in its target's pixels");
        click_at(400.0f, 300.0f); /* off the tag: the panel's pointer is the game's */
        break;
    case 3:
        expect(!screen_ui(), "the screen's UI: nothing under the mouse");
        expect(wgf_ui_set_pointer(panel_button.x + panel_button.z * 0.5f, panel_button.y + panel_button.w * 0.5f),
               "the pointer given");
        expect(panel_ui(), "the panel's button pressed through the pointer given");
        expect(strcmp(wgf_ui_get_focus(), "") == 0, "the screen's focus untouched by the panel's");
        tag = wgf_ui_get_bounds("tag");
        click_at(tag.x + tag.z * 0.5f, tag.y + tag.w * 0.5f);
        break;
    case 4:
        expect(!panel_ui(), "no pointer given: the panel's button not pressed");
        expect(screen_ui(), "the screen's button pressed, the panel's UI before it in the frame");
        break;
    case 5: {
        int i;
        for (i = 0; i < 8; i++) {
            expect(wgf_ui_begin_target(others[i]) && wgf_ui_end(), "another target's UI: no limit to them");
        }
        screen_ui();
        break;
    }
    case 6:
        wgf_resource_release(others[0]); /* not drawn into this frame */
        expect(wgf_ui_begin_target(plain_target) && wgf_ui_end(), "one target gone: its UI's place another's");
        screen_ui();
        wgf_app_quit();
        break;
    default: break;
    }
}

int main(void)
{
    wgf_window_set_size(800, 600);
    wgf_app_start(on_init, NULL, on_frame, NULL, NULL);
    while (wgf_app_step()) {
    }
    expect(frame_number >= 7, "every frame ran");
    return failures == 0 ? 0 : 1;
}
