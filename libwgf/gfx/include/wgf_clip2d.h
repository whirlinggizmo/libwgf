#ifndef WGF_CLIP2D_H
#define WGF_CLIP2D_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_actor.h"
#include "wgf_vec2.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A 2D clip: an actor on a 2D layer that clips everything under it to a rectangle, such as a
 * panel's inside or a scrolling list (move a child under it to scroll).
 *
 * - Its rectangle is `width` by `height` from its origin, right and down, in its own units, so it
 *   moves, turns, scales, and nests with the tree.
 * - A clip inside a clip clips to both, and to a clip pushed around the layer's draw
 *   (wgf_render_push_clip).
 * - Picks respect it: a point outside its rectangle picks nothing under it (wgf_layer2d_pick).
 * - It is a scissor: a turned clip, by its own rotation or a camera's, clips drawing to the box
 *   around its rectangle, while picks use the rectangle itself.
 * - It doesn't draw anything itself, and clips whether or not it is visible; a disabled clip hides
 *   what is under it, as any actor does.
 * - A width or height of 0 clips everything under it away. On a 3D layer it clips nothing. */

/* Creates a clip of no size: everything under it is clipped away until it has one.
 *
 * Returns 0 if clips aren't enabled (wgf_app_enable_clips), or if there isn't room for another
 * actor. */
WGF_API wgf_actor_t wgf_clip2d_create(void);

/* Sets or gets its rectangle's size, in its own units. A size below 0 is 0.
 *
 * set_size returns false for an actor that isn't a clip; get_size returns 0, 0 for one. */
WGF_API bool wgf_clip2d_set_size(wgf_actor_t clip, float width, float height);
WGF_API wgf_vec2_t wgf_clip2d_get_size(wgf_actor_t clip);

#ifdef __cplusplus
}
#endif

#endif
