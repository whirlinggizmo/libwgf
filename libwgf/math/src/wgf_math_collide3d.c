/* 3D collision as plain math (wgf_collide3d.h): raylib's boxes, spheres, and rays, their
 * hit a caller's array of floats as wgf_collide2d's (the normal, the depth, the point, the
 * time). */
#include "wgf_collide3d.h"

#include <float.h>
#include <math.h>
#include <stddef.h>

enum { NX, NY, NZ, DEPTH, X, Y, Z, TIME, FIELDS };

/* A hit's fields into the caller's array, as many as fit. */
static void fill(float *hit, int hit_count, const float normal[3], float depth, const float point[3], float time)
{
    const float fields[FIELDS] = {normal[0], normal[1], normal[2], depth, point[0], point[1], point[2], time};
    int i;
    if (hit == NULL) return;
    for (i = 0; i < hit_count && i < FIELDS; i++) hit[i] = fields[i];
}

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

bool wgf_collide3d_point_in_box(float px, float py, float pz, float x0, float y0, float z0, float x1, float y1,
                                float z1)
{
    return px >= x0 && px <= x1 && py >= y0 && py <= y1 && pz >= z0 && pz <= z1;
}

bool wgf_collide3d_point_in_sphere(float px, float py, float pz, float cx, float cy, float cz, float r)
{
    const float dx = px - cx, dy = py - cy, dz = pz - cz;
    return dx * dx + dy * dy + dz * dz <= r * r;
}

bool wgf_collide3d_box_box(float ax0, float ay0, float az0, float ax1, float ay1, float az1, float bx0, float by0,
                           float bz0, float bx1, float by1, float bz1, float *hit, int hit_count)
{
    /* the least overlap of the three axes, out of b the way a's middle lies */
    const float over[3] = {fminf(ax1, bx1) - fmaxf(ax0, bx0), fminf(ay1, by1) - fmaxf(ay0, by0),
                           fminf(az1, bz1) - fmaxf(az0, bz0)};
    const float ac[3] = {(ax0 + ax1) * 0.5f, (ay0 + ay1) * 0.5f, (az0 + az1) * 0.5f};
    const float bc[3] = {(bx0 + bx1) * 0.5f, (by0 + by1) * 0.5f, (bz0 + bz1) * 0.5f};
    const float lo[3] = {bx0, by0, bz0}, hi[3] = {bx1, by1, bz1};
    float normal[3] = {0, 0, 0}, point[3];
    int axis = 0, k;
    if (over[0] <= 0 || over[1] <= 0 || over[2] <= 0) return false;
    if (over[1] < over[axis]) axis = 1;
    if (over[2] < over[axis]) axis = 2;
    normal[axis] = ac[axis] < bc[axis] ? -1.0f : 1.0f;
    for (k = 0; k < 3; k++) point[k] = clampf(ac[k], lo[k], hi[k]);
    fill(hit, hit_count, normal, over[axis], point, 0);
    return true;
}

bool wgf_collide3d_sphere_sphere(float ax, float ay, float az, float ar, float bx, float by, float bz, float br,
                                 float *hit, int hit_count)
{
    const float dx = ax - bx, dy = ay - by, dz = az - bz, d2 = dx * dx + dy * dy + dz * dz, reach = ar + br;
    float d, normal[3] = {0, 1, 0}, point[3];
    if (d2 >= reach * reach) return false;
    d = sqrtf(d2);
    if (d > 0) normal[0] = dx / d, normal[1] = dy / d, normal[2] = dz / d;
    point[0] = bx + normal[0] * br, point[1] = by + normal[1] * br, point[2] = bz + normal[2] * br;
    fill(hit, hit_count, normal, reach - d, point, 0);
    return true;
}

bool wgf_collide3d_sphere_box(float cx, float cy, float cz, float r, float x0, float y0, float z0, float x1, float y1,
                              float z1, float *hit, int hit_count)
{
    const float c[3] = {cx, cy, cz}, lo[3] = {x0, y0, z0}, hi[3] = {x1, y1, z1};
    float point[3], normal[3] = {0, 0, 0}, d2 = 0, d;
    int k;
    for (k = 0; k < 3; k++) {
        point[k] = clampf(c[k], lo[k], hi[k]);
        d2 += (c[k] - point[k]) * (c[k] - point[k]);
    }
    if (d2 >= r * r) return false;
    if (d2 > 0) { /* its center outside: out along the way to it */
        d = sqrtf(d2);
        for (k = 0; k < 3; k++) normal[k] = (c[k] - point[k]) / d;
        fill(hit, hit_count, normal, r - d, point, 0);
    } else { /* inside: out through the nearest face */
        int axis = 0;
        float best = FLT_MAX;
        for (k = 0; k < 3; k++) {
            const float to_lo = c[k] - lo[k], to_hi = hi[k] - c[k];
            if (to_lo < best) best = to_lo, axis = k, normal[0] = normal[1] = normal[2] = 0, normal[k] = -1;
            if (to_hi < best) best = to_hi, axis = k, normal[0] = normal[1] = normal[2] = 0, normal[k] = 1;
        }
        point[axis] = normal[axis] > 0 ? hi[axis] : lo[axis];
        fill(hit, hit_count, normal, r + best, point, 0);
    }
    return true;
}

bool wgf_collide3d_ray_sphere(float ox, float oy, float oz, float dx, float dy, float dz, float cx, float cy, float cz,
                              float r, float *hit, int hit_count)
{
    const float lx = ox - cx, ly = oy - cy, lz = oz - cz;
    const float a = dx * dx + dy * dy + dz * dz, b = 2 * (lx * dx + ly * dy + lz * dz),
                c = lx * lx + ly * ly + lz * lz - r * r;
    const float zero[3] = {0, 0, 0};
    float disc, t, point[3], normal[3];
    if (a <= 0) return false;
    if (c <= 0) { /* starting inside */
        const float origin[3] = {ox, oy, oz};
        fill(hit, hit_count, zero, 0, origin, 0);
        return true;
    }
    disc = b * b - 4 * a * c;
    if (disc < 0) return false;
    t = (-b - sqrtf(disc)) / (2 * a);
    if (t < 0) return false;
    point[0] = ox + dx * t, point[1] = oy + dy * t, point[2] = oz + dz * t;
    normal[0] = (point[0] - cx) / r, normal[1] = (point[1] - cy) / r, normal[2] = (point[2] - cz) / r;
    fill(hit, hit_count, normal, 0, point, t);
    return true;
}

bool wgf_collide3d_ray_box(float ox, float oy, float oz, float dx, float dy, float dz, float x0, float y0, float z0,
                           float x1, float y1, float z1, float *hit, int hit_count)
{
    const float o[3] = {ox, oy, oz}, d[3] = {dx, dy, dz}, lo[3] = {x0, y0, z0}, hi[3] = {x1, y1, z1};
    float near_t = -FLT_MAX, far_t = FLT_MAX, normal[3] = {0, 0, 0}, point[3];
    int k, axis = -1;
    for (k = 0; k < 3; k++) { /* the slabs: each axis's entry and exit */
        if (d[k] == 0) {
            if (o[k] < lo[k] || o[k] > hi[k]) return false;
            continue;
        }
        {
            float t0 = (lo[k] - o[k]) / d[k], t1 = (hi[k] - o[k]) / d[k];
            if (t0 > t1) {
                const float swap = t0;
                t0 = t1, t1 = swap;
            }
            if (t0 > near_t) near_t = t0, axis = k;
            if (t1 < far_t) far_t = t1;
        }
        if (near_t > far_t || far_t < 0) return false;
    }
    if (near_t < 0 || axis < 0) { /* starting inside */
        fill(hit, hit_count, normal, 0, o, 0);
        return true;
    }
    normal[axis] = d[axis] > 0 ? -1.0f : 1.0f;
    for (k = 0; k < 3; k++) point[k] = o[k] + d[k] * near_t;
    fill(hit, hit_count, normal, 0, point, near_t);
    return true;
}

bool wgf_collide3d_ray_triangle(float ox, float oy, float oz, float dx, float dy, float dz, const float *points,
                                int count, float *hit, int hit_count)
{
    /* Moller-Trumbore */
    float e1[3], e2[3], p[3], s[3], q[3], det, inv, u, v, t, normal[3], point[3], len;
    const float d[3] = {dx, dy, dz};
    int k;
    if (points == NULL || count < 9) return false;
    for (k = 0; k < 3; k++) e1[k] = points[3 + k] - points[k], e2[k] = points[6 + k] - points[k];
    p[0] = d[1] * e2[2] - d[2] * e2[1], p[1] = d[2] * e2[0] - d[0] * e2[2], p[2] = d[0] * e2[1] - d[1] * e2[0];
    det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
    if (fabsf(det) < 1e-12f) return false; /* parallel to it */
    inv = 1.0f / det;
    s[0] = ox - points[0], s[1] = oy - points[1], s[2] = oz - points[2];
    u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) * inv;
    if (u < 0 || u > 1) return false;
    q[0] = s[1] * e1[2] - s[2] * e1[1], q[1] = s[2] * e1[0] - s[0] * e1[2], q[2] = s[0] * e1[1] - s[1] * e1[0];
    v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;
    if (v < 0 || u + v > 1) return false;
    t = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
    if (t < 0) return false;
    normal[0] = e1[1] * e2[2] - e1[2] * e2[1], normal[1] = e1[2] * e2[0] - e1[0] * e2[2],
    normal[2] = e1[0] * e2[1] - e1[1] * e2[0];
    len = sqrtf(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
    if (normal[0] * d[0] + normal[1] * d[1] + normal[2] * d[2] > 0) len = -len; /* facing the ray */
    for (k = 0; k < 3; k++) normal[k] /= len;
    point[0] = ox + dx * t, point[1] = oy + dy * t, point[2] = oz + dz * t;
    fill(hit, hit_count, normal, 0, point, t);
    return true;
}

bool wgf_collide3d_sweep_box_box(float ax0, float ay0, float az0, float ax1, float ay1, float az1, float dx, float dy,
                                 float dz, float bx0, float by0, float bz0, float bx1, float by1, float bz1, float *hit,
                                 int hit_count)
{
    float found[FIELDS];
    if (ax0 < bx1 && ax1 > bx0 && ay0 < by1 && ay1 > by0 && az0 < bz1 && az1 > bz0) {
        const float zero[3] = {0, 0, 0}, corner[3] = {ax0, ay0, az0};
        fill(hit, hit_count, zero, 0, corner, 0);
        return true;
    }
    /* a's least corner as a ray against b grown by a's size (their Minkowski sum) */
    if (!wgf_collide3d_ray_box(ax0, ay0, az0, dx, dy, dz, bx0 - (ax1 - ax0), by0 - (ay1 - ay0), bz0 - (az1 - az0), bx1,
                               by1, bz1, found, FIELDS) ||
        found[TIME] > 1.0f || (found[NX] == 0 && found[NY] == 0 && found[NZ] == 0)) {
        return false; /* not met within the move, or touching and moving away */
    }
    fill(hit, hit_count, found, 0, &found[X], found[TIME]);
    return true;
}

bool wgf_collide3d_sweep_sphere_sphere(float ax, float ay, float az, float ar, float dx, float dy, float dz, float bx,
                                       float by, float bz, float br, float *hit, int hit_count)
{
    float found[FIELDS];
    if (!wgf_collide3d_ray_sphere(ax, ay, az, dx, dy, dz, bx, by, bz, ar + br, found, FIELDS) || found[TIME] > 1.0f)
        return false;
    fill(hit, hit_count, found, 0, &found[X], found[TIME]);
    return true;
}

/* ------------------------------------------------------------ move and slide ---- */

typedef struct solids_t {
    const float *boxes; /* six floats each; NULL for a grid */
    const int *cells;
    int count, columns, rows, levels;
    float size;
} solids_t;

#define EPS 1e-4f

/* The grid's cells a span along `axis` covers, clamped to the grid: false for none. */
static bool span(const solids_t *s, int axis, float lo, float hi, int *first, int *last)
{
    const int n = axis == 0 ? s->columns : axis == 1 ? s->levels : s->rows;
    *first = (int)floorf(lo / s->size);
    *last = (int)floorf((hi - EPS) / s->size);
    if (*first < 0) *first = 0;
    if (*last >= n) *last = n - 1;
    return *first <= *last;
}

static bool solid_cell(const solids_t *s, int c, int level, int r)
{
    if (c < 0 || r < 0 || level < 0 || c >= s->columns || r >= s->rows || level >= s->levels) return false;
    return s->cells[((long)level * s->rows + r) * s->columns + c] != 0;
}

/* Whether any solid overlaps the box (strictly: touching isn't overlapping). */
static bool blocked(const solids_t *s, const float lo[3], const float hi[3])
{
    int i;
    if (s->boxes != NULL) {
        for (i = 0; i + 5 < s->count; i += 6) {
            const float *b = &s->boxes[i];
            if (lo[0] < b[3] && hi[0] > b[0] && lo[1] < b[4] && hi[1] > b[1] && lo[2] < b[5] && hi[2] > b[2])
                return true;
        }
        return false;
    } else {
        int c0, c1, l0, l1, r0, r1, c, l, r;
        if (!span(s, 0, lo[0], hi[0], &c0, &c1) || !span(s, 1, lo[1], hi[1], &l0, &l1) ||
            !span(s, 2, lo[2], hi[2], &r0, &r1)) {
            return false;
        }
        for (l = l0; l <= l1; l++) {
            for (r = r0; r <= r1; r++) {
                for (c = c0; c <= c1; c++) {
                    if (solid_cell(s, c, l, r)) return true;
                }
            }
        }
        return false;
    }
}

/* How far along `axis` the box can go toward `delta` before a solid: the solids' sides the way
 * it moves, the nearest that its span on the other two axes meets. */
static float travel(const solids_t *s, const float lo[3], const float hi[3], float delta, int axis, bool *met)
{
    const int u = (axis + 1) % 3, v = (axis + 2) % 3; /* the other two axes */
    float best = delta;
    int i;
    *met = false;
    if (delta == 0 || blocked(s, lo, hi)) return 0.0f; /* starting inside a solid: left where it is */
    if (s->boxes != NULL) {
        for (i = 0; i + 5 < s->count; i += 6) {
            const float *b = &s->boxes[i];
            if (!(lo[u] < b[3 + u] && hi[u] > b[u] && lo[v] < b[3 + v] && hi[v] > b[v])) continue;
            if (delta > 0 && b[axis] >= hi[axis] && b[axis] - hi[axis] < best) best = b[axis] - hi[axis], *met = true;
            if (delta < 0 && b[3 + axis] <= lo[axis] && b[3 + axis] - lo[axis] > best) {
                best = b[3 + axis] - lo[axis];
                *met = true;
            }
        }
        return best;
    } else { /* step cell by cell the way it moves, the first solid layer of cells stopping it */
        const float size = s->size, lead = delta > 0 ? hi[axis] : lo[axis];
        int line = delta > 0 ? (int)floorf((lead - EPS) / size) + 1 : (int)floorf(lead / size) - 1;
        const int last = delta > 0 ? (int)floorf((lead + delta - EPS) / size) : (int)floorf((lead + delta) / size);
        int u0, u1, v0, v1, a, b;
        if (!span(s, u, lo[u], hi[u], &u0, &u1) || !span(s, v, lo[v], hi[v], &v0, &v1)) return delta;
        for (; delta > 0 ? line <= last : line >= last; line += delta > 0 ? 1 : -1) {
            for (a = u0; a <= u1; a++) {
                for (b = v0; b <= v1; b++) {
                    int at[3];
                    at[axis] = line, at[u] = a, at[v] = b;
                    if (!solid_cell(s, at[0], at[1], at[2])) continue;
                    *met = true;
                    return delta > 0 ? (float)line * size - lead : (float)(line + 1) * size - lead;
                }
            }
        }
        return delta;
    }
}

static bool move(const solids_t *s, const float box[6], const float d[3], float *out, int out_count)
{
    static const int order[3] = {0, 2, 1}; /* across x, then z, then up or down */
    float lo[3], hi[3], result[9] = {0};
    int k, i;
    if (out == NULL || out_count <= 0) return false;
    for (k = 0; k < 3; k++) lo[k] = box[k], hi[k] = box[3 + k];
    for (i = 0; i < 3; i++) {
        const int axis = order[i];
        bool met;
        const float moved = travel(s, lo, hi, d[axis], axis, &met);
        lo[axis] += moved, hi[axis] += moved;
        if (met) result[3 + axis * 2 + (d[axis] > 0 ? 1 : 0)] = 1;
    }
    for (k = 0; k < 3; k++) result[k] = lo[k];
    for (i = 0; i < out_count && i < 9; i++) out[i] = result[i];
    return true;
}

bool wgf_collide3d_move_boxes(float x0, float y0, float z0, float x1, float y1, float z1, float dx, float dy, float dz,
                              const float *boxes, int count, float *out, int out_count)
{
    const float box[6] = {x0, y0, z0, x1, y1, z1}, d[3] = {dx, dy, dz};
    static const float none[6] = {0};
    const solids_t s = {boxes != NULL ? boxes : none, NULL, boxes != NULL ? count : 0, 0, 0, 0, 0};
    return move(&s, box, d, out, out_count);
}

bool wgf_collide3d_move_cells(float x0, float y0, float z0, float x1, float y1, float z1, float dx, float dy, float dz,
                              float size, const int *cells, int count, int columns, int rows, float *out,
                              int out_count)
{
    static const int none[1] = {0};
    const float box[6] = {x0, y0, z0, x1, y1, z1}, d[3] = {dx, dy, dz};
    const bool grid = cells != NULL && columns > 0 && rows > 0 && size > 0 && count >= columns * rows;
    const solids_t s = {NULL, grid ? cells : none, grid ? count : 0, grid ? columns : 1, grid ? rows : 1,
                        grid ? count / (columns * rows) : 0, grid ? size : 1.0f};
    return move(&s, box, d, out, out_count);
}
