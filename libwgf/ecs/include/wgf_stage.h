#ifndef WGF_STAGE_H
#define WGF_STAGE_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_color.h"
#include "wgf_component.h"
#include "wgf_easing.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The stage: the one stack of scenes (wgf_scene.h) a game is shown as, and the change from one
 * to the next. There isn't a callback, and there is one stage.
 *
 * The stack:
 * - push places a scene on top.
 * - pop removes the top scene.
 * - replace swaps the top scene for another.
 *
 * The top scene runs. The scenes under it run or pause:
 * - A scene under one that pauses (the default) is paused, with its layers
 *   (wgf_actor_set_paused: drawn, but stopped).
 * - A scene under one that doesn't pause, such as a HUD laid over play, runs on.
 * - What a paused scene's layers contain waits with them: their actors' motion, behaviors, and
 *   tweens. A number's tween (wgf_tween_create) doesn't belong to a layer, and runs on.
 * - A scene off the stack is switched off and paused, with its layers (wgf_actor_set_enabled:
 *   not drawn, and nothing under them moving). It is retained for your game to push again or
 *   destroy.
 *
 * wgf_stage_draw draws what is shown. It draws from the bottom up, each scene's layers in
 * their order, but not a scene under an opaque one (the default). It then draws the
 * transition's cover.
 *
 * A change runs through the transition that is set (none to start, so changes happen at once).
 * - It covers the frame over half its seconds, applies the change at the middle, and uncovers
 *   over the other half. Each half runs on the ease.
 * - A scene can wait for assets: a group (wgf_scene_set_assets), or every load pending
 *   (wgf_scene_set_wait_loads: the textures and meshes created as it was built). The change to
 *   it happens only once they have settled.
 * - Meanwhile the stack remains covered. The loading scene (set_loading_scene) is drawn over
 *   the cover, and its progress can be read.
 * - While a change runs, another change is refused (false).
 *
 * Each change is reported as world events (wgf_world.h):
 * - SCENE_ENTER for the scene that comes to the top.
 * - SCENE_EXIT for the one that leaves the top: pushed under, popped, or replaced.
 *
 * Each event carries the other scene (0 for none) as its second value. A binding's behaviors
 * on a scene hear them. */

typedef enum wgf_transition_t {
    WGF_TRANSITION_NONE = 0,  /* at once */
    WGF_TRANSITION_FADE = 1,  /* fades to the color and back */
    WGF_TRANSITION_SLIDE_LEFT = 2, /* the color slides in from the right, across, and out to the left */
    WGF_TRANSITION_SLIDE_RIGHT = 3,
    WGF_TRANSITION_SLIDE_UP = 4,
    WGF_TRANSITION_SLIDE_DOWN = 5,
    WGF_TRANSITION_WIPE = 6, /* the color wipes over from the left, then off to the right */
    WGF_TRANSITION_IRIS = 7  /* a circle closes on the middle, then opens */
} wgf_transition_t;

/* Changes the stack, through the transition.
 *
 * - push_scene returns false for an actor that isn't a scene, or one already on the stack.
 * - pop_scene returns false without a scene, or with the bottom scene alone.
 * - replace_scene returns false as push_scene does, or without a scene to replace.
 *
 * All of them return false while a change runs.
 *
 * As a change is made, the scene then on top is set as the resource owner (wgf_resource_set_owner;
 * none for an empty stack). So what your game creates while a scene is on top is released when
 * that scene is destroyed, without a release for each. A popped scene is retained, with what it
 * owns, until you destroy it. Set the owner yourself for what is created before a scene is
 * pushed, such as a level built ahead. */
WGF_API bool wgf_stage_push_scene(wgf_actor_t scene);
WGF_API bool wgf_stage_pop_scene(void);
WGF_API bool wgf_stage_replace_scene(wgf_actor_t scene);

/* Returns the stack's scenes.
 *
 * - get_top_scene returns the top scene, or 0 with none.
 * - get_scene_count returns how many are on the stack.
 * - get_scene returns the one `index` up from the bottom, or 0 for an index off the stack.
 *
 * Each is as of the last change made. A change still running isn't counted yet. */
WGF_API wgf_actor_t wgf_stage_get_top_scene(void);
WGF_API int wgf_stage_get_scene_count(void);
WGF_API wgf_actor_t wgf_stage_get_scene(int index);

/* Draws what is shown, into this frame: each shown scene's layers, then the cover. */
WGF_API void wgf_stage_draw(void);

/* Sets or gets the transition the changes run through.
 *
 * - Its kind, and its length in seconds. 0 or less means at once.
 * - Its color (default: black).
 * - Each half's ease (default: linear).
 *
 * Returns false for a kind that isn't one, or seconds that aren't finite. */
WGF_API bool wgf_stage_set_transition(wgf_transition_t kind, float seconds);
WGF_API wgf_transition_t wgf_stage_get_transition(void);
WGF_API float wgf_stage_get_transition_seconds(void);
WGF_API void wgf_stage_set_transition_color(wgf_color_t color);
WGF_API wgf_color_t wgf_stage_get_transition_color(void);
WGF_API bool wgf_stage_set_transition_ease(wgf_easing_t ease);
WGF_API wgf_easing_t wgf_stage_get_transition_ease(void);

/* Returns whether a change is running, and how far it has come.
 *
 * - 0 to 0.5: covering.
 * - 0.5: covered. The change is applied there, or it is waiting on a load.
 * - 0.5 to 1: uncovering.
 *
 * The progress is 0 without a change running. */
WGF_API bool wgf_stage_is_changing(void);
WGF_API float wgf_stage_get_change_progress(void);

/* Sets or gets the loading scene, drawn over the cover while a change waits on loads (0 for
 * none). get_load_progress returns how far the loads have come, 0 to 1.
 *
 * - With assets to wait for, it is their progress.
 * - Otherwise it is the share of the loads pending when the wait began that have settled.
 * - It is 1 with nothing waiting. */
WGF_API bool wgf_stage_set_loading_scene(wgf_actor_t scene);
WGF_API wgf_actor_t wgf_stage_get_loading_scene(void);
WGF_API float wgf_stage_get_load_progress(void);

#ifdef __cplusplus
}
#endif

#endif /* WGF_STAGE_H */
