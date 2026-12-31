#include <math.h>
#include <stdio.h>
#include <string.h>

#include "wgf_platform_priv.h"
#include "wgf_app.h"
#include "wgf_core_part_priv.h"
#include "wgf_app_priv.h"
#include "wgf_color.h"
#include "wgf_debug.h"
#include "wgf_loop.h"
#include "wgf_window.h"
#include "wgf_presentation.h"
#include "wgf_time.h"
#include "wgf_render.h"
#include "render/wgf_gfx_render_priv.h"
#include "util/sokol_gl.h"

/* The loop with no window (a headless build): the callbacks in order, core and
 * gfx started and stopped around them, frames of the window's size, ticks at
 * their rate and paused by the time scale, the game suspended (wgf_loop_set_suspended),
 * a capped frame rate (below the 60 a second the headless display shows), and the
 * window's settings before and after it opens. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

typedef struct run_t {
    int inits, ticks, frames, shutdowns;
    int ticks_in_order; /* every tick came after init and before shutdown */
    int frames_in_frame; /* gfx was inside a frame during each frame callback */
    int frame_sizes_ok;
    int paused_ticks;   /* ticks while the time scale was 0 */
    int unfocused_ticks; /* ticks while unfocused, suspended */
    int resized_ok;      /* resized in the frame the size changed, not before or after */
    bool unfocused;
    float paused_fraction_first, paused_fraction_last;
    double started, ended;
    int nested_run_refused;
    int open_options_refused;
    int samples;
    int placed, monitors_ok;
    float fps;          /* at the last frame */
    float cost;         /* the frame's cost, at the last frame */
    int no_readout;     /* the frame callback leaves the readout off */
    int overlays;       /* the overlay drawn, after the frame callback */
    int overlay_after;  /* each time after that frame's callback */
} run_t;

static void on_init(void *user)
{
    run_t *run = user;
    run->inits++;
    run->started = wgf_time_get_seconds();
    run->nested_run_refused = !wgf_app_run(NULL, NULL, NULL, NULL, NULL);
    run->open_options_refused = !wgf_window_set_flags(WGF_WINDOW_FLAG_VSYNC_OFF | WGF_WINDOW_FLAG_TRANSPARENT) &&
                                wgf_window_get_flags() == WGF_WINDOW_FLAG_MSAA && wgf_window_is_vsync() &&
                                wgf_window_is_msaa() && wgf_window_get_msaa_samples() == 4;
    wgf_loop_set_tick_rate(50);
    wgf_loop_set_target_fps(30);
    run->samples = sg_query_desc().environment.defaults.sample_count;
    run->placed = wgf_window_set_position(30, 40) && wgf_window_get_position().x == 30 &&
                  wgf_window_get_position().y == 40;
    run->monitors_ok = wgf_window_get_monitor_count() == 1 && wgf_window_get_monitor() == 0 &&
                       wgf_window_get_monitor_width(0) == 320 && wgf_window_get_monitor_height(0) == 200 &&
                       strcmp(wgf_window_get_monitor_name(0), "headless") == 0 &&
                       wgf_window_get_monitor_width(5) == 0 && !wgf_window_set_monitor(5) &&
                       !wgf_window_can_fullscreen();
}

static void on_tick(void *user)
{
    run_t *run = user;
    run->ticks++;
    run->ticks_in_order &= run->inits == 1 && run->shutdowns == 0 && !wgf_gfx_priv_is_in_frame();
    if (wgf_loop_get_time_scale() == 0.0f) run->paused_ticks++;
    if (run->unfocused) run->unfocused_ticks++;
}

static void on_frame(void *user)
{
    run_t *run = user;
    run->frames++;
    run->frames_in_frame &= wgf_gfx_priv_is_in_frame();
    /* drawn over the rest */
    if (run->frames == 5 && !run->no_readout) wgf_debug_set_fps_visible(true);
    if (run->frames < 48) run->frame_sizes_ok &= wgf_render_get_width() == 320 && wgf_render_get_height() == 200;
    if (run->frames == 47) run->resized_ok = !wgf_window_is_resized();
    if (run->frames == 48) { /* the window made larger: resized this frame */
        wgf_platform_priv_set_size(400, 300);
        run->resized_ok &= wgf_window_is_resized();
    }
    if (run->frames == 49) run->resized_ok &= !wgf_window_is_resized();
    /* after the first 30 frames, whose ticks are counted at their rate: looked away from and
       suspended (no ticks from the next frame), then paused by the time scale */
    if (run->frames == 30) {
        wgf_loop_set_suspend_unfocused(true);
        wgf_platform_priv_set_test_focused(false);
        run->unfocused = true;
    } else if (run->frames == 35) {
        wgf_platform_priv_set_test_focused(true);
        run->unfocused = false;
        wgf_loop_set_suspend_unfocused(false);
        wgf_loop_set_time_scale(0.0f); /* paused from the next frame */
    } else if (run->frames == 36) {
        run->paused_fraction_first = wgf_loop_get_tick_fraction();
    } else if (run->frames == 50) {
        run->paused_fraction_last = wgf_loop_get_tick_fraction();
        run->fps = wgf_loop_get_fps();
        run->cost = wgf_loop_get_frame_cost();
        wgf_app_quit();
    }
}

/* An overlay of the test's own, in the hook the readout uses: counted, and checked to
 * come after the frame callback (the frames it counts are already up). */
static run_t *overlay_run;
static int last_overlay_frame;
static void count_overlay(void)
{
    overlay_run->overlays++;
    overlay_run->overlay_after &= overlay_run->frames > last_overlay_frame;
    last_overlay_frame = overlay_run->frames;
}

static void on_shutdown(void *user)
{
    run_t *run = user;
    run->shutdowns++;
    run->ended = wgf_time_get_seconds();
}

/* The game suspended (wgf_loop_set_suspended) from frame 5 to frame 10: no application ticks, frames
 * on, and its time standing still (wgf_loop_get_time, a delta time of 0) from the next frame;
 * none of it once resumed, the time going on from where it stood. */
static int pause_frames, pause_ticks, ticks_while_paused, suspended_seen, suspended_after;
static double time_at_7, time_at_9, time_at_12, time_at_13;
static float delta_at_8, delta_at_13;
static void pause_tick(void *user)
{
    (void)user;
    pause_ticks++;
    if (wgf_loop_is_suspended()) ticks_while_paused++;
}
static void pause_frame(void *user)
{
    (void)user;
    pause_frames++;
    if (pause_frames == 5) wgf_loop_set_suspended(true);
    if (pause_frames == 7) {
        suspended_seen = wgf_core_priv_is_suspended() && wgf_loop_is_suspended();
        time_at_7 = wgf_loop_get_time();
    }
    if (pause_frames == 8) delta_at_8 = wgf_loop_get_delta_time();
    if (pause_frames == 9) time_at_9 = wgf_loop_get_time();
    if (pause_frames == 10) wgf_loop_set_suspended(false);
    if (pause_frames == 12) {
        suspended_after = wgf_core_priv_is_suspended();
        time_at_12 = wgf_loop_get_time();
    }
    if (pause_frames == 13) {
        time_at_13 = wgf_loop_get_time();
        delta_at_13 = wgf_loop_get_delta_time();
    }
    if (pause_frames == 20) wgf_app_quit();
}

/* The tick callback called while suspended, once requested (wgf_loop_set_tick_while_suspended, a
 * runtime's): ticks from frame 5 to 10 counted, with wgf_loop_is_suspended_now true in them. */
static int asked_frames, asked_ticks, ticks_suspended_now;
static void asked_tick(void *user)
{
    (void)user;
    asked_ticks++;
    if (wgf_loop_is_suspended_now()) ticks_suspended_now++;
}
static void asked_frame(void *user)
{
    (void)user;
    asked_frames++;
    if (asked_frames == 5) wgf_loop_set_suspended(true);
    if (asked_frames == 10) wgf_loop_set_suspended(false);
    if (asked_frames == 20) wgf_app_quit();
}

int main(void)
{
    run_t run;
    memset(&run, 0, sizeof(run));
    run.ticks_in_order = run.frames_in_frame = run.frame_sizes_ok = 1;

    /* before the window opens: its settings, and the loop's defaults */
    expect(!wgf_app_is_running(), "not running before wgf_app_run");
    expect(wgf_window_get_size().x == 1024 && wgf_window_get_size().y == 768, "1024 by 768 by default");
    expect(strcmp(wgf_window_get_title(), "libwgf") == 0, "titled libwgf by default");
    expect(wgf_window_set_size(320, 200) && wgf_window_get_size().x == 320 && wgf_window_get_size().y == 200,
           "a size of our own");
    expect(!wgf_window_set_size(0, 200) && wgf_window_get_size().x == 320, "a size under 1 is refused");
    wgf_window_set_title("loop test");
    expect(strcmp(wgf_window_get_title(), "loop test") == 0, "the title reads back");
    wgf_window_set_title(NULL);
    expect(strcmp(wgf_window_get_title(), "") == 0, "a NULL title is empty");
    expect(wgf_window_get_flags() == WGF_WINDOW_FLAG_NONE && wgf_window_is_vsync() &&
               wgf_window_get_max_dpi_scale() == 0,
           "no flags, so vsync, and the display's density, by default");
    expect(wgf_window_set_flags(WGF_WINDOW_FLAG_TRANSPARENT | WGF_WINDOW_FLAG_VSYNC_OFF) &&
               wgf_window_is_transparent() && !wgf_window_is_vsync() &&
               wgf_window_get_flags() == (WGF_WINDOW_FLAG_TRANSPARENT | WGF_WINDOW_FLAG_VSYNC_OFF),
           "flags, before it opens");
    expect(!wgf_window_set_flags(64) && wgf_window_is_transparent(), "a bit that isn't a flag is refused");
    expect(wgf_window_set_flags(WGF_WINDOW_FLAG_NONE) && !wgf_window_is_transparent() && wgf_window_is_vsync(),
           "set again, the flags replace the last");
    expect(wgf_window_set_max_dpi_scale(2) && wgf_window_get_max_dpi_scale() == 2, "a most density");
    expect(!wgf_window_set_max_dpi_scale(0.5f) && !wgf_window_set_max_dpi_scale(-1) &&
               !wgf_window_set_max_dpi_scale(INFINITY) && !wgf_window_set_max_dpi_scale(NAN) &&
               wgf_window_get_max_dpi_scale() == 2,
           "one below 1, or not finite, is refused");
    expect(wgf_window_set_max_dpi_scale(0) && wgf_window_get_max_dpi_scale() == 0, "and none again");
    wgf_window_set_resizable(false);
    expect(!wgf_window_is_resizable() && wgf_window_is_decorated(), "resizable and decorated read back");
    expect(wgf_loop_get_tick_rate() == 60 && fabsf(wgf_loop_get_tick_delta_time() - 1.0f / 60.0f) < 1e-6f,
           "60 ticks a second by default");
    wgf_loop_set_time_scale(-2.0f);
    expect(wgf_loop_get_time_scale() == 0.0f, "a negative time scale is 0");
    wgf_loop_set_time_scale(1.0f);
    expect(wgf_loop_get_target_fps() == 0, "no frame cap by default");
    expect(wgf_app_can_quit(), "a headless application can quit");
    expect(!wgf_window_is_msaa() && wgf_window_get_msaa_samples() == 1, "no MSAA by default: 1 sample");
    expect(wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA) && wgf_window_is_msaa() && wgf_window_get_msaa_samples() == 4,
           "MSAA requested: 4 samples");
    expect(!wgf_window_set_position(1, 2) && wgf_window_get_position().x == 0, "no position before the window opens");

    expect(!wgf_debug_is_fps_visible(), "the readout off by default");
    expect(wgf_debug_get_fps_font() == 0 && wgf_debug_get_fps_position().x == 12 &&
               wgf_debug_get_fps_position().y == 10 && wgf_debug_get_fps_size() == 16 &&
               wgf_debug_get_fps_color() == wgf_color_make(0, 255, 0, 255),
           "the readout's style by default: the built-in font, at 12, 10, 16 high, lime");
    expect(wgf_debug_set_fps_style(0, 8, 8, 14, wgf_color_make(255, 255, 0, 255)) &&
               wgf_debug_get_fps_position().x == 8 && wgf_debug_get_fps_size() == 14 &&
               wgf_debug_get_fps_color() == wgf_color_make(255, 255, 0, 255),
           "the readout's style set");
    expect(!wgf_debug_set_fps_style(0, 8, 8, 0, 0) && wgf_debug_get_fps_size() == 14 && !wgf_debug_is_fps_visible(),
           "a size of 0 refused; the style doesn't show it");
    expect(wgf_app_start(on_init, on_tick, on_frame, on_shutdown, &run), "runs");
    while (wgf_app_step()) {
    }
    expect(wgf_debug_is_fps_visible(), "the readout shown, and a run with it drawn every frame clean");
    wgf_debug_set_fps_visible(false);
    expect(!wgf_debug_is_fps_visible(), "and hidden");

    expect(run.inits == 1 && run.shutdowns == 1, "init and shutdown once each");
    expect(run.frames == 50, "frames until it quit");
    expect(run.ticks_in_order, "ticks between init and shutdown, outside frames");
    expect(run.frames_in_frame, "the frame callback runs inside gfx's frame");
    expect(run.frame_sizes_ok, "frames of the window's size");
    expect(run.resized_ok, "resized in the frame its size changed, not before or after");
    {
        static unsigned char icon[16 * 16 * 4];
        expect(wgf_window_set_icon(icon, (int)sizeof(icon), 16, 16) && !wgf_window_set_icon(icon, 10, 16, 16) &&
                   !wgf_window_set_icon(NULL, 0, 16, 16) && !wgf_window_set_icon(icon, (int)sizeof(icon), 0, 16),
               "an icon set; a byte count that doesn't fit, no pixels, no size: refused");
    }
    expect(run.nested_run_refused, "wgf_app_run while running is refused");
    expect(run.open_options_refused, "options fixed at open are refused once it is open");
    expect(run.samples == 4, "gfx draws with the samples the window obtained");
    expect(run.placed, "the window placed");
    expect(run.monitors_ok, "one monitor, the size of the headless window");
    /* 30 frames at 30 a second: about 1 s, so about 50 ticks at 50 a second */
    expect(run.ticks >= 40 && run.ticks <= 60, "ticks at their rate");
    expect(run.paused_ticks == 0, "no ticks while the time scale is 0");
    expect(run.unfocused_ticks == 0 && !wgf_loop_is_suspend_unfocused(), "no ticks while unfocused, set to suspend");
    expect(run.paused_fraction_first == run.paused_fraction_last, "the tick fraction holds while paused");
    expect(run.ended - run.started >= 1.3, "the frame cap paces frames");
    expect(run.fps > 25.0f && run.fps < 35.0f, "the readout's fps: the frames that ran, capped at 30");
    expect(run.cost > 0.0f && run.cost < 1.0f / 30.0f,
           "a frame's cost: real time, some, and less than its cap's interval (the rest is the pacing's wait)");
    expect(!wgf_app_is_running(), "not running after it quit");
    expect(wgf_time_get_seconds() == 0.0, "core stopped after shutdown");
    expect(wgf_loop_get_tick_rate() == 50 && wgf_loop_get_target_fps() == 30, "loop settings retained");
    printf("%d frames, %d ticks, %.2f s\n", run.frames, run.ticks, run.ended - run.started);

    /* the hook the readout draws through: called once a frame, after the frame callback */
    overlay_run = &run;
    memset(&run, 0, sizeof(run));
    run.ticks_in_order = run.frames_in_frame = run.frame_sizes_ok = run.overlay_after = run.no_readout = 1;
    wgf_app_priv_set_overlay(count_overlay);
    wgf_loop_set_target_fps(0);
    expect(wgf_app_start(on_init, NULL, on_frame, NULL, &run), "runs with an overlay");
    while (wgf_app_step()) {
    }
    expect(run.overlays == run.frames && run.overlay_after, "the overlay drawn each frame, after its callback");
    wgf_app_priv_set_overlay(NULL);

    wgf_loop_set_target_fps(0);
    wgf_loop_set_tick_rate(60);
    wgf_loop_set_time_scale(1.0f);
    expect(wgf_app_start(NULL, pause_tick, pause_frame, NULL, NULL), "runs, suspended a while");
    while (wgf_app_step()) {
    }
    expect(ticks_while_paused == 0 && pause_ticks > 0,
           "suspended: the application's tick not called; before and after, ticked");
    expect(suspended_seen && !suspended_after && !wgf_loop_is_suspended(), "suspended, and not once resumed");
    expect(delta_at_8 == 0.0f && time_at_9 == time_at_7, "suspended: a delta time of 0, the time standing still");
    expect(delta_at_13 > 0.0f && time_at_13 > time_at_12 && time_at_12 >= time_at_9,
           "resumed: the time goes on from where it stood");
    expect(pause_frames == 20, "frames on while paused");

    expect(!wgf_loop_is_tick_while_suspended(), "the tick callback isn't called while suspended, by default");
    wgf_loop_set_tick_while_suspended(true);
    expect(wgf_app_start(NULL, asked_tick, asked_frame, NULL, NULL), "runs, asked to tick while suspended");
    while (wgf_app_step()) {
    }
    expect(wgf_loop_is_tick_while_suspended(), "and still asked to");
    expect(ticks_suspended_now >= 3 && asked_ticks > ticks_suspended_now && !wgf_loop_is_suspended_now(),
           "asked: ticked while suspended, wgf_loop_is_suspended_now true in those ticks alone");
    wgf_loop_set_tick_while_suspended(false);

    { /* the readout placed: window points from the safe area's top left */
        float place[3];
        wgf_debug_set_fps_style(0, 12, 10, 16, WGF_COLOR_LIME);
        wgf_platform_priv_headless_set_framebuffer(800, 600);
        wgf_app_priv_fps_place(1.0f, place);
        expect(place[0] == 12.0f && place[1] == 10.0f && place[2] == 16.0f,
               "without a mode: at its numbers, logical pixels being window points");
        /* EXPAND 1280 by 720 in a 1920 by 540 framebuffer at a DPI scale of 2: 0.75 framebuffer
           pixels a logical pixel, so 2 / 0.75 logical pixels a point, and the visible area 640
           wider each side */
        wgf_platform_priv_headless_set_dpi_scale(2.0f);
        wgf_platform_priv_headless_set_framebuffer(1920, 540);
        wgf_presentation_set(WGF_PRESENTATION_MODE_EXPAND, 1280, 720);
        wgf_app_priv_fps_place(2.0f, place);
        expect(fabsf(wgf_presentation_get_visible().x + 640.0f) < 1e-3f &&
                   fabsf(place[0] - (-640.0f + 12.0f * 2.0f / 0.75f)) < 1e-3f &&
                   fabsf(place[1] - 10.0f * 2.0f / 0.75f) < 1e-3f && fabsf(place[2] - 16.0f * 2.0f / 0.75f) < 1e-3f,
               "under EXPAND: in the visible area's corner, and as many window points high");
        wgf_presentation_set(WGF_PRESENTATION_MODE_NONE, 0, 0);
        wgf_platform_priv_headless_set_dpi_scale(1.0f);
    }

    return failures == 0 ? 0 : 1;
}
