#include "wgf_platform_gamepad_priv.h"

#include <android/input.h>
#include <android/native_activity.h>
#include <jni.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "sokol_app.h"
#include "wgf_gamepad.h"
#include "wgf_platform_priv.h"
#include "wgf_time.h"

/* Gamepads on Android, from the activity's input events. sokol_app hands each event to libwgf
 * first (wgf_platform_priv_android_input, which this sets while pads are open). An event from a
 * gamepad or a joystick is a pad's, and is taken here: sokol_app would read a stick's motion as
 * a touch, and Android a pad's B as Back.
 *
 * - The first four devices that send a pad's input take the slots, the lowest free first. A pad
 *   is detected at its first input, as a browser lists one only after a press.
 * - Keys and axes are Android's standard pad layout, which Android maps each pad to itself: A,
 *   B, X, Y, the shoulders, select, start, mode, the sticks' clicks, and the D-pad as keys; the
 *   left stick X and Y, the right Z and RZ, the triggers LTRIGGER and RTRIGGER (or BRAKE and
 *   GAS), and the D-pad as the hat's X and Y too. NativeActivity doesn't turn a hat into D-pad
 *   keys, so both drive the D-pad.
 * - The pad's name, and whether it is still attached (checked once a second), come from Java's
 *   InputDevice through JNI, from sokol_app's thread, which events and frames both run on.
 * - No rumble: a pad's vibrator is Java's alone. */

#define CHECK_SECONDS 1.0

typedef struct held_t {
    int32_t device; /* Android's id; meaningful while pads[i].connected */
    bool keys[WGF_PLATFORM_PRIV_GAMEPAD_BUTTONS];
    bool hat[4]; /* up, down, left, right */
} held_t;

static wgf_platform_priv_gamepad_t pads[WGF_PLATFORM_PRIV_GAMEPADS];
static held_t held[WGF_PLATFORM_PRIV_GAMEPADS];
static double next_check;
static pthread_key_t attached;
static bool has_key;

static void detach(void *vm)
{
    (*(JavaVM *)vm)->DetachCurrentThread((JavaVM *)vm);
}

/* This thread's JNI, attached once (and detached as the thread ends); NULL without an activity. */
static JNIEnv *java(void)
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

/* Android's InputDevice for `device`, a local reference, or NULL when it isn't attached. */
static jobject input_device(JNIEnv *env, int32_t device)
{
    jclass class = (*env)->FindClass(env, "android/view/InputDevice");
    jobject found = NULL;
    if (class != NULL) {
        jmethodID get = (*env)->GetStaticMethodID(env, class, "getDevice", "(I)Landroid/view/InputDevice;");
        if (get != NULL) found = (*env)->CallStaticObjectMethod(env, class, get, (jint)device);
        (*env)->DeleteLocalRef(env, class);
    }
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        found = NULL;
    }
    return found;
}

/* The device's name into `out`, or a generic one. */
static void device_name(int32_t device, int slot, char *out, size_t out_size)
{
    JNIEnv *env = java();
    jobject found = env != NULL ? input_device(env, device) : NULL;
    snprintf(out, out_size, "Android gamepad %d", slot + 1);
    if (found != NULL) {
        jclass class = (*env)->GetObjectClass(env, found);
        jmethodID get = (*env)->GetMethodID(env, class, "getName", "()Ljava/lang/String;");
        jstring name = get != NULL ? (jstring)(*env)->CallObjectMethod(env, found, get) : NULL;
        if ((*env)->ExceptionCheck(env)) {
            (*env)->ExceptionClear(env);
            name = NULL;
        }
        if (name != NULL) {
            const char *text = (*env)->GetStringUTFChars(env, name, NULL);
            if (text != NULL) {
                snprintf(out, out_size, "%s", text);
                (*env)->ReleaseStringUTFChars(env, name, text);
            }
            (*env)->DeleteLocalRef(env, name);
        }
        (*env)->DeleteLocalRef(env, class);
        (*env)->DeleteLocalRef(env, found);
    }
}

/* Whether `device` is still attached; true when Java can't say. */
static bool device_attached(int32_t device)
{
    JNIEnv *env = java();
    jobject found;
    if (env == NULL) return true;
    found = input_device(env, device);
    if (found == NULL) return false;
    (*env)->DeleteLocalRef(env, found);
    return true;
}

/* The slot of `device`, taking the lowest free one for a new pad; -1 when all four are taken. */
static int slot_of(int32_t device)
{
    int i;
    for (i = 0; i < WGF_PLATFORM_PRIV_GAMEPADS; i++) {
        if (pads[i].connected && held[i].device == device) return i;
    }
    for (i = 0; i < WGF_PLATFORM_PRIV_GAMEPADS; i++) {
        if (!pads[i].connected) {
            memset(&pads[i], 0, sizeof(pads[i]));
            memset(&held[i], 0, sizeof(held[i]));
            pads[i].connected = true;
            held[i].device = device;
            device_name(device, i, pads[i].name, sizeof(pads[i].name));
            return i;
        }
    }
    return -1;
}

static int button_of(int32_t key)
{
    switch (key) {
    case AKEYCODE_BUTTON_A: return WGF_GAMEPAD_BUTTON_SOUTH;
    case AKEYCODE_BUTTON_B: return WGF_GAMEPAD_BUTTON_EAST;
    case AKEYCODE_BUTTON_X: return WGF_GAMEPAD_BUTTON_WEST;
    case AKEYCODE_BUTTON_Y: return WGF_GAMEPAD_BUTTON_NORTH;
    case AKEYCODE_BUTTON_L1: return WGF_GAMEPAD_BUTTON_LEFT_BUMPER;
    case AKEYCODE_BUTTON_R1: return WGF_GAMEPAD_BUTTON_RIGHT_BUMPER;
    case AKEYCODE_BUTTON_L2: return WGF_GAMEPAD_BUTTON_LEFT_TRIGGER;
    case AKEYCODE_BUTTON_R2: return WGF_GAMEPAD_BUTTON_RIGHT_TRIGGER;
    case AKEYCODE_BUTTON_SELECT: return WGF_GAMEPAD_BUTTON_BACK;
    case AKEYCODE_BUTTON_START: return WGF_GAMEPAD_BUTTON_START;
    case AKEYCODE_BUTTON_MODE: return WGF_GAMEPAD_BUTTON_GUIDE;
    case AKEYCODE_BUTTON_THUMBL: return WGF_GAMEPAD_BUTTON_LEFT_STICK;
    case AKEYCODE_BUTTON_THUMBR: return WGF_GAMEPAD_BUTTON_RIGHT_STICK;
    case AKEYCODE_DPAD_UP: return WGF_GAMEPAD_BUTTON_DPAD_UP;
    case AKEYCODE_DPAD_DOWN: return WGF_GAMEPAD_BUTTON_DPAD_DOWN;
    case AKEYCODE_DPAD_LEFT: return WGF_GAMEPAD_BUTTON_DPAD_LEFT;
    case AKEYCODE_DPAD_RIGHT: return WGF_GAMEPAD_BUTTON_DPAD_RIGHT;
    default: return -1;
    }
}

static float larger(float a, float b)
{
    return a > b ? a : b;
}

/* One event: a pad's taken (true), anything else left to sokol_app (false). */
static bool on_event(const AInputEvent *event)
{
    const int32_t source = AInputEvent_getSource(event);
    const bool from_pad = (source & AINPUT_SOURCE_GAMEPAD) == AINPUT_SOURCE_GAMEPAD ||
                          (source & AINPUT_SOURCE_JOYSTICK) == AINPUT_SOURCE_JOYSTICK;
    int slot;
    if (!from_pad) return false;
    if (AInputEvent_getType(event) == AINPUT_EVENT_TYPE_KEY) {
        const int button = button_of(AKeyEvent_getKeyCode(event));
        const int32_t action = AKeyEvent_getAction(event);
        if (button < 0) return false; /* Android's own (Back, volume), which some pads send too */
        slot = slot_of(AInputEvent_getDeviceId(event));
        if (slot >= 0 && action != AKEY_EVENT_ACTION_MULTIPLE) {
            held[slot].keys[button] = action == AKEY_EVENT_ACTION_DOWN;
        }
        return true;
    }
    if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION) return false;
    slot = slot_of(AInputEvent_getDeviceId(event));
    if (slot >= 0) {
        float *axes = pads[slot].axes;
        const float hat_x = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_HAT_X, 0);
        const float hat_y = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_HAT_Y, 0);
        axes[WGF_PLATFORM_PRIV_GAMEPAD_LEFT_X] = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_X, 0);
        axes[WGF_PLATFORM_PRIV_GAMEPAD_LEFT_Y] = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_Y, 0);
        axes[WGF_PLATFORM_PRIV_GAMEPAD_RIGHT_X] = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_Z, 0);
        axes[WGF_PLATFORM_PRIV_GAMEPAD_RIGHT_Y] = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_RZ, 0);
        axes[WGF_PLATFORM_PRIV_GAMEPAD_LEFT_TRIGGER] =
            larger(AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_LTRIGGER, 0),
                   AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_BRAKE, 0));
        axes[WGF_PLATFORM_PRIV_GAMEPAD_RIGHT_TRIGGER] =
            larger(AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_RTRIGGER, 0),
                   AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_GAS, 0));
        held[slot].hat[0] = hat_y < -0.5f;
        held[slot].hat[1] = hat_y > 0.5f;
        held[slot].hat[2] = hat_x < -0.5f;
        held[slot].hat[3] = hat_x > 0.5f;
    }
    return true;
}

void wgf_platform_priv_gamepad_platform_open(void)
{
    memset(pads, 0, sizeof(pads));
    memset(held, 0, sizeof(held));
    next_check = 0.0;
    wgf_platform_priv_android_input = on_event;
}

void wgf_platform_priv_gamepad_platform_close(void)
{
    wgf_platform_priv_android_input = NULL;
    memset(pads, 0, sizeof(pads));
}

void wgf_platform_priv_gamepad_platform_poll(wgf_platform_priv_gamepad_t out[WGF_PLATFORM_PRIV_GAMEPADS])
{
    static const int hat_buttons[4] = {WGF_GAMEPAD_BUTTON_DPAD_UP, WGF_GAMEPAD_BUTTON_DPAD_DOWN,
                                       WGF_GAMEPAD_BUTTON_DPAD_LEFT, WGF_GAMEPAD_BUTTON_DPAD_RIGHT};
    const double now = wgf_time_get_seconds();
    const bool check = now >= next_check;
    int i, b;
    if (check) next_check = now + CHECK_SECONDS;
    for (i = 0; i < WGF_PLATFORM_PRIV_GAMEPADS; i++) {
        if (pads[i].connected && check && !device_attached(held[i].device)) {
            memset(&pads[i], 0, sizeof(pads[i]));
            memset(&held[i], 0, sizeof(held[i]));
        }
        for (b = 0; b < WGF_PLATFORM_PRIV_GAMEPAD_BUTTONS; b++) pads[i].buttons[b] = held[i].keys[b];
        for (b = 0; b < 4; b++) pads[i].buttons[hat_buttons[b]] |= held[i].hat[b];
        out[i] = pads[i];
    }
}

void wgf_platform_priv_gamepad_platform_rumble(int pad, float low, float high, float seconds)
{
    (void)pad, (void)low, (void)high, (void)seconds; /* rumble is false: never asked */
}
