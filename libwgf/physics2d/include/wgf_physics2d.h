#ifndef WGF_PHYSICS2D_H
#define WGF_PHYSICS2D_H

#include <stdbool.h>

#include "wgf_actor.h"
#include "wgf_api.h"
#include "wgf_color.h"
#include "wgf_vec2.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Physics in 2D: rigid bodies on actors (wgf_body2d.h), on Box2D.
 *
 * Physics is simulated in the tick, after your game's tick and the ecs's systems.
 * - There is one world for every 2D layer, and its gravity is set here.
 * - A body's actor moves where the world moves it. It is drawn between ticks, as any
 *   simulated actor is (wgf_actor.h).
 * - The same steps yield the same world, to the bit, on every target.
 *
 * Use it for what pushes, stacks, rolls, and bounces. For what only moves and stops against
 * walls, such as a platformer's player on a tilemap, the arcade body (wgf_arcade2d.h) is
 * smaller and simpler. The two don't meet: an arcade body doesn't collide with a body here.
 *
 * Sizes, places, and speeds are in a 2D layer's units, with y down. Box2D is tuned for
 * objects from about 0.1 to 10 meters, so a game in pixels sets how many units a meter is
 * (wgf_physics2d_set_units_per_meter) before anything else.
 *
 * Physics is an optional part, enabled with wgf_app_enable_physics2d (wgf_app.h): an application
 * that doesn't enable it doesn't link any of it. Until then every call in this header, and in
 * wgf_body2d.h and wgf_joint2d.h, is refused (logged once), as a body or joint component is,
 * whether it is added or is a scene file's line. Once enabled, physics starts with the first of
 * them but set_units_per_meter. */

/* Sets or gets how many of a layer's units are a meter (default: 1). A game in pixels sets
 * its own, such as 32 or 64, so that a crate of 32 pixels is a crate of a meter to Box2D.
 *
 * It is set before physics starts. The setter returns false once physics has started, where
 * physics isn't enabled, and for a number not above 0, or one that isn't finite. */
WGF_API bool wgf_physics2d_set_units_per_meter(float units);
WGF_API float wgf_physics2d_get_units_per_meter(void);

/* Sets or gets the world's gravity, in units a second squared (default: 0 across and 9.81
 * meters a second squared down, which is 9.81 times the units a meter). y points down, so
 * positive y pulls down. Setting it starts physics. The setter returns false when physics isn't
 * enabled or couldn't start (each logged), or for a number that isn't finite. */
WGF_API bool wgf_physics2d_set_gravity(float x, float y);
WGF_API wgf_vec2_t wgf_physics2d_get_gravity(void);

/* Draws the shape of every body on `layer` outlined in `color`, as a debug view.
 *
 * - A sensor is outlined at half the color's alpha.
 * - It draws through the layer's camera, as the layer draws (wgf_layer2d.h), so call it after
 *   drawing the layer, in the same frame.
 * - It doesn't draw anything outside a frame, or before physics starts. */
WGF_API void wgf_physics2d_draw_bodies(wgf_actor_t layer, wgf_color_t color);

/* Casts a ray or a circle through the world, and returns what it hits.
 *
 * The queries in this header see the bodies as they are now (as of their last tick), in their
 * 2D layer's space. Each meets the bodies whose layer is in `mask` (wgf_body2d_set_collision_layer), and
 * never a sensor. Each starts physics.
 *
 * - The ray starts at `x`, `y` and goes along `dx`, `dy` for `distance`. The direction may
 *   be any length: it is normalized.
 * - cast_circle sweeps a circle of `radius` the same way.
 * - Hits come nearest first, each body once (its nearest hit), as many as fit in `count`.
 * - Each hit's actor goes into `actors`.
 * - If `hits` is given, each hit also fills 5 floats of it, as many as fit in `hits_count`:
 *   the point, the surface's normal there, and the distance along the ray.
 *
 * A circle that starts overlapping a body hits it at a distance of 0, with a normal of 0, 0.
 *
 * Returns how many hits. Returns 0 for nothing hit, a direction without length, a distance or
 * radius not above 0, or no array. */
WGF_API int wgf_physics2d_cast_ray(float x, float y, float dx, float dy, float distance, int mask,
                                   wgf_actor_t *actors, int count, float *hits, int hits_count);
WGF_API int wgf_physics2d_cast_circle(float x, float y, float radius, float dx, float dy, float distance, int mask,
                                      wgf_actor_t *actors, int count, float *hits, int hits_count);

/* Finds the bodies overlapping a circle or a box, and returns how many.
 *
 * - overlap_circle: a circle of `radius` at `x`, `y`.
 * - overlap_box: a box `width` by `height`, centered there, with the world's axes.
 *
 * The bodies go into `actors` in the order of their actors' handles, as many as fit in
 * `count`. Like the casts, these see the bodies as of their last tick, meet only those whose
 * layer is in `mask` and never a sensor, and start physics. Returns 0 for none, a size not
 * above 0, or no array. */
WGF_API int wgf_physics2d_overlap_circle(float x, float y, float radius, int mask, wgf_actor_t *actors, int count);
WGF_API int wgf_physics2d_overlap_box(float x, float y, float width, float height, int mask, wgf_actor_t *actors,
                                      int count);

#ifdef __cplusplus
}
#endif

#endif
