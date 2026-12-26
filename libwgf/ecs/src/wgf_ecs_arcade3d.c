#include "wgf_arcade3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "wgf_actor.h"
#include "wgf_collide3d.h"
#include "wgf_collider.h"
#include "wgf_component.h"
#include "wgf_core_handle_priv.h"
#include "wgf_ecs_enable_priv.h"
#include "wgf_ecs_priv.h"
#include "wgf_ecs_trimesh_priv.h"
#include "wgf_log.h"

/* 3D arcade bodies (wgf_arcade3d.h), the 2D arcade body's system (wgf_ecs_arcade2d.c) in 3D: its
 * calls, the grids of solid cells by parent, and its system, which the calls install through
 * the ecs's hook, run each tick after the 2D bodies. Each body is carried by the box collider
 * it stood on, by however far that collider moved since the last tick, pushed out of a box
 * collider that moved into it, and then moved and slid (wgf_collide3d_move_boxes) against the
 * solid box colliders' bounds and the grid's solid cells near its way, gathered as boxes. */

typedef struct grid_t {
    wgf_actor_t parent;
    int *cells;
    int count, columns, rows, levels;
    float size, x, y, z;
} grid_t;

/* A solid box collider's bounds this tick, and how far they moved since the last. */
typedef struct solid_t {
    wgf_actor_t actor, parent;
    int32_t layer;
    float lo[3], hi[3];
    float moved[3];
} solid_t;

typedef wgf_ecs_priv_triangle_t triangle_t;

/* The triangles near a capsule: those within `slack` more than its radius of its line where it was at `at`, so
 * all it can meet until it has moved by that. The walkable ones are first. */
typedef struct near_t {
    const triangle_t **items;
    int walkable, count, capacity;
    bool known;
    float at[3], slack;
} near_t;

/* A capsule body's from tick to tick: the mesh colliders' triangles near it, for as long as those, and it,
 * are the same but for where it is; and where it was left, outside everything. */
typedef struct kept_t {
    wgf_actor_t actor, parent;
    uint32_t scene;
    int32_t mask;
    float r, line, slope;
    near_t near;
    bool settled;
    float left_at[3];
} kept_t;

#define NEAR 0.4f /* how much farther than it reaches a capsule's mesh triangles are kept, in radii, */
#define NEAR_LOOSE 0.25f /* and the others, which are collected every tick */
#define TOUCH 0.001f /* how near a box's bottom is to a collider's top to stand on it */

static struct {
    grid_t *grids;
    int grid_count, grid_capacity;
    solid_t *solids; /* retained between ticks, created again each */
    int solid_count, solid_capacity;
    solid_t *previous; /* the last tick's, for how far each moved */
    int previous_count, previous_capacity;
    float *boxes; /* a body's boxes near its way, six floats each */
    int box_capacity;
    solid_t *meshes; /* the mesh colliders this tick: each one's actor, parent, and layer */
    int mesh_count, mesh_capacity;
    kept_t *kept; /* by an actor's index */
    int kept_count;
    kept_t spare; /* where there isn't memory for another */
    triangle_t *tri; /* a capsule's triangles near its way from box colliders and the grid */
    int tri_count, tri_capacity;
    near_t loose; /* and those it is near */
    int *found;   /* a mesh's triangles near a box */
    int found_capacity;
    const triangle_t **rest; /* room to sort a near_t */
    int rest_capacity;
    uint32_t scene, mesh_version; /* scene_of's, and what it compares with */
    solid_t *scene_meshes;
    int scene_mesh_count;
} bodies;

static void step(float dt, wgf_ecs_priv_query_t *query, wgf_ecs_priv_query_t *colliders);
static void stop(void);

static wgf_ecs_priv_arcade3d_t *body_of(wgf_actor_t actor)
{
    if (!wgf_ecs_priv_arcade_enabled(true, "wgf_arcade3d")) return NULL;
    return wgf_ecs_priv_started() ? (wgf_ecs_priv_arcade3d_t *)wgf_ecs_priv_get(actor, wgf_ecs_priv_ids()->arcade3d)
                                  : NULL;
}

/* ---- the calls ---------------------------------------------------------------------- */

bool wgf_arcade3d_set_size(wgf_actor_t actor, float width, float height, float depth)
{
    wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    if (b == NULL || !isfinite(width) || !isfinite(height) || !isfinite(depth) || width < 0.0f || height < 0.0f ||
        depth < 0.0f) {
        return false;
    }
    b->width = width;
    b->height = height;
    b->depth = depth;
    b->shape = WGF_ARCADE3D_SHAPE_BOX;
    return true;
}

bool wgf_arcade3d_set_capsule(wgf_actor_t actor, float radius, float height)
{
    wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    if (b == NULL || !isfinite(radius) || !isfinite(height) || !(radius > 0.0f) || height < radius * 2.0f) {
        return false;
    }
    b->shape = WGF_ARCADE3D_SHAPE_CAPSULE;
    b->radius = radius;
    b->height = height;
    b->width = b->depth = radius * 2.0f;
    return true;
}

wgf_vec2_t wgf_arcade3d_get_capsule(wgf_actor_t actor)
{
    const wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    wgf_vec2_t out = {0.0f, 0.0f};
    if (b != NULL && b->shape == WGF_ARCADE3D_SHAPE_CAPSULE) out.x = b->radius, out.y = b->height;
    return out;
}

wgf_arcade3d_shape_t wgf_arcade3d_get_shape(wgf_actor_t actor)
{
    const wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    return b != NULL ? (wgf_arcade3d_shape_t)b->shape : WGF_ARCADE3D_SHAPE_BOX;
}

bool wgf_arcade3d_set_step_height(wgf_actor_t actor, float height)
{
    wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    if (b == NULL || !isfinite(height) || height < 0.0f) return false;
    b->step_height = height;
    return true;
}

float wgf_arcade3d_get_step_height(wgf_actor_t actor)
{
    const wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    return b != NULL ? b->step_height : 0.0f;
}

bool wgf_arcade3d_set_max_slope(wgf_actor_t actor, float radians)
{
    wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    if (b == NULL || !isfinite(radians) || radians < 0.0f || radians > 1.5707964f) return false;
    b->max_slope = radians;
    return true;
}

float wgf_arcade3d_get_max_slope(wgf_actor_t actor)
{
    const wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    return b != NULL ? b->max_slope : 0.0f;
}

wgf_vec3_t wgf_arcade3d_get_ground_normal(wgf_actor_t actor)
{
    const wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    return b != NULL ? wgf_vec3_make(b->ground_normal[0], b->ground_normal[1], b->ground_normal[2])
                     : wgf_vec3_make(0.0f, 0.0f, 0.0f);
}

wgf_vec3_t wgf_arcade3d_get_size(wgf_actor_t actor)
{
    const wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    return b != NULL ? wgf_vec3_make(b->width, b->height, b->depth) : wgf_vec3_make(0.0f, 0.0f, 0.0f);
}

bool wgf_arcade3d_set_velocity(wgf_actor_t actor, float x, float y, float z)
{
    wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    if (b == NULL || !isfinite(x) || !isfinite(y) || !isfinite(z)) return false;
    b->vx = x;
    b->vy = y;
    b->vz = z;
    return true;
}

wgf_vec3_t wgf_arcade3d_get_velocity(wgf_actor_t actor)
{
    const wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    return b != NULL ? wgf_vec3_make(b->vx, b->vy, b->vz) : wgf_vec3_make(0.0f, 0.0f, 0.0f);
}

bool wgf_arcade3d_set_gravity(wgf_actor_t actor, float gravity)
{
    wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    if (b == NULL || !isfinite(gravity)) return false;
    b->gravity = gravity;
    return true;
}

float wgf_arcade3d_get_gravity(wgf_actor_t actor)
{
    const wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    return b != NULL ? b->gravity : 0.0f;
}

bool wgf_arcade3d_set_max_fall_speed(wgf_actor_t actor, float speed)
{
    wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    if (b == NULL || !isfinite(speed)) return false;
    b->max_fall = speed > 0.0f ? speed : 0.0f;
    return true;
}

float wgf_arcade3d_get_max_fall_speed(wgf_actor_t actor)
{
    const wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    return b != NULL ? b->max_fall : 0.0f;
}

bool wgf_arcade3d_set_solid_mask(wgf_actor_t actor, int mask)
{
    wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    if (b == NULL) return false;
    b->solid_mask = mask;
    return true;
}

int wgf_arcade3d_get_solid_mask(wgf_actor_t actor)
{
    const wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    return b != NULL ? b->solid_mask : 0;
}

bool wgf_arcade3d_is_grounded(wgf_actor_t actor)
{
    const wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    return b != NULL && b->blocked[1] < 0;
}

wgf_vec3_t wgf_arcade3d_get_blocked(wgf_actor_t actor)
{
    const wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    return b != NULL ? wgf_vec3_make(b->blocked[0], b->blocked[1], b->blocked[2]) : wgf_vec3_make(0.0f, 0.0f, 0.0f);
}

float wgf_arcade3d_get_air_time(wgf_actor_t actor)
{
    const wgf_ecs_priv_arcade3d_t *b = body_of(actor);
    return b != NULL ? b->air_time : 0.0f;
}

/* ---- the grids ---------------------------------------------------------------------- */

static grid_t *grid_of(wgf_actor_t parent)
{
    int i;
    for (i = 0; i < bodies.grid_count; i++) {
        if (bodies.grids[i].parent == parent) return &bodies.grids[i];
    }
    return NULL;
}

/* `cells` (malloc'd, taken) as `parent`'s grid; false out of memory, `cells` freed. */
static bool put_grid(wgf_actor_t parent, int *cells, int count, int columns, int rows, float size, float x, float y,
                     float z)
{
    grid_t *grid = grid_of(parent);
    if (grid == NULL) {
        if (bodies.grid_count == bodies.grid_capacity) {
            const int capacity = bodies.grid_capacity > 0 ? bodies.grid_capacity * 2 : 4;
            grid_t *grown = (grid_t *)realloc(bodies.grids, sizeof(grid_t) * (size_t)capacity);
            if (grown == NULL) {
                free(cells);
                wgf_log_error("wgf_arcade3d: out of memory for a grid");
                return false;
            }
            bodies.grids = grown;
            bodies.grid_capacity = capacity;
        }
        grid = &bodies.grids[bodies.grid_count++];
        memset(grid, 0, sizeof(*grid));
        grid->parent = parent;
    }
    bodies.scene++;
    free(grid->cells);
    grid->cells = cells;
    grid->count = count;
    grid->columns = columns;
    grid->rows = rows;
    grid->levels = count / (columns * rows);
    grid->size = size;
    grid->x = x;
    grid->y = y;
    grid->z = z;
    return true;
}

static bool placed(wgf_actor_t parent, int columns, float size, float x, float y, float z)
{
    return wgf_gfx_priv_actor_of(parent) != NULL && columns > 0 && isfinite(size) && size > 0.0f && isfinite(x) &&
           isfinite(y) && isfinite(z);
}

bool wgf_arcade3d_set_grid(wgf_actor_t parent, const int *cells, int count, int columns, int rows, float size, float x,
                           float y, float z)
{
    int *copy;
    if (!wgf_ecs_priv_arcade_enabled(true, "wgf_arcade3d_set_grid")) return false;
    if (!placed(parent, columns, size, x, y, z) || cells == NULL || rows <= 0 || count < columns * rows) return false;
    copy = (int *)malloc(sizeof(int) * (size_t)count);
    if (copy == NULL) {
        wgf_log_error("wgf_arcade3d: out of memory for a grid");
        return false;
    }
    memcpy(copy, cells, sizeof(int) * (size_t)count);
    return put_grid(parent, copy, count, columns, rows, size, x, y, z);
}

bool wgf_arcade3d_set_grid_from_heights(wgf_actor_t parent, const int *heights, int count, int columns, float size,
                                        float x, float y, float z)
{
    int rows, levels = 1, i, level;
    int *cells;
    if (!wgf_ecs_priv_arcade_enabled(true, "wgf_arcade3d_set_grid_from_heights")) return false;
    if (!placed(parent, columns, size, x, y, z) || heights == NULL || count <= 0 || count % columns != 0) return false;
    rows = count / columns;
    for (i = 0; i < count; i++) {
        if (heights[i] < 0) return false;
        if (heights[i] > levels) levels = heights[i];
    }
    cells = (int *)calloc((size_t)count * (size_t)levels, sizeof(int));
    if (cells == NULL) {
        wgf_log_error("wgf_arcade3d: out of memory for a grid");
        return false;
    }
    for (i = 0; i < count; i++) { /* a column solid from the bottom up to its height */
        for (level = 0; level < heights[i]; level++) cells[level * count + i] = 1;
    }
    return put_grid(parent, cells, count * levels, columns, rows, size, x, y, z);
}

bool wgf_arcade3d_clear_grid(wgf_actor_t parent)
{
    grid_t *grid = grid_of(parent);
    if (grid == NULL) return false;
    bodies.scene++;
    free(grid->cells);
    *grid = bodies.grids[--bodies.grid_count];
    return true;
}

/* The index of a grid's cell, or -1 outside it. */
static long cell_at(const grid_t *grid, int column, int row, int level)
{
    if (grid == NULL || column < 0 || row < 0 || level < 0 || column >= grid->columns || row >= grid->rows ||
        level >= grid->levels) {
        return -1;
    }
    return ((long)level * grid->rows + row) * grid->columns + column;
}

int wgf_arcade3d_get_grid_cell(wgf_actor_t parent, int column, int row, int level)
{
    const grid_t *grid = grid_of(parent);
    const long at = cell_at(grid, column, row, level);
    if (!wgf_ecs_priv_arcade_enabled(true, "wgf_arcade3d")) return 0;
    return at >= 0 ? grid->cells[at] : 0;
}

bool wgf_arcade3d_set_grid_cell(wgf_actor_t parent, int column, int row, int level, int value)
{
    grid_t *grid = grid_of(parent);
    const long at = cell_at(grid, column, row, level);
    if (!wgf_ecs_priv_arcade_enabled(true, "wgf_arcade3d")) return false;
    if (at < 0) return false;
    grid->cells[at] = value;
    return true;
}

/* ---- the system --------------------------------------------------------------------- */

static bool add_box(int *count, const float lo[3], const float hi[3])
{
    int k;
    if ((*count + 1) * 6 > bodies.box_capacity) {
        const int capacity = bodies.box_capacity > 0 ? bodies.box_capacity * 2 : 384;
        float *grown = (float *)realloc(bodies.boxes, sizeof(float) * (size_t)capacity);
        if (grown == NULL) return false;
        bodies.boxes = grown;
        bodies.box_capacity = capacity;
    }
    for (k = 0; k < 3; k++) {
        bodies.boxes[*count * 6 + k] = lo[k];
        bodies.boxes[*count * 6 + 3 + k] = hi[k];
    }
    (*count)++;
    return true;
}

/* How far a solid moved since the last tick's gathering: 0 for one that wasn't there. The
 * order is usually the same, so the same index is tried first. */
static void moved_since(solid_t *s, int at)
{
    int i, k;
    for (k = 0; k < 3; k++) s->moved[k] = 0.0f;
    for (i = -1; i < bodies.previous_count; i++) {
        const solid_t *p;
        if (i < 0 && at >= bodies.previous_count) continue;
        p = &bodies.previous[i < 0 ? at : i];
        if (p->actor == s->actor && p->parent == s->parent) {
            for (k = 0; k < 3; k++) s->moved[k] = s->lo[k] - p->lo[k];
            return;
        }
    }
}

/* A number that is another once a mesh collider, its triangles, or a grid is. Asked once a tick, for its
 * first capsule. The boxes, which may move, are each capsule's own to look at (begins_from). */
static uint32_t scene_of(void)
{
    const size_t size = sizeof(solid_t);
    uint32_t version;
    int i;
    for (i = 0; i < bodies.mesh_count; i++) wgf_ecs_priv_trimesh_of(bodies.meshes[i].actor); /* made again now */
    version = wgf_ecs_priv_trimesh_version();
    if (version != bodies.mesh_version || bodies.mesh_count != bodies.scene_mesh_count ||
        (bodies.mesh_count > 0 && memcmp(bodies.meshes, bodies.scene_meshes, size * (size_t)bodies.mesh_count) != 0)) {
        bodies.scene++;
        bodies.mesh_version = version;
        bodies.scene_mesh_count = 0;
        if (bodies.mesh_count > 0) {
            solid_t *copy = (solid_t *)realloc(bodies.scene_meshes, size * (size_t)bodies.mesh_count);
            if (copy != NULL) {
                bodies.scene_meshes = copy;
                bodies.scene_mesh_count = bodies.mesh_count;
                memcpy(copy, bodies.meshes, size * (size_t)bodies.mesh_count);
            }
        }
    }
    return bodies.scene;
}

/* The solid box colliders' bounds this tick, into bodies.solids: every box collider switched
 * on, on an actor without a 3D arcade body. The last tick's are kept in bodies.previous. */
static int gather_solids(wgf_ecs_priv_query_t *colliders)
{
    void *fields[2];
    wgf_ecs_priv_id_t entity;
    int count = 0;
    { /* the two buffers swap: this tick's becomes the last */
        solid_t *swap = bodies.previous;
        const int capacity = bodies.previous_capacity;
        bodies.previous = bodies.solids;
        bodies.previous_capacity = bodies.solid_capacity;
        bodies.previous_count = bodies.solid_count;
        bodies.solids = swap;
        bodies.solid_capacity = capacity;
    }
    bodies.mesh_count = 0;
    wgf_ecs_priv_store_walk(colliders);
    while (wgf_ecs_priv_store_next(colliders, fields, &entity)) {
        const wgf_ecs_priv_collider_t *c = (const wgf_ecs_priv_collider_t *)fields[0];
        const wgf_ecs_priv_ref_t *ref = (const wgf_ecs_priv_ref_t *)fields[1];
        const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(ref->actor);
        float box[6];
        if (actor_ptr == NULL || actor_ptr->disabled_tree || !c->enabled) continue; /* it doesn't meet anything */
        if (c->shape == WGF_COLLIDER_SHAPE_MESH) { /* a capsule's to meet */
            if (bodies.mesh_count == bodies.mesh_capacity) {
                const int capacity = bodies.mesh_capacity > 0 ? bodies.mesh_capacity * 2 : 8;
                solid_t *grown = (solid_t *)realloc(bodies.meshes, sizeof(solid_t) * (size_t)capacity);
                if (grown == NULL) continue;
                bodies.meshes = grown;
                bodies.mesh_capacity = capacity;
            }
            memset(&bodies.meshes[bodies.mesh_count], 0, sizeof(solid_t));
            bodies.meshes[bodies.mesh_count].actor = ref->actor;
            bodies.meshes[bodies.mesh_count].parent = actor_ptr->parent;
            bodies.meshes[bodies.mesh_count++].layer = c->layer;
            continue;
        }
        if (c->shape != WGF_COLLIDER_SHAPE_BOX || wgf_actor_has_component(ref->actor, WGF_COMPONENT_ARCADE3D)) continue;
        if (count == bodies.solid_capacity) {
            const int capacity = bodies.solid_capacity > 0 ? bodies.solid_capacity * 2 : 64;
            solid_t *grown = (solid_t *)realloc(bodies.solids, sizeof(solid_t) * (size_t)capacity);
            if (grown == NULL) break;
            bodies.solids = grown;
            bodies.solid_capacity = capacity;
        }
        if (!wgf_ecs_priv_collider_box(c, actor_ptr, box)) continue;
        bodies.solids[count].actor = ref->actor;
        bodies.solids[count].parent = actor_ptr->parent;
        bodies.solids[count].layer = c->layer;
        memcpy(bodies.solids[count].lo, box, sizeof(float) * 3);
        memcpy(bodies.solids[count].hi, box + 3, sizeof(float) * 3);
        moved_since(&bodies.solids[count], count);
        count++;
    }
    bodies.solid_count = count;
    return count;
}

/* The solid cells of `grid` within lo..hi, as boxes. */
static void grid_boxes(const grid_t *grid, const float lo[3], const float hi[3], int *count)
{
    const float origin[3] = {grid->x, grid->y, grid->z};
    const int limit[3] = {grid->columns, grid->levels, grid->rows};
    int first[3], last[3], k, c, l, r;
    for (k = 0; k < 3; k++) {
        first[k] = (int)floorf((lo[k] - origin[k]) / grid->size);
        last[k] = (int)floorf((hi[k] - origin[k]) / grid->size);
        if (first[k] < 0) first[k] = 0;
        if (last[k] >= limit[k]) last[k] = limit[k] - 1;
    }
    for (l = first[1]; l <= last[1]; l++) {
        for (r = first[2]; r <= last[2]; r++) {
            for (c = first[0]; c <= last[0]; c++) {
                const int at[3] = {c, l, r};
                float cell_lo[3], cell_hi[3];
                if (grid->cells[((long)l * grid->rows + r) * grid->columns + c] == 0) continue;
                for (k = 0; k < 3; k++) {
                    cell_lo[k] = origin[k] + (float)at[k] * grid->size;
                    cell_hi[k] = cell_lo[k] + grid->size;
                }
                if (!add_box(count, cell_lo, cell_hi)) return;
            }
        }
    }
}

static bool solid_to(const solid_t *s, const wgf_gfx_priv_actor_t *actor_ptr, int32_t mask)
{
    return s->parent == actor_ptr->parent && (s->layer & mask) != 0;
}

/* The boxes solid to a body near its way from lo..hi by d, leaving out `skip` (0 for none):
 * how many, in bodies.boxes. */
static int near_way(const wgf_gfx_priv_actor_t *actor_ptr, int32_t mask, wgf_actor_t skip, int count,
                    const float lo[3], const float hi[3], const float d[3])
{
    float way_lo[3], way_hi[3];
    const grid_t *grid = grid_of(actor_ptr->parent);
    int box_count = 0, i, k;
    for (k = 0; k < 3; k++) {
        way_lo[k] = fminf(lo[k], lo[k] + d[k]) - 1.0f;
        way_hi[k] = fmaxf(hi[k], hi[k] + d[k]) + 1.0f;
    }
    for (i = 0; i < count; i++) {
        const solid_t *s = &bodies.solids[i];
        if (!solid_to(s, actor_ptr, mask) || s->actor == skip) continue;
        if (s->hi[0] < way_lo[0] || s->lo[0] > way_hi[0] || s->hi[1] < way_lo[1] || s->lo[1] > way_hi[1] ||
            s->hi[2] < way_lo[2] || s->lo[2] > way_hi[2]) {
            continue;
        }
        if (!add_box(&box_count, s->lo, s->hi)) break;
    }
    if (grid != NULL) grid_boxes(grid, way_lo, way_hi, &box_count);
    return box_count;
}

/* Moves a box lo..hi by d against the solids near its way, leaving out `skip`; `out` as
 * wgf_collide3d_move_boxes', its box moved to where it ended. */
static void shift(const wgf_gfx_priv_actor_t *actor_ptr, int32_t mask, wgf_actor_t skip, int count, float lo[3],
                  float hi[3], const float d[3], float out[9])
{
    const int box_count = near_way(actor_ptr, mask, skip, count, lo, hi, d);
    int k;
    wgf_collide3d_move_boxes(lo[0], lo[1], lo[2], hi[0], hi[1], hi[2], d[0], d[1], d[2], bodies.boxes, box_count * 6,
                             out, 9);
    for (k = 0; k < 3; k++) {
        hi[k] += out[k] - lo[k];
        lo[k] = out[k];
    }
}

/* Carries a body by the box collider it stood on, then pushes it out of each box collider
 * that moved into it, the way that collider moved, on the axis needing the least push. */
static void carry(const wgf_ecs_priv_arcade3d_t *b, const wgf_gfx_priv_actor_t *actor_ptr, int count, float lo[3],
                  float hi[3])
{
    float out[9];
    int i, k;
    for (i = 0; b->ground != 0 && i < count; i++) {
        const solid_t *s = &bodies.solids[i];
        if (s->actor != b->ground || !solid_to(s, actor_ptr, b->solid_mask)) continue;
        if (s->moved[0] != 0.0f || s->moved[1] != 0.0f || s->moved[2] != 0.0f) {
            shift(actor_ptr, b->solid_mask, s->actor, count, lo, hi, s->moved, out);
            if (lo[1] > s->hi[1] - TOUCH && lo[1] < s->hi[1] + TOUCH) { /* on it, exactly */
                hi[1] += s->hi[1] - lo[1];
                lo[1] = s->hi[1];
            }
        }
        break;
    }
    for (i = 0; i < count; i++) {
        const solid_t *s = &bodies.solids[i];
        float push[3] = {0, 0, 0}, d[3] = {0, 0, 0};
        int axis = -1;
        if ((s->moved[0] == 0.0f && s->moved[1] == 0.0f && s->moved[2] == 0.0f) ||
            !solid_to(s, actor_ptr, b->solid_mask)) {
            continue;
        }
        for (k = 0; k < 3; k++) {
            if (hi[k] <= s->lo[k] + TOUCH || lo[k] >= s->hi[k] - TOUCH) break; /* not inside it */
        }
        if (k < 3) continue;
        for (k = 0; k < 3; k++) {
            if (s->moved[k] > 0.0f) push[k] = s->hi[k] - lo[k];
            if (s->moved[k] < 0.0f) push[k] = s->lo[k] - hi[k];
            if (push[k] != 0.0f && (axis < 0 || fabsf(push[k]) < fabsf(push[axis]))) axis = k;
        }
        if (axis < 0) continue;
        d[axis] = push[axis];
        shift(actor_ptr, b->solid_mask, s->actor, count, lo, hi, d, out);
        if (axis == 1 && push[1] > 0.0f && lo[1] < s->hi[1] + TOUCH) { /* pushed up onto it */
            hi[1] += s->hi[1] - lo[1];
            lo[1] = s->hi[1];
        }
    }
}

/* The box collider a box stands on, its bottom on its top: the one under the most of it, or 0. */
static wgf_actor_t ground_of(const wgf_ecs_priv_arcade3d_t *b, const wgf_gfx_priv_actor_t *actor_ptr, int count,
                             const float lo[3], const float hi[3])
{
    wgf_actor_t best = 0;
    float most = 0.0f;
    int i;
    for (i = 0; i < count; i++) {
        const solid_t *s = &bodies.solids[i];
        const float across = fminf(hi[0], s->hi[0]) - fmaxf(lo[0], s->lo[0]);
        const float deep = fminf(hi[2], s->hi[2]) - fmaxf(lo[2], s->lo[2]);
        if (!solid_to(s, actor_ptr, b->solid_mask) || fabsf(lo[1] - s->hi[1]) > TOUCH || across <= 0.0f ||
            deep <= 0.0f) {
            continue;
        }
        if (across * deep > most) {
            most = across * deep;
            best = s->actor;
        }
    }
    return best;
}

/* ---- a capsule's move ------------------------------------------------------------------ */

/* A triangle a capsule may meet this tick, from `actor` (0 for the grid's). */
static void add_tri(const float v[9], wgf_actor_t actor)
{
    if (bodies.tri_count == bodies.tri_capacity) {
        const int capacity = bodies.tri_capacity > 0 ? bodies.tri_capacity * 2 : 96;
        triangle_t *grown = (triangle_t *)realloc(bodies.tri, sizeof(triangle_t) * (size_t)capacity);
        if (grown == NULL) return;
        bodies.tri = grown;
        bodies.tri_capacity = capacity;
    }
    wgf_ecs_priv_triangle_make(&bodies.tri[bodies.tri_count++], v, actor);
}

/* A box's faces as twelve triangles. */
static void add_box_tris(const float lo[3], const float hi[3], wgf_actor_t actor)
{
    /* each face wound counter-clockwise seen from outside, as a model's are: its winding is its way out */
    static const int faces[6][4] = {{4, 6, 2, 0}, {3, 7, 5, 1}, {1, 5, 4, 0}, {6, 7, 3, 2}, {2, 3, 1, 0}, {5, 7, 6, 4}};
    float corner[8][3];
    int i, f;
    for (i = 0; i < 8; i++) {
        corner[i][0] = (i & 1) ? hi[0] : lo[0];
        corner[i][1] = (i & 2) ? hi[1] : lo[1];
        corner[i][2] = (i & 4) ? hi[2] : lo[2];
    }
    for (f = 0; f < 6; f++) {
        const float *a = corner[faces[f][0]], *b = corner[faces[f][1]];
        const float *c = corner[faces[f][2]], *d = corner[faces[f][3]];
        const float t0[9] = {a[0], a[1], a[2], b[0], b[1], b[2], c[0], c[1], c[2]};
        const float t1[9] = {a[0], a[1], a[2], c[0], c[1], c[2], d[0], d[1], d[2]};
        add_tri(t0, actor);
        add_tri(t1, actor);
    }
}

/* What is solid to a capsule within lo..hi but the mesh colliders, as triangles in bodies.tri: its box
 * colliders' and its grid's cells'. */
static void collect(const wgf_gfx_priv_actor_t *actor_ptr, int32_t mask, int solid_count, const float lo[3],
                    const float hi[3])
{
    const grid_t *grid = grid_of(actor_ptr->parent);
    int i, box_count = 0;
    bodies.tri_count = 0;
    for (i = 0; i < solid_count; i++) {
        const solid_t *s = &bodies.solids[i];
        if (!solid_to(s, actor_ptr, mask) || s->hi[0] < lo[0] || s->lo[0] > hi[0] || s->hi[1] < lo[1] ||
            s->lo[1] > hi[1] || s->hi[2] < lo[2] || s->lo[2] > hi[2]) {
            continue;
        }
        add_box_tris(s->lo, s->hi, s->actor);
    }
    if (grid != NULL) {
        grid_boxes(grid, lo, hi, &box_count);
        for (i = 0; i < box_count; i++) add_box_tris(bodies.boxes + i * 6, bodies.boxes + i * 6 + 3, 0);
    }
}

/* A capsule: its radius, the half of its upright line between its ends' centres, and the cosine of
 * its steepest ground. */
typedef struct capsule_t {
    float r, line, slope;
    float lift; /* its step height: an edge of walkable ground no higher above its bottom lifts it, */
    float top;  /* nor higher than this, its step height above its bottom as its tick began: raised to try a
                   ledge, it doesn't step up from there again */
    bool raised; /* trying a ledge: what is above `top` isn't ground, however it is met */
    near_t *mesh; /* the mesh colliders' triangles near it, kept from tick to tick */
    const wgf_gfx_priv_actor_t *actor_ptr; /* and what is solid to it */
    int32_t mask;
    int solid_count;
} capsule_t;

/* What a capsule met as it was pushed out. */
typedef struct contact_t {
    bool ground, ceiling;
    float ground_sum[3];
    wgf_actor_t ground_actor;
    float walls[8][3]; /* the walls' ways out, level */
    int wall_count;
} contact_t;

/* How far a box is from the line of the capsule at `pos`, squared: no farther than what is in it. */
static inline float box_away(const capsule_t *c, const float pos[3], const float box[6])
{
    const float low = pos[1] - c->line, high = pos[1] + c->line;
    const float x = pos[0] < box[0] ? box[0] - pos[0] : pos[0] > box[3] ? pos[0] - box[3] : 0.0f;
    const float z = pos[2] < box[2] ? box[2] - pos[2] : pos[2] > box[5] ? pos[2] - box[5] : 0.0f;
    const float y = high < box[1] ? box[1] - high : low > box[4] ? low - box[4] : 0.0f;
    return x * x + y * y + z * z;
}

/* The capsule at `pos` pushed out of triangle `t`, if it is inside it; false if it isn't. Ground
 * pushes it straight up (so it doesn't slide down a slope it may stand on), and so does the edge
 * of walkable ground under its bottom's centre no higher than its step height (so it rides up a
 * step's edge, where the way out of the edge alone would read as a wall); a wall pushes it level
 * (so it doesn't climb one); a ceiling down. */
static bool push_out(const capsule_t *c, float pos[3], const triangle_t *t, contact_t *hit)
{
    const float *v = t->v;
    const float p0[3] = {pos[0], pos[1] - c->line, pos[2]}, p1[3] = {pos[0], pos[1] + c->line, pos[2]};
    float s[3], q[3], n[3], face[3], dist, depth;
    bool low;
    const float *cached = t->face;
    const float step_top = fminf(p0[1] - c->r + c->lift, c->top) + 1e-4f; /* the highest it may step onto */
    float d2;
    int k;
    /* its box farther than the radius: the exact test isn't needed */
    if (box_away(c, pos, t->box) > c->r * c->r + 1e-6f) return false;
    if (cached[0] == 0.0f && cached[1] == 0.0f && cached[2] == 0.0f) return false; /* no area */
    { /* its line on one side of the triangle's plane, its radius from it (but for rounding, which would push it
         out again of what it was just pushed out of): the triangle is no nearer */
        const float side = (p0[0] - v[0]) * cached[0] + (p0[2] - v[2]) * cached[2];
        const float s0 = side + (p0[1] - v[1]) * cached[1], s1 = side + (p1[1] - v[1]) * cached[1];
        const float clear = c->r - 1e-5f;
        if ((s0 > clear && s1 > clear) || (s0 < -clear && s1 < -clear)) return false;
    }
    d2 = wgf_ecs_priv_segment_triangle(p0, p1, v, s, q);
    if (d2 >= c->r * c->r - 1e-8f) return false;
    memcpy(face, cached, sizeof(face));
    dist = sqrtf(d2);
    if (dist > 1e-5f) {
        for (k = 0; k < 3; k++) n[k] = (s[k] - q[k]) / dist;
    } else { /* its line in the triangle: out along the face */
        memcpy(n, face, sizeof(n));
    }
    depth = c->r - dist;
    low = fmaxf(v[1], fmaxf(v[4], v[7])) <= step_top; /* its top within a step */
    if (n[1] < c->slope && face[1] >= c->slope && q[1] < p0[1] && q[1] <= step_top) {
        const float dx = p0[0] - q[0], dz = p0[2] - q[2], level = dx * dx + dz * dz; /* an edge to ride up */
        if (level < c->r * c->r) {
            pos[1] += q[1] + sqrtf(c->r * c->r - level) - p0[1];
            hit->ground = true;
            for (k = 0; k < 3; k++) hit->ground_sum[k] += face[k];
            if (t->actor != 0) hit->ground_actor = t->actor;
            return true;
        }
    }
    if (!(c->raised && q[1] > step_top) && (n[1] >= c->slope || (low && n[1] > 0.05f))) {
        /* ground it may stand on, or a step's chamfer or lip */
        pos[1] += depth / n[1];
        hit->ground = true;
        for (k = 0; k < 3; k++) hit->ground_sum[k] += n[k];
        if (t->actor != 0) hit->ground_actor = t->actor;
    } else if (n[1] <= -0.7f) { /* a ceiling */
        for (k = 0; k < 3; k++) pos[k] += n[k] * depth;
        hit->ceiling = true;
    } else { /* a wall: out level */
        const float level = sqrtf(n[0] * n[0] + n[2] * n[2]);
        if (level < 1e-5f) return false;
        const bool ledge = low; /* its top low enough to step onto: not a wall */
        pos[0] += n[0] / level * (depth / level);
        pos[2] += n[2] / level * (depth / level);
        if (!ledge && hit->wall_count < 8) {
            hit->walls[hit->wall_count][0] = n[0] / level;
            hit->walls[hit->wall_count][1] = 0.0f;
            hit->walls[hit->wall_count++][2] = n[2] / level;
        }
    }
    return true;
}

/* `t` into `n` where it is near enough, among the walkable ones or in bodies.rest, `rest` of them so far. */
static void add_near(const capsule_t *c, near_t *n, const triangle_t *t, int *rest)
{
    const float reach = c->r + n->slack;
    if (box_away(c, n->at, t->box) > reach * reach) return;
    if (t->face[1] >= c->slope) n->items[n->walkable++] = t; /* no area: 0 */
    else bodies.rest[(*rest)++] = t;
}

/* Room for `more` triangles in `n` and in bodies.rest. */
static bool near_room(near_t *n, int more)
{
    const int count = n->count + more;
    if (count > n->capacity) {
        const triangle_t **grown = (const triangle_t **)realloc((void *)n->items, sizeof(*grown) * (size_t)count);
        if (grown == NULL) return false;
        n->items = grown;
        n->capacity = count;
    }
    if (count > bodies.rest_capacity) {
        const triangle_t **grown = (const triangle_t **)realloc((void *)bodies.rest, sizeof(*grown) * (size_t)count);
        if (grown == NULL) return false;
        bodies.rest = grown;
        bodies.rest_capacity = count;
    }
    return true;
}

/* The triangles near the capsule at `pos`, within `slack` more than its radius, into `n`: the mesh
 * colliders' where `meshes`, else the others'. */
static void look_near(const capsule_t *c, near_t *n, const float pos[3], float slack, bool meshes)
{
    float lo[3], hi[3];
    int i, j, rest = 0;
    n->walkable = n->count = 0;
    n->slack = slack;
    n->known = true;
    memcpy(n->at, pos, sizeof(n->at));
    for (i = 0; i < 3; i++) {
        lo[i] = pos[i] - c->r - slack - (i == 1 ? c->line : 0.0f);
        hi[i] = pos[i] + c->r + slack + (i == 1 ? c->line : 0.0f);
    }
    if (!meshes) {
        collect(c->actor_ptr, c->mask, c->solid_count, lo, hi);
        if (!near_room(n, bodies.tri_count)) return;
        for (i = 0; i < bodies.tri_count; i++) add_near(c, n, &bodies.tri[i], &rest);
    }
    for (i = 0; meshes && i < bodies.mesh_count; i++) {
        const solid_t *m = &bodies.meshes[i];
        wgf_ecs_priv_trimesh_t *mesh;
        int found;
        if (!solid_to(m, c->actor_ptr, c->mask) || (mesh = wgf_ecs_priv_trimesh_of(m->actor)) == NULL) continue;
        if (bodies.found_capacity < mesh->count + 1) {
            int *grown = (int *)realloc(bodies.found, sizeof(int) * (size_t)(mesh->count + 1));
            if (grown == NULL) continue;
            bodies.found = grown;
            bodies.found_capacity = mesh->count + 1;
        }
        found = wgf_ecs_priv_trimesh_near(mesh, lo, hi, bodies.found, mesh->count);
        n->count = n->walkable + rest;
        if (!near_room(n, found)) break;
        for (j = 0; j < found; j++) add_near(c, n, &mesh->tri[bodies.found[j]], &rest);
    }
    if (rest > 0) memcpy((void *)(n->items + n->walkable), (const void *)bodies.rest, sizeof(*n->items) * (size_t)rest);
    n->count = n->walkable + rest;
}

static bool past(const near_t *n, const float pos[3])
{
    const float x = pos[0] - n->at[0], y = pos[1] - n->at[1], z = pos[2] - n->at[2];
    return !n->known || x * x + y * y + z * z > n->slack * n->slack;
}

/* Both lists as the capsule at `pos` needs them; false where they are already. */
static bool look_again(const capsule_t *c, const float pos[3])
{
    const bool meshes = past(c->mesh, pos), loose = past(&bodies.loose, pos);
    if (meshes) look_near(c, c->mesh, pos, c->r * NEAR, true);
    if (loose) look_near(c, &bodies.loose, pos, c->r * NEAR_LOOSE, false);
    return meshes || loose;
}

/* The capsule at `pos` pushed out of every triangle it is inside: walkable faces first, so a step's
 * top lifts it before its side pushes it back. A few rounds, until nothing pushes it: false where
 * something still did. */
static bool resolve(const capsule_t *c, float pos[3], contact_t *hit)
{
    int round, part, i;
    look_again(c, pos);
    for (round = 0; round < 4; round++) {
        bool pushed = false, moved_on = false;
        for (part = 0; part < 4 && !moved_on; part++) { /* the walkable ones of both lists, then the others */
            const near_t *n = part % 2 == 0 ? c->mesh : &bodies.loose;
            const int end = part < 2 ? n->walkable : n->count;
            for (i = part < 2 ? 0 : n->walkable; i < end; i++) {
                if (!push_out(c, pos, n->items[i], hit)) continue;
                pushed = true;
                if (look_again(c, pos)) { /* those near it now, from the first */
                    moved_on = true;
                    break;
                }
            }
        }
        if (!pushed) return true;
    }
    return false;
}

/* The capsule moved from `pos` by `d`, in steps no longer than half its radius, pushed out after
 * each: whether it ends outside everything. Raised over a ledge, and moved down, it stops as it lands,
 * in finer steps: at a creep it is over the edge by little, and past it the edge would push it back off. */
static bool slide(const capsule_t *c, float pos[3], const float d[3], contact_t *hit)
{
    const float length = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    const bool landing = c->raised && d[1] < 0.0f;
    int steps = (int)ceilf(length / (c->r * (landing ? 0.15f : 0.5f))), s, k;
    bool out = false;
    if (steps < 1) steps = 1;
    if (steps > 32) steps = 32;
    for (s = 0; s < steps; s++) {
        for (k = 0; k < 3; k++) pos[k] += d[k] / (float)steps;
        out = resolve(c, pos, hit);
        if (landing && hit->ground) break;
    }
    return out;
}

static float level_way(const float from[3], const float to[3])
{
    const float dx = to[0] - from[0], dz = to[2] - from[2];
    return dx * dx + dz * dz;
}

/* What a capsule's tick begins from: with these as they were, it ends as it did. */
static void begins_from(const wgf_ecs_priv_arcade3d_t *b, const wgf_gfx_priv_actor_t *actor_ptr, int solid_count,
                        uint32_t scene, float dt, uint32_t out[WGF_ECS_PRIV_STILL])
{
    const float across = 2.0f * b->radius * fmaxf(fabsf(actor_ptr->scale.x), fabsf(actor_ptr->scale.z)) + 0.1f;
    const float tall = b->height * fabsf(actor_ptr->scale.y) + b->step_height + 0.1f;
    const wgf_vec3_t p = actor_ptr->position;
    uint32_t boxes = 2166136261u;
    int i;
    const float n[] = {actor_ptr->position.x, actor_ptr->position.y, actor_ptr->position.z,
                       actor_ptr->scale.x, actor_ptr->scale.y, actor_ptr->scale.z,
                       b->vx, b->vy, b->vz, b->gravity, b->max_fall, b->radius, b->height, b->step_height,
                       b->max_slope, b->air_time, b->ground_normal[1], dt};
    memcpy(out, n, sizeof(n));
    out[18] = (uint32_t)b->solid_mask;
    out[19] = b->ground;
    out[20] = actor_ptr->parent;
    out[21] = scene;
    for (i = 0; i < solid_count; i++) { /* the boxes it could meet, where they are and how they moved */
        const solid_t *s = &bodies.solids[i];
        uint32_t words[sizeof(solid_t) / sizeof(uint32_t)];
        size_t w;
        if (s->lo[0] > p.x + across || s->hi[0] < p.x - across || s->lo[2] > p.z + across ||
            s->hi[2] < p.z - across || s->lo[1] > p.y + tall || s->hi[1] < p.y - tall) {
            continue;
        }
        memcpy(words, s, sizeof(words));
        for (w = 0; w < sizeof(words) / sizeof(words[0]); w++) boxes = (boxes ^ words[w]) * 16777619u;
    }
    out[22] = boxes;
}

/* What is kept of `actor`'s capsule, begun anew where it, or the scene, isn't as it was. */
static kept_t *kept_of(wgf_actor_t actor, const capsule_t *c, uint32_t scene)
{
    const int index = WGF_CORE_PRIV_HANDLE_INDEX(actor);
    kept_t *kept = &bodies.spare;
    if (index >= bodies.kept_count) {
        int count = bodies.kept_count > 0 ? bodies.kept_count : 64;
        kept_t *grown;
        while (count <= index) count *= 2;
        grown = (kept_t *)realloc(bodies.kept, sizeof(kept_t) * (size_t)count);
        if (grown != NULL) {
            memset(grown + bodies.kept_count, 0, sizeof(kept_t) * (size_t)(count - bodies.kept_count));
            bodies.kept = grown;
            bodies.kept_count = count;
        }
    }
    if (index < bodies.kept_count) kept = &bodies.kept[index];
    if (kept->actor != actor || kept->parent != c->actor_ptr->parent || kept->scene != scene || kept->mask != c->mask ||
        kept->r != c->r || kept->line != c->line || kept->slope != c->slope) {
        kept->actor = actor;
        kept->parent = c->actor_ptr->parent;
        kept->scene = scene;
        kept->mask = c->mask;
        kept->r = c->r, kept->line = c->line, kept->slope = c->slope;
        kept->near.known = kept->settled = false;
    }
    return kept;
}

/* A capsule body moved through a tick: carried by the box it stood on, its velocity's way slid
 * along what is solid, stepping up a ledge it walks into and down one it walks off. */
static void capsule_step(wgf_ecs_priv_arcade3d_t *b, wgf_gfx_priv_actor_t *actor_ptr, wgf_actor_t actor,
                         int solid_count, uint32_t scene, float dt)
{
    const wgf_vec3_t began = actor_ptr->position;
    uint32_t from[WGF_ECS_PRIV_STILL];
    const float sx = fabsf(actor_ptr->scale.x), sz = fabsf(actor_ptr->scale.z);
    const bool was_grounded = b->air_time == 0.0f && b->ground_normal[1] > 0.0f;
    capsule_t c;
    contact_t hit;
    kept_t *kept;
    bool out;
    float pos[3], start[3], d[3], half;
    int i, k;
    begins_from(b, actor_ptr, solid_count, scene, dt, from);
    if (b->still && memcmp(from, b->still_from, sizeof(from)) == 0) return;
    c.r = b->radius * (sx > sz ? sx : sz);
    half = b->height * fabsf(actor_ptr->scale.y) * 0.5f;
    c.line = half - c.r > 0.0f ? half - c.r : 0.0f;
    c.slope = cosf(b->max_slope) - 1e-4f;
    c.lift = b->step_height;
    pos[0] = actor_ptr->position.x, pos[1] = actor_ptr->position.y, pos[2] = actor_ptr->position.z;
    for (i = 0; b->ground != 0 && i < solid_count; i++) { /* carried by the box it stood on */
        if (bodies.solids[i].actor == b->ground) {
            for (k = 0; k < 3; k++) pos[k] += bodies.solids[i].moved[k];
            break;
        }
    }
    b->vy -= b->gravity * dt;
    if (b->max_fall > 0.0f && b->vy < -b->max_fall) b->vy = -b->max_fall;
    if (was_grounded && b->vy < 0.0f) b->vy = -b->gravity * dt; /* pressed to the ground, not falling through it */
    d[0] = b->vx * dt, d[1] = b->vy * dt, d[2] = b->vz * dt;
    c.top = pos[1] - c.line - c.r + c.lift;
    c.raised = false;
    c.actor_ptr = actor_ptr;
    c.mask = b->solid_mask;
    c.solid_count = solid_count;
    kept = kept_of(actor, &c, scene);
    c.mesh = &kept->near;
    bodies.loose.known = false;
    memcpy(start, pos, sizeof(pos));
    memset(&hit, 0, sizeof(hit));
    look_again(&c, pos);
    /* where it was left, it is outside every mesh still: only a box or the grid's cells may have come into it */
    if (!kept->settled || bodies.loose.count > 0 || memcmp(pos, kept->left_at, sizeof(pos)) != 0) {
        resolve(&c, pos, &hit);
    }
    out = slide(&c, pos, d, &hit);
    /* held back (a wall, a riser's chamfer, the board above an open riser): over it, as a ledge? */
    if (b->step_height > 0.0f && (was_grounded || hit.ground) && d[0] * d[0] + d[2] * d[2] > 1e-10f &&
        (hit.wall_count > 0 || level_way(start, pos) < (d[0] * d[0] + d[2] * d[2]) * 0.25f)) {
        contact_t up;
        float tried[3], level[3] = {d[0], 0.0f, d[2]}, rise[3] = {0.0f, b->step_height, 0.0f};
        float drop[3] = {0.0f, -b->step_height - 0.01f, 0.0f};
        memcpy(tried, start, sizeof(tried));
        memset(&up, 0, sizeof(up));
        c.raised = true;
        slide(&c, tried, rise, &up);
        if (!up.ceiling) {
            memset(&up, 0, sizeof(up));
            slide(&c, tried, level, &up);
            up.ground = false;
            const bool lands = slide(&c, tried, drop, &up);
            if (up.ground && level_way(start, tried) > level_way(start, pos) + 1e-6f) {
                memcpy(pos, tried, sizeof(pos));
                hit = up;
                out = lands;
            }
        }
        c.raised = false;
    }
    if (b->step_height > 0.0f && was_grounded && !hit.ground && b->vy <= 0.0f) { /* off a ledge: down onto it */
        contact_t down;
        float tried[3], drop[3] = {0.0f, -b->step_height, 0.0f};
        memcpy(tried, pos, sizeof(tried));
        memset(&down, 0, sizeof(down));
        const bool lands = slide(&c, tried, drop, &down);
        if (down.ground) {
            memcpy(pos, tried, sizeof(pos));
            out = lands;
            hit.ground = true;
            memcpy(hit.ground_sum, down.ground_sum, sizeof(hit.ground_sum));
            hit.ground_actor = down.ground_actor;
        }
    }
    actor_ptr->position.x = pos[0];
    actor_ptr->position.y = pos[1];
    actor_ptr->position.z = pos[2];
    wgf_gfx_priv_actor_transform_changed(actor);
    b->blocked[0] = b->blocked[1] = b->blocked[2] = 0;
    for (i = 0; i < hit.wall_count; i++) { /* what it walked into: its velocity that way stopped */
        const float *n = hit.walls[i];
        const float into = b->vx * n[0] + b->vz * n[2];
        if (n[0] > 0.3f) b->blocked[0] = -1;
        if (n[0] < -0.3f) b->blocked[0] = 1;
        if (n[2] > 0.3f) b->blocked[2] = -1;
        if (n[2] < -0.3f) b->blocked[2] = 1;
        if (into < 0.0f) b->vx -= into * n[0], b->vz -= into * n[2];
    }
    if (hit.ceiling) {
        b->blocked[1] = 1;
        if (b->vy > 0.0f) b->vy = 0.0f;
    }
    if (hit.ground) {
        const float length = sqrtf(hit.ground_sum[0] * hit.ground_sum[0] + hit.ground_sum[1] * hit.ground_sum[1] +
                                   hit.ground_sum[2] * hit.ground_sum[2]);
        b->blocked[1] = -1;
        if (b->vy < 0.0f) b->vy = 0.0f;
        for (k = 0; k < 3; k++) b->ground_normal[k] = length > 0.0f ? hit.ground_sum[k] / length : (k == 1);
        b->air_time = 0.0f;
    } else {
        b->ground_normal[0] = b->ground_normal[1] = b->ground_normal[2] = 0.0f;
        b->air_time += dt;
    }
    b->ground = hit.ground ? hit.ground_actor : 0;
    /* standing where it stood, to a micrometer: exactly there, and so again until something changes */
    b->still = hit.ground && b->vx == 0.0f && b->vz == 0.0f && fabsf(pos[0] - began.x) < 1e-6f &&
               fabsf(pos[1] - began.y) < 1e-6f && fabsf(pos[2] - began.z) < 1e-6f;
    if (b->still) {
        actor_ptr->position = began;
        pos[0] = began.x, pos[1] = began.y, pos[2] = began.z;
        begins_from(b, actor_ptr, solid_count, scene, dt, b->still_from);
        b->still = memcmp(from, b->still_from, sizeof(from)) == 0;
    }
    kept->settled = out;
    memcpy(kept->left_at, pos, sizeof(pos));
}

static void step(float dt, wgf_ecs_priv_query_t *query, wgf_ecs_priv_query_t *colliders)
{
    void *fields[2];
    wgf_ecs_priv_id_t entity;
    int solid_count = -1; /* gathered once there is a body */
    uint32_t scene = 0;
    bool scene_known = false;
    if (!(dt > 0.0f)) return;
    wgf_ecs_priv_trimesh_tick();
    wgf_ecs_priv_store_walk(query);
    while (wgf_ecs_priv_store_next(query, fields, &entity)) {
        wgf_ecs_priv_arcade3d_t *b = (wgf_ecs_priv_arcade3d_t *)fields[0];
        const wgf_ecs_priv_ref_t *ref = (const wgf_ecs_priv_ref_t *)fields[1];
        wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(ref->actor);
        float half[3], lo[3], hi[3], d[3], out[9], centre[3];
        float *velocity[3];
        int k;
        /* disabled or paused: left as it is */
        if (actor_ptr == NULL || wgf_gfx_priv_actor_is_stopped_in_tree(ref->actor)) continue;
        if (solid_count < 0) solid_count = gather_solids(colliders);
        if (b->shape == WGF_ARCADE3D_SHAPE_CAPSULE) {
            if (!scene_known) scene = scene_of();
            scene_known = true;
            capsule_step(b, actor_ptr, ref->actor, solid_count, scene, dt);
            continue;
        }
        b->vy -= b->gravity * dt; /* y up: gravity pulls toward -y */
        if (b->max_fall > 0.0f && b->vy < -b->max_fall) b->vy = -b->max_fall;
        half[0] = b->width * fabsf(actor_ptr->scale.x) * 0.5f;
        half[1] = b->height * fabsf(actor_ptr->scale.y) * 0.5f;
        half[2] = b->depth * fabsf(actor_ptr->scale.z) * 0.5f;
        centre[0] = actor_ptr->position.x, centre[1] = actor_ptr->position.y, centre[2] = actor_ptr->position.z;
        for (k = 0; k < 3; k++) lo[k] = centre[k] - half[k], hi[k] = centre[k] + half[k];
        carry(b, actor_ptr, solid_count, lo, hi);
        d[0] = b->vx * dt, d[1] = b->vy * dt, d[2] = b->vz * dt;
        shift(actor_ptr, b->solid_mask, 0, solid_count, lo, hi, d, out);
        actor_ptr->position.x = lo[0] + half[0];
        actor_ptr->position.y = lo[1] + half[1];
        actor_ptr->position.z = lo[2] + half[2];
        wgf_gfx_priv_actor_transform_changed(ref->actor);
        velocity[0] = &b->vx, velocity[1] = &b->vy, velocity[2] = &b->vz;
        for (k = 0; k < 3; k++) {
            b->blocked[k] = (int8_t)(out[3 + k * 2] != 0.0f ? -1 : out[4 + k * 2] != 0.0f ? 1 : 0);
            if (b->blocked[k] != 0 && (float)b->blocked[k] * *velocity[k] > 0.0f) *velocity[k] = 0.0f;
        }
        b->ground = b->blocked[1] < 0 ? ground_of(b, actor_ptr, solid_count, lo, hi) : 0;
        b->air_time = b->blocked[1] < 0 ? 0.0f : b->air_time + dt;
    }
}

static void stop(void)
{
    int i;
    for (i = 0; i < bodies.grid_count; i++) free(bodies.grids[i].cells);
    free(bodies.grids);
    free(bodies.solids);
    free(bodies.previous);
    free(bodies.boxes);
    free(bodies.meshes);
    for (i = 0; i < bodies.kept_count; i++) free((void *)bodies.kept[i].near.items);
    free(bodies.kept);
    free((void *)bodies.spare.near.items);
    free((void *)bodies.loose.items);
    free(bodies.tri);
    free(bodies.found);
    free((void *)bodies.rest);
    free(bodies.scene_meshes);
    memset(&bodies, 0, sizeof(bodies));
}

/* ---- enabled (wgf_app_enable_arcade3d) ------------------------------------------------ */

/* One setting of a scene file's arcade3d line, or a collider's box or mesh, applied by their calls (the
 * box's installs box colliders' meetings, the mesh's its triangles). */
static void set_from_scene_file(wgf_actor_t actor, wgf_component_t component, const char *key, const double *n)
{
    const float x = (float)n[0], y = (float)n[1], z = (float)n[2];
    if (component == WGF_COMPONENT_COLLIDER && strcmp(key, "mesh") == 0) wgf_collider_set_mesh(actor);
    else if (component == WGF_COMPONENT_COLLIDER) wgf_collider_set_box(actor, x, y, z);
    else if (strcmp(key, "size") == 0) wgf_arcade3d_set_size(actor, x, y, z);
    else if (strcmp(key, "capsule") == 0) wgf_arcade3d_set_capsule(actor, x, y);
    else if (strcmp(key, "step_height") == 0) wgf_arcade3d_set_step_height(actor, x);
    else if (strcmp(key, "max_slope") == 0) wgf_arcade3d_set_max_slope(actor, x);
    else if (strcmp(key, "velocity") == 0) wgf_arcade3d_set_velocity(actor, x, y, z);
    else if (strcmp(key, "gravity") == 0) wgf_arcade3d_set_gravity(actor, x);
    else if (strcmp(key, "max_fall") == 0) wgf_arcade3d_set_max_fall_speed(actor, x);
    else wgf_arcade3d_set_solid_mask(actor, (int)n[0]);
}

/* The body's system installed, and what a scene file's arcade3d lines and a collider's box reach
 * it through set: this is the one reference to this file's system from outside it, so an
 * application that doesn't enable the body doesn't link it. */
void wgf_ecs_priv_enable_arcade3d(void)
{
    wgf_ecs_priv_set_arcade3d(step, stop);
    wgf_ecs_priv_set_arcade(true, set_from_scene_file);
}
