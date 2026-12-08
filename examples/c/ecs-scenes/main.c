#include <stdio.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_color.h"
#include "wgf_component.h"
#include "wgf_keyboard.h"
#include "wgf_loop.h"
#include "wgf_motion.h"
#include "wgf_render.h"
#include "wgf_scene.h"
#include "wgf_stage.h"
#include "wgf_shape2d.h"
#include "wgf_layer2d.h"
#include "wgf_text.h"
#include "wgf_window.h"

/* Scenes and scene flow: a title, play (a shape turning by its motion), a pause menu laid
 * over play (not opaque: play shows through it, paused, frozen), and game over, changed
 * through each transition in turn -- fade, slides, wipe, iris. Space goes on to the next
 * scene, P pauses and resumes; with no key it goes on by itself every second and a half.
 * Escape quits where quitting means anything. */

#define W 640
#define H 360

static wgf_actor_t title, play, paused_menu, over;
static float since;
static int next_transition;

/* A scene with one 2D layer: a backdrop in `color` (none when see-through) and a line of
 * text. */
static wgf_actor_t scene(const char *text, wgf_color_t color, bool backdrop)
{
    const wgf_actor_t s = wgf_scene_create(), layer = wgf_layer2d_create(), label = wgf_text_create(0);
    wgf_scene_add_layer(s, layer);
    if (backdrop) {
        const wgf_actor_t back = wgf_shape2d_create();
        wgf_shape2d_set_rectangle(back, W, H);
        wgf_shape2d_set_pivot(back, 0, 0); /* from the screen's top-left */
        wgf_shape2d_set_color(back, color);
        wgf_actor_set_parent(back, layer);
    } else {
        const wgf_actor_t band = wgf_shape2d_create();
        wgf_shape2d_set_rectangle(band, W, 80);
        wgf_shape2d_set_pivot(band, 0, 0);
        wgf_shape2d_set_color(band, wgf_color_make(0, 0, 0, 160));
        wgf_actor_set_position(band, 0, H / 2 - 40, 0);
        wgf_actor_set_parent(band, layer);
    }
    wgf_text_set_string(label, text);
    wgf_text_set_font_size(label, 28);
    wgf_text_set_color(label, WGF_COLOR_WHITE);
    wgf_actor_set_position(label, 40, H / 2 - 14, 0);
    wgf_actor_set_parent(label, layer);
    return s;
}

static void init(void *user)
{
    wgf_actor_t spinner;
    (void)user;
    wgf_render_set_clear_color(wgf_color_make(0, 0, 0, 255));
    title = scene("libwgf: ecs-scenes -- the title", wgf_color_make(40, 60, 120, 255), true);
    play = scene("play", wgf_color_make(30, 90, 50, 255), true);
    paused_menu = scene("paused (play frozen under it)", 0, false);
    over = scene("game over", wgf_color_make(120, 30, 30, 255), true);
    wgf_scene_set_opaque(paused_menu, false);

    spinner = wgf_shape2d_create(); /* on play's layer: it turns while play runs */
    wgf_shape2d_set_rectangle(spinner, 80, 80);
    wgf_shape2d_set_color(spinner, WGF_COLOR_GOLD);
    wgf_actor_set_position(spinner, W - 120, H / 2, 0);
    wgf_actor_set_parent(spinner, wgf_scene_get_layer(play, 0));
    wgf_actor_add_component(spinner, WGF_COMPONENT_MOTION);
    wgf_motion_set_spin(spinner, 0, 0, 2.0f);

    wgf_stage_set_transition_color(wgf_color_make(10, 10, 16, 255));
    wgf_stage_push_scene(title);
}

/* The next transition of the kinds, in turn. */
static void next_kind(void)
{
    static const wgf_transition_t kinds[] = {WGF_TRANSITION_FADE,       WGF_TRANSITION_SLIDE_LEFT, WGF_TRANSITION_IRIS,
                                             WGF_TRANSITION_SLIDE_DOWN, WGF_TRANSITION_WIPE,
                                             WGF_TRANSITION_SLIDE_UP,
                                             WGF_TRANSITION_SLIDE_RIGHT};
    wgf_stage_set_transition(kinds[next_transition], 0.8f);
    next_transition = (next_transition + 1) % (int)(sizeof(kinds) / sizeof(kinds[0]));
}

/* On from the top: title to play, play to its pause menu, the menu back to play (the second
 * time to game over), game over to the title. */
static void go_on(void)
{
    static int pauses;
    const wgf_actor_t top = wgf_stage_get_top_scene();
    if (wgf_stage_is_changing()) return;
    next_kind();
    if (top == title) {
        wgf_stage_replace_scene(play);
    } else if (top == play) {
        wgf_stage_set_transition(WGF_TRANSITION_NONE, 0); /* a pause menu opens at once */
        wgf_stage_push_scene(paused_menu);
    } else if (top == paused_menu) {
        wgf_stage_set_transition(WGF_TRANSITION_NONE, 0);
        wgf_stage_pop_scene();
        if (++pauses % 2 == 0) {
            next_kind();
            wgf_stage_replace_scene(over);
        }
    } else {
        wgf_stage_replace_scene(title);
    }
    since = 0;
}

static void frame(void *user)
{
    (void)user;
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
    since += wgf_loop_get_frame_delta_time();
    if (wgf_keyboard_is_pressed(WGF_KEY_SPACE) || since > 1.5f) go_on();
    if (wgf_keyboard_is_pressed(WGF_KEY_P) && !wgf_stage_is_changing()) {
        if (wgf_stage_get_top_scene() == play) wgf_stage_push_scene(paused_menu);
        else if (wgf_stage_get_top_scene() == paused_menu) wgf_stage_pop_scene();
    }
    wgf_stage_draw();
}

int main(void)
{
    wgf_window_set_title("libwgf: ecs-scenes");
    wgf_window_set_size(W, H);
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
