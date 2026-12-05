#include "wgf_platform_priv.h"

#include <android/native_activity.h>

#include "sokol_app.h"
#include "sokol_app_utils.h"
#include "wgf_core_os_priv.h"
#include "wgf_log.h"
#include "wgf_time.h"

/* The window on Android, where it is the activity's whole screen: what differs from the
 * desktop and the web. sokol_app owns the entry on Android (NativeActivity): it calls
 * sokol_main when the activity is created, and refuses SOKOL_NO_ENTRY. So sokol_main is
 * here: it calls the application's main, whose wgf_app_run returns with its window
 * described (wgf_platform_priv_sokol_start), as on the web, and sokol_app then runs it. First it
 * gives core what the activity started the process with: its APK's files and its directories. */

int main(int argc, char *argv[]); /* the application's */

static sapp_desc started;
static bool has_started;

void wgf_platform_priv_sokol_start(const sapp_desc *app)
{
    started = *app;
    has_started = true;
}

/* An application that returned without running: a window that quits at once, said why. */
static void quit_at_once(void)
{
    sapp_request_quit();
}

sapp_desc sokol_main(int argc, char *argv[])
{
    static char name[] = "libwgf";
    static char *args[] = {name, NULL};
    const ANativeActivity *activity = sapp_android_get_native_activity();
    (void)argc, (void)argv; /* sokol passes none */
    /* its files in the APK, and its own directories, before the application's main asks for any */
    if (activity != NULL) wgf_core_priv_os_android_start(activity->assetManager, activity->internalDataPath);
    main(1, args);
    if (!has_started) {
        wgf_log_error("wgf_platform: the application's main returned without calling wgf_app_run");
        started = (sapp_desc){0};
        started.init_cb = quit_at_once;
        started.frame_cb = quit_at_once;
    }
    return started;
}

void wgf_platform_priv_sokol_hold(bool hold)
{
    (void)hold; /* sokol_app runs the activity after main returned, until Android ends it */
}

bool wgf_platform_priv_get_unopened_size(int *width, int *height)
{
    (void)width, (void)height;
    return false; /* the screen's, once it opens */
}

/* The screen is the window: it isn't sized, moved, or put on another display. */
bool wgf_platform_priv_set_size(int width, int height)
{
    (void)width, (void)height;
    return true;
}

void wgf_platform_priv_set_turned_size(int width, int height)
{
    (void)width, (void)height;
}

bool wgf_platform_priv_can_quit(void)
{
    return true; /* the activity finishes, back to what started it */
}

bool wgf_platform_priv_set_position(int x, int y)
{
    (void)x, (void)y;
    return false;
}

bool wgf_platform_priv_get_position(int *x, int *y)
{
    *x = *y = 0;
    return false;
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
    const float scale = wgf_platform_priv_get_dpi_scale();
    *x = *y = *width = *height = 0;
    if (monitor != 0) return false;
    *width = (int)((float)sapp_width() / scale + 0.5f);
    *height = (int)((float)sapp_height() / scale + 0.5f);
    return true;
}

const char *wgf_platform_priv_get_monitor_name(int monitor)
{
    return monitor == 0 ? "screen" : "";
}

bool wgf_platform_priv_has_fullscreen(void)
{
    return true;
}

bool wgf_platform_priv_is_focused(void)
{
    return sapp_window_focused();
}

/* Sleep until the frame is due, yielding for the last moment, since OS sleeps
 * overshoot by up to a millisecond or two. */
bool wgf_platform_priv_pace(double wait)
{
    const double spin = 0.002;
    const double deadline = wgf_time_get_seconds() + wait;
    for (;;) {
        const double remaining = deadline - wgf_time_get_seconds();
        if (remaining <= 0.0) return true;
        wgf_core_priv_os_sleep(remaining > spin ? remaining - spin : 0.0);
    }
}

void wgf_platform_priv_mark(const char *name)
{
    (void)name;
}

/* ---- the system's browser, and the device ------------------------------------------- */

bool wgf_platform_priv_open_url(const char *url)
{
    (void)url;
    return false; /* an intent, through Java: not yet */
}

static bool keyboard_shown;

void wgf_platform_priv_show_keyboard(bool shown, float x, float y, float height)
{
    (void)x;
    (void)y;
    (void)height;
    if (shown != keyboard_shown) sapp_show_keyboard(shown);
    keyboard_shown = shown;
}

bool wgf_platform_priv_is_keyboard_shown(void)
{
    return keyboard_shown;
}

void wgf_platform_priv_sokol_poll(void (*deliver)(const sapp_event *event))
{
    (void)deliver; /* sokol_app delivers every event itself */
}

bool wgf_platform_priv_has_touch(void)
{
    return true;
}

bool wgf_platform_priv_has_fine_pointer(void)
{
    return false; /* a mouse may be plugged in, which this doesn't tell yet */
}

int wgf_platform_priv_get_os(void)
{
    return 5;
}

/* The status and navigation bars' insets, and the orientation lock, aren't read yet: the
 * whole screen, and the manifest's orientation. */
void wgf_platform_priv_get_safe_insets(int insets[4])
{
    insets[0] = insets[1] = insets[2] = insets[3] = 0;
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

/* sokol_app keeps its EGL context while the activity is paused. */
bool wgf_platform_priv_gpu_is_lost(void)
{
    return false;
}

unsigned wgf_platform_priv_gpu_get_restores(void)
{
    return 0;
}
