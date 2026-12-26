#ifndef WGF_ECS_TRIMESH_PRIV_H
#define WGF_ECS_TRIMESH_PRIV_H

#include <stdbool.h>
#include <stdint.h>

#include "wgf_actor.h"

/* A triangle something solid is made of, with what a capsule reads of it every tick. */
typedef struct wgf_ecs_priv_triangle_t {
    float v[9];    /* its three corners */
    float box[6];  /* its box, lo then hi */
    float face[3]; /* its face (wgf_ecs_priv_triangle_face), 0, 0, 0 for one of no area */
    wgf_actor_t actor; /* the box collider's it is from; 0 for a mesh's or a grid's */
} wgf_ecs_priv_triangle_t;

/* `out` made from its corners `v`. */
void wgf_ecs_priv_triangle_make(wgf_ecs_priv_triangle_t *out, const float v[9], wgf_actor_t actor);

/* Mesh colliders' triangles (wgf_ecs_trimesh.c): the models at and under a collider's actor, in
 * its parent's space, with a grid over x and z so a query reads the triangles near a box alone. */
typedef struct wgf_ecs_priv_trimesh_t {
    wgf_ecs_priv_triangle_t *tri;
    int count;
    float lo[3], hi[3]; /* the box around them */
    float cell;         /* the grid's cell, square in x and z */
    int columns, rows;
    int *start, *items; /* each cell's triangles: items[start[c]] to items[start[c + 1]] */
    int *seen;          /* a triangle at a time: the query that last read it */
    int stamp;
    bool whole; /* every model under it had loaded when it was made */
} wgf_ecs_priv_trimesh_t;

/* The triangles of `actor`'s mesh collider; NULL while they aren't made. They are made again,
 * once a tick at most (wgf_ecs_priv_trimesh_tick), while a model's file is still loading, and when
 * the models under it change (a file loaded again). */
wgf_ecs_priv_trimesh_t *wgf_ecs_priv_trimesh_of(wgf_actor_t actor);

/* A number that is another once any collider's triangles are made, or made again. */
uint32_t wgf_ecs_priv_trimesh_version(void);

/* The triangles within `lo` to `hi`, each once: their indices into `out`, as many as fit in `max`.
 * Returns how many. */
int wgf_ecs_priv_trimesh_near(wgf_ecs_priv_trimesh_t *mesh, const float lo[3], const float hi[3], int *out, int max);

/* The nearest point to `p` on the triangle a, b, c, into `out`; true where it is inside the triangle,
 * not on its edge. */
bool wgf_ecs_priv_closest_on_triangle(const float p[3], const float *a, const float *b, const float *c,
                                      float out[3]);

/* The nearest points of the segment p0..p1 and the triangle `v` (9 floats): `on_segment` and
 * `on_triangle`. Returns the distance between them squared. */
float wgf_ecs_priv_segment_triangle(const float p0[3], const float p1[3], const float *v, float on_segment[3],
                                    float on_triangle[3]);

/* A tick began: each mesh may be looked at again (made again if it isn't whole, or its models
 * changed). */
void wgf_ecs_priv_trimesh_tick(void);

/* What the four above reach (wgf_ecs.c), and what frees every mesh's triangles as the ecs stops: set by the
 * first mesh collider, and until then there aren't any. */
typedef struct wgf_ecs_priv_trimesh_hooks_t {
    wgf_ecs_priv_trimesh_t *(*of)(wgf_actor_t actor);
    uint32_t (*version)(void);
    int (*within)(wgf_ecs_priv_trimesh_t *mesh, const float lo[3], const float hi[3], int *out, int max);
    void (*tick)(void);
    void (*stop)(void);
} wgf_ecs_priv_trimesh_hooks_t;
void wgf_ecs_priv_set_trimesh(const wgf_ecs_priv_trimesh_hooks_t *hooks);

#endif
