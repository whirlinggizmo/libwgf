#include <math.h>
#include <stdio.h>
#include <string.h>

#include "sokol_gfx.h" /* sokol_gl requires it first */
#include "util/sokol_gl.h"
#include "wgf_app.h"
#include "wgf_gamepad.h"
#include "wgf_input.h"
#include "wgf_log.h"
#include "wgf_platform_gamepad_priv.h"
#include "wgf_platform_priv.h"
#include "wgf_probe.h"
#include "wgf_resource.h"
#include "wgf_texture.h"
#include "wgf_ui.h"
#include "wgf_ui_priv.h"
#include "wgf_window.h"

/* The UI headless, frame by frame through the runtime, with events queued as the window
 * would deliver them and a test pad in place of the platform's: a menu laid out and
 * drawn; the pointer hovering, pressing, and releasing a button, which activates it and
 * gives it the focus, undrawn; the focus moved by arrow keys, Tab and Shift+Tab, and the
 * D-pad, wrapping, and a button activated by Enter and by the pad; the focus lost with
 * its button and given by the application; the captures; the layout setters and every
 * refusal; a progress bar; and the style. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static void push(sapp_event_type type, sapp_keycode key, uint32_t modifiers)
{
    sapp_event event;
    memset(&event, 0, sizeof(event));
    event.type = type;
    event.key_code = key;
    event.modifiers = modifiers;
    wgf_platform_priv_headless_push_event(&event);
}

static void tap(sapp_keycode key, uint32_t modifiers)
{
    push(SAPP_EVENTTYPE_KEY_DOWN, key, modifiers);
    push(SAPP_EVENTTYPE_KEY_UP, key, modifiers);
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

/* The center of what `id` was laid out as. */
static void center(const char *id, float *x, float *y)
{
    float left = 0, top = 0, width = 0, height = 0;
    expect(wgf_ui_priv_get_bounds(id, &left, &top, &width, &height), "laid out");
    *x = left + width * 0.5f;
    *y = top + height * 0.5f;
}

static wgf_platform_priv_gamepad_t pad;

static void press_pad(wgf_gamepad_button_t button, bool down)
{
    pad.buttons[button] = down;
    wgf_platform_priv_gamepad_set_test_pad(0, &pad);
}

/* The menu: a panel of a title and three buttons; which were activated, as letters. */
static char activated[8];
static bool with_play = true;

static void menu(void)
{
    int n = 0;
    expect(wgf_ui_begin(), "begun");
    expect(wgf_ui_begin_panel("menu"), "a panel");
    wgf_ui_label("ASTEROIDS", 48);
    if (with_play && wgf_ui_button("play", "Play")) activated[n++] = 'p';
    if (wgf_ui_button("options", "Options")) activated[n++] = 'o';
    if (wgf_ui_button("quit", "Quit")) activated[n++] = 'q';
    activated[n] = '\0';
    expect(wgf_ui_end_panel(), "the panel ended");
    expect(wgf_ui_end(), "ended");
}

static int frame_number;
static wgf_texture_t art; /* a part's, from case 16 */
static int plain;

static void on_init(void *user)
{
    (void)user;
    expect(!wgf_ui_begin(), "outside a frame: refused");
    memset(&pad, 0, sizeof(pad));
    pad.connected = true;
    snprintf(pad.name, sizeof(pad.name), "%s", "test pad");
    wgf_platform_priv_gamepad_set_test_pad(0, &pad);
}

static void on_frame(void *user)
{
    float x, y;
    (void)user;
    switch (frame_number++) {
    case 0: {
        const int before = sgl_num_vertices();
        menu();
        expect(sgl_num_vertices() > before, "drawn");
        expect(activated[0] == '\0' && wgf_ui_get_focus()[0] == '\0', "nothing activated, nothing focused");
        center("play", &x, &y);
        mouse(SAPP_EVENTTYPE_MOUSE_MOVE, x, y);
        break;
    }
    case 1:
        menu();
        expect(wgf_input_is_pointer_captured(), "over a button: the pointer is the UI's");
        center("play", &x, &y);
        mouse(SAPP_EVENTTYPE_MOUSE_DOWN, x, y);
        break;
    case 2:
        menu();
        expect(activated[0] == '\0', "pressed: not yet activated");
        expect(strcmp(wgf_ui_get_focus(), "play") == 0, "and focused");
        expect(wgf_input_is_keyboard_captured(), "a focus: the keyboard is the UI's");
        center("play", &x, &y);
        mouse(SAPP_EVENTTYPE_MOUSE_UP, x, y);
        break;
    case 3:
        menu();
        expect(strcmp(activated, "p") == 0, "released over it: activated");
        center("quit", &x, &y);
        mouse(SAPP_EVENTTYPE_MOUSE_DOWN, x, y);
        break;
    case 4:
        menu();
        mouse(SAPP_EVENTTYPE_MOUSE_MOVE, 2, 2); /* an up doesn't carry a position: moved first */
        mouse(SAPP_EVENTTYPE_MOUSE_UP, 2, 2);
        break;
    case 5:
        menu();
        expect(activated[0] == '\0', "released off it: not activated");
        expect(!wgf_input_is_pointer_captured(), "off the UI: the pointer is the game's");
        wgf_ui_set_focus("play");
        tap(SAPP_KEYCODE_DOWN, 0);
        break;
    case 6:
        menu();
        expect(strcmp(wgf_ui_get_focus(), "options") == 0, "Down: the next");
        expect(strcmp(wgf_probe_get_text("ui.focus"), "options") == 0, "published as the text probe ui.focus");
        tap(SAPP_KEYCODE_ENTER, 0);
        break;
    case 7:
        menu();
        expect(strcmp(activated, "o") == 0, "Enter: the focused one activated");
        tap(SAPP_KEYCODE_TAB, SAPP_MODIFIER_SHIFT);
        push(SAPP_EVENTTYPE_KEY_DOWN, SAPP_KEYCODE_LEFT_SHIFT, SAPP_MODIFIER_SHIFT);
        break;
    case 8:
        menu();
        expect(strcmp(wgf_ui_get_focus(), "play") == 0, "Shift+Tab: the one before");
        push(SAPP_EVENTTYPE_KEY_UP, SAPP_KEYCODE_LEFT_SHIFT, 0);
        tap(SAPP_KEYCODE_UP, 0);
        break;
    case 9:
        menu();
        expect(strcmp(wgf_ui_get_focus(), "quit") == 0, "Up from the first: the last");
        press_pad(WGF_GAMEPAD_BUTTON_DPAD_DOWN, true);
        break;
    case 10:
        menu();
        expect(strcmp(wgf_ui_get_focus(), "play") == 0, "the D-pad from the last: the first");
        press_pad(WGF_GAMEPAD_BUTTON_DPAD_DOWN, false);
        press_pad(WGF_GAMEPAD_BUTTON_SOUTH, true);
        break;
    case 11:
        menu();
        expect(strcmp(activated, "p") == 0, "the pad's south button: activated");
        press_pad(WGF_GAMEPAD_BUTTON_SOUTH, false);
        with_play = false;
        break;
    case 12:
        menu();
        expect(wgf_ui_get_focus()[0] == '\0', "its button gone: the focus with it");
        expect(!wgf_input_is_keyboard_captured(), "no focus: the keyboard is the game's");
        tap(SAPP_KEYCODE_TAB, 0);
        with_play = true;
        break;
    case 13:
        menu();
        expect(strcmp(wgf_ui_get_focus(), "play") == 0, "Tab with no focus: the first");
        center("menu", &x, &y);
        mouse(SAPP_EVENTTYPE_MOUSE_MOVE, x, y - 1000);
        mouse(SAPP_EVENTTYPE_MOUSE_MOVE, x, y);
        break;
    case 14:
        menu();
        expect(wgf_input_is_pointer_captured(), "over the panel: the pointer is the UI's");
        break;
    case 15:
        /* no UI this frame */
        break;
    case 16:
        expect(!wgf_input_is_pointer_captured() && !wgf_input_is_keyboard_captured(),
               "a frame with no UI let both go");

        /* the layout setters and the refusals */
        expect(!wgf_ui_label("outside", 0) && !wgf_ui_button("b", "B") && !wgf_ui_end() && !wgf_ui_end_box(),
               "outside a UI: refused");
        expect(wgf_ui_begin() && !wgf_ui_begin(), "a second begin refused");
        expect(!wgf_ui_set_gap(4), "the screen's layout isn't the application's");
        expect(wgf_ui_begin_box("row", WGF_UI_DIRECTION_ROW), "a row");
        expect(wgf_ui_set_width(WGF_UI_SIZING_FIXED, 300) && wgf_ui_set_height(WGF_UI_SIZING_PERCENT, 0.5f) &&
                   wgf_ui_set_padding(4, 2) && wgf_ui_set_gap(6) &&
                   wgf_ui_set_align(WGF_UI_ALIGN_END, WGF_UI_ALIGN_START) && wgf_ui_set_color(0x203040FFu),
               "its layout");
        expect(!wgf_ui_set_width(WGF_UI_SIZING_PERCENT, 2) && !wgf_ui_set_height((wgf_ui_sizing_t)9, 1) &&
                   !wgf_ui_set_padding(-1, 0) && !wgf_ui_set_align((wgf_ui_align_t)3, WGF_UI_ALIGN_START),
               "a sizing, value, or alignment that isn't one: refused");
        expect(wgf_ui_spacer(10) && wgf_ui_label("left", 0) && wgf_ui_spacer(0) && wgf_ui_label("right", 0),
               "a row's children");
        expect(!wgf_ui_set_gap(2), "after a child: refused");
        expect(!wgf_ui_label("", 0) && !wgf_ui_label(NULL, 0) && !wgf_ui_button("", "x") && !wgf_ui_spacer(-1),
               "no text, no id, or less than no room: refused");
        expect(!wgf_ui_end_panel() && wgf_ui_end_box(), "an end of the wrong kind refused, the right one taken");
        expect(!wgf_ui_end_box(), "nothing open: refused");
        expect(!wgf_ui_begin_box(NULL, (wgf_ui_direction_t)4), "a direction that isn't one: refused");
        wgf_ui_begin_box(NULL, WGF_UI_DIRECTION_COLUMN);
        wgf_log_set_level(WGF_LOG_LEVEL_FATAL); /* the unbalanced end logs, on purpose */
        expect(!wgf_ui_end(), "ended with a box open: closed, and false");
        wgf_log_set_level(WGF_LOG_LEVEL_INFO);
        {
            float bx, by, bw, bh;
            expect(wgf_ui_priv_get_bounds("row", &bx, &by, &bw, &bh) && bw == 300 && bh == 294,
                   "a fixed width; half the screen's height less the gap to its sibling");
        }

        /* a progress bar: the style's size, filled by its value, shown, not taken */
        expect(!wgf_ui_progress(0.5f), "a bar outside a UI: refused");
        {
            int empty, half, full, nan;
            float bx, by, bw, bh;
            expect(wgf_ui_set_style_value(WGF_UI_VALUE_BAR_WIDTH, 200) &&
                       wgf_ui_get_style_value(WGF_UI_VALUE_BAR_HEIGHT) == 12 &&
                       wgf_ui_set_style_color(WGF_UI_COLOR_BAR_FILL, 0x00FF00FFu) &&
                       wgf_ui_get_style_color(WGF_UI_COLOR_BAR_FILL) == 0x00FF00FFu,
                   "the bar's style");
            empty = sgl_num_vertices();
            expect(wgf_ui_begin() && wgf_ui_begin_box("bar", WGF_UI_DIRECTION_COLUMN) && wgf_ui_progress(0.0f) &&
                       wgf_ui_end_box() && wgf_ui_end(),
                   "an empty bar");
            empty = sgl_num_vertices() - empty;
            expect(wgf_ui_priv_get_bounds("bar", &bx, &by, &bw, &bh) && bw == 200 && bh == 12,
                   "the style's width and height");
            half = sgl_num_vertices();
            expect(wgf_ui_begin() && wgf_ui_progress(0.5f) && wgf_ui_end(), "half full");
            half = sgl_num_vertices() - half;
            full = sgl_num_vertices();
            expect(wgf_ui_begin() && wgf_ui_progress(7.0f) && wgf_ui_end(), "past full");
            full = sgl_num_vertices() - full;
            nan = sgl_num_vertices();
            expect(wgf_ui_begin() && wgf_ui_progress(NAN) && wgf_ui_end(), "NaN");
            nan = sgl_num_vertices() - nan;
            expect(empty > 0 && half > empty && full == half && nan == empty,
                   "its track, then a fill for a value (above 1 as 1, NaN as 0)");
            wgf_ui_reset_style();
        }

        /* the style */
        expect(wgf_ui_get_style_value(WGF_UI_VALUE_TEXT_SIZE) == 20 &&
                   wgf_ui_get_style_color(WGF_UI_COLOR_FOCUS) == 0xFFD040FFu && wgf_ui_get_style_font() == 0,
               "libwgf's style");
        expect(wgf_ui_set_style_value(WGF_UI_VALUE_TEXT_SIZE, 30) &&
                   wgf_ui_get_style_value(WGF_UI_VALUE_TEXT_SIZE) == 30 &&
                   wgf_ui_set_style_color(WGF_UI_COLOR_PANEL, 0x11223344u) &&
                   wgf_ui_get_style_color(WGF_UI_COLOR_PANEL) == 0x11223344u,
               "the game's");
        expect(!wgf_ui_set_style_value(WGF_UI_VALUE_GAP, -1) && !wgf_ui_set_style_value((wgf_ui_value_t)17, 1) &&
                   !wgf_ui_set_style_color((wgf_ui_color_t)-1, 0) && !wgf_ui_set_style_color((wgf_ui_color_t)15, 0) &&
                   wgf_ui_get_style_value((wgf_ui_value_t)17) == 0 &&
                   !wgf_ui_set_style_font(12345),
               "what isn't one: refused");
        wgf_ui_reset_style();
        expect(wgf_ui_get_style_value(WGF_UI_VALUE_TEXT_SIZE) == 20, "reset");

        expect(!wgf_ui_set_focus("0123456789012345678901234567890123456789012345678901234567890123") &&
                   wgf_ui_set_focus(NULL) && wgf_ui_get_focus()[0] == '\0',
               "a focus id of 64 bytes refused; none taken");

        /* a game's art in place of a part's color: made here, seen from the next frame */
        art = wgf_texture_create_blank(16, 16);
        plain = sgl_num_vertices();
        expect(wgf_ui_begin() && wgf_ui_begin_panel("skin") && wgf_ui_set_width(WGF_UI_SIZING_FIXED, 100) &&
                   wgf_ui_set_height(WGF_UI_SIZING_FIXED, 40) && wgf_ui_end_panel() && wgf_ui_end(),
               "a panel");
        plain = sgl_num_vertices() - plain;
        expect(wgf_ui_get_style_texture(WGF_UI_COLOR_PANEL) == 0 &&
                   wgf_ui_set_style_texture(WGF_UI_COLOR_PANEL, art, 4, 4, 4, 4) &&
                   wgf_ui_get_style_texture(WGF_UI_COLOR_PANEL) == art,
               "a panel's art set");
        break;
    case 17: {
        int skinned = sgl_num_vertices();
        expect(wgf_ui_begin() && wgf_ui_begin_panel("skin") && wgf_ui_set_width(WGF_UI_SIZING_FIXED, 100) &&
                   wgf_ui_set_height(WGF_UI_SIZING_FIXED, 40) && wgf_ui_end_panel() && wgf_ui_end(),
               "a panel of art");
        skinned = sgl_num_vertices() - skinned;
        expect(plain > 0 && skinned > 0 && skinned != plain, "drawn from its art, nine-sliced, not its color");
        expect(!wgf_ui_set_style_texture(WGF_UI_COLOR_TEXT, art, 0, 0, 0, 0) &&
                   !wgf_ui_set_style_texture(WGF_UI_COLOR_FOCUS, art, 0, 0, 0, 0) &&
                   !wgf_ui_set_style_texture(WGF_UI_COLOR_BUTTON, 12345, 0, 0, 0, 0) &&
                   !wgf_ui_set_style_texture(WGF_UI_COLOR_BUTTON, art, -1, 0, 0, 0) &&
                   !wgf_ui_set_style_texture(WGF_UI_COLOR_BUTTON, art, 0, NAN, 0, 0) &&
                   wgf_ui_get_style_texture(WGF_UI_COLOR_TEXT) == 0,
               "text, the focus line, a handle that isn't a texture, a bad border: refused");
        expect(wgf_ui_set_style_texture(WGF_UI_COLOR_BUTTON, art, 2, 2, 2, 2) && wgf_resource_release(art) &&
                   wgf_resource_get_status(art) != WGF_RESOURCE_STATUS_NONE,
               "the style retains its own reference");
        break;
    }
    case 18: { /* the art let go in a frame that didn't draw any of it */
        wgf_ui_reset_style();
        expect(wgf_ui_get_style_texture(WGF_UI_COLOR_PANEL) == 0 &&
                   wgf_ui_get_style_texture(WGF_UI_COLOR_BUTTON) == 0 &&
                   wgf_resource_get_status(art) == WGF_RESOURCE_STATUS_NONE,
               "reset: the art let go");
        /* code that crashed partway through its UI (a host recovering from a crash in
           reloaded code): begun, a box open, never ended */
        expect(wgf_ui_begin() && wgf_ui_begin_box("abandoned", WGF_UI_DIRECTION_ROW),
               "a UI begun and a box opened, never ended");
        break;
    }
    case 19: /* the frame's end dropped it, logged: the next frame's UI is whole */
        expect(wgf_ui_begin() && wgf_ui_label("after", 0) && wgf_ui_end(),
               "after a UI left unended, the next frame's begins and ends balanced");
        { /* a view of a texture for a picture: half of a strip of two square icons */
            const wgf_texture_t strip = wgf_texture_create_blank(32, 16);
            const wgf_texture_t icon = wgf_texture_create_view(strip, 16, 0, 16, 16);
            wgf_vec4_t whole, viewed, whole_icon, viewed_icon, tile;
            int drawn;
            wgf_ui_set_style_value(WGF_UI_VALUE_BUTTON_WIDTH, 0); /* buttons as wide as what they show */
            expect(wgf_ui_begin() && wgf_ui_begin_box("whole", WGF_UI_DIRECTION_ROW) && wgf_ui_image(strip, 0, 0) &&
                       wgf_ui_end_box() && wgf_ui_begin_box("viewed", WGF_UI_DIRECTION_ROW) &&
                       wgf_ui_image(icon, 0, 0) && wgf_ui_end_box() && !wgf_ui_icon_button("whole icon", strip, "Go") &&
                       !wgf_ui_icon_button("viewed icon", icon, "Go") && !wgf_ui_tile("tile", icon, "Gun") &&
                       wgf_ui_end(),
                   "a view as an image, an icon button's icon, and a tile's picture");
            whole = wgf_ui_get_bounds("whole");
            viewed = wgf_ui_get_bounds("viewed");
            whole_icon = wgf_ui_get_bounds("whole icon");
            viewed_icon = wgf_ui_get_bounds("viewed icon");
            tile = wgf_ui_get_bounds("tile");
            expect(whole.z - viewed.z == 16.0f && whole.w == viewed.w, "an image the view's size, not its texture's");
            expect(whole_icon.z - viewed_icon.z == wgf_ui_get_style_value(WGF_UI_VALUE_TEXT_SIZE),
                   "an icon as wide as the view's shape keeps: half the strip's");
            expect(tile.z == wgf_ui_get_style_value(WGF_UI_VALUE_TILE_SIZE), "a tile laid out with it");
            drawn = sgl_num_vertices();
            expect(wgf_ui_begin() && wgf_ui_image(icon, 20, 20) && wgf_ui_end(), "a view drawn");
            expect(sgl_num_vertices() > drawn, "its quad");
            wgf_ui_reset_style();
            wgf_resource_release(icon);
            wgf_resource_release(strip);
        }
        { /* a phone's notch and corners: the root in the safe area, its modal's panel centered in it */
            wgf_vec4_t box, panel;
            wgf_platform_priv_headless_set_safe_insets(40, 10, 20, 30);
            expect(wgf_ui_begin() && wgf_ui_begin_box("all", WGF_UI_DIRECTION_COLUMN) &&
                       wgf_ui_set_width(WGF_UI_SIZING_GROW, 0) && wgf_ui_set_height(WGF_UI_SIZING_GROW, 0) &&
                       wgf_ui_end_box() && wgf_ui_begin_modal("quit") && wgf_ui_label("Quit?", 0) &&
                       wgf_ui_end_modal() && wgf_ui_end(),
                   "a box filling the root, and a modal");
            box = wgf_ui_get_bounds("all");
            expect(box.x == 30.0f && box.y == 40.0f && box.z == 800.0f - 30.0f - 10.0f &&
                       box.w == 600.0f - 40.0f - 20.0f,
                   "the root is the safe area");
            panel = wgf_ui_get_bounds("quit");
            expect(fabsf(panel.x + panel.z * 0.5f - (30.0f + 760.0f * 0.5f)) < 0.5f &&
                       fabsf(panel.y + panel.w * 0.5f - (40.0f + 540.0f * 0.5f)) < 0.5f,
                   "a modal's panel centered in the safe area");
            wgf_platform_priv_headless_set_safe_insets(0, 0, 0, 0);
            expect(wgf_ui_begin() && wgf_ui_begin_box("all", WGF_UI_DIRECTION_COLUMN) &&
                       wgf_ui_set_width(WGF_UI_SIZING_GROW, 0) && wgf_ui_end_box() && wgf_ui_end(),
                   "the insets gone");
            box = wgf_ui_get_bounds("all");
            expect(box.x == 0.0f && box.z == 800.0f, "the root the whole screen again");
        }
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
    expect(frame_number >= 19, "every frame ran");
    return failures == 0 ? 0 : 1;
}
