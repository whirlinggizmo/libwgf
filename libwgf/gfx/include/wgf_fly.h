#ifndef WGF_FLY_H
#define WGF_FLY_H

#include <stdbool.h>

#include "wgf_actor.h"
#include "wgf_api.h"
#include "wgf_vec2.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Cameras flown by input: free-fly and first-person.
 *
 * A 3D camera actor (wgf_camera3d.h) given a mode is turned and moved each frame, before the
 * frame callback. The keyboard, the mouse, and the pads fly it. At most 64 cameras have a mode
 * or a setting.
 *
 *   the mouse            looks: yaw and pitch, with the pitch clamped just short of straight
 *                        up or down. The pointer is locked while it looks
 *                        (wgf_mouse_request_lock). A click locks it again once the platform
 *                        has released it (Escape in a browser)
 *   the right stick      looks, at the turn speed
 *   W A S D, the arrows  move forward, left, back, and right. So does the left stick
 *   Space or E           FREE: up (the world's +y). So does a pad's right bumper
 *   Left Control or Q    FREE: down. So does a pad's left bumper
 *
 * - FREE moves where the camera looks.
 * - FIRST_PERSON moves on the ground plane, and maintains the camera's height. The application sets
 *   that height, for stairs or a jump.
 * - Every pad is read, and the one pushed furthest wins.
 * - Keys aren't read while the keyboard is captured. The mouse doesn't look while the pointer
 *   is captured, as when a UI has it (wgf_input.h).
 * - The camera's position is read each frame, so the application may move it. While it flies, only
 *   the look (wgf_fly_set_look) turns it.
 * - Every flown camera moves by the same input, so fly one at a time.
 * - A camera that also follows (wgf_follow.h) is placed by both. */

typedef enum wgf_fly_mode_t {
    WGF_FLY_MODE_NONE = 0,        /* not flown: the application places it (the default) */
    WGF_FLY_MODE_FREE = 1,        /* free-fly: forward is where it looks, and keys move it up and down */
    WGF_FLY_MODE_FIRST_PERSON = 2 /* on the ground plane, keeping its height */
} wgf_fly_mode_t;

/* Sets or gets the mode the camera is flown in (default: NONE).
 *
 * - NONE stops flying it. It stays where it is, and its settings are retained.
 * - When it starts flying, its look is taken from where it faces now.
 *
 * set_mode returns false if `camera` isn't a 3D camera, if `mode` isn't a mode, or if 64
 * cameras already have a mode or a setting. */
WGF_API bool wgf_fly_set_mode(wgf_actor_t camera, wgf_fly_mode_t mode);
WGF_API wgf_fly_mode_t wgf_fly_get_mode(wgf_actor_t camera);

/* Sets or gets how fast the camera moves, in world units a second (default: 5.4).
 *
 * A stick pushed part way moves it at that part of the speed.
 *
 * set_speed returns false for a negative speed. Like every setter here, it also returns false
 * for a camera set_mode would refuse. */
WGF_API bool wgf_fly_set_speed(wgf_actor_t camera, float speed);
WGF_API float wgf_fly_get_speed(wgf_actor_t camera);

/* Sets or gets how far the mouse turns the camera, in radians a logical pixel (default:
 * 0.003).
 *
 * At 0, the mouse doesn't look.
 *
 * set_sensitivity returns false for a negative value. */
WGF_API bool wgf_fly_set_sensitivity(wgf_actor_t camera, float radians);
WGF_API float wgf_fly_get_sensitivity(wgf_actor_t camera);

/* Sets or gets how fast a stick pushed all the way turns the camera, in radians a second
 * (default: 2).
 *
 * set_rotation_speed returns false for a negative value. */
WGF_API bool wgf_fly_set_rotation_speed(wgf_actor_t camera, float radians);
WGF_API float wgf_fly_get_rotation_speed(wgf_actor_t camera);

/* Sets or gets where the camera looks. Setting it turns the camera at once.
 *
 * - `yaw` is in radians about y. 0 faces -z, and a quarter turn faces -x.
 * - `pitch` is in radians up, clamped to just short of straight up or down.
 *
 * get_look returns where it looks now, as yaw (-pi to pi) and pitch.
 *
 * set_look returns false for a value that isn't finite. */
WGF_API bool wgf_fly_set_look(wgf_actor_t camera, float yaw, float pitch);
WGF_API wgf_vec2_t wgf_fly_get_look(wgf_actor_t camera);

/* Sets or gets whether the mouse looks only while its right button is held (default: false).
 *
 * - true: the mouse looks only while the right button is held, and the pointer is locked while
 *   it is. Use it for a debug camera beside a game's own clicks.
 * - false: the mouse always looks, and the pointer is locked while the camera flies. */
WGF_API bool wgf_fly_set_look_held(wgf_actor_t camera, bool held);
WGF_API bool wgf_fly_is_look_held(wgf_actor_t camera);

#ifdef __cplusplus
}
#endif

#endif /* WGF_FLY_H */
