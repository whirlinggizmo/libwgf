#include "wgf_platform_priv.h"

#include <android/log.h>
#include <android/native_activity.h>
#include <android/native_window.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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
 * gives core what the activity started the process with: its APK's files, its directories, and
 * its arguments, which main receives too. Started with
 *
 *     adb shell am start -n <package>/android.app.NativeActivity --es args "--count=400" --es size 1280x720
 *
 * "args" are its arguments, as a desktop's command line ("--name=value", at spaces), and "size"
 * its drawing surface's size in pixels, which Android scales to fill the screen (as helix's
 * spike measured at a fixed size): without it, the surface is the screen's. What the
 * application prints is in logcat, tagged stdout. */

int main(int argc, char *argv[]); /* the application's */

static sapp_desc started;
static bool has_started;

bool (*wgf_platform_priv_android_input)(const AInputEvent *event);

static pthread_key_t attached;
static bool has_key;

static void detach(void *vm)
{
    (*(JavaVM *)vm)->DetachCurrentThread((JavaVM *)vm);
}

void *wgf_platform_priv_android_java(void)
{
    const ANativeActivity *activity = sapp_android_get_native_activity();
    JNIEnv *env = NULL;
    JavaVM *vm;
    if (activity == NULL) return NULL;
    vm = activity->vm;
    if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) == JNI_OK) return env;
    if ((*vm)->AttachCurrentThread(vm, &env, NULL) != JNI_OK) return NULL;
    if (!has_key) has_key = pthread_key_create(&attached, detach) == 0;
    if (has_key) pthread_setspecific(attached, vm);
    return env;
}

/* Each input event, offered to libwgf's own reader (the pads) before sokol_app reads it. */
static bool offer_input(const void *event)
{
    return wgf_platform_priv_android_input != NULL && wgf_platform_priv_android_input((const AInputEvent *)event);
}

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

#define ARGS_MAX 32

static int surface_width, surface_height; /* "size", or 0: the screen's */
static char extra_args[2048];

/* The activity's intent's string extra `key` into `out` ("" without one), through Java. */
static void intent_extra(const ANativeActivity *activity, const char *key, char *out, size_t out_size)
{
    JNIEnv *env = activity->env;
    jobject intent;
    jstring name, value;
    out[0] = '\0';
    intent = (*env)->CallObjectMethod(env, activity->clazz,
                                      (*env)->GetMethodID(env, (*env)->GetObjectClass(env, activity->clazz),
                                                          "getIntent", "()Landroid/content/Intent;"));
    if ((*env)->ExceptionCheck(env) || intent == NULL) {
        (*env)->ExceptionClear(env);
        return;
    }
    name = (*env)->NewStringUTF(env, key);
    value = (jstring)(*env)->CallObjectMethod(
        env, intent,
        (*env)->GetMethodID(env, (*env)->GetObjectClass(env, intent), "getStringExtra",
                            "(Ljava/lang/String;)Ljava/lang/String;"),
        name);
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        value = NULL;
    }
    if (value != NULL) {
        const char *text = (*env)->GetStringUTFChars(env, value, NULL);
        if (text != NULL) {
            snprintf(out, out_size, "%s", text);
            (*env)->ReleaseStringUTFChars(env, value, text);
        }
        (*env)->DeleteLocalRef(env, value);
    }
    (*env)->DeleteLocalRef(env, name);
    (*env)->DeleteLocalRef(env, intent);
}

/* What the application prints (stdout), into logcat a line at a time, from a thread of its own:
 * an application's stdout goes nowhere on Android. libwgf's log goes to logcat itself. */
static void *forward_stdout(void *read_end)
{
    FILE *in = fdopen((int)(intptr_t)read_end, "r");
    char line[1024];
    while (in != NULL && fgets(line, sizeof(line), in) != NULL) {
        const size_t n = strlen(line);
        if (n > 0 && line[n - 1] == '\n') line[n - 1] = '\0';
        __android_log_write(ANDROID_LOG_INFO, "stdout", line);
    }
    return NULL;
}

static void stdout_to_logcat(void)
{
    int ends[2];
    pthread_t thread;
    if (pipe(ends) != 0) return;
    setvbuf(stdout, NULL, _IOLBF, 0);
    dup2(ends[1], STDOUT_FILENO);
    close(ends[1]);
    if (pthread_create(&thread, NULL, forward_stdout, (void *)(intptr_t)ends[0]) == 0) pthread_detach(thread);
}

sapp_desc sokol_main(int argc, char *argv[])
{
    static char name[] = "libwgf";
    static char *args[ARGS_MAX + 2] = {name, NULL};
    int count = 1;
    const ANativeActivity *activity = sapp_android_get_native_activity();
    (void)argc, (void)argv; /* sokol passes none */
    if (activity != NULL) {
        char size[64];
        char *at = extra_args;
        stdout_to_logcat();
        intent_extra(activity, "args", extra_args, sizeof(extra_args));
        intent_extra(activity, "size", size, sizeof(size));
        if (size[0] != '\0' && (sscanf(size, "%dx%d", &surface_width, &surface_height) != 2 || surface_width <= 0 ||
                                 surface_height <= 0 || surface_width > 16384 || surface_height > 16384)) {
            surface_width = surface_height = 0;
        }
        /* its files in the APK, its own directories, and its arguments, before main asks for any */
        wgf_core_priv_os_android_start(activity->assetManager, activity->internalDataPath, extra_args);
        if (size[0] != '\0' && surface_width == 0) {
            wgf_log_warn("wgf_platform: the intent's size \"%s\" isn't WIDTHxHEIGHT: the screen's", size);
        }
        /* main's own arguments too, the copy split at spaces */
        while (*at != '\0' && count <= ARGS_MAX) {
            while (*at == ' ') *at++ = '\0';
            if (*at == '\0') break;
            args[count++] = at;
            while (*at != '\0' && *at != ' ') at++;
        }
        args[count] = NULL;
    }
    main(count, args);
    if (!has_started) {
        wgf_log_error("wgf_platform: the application's main returned without calling wgf_app_run");
        started = (sapp_desc){0};
        started.init_cb = quit_at_once;
        started.frame_cb = quit_at_once;
    }
    started.android.native_event_cb = offer_input;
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

/* Before each frame: the application's vsync on the surface (sokol doesn't set it on Android),
 * and the intent's size, set on the window's buffers each time Android gives the activity a
 * window (once, and again after it was paused). sokol_app reads its framebuffer's size from the
 * surface each frame. */
void wgf_platform_priv_sokol_poll(void (*deliver)(const sapp_event *event))
{
    static ANativeWindow *sized;
    ANativeWindow *window;
    (void)deliver; /* sokol_app delivers every event itself */
    wgf_platform_priv_android_apply_vsync();
    if (surface_width == 0) return;
    window = wgf_platform_priv_android_window();
    if (window != NULL && window != sized) {
        ANativeWindow_setBuffersGeometry(window, surface_width, surface_height, 0);
        sized = window;
    }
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
