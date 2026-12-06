#include "wgf_platform_tilt_priv.h"

#include <android/looper.h>
#include <android/native_activity.h>
#include <android/sensor.h>
#include <jni.h>
#include <math.h>

#include "sokol_app.h"
#include "wgf_platform_priv.h"
#include "wgf_time.h"

/* The device's tilt on Android, read from its gravity sensor (from the accelerometer where the
 * device doesn't have one). It is read as the web's device orientation is, so both are read alike
 * by the shared code (wgf_platform_tilt.c). Beta is the front-to-back tilt (-180 to 180, 0 lying
 * flat and 90 held upright). Gamma is the side-to-side tilt (-90 to 90, positive with the right
 * edge down). Both are derived from where gravity points in the device's frame. The screen's
 * angle is the display's rotation (Java's Display.getRotation, through JNI, checked twice a
 * second), counterclockwise as a page's is.
 *
 * The sensor's events are delivered to the looper of sokol_app's thread, on which frames run, and
 * the newest is retained by a callback and handed over at the frame's take. The status is STARTING
 * until the first reading. It is UNAVAILABLE without a sensor, or when 1.5 s pass after the start
 * without a reading (a later reading still turns it ON, as on the web). */

#define RATE_MICROSECONDS 16667 /* 60 a second */
#define ROTATION_SECONDS 0.5
#define SILENT_SECONDS 1.5
#define RADIANS_TO_DEGREES 57.29577951308232
#define LOOPER_ID 7 /* any: the callback answers it */

static ASensorEventQueue *queue;
static const ASensor *sensor;
static wgf_tilt_status_t status;
static bool fresh;
static double gravity[3]; /* the newest, in the device's frame: x right, y up the screen, z out of it */
static double angle, next_rotation, silent_after;

/* The display's rotation in degrees: 0, 90, 180, or 270; `fallback` when Java can't say. */
static double display_rotation(double fallback)
{
    JNIEnv *env = (JNIEnv *)wgf_platform_priv_android_java();
    const ANativeActivity *activity = sapp_android_get_native_activity();
    jobject manager = NULL, display = NULL;
    jint rotation = -1;
    if (env == NULL || activity == NULL) return fallback;
    manager = (*env)->CallObjectMethod(
        env, activity->clazz,
        (*env)->GetMethodID(env, (*env)->GetObjectClass(env, activity->clazz), "getWindowManager",
                            "()Landroid/view/WindowManager;"));
    if (!(*env)->ExceptionCheck(env) && manager != NULL) {
        jclass class = (*env)->GetObjectClass(env, manager);
        display = (*env)->CallObjectMethod(
            env, manager, (*env)->GetMethodID(env, class, "getDefaultDisplay", "()Landroid/view/Display;"));
        (*env)->DeleteLocalRef(env, class);
    }
    if (!(*env)->ExceptionCheck(env) && display != NULL) {
        jclass class = (*env)->GetObjectClass(env, display);
        rotation = (*env)->CallIntMethod(env, display, (*env)->GetMethodID(env, class, "getRotation", "()I"));
        (*env)->DeleteLocalRef(env, class);
    }
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        rotation = -1;
    }
    if (display != NULL) (*env)->DeleteLocalRef(env, display);
    if (manager != NULL) (*env)->DeleteLocalRef(env, manager);
    return rotation >= 0 && rotation <= 3 ? 90.0 * rotation : fallback;
}

/* The sensor's events, as they are delivered by the looper: the newest is retained. */
static int on_events(int fd, int events, void *data)
{
    ASensorEvent event;
    (void)fd, (void)events, (void)data;
    while (queue != NULL && ASensorEventQueue_getEvents(queue, &event, 1) > 0) {
        gravity[0] = event.vector.x;
        gravity[1] = event.vector.y;
        gravity[2] = event.vector.z;
        fresh = true;
        status = WGF_TILT_STATUS_ON;
    }
    return 1; /* events are still wanted */
}

wgf_tilt_status_t wgf_platform_priv_tilt_start(void)
{
    ASensorManager *manager = ASensorManager_getInstanceForPackage(NULL);
    ALooper *looper = ALooper_forThread();
    if (queue != NULL) return status;
    sensor = manager != NULL ? ASensorManager_getDefaultSensor(manager, ASENSOR_TYPE_GRAVITY) : NULL;
    if (sensor == NULL && manager != NULL) {
        sensor = ASensorManager_getDefaultSensor(manager, ASENSOR_TYPE_ACCELEROMETER);
    }
    if (sensor == NULL || looper == NULL) return status = WGF_TILT_STATUS_UNAVAILABLE;
    queue = ASensorManager_createEventQueue(manager, looper, LOOPER_ID, on_events, NULL);
    if (queue == NULL || ASensorEventQueue_enableSensor(queue, sensor) < 0) {
        if (queue != NULL) ASensorManager_destroyEventQueue(manager, queue);
        queue = NULL;
        return status = WGF_TILT_STATUS_UNAVAILABLE;
    }
    ASensorEventQueue_setEventRate(queue, sensor, RATE_MICROSECONDS);
    fresh = false;
    angle = display_rotation(0.0);
    next_rotation = wgf_time_get_seconds() + ROTATION_SECONDS;
    silent_after = wgf_time_get_seconds() + SILENT_SECONDS;
    return status = WGF_TILT_STATUS_STARTING;
}

void wgf_platform_priv_tilt_stop(void)
{
    if (queue != NULL) {
        ASensorEventQueue_disableSensor(queue, sensor);
        ASensorManager_destroyEventQueue(ASensorManager_getInstanceForPackage(NULL), queue);
    }
    queue = NULL;
    sensor = NULL;
    status = WGF_TILT_STATUS_OFF;
    fresh = false;
}

wgf_tilt_status_t wgf_platform_priv_tilt_take(bool *fresh_out, double reading[3])
{
    const double now = wgf_time_get_seconds();
    const double x = gravity[0], y = gravity[1], z = gravity[2];
    const double length = sqrt(x * x + y * y + z * z);
    *fresh_out = false;
    if (queue == NULL) return status;
    if (status == WGF_TILT_STATUS_STARTING && now >= silent_after) status = WGF_TILT_STATUS_UNAVAILABLE;
    if (now >= next_rotation) {
        angle = display_rotation(angle);
        next_rotation = now + ROTATION_SECONDS;
    }
    if (!fresh || length <= 0.0) return status;
    fresh = false;
    *fresh_out = true;
    reading[0] = atan2(y, z) * RADIANS_TO_DEGREES;      /* beta */
    reading[1] = asin(-x / length) * RADIANS_TO_DEGREES; /* gamma */
    reading[2] = angle;
    return status;
}
