#include "layer/wgf_gfx_light_volume_priv.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_light.h"

/* A light volume's bake: each cell's light from 8 places in it, by a ray from each to every light that reaches it,
 * through a tree of boxes over the triangles that stop light.
 *
 * A place inside a wall is recognized by the ray's first triangle being seen from behind, and isn't counted; a cell
 * with no other is filled from those around it, so that a wall's own face, which reads a cell that is partly in it,
 * isn't darkened. */

#define LEAF 4   /* triangles in a leaf at most */
#define STACK 64 /* the tree's depth at most: past it a branch is a leaf, however many it has */

typedef struct node_t {
    float lo[3], hi[3];
    int first, count; /* a leaf's triangles; a branch: 0, and `first` its second child, its first the next node */
} node_t;

typedef struct tree_t {
    wgf_gfx_priv_light_blocker_t *triangles;
    node_t *nodes;
    int count;
} tree_t;

static void corners(const wgf_gfx_priv_light_blocker_t *t, float lo[3], float hi[3])
{
    const wgf_vec3_t b = wgf_vec3_add(t->corner, t->along), c = wgf_vec3_add(t->corner, t->across);
    const wgf_vec3_t low = wgf_vec3_min(t->corner, wgf_vec3_min(b, c));
    const wgf_vec3_t high = wgf_vec3_max(t->corner, wgf_vec3_max(b, c));
    lo[0] = low.x;
    lo[1] = low.y;
    lo[2] = low.z;
    hi[0] = high.x;
    hi[1] = high.y;
    hi[2] = high.z;
}

static float middle(const wgf_gfx_priv_light_blocker_t *t, int axis)
{
    float lo[3], hi[3];
    corners(t, lo, hi);
    return lo[axis] + hi[axis];
}

/* The node for `count` triangles from `first`, and all under it. There is room: twice as many as triangles. */
static void build(tree_t *tree, int first, int count, int depth)
{
    const int at = tree->count++;
    node_t *node = &tree->nodes[at];
    float least = INFINITY, most = -INFINITY, split;
    int i, k, axis = 0, left = first;
    for (k = 0; k < 3; k++) {
        node->lo[k] = INFINITY;
        node->hi[k] = -INFINITY;
    }
    for (i = first; i < first + count; i++) {
        float lo[3], hi[3];
        corners(&tree->triangles[i], lo, hi);
        for (k = 0; k < 3; k++) {
            node->lo[k] = fminf(node->lo[k], lo[k]);
            node->hi[k] = fmaxf(node->hi[k], hi[k]);
        }
    }
    node->first = first;
    node->count = count;
    if (count <= LEAF || depth >= STACK - 1) return;
    for (k = 1; k < 3; k++) {
        if (node->hi[k] - node->lo[k] > node->hi[axis] - node->lo[axis]) axis = k;
    }
    for (i = first; i < first + count; i++) {
        const float m = middle(&tree->triangles[i], axis);
        least = fminf(least, m);
        most = fmaxf(most, m);
    }
    split = 0.5f * (least + most);
    for (i = first; i < first + count; i++) {
        if (middle(&tree->triangles[i], axis) < split) {
            const wgf_gfx_priv_light_blocker_t t = tree->triangles[i];
            tree->triangles[i] = tree->triangles[left];
            tree->triangles[left++] = t;
        }
    }
    if (left == first || left == first + count) left = first + count / 2; /* all in one place */
    node->count = 0;
    build(tree, first, left - first, depth + 1);
    tree->nodes[at].first = tree->count;
    build(tree, left, first + count - left, depth + 1);
}

typedef enum met_t { MET_NOTHING, MET_FRONT, MET_BACK } met_t;

static bool enters(const node_t *node, const float from[3], const float over[3], float most)
{
    float near_t = 0.0f, far_t = most;
    int k;
    for (k = 0; k < 3; k++) {
        const float a = (node->lo[k] - from[k]) * over[k], b = (node->hi[k] - from[k]) * over[k];
        near_t = fmaxf(near_t, fminf(a, b));
        far_t = fminf(far_t, fmaxf(a, b));
    }
    return near_t <= far_t;
}

/* The first triangle on the way from `from` along `way` (a unit vector), `reach` far: its front, or its back. */
static met_t first_met(const tree_t *tree, wgf_vec3_t from, wgf_vec3_t way, float reach)
{
    const float start[3] = {from.x, from.y, from.z};
    /* never 0, whose inverse times 0 isn't a number */
    const float over[3] = {1.0f / (fabsf(way.x) > 1e-8f ? way.x : 1e-8f), 1.0f / (fabsf(way.y) > 1e-8f ? way.y : 1e-8f),
                           1.0f / (fabsf(way.z) > 1e-8f ? way.z : 1e-8f)};
    int stack[STACK], waiting = 0;
    met_t met = MET_NOTHING;
    if (tree->count == 0) return MET_NOTHING;
    stack[waiting++] = 0;
    while (waiting > 0) {
        const int at = stack[--waiting];
        const node_t *node = &tree->nodes[at];
        int i;
        if (!enters(node, start, over, reach)) continue;
        if (node->count == 0) {
            stack[waiting++] = node->first;
            stack[waiting++] = at + 1;
            continue;
        }
        for (i = node->first; i < node->first + node->count; i++) { /* Moller and Trumbore's */
            const wgf_gfx_priv_light_blocker_t *t = &tree->triangles[i];
            const wgf_vec3_t p = wgf_vec3_cross(way, t->across), to = wgf_vec3_sub(from, t->corner);
            const float facing = wgf_vec3_dot(t->along, p); /* above 0: seen from its front */
            float u, v, d;
            wgf_vec3_t q;
            if (fabsf(facing) < 1e-12f) continue;
            u = wgf_vec3_dot(to, p) / facing;
            if (u < 0.0f || u > 1.0f) continue;
            q = wgf_vec3_cross(to, t->along);
            v = wgf_vec3_dot(way, q) / facing;
            if (v < 0.0f || u + v > 1.0f) continue;
            d = wgf_vec3_dot(t->across, q) / facing;
            if (d <= 1e-4f || d >= reach) continue;
            reach = d;
            met = facing > 0.0f || t->both ? MET_FRONT : MET_BACK;
        }
    }
    return met;
}

/* The light at `at` added to a cell's; false for a place inside something. */
static bool add_place(const wgf_gfx_priv_light_bake_t *bake, const tree_t *tree, wgf_vec3_t at, float color[4],
                      float way[4])
{
    float here[3] = {0.0f, 0.0f, 0.0f};
    wgf_vec3_t from = wgf_vec3_make(0.0f, 0.0f, 0.0f);
    int i;
    for (i = 0; i < bake->light_count; i++) {
        const wgf_gfx_priv_layer3d_light_t *light = &bake->lights[i];
        wgf_vec3_t to;
        float distance, bright;
        const float arrives = wgf_gfx_priv_light_arriving(light, at, &to, &distance);
        met_t met;
        if (arrives <= 0.0f) continue;
        met = first_met(tree, at, to, distance - 1e-3f);
        if (met == MET_BACK) return false;
        if (met == MET_FRONT) continue;
        here[0] += light->radiance.x * arrives;
        here[1] += light->radiance.y * arrives;
        here[2] += light->radiance.z * arrives;
        bright = 0.2126f * light->radiance.x + 0.7152f * light->radiance.y + 0.0722f * light->radiance.z;
        from = wgf_vec3_add(from, wgf_vec3_scale(to, bright * arrives));
    }
    for (i = 0; i < 3; i++) color[i] += here[i];
    way[0] += from.x;
    way[1] += from.y;
    way[2] += from.z;
    return true;
}

static void scale(float *v, float by)
{
    int i;
    for (i = 0; i < 4; i++) v[i] *= by;
}

/* The cells that aren't `known` given the mean of those beside them that are; one ring of them a call. */
static void spread(const int cells[3], unsigned char *known, float *color, float *way)
{
    const int step[3] = {1, cells[0], cells[0] * cells[1]};
    int x[3], k, side, i;
    for (x[2] = 0; x[2] < cells[2]; x[2]++) {
        for (x[1] = 0; x[1] < cells[1]; x[1]++) {
            for (x[0] = 0; x[0] < cells[0]; x[0]++) {
                const int at = x[2] * step[2] + x[1] * step[1] + x[0];
                int found = 0;
                if (known[at] != 0) continue;
                for (k = 0; k < 3; k++) {
                    for (side = -1; side <= 1; side += 2) {
                        const int beside = at + side * step[k];
                        if (x[k] + side < 0 || x[k] + side >= cells[k] || known[beside] != 1) continue;
                        for (i = 0; i < 4; i++) {
                            color[4 * at + i] += color[4 * beside + i];
                            way[4 * at + i] += way[4 * beside + i];
                        }
                        found++;
                    }
                }
                if (found == 0) continue;
                scale(&color[4 * at], 1.0f / (float)found);
                scale(&way[4 * at], 1.0f / (float)found);
                known[at] = 2; /* from the next call on */
            }
        }
    }
    for (i = 0; i < step[2] * cells[2]; i++) known[i] = known[i] != 0;
}

bool wgf_gfx_priv_light_volume_bake(const wgf_gfx_priv_light_bake_t *bake, float *color, float *way)
{
    const int *cells = bake->cells;
    const int count = cells[0] * cells[1] * cells[2];
    const wgf_vec3_t cell = wgf_vec3_make(bake->size.x / (float)cells[0], bake->size.y / (float)cells[1],
                                          bake->size.z / (float)cells[2]);
    unsigned char *known = (unsigned char *)calloc((size_t)count, 1);
    tree_t tree = {bake->blockers, NULL, 0};
    int x, y, z, i;
    if (bake->blocker_count > 0) tree.nodes = (node_t *)malloc(2 * (size_t)bake->blocker_count * sizeof(node_t));
    if (known == NULL || (bake->blocker_count > 0 && tree.nodes == NULL)) {
        free(known);
        free(tree.nodes);
        return false;
    }
    if (bake->blocker_count > 0) build(&tree, 0, bake->blocker_count, 0);
    memset(color, 0, 4 * (size_t)count * sizeof(float));
    memset(way, 0, 4 * (size_t)count * sizeof(float));
    for (z = 0; z < cells[2]; z++) {
        for (y = 0; y < cells[1]; y++) {
            for (x = 0; x < cells[0]; x++) {
                const int at = (z * cells[1] + y) * cells[0] + x;
                int places = 0;
                for (i = 0; i < 8; i++) { /* a quarter of the cell from each of its corners */
                    const wgf_vec3_t offset =
                        wgf_vec3_make(cell.x * ((float)x + ((i & 1) != 0 ? 0.75f : 0.25f)),
                                      cell.y * ((float)y + ((i & 2) != 0 ? 0.75f : 0.25f)),
                                      cell.z * ((float)z + ((i & 4) != 0 ? 0.75f : 0.25f)));
                    places += add_place(bake, &tree, wgf_vec3_add(bake->lo, offset), &color[4 * at], &way[4 * at]);
                }
                if (places == 0) continue;
                scale(&color[4 * at], 0.0795774715f / (float)places); /* 1 over 4 pi */
                scale(&way[4 * at], 0.0795774715f / (float)places);
                known[at] = 1;
            }
        }
    }
    spread(cells, known, color, way);
    spread(cells, known, color, way);
    free(known);
    free(tree.nodes);
    return true;
}
