#include "wgf_platform_priv.h"

#include <android/input.h>
#include <android/keycodes.h>
#include <android/log.h>
#include <android/looper.h>
#include <fcntl.h>
#include <android/native_activity.h>
#include <android/native_window.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "sokol_app.h"
#include "sokol_app_utils.h"
#include "wgf_core_os_priv.h"
#include "wgf_log.h"
#include "wgf_time.h"
#include "wgf_window.h"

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
 * spike measured at a fixed size): without it, the surface is the screen's. "autopilot" names an
 * autopilot file, set as LIBWGF_AUTOPILOT, as a tool sets it on the desktop: a relative path is
 * read from the APK (wgf_app_autopilot_native.c). What the application prints is in logcat,
 * tagged stdout. */

int main(int argc, char *argv[]); /* the application's */

static sapp_desc started;
static bool has_started;

static void read_window_state(void);
static int screen_size[2]; /* the decor view's, in the screen's pixels */
static atomic_bool immersive_wanted, immersive_shown; /* immersive mode's, below */
static bool thrown(JNIEnv *env);
static jobject activity_object(JNIEnv *env, jobject object, const char *method, const char *signature);
static void start_ui_thread(const ANativeActivity *activity, bool immersive);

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

/* ---- keys: sokol_app reads none on Android but Back ------------------------------------- */

/* Android's key code as sokol's, or 0 for one left to Android (Back, volume, the media keys). */
static int key_of(int32_t code)
{
    if (code >= AKEYCODE_A && code <= AKEYCODE_Z) return SAPP_KEYCODE_A + (code - AKEYCODE_A);
    if (code >= AKEYCODE_0 && code <= AKEYCODE_9) return SAPP_KEYCODE_0 + (code - AKEYCODE_0);
    if (code >= AKEYCODE_F1 && code <= AKEYCODE_F12) return SAPP_KEYCODE_F1 + (code - AKEYCODE_F1);
    if (code >= AKEYCODE_NUMPAD_0 && code <= AKEYCODE_NUMPAD_9) {
        return SAPP_KEYCODE_KP_0 + (code - AKEYCODE_NUMPAD_0);
    }
    switch (code) {
        case AKEYCODE_SPACE: return SAPP_KEYCODE_SPACE;
        case AKEYCODE_ENTER: return SAPP_KEYCODE_ENTER;
        case AKEYCODE_TAB: return SAPP_KEYCODE_TAB;
        case AKEYCODE_DEL: return SAPP_KEYCODE_BACKSPACE; /* Android's DEL is backspace */
        case AKEYCODE_FORWARD_DEL: return SAPP_KEYCODE_DELETE;
        case AKEYCODE_ESCAPE: return SAPP_KEYCODE_ESCAPE;
        case AKEYCODE_DPAD_UP: return SAPP_KEYCODE_UP;
        case AKEYCODE_DPAD_DOWN: return SAPP_KEYCODE_DOWN;
        case AKEYCODE_DPAD_LEFT: return SAPP_KEYCODE_LEFT;
        case AKEYCODE_DPAD_RIGHT: return SAPP_KEYCODE_RIGHT;
        case AKEYCODE_SHIFT_LEFT: return SAPP_KEYCODE_LEFT_SHIFT;
        case AKEYCODE_SHIFT_RIGHT: return SAPP_KEYCODE_RIGHT_SHIFT;
        case AKEYCODE_CTRL_LEFT: return SAPP_KEYCODE_LEFT_CONTROL;
        case AKEYCODE_CTRL_RIGHT: return SAPP_KEYCODE_RIGHT_CONTROL;
        case AKEYCODE_ALT_LEFT: return SAPP_KEYCODE_LEFT_ALT;
        case AKEYCODE_ALT_RIGHT: return SAPP_KEYCODE_RIGHT_ALT;
        case AKEYCODE_META_LEFT: return SAPP_KEYCODE_LEFT_SUPER;
        case AKEYCODE_META_RIGHT: return SAPP_KEYCODE_RIGHT_SUPER;
        case AKEYCODE_COMMA: return SAPP_KEYCODE_COMMA;
        case AKEYCODE_PERIOD: return SAPP_KEYCODE_PERIOD;
        case AKEYCODE_MINUS: return SAPP_KEYCODE_MINUS;
        case AKEYCODE_EQUALS: return SAPP_KEYCODE_EQUAL;
        case AKEYCODE_LEFT_BRACKET: return SAPP_KEYCODE_LEFT_BRACKET;
        case AKEYCODE_RIGHT_BRACKET: return SAPP_KEYCODE_RIGHT_BRACKET;
        case AKEYCODE_BACKSLASH: return SAPP_KEYCODE_BACKSLASH;
        case AKEYCODE_SEMICOLON: return SAPP_KEYCODE_SEMICOLON;
        case AKEYCODE_APOSTROPHE: return SAPP_KEYCODE_APOSTROPHE;
        case AKEYCODE_SLASH: return SAPP_KEYCODE_SLASH;
        case AKEYCODE_GRAVE: return SAPP_KEYCODE_GRAVE_ACCENT;
        case AKEYCODE_PAGE_UP: return SAPP_KEYCODE_PAGE_UP;
        case AKEYCODE_PAGE_DOWN: return SAPP_KEYCODE_PAGE_DOWN;
        case AKEYCODE_MOVE_HOME: return SAPP_KEYCODE_HOME;
        case AKEYCODE_MOVE_END: return SAPP_KEYCODE_END;
        case AKEYCODE_INSERT: return SAPP_KEYCODE_INSERT;
        case AKEYCODE_CAPS_LOCK: return SAPP_KEYCODE_CAPS_LOCK;
        case AKEYCODE_SCROLL_LOCK: return SAPP_KEYCODE_SCROLL_LOCK;
        case AKEYCODE_NUM_LOCK: return SAPP_KEYCODE_NUM_LOCK;
        case AKEYCODE_SYSRQ: return SAPP_KEYCODE_PRINT_SCREEN;
        case AKEYCODE_BREAK: return SAPP_KEYCODE_PAUSE;
        case AKEYCODE_MENU: return SAPP_KEYCODE_MENU;
        case AKEYCODE_NUMPAD_DIVIDE: return SAPP_KEYCODE_KP_DIVIDE;
        case AKEYCODE_NUMPAD_MULTIPLY: return SAPP_KEYCODE_KP_MULTIPLY;
        case AKEYCODE_NUMPAD_SUBTRACT: return SAPP_KEYCODE_KP_SUBTRACT;
        case AKEYCODE_NUMPAD_ADD: return SAPP_KEYCODE_KP_ADD;
        case AKEYCODE_NUMPAD_DOT: return SAPP_KEYCODE_KP_DECIMAL;
        case AKEYCODE_NUMPAD_ENTER: return SAPP_KEYCODE_KP_ENTER;
        case AKEYCODE_NUMPAD_EQUALS: return SAPP_KEYCODE_KP_EQUAL;
        default: return 0;
    }
}

static unsigned modifiers_of(int32_t meta)
{
    return ((meta & AMETA_SHIFT_ON) ? SAPP_MODIFIER_SHIFT : 0u) | ((meta & AMETA_CTRL_ON) ? SAPP_MODIFIER_CTRL : 0u) |
           ((meta & AMETA_ALT_ON) ? SAPP_MODIFIER_ALT : 0u) | ((meta & AMETA_META_ON) ? SAPP_MODIFIER_SUPER : 0u);
}

/* The character a key down types, through Java (KeyEvent.getUnicodeChar, which the NDK lacks,
 * with the keyboard's own layout); 0 for none. */
static uint32_t typed_char(const AInputEvent *event)
{
    JNIEnv *env = (JNIEnv *)wgf_platform_priv_android_java();
    jclass class;
    jobject key;
    jint typed = 0;
    if (env == NULL) return 0;
    class = (*env)->FindClass(env, "android/view/KeyEvent");
    if (class == NULL || (*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        return 0;
    }
    key = (*env)->NewObject(env, class, (*env)->GetMethodID(env, class, "<init>", "(JJIIIIIIII)V"),
                            (jlong)(AKeyEvent_getDownTime(event) / 1000000),
                            (jlong)(AKeyEvent_getEventTime(event) / 1000000), (jint)AKeyEvent_getAction(event),
                            (jint)AKeyEvent_getKeyCode(event), (jint)AKeyEvent_getRepeatCount(event),
                            (jint)AKeyEvent_getMetaState(event), (jint)AInputEvent_getDeviceId(event),
                            (jint)AKeyEvent_getScanCode(event), (jint)AKeyEvent_getFlags(event),
                            (jint)AInputEvent_getSource(event));
    if (key != NULL && !(*env)->ExceptionCheck(env)) {
        typed = (*env)->CallIntMethod(env, key, (*env)->GetMethodID(env, class, "getUnicodeChar", "()I"));
    }
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        typed = 0;
    }
    if (key != NULL) (*env)->DeleteLocalRef(env, key);
    (*env)->DeleteLocalRef(env, class);
    return typed > 0 ? (uint32_t)typed : 0; /* a dead key's accent is negative: left out */
}

/* A key from a keyboard: its down and up, and on a down the character it types (but a control
 * character, which is conveyed by the key's own event). Consumed unless it is left to Android. */
static bool on_key(const AInputEvent *event)
{
    const int32_t action = AKeyEvent_getAction(event);
    const int key = key_of(AKeyEvent_getKeyCode(event));
    const unsigned modifiers = modifiers_of(AKeyEvent_getMetaState(event));
    const bool repeat = AKeyEvent_getRepeatCount(event) > 0;
    uint32_t typed;
    if (key == 0 || action == AKEY_EVENT_ACTION_MULTIPLE) return false;
    if (action == AKEY_EVENT_ACTION_UP) {
        return wgf_platform_priv_android_key(SAPP_EVENTTYPE_KEY_UP, key, modifiers, false);
    }
    if (!wgf_platform_priv_android_key(SAPP_EVENTTYPE_KEY_DOWN, key, modifiers, repeat)) return false;
    typed = typed_char(event);
    if (typed >= 32 && typed != 127) wgf_platform_priv_android_key(SAPP_EVENTTYPE_CHAR, (int)typed, modifiers, repeat);
    return true;
}

/* Each input event, offered to libwgf's own readers (the pads, then a keyboard's keys) before
 * sokol_app reads it. */
static bool offer_input(const void *native)
{
    const AInputEvent *event = (const AInputEvent *)native;
    if (wgf_platform_priv_android_input != NULL && wgf_platform_priv_android_input(event)) return true;
    return AInputEvent_getType(event) == AINPUT_EVENT_TYPE_KEY && on_key(event);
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
    int count = 1, code;
    const ANativeActivity *activity = sapp_android_get_native_activity();
    (void)argc, (void)argv; /* sokol passes none */
    if (activity != NULL) {
        char size[64];
        static char autopilot[1024];
        char *at = extra_args;
        stdout_to_logcat();
        intent_extra(activity, "args", extra_args, sizeof(extra_args));
        intent_extra(activity, "size", size, sizeof(size));
        intent_extra(activity, "autopilot", autopilot, sizeof(autopilot));
        if (autopilot[0] != '\0') setenv("LIBWGF_AUTOPILOT", autopilot, 1); /* a tool's run */
        if (size[0] != '\0' && (sscanf(size, "%dx%d", &surface_width, &surface_height) != 2 || surface_width <= 0 ||
                                 surface_height <= 0 || surface_width > 16384 || surface_height > 16384)) {
            surface_width = surface_height = 0;
        }
        /* its files in the APK, its own directories, and its arguments, before main asks for any */
        wgf_core_priv_os_android_start(activity->assetManager, activity->internalDataPath, extra_args);
        wgf_core_priv_os_android_set_vm(activity->vm);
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
    code = main(count, args);
    if (!has_started) { /* a test's main returns, its code read from here (tools/run_adb.py --apk) */
        wgf_log_error("wgf_platform: the application's main returned %d without calling wgf_app_run", code);
        started = (sapp_desc){0};
        started.init_cb = quit_at_once;
        started.frame_cb = quit_at_once;
    }
    started.android.native_event_cb = offer_input;
    if (activity != NULL) start_ui_thread(activity, started.fullscreen);
    return started;
}

/* ---- immersive mode, on the activity's thread ------------------------------------------------ */

/* Android hides its bars only on the activity's own thread, which runs sokol_main and the
 * activity's callbacks, not frames. sokol_main registers a pipe with that thread's looper, so a
 * byte written to it from any thread runs apply_immersive there (as sokol_app signals its own
 * thread). It is applied at the start, on each change, and as the activity regains focus, after
 * which Android may have shown the bars again. */
static int ui_pipe[2] = {-1, -1};

static void apply_immersive(JNIEnv *env, jobject activity)
{
    /* View.SYSTEM_UI_FLAG_: LAYOUT_STABLE, LAYOUT_HIDE_NAVIGATION, LAYOUT_FULLSCREEN, HIDE_NAVIGATION,
       FULLSCREEN, IMMERSIVE_STICKY */
    const bool wanted = atomic_load(&immersive_wanted);
    const jint flags = wanted ? 0x100 | 0x200 | 0x400 | 0x2 | 0x4 | 0x1000 : 0;
    jobject window = activity_object(env, activity, "getWindow", "()Landroid/view/Window;");
    jobject view = window != NULL ? activity_object(env, window, "getDecorView", "()Landroid/view/View;") : NULL;
    jobject layout =
        window != NULL ? activity_object(env, window, "getAttributes", "()Landroid/view/WindowManager$LayoutParams;")
                       : NULL;
    if (layout != NULL) { /* a cutout's strip drawn into (SHORT_EDGES), or left (DEFAULT): API 28 */
        jclass class = (*env)->GetObjectClass(env, layout);
        jfieldID mode = (*env)->GetFieldID(env, class, "layoutInDisplayCutoutMode", "I");
        if (!thrown(env) && mode != NULL) {
            jclass window_class = (*env)->GetObjectClass(env, window);
            (*env)->SetIntField(env, layout, mode, wanted ? 1 : 0);
            (*env)->CallVoidMethod(
                env, window,
                (*env)->GetMethodID(env, window_class, "setAttributes", "(Landroid/view/WindowManager$LayoutParams;)V"),
                layout);
            thrown(env);
            (*env)->DeleteLocalRef(env, window_class);
        }
        (*env)->DeleteLocalRef(env, class);
        (*env)->DeleteLocalRef(env, layout);
    }
    if (view != NULL) {
        jclass class = (*env)->GetObjectClass(env, view);
        (*env)->CallVoidMethod(env, view, (*env)->GetMethodID(env, class, "setSystemUiVisibility", "(I)V"), flags);
        if (!thrown(env)) atomic_store(&immersive_shown, wanted);
        (*env)->DeleteLocalRef(env, class);
        (*env)->DeleteLocalRef(env, view);
    }
    if (window != NULL) (*env)->DeleteLocalRef(env, window);
}

/* The activity's thread, woken by the pipe. */
static int on_ui_thread(int fd, int events, void *data)
{
    const ANativeActivity *activity = sapp_android_get_native_activity();
    char drained[16];
    (void)events, (void)data;
    while (read(fd, drained, sizeof(drained)) > 0) {
    }
    if (activity != NULL) apply_immersive(activity->env, activity->clazz);
    return 1; /* the pipe is still watched */
}

static void post_to_ui(void)
{
    const char wake = 1;
    if (ui_pipe[1] >= 0 && write(ui_pipe[1], &wake, 1) < 0) {
        /* full: a wake is already waiting */
    }
}

/* In sokol_main, on the activity's thread: the pipe, and the start's state applied. */
static void start_ui_thread(const ANativeActivity *activity, bool immersive)
{
    ALooper *looper = ALooper_forThread();
    atomic_store(&immersive_wanted, immersive);
    if (looper != NULL && pipe(ui_pipe) == 0) {
        fcntl(ui_pipe[0], F_SETFL, O_NONBLOCK);
        fcntl(ui_pipe[1], F_SETFL, O_NONBLOCK);
        ALooper_addFd(looper, ui_pipe[0], ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT, on_ui_thread, NULL);
    }
    apply_immersive(activity->env, activity->clazz);
}

void wgf_platform_priv_android_set_immersive(bool immersive)
{
    atomic_store(&immersive_wanted, immersive);
    post_to_ui();
}

bool wgf_platform_priv_android_is_immersive(void)
{
    return atomic_load(&immersive_shown);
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

/* Java's answer was an exception: cleared, and true. */
static bool thrown(JNIEnv *env)
{
    if (!(*env)->ExceptionCheck(env)) return false;
    (*env)->ExceptionClear(env);
    return true;
}

/* An object method without arguments, returning an object (a local
 * reference), or NULL. */
static jobject activity_object(JNIEnv *env, jobject object, const char *method, const char *signature)
{
    jclass class = (*env)->GetObjectClass(env, object);
    jmethodID id = (*env)->GetMethodID(env, class, method, signature);
    jobject result = id != NULL ? (*env)->CallObjectMethod(env, object, id) : NULL;
    (*env)->DeleteLocalRef(env, class);
    if (thrown(env)) return NULL;
    return result;
}

/* An ACTION_VIEW intent for the URL, started from the activity: the system's browser, or the
 * application that opens that kind of link. */
bool wgf_platform_priv_open_url(const char *url)
{
    JNIEnv *env = (JNIEnv *)wgf_platform_priv_android_java();
    const ANativeActivity *activity = sapp_android_get_native_activity();
    jclass uri_class, intent_class;
    jstring text, action;
    jobject uri = NULL, intent = NULL;
    bool started = false;
    if (env == NULL || activity == NULL) return false;
    uri_class = (*env)->FindClass(env, "android/net/Uri");
    intent_class = (*env)->FindClass(env, "android/content/Intent");
    if (thrown(env) || uri_class == NULL || intent_class == NULL) return false;
    text = (*env)->NewStringUTF(env, url);
    action = (*env)->NewStringUTF(env, "android.intent.action.VIEW");
    if (text != NULL && action != NULL) {
        uri = (*env)->CallStaticObjectMethod(
            env, uri_class,
            (*env)->GetStaticMethodID(env, uri_class, "parse", "(Ljava/lang/String;)Landroid/net/Uri;"), text);
    }
    if (!thrown(env) && uri != NULL) {
        intent = (*env)->NewObject(
            env, intent_class,
            (*env)->GetMethodID(env, intent_class, "<init>", "(Ljava/lang/String;Landroid/net/Uri;)V"), action, uri);
    }
    if (!thrown(env) && intent != NULL) {
        jclass class = (*env)->GetObjectClass(env, activity->clazz);
        (*env)->CallVoidMethod(env, activity->clazz,
                               (*env)->GetMethodID(env, class, "startActivity", "(Landroid/content/Intent;)V"), intent);
        (*env)->DeleteLocalRef(env, class);
        started = !thrown(env); /* ActivityNotFoundException: the link isn't opened by any application */
    }
    if (intent != NULL) (*env)->DeleteLocalRef(env, intent);
    if (uri != NULL) (*env)->DeleteLocalRef(env, uri);
    if (action != NULL) (*env)->DeleteLocalRef(env, action);
    if (text != NULL) (*env)->DeleteLocalRef(env, text);
    (*env)->DeleteLocalRef(env, intent_class);
    (*env)->DeleteLocalRef(env, uri_class);
    return started;
}

static bool keyboard_shown;

/* The on-screen keyboard, through Java's InputMethodManager: NativeActivity's own call
 * (ANativeActivity_showSoftInput, sokol_app's) doesn't show it. Shown for the activity's window
 * (showSoftInput on its decor view, else toggleSoftInput, as the view isn't a text editor), hidden
 * from its window. Its keys arrive as a keyboard's (on_key), as NativeActivity doesn't provide an input
 * connection for an IME to type through. */
static void soft_keyboard(bool shown)
{
    JNIEnv *env = (JNIEnv *)wgf_platform_priv_android_java();
    const ANativeActivity *activity = sapp_android_get_native_activity();
    jobject name, manager = NULL, window = NULL, view = NULL;
    jclass class;
    if (env == NULL || activity == NULL) return;
    name = (*env)->NewStringUTF(env, "input_method");
    class = (*env)->GetObjectClass(env, activity->clazz);
    if (name != NULL) {
        manager = (*env)->CallObjectMethod(
            env, activity->clazz,
            (*env)->GetMethodID(env, class, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;"), name);
    }
    (*env)->DeleteLocalRef(env, class);
    if (thrown(env)) manager = NULL;
    window = activity_object(env, activity->clazz, "getWindow", "()Landroid/view/Window;");
    view = window != NULL ? activity_object(env, window, "getDecorView", "()Landroid/view/View;") : NULL;
    if (manager != NULL && view != NULL) {
        jclass imm = (*env)->GetObjectClass(env, manager);
        if (shown) {
            const jboolean done = (*env)->CallBooleanMethod(
                env, manager, (*env)->GetMethodID(env, imm, "showSoftInput", "(Landroid/view/View;I)Z"), view, 0);
            if (thrown(env) || !done) {
                (*env)->CallVoidMethod(env, manager, (*env)->GetMethodID(env, imm, "toggleSoftInput", "(II)V"),
                                       (jint)2 /* SHOW_FORCED */, (jint)0);
                thrown(env);
            }
        } else {
            jobject token = activity_object(env, view, "getWindowToken", "()Landroid/os/IBinder;");
            if (token != NULL) {
                (*env)->CallBooleanMethod(
                    env, manager,
                    (*env)->GetMethodID(env, imm, "hideSoftInputFromWindow", "(Landroid/os/IBinder;I)Z"), token, 0);
                thrown(env);
                (*env)->DeleteLocalRef(env, token);
            }
        }
        (*env)->DeleteLocalRef(env, imm);
    }
    if (view != NULL) (*env)->DeleteLocalRef(env, view);
    if (window != NULL) (*env)->DeleteLocalRef(env, window);
    if (manager != NULL) (*env)->DeleteLocalRef(env, manager);
    if (name != NULL) (*env)->DeleteLocalRef(env, name);
}

void wgf_platform_priv_show_keyboard(bool shown, float x, float y, float height)
{
    (void)x;
    (void)y;
    (void)height;
    if (shown != keyboard_shown) soft_keyboard(shown);
    keyboard_shown = shown;
}

bool wgf_platform_priv_is_keyboard_shown(void)
{
    return keyboard_shown;
}

/* The size of the window's buffers, where it isn't the screen's: the intent's, or the screen's at the application's
 * most density (wgf_window_set_max_dpi_scale), for the screen as it is held now. False for the screen's. */
static bool buffers_size(int *width, int *height)
{
    const float most = wgf_window_get_max_dpi_scale(), density = sapp_dpi_scale();
    *width = surface_width;
    *height = surface_height;
    if (surface_width != 0) return true;
    if (!(most > 0.0f) || density <= most || screen_size[0] <= 0 || screen_size[1] <= 0) return false;
    *width = (int)((float)screen_size[0] * most / density + 0.5f);
    *height = (int)((float)screen_size[1] * most / density + 0.5f);
    return true;
}

static bool density_limited; /* the surface has had the limit's size: from then on it is drawn at it */

float wgf_platform_priv_android_get_density(void)
{
    int width, height;
    if (!density_limited && surface_width == 0 && buffers_size(&width, &height)) {
        density_limited = sapp_width() == width && sapp_height() == height;
    }
    return density_limited ? wgf_window_get_max_dpi_scale() : sapp_dpi_scale();
}

/* Touches are in the screen's pixels, and sokol_app places them in the surface's by the window's size, which is the
 * buffers' own once they have been given one: placed again by the screen's. */
void wgf_platform_priv_android_place_touches(sapp_event *event)
{
    ANativeWindow *window = wgf_platform_priv_android_window();
    int width, height, i;
    if (event->num_touches == 0 || window == NULL || !buffers_size(&width, &height)) return;
    if (screen_size[0] <= 0 || screen_size[1] <= 0 || ANativeWindow_getWidth(window) == screen_size[0]) return;
    for (i = 0; i < event->num_touches; i++) {
        event->touches[i].pos_x *= (float)ANativeWindow_getWidth(window) / (float)screen_size[0];
        event->touches[i].pos_y *= (float)ANativeWindow_getHeight(window) / (float)screen_size[1];
    }
}

/* Before each frame: the application's vsync on the surface (sokol doesn't set it on Android),
 * and the size of the window's buffers, set each time Android gives the activity a window (once,
 * and again after it was paused), and as the screen turns. sokol_app reads its framebuffer's size
 * from the surface each frame. */
void wgf_platform_priv_sokol_poll(void (*deliver)(const sapp_event *event))
{
    static ANativeWindow *sized;
    static int sized_width, sized_height;
    ANativeWindow *window;
    int width, height;
    (void)deliver; /* sokol_app delivers every event itself */
    wgf_platform_priv_android_apply_vsync();
    read_window_state();
    if (!buffers_size(&width, &height)) return;
    window = wgf_platform_priv_android_window();
    if (window != NULL && (window != sized || width != sized_width || height != sized_height)) {
        ANativeWindow_setBuffersGeometry(window, width, height, 0);
        sized = window;
        sized_width = width;
        sized_height = height;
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

/* The safe insets, in the surface's pixels: what the root view's window insets (the system bars,
 * unless immersive mode hides them, and a display cutout) cover of the window, scaled from the
 * screen's pixels to the surface's where the intent fixed its size. Read twice a second
 * (wgf_platform_priv_sokol_poll). */
static int safe_insets[4];
static double next_insets;

static void read_safe_insets(JNIEnv *env, const ANativeActivity *activity)
{
    static const char *const getters[4] = {"getSystemWindowInsetTop", "getSystemWindowInsetRight",
                                           "getSystemWindowInsetBottom", "getSystemWindowInsetLeft"};
    static const char *const cutout_getters[4] = {"getSafeInsetTop", "getSafeInsetRight", "getSafeInsetBottom",
                                                  "getSafeInsetLeft"};
    jobject window = activity_object(env, activity->clazz, "getWindow", "()Landroid/view/Window;");
    jobject view = window != NULL ? activity_object(env, window, "getDecorView", "()Landroid/view/View;") : NULL;
    jobject insets =
        view != NULL ? activity_object(env, view, "getRootWindowInsets", "()Landroid/view/WindowInsets;") : NULL;
    int read[4] = {0, 0, 0, 0}, i;
    if (view != NULL) {
        jclass class = (*env)->GetObjectClass(env, view);
        screen_size[0] = (int)(*env)->CallIntMethod(env, view, (*env)->GetMethodID(env, class, "getWidth", "()I"));
        screen_size[1] = (int)(*env)->CallIntMethod(env, view, (*env)->GetMethodID(env, class, "getHeight", "()I"));
        (*env)->DeleteLocalRef(env, class);
        if (thrown(env)) screen_size[0] = screen_size[1] = 0;
    }
    if (insets != NULL) {
        jclass class = (*env)->GetObjectClass(env, insets);
        jobject cutout = activity_object(env, insets, "getDisplayCutout", "()Landroid/view/DisplayCutout;");
        for (i = 0; i < 4 && !atomic_load(&immersive_shown); i++) { /* hidden bars don't cover anything */
            jmethodID id = (*env)->GetMethodID(env, class, getters[i], "()I");
            read[i] = id != NULL ? (int)(*env)->CallIntMethod(env, insets, id) : 0;
            if (thrown(env)) read[i] = 0;
        }
        if (cutout != NULL) {
            jclass cutout_class = (*env)->GetObjectClass(env, cutout);
            for (i = 0; i < 4; i++) {
                jmethodID id = (*env)->GetMethodID(env, cutout_class, cutout_getters[i], "()I");
                const int inset = id != NULL ? (int)(*env)->CallIntMethod(env, cutout, id) : 0;
                if (!thrown(env) && inset > read[i]) read[i] = inset;
            }
            (*env)->DeleteLocalRef(env, cutout_class);
            (*env)->DeleteLocalRef(env, cutout);
        }
        (*env)->DeleteLocalRef(env, class);
        (*env)->DeleteLocalRef(env, insets);
    }
    if (view != NULL) (*env)->DeleteLocalRef(env, view);
    if (window != NULL) (*env)->DeleteLocalRef(env, window);
    for (i = 0; i < 4; i++) safe_insets[i] = read[i];
}

void wgf_platform_priv_get_safe_insets(int insets[4])
{
    const float dpi = wgf_platform_priv_get_dpi_scale();
    const int framebuffer[2] = {sapp_width(), sapp_height()};
    int i;
    for (i = 0; i < 4; i++) {
        const int axis = i % 2 == 0 ? 1 : 0; /* top and bottom are down the screen */
        const float scale = screen_size[axis] > 0 ? (float)framebuffer[axis] / (float)screen_size[axis] : 1.0f;
        insets[i] = (int)((float)safe_insets[i] * scale / dpi + 0.5f);
    }
}

/* The lock: Activity.setRequestedOrientation, which Android grants, and its answer read back at
 * the next frame's start (getRequestedOrientation), where the manifest's (wgf_apk's ORIENTATION)
 * is read first. */
static int orientation_lock;
static bool lock_stale = true;

static int lock_of(int requested)
{
    switch (requested) {
        case 0: case 6: case 8: case 11: return 1; /* LANDSCAPE, SENSOR_, REVERSE_, USER_LANDSCAPE */
        case 1: case 7: case 9: case 12: return 2; /* PORTRAIT, SENSOR_, REVERSE_, USER_PORTRAIT */
        default: return 0;
    }
}

bool wgf_platform_priv_request_orientation(int orientation)
{
    JNIEnv *env = (JNIEnv *)wgf_platform_priv_android_java();
    const ANativeActivity *activity = sapp_android_get_native_activity();
    jclass class;
    if (env == NULL || activity == NULL) return false;
    class = (*env)->GetObjectClass(env, activity->clazz);
    (*env)->CallVoidMethod(env, activity->clazz, (*env)->GetMethodID(env, class, "setRequestedOrientation", "(I)V"),
                           (jint)(orientation == 1 ? 6 : orientation == 2 ? 7 : -1));
    (*env)->DeleteLocalRef(env, class);
    lock_stale = true;
    return !thrown(env);
}

int wgf_platform_priv_get_orientation_lock(void)
{
    return orientation_lock;
}

bool wgf_platform_priv_can_lock_orientation(void)
{
    return true;
}

/* At a frame's start: the lock, when it was requested since, and the insets, twice a second. */
static void read_window_state(void)
{
    JNIEnv *env = (JNIEnv *)wgf_platform_priv_android_java();
    const ANativeActivity *activity = sapp_android_get_native_activity();
    const double now = wgf_time_get_seconds();
    static bool was_focused;
    const bool focused = sapp_window_focused();
    if (focused && !was_focused && atomic_load(&immersive_wanted)) post_to_ui(); /* Android may show them again */
    was_focused = focused;
    if (env == NULL || activity == NULL) return;
    if (lock_stale) {
        jclass class = (*env)->GetObjectClass(env, activity->clazz);
        const jint requested = (*env)->CallIntMethod(
            env, activity->clazz, (*env)->GetMethodID(env, class, "getRequestedOrientation", "()I"));
        (*env)->DeleteLocalRef(env, class);
        if (!thrown(env)) orientation_lock = lock_of((int)requested);
        lock_stale = false;
    }
    if (now >= next_insets) {
        read_safe_insets(env, activity);
        next_insets = now + 0.5;
    }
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

void wgf_platform_priv_gpu_frame_sent(void)
{
}

bool wgf_platform_priv_gpu_is_ready(void)
{
    return true;
}
