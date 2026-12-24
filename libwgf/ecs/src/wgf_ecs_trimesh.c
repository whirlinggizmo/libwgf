#include "wgf_ecs_trimesh_priv.h"

#include "wgf_collider.h"
#include "wgf_ecs_priv.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "mesh/wgf_gfx_soup_priv.h"
#include "wgf_log.h"
#include "wgf_mat4.h"
#include "wgf_resource.h"

/* Mesh colliders' triangles (wgf_ecs_trimesh_priv.h). Each collider's are gathered from its models
 * (wgf_gfx_priv_soup_gather), placed in its parent's space, and bucketed into a grid over x and z
 * of at most 128 cells a side. A mesh is looked at again once a tick: made again while a model is
 * still loading, or when the models under it differ (another file, a file loaded again), which a
 * signature of their handles tells. A mesh collider is static: moving its actor after its
 * triangles are made doesn't move them. */

#define GRID_MOST 128

typedef struct entry_t {
    wgf_actor_t actor;
    wgf_ecs_priv_trimesh_t mesh;
    bool made;
    uint32_t signature; /* its models' handles and statuses, as made */
    int looked;         /* the tick it was last looked at */
} entry_t;

static struct {
    entry_t *entries;
    int count, capacity;
    int tick;
    uint32_t version; /* one more each time a mesh is made */
} meshes;

static void free_mesh(wgf_ecs_priv_trimesh_t *m)
{
    free(m->tri);
    free(m->box);
    free(m->face);
    free(m->start);
    free(m->items);
    free(m->seen);
    memset(m, 0, sizeof(*m));
}

/* A triangle's cells: the columns and rows its box in x and z covers. */
static void cells_of(const wgf_ecs_priv_trimesh_t *m, const float *v, int *c0, int *c1, int *r0, int *r1)
{
    const float x0 = fminf(v[0], fminf(v[3], v[6])), x1 = fmaxf(v[0], fmaxf(v[3], v[6]));
    const float z0 = fminf(v[2], fminf(v[5], v[8])), z1 = fmaxf(v[2], fmaxf(v[5], v[8]));
    *c0 = (int)((x0 - m->lo[0]) / m->cell), *c1 = (int)((x1 - m->lo[0]) / m->cell);
    *r0 = (int)((z0 - m->lo[2]) / m->cell), *r1 = (int)((z1 - m->lo[2]) / m->cell);
    if (*c1 >= m->columns) *c1 = m->columns - 1;
    if (*r1 >= m->rows) *r1 = m->rows - 1;
}

/* The grid over a mesh's triangles, each cell listing those its box covers: false out of memory. */
static bool bucket(wgf_ecs_priv_trimesh_t *m)
{
    const float span = fmaxf(m->hi[0] - m->lo[0], m->hi[2] - m->lo[2]);
    int t, c, r, c0, c1, r0, r1, cells, *fill;
    m->cell = fmaxf(span / (float)GRID_MOST, 0.5f);
    m->columns = (int)((m->hi[0] - m->lo[0]) / m->cell) + 1;
    m->rows = (int)((m->hi[2] - m->lo[2]) / m->cell) + 1;
    cells = m->columns * m->rows;
    m->start = (int *)calloc((size_t)cells + 1, sizeof(int));
    m->seen = (int *)calloc((size_t)m->count + 1, sizeof(int));
    fill = (int *)calloc((size_t)cells, sizeof(int));
    if (m->start == NULL || m->seen == NULL || fill == NULL) {
        free(fill);
        return false;
    }
    for (t = 0; t < m->count; t++) { /* each cell's count */
        cells_of(m, m->tri + (size_t)t * 9, &c0, &c1, &r0, &r1);
        for (r = r0; r <= r1; r++) {
            for (c = c0; c <= c1; c++) m->start[r * m->columns + c + 1]++;
        }
    }
    for (c = 0; c < cells; c++) m->start[c + 1] += m->start[c];
    m->items = (int *)malloc(sizeof(int) * (size_t)(m->start[cells] + 1));
    if (m->items == NULL) {
        free(fill);
        return false;
    }
    for (t = 0; t < m->count; t++) { /* each cell's triangles */
        cells_of(m, m->tri + (size_t)t * 9, &c0, &c1, &r0, &r1);
        for (r = r0; r <= r1; r++) {
            for (c = c0; c <= c1; c++) {
                const int cell = r * m->columns + c;
                m->items[m->start[cell] + fill[cell]++] = t;
            }
        }
    }
    free(fill);
    return true;
}

/* A mesh made from the models under `actor`, in its parent's space. */
static void make(entry_t *e)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_silently(e->actor);
    wgf_gfx_priv_soup_t soup;
    wgf_ecs_priv_trimesh_t *m = &e->mesh;
    wgf_mat4_t into = wgf_mat4_identity();
    int t, k;
    free_mesh(m);
    meshes.version++;
    e->made = false;
    if (actor_ptr == NULL) return;
    if (actor_ptr->parent != 0) into = wgf_mat4_invert(wgf_gfx_priv_actor_get_simulated_world(actor_ptr->parent));
    memset(&soup, 0, sizeof(soup));
    wgf_gfx_priv_soup_gather(e->actor, into, &soup);
    m->whole = !soup.pending;
    m->count = soup.index_count / 3;
    m->tri = (float *)malloc(sizeof(float) * 9 * (size_t)(m->count > 0 ? m->count : 1));
    if (m->tri == NULL) {
        wgf_gfx_priv_soup_free(&soup);
        return;
    }
    for (k = 0; k < 3; k++) m->lo[k] = INFINITY, m->hi[k] = -INFINITY;
    for (t = 0; t < m->count; t++) {
        for (k = 0; k < 9; k++) {
            const float v = soup.points[3 * soup.indices[t * 3 + k / 3] + k % 3];
            m->tri[t * 9 + k] = v;
            m->lo[k % 3] = fminf(m->lo[k % 3], v);
            m->hi[k % 3] = fmaxf(m->hi[k % 3], v);
        }
    }
    wgf_gfx_priv_soup_free(&soup);
    m->box = (float *)malloc(sizeof(float) * 6 * (size_t)(m->count > 0 ? m->count : 1));
    m->face = (float *)malloc(sizeof(float) * 3 * (size_t)(m->count > 0 ? m->count : 1));
    if (m->box == NULL || m->face == NULL) {
        wgf_log_error("wgf_collider: out of memory for a mesh collider's %d triangles", m->count);
        free_mesh(m);
        return;
    }
    for (t = 0; t < m->count; t++) { /* each one's box and face, once: a capsule reads them every tick */
        wgf_ecs_priv_triangle_box(m->tri + (size_t)t * 9, m->box + (size_t)t * 6);
        wgf_ecs_priv_triangle_face(m->tri + (size_t)t * 9, m->face + (size_t)t * 3);
    }
    if (m->count == 0) {
        for (k = 0; k < 3; k++) m->lo[k] = m->hi[k] = 0.0f;
    }
    if (!bucket(m)) {
        wgf_log_error("wgf_collider: out of memory for a mesh collider's %d triangles", m->count);
        free_mesh(m);
        return;
    }
    e->made = true;
}

static entry_t *entry_of(wgf_actor_t actor, bool create)
{
    int i;
    for (i = 0; i < meshes.count; i++) {
        if (meshes.entries[i].actor == actor) return &meshes.entries[i];
    }
    if (!create) return NULL;
    if (meshes.count == meshes.capacity) {
        const int capacity = meshes.capacity > 0 ? meshes.capacity * 2 : 8;
        entry_t *grown = (entry_t *)realloc(meshes.entries, sizeof(entry_t) * (size_t)capacity);
        if (grown == NULL) return NULL;
        meshes.entries = grown;
        meshes.capacity = capacity;
    }
    memset(&meshes.entries[meshes.count], 0, sizeof(entry_t));
    meshes.entries[meshes.count].actor = actor;
    meshes.entries[meshes.count].looked = -1;
    return &meshes.entries[meshes.count++];
}

wgf_ecs_priv_trimesh_t *wgf_ecs_priv_trimesh_of(wgf_actor_t actor)
{
    entry_t *e = entry_of(actor, true);
    if (e == NULL) return NULL;
    if (e->looked != meshes.tick) {
        const uint32_t signature = wgf_gfx_priv_soup_signature(actor);
        e->looked = meshes.tick;
        if (!e->made || !e->mesh.whole || signature != e->signature) {
            make(e);
            e->signature = signature;
        }
    }
    return e->made ? &e->mesh : NULL;
}

uint32_t wgf_ecs_priv_trimesh_version(void)
{
    return meshes.version;
}

int wgf_ecs_priv_trimesh_near(wgf_ecs_priv_trimesh_t *m, const float lo[3], const float hi[3], int *out, int max)
{
    int c0, c1, r0, r1, c, r, i, n = 0;
    if (m == NULL || m->count == 0 || hi[0] < m->lo[0] || lo[0] > m->hi[0] || hi[1] < m->lo[1] || lo[1] > m->hi[1] ||
        hi[2] < m->lo[2] || lo[2] > m->hi[2]) {
        return 0;
    }
    c0 = (int)fmaxf(0.0f, (lo[0] - m->lo[0]) / m->cell), c1 = (int)((hi[0] - m->lo[0]) / m->cell);
    r0 = (int)fmaxf(0.0f, (lo[2] - m->lo[2]) / m->cell), r1 = (int)((hi[2] - m->lo[2]) / m->cell);
    if (c1 >= m->columns) c1 = m->columns - 1;
    if (r1 >= m->rows) r1 = m->rows - 1;
    if (++m->stamp == 0) { /* wrapped: every triangle read again */
        memset(m->seen, 0, sizeof(int) * (size_t)m->count);
        m->stamp = 1;
    }
    for (r = r0; r <= r1; r++) {
        for (c = c0; c <= c1; c++) {
            const int cell = r * m->columns + c;
            for (i = m->start[cell]; i < m->start[cell + 1]; i++) {
                const int t = m->items[i];
                const float *box = m->box + (size_t)t * 6;
                if (m->seen[t] == m->stamp) continue;
                m->seen[t] = m->stamp;
                if (box[4] < lo[1] || box[1] > hi[1] || box[3] < lo[0] || box[0] > hi[0] || box[5] < lo[2] ||
                    box[2] > hi[2]) {
                    continue; /* in a cell the box covers, but not within the box */
                }
                if (n == max) return n;
                out[n++] = t;
            }
        }
    }
    return n;
}

bool wgf_ecs_priv_triangle_face(const float *v, float n[3])
{
    const float e1[3] = {v[3] - v[0], v[4] - v[1], v[5] - v[2]}, e2[3] = {v[6] - v[0], v[7] - v[1], v[8] - v[2]};
    float length;
    int k;
    n[0] = e1[1] * e2[2] - e1[2] * e2[1], n[1] = e1[2] * e2[0] - e1[0] * e2[2], n[2] = e1[0] * e2[1] - e1[1] * e2[0];
    length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (length < 1e-12f) {
        n[0] = n[1] = n[2] = 0.0f;
        return false;
    }
    for (k = 0; k < 3; k++) n[k] /= length;
    return true;
}

void wgf_ecs_priv_triangle_box(const float *v, float box[6])
{
    int k;
    for (k = 0; k < 3; k++) {
        const float a = v[k], b = v[3 + k], c = v[6 + k];
        const float low = a < b ? a : b, high = a > b ? a : b;
        box[k] = low < c ? low : c;
        box[3 + k] = high > c ? high : c;
    }
}

void wgf_ecs_priv_trimesh_tick(void)
{
    int i = 0;
    meshes.tick++;
    while (i < meshes.count) { /* an actor gone: its triangles freed */
        if (wgf_gfx_priv_actor_of_silently(meshes.entries[i].actor) == NULL) {
            free_mesh(&meshes.entries[i].mesh);
            meshes.entries[i] = meshes.entries[--meshes.count];
        } else {
            i++;
        }
    }
}

void wgf_ecs_priv_trimesh_forget(wgf_actor_t actor)
{
    entry_t *e = entry_of(actor, false);
    if (e == NULL) return;
    free_mesh(&e->mesh);
    *e = meshes.entries[--meshes.count];
}

void wgf_ecs_priv_trimesh_stop(void)
{
    int i;
    for (i = 0; i < meshes.count; i++) free_mesh(&meshes.entries[i].mesh);
    free(meshes.entries);
    memset(&meshes, 0, sizeof(meshes));
}

/* ---- nearest points ---------------------------------------------------------------- */

static float dot3(const float a[3], const float b[3])
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void sub3(const float a[3], const float b[3], float out[3])
{
    out[0] = a[0] - b[0], out[1] = a[1] - b[1], out[2] = a[2] - b[2];
}

/* Ericson's (Real-Time Collision Detection, 5.1.5): the triangle's regions in turn. */
bool wgf_ecs_priv_closest_on_triangle(const float p[3], const float *a, const float *b, const float *c,
                                      float out[3])
{
    float ab[3], ac[3], ap[3], bp[3], cp[3], d1, d2, d3, d4, d5, d6, va, vb, vc, v, w, denom;
    int k;
    sub3(b, a, ab), sub3(c, a, ac), sub3(p, a, ap);
    d1 = dot3(ab, ap), d2 = dot3(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) { memcpy(out, a, sizeof(float) * 3); return false; }
    sub3(p, b, bp);
    d3 = dot3(ab, bp), d4 = dot3(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) { memcpy(out, b, sizeof(float) * 3); return false; }
    vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        v = d1 / (d1 - d3);
        for (k = 0; k < 3; k++) out[k] = a[k] + ab[k] * v;
        return false;
    }
    sub3(p, c, cp);
    d5 = dot3(ab, cp), d6 = dot3(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) { memcpy(out, c, sizeof(float) * 3); return false; }
    vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        w = d2 / (d2 - d6);
        for (k = 0; k < 3; k++) out[k] = a[k] + ac[k] * w;
        return false;
    }
    va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        for (k = 0; k < 3; k++) out[k] = b[k] + (c[k] - b[k]) * w;
        return false;
    }
    denom = 1.0f / (va + vb + vc);
    v = vb * denom, w = vc * denom;
    for (k = 0; k < 3; k++) out[k] = a[k] + ab[k] * v + ac[k] * w;
    return true;
}

/* The nearest points of two segments (Ericson's 5.1.9), their distance squared. */
static float segment_segment(const float p1[3], const float q1[3], const float p2[3], const float q2[3],
                             float c1[3], float c2[3])
{
    float d1[3], d2[3], r[3], a, e, f, s, t;
    int k;
    sub3(q1, p1, d1), sub3(q2, p2, d2), sub3(p1, p2, r);
    a = dot3(d1, d1), e = dot3(d2, d2), f = dot3(d2, r);
    if (a <= 1e-12f && e <= 1e-12f) {
        s = t = 0.0f;
    } else if (a <= 1e-12f) {
        s = 0.0f;
        t = fminf(fmaxf(f / e, 0.0f), 1.0f);
    } else {
        const float c = dot3(d1, r);
        if (e <= 1e-12f) {
            t = 0.0f;
            s = fminf(fmaxf(-c / a, 0.0f), 1.0f);
        } else {
            const float b = dot3(d1, d2), denom = a * e - b * b;
            s = denom != 0.0f ? fminf(fmaxf((b * f - c * e) / denom, 0.0f), 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) {
                t = 0.0f;
                s = fminf(fmaxf(-c / a, 0.0f), 1.0f);
            } else if (t > 1.0f) {
                t = 1.0f;
                s = fminf(fmaxf((b - c) / a, 0.0f), 1.0f);
            }
        }
    }
    for (k = 0; k < 3; k++) c1[k] = p1[k] + d1[k] * s, c2[k] = p2[k] + d2[k] * t;
    sub3(c1, c2, r);
    return dot3(r, r);
}

float wgf_ecs_priv_segment_triangle(const float p0[3], const float p1[3], const float *v, float on_segment[3],
                                    float on_triangle[3])
{
    const float *a = v, *b = v + 3, *c = v + 6;
    float best = INFINITY, s[3], q[3], d[3], n[3], e1[3], e2[3];
    int k, e;
    sub3(b, a, e1), sub3(c, a, e2);
    n[0] = e1[1] * e2[2] - e1[2] * e2[1], n[1] = e1[2] * e2[0] - e1[0] * e2[2], n[2] = e1[0] * e2[1] - e1[1] * e2[0];
    { /* the segment through the triangle's plane, inside it: they meet */
        float pa[3], qa[3];
        sub3(p0, a, pa), sub3(p1, a, qa);
        const float sp = dot3(pa, n), sq = dot3(qa, n);
        if ((sp > 0.0f && sq > 0.0f) || (sp < 0.0f && sq < 0.0f)) {
            /* on one side: the end nearer the plane, where it is over the triangle, is the nearest there is */
            const float *end = fabsf(sp) <= fabsf(sq) ? p0 : p1;
            if (wgf_ecs_priv_closest_on_triangle(end, a, b, c, on_triangle)) {
                memcpy(on_segment, end, sizeof(float) * 3);
                sub3(end, on_triangle, d);
                return dot3(d, d);
            }
        }
        if ((sp <= 0.0f && sq >= 0.0f) || (sp >= 0.0f && sq <= 0.0f)) {
            const float t = sp != sq ? sp / (sp - sq) : 0.0f;
            float hit[3], on[3];
            for (k = 0; k < 3; k++) hit[k] = p0[k] + (p1[k] - p0[k]) * t;
            wgf_ecs_priv_closest_on_triangle(hit, a, b, c, on);
            sub3(hit, on, d);
            if (dot3(d, d) < 1e-12f) {
                memcpy(on_segment, hit, sizeof(float) * 3);
                memcpy(on_triangle, on, sizeof(float) * 3);
                return 0.0f;
            }
        }
    }
    for (e = 0; e < 2; e++) { /* each end against the triangle */
        const float *end = e == 0 ? p0 : p1;
        float dist;
        wgf_ecs_priv_closest_on_triangle(end, a, b, c, q);
        sub3(end, q, d);
        dist = dot3(d, d);
        if (dist < best) {
            best = dist;
            memcpy(on_segment, end, sizeof(float) * 3);
            memcpy(on_triangle, q, sizeof(float) * 3);
        }
    }
    for (e = 0; e < 3; e++) { /* the segment against each edge */
        const float *x = v + e * 3, *y = v + ((e + 1) % 3) * 3;
        const float dist = segment_segment(p0, p1, x, y, s, q);
        if (dist < best) {
            best = dist;
            memcpy(on_segment, s, sizeof(float) * 3);
            memcpy(on_triangle, q, sizeof(float) * 3);
        }
    }
    return best;
}

/* ---- the public call: in this file, so an application that doesn't make a mesh collider doesn't
 * link any of it ---- */

bool wgf_collider_set_mesh(wgf_actor_t actor)
{
    wgf_ecs_priv_collider_t *c = wgf_ecs_priv_started()
                                     ? (wgf_ecs_priv_collider_t *)wgf_ecs_priv_get(actor, wgf_ecs_priv_ids()->collider)
                                     : NULL;
    if (c == NULL) return false;
    c->shape = WGF_COLLIDER_SHAPE_MESH;
    wgf_ecs_priv_set_trimesh_stop(wgf_ecs_priv_trimesh_stop);
    wgf_ecs_priv_trimesh_forget(actor); /* made again from the models as they are now */
    return true;
}
