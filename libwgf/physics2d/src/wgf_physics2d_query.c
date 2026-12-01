#include "wgf_physics2d.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "wgf_physics2d_priv.h"

/* physics2d's queries (wgf_physics2d.h): Box2D's casts and overlaps, its world as the last tick
 * left it; each body once, a sensor never, filtered by the mask asked for
 * (wgf_physics2d_priv.h). Its own file, so an application that never queries doesn't link it. */

#define QUERY_HITS 256

typedef struct hit_t {
    wgf_actor_t actor;
    float point[2], normal[2], fraction;
} hit_t;

typedef struct gathered_t {
    hit_t hits[QUERY_HITS];
    int count;
} gathered_t;

static b2QueryFilter filter_of(int mask)
{
    b2QueryFilter f;
    f.categoryBits = UINT64_MAX;
    f.maskBits = (uint64_t)(uint32_t)(mask & 0x7FFF);
    return f;
}

/* A cast's hit: retained, its body's nearest, the ray continuing past it. */
static float gather_hit(b2ShapeId shape, b2Pos point, b2Vec2 normal, float fraction, void *context)
{
    gathered_t *g = (gathered_t *)context;
    const wgf_actor_t actor = wgf_physics2d_priv_actor_of(shape);
    hit_t *h = NULL;
    int i;
    if (b2Shape_IsSensor(shape) || actor == 0) return -1.0f;
    for (i = 0; i < g->count; i++) {
        if (g->hits[i].actor == actor) h = &g->hits[i];
    }
    if (h == NULL) {
        if (g->count == QUERY_HITS) return 1.0f;
        h = &g->hits[g->count++];
        h->actor = actor;
    } else if (fraction >= h->fraction) {
        return 1.0f;
    }
    h->point[0] = point.x;
    h->point[1] = point.y;
    h->normal[0] = normal.x;
    h->normal[1] = normal.y;
    h->fraction = fraction;
    return 1.0f;
}

/* Hits into the caller's arrays, nearest first (an actor's handle breaking a tie, so the order is
 * the same on every target): each hit's actor, and its point, normal, and distance (5 floats).
 * How many. */
static int put_hits(gathered_t *g, float distance, wgf_actor_t *actors, int count, float *out, int out_count)
{
    int i, j, n;
    for (i = 1; i < g->count; i++) { /* an insertion sort: a few hits */
        const hit_t h = g->hits[i];
        for (j = i; j > 0 && (g->hits[j - 1].fraction > h.fraction ||
                              (g->hits[j - 1].fraction == h.fraction && g->hits[j - 1].actor > h.actor));
             j--) {
            g->hits[j] = g->hits[j - 1];
        }
        g->hits[j] = h;
    }
    n = g->count < count ? g->count : count;
    for (i = 0; i < n; i++) {
        actors[i] = g->hits[i].actor;
        if (out != NULL && 5 * (i + 1) <= out_count) {
            out[5 * i] = g->hits[i].point[0];
            out[5 * i + 1] = g->hits[i].point[1];
            out[5 * i + 2] = g->hits[i].normal[0];
            out[5 * i + 3] = g->hits[i].normal[1];
            out[5 * i + 4] = g->hits[i].fraction * distance;
        }
    }
    return n;
}

/* The direction made a translation of `distance`: false for one without length. */
static bool translation_of(float dx, float dy, float distance, b2Vec2 *t)
{
    const float length = sqrtf(dx * dx + dy * dy);
    if (!(length > 0.0f) || !isfinite(length)) return false;
    t->x = dx / length * distance;
    t->y = dy / length * distance;
    return true;
}

int wgf_physics2d_cast_ray(float x, float y, float dx, float dy, float distance, int mask, wgf_actor_t *actors,
                           int count, float *hits, int hits_count)
{
    gathered_t g;
    b2Vec2 t;
    b2Pos origin;
    if (actors == NULL || count <= 0 || !(distance > 0.0f) || !translation_of(dx, dy, distance, &t) ||
        !wgf_physics2d_priv_start()) {
        return 0;
    }
    g.count = 0;
    origin.x = x;
    origin.y = y;
    b2World_CastRay(wgf_physics2d_priv_world(), origin, t, filter_of(mask), gather_hit, &g);
    return put_hits(&g, distance, actors, count, hits, hits_count);
}

int wgf_physics2d_cast_circle(float x, float y, float radius, float dx, float dy, float distance, int mask,
                              wgf_actor_t *actors, int count, float *hits, int hits_count)
{
    gathered_t g;
    b2Vec2 t, center = {0.0f, 0.0f};
    b2Pos origin;
    b2ShapeProxy proxy;
    if (actors == NULL || count <= 0 || !(distance > 0.0f) || !(radius > 0.0f) ||
        !translation_of(dx, dy, distance, &t) || !wgf_physics2d_priv_start()) {
        return 0;
    }
    g.count = 0;
    origin.x = x;
    origin.y = y;
    proxy = b2MakeProxy(&center, 1, radius);
    b2World_CastShape(wgf_physics2d_priv_world(), origin, &proxy, t, filter_of(mask), gather_hit, &g);
    return put_hits(&g, distance, actors, count, hits, hits_count);
}

typedef struct found_t {
    wgf_actor_t *actors;
    int count, capacity;
} found_t;

/* An overlap's shape: its actor, once, in order of handle. */
static bool gather_actor(b2ShapeId shape, void *context)
{
    found_t *f = (found_t *)context;
    const wgf_actor_t actor = wgf_physics2d_priv_actor_of(shape);
    int i, at;
    if (b2Shape_IsSensor(shape) || actor == 0) return true;
    for (at = 0; at < f->count && f->actors[at] < actor; at++) {
    }
    if (at < f->count && f->actors[at] == actor) return true;
    if (f->count == f->capacity) {
        if (at == f->count) return true; /* past the last of the lowest */
        f->count--;
    }
    for (i = f->count; i > at; i--) f->actors[i] = f->actors[i - 1];
    f->actors[at] = actor;
    f->count++;
    return true;
}

static int overlap(const b2Vec2 *points, int n, float radius, float x, float y, int mask, wgf_actor_t *actors,
                   int count)
{
    found_t f;
    b2Pos origin;
    b2ShapeProxy proxy;
    if (actors == NULL || count <= 0 || !wgf_physics2d_priv_start()) return 0;
    f.actors = actors;
    f.count = 0;
    f.capacity = count;
    origin.x = x;
    origin.y = y;
    proxy = b2MakeProxy(points, n, radius);
    b2World_OverlapShape(wgf_physics2d_priv_world(), origin, &proxy, filter_of(mask), gather_actor, &f);
    return f.count;
}

int wgf_physics2d_overlap_circle(float x, float y, float radius, int mask, wgf_actor_t *actors, int count)
{
    const b2Vec2 center = {0.0f, 0.0f};
    if (!(radius > 0.0f) || !isfinite(radius)) return 0;
    return overlap(&center, 1, radius, x, y, mask, actors, count);
}

int wgf_physics2d_overlap_box(float x, float y, float width, float height, int mask, wgf_actor_t *actors, int count)
{
    const float w = width * 0.5f, h = height * 0.5f;
    const b2Vec2 corners[4] = {{-w, -h}, {w, -h}, {w, h}, {-w, h}};
    if (!(width > 0.0f) || !(height > 0.0f) || !isfinite(width) || !isfinite(height)) return 0;
    return overlap(corners, 4, 0.0f, x, y, mask, actors, count);
}
