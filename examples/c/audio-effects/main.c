#include <stdbool.h>
#include <stdio.h>

#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_bus.h"
#include "wgf_color.h"
#include "wgf_debug.h"
#include "wgf_draw.h"
#include "wgf_effect.h"
#include "wgf_keyboard.h"
#include "wgf_loop.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_sound.h"
#include "wgf_voice.h"
#include "wgf_window.h"

/* Effects on buses (wgf_effect.h). The music plays on the music bus, through a low pass that
 * muffles it as if through a wall; the clicks play on the effects bus, through a delay and a
 * reverb. Each effect is turned on and off on its own, and the filter's cutoff swept.
 *
 *   F       the music's filter on or off
 *   Up/Down its cutoff higher or lower
 *   D       the clicks' delay on or off
 *   R       the clicks' reverb on or off
 *   Space   play a click
 *   Esc     quit, where quitting means anything */

static wgf_voice_t music, click;
static wgf_effect_t muffle, echo, room;
static double since_click;

/* A voice of `sound`, which retains the sound's reference: the application's own is released. */
static wgf_voice_t voice_of(wgf_sound_t sound)
{
    const wgf_voice_t voice = wgf_voice_create(sound);
    wgf_resource_release(sound);
    return voice;
}

static void init(void *user)
{
    (void)user;
    wgf_asset_set_host("../assets"); /* the examples' files: one level above every application */
    wgf_render_set_clear_color(wgf_color_make(18, 20, 28, 255));
    music = voice_of(wgf_sound_create_streamed("music/a_hero_is_born.mp3"));
    wgf_voice_set_bus(music, wgf_bus_get_music());
    wgf_voice_set_volume(music, 0.5f);
    wgf_voice_set_loop(music, true);
    wgf_voice_play(music);
    click = voice_of(wgf_sound_create("sounds/click_004.ogg"));

    muffle = wgf_effect_create_filter(wgf_bus_get_music(), WGF_FILTER_LOW_PASS);
    wgf_effect_set_cutoff(muffle, 600.0f);
    echo = wgf_effect_create_delay(wgf_bus_get_effects());
    wgf_effect_set_delay_time(echo, 0.3f);
    room = wgf_effect_create_reverb(wgf_bus_get_effects());
    wgf_effect_set_room_size(room, 0.8f);
}

static void frame(void *user)
{
    char line[96];
    (void)user;
    since_click += wgf_loop_get_frame_delta_time();
    if (wgf_keyboard_is_pressed(WGF_KEY_SPACE) || since_click > 2.0) { /* a click every 2 seconds untouched */
        wgf_voice_play(click);
        since_click = 0.0;
    }
    if (wgf_keyboard_is_pressed(WGF_KEY_F)) wgf_effect_set_enabled(muffle, !wgf_effect_is_enabled(muffle));
    if (wgf_keyboard_is_pressed(WGF_KEY_D)) wgf_effect_set_enabled(echo, !wgf_effect_is_enabled(echo));
    if (wgf_keyboard_is_pressed(WGF_KEY_R)) wgf_effect_set_enabled(room, !wgf_effect_is_enabled(room));
    if (wgf_keyboard_is_down(WGF_KEY_UP)) wgf_effect_set_cutoff(muffle, wgf_effect_get_cutoff(muffle) * 1.03f);
    if (wgf_keyboard_is_down(WGF_KEY_DOWN)) wgf_effect_set_cutoff(muffle, wgf_effect_get_cutoff(muffle) / 1.03f);
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();

    wgf_draw_text(0, "libwgf audio effects", 24, 30, 28, WGF_COLOR_RAYWHITE);
    snprintf(line, sizeof(line), "music: low pass %s, cutoff %.0f Hz", wgf_effect_is_enabled(muffle) ? "on" : "off",
             (double)wgf_effect_get_cutoff(muffle));
    wgf_draw_text(0, line, 24, 80, 18, WGF_COLOR_SKYBLUE);
    snprintf(line, sizeof(line), "clicks: delay %s, reverb %s", wgf_effect_is_enabled(echo) ? "on" : "off",
             wgf_effect_is_enabled(room) ? "on" : "off");
    wgf_draw_text(0, line, 24, 110, 18, WGF_COLOR_LIME);
    wgf_draw_text(0,
                  wgf_app_can_quit() ? "[F] filter  [UP/DOWN] cutoff  [D] delay  [R] reverb  [SPACE] click  [ESC] quit"
                                     : "[F] filter  [UP/DOWN] cutoff  [D] delay  [R] reverb  [SPACE] click",
                  24, 150, 16, WGF_COLOR_LIGHTGRAY);
}

int main(void)
{
    wgf_window_set_title("libwgf audio effects");
    wgf_window_set_size(760, 240);
    wgf_debug_set_fps_visible(true);
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
