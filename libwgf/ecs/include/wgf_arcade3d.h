#ifndef WGF_ARCADE3D_H
#define WGF_ARCADE3D_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_component.h"
#include "wgf_vec2.h"
#include "wgf_vec3.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The 3D arcade body (WGF_COMPONENT_ARCADE3D): a box or a capsule that moves its actor each tick
 * by its velocity and gravity, the 2D arcade body's (wgf_arcade2d.h) in 3D.
 *
 * It slides along what is solid, and its velocity stops against it. It records what it touches:
 * the ground under it, a wall on each side, and a ceiling. Use it for a jam game's player or
 * enemy walking around a room, without a physics world. It works on a 3D layer, where y points
 * up: positive gravity pulls down, and the ground is under it.
 *
 * It is one of two shapes:
 * - A box (the default, wgf_arcade3d_set_size) is stopped by boxes and grids alone. It doesn't
 *   climb slopes or ramps, and it isn't stopped by meshes. What follows describes it.
 * - A capsule (wgf_arcade3d_set_capsule) walks a level's meshes too, up slopes, ramps, and steps.
 *
 * Its box is `size`, centered on the actor's position and scaled by the actor's scale. The
 * box is never turned.
 *
 * Each tick, after motion and the 2D arcade bodies, gravity speeds up its fall, up to its
 * fastest fall. It then moves along x, then z, then y (see wgf_collide3d_move_boxes). It is
 * stopped by two kinds of obstacle under the same parent actor:
 * - Box colliders (wgf_collider_set_box) that are switched on, whose layer is in its solid
 *   mask, on actors without an arcade body. Arcade bodies don't push or stop each other. Their
 *   colliders meet them as triggers.
 * - The parent's grid of solid cells (see wgf_arcade3d_set_grid), such as a level's walls and
 *   floors, or a heightmap's ground.
 *
 * Before it moves, it is carried by the box collider it stood on at its last tick, by however
 * far that collider moved since then, whether a motion or the game moved it. So it rides a
 * moving platform: across, up, and down, grounded on it. Walking off its edge or jumping leaves
 * it. A box collider that moved into it pushes it out the way that collider moved. A carry or a
 * push is stopped by the other solids, as its own move is. Its velocity is its own, and the
 * carry doesn't change it.
 *
 * The arcade body moves its actor itself, so an actor with one shouldn't have a motion. The
 * actor's own collider, if it has one, isn't solid to it.
 *
 * The arcade body is an optional part, enabled with wgf_app_enable_arcade3d (wgf_app.h): an
 * application that doesn't enable it doesn't link its system. Until then every call in this
 * header returns false or 0 (logged once), and an arcade body isn't added, by
 * wgf_actor_add_component or a scene file's arcade3d line.
 *
 * Defaults:
 * - size 1 by 1 by 1
 * - still (no velocity)
 * - no gravity, and no fastest fall
 * - a solid mask of every layer (-1)
 *
 * Every call returns false (or 0) for an actor without an arcade body. */

/* An arcade body's shape: a box (the default), or a capsule, which walks a mesh. */
typedef enum wgf_arcade3d_shape_t {
    WGF_ARCADE3D_SHAPE_BOX = 0,
    WGF_ARCADE3D_SHAPE_CAPSULE = 1
} wgf_arcade3d_shape_t;

/* Sets or gets the box's width, height, and depth, along x, y, and z (default: 1 by 1 by 1).
 * The setter also returns false for a size below 0, or one that isn't finite. */
WGF_API bool wgf_arcade3d_set_size(wgf_actor_t actor, float width, float height, float depth);
WGF_API wgf_vec3_t wgf_arcade3d_get_size(wgf_actor_t actor);

/* Sets the body to a capsule, `radius` around an upright line, `height` from its bottom to its top
 * (at least twice its radius), centered on the actor's position. Its radius is scaled by the
 * actor's x and z scale, the greater of them, and its height by the y scale. set_size sets it
 * back to a box.
 *
 * A capsule body walks a level as a character does, Godot's CharacterBody3D or Gyre's Body3d:
 * - It is stopped by mesh colliders (wgf_collider_set_mesh), box colliders, and the parent's grid
 *   of solid cells, each met as triangles, and it slides along them.
 * - Ground no steeper than its max slope holds it, and it walks up and down it without sliding.
 *   Anything steeper is a wall.
 * - It steps up onto a ledge no higher than its step height as it walks into it, and steps down
 *   off one as it walks on, staying grounded on stairs.
 * - It is carried by the box collider it stood on, as a box body is.
 *
 * Its move depends only on what is solid and its own place and velocity, not on other bodies,
 * which don't stop it.
 *
 * get_capsule returns its radius and height, or 0, 0 for a box. set_capsule returns false for a
 * radius not above 0, a height under twice it, or a number that isn't finite. */
WGF_API bool wgf_arcade3d_set_capsule(wgf_actor_t actor, float radius, float height);
WGF_API wgf_vec2_t wgf_arcade3d_get_capsule(wgf_actor_t actor);
WGF_API wgf_arcade3d_shape_t wgf_arcade3d_get_shape(wgf_actor_t actor);

/* Sets or gets the highest ledge a capsule body steps up onto, and down off, as it walks
 * (default: 0, none), in the parent's units. A higher one is a wall, whatever the capsule's radius
 * and speed. A box body doesn't step. Returns false for a height
 * below 0, or one that isn't finite. */
WGF_API bool wgf_arcade3d_set_step_height(wgf_actor_t actor, float height);
WGF_API float wgf_arcade3d_get_step_height(wgf_actor_t actor);

/* Sets or gets the steepest ground a capsule body stands and walks on, in radians from level
 * (default: 45 degrees, about 0.785). Steeper ground is a wall. Returns false for an angle outside
 * 0 to a quarter turn, or one that isn't finite. */
WGF_API bool wgf_arcade3d_set_max_slope(wgf_actor_t actor, float radians);
WGF_API float wgf_arcade3d_get_max_slope(wgf_actor_t actor);

/* Returns the way the ground under a capsule body faces, a unit vector, as it stood at its last
 * tick: 0, 1, 0 on level ground. Returns 0, 0, 0 while it isn't grounded, and for a box body. */
WGF_API wgf_vec3_t wgf_arcade3d_get_ground_normal(wgf_actor_t actor);

/* Sets or gets the velocity, in units a second, positive y up. The setter also returns false for
 * numbers that aren't finite. */
WGF_API bool wgf_arcade3d_set_velocity(wgf_actor_t actor, float x, float y, float z);
WGF_API wgf_vec3_t wgf_arcade3d_get_velocity(wgf_actor_t actor);

/* Sets or gets gravity: how fast the fall speeds up, in units a second each second. Positive
 * pulls down, toward -y, and 0 is none. The setter also returns false for a number that isn't
 * finite. */
WGF_API bool wgf_arcade3d_set_gravity(wgf_actor_t actor, float gravity);
WGF_API float wgf_arcade3d_get_gravity(wgf_actor_t actor);

/* Sets or gets the fastest fall, in units a second. 0 or less means no limit. The setter also
 * returns false for a number that isn't finite. */
WGF_API bool wgf_arcade3d_set_max_fall_speed(wgf_actor_t actor, float speed);
WGF_API float wgf_arcade3d_get_max_fall_speed(wgf_actor_t actor);

/* Sets or gets the collider layers that are solid to the arcade body (default: every layer,
 * -1). */
WGF_API bool wgf_arcade3d_set_solid_mask(wgf_actor_t actor, int mask);
WGF_API int wgf_arcade3d_get_solid_mask(wgf_actor_t actor);

/* Returns what the arcade body touched at its last tick, moving into it.
 *
 * - is_grounded: it is standing on a box collider or a solid cell. Gravity presses it down each
 *   tick, so it reads grounded while it stands.
 * - get_blocked: which way it was stopped along each axis: -1 toward -x, y, or z, 1 toward +x,
 *   y, or z, and 0 where it wasn't. A y of -1 is the ground, and 1 a ceiling over its head.
 * - get_air_time: the seconds since it was last grounded, or 0 while it is grounded.
 *
 * A side reads blocked only while the arcade body moves that way. A body walking into a wall
 * each tick, as when a key is held, reads blocked. One stopped there and left still doesn't.
 *
 * To allow a jump a moment after walking off a ledge (coyote time), check that the air time
 * is short. */
WGF_API bool wgf_arcade3d_is_grounded(wgf_actor_t actor);
WGF_API wgf_vec3_t wgf_arcade3d_get_blocked(wgf_actor_t actor);
WGF_API float wgf_arcade3d_get_air_time(wgf_actor_t actor);

/* Sets the grid of solid cells that the arcade bodies under `parent` slide against.
 *
 * - `cells` contains `count` cells. They are copied. A nonzero cell is solid.
 * - `columns` go along x and `rows` along z, and the grid's levels go up along y: the cell at
 *   a column, row, and level is cells[(level * rows + row) * columns + column]. There are
 *   count / (columns * rows) levels.
 * - Cell 0's least corner is at `x`, `y`, `z` in the parent's space. Each cell is a cube
 *   `size` on a side.
 * - Outside the grid is open.
 * - A parent has one grid. Setting it again replaces it.
 *
 * Returns false for a parent that isn't an actor, fewer cells than one level, `columns` or
 * `rows` of 0 or less, or a `size` that isn't above 0.
 *
 * clear_grid removes the grid. get_grid_cell reads a cell, and returns 0 outside the grid or
 * when there isn't one. set_grid_cell sets one, such as a door opened or a block broken, and
 * returns false outside the grid. */
WGF_API bool wgf_arcade3d_set_grid(wgf_actor_t parent, const int *cells, int count, int columns, int rows, float size,
                                   float x, float y, float z);
/* Sets the grid from a heightmap: `heights` contains `count` heights, a row of `columns` at a
 * time, each in cells. A column of cells is solid from the grid's bottom up to its height, and
 * open above it. The grid is as many levels high as the greatest height.
 *
 * Its rows go along z, and its cells are placed as set_grid's are. Also returns false for a
 * `count` that isn't whole rows, or a height below 0. */
WGF_API bool wgf_arcade3d_set_grid_from_heights(wgf_actor_t parent, const int *heights, int count, int columns,
                                                float size, float x, float y, float z);
WGF_API bool wgf_arcade3d_clear_grid(wgf_actor_t parent);
WGF_API int wgf_arcade3d_get_grid_cell(wgf_actor_t parent, int column, int row, int level);
WGF_API bool wgf_arcade3d_set_grid_cell(wgf_actor_t parent, int column, int row, int level, int value);

#ifdef __cplusplus
}
#endif

#endif
