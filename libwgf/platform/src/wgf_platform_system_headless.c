#include "wgf_platform_priv.h"

#include <stdlib.h>
#include <string.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <emscripten/eventloop.h>
#endif

#include "wgf_core_os_priv.h"
#include "wgf_time.h"

/* No window, for a headless build: frames run until the application quits, into a
 * framebuffer of the window's size at a DPI scale of 1, at most 60 a second, as a
 * display would show them, so code that runs on time runs as it would in a window.
 * The window's settings are stored and read back; there isn't anything to show them on.
 * Events come only from tests (wgf_platform_priv_headless_push_event).
 *
 * Its frames are stepped (wgf_platform_priv_start, _step, _stop): by the application itself
 * (wgf_app_step), or by its run. Natively the run steps them in a loop until the quit. Under node
 * (a headless web build) the run returns at once and node runs them, as a browser runs a page's.
 *
 * LIBWGF_HEADLESS_FRAMES=<n> in the environment quits after n frames, so an application
 * built headless can be run for a while and checked (tools/run_smoke.py). */

#define MAX_EVENTS 64
#define DISPLAY_FRAME (1.0 / 60.0)

static wgf_platform_priv_desc_t desc;
static bool quit;
static bool fullscreen;
static bool visible;
static bool mouse_locked;
static int position_x, position_y;
static double frame_duration;
static float dpi_scale = 1.0f;
static bool paced = true;
static sapp_event events[MAX_EVENTS];
static int event_count;

static long max_frames; /* LIBWGF_HEADLESS_FRAMES's, 0 for none */
static long frames;
static double last;
static bool running; /* started and not yet shut down */
static bool pumped;  /* node's event loop runs the frames, and waits between them (run) */

bool wgf_platform_priv_start(const wgf_platform_priv_desc_t *run_desc)
{
    const char *frames_env = getenv("LIBWGF_HEADLESS_FRAMES");
    if (running) return false;
    desc = *run_desc;
    quit = false;
    fullscreen = false;
    visible = desc.visible;
    mouse_locked = false;
    position_x = position_y = 0;
    frame_duration = 1.0 / 60.0;
    event_count = 0;
    max_frames = frames_env != NULL ? strtol(frames_env, NULL, 10) : 0;
    frames = 0;
    running = true;
    desc.init(); /* starts core, and its clock */
    last = wgf_time_get_seconds();
    return true;
}

/* A frame: the events queued before it, the frame, and, paced, a wait to the display's rate. */
static void run_frame(void)
{
    const double start = wgf_time_get_seconds();
    /* the queue as it is now: events pushed while delivering wait a frame */
    const int count = event_count;
    sapp_event delivering[MAX_EVENTS];
    memcpy(delivering, events, sizeof(sapp_event) * (size_t)count);
    event_count = 0;
    for (int i = 0; i < count; i++) desc.event(&delivering[i]);
    desc.frame();
    if (max_frames > 0 && ++frames >= max_frames) quit = true;
    /* as a display would: no faster than its rate; under node's own frames its event loop waits */
    if (paced && !pumped) wgf_core_priv_os_sleep(DISPLAY_FRAME - (wgf_time_get_seconds() - start));
    frame_duration = wgf_time_get_seconds() - last;
    last = wgf_time_get_seconds();
}

void wgf_platform_priv_stop(void)
{
    if (!running) return;
    running = false;
    desc.shutdown();
}

bool wgf_platform_priv_step(void)
{
    if (!running) return false;
    if (!quit) run_frame();
    if (!quit) return true;
    wgf_platform_priv_stop();
    return false;
}

#ifdef __EMSCRIPTEN__
/* Under node the frames are node's to run, as a browser's are its own: each is a turn of its event
 * loop, so what node has to deliver (a fetch's response, a WebSocket's message) arrives between
 * them. Paced, the next frame is due a display's frame after this one began; unpaced (an
 * autopilot's run), at once, by setImmediate, without setTimeout's floor of a millisecond. */
static bool pumped_paced;

/* Emscripten's timer measures its interval from the frame's start, so a paced frame is due a
 * display's frame after the last one began. */
static void set_timing(void)
{
    pumped_paced = paced;
    if (paced) {
        emscripten_set_main_loop_timing(EM_TIMING_SETTIMEOUT, (int)(DISPLAY_FRAME * 1000.0 + 0.5));
    } else {
        emscripten_set_main_loop_timing(EM_TIMING_SETIMMEDIATE, 0);
    }
}

static void node_frame(void)
{
    if (!wgf_platform_priv_step()) {
        pumped = false;
        emscripten_cancel_main_loop();
        emscripten_runtime_keepalive_pop();
        return;
    }
    if (paced != pumped_paced) set_timing(); /* an autopilot's run began or ended pacing */
}
#endif

void wgf_platform_priv_run(const wgf_platform_priv_desc_t *run_desc)
{
    if (!wgf_platform_priv_start(run_desc)) return;
#ifdef __EMSCRIPTEN__
    pumped = true;
    emscripten_runtime_keepalive_push();
    emscripten_set_main_loop(node_frame, 0, false);
    set_timing();
#else
    while (wgf_platform_priv_step()) {
    }
#endif
}

bool wgf_platform_priv_headless_push_event(const sapp_event *event)
{
    if (event == NULL || event_count >= MAX_EVENTS) return false;
    events[event_count++] = *event;
    return true;
}

void wgf_platform_priv_request_quit(void)
{
    quit = true;
}

int wgf_platform_priv_get_framebuffer_width(void)
{
    return desc.width;
}

int wgf_platform_priv_get_framebuffer_height(void)
{
    return desc.height;
}

float wgf_platform_priv_get_dpi_scale(void)
{
    return dpi_scale;
}

int wgf_platform_priv_get_sample_count(void)
{
    return desc.msaa ? 4 : 1;
}

bool wgf_platform_priv_can_quit(void)
{
    return true;
}

/* One virtual monitor the size of the window, at the origin; the window can be
 * placed on it. */
bool wgf_platform_priv_set_position(int x, int y)
{
    position_x = x;
    position_y = y;
    return true;
}

bool wgf_platform_priv_get_position(int *x, int *y)
{
    *x = position_x;
    *y = position_y;
    return true;
}

int wgf_platform_priv_get_monitor_count(void)
{
    return 1;
}

int wgf_platform_priv_get_monitor(void)
{
    return 0;
}

bool wgf_platform_priv_set_monitor(int monitor)
{
    return monitor == 0;
}

bool wgf_platform_priv_get_monitor_rect(int monitor, int *x, int *y, int *width, int *height)
{
    *x = *y = *width = *height = 0;
    if (monitor != 0) return false;
    *width = desc.width;
    *height = desc.height;
    return true;
}

const char *wgf_platform_priv_get_monitor_name(int monitor)
{
    return monitor == 0 ? "headless" : "";
}

sg_environment wgf_platform_priv_get_environment(void)
{
    sg_environment environment;
    memset(&environment, 0, sizeof(environment));
    environment.defaults.color_format = SG_PIXELFORMAT_RGBA8;
    environment.defaults.depth_format = SG_PIXELFORMAT_DEPTH_STENCIL;
    environment.defaults.sample_count = wgf_platform_priv_get_sample_count();
    return environment;
}

sg_swapchain wgf_platform_priv_get_swapchain(void)
{
    sg_swapchain swapchain;
    memset(&swapchain, 0, sizeof(swapchain));
    swapchain.width = desc.width;
    swapchain.height = desc.height;
    swapchain.sample_count = wgf_platform_priv_get_sample_count();
    swapchain.color_format = SG_PIXELFORMAT_RGBA8;
    swapchain.depth_format = SG_PIXELFORMAT_DEPTH_STENCIL;
    return swapchain;
}

void wgf_platform_priv_headless_set_dpi_scale(float scale)
{
    dpi_scale = scale >= 1.0f ? scale : 1.0f;
}

void wgf_platform_priv_headless_set_framebuffer(int width, int height)
{
    desc.width = width;
    desc.height = height;
}

double wgf_platform_priv_get_frame_duration(void)
{
    return frame_duration;
}

bool wgf_platform_priv_pace(double wait)
{
    if (paced && wait > 0.0) wgf_core_priv_os_sleep(wait); /* an autopilot's run doesn't wait */
    return true;
}

bool wgf_platform_priv_set_icon(const unsigned char *rgba, int size, int width, int height)
{
    (void)rgba; /* no window to show it on: accepted, stored nowhere */
    (void)size;
    (void)width;
    (void)height;
    return true;
}

void wgf_platform_priv_set_title(const char *title)
{
    (void)title;
}

bool wgf_platform_priv_set_size(int width, int height)
{
    desc.width = width;
    desc.height = height;
    return true;
}

void wgf_platform_priv_set_turned_size(int width, int height)
{
    wgf_platform_priv_set_size(width, height);
}

bool wgf_platform_priv_get_unopened_size(int *width, int *height)
{
    (void)width, (void)height;
    return false;
}

bool wgf_platform_priv_has_fullscreen(void)
{
    return false;
}

void wgf_platform_priv_set_fullscreen(bool on)
{
    fullscreen = on;
}

bool wgf_platform_priv_is_fullscreen(void)
{
    return fullscreen;
}

void wgf_platform_priv_set_visible(bool shown)
{
    visible = shown;
}

bool wgf_platform_priv_is_visible(void)
{
    return visible;
}

void wgf_platform_priv_set_style(bool resizable, bool decorated)
{
    (void)resizable;
    (void)decorated;
}

static bool unfocused; /* a test's: the window looked away from */

void wgf_platform_priv_set_test_focused(bool focused)
{
    unfocused = !focused;
}

bool wgf_platform_priv_is_focused(void)
{
    return !unfocused;
}

void wgf_platform_priv_lock_mouse(bool locked)
{
    mouse_locked = locked;
}

bool wgf_platform_priv_is_mouse_locked(void)
{
    return mouse_locked;
}

void wgf_platform_priv_show_mouse(bool shown)
{
    (void)shown;
}

void wgf_platform_priv_mark(const char *name)
{
    (void)name;
}

void wgf_platform_priv_set_paced(bool paced_frames)
{
    paced = paced_frames;
}

/* For tests: a clipboard of its own, a URL taken as opened, and a desktop's device. */
static char clipboard[1024];

void wgf_platform_priv_set_cursor(int cursor)
{
    (void)cursor; /* no window to show it on */
}

void wgf_platform_priv_set_clipboard(const char *text)
{
    size_t n = strlen(text);
    if (n >= sizeof(clipboard)) n = sizeof(clipboard) - 1;
    memcpy(clipboard, text, n);
    clipboard[n] = '\0';
}

const char *wgf_platform_priv_get_clipboard(void)
{
    return clipboard;
}

bool wgf_platform_priv_open_url(const char *url)
{
    (void)url;
    return true; /* nothing to open it in: as if opened */
}

static bool keyboard_shown;

void wgf_platform_priv_show_keyboard(bool shown, float x, float y, float height)
{
    (void)x;
    (void)y;
    (void)height;
    keyboard_shown = shown;
}

bool wgf_platform_priv_is_keyboard_shown(void)
{
    return keyboard_shown;
}

bool wgf_platform_priv_has_touch(void)
{
    return false;
}

bool wgf_platform_priv_has_fine_pointer(void)
{
    return true;
}

int wgf_platform_priv_get_os(void)
{
#if defined(_WIN32)
    return 2;
#elif defined(__APPLE__)
    return 3;
#else
    return 1;
#endif
}

/* A desktop's window isn't covered except by what a test sets, and it isn't turned: its shape is
 * its orientation. */
static int safe_insets[4];

void wgf_platform_priv_headless_set_safe_insets(int top, int right, int bottom, int left)
{
    safe_insets[0] = top;
    safe_insets[1] = right;
    safe_insets[2] = bottom;
    safe_insets[3] = left;
}

void wgf_platform_priv_get_safe_insets(int insets[4])
{
    int i;
    for (i = 0; i < 4; i++) insets[i] = safe_insets[i];
}

bool wgf_platform_priv_request_orientation(int orientation)
{
    (void)orientation;
    return false;
}

int wgf_platform_priv_get_orientation_lock(void)
{
    return 0;
}

bool wgf_platform_priv_can_lock_orientation(void)
{
    return false;
}

/* No GPU to lose: a test's loss alone, and its restores. */
static bool gpu_lost;
static unsigned gpu_restores;

void wgf_platform_priv_headless_set_gpu_lost(bool lost)
{
    if (gpu_lost && !lost) gpu_restores++;
    gpu_lost = lost;
}

bool wgf_platform_priv_gpu_is_lost(void)
{
    return gpu_lost;
}

unsigned wgf_platform_priv_gpu_get_restores(void)
{
    return gpu_restores;
}

void wgf_platform_priv_gpu_frame_sent(void)
{
}

bool wgf_platform_priv_gpu_is_ready(void)
{
    return true;
}
