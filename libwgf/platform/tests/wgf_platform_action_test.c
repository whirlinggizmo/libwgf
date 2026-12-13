#include <math.h>
#include <stdio.h>
#include <string.h>

#include "wgf_action.h"
#include "wgf_platform_gamepad_priv.h"
#include "wgf_platform_input_priv.h"
#include "wgf_platform_priv.h"
#include "wgf_mouse.h"
#include "wgf_touch.h"

/* Input actions, headless, with keys and touches as the window's events and a test pad:
 * binding and its refusals, a key, a pair of keys as an axis, a pad axis either side and
 * one side past a threshold, a trigger, a pad button on any pad, a touch region, the
 * furthest binding winning, pressed and released per frame and per tick, a tap within a
 * frame, clearing, and the bindings listed as text. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static int near(float a, float b)
{
    return fabsf(a - b) < 1e-4f;
}

static void key(sapp_event_type type, sapp_keycode code)
{
    sapp_event event;
    memset(&event, 0, sizeof(event));
    event.type = type;
    event.key_code = code;
    wgf_platform_priv_input_handle_event(&event, 1.0f);
}

/* Finger `which` (the window system's id) touching down, moving, or lifting. */
static void finger_n(int which, sapp_event_type type, float x, float y)
{
    sapp_event event;
    memset(&event, 0, sizeof(event));
    event.type = type;
    event.num_touches = 1;
    event.touches[0].identifier = (uintptr_t)which;
    event.touches[0].pos_x = x;
    event.touches[0].pos_y = y;
    event.touches[0].changed = true;
    wgf_platform_priv_input_handle_event(&event, 1.0f);
}

static void finger(sapp_event_type type, float x, float y)
{
    finger_n(7, type, x, y);
}

/* A frame ended (a tick ran in it), as the loop ends one, and the pads read for the next. */
static void next_frame(void)
{
    wgf_platform_priv_input_end_tick();
    wgf_platform_priv_input_end_frame();
    wgf_platform_priv_gamepad_end_tick();
    wgf_platform_priv_gamepad_end_frame();
    wgf_platform_priv_gamepad_begin_frame();
}

static void binding(void)
{
    expect(wgf_action_bind_key("fire", WGF_KEY_SPACE) && wgf_action_bind_pad_button("fire", WGF_GAMEPAD_BUTTON_SOUTH),
           "a key and a button bound");
    expect(!wgf_action_bind_key("", WGF_KEY_SPACE) && !wgf_action_bind_key(NULL, WGF_KEY_SPACE) &&
               !wgf_action_bind_key("0123456789012345678901234567890123", WGF_KEY_SPACE) &&
               !wgf_action_bind_key("fire", (wgf_keyboard_key_t)5) &&
               !wgf_action_bind_pad_button("fire", (wgf_gamepad_button_t)40) &&
               !wgf_action_bind_pad_axis("steer", WGF_GAMEPAD_AXIS_LEFT_X, 2, 0.1f) &&
               !wgf_action_bind_pad_axis("steer", WGF_GAMEPAD_AXIS_LEFT_X, 0, 1.5f) &&
               !wgf_action_bind_touch("fire", 0, 0, 0, 10),
           "a name, key, button, direction, threshold, or region that isn't one: refused");
    expect(wgf_action_get_count() == 1 && strcmp(wgf_action_get_name(0), "fire") == 0 &&
               strcmp(wgf_action_get_name(1), "") == 0,
           "one action made, the refused ones not");
}

static void keys_and_axes(void)
{
    wgf_platform_priv_gamepad_t pad;
    wgf_action_bind_keys("steer", WGF_KEY_LEFT, WGF_KEY_RIGHT);
    wgf_action_bind_pad_axis("steer", WGF_GAMEPAD_AXIS_LEFT_X, 0, 0.0f);
    wgf_action_bind_pad_axis("left", WGF_GAMEPAD_AXIS_LEFT_X, -1, 0.4f);
    wgf_action_bind_pad_axis("throttle", WGF_GAMEPAD_AXIS_RIGHT_TRIGGER, 1, 0.0f);
    wgf_platform_priv_input_set_context(WGF_PLATFORM_PRIV_INPUT_FRAME);
    expect(near(wgf_action_get_axis("steer"), 0) && !wgf_action_is_down("steer"), "at rest");
    key(SAPP_EVENTTYPE_KEY_DOWN, SAPP_KEYCODE_LEFT);
    expect(near(wgf_action_get_axis("steer"), -1) && near(wgf_action_get_value("steer"), 1) &&
               wgf_action_is_pressed("steer"),
           "the pair's first key: -1, pressed");
    next_frame();
    expect(wgf_action_get_state("steer") == WGF_INPUT_STATE_DOWN, "held the next frame");
    key(SAPP_EVENTTYPE_KEY_DOWN, SAPP_KEYCODE_RIGHT);
    expect(near(wgf_action_get_axis("steer"), 0), "both keys: 0");
    key(SAPP_EVENTTYPE_KEY_UP, SAPP_KEYCODE_LEFT);
    key(SAPP_EVENTTYPE_KEY_UP, SAPP_KEYCODE_RIGHT);
    next_frame();
    expect(wgf_action_is_released("steer"), "let go: released");
    next_frame();
    expect(wgf_action_get_state("steer") == WGF_INPUT_STATE_UP, "then up");

    memset(&pad, 0, sizeof(pad));
    pad.connected = true;
    pad.axes[WGF_GAMEPAD_AXIS_LEFT_X] = -0.6f;
    pad.axes[WGF_GAMEPAD_AXIS_RIGHT_TRIGGER] = 0.25f;
    wgf_platform_priv_gamepad_set_test_pad(2, &pad); /* any pad, not only pad 0 */
    next_frame();
    expect(wgf_action_get_axis("steer") < -0.4f && wgf_action_get_axis("steer") > -0.6f,
           "a stick, past its dead zone, on pad 2");
    expect(wgf_action_is_down("left") && wgf_action_get_axis("left") > 0.4f,
           "one side of an axis, read 0 to 1, down past its threshold");
    expect(near(wgf_action_get_value("throttle"), 0.25f) && !wgf_action_is_down("throttle"), "a trigger, a quarter");
    key(SAPP_EVENTTYPE_KEY_DOWN, SAPP_KEYCODE_RIGHT);
    expect(near(wgf_action_get_axis("steer"), 1), "the binding pushed furthest wins");
    key(SAPP_EVENTTYPE_KEY_UP, SAPP_KEYCODE_RIGHT);
    pad.axes[WGF_GAMEPAD_AXIS_LEFT_X] = 0.3f;
    wgf_platform_priv_gamepad_set_test_pad(2, &pad);
    next_frame();
    expect(wgf_action_is_released("left") && near(wgf_action_get_axis("left"), 0), "the other side: none, released");
    wgf_platform_priv_gamepad_set_test_pad(2, NULL);
    next_frame();
}

static void buttons_taps_and_ticks(void)
{
    wgf_platform_priv_gamepad_t pad;
    memset(&pad, 0, sizeof(pad));
    pad.connected = true;
    pad.buttons[WGF_GAMEPAD_BUTTON_SOUTH] = true;
    wgf_platform_priv_gamepad_set_test_pad(1, &pad);
    next_frame();
    expect(wgf_action_is_pressed("fire"), "a pad button");
    wgf_platform_priv_gamepad_set_test_pad(1, NULL);
    next_frame();
    next_frame();

    expect(wgf_action_bind_pad_buttons("dpad", WGF_GAMEPAD_BUTTON_DPAD_LEFT, WGF_GAMEPAD_BUTTON_DPAD_RIGHT) &&
               !wgf_action_bind_pad_buttons("dpad", WGF_GAMEPAD_BUTTON_DPAD_LEFT, (wgf_gamepad_button_t)40) &&
               strcmp(wgf_action_get_binding_text("dpad", 0), "D-pad left / D-pad right") == 0,
           "a pair of pad buttons, bound and named");
    memset(&pad, 0, sizeof(pad));
    pad.connected = true;
    pad.buttons[WGF_GAMEPAD_BUTTON_DPAD_LEFT] = true;
    wgf_platform_priv_gamepad_set_test_pad(3, &pad);
    next_frame();
    expect(wgf_action_get_axis("dpad") == -1.0f && wgf_action_is_pressed("dpad"), "its first: -1, a press");
    pad.buttons[WGF_GAMEPAD_BUTTON_DPAD_RIGHT] = true;
    wgf_platform_priv_gamepad_set_test_pad(3, &pad);
    next_frame();
    expect(wgf_action_get_axis("dpad") == 0.0f, "both: 0");
    pad.buttons[WGF_GAMEPAD_BUTTON_DPAD_LEFT] = false;
    wgf_platform_priv_gamepad_set_test_pad(3, &pad);
    next_frame();
    expect(wgf_action_get_axis("dpad") == 1.0f, "its second: 1");
    wgf_platform_priv_gamepad_set_test_pad(3, NULL);
    next_frame();

    key(SAPP_EVENTTYPE_KEY_DOWN, SAPP_KEYCODE_SPACE);
    key(SAPP_EVENTTYPE_KEY_UP, SAPP_KEYCODE_SPACE);
    expect(wgf_action_is_pressed("fire"), "a tap within a frame is still a press");
    next_frame();
    expect(!wgf_action_is_pressed("fire"), "seen once");

    key(SAPP_EVENTTYPE_KEY_DOWN, SAPP_KEYCODE_SPACE);
    wgf_platform_priv_input_set_context(WGF_PLATFORM_PRIV_INPUT_TICK);
    expect(wgf_action_is_pressed("fire"), "pressed in the tick");
    wgf_platform_priv_input_end_tick();
    expect(wgf_action_get_state("fire") == WGF_INPUT_STATE_DOWN, "held at the next tick");
    wgf_platform_priv_input_set_context(WGF_PLATFORM_PRIV_INPUT_FRAME);
    expect(wgf_action_is_pressed("fire"), "and still pressed in the frame: each reader its own edges");
    key(SAPP_EVENTTYPE_KEY_UP, SAPP_KEYCODE_SPACE);
    next_frame();
}

static void touch(void)
{
    expect(wgf_action_bind_touch("jump", 600, 400, 200, 200), "a touch region");
    finger(SAPP_EVENTTYPE_TOUCHES_BEGAN, 100, 100);
    expect(!wgf_action_is_down("jump"), "a finger elsewhere");
    finger(SAPP_EVENTTYPE_TOUCHES_ENDED, 100, 100);
    next_frame();
    finger(SAPP_EVENTTYPE_TOUCHES_BEGAN, 700, 500);
    expect(wgf_action_is_pressed("jump"), "a finger in it: pressed");
    finger(SAPP_EVENTTYPE_TOUCHES_ENDED, 700, 500);
    next_frame();
    next_frame();
    expect(!wgf_action_is_down("jump"), "lifted");
}

/* An on-screen stick: created where a finger lands in its region, its pull read as two axes, held
 * within its circle, ended when the finger lifts. */
static void stick(void)
{
    wgf_vec2_t at;
    expect(wgf_action_bind_touch_stick("walk_x", "walk_y", 0, 300, 400, 300, 50), "a stick on the left half's bottom");
    expect(!wgf_action_bind_touch_stick("a", "a", 0, 0, 10, 10, 5) &&
               !wgf_action_bind_touch_stick("b", "c", 0, 0, 10, 10, 0),
           "two actions alike, or no radius: refused");
    finger(SAPP_EVENTTYPE_TOUCHES_BEGAN, 100, 400);
    expect(wgf_action_is_stick_held("walk_x") && wgf_action_get_axis("walk_x") == 0.0f,
           "a finger lands: a stick, at rest");
    at = wgf_action_get_stick_origin("walk_x");
    expect(at.x == 100.0f && at.y == 400.0f, "where it landed");
    finger(SAPP_EVENTTYPE_TOUCHES_MOVED, 125, 400);
    expect(fabsf(wgf_action_get_axis("walk_x") - 0.5f) < 1e-4f && wgf_action_get_axis("walk_y") == 0.0f,
           "pulled right half its radius: 0.5 across");
    finger(SAPP_EVENTTYPE_TOUCHES_MOVED, 100, 300);
    expect(fabsf(wgf_action_get_axis("walk_y") - 1.0f) < 1e-4f && wgf_action_is_down("walk_y"),
           "pulled far up: held to 1 up, down");
    at = wgf_action_get_stick_knob("walk_x");
    expect(fabsf(at.y - 350.0f) < 1e-3f, "its knob at the circle's edge");
    finger(SAPP_EVENTTYPE_TOUCHES_ENDED, 100, 300);
    next_frame();
    expect(!wgf_action_is_stick_held("walk_x") && wgf_action_get_axis("walk_y") == 0.0f, "lifted: gone");
    finger(SAPP_EVENTTYPE_TOUCHES_BEGAN, 600, 100);
    expect(!wgf_action_is_stick_held("walk_x"), "a finger outside its region: none");
    finger(SAPP_EVENTTYPE_TOUCHES_ENDED, 600, 100);
    next_frame();
    expect(strcmp(wgf_action_get_binding_text("walk_y", 0), "Touch stick Y") == 0, "named");
}

/* A stick bound again as the screen changes (Wardens' on a phone: fullscreen, the address
 * bar, a turn): cleared and bound many times over, it is still one stick, read as its axes,
 * not a fifth refused while the knob found the first; a finger holding it through a rebind
 * keeps it. */
static void stick_rebound(void)
{
    int i;
    bool bound = true;
    for (i = 0; i < 10; i++) {
        wgf_action_clear("run_x");
        wgf_action_clear("run_y");
        bound = bound && wgf_action_bind_touch_stick("run_x", "run_y", 400, 300, 400, 300, 50);
    }
    expect(bound, "bound again ten times, each taking its own place back");
    finger(SAPP_EVENTTYPE_TOUCHES_BEGAN, 500, 400);
    expect(wgf_action_is_stick_held("run_x"), "a finger lands: the stick");
    finger(SAPP_EVENTTYPE_TOUCHES_MOVED, 525, 400);
    expect(fabsf(wgf_action_get_axis("run_x") - 0.5f) < 1e-4f, "its pull read as its axis");
    wgf_action_clear("run_x");
    wgf_action_clear("run_y");
    expect(!wgf_action_is_stick_held("run_x") && wgf_action_get_axis("run_x") == 0.0f, "cleared: gone");
    expect(wgf_action_bind_touch_stick("run_x", "run_y", 400, 280, 400, 320, 50), "bound again, the region moved");
    expect(wgf_action_is_stick_held("run_x") && fabsf(wgf_action_get_axis("run_x") - 0.5f) < 1e-4f,
           "the finger holding it kept it");
    finger(SAPP_EVENTTYPE_TOUCHES_ENDED, 525, 400);
    next_frame();
    wgf_action_clear("run_x");
    wgf_action_clear("run_y");
    expect(wgf_action_bind_touch_stick("s1x", "s1y", 0, 0, 10, 10, 5) &&
               wgf_action_bind_touch_stick("s2x", "s2y", 0, 0, 10, 10, 5) &&
               wgf_action_bind_touch_stick("s3x", "s3y", 0, 0, 10, 10, 5) &&
               !wgf_action_bind_touch_stick("s4x", "s4y", 0, 0, 10, 10, 5),
           "with walk's still bound, three more and no fifth");
    expect(!wgf_action_is_down("s4x") && wgf_action_get_binding_count("s4x") == 0, "the refused one left unbound");
}

/* A UI's widget, for the stick: a box at the top left. */
static bool ui_box(float x, float y)
{
    return x < 100.0f && y < 100.0f;
}

/* A stick over the whole screen with a button and a UI's widget on it (Wardens' pause and
 * switch, which took two sticks around them): a finger landing on either is theirs, not the
 * stick's; the stick's finger isn't listed, isn't the mouse, and doesn't press the button it
 * slides over. */
static void stick_over_buttons(void)
{
    const char *rebound[] = {"s1x", "s1y", "s2x", "s2y", "s3x", "s3y"};
    int i;
    for (i = 0; i < 6; i++) wgf_action_clear(rebound[i]); /* stick_rebound's, for a place */
    expect(wgf_action_bind_touch_stick("all_x", "all_y", 0, 0, 800, 600, 50) &&
               wgf_action_bind_touch("pause", 700, 0, 100, 100),
           "a stick over everything, a button in its corner");
    wgf_platform_priv_input_set_ui_hit(0, ui_box);
    finger_n(1, SAPP_EVENTTYPE_TOUCHES_BEGAN, 750, 50);
    expect(wgf_action_is_pressed("pause") && !wgf_action_is_stick_held("all_x"), "on the button: the button's");
    finger_n(1, SAPP_EVENTTYPE_TOUCHES_ENDED, 750, 50);
    next_frame();
    finger_n(1, SAPP_EVENTTYPE_TOUCHES_BEGAN, 50, 50);
    expect(!wgf_action_is_stick_held("all_x") && wgf_touch_get_count() == 1 &&
               wgf_mouse_is_down(WGF_MOUSE_BUTTON_LEFT),
           "on the UI's widget: free, listed, the mouse");
    finger_n(1, SAPP_EVENTTYPE_TOUCHES_ENDED, 50, 50);
    next_frame();
    next_frame();
    finger_n(2, SAPP_EVENTTYPE_TOUCHES_BEGAN, 400, 400);
    expect(wgf_action_is_stick_held("all_x") && wgf_touch_get_count() == 0 &&
               !wgf_mouse_is_down(WGF_MOUSE_BUTTON_LEFT),
           "elsewhere: the stick's, not listed, not the mouse");
    finger_n(2, SAPP_EVENTTYPE_TOUCHES_MOVED, 750, 50);
    expect(!wgf_action_is_down("pause") && fabsf(wgf_action_get_axis("all_x") - 0.707f) < 1e-2f,
           "slid over the button: pulled, the button not pressed");
    finger_n(3, SAPP_EVENTTYPE_TOUCHES_BEGAN, 200, 200);
    expect(wgf_touch_get_count() == 1 && wgf_mouse_is_down(WGF_MOUSE_BUTTON_LEFT),
           "a second finger while the stick is held: the mouse, as a first would be");
    finger_n(3, SAPP_EVENTTYPE_TOUCHES_ENDED, 200, 200);
    finger_n(2, SAPP_EVENTTYPE_TOUCHES_ENDED, 750, 50);
    next_frame();
    expect(!wgf_action_is_stick_held("all_x"), "lifted: gone");
    wgf_platform_priv_input_set_ui_hit(0, NULL);
    wgf_action_clear("all_x");
    wgf_action_clear("all_y");
    wgf_action_clear("pause");
}

static void listing(void)
{
    expect(wgf_action_get_binding_count("steer") == 2 &&
               strcmp(wgf_action_get_binding_text("steer", 0), "Left / Right") == 0 &&
               strcmp(wgf_action_get_binding_text("steer", 1), "Left stick X") == 0,
           "bindings as text");
    expect(strcmp(wgf_action_get_binding_text("fire", 0), "Space") == 0 &&
               strcmp(wgf_action_get_binding_text("fire", 1), "Pad south") == 0 &&
               strcmp(wgf_action_get_binding_text("left", 0), "Left stick X -") == 0 &&
               strcmp(wgf_action_get_binding_text("throttle", 0), "Right trigger") == 0 &&
               strcmp(wgf_action_get_binding_text("jump", 0), "Touch") == 0,
           "each kind's text");
    expect(strcmp(wgf_action_get_binding_text("fire", 2), "") == 0 && wgf_action_get_binding_count("none") == 0 &&
               strcmp(wgf_action_get_binding_text("none", 0), "") == 0,
           "past the end, or no such action: none");
    expect(wgf_action_clear("fire") && wgf_action_get_binding_count("fire") == 0 && wgf_action_get_count() == 8 &&
               wgf_action_bind_key("fire", WGF_KEY_F) && strcmp(wgf_action_get_binding_text("fire", 0), "F") == 0,
           "cleared, kept, and bound again");
    expect(!wgf_action_clear("none") && wgf_action_get_state("none") == WGF_INPUT_STATE_UP &&
               near(wgf_action_get_axis("none"), 0),
           "no such action: refused, up, 0");
}

int main(void)
{
    wgf_platform_priv_input_reset();
    wgf_platform_priv_gamepad_set_test_pad(0, NULL); /* test pads from here, none at first */
    binding();
    keys_and_axes();
    buttons_taps_and_ticks();
    touch();
    stick();
    listing();
    stick_rebound();
    stick_over_buttons();
    return failures == 0 ? 0 : 1;
}
