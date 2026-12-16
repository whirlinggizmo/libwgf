#include "wgf_core_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_app.h"

#include <stddef.h>
#include <stdlib.h>

#include "wgf_platform_gamepad_priv.h"
#include "wgf_platform_input_priv.h"
#include "wgf_platform_priv.h"
#include "wgf_platform_tilt_priv.h"
#include "wgf_debug.h"
#include "wgf_loop.h"
#include "wgf.h"
#include "wgf_log.h"
#include "wgf_app_priv.h"
#include "wgf_app_autopilot_priv.h"
#include "wgf_app_autopilot_source_priv.h"
#include "wgf_app_tick_clock_priv.h"
#include "wgf_time.h"
#include "wgf_window.h"
#include "render/wgf_gfx_render_priv.h"
#include "wgf_platform_window_priv.h"

/* The application and its frame loop: the runtime, which starts and drives the layers
 * below it, as libwgt's and wgrender's. */

#define DEFAULT_TICK_RATE 60
#define MAX_FRAME_DELTA 0.1
#define AUTOPILOT_FRAME (1.0 / 60.0) /* an autopilot run's frame, whatever the display does */

static struct {
    bool running;
    bool started; /* core and gfx are up */
    wgf_app_callback_t init, tick, frame, shutdown;
    void *user;
    wgf_app_priv_tick_clock_t clock;
    int tick_rate;
    unsigned tick_rate_changes; /* to notice a change made inside a tick */
    float time_scale;
    bool suspend_unfocused; /* suspended while the window or page isn't focused */
    bool suspended;         /* wgf_loop_set_suspended's */
    bool tick_while_suspended; /* the tick callback called while suspended, for a runtime's behaviors */
    double time;            /* wgf_loop_get_time: scaled seconds, not counting suspended frames */
    float delta_time;       /* wgf_loop_get_delta_time: this frame's share of it */
    int target_fps;
    double next_frame; /* when a capped frame is due; 0 before the first */
    double last_frame; /* when the previous frame ran; 0 before the first */
    float frame_delta;
    double fps_delta; /* frame deltas, smoothed, for the fps readout; 0 before the first */
    float frame_cost;  /* the last frame's own work in real time, seconds; 0 before the first */
    int ticks;         /* the ticks this frame has run */
    int frame_ticks;   /* the ticks the last frame ran (wgf_debug_get_frame_ticks) */
    wgf_app_priv_overlay_t overlay; /* drawn over the application's frame (wgf_app_priv.h); NULL for none */
    wgf_app_priv_frame_counted_t frame_counted; /* the frame stats' (wgf_app_priv.h); NULL before they're requested */
    double frame_ended; /* when the previous frame's drawing ended, for them; 0 before the first */
    bool first_frame_done; /* the first frame's mark made */
    bool flown;            /* an autopilot flies it (wgf_app_autopilot_priv.h): its time, not the clock's */
    bool recording;        /* played by hand and recorded as an autopilot: the autopilot's time, at 60 a second */
    const wgf_app_priv_recorder_t *recorder; /* set by an application built to record; NULL in every other */
    const wgf_app_priv_replay_t *replay;     /* set by an application's first replay call; NULL before */
    const wgf_app_priv_autopilot_t *autopilot; /* set by wgf_app_enable_autopilot; NULL: none linked */
    bool autopilot_failed; /* this run's autopilot was provided and failed, or refused */
    bool keep_process;     /* a test's: a failed autopilot doesn't end the process */
    long frames;           /* frames run since init */
    bool stepped;          /* started by wgf_app_start: its frames are the application's to step */
    bool stepping;         /* inside wgf_app_step: its callbacks may not step or stop the run */
} app = {.tick_rate = DEFAULT_TICK_RATE, .time_scale = 1.0f};

/* An autopilot passed to a build without the runner: reported, and the run ends, rather than a
 * check waiting on a result that never comes. */
static void refuse_autopilot(void)
{
    bool named = false;
    char *text = wgf_app_priv_autopilot_read_source(&named);
    if (text != NULL || named) {
        /* in the autopilot's own words, so whatever waits on its result (a check) has one at once */
        wgf_log_error("wgf_autopilot: FAIL (an autopilot was provided, but this build doesn't have an autopilot "
                      "runner: wgf_app_enable_autopilot; a game's export, wgf export --keep-autopilot); quitting");
        app.autopilot_failed = true;
        wgf_platform_priv_request_quit();
    }
    free(text);
}

void wgf_app_priv_set_autopilot(const wgf_app_priv_autopilot_t *autopilot)
{
    app.autopilot = autopilot;
}

void wgf_app_priv_set_exit_on_autopilot_failure(bool exit_on_failure)
{
    app.keep_process = !exit_on_failure;
}

bool wgf_app_is_autopilot_enabled(void)
{
    return app.autopilot != NULL;
}

static void call(wgf_app_callback_t callback)
{
    if (callback != NULL) callback(app.user);
}

/* The application's tick or frame callback, counted in the app's part of the frame while parts
 * are timed (wgf_debug_get_frame_part_time). */
static void call_app(wgf_app_callback_t callback)
{
    double started;
    if (callback == NULL) return;
    if (!wgf_core_priv_timing_is_on()) {
        callback(app.user);
        return;
    }
    started = wgf_core_priv_timing_now();
    callback(app.user);
    wgf_core_priv_timing_add(WGF_CORE_PRIV_TIMED_APP, wgf_core_priv_timing_now() - started);
}

/* gfx's frame begun or ended (and the overlay drawn), counted in the drawing's part of the frame
 * while parts are timed, the skins' joints placed as it draws counted in skinning's alone. */
static void draw(void (*step)(void))
{
    double started, skinned, ended;
    if (!wgf_core_priv_timing_is_on()) {
        step();
        return;
    }
    skinned = wgf_core_priv_timing_sum(WGF_CORE_PRIV_TIMED_SKINNING);
    started = wgf_core_priv_timing_now();
    step();
    ended = wgf_core_priv_timing_now();
    skinned = wgf_core_priv_timing_sum(WGF_CORE_PRIV_TIMED_SKINNING) - skinned;
    wgf_core_priv_timing_add(WGF_CORE_PRIV_TIMED_DRAW, ended - started - skinned);
}

static void end_frame(void)
{
    if (app.overlay != NULL) app.overlay();
    wgf_gfx_priv_end_frame();
}

static void on_init(void)
{
    wgf_platform_priv_mark("wgf:init"); /* startup points: tools/measure_example_startup.py */
    wgf_core_priv_init();
    wgf_core_priv_part_set_framed(); /* net's clients advanced by the frame, never wgf_net_update */
    if (!wgf_gfx_priv_start()) {
        wgf_log_error("wgf_app: gfx couldn't start on the window; quitting");
        wgf_platform_priv_request_quit();
        return;
    }
    wgf_app_priv_tick_clock_set_rate(&app.clock, app.tick_rate);
    app.next_frame = 0.0;
    app.last_frame = 0.0;
    app.frame_delta = 0.0f;
    app.time = 0.0;
    app.delta_time = 0.0f;
    app.fps_delta = 0.0;
    app.frame_cost = 0.0f;
    app.ticks = 0;
    app.frame_ticks = 0;
    app.frame_ended = 0.0;
    app.frames = 0;
    app.flown = app.autopilot != NULL && app.autopilot->start(); /* before the application's init: it sets the seed */
    if (app.autopilot == NULL) refuse_autopilot();
    app.recording = !app.flown && app.recorder != NULL && app.recorder->start();
    if (app.recording && app.target_fps <= 0) app.target_fps = 60; /* a sixtieth a frame, as it will be played */
    wgf_platform_priv_set_paced(!app.flown);  /* a headless run flown by an autopilot doesn't wait for a display */
    app.started = true;
    wgf_platform_priv_input_reset();
    wgf_platform_priv_pads_open();
    wgf_platform_priv_window_set_open(true);
    wgf_platform_priv_mark("wgf:started");
    call(app.init);
    wgf_platform_priv_mark("wgf:user-init");
}

void wgf_app_priv_set_recorder(const wgf_app_priv_recorder_t *recorder)
{
    app.recorder = recorder;
}

void wgf_app_priv_set_replay(const wgf_app_priv_replay_t *replay)
{
    app.replay = replay;
}

void wgf_app_priv_input_event(const sapp_event *event)
{
    const bool held = app.replay != NULL && app.replay->hold(event); /* a replay's input in its place */
    if (!held) wgf_platform_priv_input_handle_event(event, wgf_platform_priv_get_dpi_scale());
    if (app.recording) app.recorder->event(event, app.frames); /* reaching the next frame; held too, as flown */
    if (!held && app.replay != NULL) app.replay->event(event);
}

static void on_event(const sapp_event *event)
{
    wgf_app_priv_input_event(event);
}

/* Pacing for a target fps: false when this frame is skipped (the web). A run flown by an
 * autopilot is paced to its own 60 frames a second whatever the target, so a display faster
 * than that (120 Hz) doesn't show it faster than it was recorded; without a window it isn't
 * paced at all (the headless platform doesn't wait, wgf_platform_priv_set_paced). Its frame is
 * due half a frame early (the web's rule too), so on a 60 Hz display, whose refresh comes when
 * the frame is due, the wait ends with half a frame left to draw in before that refresh, and
 * not just after it, which would halve the rate. */
static bool pace(void)
{
    const double fps = app.flown ? 1.0 / AUTOPILOT_FRAME : (double)app.target_fps;
    const double early = app.flown ? 0.5 * AUTOPILOT_FRAME : 0.0;
    double now;
    if (fps <= 0.0) return true;
    now = wgf_time_get_seconds();
    if (app.next_frame > 0.0 && !wgf_platform_priv_pace(app.next_frame - early - now)) return false;
    now = wgf_time_get_seconds();
    app.next_frame = app.next_frame > 0.0 ? app.next_frame + 1.0 / fps : now + 1.0 / fps;
    if (app.next_frame <= now) app.next_frame = now + 1.0 / fps; /* fell a frame behind */
    return true;
}

/* The time since the previous frame: the frame delta, clamped, and the real time,
 * which feeds the tick clock (it drops a stall's backlog itself). */
static double time_frame(void)
{
    const double now = wgf_time_get_seconds();
    if (app.flown || app.recording) { /* the autopilot's time: a display frame, every frame */
        app.frame_delta = (float)AUTOPILOT_FRAME;
        app.fps_delta = AUTOPILOT_FRAME;
        app.last_frame = now;
        return AUTOPILOT_FRAME;
    }
    const double elapsed = app.last_frame > 0.0 ? now - app.last_frame : 0.0;
    double delta = app.last_frame > 0.0 ? elapsed : wgf_platform_priv_get_frame_duration();
    if (delta <= 0.0 || delta > 1.0) delta = 1.0 / 60.0; /* a first frame with no measure yet */
    app.frame_delta = (float)(delta < 1e-6 ? 1e-6 : (delta > MAX_FRAME_DELTA ? MAX_FRAME_DELTA : delta));
    app.last_frame = now;
    /* wgrender's moving average: frames that ran, not display refreshes */
    app.fps_delta = app.fps_delta > 0.0 ? app.fps_delta + 0.05 * (app.frame_delta - app.fps_delta) : app.frame_delta;
    return elapsed;
}

/* Whether the game is suspended this frame: by wgf_loop_set_suspended; unfocused with
 * suspend_unfocused (but not flown: an autopilot's run doesn't have a focus to lose); or held against
 * the presentation's orientation (wgf_presentation_set_orientation). */
static bool suspended_now(void)
{
    return app.suspended || (app.suspend_unfocused && !app.flown && !app.recording && !wgf_window_is_focused()) ||
           wgf_platform_priv_is_turned();
}

/* The frame's ticks. Suspended, they run on for what isn't suspendable (the parts skip what is
 * paused in the tree), but the application's tick isn't called, unless it requested it
 * (tick_while_suspended: a binding's runtime, which ticks its behaviors and skips the game's own
 * tick by wgf_loop_is_suspended_now). */
static void run_ticks(double elapsed)
{
    const unsigned changes = app.tick_rate_changes;
    const bool held = wgf_core_priv_is_suspended();
    const int count = wgf_app_priv_tick_clock_advance(&app.clock, elapsed * (double)app.time_scale,
                                                      WGF_APP_PRIV_MAX_TICKS_PER_FRAME);
    int i;
    if (app.tick == NULL || (held && !app.tick_while_suspended)) {
        for (i = 0; i < count; i++) {
            wgf_core_priv_part_tick_begin();
            wgf_core_priv_part_tick(wgf_loop_get_tick_delta_time());
        }
        app.ticks = count;
        wgf_platform_priv_input_end_tick(); /* tick edges aren't read: don't let them pile up */
        wgf_platform_priv_pads_end_tick();
        return;
    }
    wgf_platform_priv_input_set_context(WGF_PLATFORM_PRIV_INPUT_TICK);
    for (i = 0; i < count && app.tick_rate_changes == changes && app.running; i++) {
        wgf_core_priv_part_tick_begin(); /* the parts' state as the tick begins (ecs) */
        call_app(app.tick);
        wgf_core_priv_part_tick(wgf_loop_get_tick_delta_time()); /* the parts' systems, after the application's (ecs) */
        wgf_platform_priv_input_end_tick();
        wgf_platform_priv_pads_end_tick();
    }
    app.ticks = i;
    wgf_platform_priv_input_set_context(WGF_PLATFORM_PRIV_INPUT_FRAME);
}

static void on_frame(void)
{
    double started;
    if (!app.started) return;
    wgf_gfx_priv_render_update_context(); /* a GPU context lost, or given back, before a load can reach it */
    wgf_core_priv_update();
    if (!pace()) return;
    started = wgf_time_get_seconds(); /* the frame's own work, from here to its drawing's end */
    /* the frame's autopilot inputs, before its ticks */
    if (app.autopilot != NULL) app.autopilot->begin_frame(app.frames);
    if (app.replay != NULL) app.replay->inputs();   /* and a replay's */
    wgf_platform_priv_pads_begin_frame();     /* before the ticks: they read the pads too */
    if (app.recording) app.recorder->frame(app.frames);
    if (app.replay != NULL) app.replay->frame();
    wgf_core_priv_part_begin_frame();            /* the parts' reading of the frame's input (the pointer) */
    {
        const bool suspended = suspended_now();
        wgf_core_priv_set_suspended(suspended); /* before the ticks and the parts' updates, which read it */
        app.delta_time = suspended ? 0.0f : app.frame_delta * app.time_scale;
        app.time += (double)app.delta_time;
    }
    run_ticks(time_frame());
    wgf_core_priv_part_set_fraction(wgf_loop_get_tick_fraction()); /* for those drawing ticked state */
    /* the parts' (ecs actors, particles): after the ticks, before the frame */
    wgf_core_priv_part_update(app.frame_delta);
    draw(wgf_gfx_priv_begin_frame);
    call_app(app.frame);
    draw(end_frame);
    app.frame_ticks = app.ticks;
    wgf_core_priv_timing_end_frame(); /* the parts' times, as the frame's cost is taken */
    {
        const double ended = wgf_time_get_seconds();
        app.frame_cost = (float)(ended - started);
        if (app.frame_counted != NULL)
            app.frame_counted(app.frame_ended > 0.0 ? ended - app.frame_ended : 0.0, app.frame_cost);
        app.frame_ended = ended;
    }
    if (!app.first_frame_done) {
        app.first_frame_done = true;
        wgf_platform_priv_mark("wgf:first-frame");
    }
    wgf_platform_priv_input_end_frame();
    wgf_platform_priv_pads_end_frame();
    wgf_platform_priv_window_end_frame();
    wgf_platform_priv_tilt_frame();
    if (app.autopilot != NULL) app.autopilot->end_frame(app.frames); /* its expectations, after it */
    app.frames++;
}

static void on_shutdown(void)
{
    if (app.started) {
        call(app.shutdown);
        app.started = false;
    }
    wgf_core_priv_set_suspended(false); /* a run's hold ends with it */
    if (app.autopilot != NULL && app.autopilot->stop(app.frames)) app.autopilot_failed = true;
    if (app.recording) app.recorder->stop(app.frames);
    app.recording = false;
    if (app.replay != NULL) app.replay->stop();
    wgf_platform_priv_window_set_open(false);
    wgf_platform_priv_pads_close();
    wgf_platform_priv_input_reset();
    wgf_gfx_priv_stop();
    wgf_core_priv_shutdown();
    app.running = false;
}

/* The run opened: its callbacks stored, and the platform's description of it. */
static wgf_platform_priv_desc_t begin(wgf_app_callback_t init, wgf_app_callback_t tick, wgf_app_callback_t frame,
                                      wgf_app_callback_t shutdown, void *user)
{
    wgf_platform_priv_desc_t desc = {0};
    app.running = true;
    app.autopilot_failed = false;
    app.init = init;
    app.tick = tick;
    app.frame = frame;
    app.shutdown = shutdown;
    app.user = user;
    desc.init = on_init;
    desc.frame = on_frame;
    desc.event = on_event;
    desc.shutdown = on_shutdown;
    wgf_platform_priv_window_describe(&desc);
    return desc;
}

/* Natively the run has ended here, and its status states the autopilot's result; on the web the
 * run returns at once, and its result is the log's. */
static void ended(void)
{
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
    if (app.autopilot_failed && !app.keep_process) exit(1);
#endif
}

bool wgf_app_run(wgf_app_callback_t init, wgf_app_callback_t tick, wgf_app_callback_t frame,
                 wgf_app_callback_t shutdown, void *user)
{
    wgf_platform_priv_desc_t desc;
    if (app.running) return false;
    desc = begin(init, tick, frame, shutdown, user);
    wgf_platform_priv_run(&desc);
    ended();
    return true;
}

bool wgf_app_start(wgf_app_callback_t init, wgf_app_callback_t tick, wgf_app_callback_t frame,
                   wgf_app_callback_t shutdown, void *user)
{
    wgf_platform_priv_desc_t desc;
    if (app.running) return false;
    desc = begin(init, tick, frame, shutdown, user);
    if (!wgf_platform_priv_start(&desc)) {
        app.running = false;
        return false;
    }
    app.stepped = true;
    return true;
}

bool wgf_app_step(void)
{
    bool on;
    if (!app.running || !app.stepped || app.stepping) return false;
    app.stepping = true;
    on = wgf_platform_priv_step();
    app.stepping = false;
    if (on) return true;
    app.stepped = false;
    ended();
    return false;
}

bool wgf_app_stop(void)
{
    if (!app.running || !app.stepped || app.stepping) return false;
    wgf_platform_priv_stop();
    app.stepped = false;
    ended();
    return true;
}

void wgf_app_quit(void)
{
    if (app.running) wgf_platform_priv_request_quit();
}

bool wgf_app_can_quit(void)
{
    return wgf_platform_priv_can_quit();
}

bool wgf_app_is_running(void)
{
    return app.running;
}

/* ---------------------------------------------------------------- loop ---- */

float wgf_loop_get_frame_delta_time(void)
{
    return app.frame_delta;
}

void wgf_loop_set_tick_rate(int hz)
{
    app.tick_rate = hz > 0 ? hz : 0;
    app.tick_rate_changes++;
    if (app.started) wgf_app_priv_tick_clock_set_rate(&app.clock, app.tick_rate);
}

int wgf_loop_get_tick_rate(void)
{
    return app.tick_rate;
}

float wgf_loop_get_tick_delta_time(void)
{
    return app.tick_rate > 0 ? 1.0f / (float)app.tick_rate : 0.0f;
}

float wgf_loop_get_tick_fraction(void)
{
    return app.started ? wgf_app_priv_tick_clock_fraction(&app.clock) : 0.0f;
}

void wgf_loop_set_time_scale(float scale)
{
    app.time_scale = scale > 0.0f ? scale : 0.0f;
}

void wgf_loop_set_suspended(bool suspended)
{
    app.suspended = suspended;
}

bool wgf_loop_is_suspended(void)
{
    return app.suspended;
}

bool wgf_loop_is_suspended_now(void)
{
    return app.started ? wgf_core_priv_is_suspended() : app.suspended;
}

void wgf_loop_set_tick_while_suspended(bool tick)
{
    app.tick_while_suspended = tick;
}

bool wgf_loop_is_tick_while_suspended(void)
{
    return app.tick_while_suspended;
}

double wgf_loop_get_time(void)
{
    return app.time;
}

float wgf_loop_get_delta_time(void)
{
    return app.delta_time;
}

void wgf_loop_set_suspend_unfocused(bool suspend)
{
    app.suspend_unfocused = suspend;
}

bool wgf_loop_is_suspend_unfocused(void)
{
    return app.suspend_unfocused;
}

float wgf_loop_get_time_scale(void)
{
    return app.time_scale;
}

void wgf_loop_set_target_fps(int fps)
{
    app.target_fps = fps > 0 ? fps : 0;
    app.next_frame = 0.0;
}

int wgf_loop_get_target_fps(void)
{
    return app.target_fps;
}

float wgf_loop_get_fps(void)
{
    return app.fps_delta > 0.0 ? (float)(1.0 / app.fps_delta) : 0.0f;
}

void wgf_app_priv_set_overlay(wgf_app_priv_overlay_t overlay)
{
    app.overlay = overlay;
}

void wgf_app_priv_set_frame_counted(wgf_app_priv_frame_counted_t counted)
{
    app.frame_counted = counted;
}

float wgf_loop_get_frame_cost(void)
{
    return app.frame_cost;
}

float wgf_debug_get_frame_part_time(wgf_frame_part_t part)
{
    if ((int)part < WGF_FRAME_PART_PHYSICS || (int)part > WGF_FRAME_PART_APP) return 0.0f;
    wgf_core_priv_timing_start();
    return (float)wgf_core_priv_timing_get((wgf_core_priv_timed_t)((int)part + 1));
}

int wgf_debug_get_frame_ticks(void)
{
    return app.frame_ticks;
}
