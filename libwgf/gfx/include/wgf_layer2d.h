#ifndef WGF_LAYER2D_H
#define WGF_LAYER2D_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_vec2.h"
#include "wgf_actor.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A 2D layer: the root of a 2D tree, in logical pixels from the top-left, with y down.
 *
 * It draws when requested. It draws its actors depth first: a parent before its children, and
 * children in order, so later ones draw over earlier ones. The game composes a frame by
 * drawing its layers in the order it wants: a backdrop, then the world, then a HUD.
 *
 * A layer is an actor (wgf_actor.h). Its own transform moves every actor on it, and
 * wgf_actor_destroy ends it. */

/* Creates a 2D layer, without a camera.
 *
 * Returns 0 if there isn't room for another actor. */
WGF_API wgf_actor_t wgf_layer2d_create(void);

/* Draws the layer into this frame. Outside a frame, it doesn't do anything. */
WGF_API void wgf_layer2d_draw(wgf_actor_t layer);

/* Sets or gets the layer's camera (wgf_camera2d.h).
 *
 * - With a camera, the layer's point at the camera's position is drawn at the frame's center,
 *   turned and zoomed as the camera is. Use it for a 2D world.
 * - Without one (0, the default), layer units are the frame's logical pixels. Use it for a HUD.
 *
 * The camera can be anywhere: on this layer, parented to the player so it follows, or not in
 * a tree at all. A camera that is destroyed leaves the layer without one.
 *
 * set_camera returns false if `camera` isn't a 2D camera. */
WGF_API bool wgf_layer2d_set_camera(wgf_actor_t layer, wgf_actor_t camera);
WGF_API wgf_actor_t wgf_layer2d_get_camera(wgf_actor_t layer);

/* Converts between the layer's units and the screen's logical pixels, through its camera as it
 * is now.
 *
 * Logical pixels are what the pointer reads (wgf_mouse.h).
 *
 * - world_to_screen returns where a point of the layer shows on the screen.
 * - screen_to_world returns the layer's point under a place on the screen, as for a click in
 *   the world.
 *
 * Each returns 0, 0 if `layer` isn't a 2D layer. */
WGF_API wgf_vec2_t wgf_layer2d_world_to_screen(wgf_actor_t layer, float x, float y);
WGF_API wgf_vec2_t wgf_layer2d_screen_to_world(wgf_actor_t layer, float x, float y);

/* Returns the topmost actor on this layer at the screen's point (x, y).
 *
 * The point is in logical pixels, where the pointer is (wgf_mouse.h), seen through the layer's
 * camera as it is now. The topmost actor is the one drawn last.
 *
 * What can be hit:
 * - A sprite, by its quad, turned and scaled as it is drawn. Or by its texels' alpha, if set
 *   (see wgf_sprite_set_pick_alpha).
 * - A 2D shape, by its area: a rectangle (with its corners rounded), circle, or polygon,
 *   filled or outlined. A line isn't hit.
 * - A text, by its block.
 *
 * An actor that isn't enabled isn't hit, and neither is any actor under it. An actor that
 * isn't visible, or isn't pickable (wgf_actor_set_pickable), allows the point through. Its
 * children can still be hit.
 *
 * Where it hit goes into `hit`, your array, as many values as fit in `hit_count`. Pass NULL
 * and 0 for none.
 * - 0, 1: the point, in the layer's units.
 * - 2, 3: the point, in the hit actor's own units. Its origin is at the actor's position, so a
 *   sprite's top-left corner is at minus its pivot times its size.
 *
 * All values are 0 after a miss.
 *
 * Returns the actor hit. Returns 0 if the point doesn't hit anything, or if `layer` isn't a 2D
 * layer. It works outside a frame, with the layer as it is placed now. */
WGF_API wgf_actor_t wgf_layer2d_pick(wgf_actor_t layer, float x, float y, float *hit, int hit_count);

/* Returns the actor on this layer named `name` (wgf_actor_set_name), at any depth.
 *
 * It looks the name up in an index, rather than walking the tree.
 *
 * Returns 0 if:
 * - There isn't an actor with that name.
 * - `layer` isn't a 2D layer.
 * - Two of its actors share the name (warned). Find it by its path from an actor above it
 *   instead (see wgf_actor_find). */
WGF_API wgf_actor_t wgf_layer2d_find_actor(wgf_actor_t layer, const char *name);

#ifdef __cplusplus
}
#endif

#endif
