#include "wgf_arcade3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "wgf_actor.h"
#include "wgf_collide3d.h"
#include "wgf_collider.h"
#include "wgf_component.h"
#include "wgf_ecs_enable_priv.h"
#include "wgf_ecs_priv.h"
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
    return true;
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
    wgf_ecs_priv_store_walk(colliders);
    while (wgf_ecs_priv_store_next(colliders, fields, &entity)) {
        const wgf_ecs_priv_collider_t *c = (const wgf_ecs_priv_collider_t *)fields[0];
        const wgf_ecs_priv_ref_t *ref = (const wgf_ecs_priv_ref_t *)fields[1];
        const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(ref->actor);
        float box[6];
        if (actor_ptr == NULL || !c->enabled || c->shape != WGF_COLLIDER_SHAPE_BOX ||
            wgf_actor_has_component(ref->actor, WGF_COMPONENT_ARCADE3D)) {
            continue;
        }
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

static void step(float dt, wgf_ecs_priv_query_t *query, wgf_ecs_priv_query_t *colliders)
{
    void *fields[2];
    wgf_ecs_priv_id_t entity;
    int solid_count = -1; /* gathered once there is a body */
    if (!(dt > 0.0f)) return;
    wgf_ecs_priv_store_walk(query);
    while (wgf_ecs_priv_store_next(query, fields, &entity)) {
        wgf_ecs_priv_arcade3d_t *b = (wgf_ecs_priv_arcade3d_t *)fields[0];
        const wgf_ecs_priv_ref_t *ref = (const wgf_ecs_priv_ref_t *)fields[1];
        wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(ref->actor);
        float half[3], lo[3], hi[3], d[3], out[9], centre[3];
        float *velocity[3];
        int k;
        if (actor_ptr == NULL || wgf_gfx_priv_actor_is_paused_in_tree(ref->actor)) continue; /* paused: left as it is */
        if (solid_count < 0) solid_count = gather_solids(colliders);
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
    memset(&bodies, 0, sizeof(bodies));
}

/* ---- enabled (wgf_app_enable_arcade3d) ------------------------------------------------ */

/* One setting of a scene file's arcade3d line, or a collider's box, applied by their calls (the
 * box's installs box colliders' meetings). */
static void set_from_scene_file(wgf_actor_t actor, wgf_component_t component, const char *key, const double *n)
{
    const float x = (float)n[0], y = (float)n[1], z = (float)n[2];
    if (component == WGF_COMPONENT_COLLIDER) wgf_collider_set_box(actor, x, y, z);
    else if (strcmp(key, "size") == 0) wgf_arcade3d_set_size(actor, x, y, z);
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
