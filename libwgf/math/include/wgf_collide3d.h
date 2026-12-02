#ifndef WGF_COLLIDE3D_H
#define WGF_COLLIDE3D_H

#include <stdbool.h>

#include "wgf_api.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 3D collision as plain math, without an actor or body.
 *
 * It tests boxes and spheres against each other, casts rays against them and against
 * triangles, sweeps them, and moves a box against solid boxes or a grid of cells, sliding.
 * To cast against a physics world instead, see wgf_physics3d.h.
 *
 * - A box is axis-aligned: its least corner, then its greatest (x0, y0, z0, x1, y1, z1).
 * - A ray is its origin, then its direction. The direction needn't be a unit vector.
 *
 * What a test found goes into `hit`, an array you pass. As many of these values as fit in
 * `hit_count` are written. Pass NULL and 0 for none. The layout is wgf_collide2d.h's, with z:
 *
 *   0, 1, 2  the normal: the way out of the second shape, a unit vector. For a ray, the
 *            surface's normal at the point it met, facing the ray (0, 0, 0 when it started inside)
 *   3        the depth of an overlap along the normal (0 for a ray)
 *   4, 5, 6  the point: the second shape's point nearest the first's center, or where the
 *            ray met it
 *   7        the time: how far along the ray, in lengths of its direction (0 for an overlap,
 *            and 0 for a ray starting inside) */

/* Point tests. Each returns whether the point px, py, pz is inside the box or the sphere. */
WGF_API bool wgf_collide3d_point_in_box(float px, float py, float pz, float x0, float y0, float z0, float x1, float y1,
                                        float z1);
WGF_API bool wgf_collide3d_point_in_sphere(float px, float py, float pz, float cx, float cy, float cz, float r);

/* Overlap tests: two boxes, two spheres, or a sphere and a box.
 *
 * Touching doesn't count as overlapping. */
WGF_API bool wgf_collide3d_box_box(float ax0, float ay0, float az0, float ax1, float ay1, float az1, float bx0,
                                   float by0, float bz0, float bx1, float by1, float bz1, float *hit, int hit_count);
WGF_API bool wgf_collide3d_sphere_sphere(float ax, float ay, float az, float ar, float bx, float by, float bz, float br,
                                         float *hit, int hit_count);
WGF_API bool wgf_collide3d_sphere_box(float cx, float cy, float cz, float r, float x0, float y0, float z0, float x1,
                                      float y1, float z1, float *hit, int hit_count);

/* Casts a ray against a sphere, a box, or a triangle, and finds where it first meets it.
 *
 * - Only a meeting at or after the ray's origin counts.
 * - A triangle is its points in order, and either face is hit.
 * - The ray goes on without end. The time in the hit reports how far it went, so a game that
 *   wants a segment retains only a time of 1 or less.
 *
 * Returns false if the ray doesn't meet any. */
WGF_API bool wgf_collide3d_ray_sphere(float ox, float oy, float oz, float dx, float dy, float dz, float cx, float cy,
                                      float cz, float r, float *hit, int hit_count);
WGF_API bool wgf_collide3d_ray_box(float ox, float oy, float oz, float dx, float dy, float dz, float x0, float y0,
                                   float z0, float x1, float y1, float z1, float *hit, int hit_count);
WGF_API bool wgf_collide3d_ray_triangle(float ox, float oy, float oz, float dx, float dy, float dz, const float *points,
                                        int count, float *hit, int hit_count);

/* Sweeps a box, or a sphere, by dx, dy, dz, and tests whether it meets another on the way.
 *
 * Only a meeting within the move counts: a time of 1 or less. The point in the hit is the
 * moving shape's place at that time: a box's least corner, a sphere's center. If they already
 * overlap, the time is 0 and the normal is 0, 0, 0. */
WGF_API bool wgf_collide3d_sweep_box_box(float ax0, float ay0, float az0, float ax1, float ay1, float az1, float dx,
                                         float dy, float dz, float bx0, float by0, float bz0, float bx1, float by1,
                                         float bz1, float *hit, int hit_count);
WGF_API bool wgf_collide3d_sweep_sphere_sphere(float ax, float ay, float az, float ar, float dx, float dy, float dz,
                                               float bx, float by, float bz, float br, float *hit, int hit_count);

/* Moves a box by dx, dy, dz and slides it along the solids it meets.
 *
 * The box is axis-aligned: its least corner, then its greatest. It moves along x first, and
 * stops at the nearest solid's side in the direction it moves. Then it moves along z at its
 * new x, and then along y, in the same way. A box that starts inside a solid is left where it
 * is on that axis.
 *
 * As many of these values as fit in `out_count` are written to `out`:
 * - 0, 1, 2: where the box's least corner ended, x, y, and z.
 * - 3 to 8: whether its side toward -x, +x, -y, +y, -z, and +z met a solid, 1 or 0. With y
 *   up, a -y side of 1 means the box is standing on a solid, and a +y side of 1 that it hit
 *   its head.
 *
 * The solids are one of these:
 * - move_boxes: solid boxes in `boxes`, six floats each (least corner, then greatest),
 *   `count` floats in all.
 * - move_cells: a grid of `count` cells in `cells`. A nonzero cell is solid. Each cell is a
 *   cube `size` on a side, and cell 0's least corner is at 0, 0, 0. `columns` go along x and
 *   `rows` along z, and the grid's levels go up along y: the cell at a column, row, and level
 *   is cells[(level * rows + row) * columns + column]. Outside the grid is open.
 *
 * Returns false if there isn't an `out` (NULL, or an `out_count` of 0). */
WGF_API bool wgf_collide3d_move_boxes(float x0, float y0, float z0, float x1, float y1, float z1, float dx, float dy,
                                      float dz, const float *boxes, int count, float *out, int out_count);
WGF_API bool wgf_collide3d_move_cells(float x0, float y0, float z0, float x1, float y1, float z1, float dx, float dy,
                                      float dz, float size, const int *cells, int count, int columns, int rows,
                                      float *out, int out_count);

#ifdef __cplusplus
}
#endif

#endif /* WGF_COLLIDE3D_H */
