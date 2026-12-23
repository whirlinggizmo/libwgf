#include "wgf_collider.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "wgf_collide2d.h"
#include "wgf_collide3d.h"
#include "wgf_ecs_priv.h"
#include "wgf_ecs_trimesh_priv.h"

/* The colliders' query (wgf_collider.h: overlap_sphere and cast_ray), a file of its own, which
 * only an application calling it links (wgf_ecs_unlinked_check): each collider under the parent
 * made as it is now (wgf_ecs_priv_collider_shape) and tested by its shape. */

/* Calls `visit` with each collider under `parent` switched on whose layer is in `mask`. */
typedef void (*visit_t)(wgf_actor_t actor, const wgf_ecs_priv_shape_t *shape, void *state);

static void each_collider(wgf_actor_t parent, int mask, visit_t visit, void *state)
{
    wgf_ecs_priv_query_t *colliders;
    void *fields[2];
    wgf_ecs_priv_id_t entity;
    if (!wgf_ecs_priv_started()) return;
    colliders = wgf_ecs_priv_colliders();
    wgf_ecs_priv_store_walk(colliders);
    while (wgf_ecs_priv_store_next(colliders, fields, &entity)) {
        const wgf_ecs_priv_collider_t *c = (const wgf_ecs_priv_collider_t *)fields[0];
        const wgf_ecs_priv_ref_t *ref = (const wgf_ecs_priv_ref_t *)fields[1];
        const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(ref->actor);
        wgf_ecs_priv_shape_t shape;
        if (actor_ptr == NULL || actor_ptr->disabled_tree || !c->enabled || actor_ptr->parent != parent ||
            (c->layer & mask) == 0) {
            continue;
        }
        if (wgf_ecs_priv_collider_shape(c, actor_ptr, &shape)) visit(ref->actor, &shape, state);
    }
}

/* Each mesh collider (wgf_collider_set_mesh) switched on under `parent` whose layer is in `mask`,
 * with its triangles, to `visit`. */
typedef void (*mesh_visit_t)(wgf_actor_t actor, wgf_ecs_priv_trimesh_t *mesh, void *state);

static void each_mesh(wgf_actor_t parent, int mask, mesh_visit_t visit, void *state)
{
    wgf_ecs_priv_query_t *colliders;
    void *fields[2];
    wgf_ecs_priv_id_t entity;
    if (!wgf_ecs_priv_started()) return;
    colliders = wgf_ecs_priv_colliders();
    wgf_ecs_priv_store_walk(colliders);
    while (wgf_ecs_priv_store_next(colliders, fields, &entity)) {
        const wgf_ecs_priv_collider_t *c = (const wgf_ecs_priv_collider_t *)fields[0];
        const wgf_ecs_priv_ref_t *ref = (const wgf_ecs_priv_ref_t *)fields[1];
        const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(ref->actor);
        wgf_ecs_priv_trimesh_t *mesh;
        if (actor_ptr == NULL || actor_ptr->disabled_tree || !c->enabled ||
            c->shape != WGF_COLLIDER_SHAPE_MESH || actor_ptr->parent != parent ||
            (c->layer & mask) == 0) {
            continue;
        }
        mesh = wgf_ecs_priv_trimesh_of(ref->actor);
        if (mesh != NULL) visit(ref->actor, mesh, state);
    }
}

/* The triangles of `mesh` near `lo` to `hi`, into a buffer made to hold them all (freed by the
 * caller): how many. */
static int near_triangles(wgf_ecs_priv_trimesh_t *mesh, const float lo[3], const float hi[3], int **found)
{
    *found = (int *)malloc(sizeof(int) * (size_t)(mesh->count + 1));
    return *found != NULL ? wgf_ecs_priv_trimesh_near(mesh, lo, hi, *found, mesh->count) : 0;
}

/* ---- overlap_sphere ------------------------------------------------------------------- */

typedef struct reach_t {
    float x, y, z, r;
    wgf_actor_t *actors;
    int count, found;
} reach_t;

static bool sphere_meets(const reach_t *q, const wgf_ecs_priv_shape_t *s)
{
    switch (s->kind) {
        case WGF_ECS_PRIV_SHAPE_SPHERE: {
            const float dx = q->x - s->x, dy = q->y - s->y, dz = q->z - s->z, reach = q->r + s->r;
            return dx * dx + dy * dy + dz * dz <= reach * reach;
        }
        case WGF_ECS_PRIV_SHAPE_BOX: {
            const float c[3] = {q->x, q->y, q->z};
            float far = 0.0f;
            int k;
            for (k = 0; k < 3; k++) { /* the box's nearest point */
                const float n = c[k] < s->lo[k] ? s->lo[k] : c[k] > s->hi[k] ? s->hi[k] : c[k];
                far += (c[k] - n) * (c[k] - n);
            }
            return far <= q->r * q->r;
        }
        case WGF_ECS_PRIV_SHAPE_RECT: {
            const float w = s->hi[0] - s->lo[0], h = s->hi[1] - s->lo[1];
            return wgf_collide2d_point_in_rect(q->x, q->y, s->lo[0], s->lo[1], w, h) ||
                   wgf_collide2d_circle_rect(q->x, q->y, q->r, s->lo[0], s->lo[1], w, h, NULL, 0);
        }
        default:
            if (s->count == 2) {
                return wgf_collide2d_circle_segment(q->x, q->y, q->r, s->points[0], s->points[1], s->points[2],
                                                    s->points[3], NULL, 0);
            }
            return wgf_collide2d_point_in_polygon(q->x, q->y, s->points, s->count * 2) ||
                   wgf_collide2d_circle_polygon(q->x, q->y, q->r, s->points, s->count * 2, NULL, 0);
    }
}

static void reach_visit(wgf_actor_t actor, const wgf_ecs_priv_shape_t *shape, void *state)
{
    reach_t *q = (reach_t *)state;
    if (q->found < q->count && sphere_meets(q, shape)) q->actors[q->found++] = actor;
}

/* A mesh collider within the sphere: any of its triangles nearer than its radius. */
static void reach_mesh(wgf_actor_t actor, wgf_ecs_priv_trimesh_t *mesh, void *state)
{
    reach_t *q = (reach_t *)state;
    const float p[3] = {q->x, q->y, q->z};
    const float lo[3] = {q->x - q->r, q->y - q->r, q->z - q->r}, hi[3] = {q->x + q->r, q->y + q->r, q->z + q->r};
    int *found = NULL, n, i;
    if (q->found == q->count) return;
    n = near_triangles(mesh, lo, hi, &found);
    for (i = 0; i < n; i++) {
        const float *v = mesh->tri + (size_t)found[i] * 9;
        float on[3], dx, dy, dz;
        wgf_ecs_priv_closest_on_triangle(p, v, v + 3, v + 6, on);
        dx = on[0] - p[0], dy = on[1] - p[1], dz = on[2] - p[2];
        if (dx * dx + dy * dy + dz * dz <= q->r * q->r) {
            q->actors[q->found++] = actor;
            break;
        }
    }
    free(found);
}

int wgf_collider_overlap_sphere(wgf_actor_t parent, float x, float y, float z, float radius, int mask,
                                wgf_actor_t *actors, int count)
{
    reach_t q;
    if (actors == NULL || count <= 0 || !isfinite(x) || !isfinite(y) || !isfinite(z) || !isfinite(radius) ||
        radius < 0.0f) {
        return 0;
    }
    q.x = x, q.y = y, q.z = z, q.r = radius;
    q.actors = actors, q.count = count, q.found = 0;
    each_collider(parent, mask, reach_visit, &q);
    each_mesh(parent, mask, reach_mesh, &q);
    return q.found;
}

/* ---- cast_ray ------------------------------------------------------------------------- */

typedef struct hit_t {
    wgf_actor_t actor;
    float time; /* along the ray's whole length, 0 to 1 */
    float normal[3];
} hit_t;

typedef struct ray_t {
    float o[3], d[3]; /* its origin, and its whole length's way */
    hit_t *hits;
    int count, capacity;
} ray_t;

/* A ray in x and y, from o by d, against the segment a..b: its time, 0 to 1, and the segment's
 * normal facing it. */
static bool ray_segment(const float o[2], const float d[2], const float a[2], const float b[2], float *time,
                        float normal[2])
{
    const float ex = b[0] - a[0], ey = b[1] - a[1], cross = d[0] * ey - d[1] * ex;
    float t, u, nx, ny, length;
    if (fabsf(cross) < 1e-12f) return false; /* parallel */
    t = ((a[0] - o[0]) * ey - (a[1] - o[1]) * ex) / cross;
    u = ((a[0] - o[0]) * d[1] - (a[1] - o[1]) * d[0]) / cross;
    if (t < 0.0f || t > 1.0f || u < 0.0f || u > 1.0f) return false;
    nx = ey, ny = -ex;
    length = sqrtf(nx * nx + ny * ny);
    if (length > 0.0f) nx /= length, ny /= length;
    if (nx * d[0] + ny * d[1] > 0.0f) nx = -nx, ny = -ny; /* facing the ray */
    *time = t;
    normal[0] = nx, normal[1] = ny;
    return true;
}

/* A ray against a shape: its time, 0 to 1, and the normal there (0, 0, 0 starting inside). */
static bool ray_meets(const ray_t *r, const wgf_ecs_priv_shape_t *s, float *time, float normal[3])
{
    float hit[8];
    normal[0] = normal[1] = normal[2] = 0.0f;
    switch (s->kind) {
        case WGF_ECS_PRIV_SHAPE_SPHERE:
            if (!wgf_collide3d_ray_sphere(r->o[0], r->o[1], r->o[2], r->d[0], r->d[1], r->d[2], s->x, s->y, s->z, s->r,
                                          hit, 8) ||
                hit[7] > 1.0f) {
                return false;
            }
            break;
        case WGF_ECS_PRIV_SHAPE_BOX:
            if (!wgf_collide3d_ray_box(r->o[0], r->o[1], r->o[2], r->d[0], r->d[1], r->d[2], s->lo[0], s->lo[1],
                                       s->lo[2], s->hi[0], s->hi[1], s->hi[2], hit, 8) ||
                hit[7] > 1.0f) {
                return false;
            }
            break;
        default: { /* of the plane: in x and y */
            const bool rect = s->kind == WGF_ECS_PRIV_SHAPE_RECT;
            const bool inside =
                rect ? wgf_collide2d_point_in_rect(r->o[0], r->o[1], s->lo[0], s->lo[1], s->hi[0] - s->lo[0],
                                                   s->hi[1] - s->lo[1])
                     : s->count > 2 && wgf_collide2d_point_in_polygon(r->o[0], r->o[1], s->points, s->count * 2);
            float corners[8], best = 2.0f, n[2] = {0, 0};
            const float *points = s->points;
            int count = s->count, i;
            if (inside) {
                *time = 0.0f;
                return true;
            }
            if (r->d[0] == 0.0f && r->d[1] == 0.0f) return false; /* along z alone, from outside */
            if (rect) {
                const float k[8] = {s->lo[0], s->lo[1], s->hi[0], s->lo[1], s->hi[0], s->hi[1], s->lo[0], s->hi[1]};
                memcpy(corners, k, sizeof(k));
                points = corners;
                count = 4;
            }
            for (i = 0; i < (count == 2 ? 1 : count); i++) { /* each edge; a segment's one */
                const float *a = &points[2 * i], *b = &points[2 * ((i + 1) % count)];
                float t, edge_normal[2];
                if (ray_segment(r->o, r->d, a, b, &t, edge_normal) && t < best) {
                    best = t;
                    n[0] = edge_normal[0], n[1] = edge_normal[1];
                }
            }
            if (best > 1.0f) return false;
            *time = best;
            normal[0] = n[0], normal[1] = n[1];
            return true;
        }
    }
    *time = hit[7];
    normal[0] = hit[0], normal[1] = hit[1], normal[2] = hit[2];
    return true;
}

static void ray_visit(wgf_actor_t actor, const wgf_ecs_priv_shape_t *shape, void *state)
{
    ray_t *r = (ray_t *)state;
    hit_t found;
    if (!ray_meets(r, shape, &found.time, found.normal)) return;
    found.actor = actor;
    if (r->count == r->capacity) {
        const int capacity = r->capacity > 0 ? r->capacity * 2 : 16;
        hit_t *grown = (hit_t *)realloc(r->hits, sizeof(hit_t) * (size_t)capacity);
        if (grown == NULL) return;
        r->hits = grown;
        r->capacity = capacity;
    }
    r->hits[r->count++] = found;
}

static int by_time(const void *a, const void *b)
{
    const float x = ((const hit_t *)a)->time, y = ((const hit_t *)b)->time;
    return x < y ? -1 : (x > y ? 1 : 0);
}

/* A mesh collider's nearest triangle on the ray, as one hit. */
static void ray_mesh(wgf_actor_t actor, wgf_ecs_priv_trimesh_t *mesh, void *state)
{
    ray_t *r = (ray_t *)state;
    float lo[3], hi[3], best = INFINITY, normal[3] = {0, 0, 0};
    int *found = NULL, n, i, k;
    for (k = 0; k < 3; k++) lo[k] = fminf(r->o[k], r->o[k] + r->d[k]), hi[k] = fmaxf(r->o[k], r->o[k] + r->d[k]);
    n = near_triangles(mesh, lo, hi, &found);
    for (i = 0; i < n; i++) {
        float hit[8];
        if (wgf_collide3d_ray_triangle(r->o[0], r->o[1], r->o[2], r->d[0], r->d[1], r->d[2],
                                       mesh->tri + (size_t)found[i] * 9, 9, hit, 8) &&
            hit[7] <= 1.0f && hit[7] < best) {
            best = hit[7];
            normal[0] = hit[0], normal[1] = hit[1], normal[2] = hit[2];
        }
    }
    free(found);
    if (best == INFINITY) return;
    if (r->count == r->capacity) {
        const int capacity = r->capacity > 0 ? r->capacity * 2 : 16;
        hit_t *grown = (hit_t *)realloc(r->hits, sizeof(hit_t) * (size_t)capacity);
        if (grown == NULL) return;
        r->hits = grown;
        r->capacity = capacity;
    }
    r->hits[r->count].actor = actor;
    r->hits[r->count].time = best;
    memcpy(r->hits[r->count].normal, normal, sizeof(normal));
    r->count++;
}

int wgf_collider_cast_ray(wgf_actor_t parent, float x, float y, float z, float dx, float dy, float dz, float distance,
                          int mask, wgf_actor_t *actors, int count, float *hits, int hits_count)
{
    const float length = sqrtf(dx * dx + dy * dy + dz * dz);
    ray_t r;
    int n, i, k;
    if (actors == NULL || count <= 0 || !isfinite(x) || !isfinite(y) || !isfinite(z) || !(length > 0.0f) ||
        !isfinite(length) || !isfinite(distance) || !(distance > 0.0f)) {
        return 0;
    }
    memset(&r, 0, sizeof(r));
    r.o[0] = x, r.o[1] = y, r.o[2] = z;
    r.d[0] = dx / length * distance, r.d[1] = dy / length * distance, r.d[2] = dz / length * distance;
    each_collider(parent, mask, ray_visit, &r);
    each_mesh(parent, mask, ray_mesh, &r);
    if (r.count > 1) qsort(r.hits, (size_t)r.count, sizeof(hit_t), by_time);
    n = r.count < count ? r.count : count;
    for (i = 0; i < n; i++) {
        const hit_t *h = &r.hits[i];
        const float fields[7] = {x + r.d[0] * h->time, y + r.d[1] * h->time, z + r.d[2] * h->time,
                                 h->normal[0],         h->normal[1],         h->normal[2],
                                 h->time * distance};
        actors[i] = h->actor;
        for (k = 0; hits != NULL && k < 7 && i * 7 + k < hits_count; k++) hits[i * 7 + k] = fields[k];
    }
    free(r.hits);
    return n;
}
