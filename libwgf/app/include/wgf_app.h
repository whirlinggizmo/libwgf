#ifndef WGF_APP_H
#define WGF_APP_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Marks a public function. The library is built with hidden visibility, so only the
 * functions marked WGF_API are exported. */
#include "wgf_api.h"

/* The runtime: app opens the window, starts and drives the layers below it, and runs the
 * frame loop. An application runs through it. */

/* A function wgf_app_run or wgf_app_start calls. `user` is the pointer given to it, passed back
 * unchanged. */
typedef void (*wgf_app_callback_t)(void *user);

/* Opens the window and runs the application until it quits, calling:
 *
 *   init      once, when the window is open and core and gfx have started
 *   tick      0 or more times before each frame, at the fixed tick rate
 *             (wgf_loop_set_tick_rate). For simulation, with a step of
 *             wgf_loop_get_tick_delta_time seconds. Never draw here
 *   frame     once per displayed frame. For drawing, and whatever runs at the frame
 *             rate (wgf_loop_get_frame_delta_time)
 *   shutdown  once, as the application quits, before gfx and core stop
 *
 * Any of them may be NULL.
 *
 * Each frame, app does these in order:
 * - Takes the window's events.
 * - Updates core, so tasks and loads move on.
 * - Runs the ticks that are due.
 * - Runs the frame between gfx's begin and end, and presents it.
 *
 * Input read in a tick reflects what changed since the previous tick. Input read in a frame
 * reflects what changed since the previous frame.
 *
 * Make this the last call in main. Put everything after the application's start in init, and
 * everything before its end in shutdown. On the desktop, and headless natively, it returns when
 * the application has quit. On the web it returns at once and the browser runs the frames; in a
 * headless web build under node, node runs them, so what node delivers (a request's response, a
 * WebSocket's message) arrives between frames.
 *
 * Returns false, without doing anything, if the application is already running.
 *
 * It and wgf_app_start are the public calls that accept callbacks, since the loop is the window
 * system's, or the application's own. */
WGF_API bool wgf_app_run(wgf_app_callback_t init, wgf_app_callback_t tick, wgf_app_callback_t frame,
                           wgf_app_callback_t shutdown, void *user);

/* Runs the application a frame at a time, its frames stepped by the caller: for a loop of the
 * application's own, such as a test's or a server's. Only in a headless build: where a window
 * system owns the loop (the desktop, the web, Android), wgf_app_run is the call.
 *
 * - wgf_app_start opens the run as wgf_app_run does, and calls init, then returns.
 * - wgf_app_step runs one frame, as wgf_app_run runs each, and waits to the display's rate, 60 a
 *   second, unless an autopilot flies the run. It returns true while the run goes on. Once the
 *   application has quit (wgf_app_quit), it calls shutdown and returns false.
 * - wgf_app_stop ends the run at once, calling shutdown.
 *
 *     wgf_app_start(init, tick, frame, shutdown, NULL);
 *     while (wgf_app_step()) {
 *     }
 *
 * Natively a run whose autopilot failed ends the process with exit status 1 as it ends, as
 * wgf_app_run's does.
 *
 * wgf_app_start returns false, without doing anything, if the application is already running, or
 * in a build with a window. wgf_app_step and wgf_app_stop return false, without doing anything,
 * without a run started by wgf_app_start, and inside the run's own callbacks. */
WGF_API bool wgf_app_start(wgf_app_callback_t init, wgf_app_callback_t tick, wgf_app_callback_t frame,
                             wgf_app_callback_t shutdown, void *user);
WGF_API bool wgf_app_step(void);
WGF_API bool wgf_app_stop(void);

/* Lets an autopilot fly this run, or returns whether that is enabled. Call it before
 * wgf_app_run, as a build that is tested or checked does.
 *
 * - Natively the autopilot is the file named by LIBWGF_AUTOPILOT. On Android it is named by the
 *   intent's "autopilot" extra, and a relative path is read from the APK.
 * - On the web it is the one the page passes to the module.
 * - The file is text, `wgf-autopilot 1`: inputs at frames, and expectations on probes
 *   (wgf_probe.h).
 * - Natively a run whose autopilot fails ends the process with exit status 1 once the run has
 *   ended: an expectation not met, an autopilot that can't be read, or an application that quits
 *   before its end. A script or CI reads the result from the status. On the web the result is
 *   the log's alone.
 *
 * This call is what links the autopilot's runner. An application that never calls it, such as
 * a game's web export by default, doesn't carry any of it. Given an autopilot all the same, such
 * an application logs that it doesn't have a runner and quits, natively with exit status 1.
 *
 * Returns false once the application is running. */
WGF_API bool wgf_app_enable_autopilot(void);
WGF_API bool wgf_app_is_autopilot_enabled(void);

/* Enables one of libwgf's optional parts, or returns whether it is enabled.
 *
 * An optional part is off until its call here. Whatever asks for it before then is refused, with
 * one error logged that names the call: a call of the part's own, a component added, a file's
 * path, or a scene file's line, which is skipped. The call is also what links the part, so an
 * application that doesn't make it doesn't carry any of the part's code, where the linker drops
 * what isn't called (the web).
 *
 * - arcade2d: the 2D arcade body (wgf_arcade2d.h), and a scene file's `arcade2d` lines.
 * - arcade3d: the 3D arcade body (wgf_arcade3d.h), a scene file's `arcade3d` lines, and its
 *   collider's `box` and `mesh`. wgf_collider_set_box and _set_mesh themselves don't require it.
 * - bitmap_fonts: a font from a .fnt or an image of glyphs (wgf_font_create). Without it such a
 *   font FAILED.
 * - characters: a body of type WGF_BODY3D_TYPE_CHARACTER (wgf_body3d.h), about 42 KB.
 * - clips: 2D clips (wgf_clip2d.h), and a scene file's `clip2d` lines.
 * - decals: pictures laid on a 3D layer's surfaces (wgf_decal3d.h), and a scene file's `decal3d` lines.
 * - emitters: particles (wgf_emitter2d.h, wgf_emitter3d.h), and a scene file's emitter lines.
 * - environments: wgf_environment_create, and a scene file's `environment=` and `background=`.
 * - gltf: a mesh from a glTF file (wgf_mesh_create), and a scene file's `model path=`.
 * - physics2d: bodies and joints in 2D (wgf_physics2d.h, wgf_body2d.h, wgf_joint2d.h), and a
 *   scene file's `body2d` and `joint2d` lines. Physics starts at the first call that requires it
 *   once enabled.
 * - physics3d: bodies in 3D (wgf_physics3d.h, wgf_body3d.h), and a scene file's `body3d` lines.
 *   It starts as physics2d does. Characters and vehicles are enabled apart from it, and require it.
 * - shadows: a light that casts (wgf_light_set_shadow_casting), and a scene file's light's
 *   `shadows=true`. A light's other shadow settings are stored either way.
 * - trails: ribbon trails (wgf_trail3d.h), and a scene file's `trail3d` lines.
 * - vehicles: the vehicle component (wgf_vehicle.h), about 46 KB, and a scene file's `vehicle`
 *   lines.
 *
 * Call it before the part is asked for: before wgf_app_run, or first in init. An enable doesn't
 * start anything by itself, and one part's enable doesn't enable another. Each lasts until the
 * application exits.
 *
 * An enable returns true. */
WGF_API bool wgf_app_enable_arcade2d(void);
WGF_API bool wgf_app_is_arcade2d_enabled(void);
WGF_API bool wgf_app_enable_arcade3d(void);
WGF_API bool wgf_app_is_arcade3d_enabled(void);
WGF_API bool wgf_app_enable_bitmap_fonts(void);
WGF_API bool wgf_app_is_bitmap_fonts_enabled(void);
WGF_API bool wgf_app_enable_characters(void);
WGF_API bool wgf_app_is_characters_enabled(void);
WGF_API bool wgf_app_enable_clips(void);
WGF_API bool wgf_app_is_clips_enabled(void);
WGF_API bool wgf_app_enable_emitters(void);
WGF_API bool wgf_app_is_emitters_enabled(void);
WGF_API bool wgf_app_enable_environments(void);
WGF_API bool wgf_app_is_environments_enabled(void);
WGF_API bool wgf_app_enable_gltf(void);
WGF_API bool wgf_app_is_gltf_enabled(void);
WGF_API bool wgf_app_enable_physics2d(void);
WGF_API bool wgf_app_is_physics2d_enabled(void);
WGF_API bool wgf_app_enable_physics3d(void);
WGF_API bool wgf_app_is_physics3d_enabled(void);
WGF_API bool wgf_app_enable_shadows(void);
WGF_API bool wgf_app_is_shadows_enabled(void);
WGF_API bool wgf_app_enable_decals(void);
WGF_API bool wgf_app_enable_trails(void);
WGF_API bool wgf_app_is_decals_enabled(void);
WGF_API bool wgf_app_is_trails_enabled(void);
WGF_API bool wgf_app_enable_vehicles(void);
WGF_API bool wgf_app_is_vehicles_enabled(void);

/* Asks the application to quit. The frame under way finishes, then shutdown runs. */
WGF_API void wgf_app_quit(void);

/* Returns whether quitting means anything on this platform.
 *
 * Returns false on the web, where the page stays when the application would end, and the
 * browser owns Escape. Offer a quit key or button only where this is true. */
WGF_API bool wgf_app_can_quit(void);

/* Returns whether the application is running: from wgf_app_run or wgf_app_start starting it
 * until shutdown finishes. */
WGF_API bool wgf_app_is_running(void);

/* Reads the application's options by name, the same way on both platforms.
 *
 * - Natively an option is `--name=value`, or `--name`, among the application's arguments.
 * - On the web it is `name=value`, or `name`, in the page's address after the `?`. For
 *   example, Wardens' `enemies=200`, or a benchmark's `count=10000`.
 * - If a name is given more than once, the last one wins.
 *
 * The calls:
 * - has_option returns whether the option was given.
 * - get_option returns its value, valid for the application's life. It returns "" for an
 *   option given without a value, or not given.
 * - get_option_int and get_option_float return the value as a number. They return
 *   `otherwise` if the option wasn't given or isn't a number.
 *
 * For a NULL `name` they return false, "", or `otherwise`. */
WGF_API bool wgf_app_has_option(const char *name);
WGF_API const char *wgf_app_get_option(const char *name);
WGF_API int wgf_app_get_option_int(const char *name, int otherwise);
WGF_API float wgf_app_get_option_float(const char *name, float otherwise);

#ifdef __cplusplus
}
#endif

#endif
