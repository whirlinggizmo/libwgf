#ifndef WGF_COLLIDER_H
#define WGF_COLLIDER_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_component.h"
#include "wgf_vec2.h"
#include "wgf_vec3.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A collider (WGF_COMPONENT_COLLIDER): a shape that overlaps other colliders as a trigger.
 *
 * The shape is placed about the actor's position, in its parent's space. Each tick, after
 * motion and bounds, colliders are compared (wgf_world.h):
 * - Two colliders that start to overlap raise TRIGGER_ENTER, reported to each of them.
 * - Two that stop overlapping raise TRIGGER_EXIT, reported to each of them.
 *
 * Two colliders overlap only where one's layer meets the other's mask: (a's layer & b's mask)
 * or (b's layer & a's mask).
 *
 * A collider doesn't push anything apart. You can read how far apart would part a pair (see
 * wgf_collider_get_push and get_push_3d), and the arcade body (wgf_arcade2d.h) is stopped by
 * solid colliders.
 *
 * Only colliders under the same parent actor are compared. They are found by a sweep of their
 * bounds, which handles a few thousand at once. To find colliders without one of your own, see
 * wgf_collider_overlap_sphere and wgf_collider_cast_ray.
 *
 * Shapes:
 * - A circle, which is a sphere: its z counts against another circle's. Its radius is scaled
 *   by the larger of the actor's scale's x and y.
 * - A rectangle, a convex polygon, or a segment, on a 2D layer's plane (x and y, with z
 *   ignored). Each is scaled by the actor's scale and turned by its turn about z.
 * - A box, for a 3D layer: centered, axis-aligned, and never turned, whatever the actor's
 *   turn. It is scaled by the actor's scale, x, y, and z. It meets circles, as spheres, and
 *   other boxes, but not the plane's shapes: a rectangle, a polygon, or a segment. Its
 *   meetings are in the application once it calls wgf_collider_set_box, so an application
 *   without boxes doesn't link them. A scene file's box key calls it, once the application has
 *   called wgf_app_enable_arcade3d (wgf_app.h).
 *
 * Each shape is about the actor's position moved by its offset. The offset is scaled and
 * turned with the shape.
 *
 * Defaults:
 * - a circle of radius 1
 * - no offset
 * - layer 1
 * - a mask of every layer (-1)
 * - collidable
 *
 * Every call returns false (or 0) for an actor without a collider. */

typedef enum wgf_collider_shape_t {
    WGF_COLLIDER_SHAPE_CIRCLE = 0,
    WGF_COLLIDER_SHAPE_RECTANGLE = 1,
    WGF_COLLIDER_SHAPE_POLYGON = 2,
    WGF_COLLIDER_SHAPE_SEGMENT = 3,
    WGF_COLLIDER_SHAPE_BOX = 4,
    WGF_COLLIDER_SHAPE_MESH = 5
} wgf_collider_shape_t;

/* The most points a polygon has. */
#define WGF_COLLIDER_POLYGON_MAX 16

/* Sets the shape to a circle of `radius`, or gets a circle's radius. The setter also returns
 * false for a radius below 0. get_radius returns 0 for another shape. */
WGF_API bool wgf_collider_set_radius(wgf_actor_t actor, float radius);
WGF_API float wgf_collider_get_radius(wgf_actor_t actor);

/* Sets the shape to a centered rectangle, `width` by `height`, or gets a rectangle's size.
 * The setter also returns false for a size below 0. get_size returns 0, 0 for another
 * shape. */
WGF_API bool wgf_collider_set_rectangle(wgf_actor_t actor, float width, float height);
WGF_API wgf_vec2_t wgf_collider_get_size(wgf_actor_t actor);

/* Sets the shape to a centered box, `width` by `height` by `depth` (along x, y, and z), or
 * gets a box's size. The setter also returns false for a size below 0. get_box returns 0, 0, 0
 * for another shape. */
WGF_API bool wgf_collider_set_box(wgf_actor_t actor, float width, float height, float depth);
WGF_API wgf_vec3_t wgf_collider_get_box(wgf_actor_t actor);

/* Sets the collider to a mesh: the triangles of the models at and under its actor, such as a level
 * made of a kit's pieces. A 3D arcade body with a capsule (wgf_arcade3d_set_capsule) walks on it
 * and is stopped by it, and cast_ray and overlap_sphere meet it.
 *
 * - The triangles are placed in the parent's space where the models are when they are made, and
 *   don't move after: a mesh collider is static. Set it again after moving its actor.
 * - They are made again, once a tick at most, while a model's file is still loading, and when the
 *   models under it change (a file loaded again). A game doesn't wait for the files to load
 *   before setting it.
 * - It doesn't meet other colliders as a trigger, and a box arcade body isn't stopped by it.
 *
 * Returns false for an actor without a collider. */
WGF_API bool wgf_collider_set_mesh(wgf_actor_t actor);

/* Sets the shape to a convex polygon of `points`, about the actor's position.
 *
 * `points` contains x and y in turn: `count` floats, for 3 to WGF_COLLIDER_POLYGON_MAX points.
 * A polygon that isn't convex overlaps as its convex hull would.
 *
 * Also returns false for no points, too few or too many, or an odd `count`. */
WGF_API bool wgf_collider_set_polygon(wgf_actor_t actor, const float *points, int count);

/* Sets the shape to a segment from `x0`, `y0` to `x1`, `y1`, about the actor's position, such
 * as a wall or a laser. */
WGF_API bool wgf_collider_set_segment(wgf_actor_t actor, float x0, float y0, float x1, float y1);

/* Returns the collider's shape, and a polygon's or a segment's points.
 *
 * get_points fills `out` with x and y in turn, as many as fit in `count` floats. It returns
 * how many floats it filled, or 0 for a circle or a rectangle. */
WGF_API wgf_collider_shape_t wgf_collider_get_shape(wgf_actor_t actor);
WGF_API int wgf_collider_get_points(wgf_actor_t actor, float *out, int count);

/* Sets or gets the offset: how far the shape is moved from the actor's position, before the
 * actor's scale and turn (default: no offset). It moves a box along x and y. */
WGF_API bool wgf_collider_set_offset(wgf_actor_t actor, float x, float y);
WGF_API wgf_vec2_t wgf_collider_get_offset(wgf_actor_t actor);

/* Sets or gets the layer and mask, as bits. The layer is what the collider is, and the mask is
 * what it meets (defaults: layer 1, mask -1).
 *
 * A pair meets when either side's mask has the other's layer. Clearing one collider's mask
 * doesn't stop another collider, whose mask has its layer, from meeting it. To make a collider
 * not meet anything, make it not collidable (see wgf_actor_set_collidable). */
WGF_API bool wgf_collider_set_collision_layer(wgf_actor_t actor, int layer);
WGF_API int wgf_collider_get_collision_layer(wgf_actor_t actor);
WGF_API bool wgf_collider_set_collision_mask(wgf_actor_t actor, int mask);
WGF_API int wgf_collider_get_collision_mask(wgf_actor_t actor);

/* Sets or gets whether the actor's collider takes part in meetings (default: true).
 *
 * A collider that isn't collidable doesn't meet anything, from either side. A pair it was in
 * ends, raising TRIGGER_EXIT at the next tick. Its radius, layer, and mask are retained, so when
 * it is collidable again it meets as they specify. Use it for a ship that can't be hit while it
 * blinks.
 *
 * Returns false if the actor doesn't have a collider. */
WGF_API bool wgf_actor_set_collidable(wgf_actor_t actor, bool collidable);
WGF_API bool wgf_actor_is_collidable(wgf_actor_t actor);

/* Fills `out` with the actors whose colliders this one overlaps as of the last tick, as many
 * as fit in `count`. Returns how many it filled. */
WGF_API int wgf_collider_get_overlaps(wgf_actor_t actor, wgf_actor_t *out, int count);

/* Returns the smallest move of `actor` that would part it from `other`, as of the last tick.
 *
 * The move is out of the other collider, along the direction they meet, as deep as they
 * overlap. Use it as a push out, for a game that pushes. Returns 0, 0 when they don't
 * overlap.
 *
 * get_push_3d returns the move with its z: a box's and a sphere's push in 3D. A pair on a 2D
 * layer's plane, or two circles at the same z, has a z of 0, and its x and y are get_push's. */
WGF_API wgf_vec2_t wgf_collider_get_push(wgf_actor_t actor, wgf_actor_t other);
WGF_API wgf_vec3_t wgf_collider_get_push_3d(wgf_actor_t actor, wgf_actor_t other);

/* Finds the colliders under `parent` that overlap a sphere, and returns how many.
 *
 * The sphere is `radius` about `x`, `y`, `z`, in the parent's space. A circle meets it as a
 * sphere, and a box as a box. A rectangle, a polygon, or a segment, of a 2D layer's plane,
 * meets it as a circle in x and y, its z ignored. The query sees the colliders as they are
 * now, switched on, whose layer is in `mask`; their own masks don't count. Use it for an
 * explosion's reach, or what is near a player, without a collider of its own.
 *
 * The actors go into `actors` in no order, as many as fit in `count`. Returns 0 for none, a
 * radius below 0, or no array. */
WGF_API int wgf_collider_overlap_sphere(wgf_actor_t parent, float x, float y, float z, float radius, int mask,
                                        wgf_actor_t *actors, int count);

/* Casts a ray among the colliders under `parent`, and returns how many it meets.
 *
 * The ray starts at `x`, `y`, `z` in the parent's space, and goes along `dx`, `dy`, `dz` for
 * `distance`. The direction may be any length: it is normalized. A circle meets it as a sphere,
 * and a box as a box. A rectangle, a polygon, or a segment meets it in x and y, its z ignored;
 * a ray along z alone meets one only where it starts inside it. A ray starting inside a
 * collider meets it at once, at a distance of 0, without a normal. Like overlap_sphere, it
 * sees the colliders as they are now, switched on, whose layer is in `mask`.
 *
 * - Hits come nearest first, each collider once (its nearest hit), as many as fit in `count`.
 * - Each hit's actor goes into `actors`.
 * - If `hits` is given, each hit also fills 7 floats of it, as many as fit in `hits_count`:
 *   the point, the surface's normal there, and the distance along the ray.
 *
 * Returns 0 for nothing met, a direction of no length, a distance not above 0, or no array. */
WGF_API int wgf_collider_cast_ray(wgf_actor_t parent, float x, float y, float z, float dx, float dy, float dz,
                                  float distance, int mask, wgf_actor_t *actors, int count, float *hits,
                                  int hits_count);

#ifdef __cplusplus
}
#endif

#endif
