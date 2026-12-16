#include "wgf_blend_space.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "layer/wgf_gfx_blend_space_priv.h"
#include "wgf_core_format_priv.h"
#include "wgf_core_handle_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_log.h"

/* Blend spaces (wgf_blend_space.h): a resource of a pool of its own ("gfx.blend_space"), a few
 * named points on a plane, joined into triangles again as each is added (Delaunay's, found by
 * trying every three: a space has 32 points at most, and is made once), or, all on one line,
 * kept in their order along it. The animation player asks it which points a position blends
 * (wgf_gfx_priv_blend_space_weights) and plays their clips; the space doesn't know any model or
 * file. A part of its own, installed by the first space, so an application without one doesn't
 * link any of it. */

#define POINTS WGF_GFX_PRIV_BLEND_SPACE_POINTS
#define TRIANGLES (2 * POINTS)

typedef struct point_t {
    char animation[64];
    float x, y;
    float offset; /* the fraction of its animation's length it is ahead, 0 to 1 */
} point_t;

typedef struct space_t {
    wgf_core_priv_resource_t resource; /* first: the resource core's (status, path, references) */
    point_t points[POINTS];
    int count;
    int triangles[TRIANGLES][3]; /* the points', counter-clockwise */
    int triangle_count;
    int line[POINTS]; /* without a triangle: the points in their order along their line */
    int version;
} space_t;

static struct {
    bool ready;
    bool installed;
    wgf_core_priv_handle_pool_t pool;
    space_t *spaces;
} bs;

static space_t *space_of_at(wgf_blend_space_t space, const char *caller)
{
    uint16_t index;
    if (!bs.ready || !wgf_core_priv_handle_pool_resolve_at(&bs.pool, space, &index, caller)) return NULL;
    return &bs.spaces[index];
}
#define space_of(...) space_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

/* --- the triangles ---------------------------------------------------------- */

static float cross(const point_t *a, const point_t *b, const point_t *c)
{
    return (b->x - a->x) * (c->y - a->y) - (b->y - a->y) * (c->x - a->x);
}

/* Whether `p` is strictly inside the circle through a, b, and c (counter-clockwise). */
static bool in_circle(const point_t *a, const point_t *b, const point_t *c, const point_t *p)
{
    const double ax = a->x - p->x, ay = a->y - p->y, bx = b->x - p->x, by = b->y - p->y;
    const double cx = c->x - p->x, cy = c->y - p->y;
    const double det = (ax * ax + ay * ay) * (bx * cy - cx * by) - (bx * bx + by * by) * (ax * cy - cx * ay) +
                       (cx * cx + cy * cy) * (ax * by - bx * ay);
    return det > 1e-9;
}

/* The space's triangles found again: each three points whose circle doesn't have another point
 * inside it. Points all on one line have none; they are ordered along it instead. */
static void triangulate(space_t *s)
{
    int i, j, k, m, a = 0, b = 0;
    float span = 0.0f;
    s->triangle_count = 0;
    for (i = 0; i < s->count; i++) {
        for (j = i + 1; j < s->count; j++) {
            for (k = j + 1; k < s->count && s->triangle_count < TRIANGLES; k++) {
                const float area = cross(&s->points[i], &s->points[j], &s->points[k]);
                const int c0 = i, c1 = area > 0.0f ? j : k, c2 = area > 0.0f ? k : j;
                bool empty = true;
                if (fabsf(area) < 1e-6f) continue;
                for (m = 0; m < s->count && empty; m++) {
                    if (m != i && m != j && m != k &&
                        in_circle(&s->points[c0], &s->points[c1], &s->points[c2], &s->points[m])) {
                        empty = false;
                    }
                }
                if (!empty) continue;
                s->triangles[s->triangle_count][0] = c0;
                s->triangles[s->triangle_count][1] = c1;
                s->triangles[s->triangle_count][2] = c2;
                s->triangle_count++;
            }
        }
    }
    if (s->triangle_count > 0) return;
    for (i = 0; i < s->count; i++) { /* on one line: along the two points furthest apart */
        for (j = i + 1; j < s->count; j++) {
            const float dx = s->points[j].x - s->points[i].x, dy = s->points[j].y - s->points[i].y;
            if (dx * dx + dy * dy > span) {
                span = dx * dx + dy * dy;
                a = i;
                b = j;
            }
        }
    }
    for (i = 0; i < s->count; i++) s->line[i] = i;
    for (i = 1; i < s->count; i++) { /* by their place along a to b: a few, so an insertion sort */
        const float dx = s->points[b].x - s->points[a].x, dy = s->points[b].y - s->points[a].y;
        const int held = s->line[i];
        const float at = (s->points[held].x - s->points[a].x) * dx + (s->points[held].y - s->points[a].y) * dy;
        for (j = i - 1; j >= 0; j--) {
            const int other = s->line[j];
            if ((s->points[other].x - s->points[a].x) * dx + (s->points[other].y - s->points[a].y) * dy <= at) break;
            s->line[j + 1] = other;
        }
        s->line[j + 1] = held;
    }
}

/* The nearest place to (x, y) on the segment from point `p0` to `p1`: its distance squared, and
 * how far along it is, 0 to 1. */
static float nearest_on(const space_t *s, int p0, int p1, float x, float y, float *along)
{
    const float ax = s->points[p0].x, ay = s->points[p0].y;
    const float dx = s->points[p1].x - ax, dy = s->points[p1].y - ay;
    const float length2 = dx * dx + dy * dy;
    float t = length2 > 0.0f ? ((x - ax) * dx + (y - ay) * dy) / length2 : 0.0f;
    float nx, ny;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    nx = ax + dx * t - x;
    ny = ay + dy * t - y;
    *along = t;
    return nx * nx + ny * ny;
}

/* --- the part --------------------------------------------------------------- */

/* A space holds nothing outside its record. */
static void free_space(wgf_handle_t space, void *record)
{
    (void)space;
    ((space_t *)record)->count = ((space_t *)record)->triangle_count = 0;
}

static wgf_core_priv_resource_kind_t resource_kind = {.create = "wgf_blend_space_create", .free = free_space};

static void stop(void)
{
    if (bs.ready) {
        wgf_core_priv_resource_unregister(&bs.pool);
        wgf_core_priv_handle_pool_destroy(&bs.pool);
    }
    memset(&bs, 0, sizeof(bs));
}

static wgf_core_priv_part_t part = {.name = "blend spaces",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_BLEND_SPACES,
                                    .stop = stop};

static bool ensure_started(void)
{
    if (bs.ready) return true;
    bs.ready = wgf_core_priv_handle_pool_init(&bs.pool, WGF_CORE_PRIV_HANDLE_KIND_BLEND_SPACE, (void **)&bs.spaces,
                                              sizeof(space_t), 8, 65535);
    if (!bs.ready) return false;
    wgf_core_priv_resource_register(&bs.pool, &resource_kind);
    if (!bs.installed) {
        wgf_core_priv_part_install(&part);
        bs.installed = true;
    }
    return true;
}

/* --- for the animation player ---------------------------------------------- */

wgf_blend_space_t wgf_gfx_priv_blend_space_create(void)
{
    wgf_blend_space_t space;
    space_t *s;
    if (!ensure_started()) return 0;
    space = wgf_core_priv_resource_add(WGF_CORE_PRIV_HANDLE_KIND_BLEND_SPACE);
    s = space_of(space);
    if (s == NULL) {
        wgf_log_error("wgf_blend_space_create: no room for another blend space");
        return 0;
    }
    s->count = s->triangle_count = 0;
    s->version = 1;
    return space;
}

int wgf_gfx_priv_blend_space_version(wgf_blend_space_t space)
{
    const space_t *s = space_of(space);
    return s != NULL ? s->version : 0;
}

int wgf_gfx_priv_blend_space_weights(wgf_blend_space_t space, float x, float y, int points[3], float weights[3])
{
    const space_t *s = space_of(space);
    float best = INFINITY, along = 0.0f, t;
    int i, e, p0 = -1, p1 = -1;
    if (s == NULL || s->count == 0) return 0;
    if (s->count == 1) {
        points[0] = 0;
        weights[0] = 1.0f;
        return 1;
    }
    if (s->triangle_count > 0) {
        for (i = 0; i < s->triangle_count; i++) { /* the triangle it is in */
            const point_t *a = &s->points[s->triangles[i][0]], *b = &s->points[s->triangles[i][1]];
            const point_t *c = &s->points[s->triangles[i][2]];
            const float area = cross(a, b, c);
            const point_t at = {"", x, y, 0.0f};
            const float wa = cross(&at, b, c) / area, wb = cross(a, &at, c) / area, wc = cross(a, b, &at) / area;
            if (wa >= -1e-5f && wb >= -1e-5f && wc >= -1e-5f) {
                const float sum = fmaxf(wa, 0.0f) + fmaxf(wb, 0.0f) + fmaxf(wc, 0.0f);
                points[0] = s->triangles[i][0];
                points[1] = s->triangles[i][1];
                points[2] = s->triangles[i][2];
                weights[0] = fmaxf(wa, 0.0f) / sum;
                weights[1] = fmaxf(wb, 0.0f) / sum;
                weights[2] = fmaxf(wc, 0.0f) / sum;
                return 3;
            }
        }
        for (i = 0; i < s->triangle_count; i++) { /* outside them all: the nearest place on an edge */
            for (e = 0; e < 3; e++) {
                const int q0 = s->triangles[i][e], q1 = s->triangles[i][(e + 1) % 3];
                const float d = nearest_on(s, q0, q1, x, y, &t);
                if (d < best) {
                    best = d;
                    along = t;
                    p0 = q0;
                    p1 = q1;
                }
            }
        }
    } else {
        for (i = 0; i + 1 < s->count; i++) { /* on one line: the nearest place between neighbours */
            const float d = nearest_on(s, s->line[i], s->line[i + 1], x, y, &t);
            if (d < best) {
                best = d;
                along = t;
                p0 = s->line[i];
                p1 = s->line[i + 1];
            }
        }
    }
    if (p0 < 0) return 0;
    points[0] = p0;
    points[1] = p1;
    weights[0] = 1.0f - along;
    weights[1] = along;
    return 2;
}

/* --- the public API --------------------------------------------------------- */

bool wgf_blend_space_add(wgf_blend_space_t space, const char *animation, float x, float y)
{
    space_t *s = space_of_at(space, "wgf_blend_space_add");
    point_t *p;
    if (s == NULL) return false;
    if (animation == NULL || animation[0] == '\0' || strlen(animation) >= sizeof(p->animation)) {
        wgf_log_warn("wgf_blend_space_add: an animation's name is 1 to 63 bytes");
        return false;
    }
    if (!isfinite(x) || !isfinite(y)) {
        wgf_log_warn("wgf_blend_space_add: %s: its point isn't finite", animation);
        return false;
    }
    if (s->count == POINTS) {
        wgf_log_warn("wgf_blend_space_add: %s: the space has %d points, the most it has", animation, POINTS);
        return false;
    }
    p = &s->points[s->count++];
    wgf_core_priv_format(p->animation, sizeof(p->animation), "%s", animation);
    p->x = x;
    p->y = y;
    p->offset = 0.0f;
    triangulate(s);
    s->version++;
    return true;
}

int wgf_blend_space_get_count(wgf_blend_space_t space)
{
    const space_t *s = space_of(space);
    return s != NULL ? s->count : 0;
}

const char *wgf_blend_space_get_animation(wgf_blend_space_t space, int index)
{
    const space_t *s = space_of(space);
    return s != NULL && index >= 0 && index < s->count ? s->points[index].animation : "";
}

wgf_vec2_t wgf_blend_space_get_point(wgf_blend_space_t space, int index)
{
    const space_t *s = space_of(space);
    wgf_vec2_t out = {0.0f, 0.0f};
    if (s != NULL && index >= 0 && index < s->count) {
        out.x = s->points[index].x;
        out.y = s->points[index].y;
    }
    return out;
}

bool wgf_blend_space_set_offset(wgf_blend_space_t space, int index, float fraction)
{
    space_t *s = space_of_at(space, "wgf_blend_space_set_offset");
    float wrapped;
    if (s == NULL) return false;
    if (index < 0 || index >= s->count) {
        wgf_log_warn("wgf_blend_space_set_offset: the space hasn't a point %d", index);
        return false;
    }
    if (!isfinite(fraction)) {
        wgf_log_warn("wgf_blend_space_set_offset: %s: its offset isn't finite", s->points[index].animation);
        return false;
    }
    wrapped = fraction - floorf(fraction);
    s->points[index].offset = wrapped < 1.0f ? wrapped : 0.0f; /* -1e-9 wraps to 1 in floats */
    return true;
}

float wgf_blend_space_get_offset(wgf_blend_space_t space, int index)
{
    const space_t *s = space_of(space);
    return s != NULL && index >= 0 && index < s->count ? s->points[index].offset : 0.0f;
}

/* ---- the application's create: its private function's result, its reference the resource
 * owner's where one is set (wgf_resource.h; WGF_API_CREATE) ---- */

wgf_blend_space_t wgf_blend_space_create(void)
{
    return wgf_core_priv_resource_own(wgf_gfx_priv_blend_space_create());
}
