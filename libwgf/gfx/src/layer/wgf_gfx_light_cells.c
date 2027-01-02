#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "layer/wgf_gfx_light_cells_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "render/wgf_gfx_shader_warm_priv.h"
#include "render/wgf_gfx_twin_priv.h"
#include "shaders/wgf_gfx_light_cells.glsl.h"
#include "wgf_core_part_priv.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_log.h"
#include "wgf_mat4.h"
#include "wgf_render.h"

/* A layer's lights read by the pixel (WGF_LAYER3D_LIGHTING_PER_PIXEL).
 *
 * The view is cut into cells: columns and rows across it, and slices by depth, each a like share deeper than the one
 * before. A cell lists the lights that reach it most, and a pixel is lit by its cell's, so what a model is lit by
 * doesn't end at its border. A draw has one texture of 32-bit texels, TABLE_WIDTH across:
 *   row 0          the viewport's left, its bottom, and the tiles a pixel is of across and up; a depth's slice: what it
 *                  is times and then what is added (its log2, negated, in perspective), 1 for an orthographic view, and
 *                  how many slots' shadows there are
 *   LIGHTS_ROW     the lights, 4 texels each: the place and 1 over the range squared (0 without one; a sun's is the way
 *                  to it, and -1); the way it shines and its cone's inner cosine (2: it isn't a cone); its color and
 *                  its highlight; and its cone's outer cosine, last
 *   CASTERS_ROW    the casting lights by their slots, 16 texels each: as a light's, with its shadow's tint in the
 *                  fourth; its matrix, 4; then its layer and filter, a texel's size, and its biases; its strength, its
 *                  near and far, and its kind; and its bias's scale, whether the map's first row is its top, and a
 *                  texel of the map
 *   CELLS_ROW      each set's cells, a texel each: how many lights, 5 bits, suns and spots of the first 8, casting
 *                  lights, and suns and spots of the rest, 4 bits each; the 8 strongest lights, a byte each, suns and
 *                  spots first, then those with a highlight; and the casting lights' slots, 4 bits each. A set of more
 *                  than 8 lights a pixel is followed by as many texels again, each with its cell's other lights
 * Models on other light layers, in other light volumes, or with other limits have a set of cells of their own, which
 * the lights' reach into the cells is worked out once for. */

#define TILES_X 24
#define TILES_Y 14
#define SLICES 24 /* fewer are seen: with 4, lights that a cell looks past take the places of those in it */
#define TILES (TILES_X * TILES_Y)
#define CELLS (TILES * SLICES)
#define MOST_SETS 16
#define TABLE_WIDTH 128 /* texels */
#define LIGHTS_ROW 1
#define CASTERS_ROW (LIGHTS_ROW + WGF_GFX_PRIV_MAX_LAYER_LIGHTS * 4 / TABLE_WIDTH)
#define CELLS_ROW (CASTERS_ROW + WGF_GFX_PRIV_MAX_SHADOW_LIGHTS * 16 / TABLE_WIDTH)
#define SET_ROWS ((CELLS + TABLE_WIDTH - 1) / TABLE_WIDTH)
#define NEAREST 0.05f /* the least depth that a slice ends at, in perspective */

typedef struct set_t {
    int layers, left_out, max_lights, max_shadows; /* no layers: the set before it has more lights here */
} set_t;

typedef struct table_t {
    float *texels; /* the rows from 0, 4 a texel; the cells' are whole numbers' bits */
    int rows, capacity;
    int draw; /* of the frame's */
    int casters;
    sg_image image;
    sg_view view;
    int image_rows;
} table_t;

typedef struct cell_t { /* how many it lists is in lc.counts, as most cells are empty, and aren't read then */
    unsigned char lights[WGF_GFX_PRIV_MAX_PIXEL_LIGHTS];
    float scores[WGF_GFX_PRIV_MAX_PIXEL_LIGHTS]; /* the strongest first */
} cell_t;

/* A light's reach into a cell. */
typedef struct hit_t {
    int cell;
    float score; /* how much arrives at the cell's nearest point */
} hit_t;

typedef struct patched_t {
    uint32_t plain; /* the shader's it was made for */
    sg_shader_desc desc;
    char *text;
} patched_t;

static struct {
    set_t sets[MOST_SETS + 1];
    int set_count;
    bool sets_out_logged;
    wgf_vec3_t lo, hi; /* the box of everything lit */
    bool any_lit;
    table_t *tables;
    int table_count, table_capacity; /* the frame's, and those there are */
    cell_t *cells;                   /* one set's */
    unsigned char counts[CELLS];     /* how many lights each of them lists */
    hit_t *hits;
    int hit_capacity;
    sg_sampler sampler;
    wgf_gfx_priv_twin_t pipelines[WGF_GFX_PRIV_PIPELINE_POOL_SIZE], shaders[WGF_GFX_PRIV_SHADER_POOL_SIZE];
    patched_t *patched[WGF_GFX_PRIV_SHADER_POOL_SIZE]; /* each of `shaders`' */
    int pipeline_count, shader_count;
} lc;

/* --------------------------------------------------------- what is lit ---- */

static void begin(void)
{
    lc.set_count = 0;
    lc.any_lit = false;
}

static int set_for(int layers, int left_out, int max_lights, int max_shadows, bool receives)
{
    const int room = max_lights > WGF_GFX_PRIV_MAX_DRAW_LIGHTS ? 2 : 1;
    int i, alike = -1;
    if (layers == 0 || max_lights <= 0) return 0;
    for (i = 0; i < lc.set_count; i++) {
        const set_t *s = &lc.sets[i];
        if (s->layers != layers || s->left_out != left_out) continue;
        if (s->max_lights == max_lights && (s->max_shadows == max_shadows || !receives)) return i + 1;
        if (alike < 0) alike = i;
    }
    if (lc.set_count + room <= MOST_SETS) {
        set_t *s = &lc.sets[lc.set_count];
        memset(s, 0, 2 * sizeof(set_t));
        lc.set_count += room;
        s->layers = layers;
        s->left_out = left_out;
        s->max_lights = max_lights;
        s->max_shadows = max_shadows;
        return lc.set_count - room + 1;
    }
    if (!lc.sets_out_logged) {
        wgf_log_warn("wgf_layer3d_draw: the models of a layer lit per pixel have more than %d combinations of light "
                     "layers, light volumes, and limits of lights and shadows; the rest are lit as others are",
                     MOST_SETS);
        lc.sets_out_logged = true;
    }
    return alike + 1; /* with other limits; 0, unlit, where none has its light layers */
}

static void lit(wgf_vec3_t lo, wgf_vec3_t hi)
{
    lc.lo = lc.any_lit ? wgf_vec3_min(lc.lo, lo) : lo;
    lc.hi = lc.any_lit ? wgf_vec3_max(lc.hi, hi) : hi;
    lc.any_lit = true;
}

/* ------------------------------------------------------------ the cells ---- */

/* A draw's view as its cells divide it. Lengths across, up, and ahead are the layer's; a depth is how far ahead of the
 * eye, or, in an orthographic view, of its near side. */
typedef struct view_t {
    bool orthographic;
    wgf_vec3_t origin; /* the middle of the near side */
    wgf_vec3_t across, up, ahead;
    float near_z, far_z;          /* the origin's depth, and the far side's */
    float half_across, half_up;   /* half of what is seen, at a depth of 1, or everywhere */
    float scale, offset;          /* a depth's slice: floor(f(depth) * scale + offset), f log2 in perspective */
    float edges[SLICES + 1];      /* the depths that the slices begin at, and the last one's end */
    float sides[SLICES][TILES_X + TILES_Y][2]; /* each column's least and most across in a slice, then each row's up */
    float spans[TILES][2];        /* the least and the most depth of what is lit in a tile; the first past the last:
                                     nothing is */
} view_t;

/* Where the clip space's point (x, y, z), each -1 to 1, is in the layer. */
static wgf_vec3_t unprojected(const wgf_mat4_t *inverse, float x, float y, float z)
{
    const float *m = inverse->m;
    const float w = m[3] * x + m[7] * y + m[11] * z + m[15], by = fabsf(w) > 1e-12f ? 1.0f / w : 0.0f;
    return wgf_vec3_make((m[0] * x + m[4] * y + m[8] * z + m[12]) * by, (m[1] * x + m[5] * y + m[9] * z + m[13]) * by,
                         (m[2] * x + m[6] * y + m[10] * z + m[14]) * by);
}

static float depth_of(const view_t *v, wgf_vec3_t at)
{
    return wgf_vec3_dot(wgf_vec3_sub(at, v->origin), v->ahead) + v->near_z;
}

static int slice_of(const view_t *v, float depth)
{
    const float slice = floorf((v->orthographic ? depth : log2f(fmaxf(depth, 1e-6f))) * v->scale + v->offset);
    return slice < 0.0f ? 0 : slice > (float)(SLICES - 1) ? SLICES - 1 : (int)slice;
}

static bool is_everywhere(const wgf_gfx_priv_layer3d_light_t *light)
{
    return light->type == WGF_LIGHT_TYPE_DIRECTIONAL || light->range <= 0.0f;
}

/* The camera's axes and its view's size, from the matrix it sees through. */
static void find_axes(view_t *v, const wgf_mat4_t *m)
{
    const wgf_mat4_t inverse = wgf_mat4_invert(*m);
    const wgf_vec3_t far_middle = unprojected(&inverse, 0, 0, 1);
    const wgf_vec3_t wide = wgf_vec3_sub(unprojected(&inverse, 1, 0, 1), unprojected(&inverse, -1, 0, 1));
    const wgf_vec3_t high = wgf_vec3_sub(unprojected(&inverse, 0, 1, 1), unprojected(&inverse, 0, -1, 1));
    float depth;
    v->orthographic = fabsf(m->m[3]) + fabsf(m->m[7]) + fabsf(m->m[11]) < 1e-6f;
    v->origin = unprojected(&inverse, 0, 0, -1);
    v->across = wgf_vec3_normalize(wide);
    v->up = wgf_vec3_normalize(high);
    v->ahead = wgf_vec3_normalize(wgf_vec3_sub(far_middle, v->origin));
    v->near_z = v->orthographic ? 0.0f
                                : m->m[3] * v->origin.x + m->m[7] * v->origin.y + m->m[11] * v->origin.z + m->m[15];
    v->far_z = depth = fmaxf(depth_of(v, far_middle), 1e-6f);
    if (v->orthographic) depth = 1.0f;
    v->half_across = wgf_vec3_length(wide) * 0.5f / depth;
    v->half_up = wgf_vec3_length(high) * 0.5f / depth;
}

/* The slices, of the depths alone where something lit is and a light reaches. */
static void find_slices(view_t *v, const wgf_gfx_priv_layer3d_light_t *lights, int count)
{
    float from = 0.0f, to = 0.0f, lit_from = 0.0f, lit_to = 0.0f;
    bool any = false, all = false;
    int i, k;
    for (i = 0; i < count; i++) {
        const float depth = depth_of(v, lights[i].position);
        if (is_everywhere(&lights[i])) {
            all = true;
            continue;
        }
        from = any ? fminf(from, depth - lights[i].range) : depth - lights[i].range;
        to = any ? fmaxf(to, depth + lights[i].range) : depth + lights[i].range;
        any = true;
    }
    for (i = 0; i < 8; i++) {
        const float x = (i & 1) != 0 ? lc.hi.x : lc.lo.x, y = (i & 2) != 0 ? lc.hi.y : lc.lo.y;
        const float depth = depth_of(v, wgf_vec3_make(x, y, (i & 4) != 0 ? lc.hi.z : lc.lo.z));
        lit_from = i == 0 ? depth : fminf(lit_from, depth);
        lit_to = i == 0 ? depth : fmaxf(lit_to, depth);
    }
    if (!any || all) from = lit_from, to = lit_to;
    from = fmaxf(fmaxf(from, lit_from), v->orthographic ? 0.0f : NEAREST);
    to = fminf(fminf(to, lit_to), v->far_z);
    if (to < from * 1.01f + 1e-3f) to = from * 1.01f + 1e-3f;
    if (v->orthographic) {
        v->scale = (float)SLICES / (to - from);
        v->offset = -from * v->scale;
    } else {
        v->scale = (float)SLICES / log2f(to / from);
        v->offset = -log2f(from) * v->scale;
    }
    for (i = 0; i <= SLICES; i++) {
        const float edge = ((float)i - v->offset) / v->scale;
        v->edges[i] = v->orthographic ? edge : exp2f(edge);
    }
    for (k = 0; k < SLICES; k++) { /* a pixel nearer than the first is in it */
        const float z0 = v->orthographic ? 1.0f : k == 0 ? 0.0f : v->edges[k];
        const float z1 = v->orthographic ? 1.0f : v->edges[k + 1];
        for (i = 0; i < TILES_X + TILES_Y; i++) {
            const int n = i < TILES_X ? i : i - TILES_X, of = i < TILES_X ? TILES_X : TILES_Y;
            const float half = i < TILES_X ? v->half_across : v->half_up;
            const float lo = ((float)n * 2.0f / (float)of - 1.0f) * half;
            const float hi = ((float)(n + 1) * 2.0f / (float)of - 1.0f) * half;
            v->sides[k][i][0] = fminf(lo * z0, lo * z1);
            v->sides[k][i][1] = fmaxf(hi * z0, hi * z1);
        }
    }
}

/* Where along the line from `from` along `way` it is within `pad` of the box of everything lit; false: nowhere. */
static bool crosses_lit(const float from[3], const float way[3], float pad, float *enters, float *leaves)
{
    const float los[3] = {lc.lo.x - pad, lc.lo.y - pad, lc.lo.z - pad};
    const float his[3] = {lc.hi.x + pad, lc.hi.y + pad, lc.hi.z + pad};
    float lo = 0.0f, hi = 1e30f;
    int k;
    for (k = 0; k < 3; k++) {
        float a, b;
        if (fabsf(way[k]) < 1e-9f) {
            if (from[k] < los[k] || from[k] > his[k]) return false;
            continue;
        }
        a = (los[k] - from[k]) / way[k];
        b = (his[k] - from[k]) / way[k];
        lo = fmaxf(lo, fminf(a, b));
        hi = fminf(hi, fmaxf(a, b));
    }
    *enters = lo;
    *leaves = hi;
    return lo <= hi;
}

/* The depths in each tile where something lit is: those at which the line through its middle is no further from the
 * box of everything lit than the tile's corner is from that line. */
static void find_spans(view_t *v)
{
    const float corner_across = v->half_across / (float)TILES_X, corner_up = v->half_up / (float)TILES_Y;
    const float corner = sqrtf(corner_across * corner_across + corner_up * corner_up); /* at a depth of 1 */
    const float deepest = fmaxf(v->edges[SLICES], NEAREST);
    const wgf_vec3_t eye = v->orthographic ? v->origin
                                           : wgf_vec3_sub(v->origin, wgf_vec3_scale(v->ahead, v->near_z));
    int i;
    for (i = 0; i < TILES; i++) {
        const float x = (((float)(i % TILES_X) + 0.5f) * 2.0f / (float)TILES_X - 1.0f) * v->half_across;
        const float y = (((float)(i / TILES_X) + 0.5f) * 2.0f / (float)TILES_Y - 1.0f) * v->half_up;
        const wgf_vec3_t aside = wgf_vec3_add(wgf_vec3_scale(v->across, x), wgf_vec3_scale(v->up, y));
        const wgf_vec3_t at = v->orthographic ? wgf_vec3_add(eye, aside) : eye;
        const wgf_vec3_t along = v->orthographic ? v->ahead : wgf_vec3_add(v->ahead, aside); /* a depth of 1 */
        const float from[3] = {at.x, at.y, at.z}, way[3] = {along.x, along.y, along.z};
        float *span = v->spans[i];
        float pad = corner * (v->orthographic ? 1.0f : deepest);
        span[0] = 1.0f, span[1] = 0.0f;
        if (!crosses_lit(from, way, pad, &span[0], &span[1])) {
            span[0] = 1.0f, span[1] = 0.0f;
            continue;
        }
        if (!v->orthographic) { /* no wider than the tile is where the line leaves the box */
            pad = corner * fminf(span[1], deepest);
            if (!crosses_lit(from, way, pad, &span[0], &span[1])) span[0] = 1.0f, span[1] = 0.0f;
        }
    }
}

/* ------------------------------------------------------- a light's reach ---- */

/* The columns, the rows, and the slices a light's reach may be seen in, each one's first and last; false: none. */
static bool reach_of(const view_t *v, const wgf_gfx_priv_layer3d_light_t *light, const float at[3], int out[3][2])
{
    const float halves[2] = {v->half_across, v->half_up};
    const int of[2] = {TILES_X, TILES_Y};
    int axis;
    for (axis = 0; axis < 2; axis++) out[axis][0] = 0, out[axis][1] = of[axis] - 1;
    out[2][0] = 0, out[2][1] = SLICES - 1;
    if (is_everywhere(light)) return true;
    if (at[2] + light->range <= 0.0f) return false; /* behind the eye, all of it */
    out[2][0] = slice_of(v, at[2] - light->range);
    out[2][1] = slice_of(v, at[2] + light->range);
    for (axis = 0; axis < 2; axis++) { /* its box's sides, at whichever depth shows them further out */
        const float z0 = v->orthographic ? 1.0f : at[2] - light->range;
        const float z1 = v->orthographic ? 1.0f : at[2] + light->range;
        const float lo = at[axis] - light->range, hi = at[axis] + light->range;
        float first, last;
        if (z0 <= 1e-4f) continue; /* the eye is in its reach */
        first = fminf(lo / z0, lo / z1) / halves[axis];
        last = fmaxf(hi / z0, hi / z1) / halves[axis];
        if (first > 1.0f || last < -1.0f) return false;
        out[axis][0] = (int)(fmaxf(first * 0.5f + 0.5f, 0.0f) * (float)of[axis]);
        out[axis][1] = (int)(fminf(last * 0.5f + 0.5f, 1.0f) * (float)of[axis]);
        if (out[axis][0] > of[axis] - 1) out[axis][0] = of[axis] - 1;
        if (out[axis][1] > of[axis] - 1) out[axis][1] = of[axis] - 1;
    }
    return true;
}

static float outside_by(float at, float lo, float hi)
{
    return at < lo ? lo - at : at > hi ? at - hi : 0.0f;
}

/* Whether a spot's cone, `way` its axis, touches the ball around `middle` of `radius`, both from the light. */
static bool cone_touches(const wgf_gfx_priv_layer3d_light_t *light, const float way[3], const float middle[3],
                         float radius)
{
    const float d2 = middle[0] * middle[0] + middle[1] * middle[1] + middle[2] * middle[2];
    const float along = middle[0] * way[0] + middle[1] * way[1] + middle[2] * way[2];
    const float aside = sqrtf(fmaxf(d2 - along * along, 0.0f));
    const float sine = sqrtf(fmaxf(1.0f - light->cos_outer * light->cos_outer, 0.0f));
    if (d2 <= radius * radius) return true;
    /* how far the middle is from the cone's side; behind its point, past the side's end, the ball is further still */
    return aside * light->cos_outer - along * sine <= radius;
}

/* Each cell that `light` reaches, with what arrives there, after the `count` hits there are. How many then; -1 when
 * memory ran out. */
static int find_hits(const view_t *v, const wgf_gfx_priv_layer3d_light_t *light, int count)
{
    const wgf_vec3_t from = wgf_vec3_sub(light->position, v->origin), d = light->direction;
    const float at[3] = {wgf_vec3_dot(from, v->across), wgf_vec3_dot(from, v->up),
                         wgf_vec3_dot(from, v->ahead) + v->near_z};
    const float way[3] = {wgf_vec3_dot(d, v->across), wgf_vec3_dot(d, v->up), wgf_vec3_dot(d, v->ahead)};
    const float bright = 0.2126f * light->radiance.x + 0.7152f * light->radiance.y + 0.0722f * light->radiance.z;
    const bool sun = light->type == WGF_LIGHT_TYPE_DIRECTIONAL, spot = light->type == WGF_LIGHT_TYPE_SPOT;
    const float reach2 = is_everywhere(light) ? 1e30f : light->range * light->range;
    const float fading = is_everywhere(light) ? 0.0f : 1.0f / reach2;
    int box[3][2], x, y, z, most;
    if (bright <= 0.0f || !reach_of(v, light, at, box)) return count;
    most = (box[0][1] - box[0][0] + 1) * (box[1][1] - box[1][0] + 1) * (box[2][1] - box[2][0] + 1);
    if (count + most > lc.hit_capacity) {
        const int wanted = (count + most) * 2;
        hit_t *grown = (hit_t *)realloc(lc.hits, (size_t)wanted * sizeof(hit_t));
        if (grown == NULL) return -1;
        lc.hits = grown;
        lc.hit_capacity = wanted;
    }
    for (z = box[2][0]; z <= box[2][1]; z++) {
        /* a pixel nearer or further than every slice is in the first or the last */
        const float z0 = z == 0 ? -1e30f : v->edges[z], z1 = z == SLICES - 1 ? 1e30f : v->edges[z + 1];
        const float dz = sun ? 0.0f : outside_by(at[2], z0, z1);
        if (dz * dz >= reach2) continue;
        for (y = box[1][0]; y <= box[1][1]; y++) {
            const float *up = v->sides[z][TILES_X + y];
            const float dy = sun ? 0.0f : outside_by(at[1], up[0], up[1]);
            if (dz * dz + dy * dy >= reach2) continue;
            for (x = box[0][0]; x <= box[0][1]; x++) {
                const int tile = y * TILES_X + x;
                const float *across = v->sides[z][x], *span = v->spans[tile];
                /* no deeper than what is lit in its tile */
                const float front = fmaxf(z0, span[0]), back = fminf(z1, span[1]);
                float d2 = 0.0f, arrives = 1.0f;
                if (front > back) continue; /* nothing lit is in it */
                if (!sun) {
                    const float dx = outside_by(at[0], across[0], across[1]), in = outside_by(at[2], front, back);
                    d2 = dx * dx + dy * dy + in * in;
                    if (d2 >= reach2) continue;
                    arrives = 1.0f - d2 * fading * d2 * fading;
                    arrives = arrives * arrives / fmaxf(d2, 0.01f);
                }
                if (spot) {
                    const float half[3] = {(across[1] - across[0]) * 0.5f, (up[1] - up[0]) * 0.5f,
                                           (back - front) * 0.5f};
                    const float middle[3] = {across[0] + half[0] - at[0], up[0] + half[1] - at[1],
                                             front + half[2] - at[2]};
                    const float radius = sqrtf(half[0] * half[0] + half[1] * half[1] + half[2] * half[2]);
                    if (!cone_touches(light, way, middle, radius)) continue;
                }
                lc.hits[count].cell = z * TILES + tile;
                lc.hits[count++].score = bright * arrives;
            }
        }
    }
    return count;
}

/* ------------------------------------------------------------ the table ---- */

/* `light` into its cell's list, strongest first, and a higher priority before any of a lower; the last is left out
 * past `most`. Those of a higher priority come first (the layer's order), and equal ones stay in order. */
static void list_light(int at, const wgf_gfx_priv_layer3d_light_t *lights, int light, float score, int most)
{
    cell_t *cell = &lc.cells[at];
    const int priority = lights[light].priority;
    int count = lc.counts[at], k = count;
    while (k > 0 && cell->scores[k - 1] < score && lights[cell->lights[k - 1]].priority <= priority) k--;
    if (k >= most) return;
    if (count < most) lc.counts[at] = (unsigned char)++count;
    memmove(&cell->lights[k + 1], &cell->lights[k], (size_t)(count - 1 - k));
    memmove(&cell->scores[k + 1], &cell->scores[k], (size_t)(count - 1 - k) * sizeof(float));
    cell->lights[k] = (unsigned char)light;
    cell->scores[k] = score;
}

/* A cell's texel: the strongest `max_shadows` of its casting lights by their slots, and the rest, 8 by 8 from the
 * strongest, each 8 in the order the shader reads them in; those past the first go into `more`, NULL for a set of no
 * more than 8. */
static void store_cell(const cell_t *cell, int count, const wgf_gfx_priv_layer3d_light_t *lights, int max_shadows,
                       uint32_t out[4], uint32_t more[4])
{
    unsigned char rest[WGF_GFX_PRIV_MAX_PIXEL_LIGHTS];
    int i, from, pass, rests = 0, casters = 0, listed = 0, special[2] = {0, 0};
    memset(out, 0, 4 * sizeof(uint32_t));
    if (more != NULL) memset(more, 0, 4 * sizeof(uint32_t));
    for (i = 0; i < count; i++) {
        const int slot = lights[cell->lights[i]].shadow_slot;
        if (slot >= 0 && casters < max_shadows) out[3] |= (uint32_t)slot << (4 * casters++);
        else rest[rests++] = cell->lights[i];
    }
    for (from = 0; from < rests; from += 8) {
        uint32_t *to = from == 0 ? out : more;
        for (pass = 0; pass < 3; pass++) { /* suns and spots, points with a highlight, points without */
            for (i = from; i < rests && i < from + 8; i++) {
                const wgf_gfx_priv_layer3d_light_t *l = &lights[rest[i]];
                if ((l->type != WGF_LIGHT_TYPE_POINT ? 0 : l->specular > 0.0f ? 1 : 2) != pass) continue;
                to[1 + (listed - from) / 4] |= (uint32_t)rest[i] << (8 * (listed % 4));
                listed++;
            }
            if (pass == 0) special[from / 8] = listed - from;
        }
    }
    out[0] = (uint32_t)listed | (uint32_t)special[0] << 5 | (uint32_t)casters << 9 | (uint32_t)special[1] << 13;
}

static float *texels_at(const table_t *table, int column, int row)
{
    return &table->texels[((size_t)row * TABLE_WIDTH + (size_t)column) * 4];
}

static void store_light(const wgf_gfx_priv_layer3d_light_t *l, float out[16])
{
    const bool sun = l->type == WGF_LIGHT_TYPE_DIRECTIONAL;
    out[0] = sun ? -l->direction.x : l->position.x;
    out[1] = sun ? -l->direction.y : l->position.y;
    out[2] = sun ? -l->direction.z : l->position.z;
    out[3] = sun ? -1.0f : l->range > 0.0f ? 1.0f / (l->range * l->range) : 0.0f;
    out[4] = l->direction.x;
    out[5] = l->direction.y;
    out[6] = l->direction.z;
    out[7] = l->type == WGF_LIGHT_TYPE_SPOT ? l->cos_inner : 2.0f;
    out[8] = l->radiance.x;
    out[9] = l->radiance.y;
    out[10] = l->radiance.z;
    out[11] = l->specular;
    out[12] = out[13] = out[14] = 0.0f;
    out[15] = l->cos_outer;
}

/* The frame's next table, with room for the sets there are; NULL out of memory. */
static table_t *next_table(void)
{
    const int rows = CELLS_ROW + lc.set_count * SET_ROWS;
    table_t *table;
    if (lc.table_count == lc.table_capacity) {
        table_t *grown = (table_t *)realloc(lc.tables, (size_t)(lc.table_capacity + 4) * sizeof(table_t));
        if (grown == NULL) return NULL;
        memset(grown + lc.table_capacity, 0, 4 * sizeof(table_t));
        lc.tables = grown;
        lc.table_capacity += 4;
    }
    table = &lc.tables[lc.table_count];
    if (rows > table->capacity) {
        float *grown = (float *)realloc(table->texels, (size_t)rows * TABLE_WIDTH * 4 * sizeof(float));
        if (grown == NULL) return NULL;
        memset(grown, 0, (size_t)rows * TABLE_WIDTH * 4 * sizeof(float));
        table->texels = grown;
        table->capacity = rows;
    }
    table->rows = rows;
    return table;
}

static void store_view(const view_t *v, const wgf_gfx_priv_layer3d_draw_t *draw, const table_t *table)
{
    const int *viewport = draw->viewport;
    float *out = texels_at(table, 0, 0);
    out[0] = (float)viewport[0];
    out[1] = (float)(wgf_render_get_height() - viewport[1] - viewport[3]); /* from the pass's bottom, as GL counts */
    out[2] = (float)TILES_X / (float)(viewport[2] > 0 ? viewport[2] : 1);
    out[3] = (float)TILES_Y / (float)(viewport[3] > 0 ? viewport[3] : 1);
    /* gl_FragCoord's z is an orthographic view's depth, 0 to 1 between its sides */
    out[4] = v->orthographic ? v->scale * v->far_z : v->scale;
    out[5] = v->offset;
    out[6] = v->orthographic ? 1.0f : 0.0f;
    out[7] = 0.0f; /* the shadows are fitted later (store_shadows) */
}

static int build(int index, const wgf_gfx_priv_layer3d_draw_t *draw, const wgf_gfx_priv_layer3d_light_t *lights)
{
    static view_t view; /* large for a stack */
    int firsts[WGF_GFX_PRIV_MAX_LAYER_LIGHTS + 1], i, k, set;
    const int count = draw->light_count;
    table_t *table;
    if (lc.set_count == 0 || !lc.any_lit) return 0;
    if (lc.cells == NULL) lc.cells = (cell_t *)malloc(CELLS * sizeof(cell_t));
    table = lc.cells != NULL ? next_table() : NULL;
    if (table == NULL) {
        wgf_log_error("wgf_layer3d_draw: out of memory for the lights of a layer lit per pixel");
        return 0;
    }
    find_axes(&view, &draw->clip_proj);
    find_slices(&view, lights, count);
    find_spans(&view);
    firsts[0] = 0;
    for (i = 0; i < count; i++) {
        firsts[i + 1] = find_hits(&view, &lights[i], firsts[i]);
        if (firsts[i + 1] < 0) {
            wgf_log_error("wgf_layer3d_draw: out of memory for the lights of a layer lit per pixel");
            return 0;
        }
    }
    store_view(&view, draw, table);
    table->draw = index;
    table->casters = 0;
    for (i = 0; i < count; i++) {
        float *out = texels_at(table, (i % (TABLE_WIDTH / 4)) * 4, LIGHTS_ROW + i / (TABLE_WIDTH / 4));
        const int slot = lights[i].shadow_slot;
        store_light(&lights[i], out);
        if (slot < 0) continue;
        memcpy(texels_at(table, (slot % 8) * 16, CASTERS_ROW + slot / 8), out, 16 * sizeof(float));
        if (slot >= table->casters) table->casters = slot + 1;
    }
    for (set = 0; set < lc.set_count; set++) {
        const set_t *s = &lc.sets[set];
        const bool many = s->max_lights > WGF_GFX_PRIV_MAX_DRAW_LIGHTS;
        /* the cells run on from one set to the next, as the shader counts them */
        float *out = texels_at(table, 0, CELLS_ROW) + (size_t)set * CELLS * 4;
        if (s->layers == 0) continue;
        memset(lc.counts, 0, sizeof(lc.counts));
        for (i = 0; i < count; i++) {
            if ((lights[i].mask & s->layers) == 0 || (lights[i].volumes & s->left_out) != 0) continue;
            for (k = firsts[i]; k < firsts[i + 1]; k++) {
                list_light(lc.hits[k].cell, lights, i, lc.hits[k].score, s->max_lights);
            }
        }
        memset(out, 0, (size_t)CELLS * (many ? 2 : 1) * 4 * sizeof(float));
        for (i = 0; i < CELLS; i++) {
            uint32_t cell[4], more[4];
            if (lc.counts[i] == 0) continue;
            store_cell(&lc.cells[i], lc.counts[i], lights, s->max_shadows, cell, many ? more : NULL);
            memcpy(out + (size_t)i * 4, cell, sizeof(cell));
            if (many) memcpy(out + ((size_t)CELLS + (size_t)i) * 4, more, sizeof(more));
        }
    }
    return ++lc.table_count;
}

/* ---------------------------------------------------- the frame's flush ---- */

/* The shadows as they were fitted, after the shadow part's flush. */
static void store_shadows(const table_t *table)
{
    const wgf_gfx_priv_shadow_binding_t *shadow = wgf_gfx_priv_layer3d_shadow_of(table->draw);
    int i, count = table->casters;
    if (shadow == NULL || !shadow->valid) return;
    if (count > shadow->count) count = shadow->count;
    for (i = 0; i < count; i++) {
        float *out = texels_at(table, (i % 8) * 16, CASTERS_ROW + i / 8), tint[4];
        wgf_gfx_priv_shadow_slot_write(&shadow->slots[i], &out[16], &out[32], tint, &out[36]);
        memcpy(&out[12], tint, 3 * sizeof(float));
        out[40] = tint[3];
        out[41] = shadow->flipped ? 1.0f : 0.0f;
        out[42] = shadow->texel;
    }
    texels_at(table, 1, 0)[3] = (float)count;
}

static void drop_image(table_t *table)
{
    if (table->image.id == SG_INVALID_ID) return;
    sg_destroy_view(table->view);
    sg_destroy_image(table->image);
    table->image.id = table->view.id = SG_INVALID_ID;
    table->image_rows = 0;
}

static void ensure_image(table_t *table)
{
    sg_image_desc image;
    sg_view_desc view;
    if (lc.sampler.id == SG_INVALID_ID) {
        sg_sampler_desc sampler;
        memset(&sampler, 0, sizeof(sampler));
        sampler.min_filter = sampler.mag_filter = SG_FILTER_NEAREST;
        sampler.wrap_u = sampler.wrap_v = SG_WRAP_CLAMP_TO_EDGE;
        sampler.label = "wgf-light-cells";
        lc.sampler = sg_make_sampler(&sampler);
    }
    if (table->rows <= table->image_rows) return;
    drop_image(table);
    memset(&image, 0, sizeof(image));
    image.width = TABLE_WIDTH;
    image.height = table->rows;
    image.pixel_format = SG_PIXELFORMAT_RGBA32UI;
    image.usage.write_transient = true;
    image.label = "wgf-light-cells";
    table->image = sg_make_image(&image);
    memset(&view, 0, sizeof(view));
    view.texture.image = table->image;
    table->view = sg_make_view(&view);
    table->image_rows = table->rows;
}

static void flush(void)
{
    int i;
    for (i = 0; i < lc.table_count; i++) {
        table_t *table = &lc.tables[i];
        sg_write_image_desc write;
        store_shadows(table);
        ensure_image(table);
        memset(&write, 0, sizeof(write));
        write.src.data.ptr = table->texels;
        write.src.bytes_per_row = TABLE_WIDTH * 4 * (int)sizeof(float);
        write.src.bytes_per_slice = write.src.bytes_per_row * table->rows;
        write.src.data.size = (size_t)write.src.bytes_per_slice;
        write.dst.image = table->image;
        write.size.width = TABLE_WIDTH;
        write.size.height = table->rows;
        write.size.num_slices = 1;
        sg_write_image_transient(&write);
    }
}

static void bind(int table, sg_bindings *bindings)
{
    bindings->views[WGF_GFX_PRIV_LIGHT_CELLS_VIEW] = lc.tables[table - 1].view;
    bindings->samplers[WGF_GFX_PRIV_LIGHT_CELLS_SAMPLER] = lc.sampler;
}

static wgf_gfx_priv_cell_shadows_t shadows(const wgf_gfx_priv_layer3d_draw_t *draw,
                                           const wgf_gfx_priv_layer3d_light_t *lights,
                                           const wgf_gfx_priv_layer3d_item_t *items, int count,
                                           const wgf_gfx_priv_shadow_binding_t *shadow)
{
    const int slots = shadow->valid ? (shadow->count < draw->shadow_count ? shadow->count : draw->shadow_count) : 0;
    bool reached = false, sun = false, local = true;
    int i, k;
    for (i = 0; i < slots; i++) {
        const wgf_gfx_priv_layer3d_light_t *l = &lights[draw->shadow_lights[i] - draw->first_light];
        const bool softer = l->shadow_filter == WGF_LIGHT_SHADOW_FILTER_SOFTER;
        for (k = 0; k < count && !reached; k++) {
            const wgf_vec3_t lo = items[k].box_lo, hi = items[k].box_hi, p = l->position;
            const float x = outside_by(p.x, lo.x, hi.x), y = outside_by(p.y, lo.y, hi.y);
            const float z = outside_by(p.z, lo.z, hi.z);
            reached = is_everywhere(l) || x * x + y * y + z * z < l->range * l->range;
        }
        sun = slots == 1 && l->type == WGF_LIGHT_TYPE_DIRECTIONAL && !softer;
        local = local && (l->type == WGF_LIGHT_TYPE_POINT || (l->type == WGF_LIGHT_TYPE_SPOT && !softer));
    }
    return !reached ? WGF_GFX_PRIV_CELL_SHADOWS_NONE
           : sun    ? WGF_GFX_PRIV_CELL_SHADOWS_SUN
           : local  ? WGF_GFX_PRIV_CELL_SHADOWS_LOCAL
                    : WGF_GFX_PRIV_CELL_SHADOWS_ANY;
}

/* ---------------------------------------------------------- the shaders ---- */

/* The functions' bodies that call the cells', by the names the shaders' texts have for what they read. */
static const char model_lit[] =
    "{return wgf_cells_lit(int(fs_params[3].y+.5),v_world_pos,n,v,n_dot_v,alpha_sq,f0,c_diff);}";
static const char custom_lit[] =
    "{float m=clamp(metallic,0.,1.);float r=clamp(roughness,.03,1.);vec3 f0=mix(vec3(.04),albedo,m);"
    "vec3 d=albedo*(1.-m);vec3 v=normalize(wgf_frame[0].xyz-wgf_world_pos);"
    "float n_v=clamp(abs(dot(normal,v)),1e-4,1.);"
    "vec3 c=wgf_frame[1].xyz*(d+f0)+wgf_cells_lit(wgf_cells_set(),wgf_world_pos,normal,v,n_v,r*r*r*r,f0,d);"
    "if(wgf_environment_intensity()>0.){vec2 ab=wgf_environment_brdf(n_v,r);"
    "c+=wgf_environment_diffuse(normal)*d+wgf_environment_specular(normal,v,r)*(f0*ab.x+ab.y);}return c;}";

/* The table's layout and the shadows, which the cells' text is preprocessed by; as text, since to print numbers would
 * link all of the C library's printing. */
#define TEXT(value) #value
#define DEFINE(name, value) "#define " name " " TEXT(value) "\n"
static const char layout[] = "\n" DEFINE("CELL_TILES_X", TILES_X) DEFINE("CELL_TILES_Y", TILES_Y)
    DEFINE("CELL_SLICES", SLICES) DEFINE("CELL_LIGHTS", LIGHTS_ROW) DEFINE("CELL_CASTERS", CASTERS_ROW)
    DEFINE("CELL_FIRST", CELLS_ROW);
static const char shadow_kinds[][24] = {"#define CELL_SHADOWS 0\n", "#define CELL_SHADOWS 1\n",
                                        "#define CELL_SHADOWS 2\n", "#define CELL_SHADOWS 3\n"};
static const char model_map[] = "#define CELL_MAP shadow_tex_shadow_smp\n";
static const char custom_map[] = "#define CELL_MAP wgf_shadow_tex_wgf_shadow_smp\n";

static bool is_name(char c)
{
    return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

/* The definition of function `name` in `text`: where it starts, its type first, where its body does, and its end.
 * False without one. */
static bool find_function(const char *text, const char *name, const char **start, const char **body, const char **end)
{
    const size_t length = strlen(name);
    const char *at = text;
    while ((at = strstr(at, name)) != NULL) {
        const char *open = at + length, *from = at;
        int depth = 1;
        if (*open != '(' || at == text || is_name(at[-1])) {
            at += length;
            continue;
        }
        for (open++; *open != '\0' && depth > 0; open++) depth += *open == '(' ? 1 : *open == ')' ? -1 : 0;
        while (*open == ' ' || *open == '\n' || *open == '\r') open++;
        if (*open != '{') { /* a call */
            at += length;
            continue;
        }
        while (from > text && from[-1] != '}' && from[-1] != ';' && from[-1] != '\n') from--;
        *start = from;
        *body = open;
        for (depth = 0; *open != '\0'; open++) {
            if (*open == '{') depth++;
            if (*open == '}' && --depth == 0) break;
        }
        if (*open == '\0') return false;
        *end = open + 1;
        return true;
    }
    return false;
}

/* [from, to) of the text that is `*length` long cut out, and `in` put in its place; the text has room. */
static void splice(char *text, size_t *length, const char *from, const char *to, const char *in)
{
    const size_t at = (size_t)(from - text), cut = (size_t)(to - from), put = strlen(in);
    memmove(text + at + put, text + at + cut, *length - at - cut + 1);
    memcpy(text + at, in, put);
    *length += put - cut;
}

/* A block that isn't read any more, cut: a large one still declared would be a uniform buffer that nothing is bound to
 * (wgf_platform_priv_shader_text). */
static void cut_block(char *text, size_t *length, const char *name)
{
    const char *at = strstr(text, name), *from = at, *to;
    while (from != NULL && from > text && from[-1] != ';' && from[-1] != '\n' && from[-1] != '}') from--;
    to = from != NULL && strncmp(from, "uniform ", 8) == 0 ? strchr(at, ';') : NULL;
    if (to != NULL) splice(text, length, from, to + 1, "");
}

static char *patch(const char *fragment, bool many)
{
    /* what reads a model's own lights; the first of each list stays, and calls the cells' */
    static const char *const model[] = {"lit_by",       "lights_full",   "lights_plain", "attenuation",
                                        "spot_factor",  "local_factor",  "sun_factor",   "shadow_factor"};
    static const char *const custom[] = {"wgf_lit",            "wgf_light",  "wgf_light_count",
                                         "wgf_light_specular", "wgf_shadow", "wgf_shadow_point"};
    const char *start, *body, *end;
    const bool is_model = find_function(fragment, "lit_by", &start, &body, &end);
    const char *const *names = is_model ? model : custom;
    const int count = is_model ? (int)(sizeof(model) / sizeof(model[0])) : (int)(sizeof(custom) / sizeof(custom[0]));
    const char *map = is_model ? "shadow_tex_shadow_smp" : "wgf_shadow_tex_wgf_shadow_smp";
    const size_t room = strlen(fragment) + sizeof(wgf_gfx_light_cells_source) + sizeof(custom_lit) +
                        sizeof(layout) + 128;
    const int kind = strstr(fragment, map) == NULL                                    ? 0
                     : !is_model                                                      ? 3
                     : find_function(fragment, "sun_factor", &start, &body, &end)     ? 1
                     : !find_function(fragment, "shadow_factor", &start, &body, &end) ? 2
                                                                                      : 3;
    char *text;
    const char *first = NULL;
    size_t length = strlen(fragment), at;
    int i;
    for (i = 0; i < count; i++) {
        if (find_function(fragment, names[i], &start, &body, &end) && (first == NULL || start < first)) first = start;
    }
    if (first == NULL) return NULL; /* it doesn't read lights */
    text = (char *)malloc(room);
    if (text == NULL) return NULL;
    memcpy(text, fragment, length + 1);
    at = (size_t)(first - fragment);
    for (i = 0; i < count; i++) {
        if (!find_function(text, names[i], &start, &body, &end)) continue;
        splice(text, &length, i == 0 ? body : start, end, i > 0 ? "" : is_model ? model_lit : custom_lit);
    }
    if (is_model) {
        /* both are declared before the functions, so the cells' text goes where it did less what was cut */
        const size_t before = length;
        cut_block(text, &length, "fs_lights[");
        cut_block(text, &length, "fs_shadows[");
        at -= before - length;
    }
    splice(text, &length, text + at, text + at, (const char *)wgf_gfx_light_cells_source);
    if (!is_model) splice(text, &length, text + at, text + at, "#define CELL_CUSTOM\n");
    if (many) splice(text, &length, text + at, text + at, "#define CELL_MANY\n");
    splice(text, &length, text + at, text + at, is_model ? model_map : custom_map);
    splice(text, &length, text + at, text + at, shadow_kinds[kind]);
    splice(text, &length, text + at, text + at, layout);
    return text;
}

static void describe(sg_shader_desc *desc)
{
    sg_shader_texture_view *view = &desc->views[WGF_GFX_PRIV_LIGHT_CELLS_VIEW].texture;
    sg_shader_texture_sampler_pair *both;
    int pair = 0;
    desc->samplers[WGF_GFX_PRIV_LIGHT_CELLS_SAMPLER].stage = SG_SHADERSTAGE_FRAGMENT;
    desc->samplers[WGF_GFX_PRIV_LIGHT_CELLS_SAMPLER].sampler_type = SG_SAMPLERTYPE_NONFILTERING;
    while (pair < SG_MAX_TEXTURE_SAMPLER_PAIRS && desc->texture_sampler_pairs[pair].stage != SG_SHADERSTAGE_NONE) {
        pair++;
    }
    if (pair == SG_MAX_TEXTURE_SAMPLER_PAIRS) return;
    view->stage = SG_SHADERSTAGE_FRAGMENT;
    view->image_type = SG_IMAGETYPE_2D;
    view->sample_type = SG_IMAGESAMPLETYPE_UINT;
    both = &desc->texture_sampler_pairs[pair];
    both->stage = SG_SHADERSTAGE_FRAGMENT;
    both->view_slot = WGF_GFX_PRIV_LIGHT_CELLS_VIEW;
    both->sampler_slot = WGF_GFX_PRIV_LIGHT_CELLS_SAMPLER;
    both->glsl_name = "wgf_cells";
}

static bool twin(sg_pipeline *pipeline, const sg_shader_desc **desc, bool now, bool *reads)
{
    sg_pipeline_desc own = sg_query_pipeline_desc(*pipeline);
    wgf_gfx_priv_twin_t *shader = wgf_gfx_priv_twin_of(WGF_GFX_PRIV_TWIN_SHADER, lc.shaders, &lc.shader_count,
                                                       WGF_GFX_PRIV_SHADER_POOL_SIZE, own.shader.id);
    wgf_gfx_priv_twin_t *made;
    patched_t *patched;
    *reads = false;
    if (shader == NULL) return false;
    if (lc.patched[shader - lc.shaders] == NULL) {
        lc.patched[shader - lc.shaders] = (patched_t *)calloc(1, sizeof(patched_t));
    }
    patched = lc.patched[shader - lc.shaders];
    if (patched == NULL) return false;
    if (patched->plain != own.shader.id) {
        free(patched->text);
        patched->text = (*desc)->fragment_func.source != NULL ? patch((*desc)->fragment_func.source, false) : NULL;
        patched->plain = own.shader.id;
        patched->desc = **desc;
        patched->desc.fragment_func.source = patched->text;
        patched->desc.label = "wgf-light-cells";
        describe(&patched->desc);
    }
    if (patched->text == NULL) return true; /* as it is */
    *reads = true;
    if (shader->twin == SG_INVALID_ID) {
        if (!now && !wgf_gfx_priv_shader_warm(patched->desc.vertex_func.source, patched->text)) return false;
        shader->twin = sg_make_shader(&patched->desc).id;
    }
    made = wgf_gfx_priv_twin_of(WGF_GFX_PRIV_TWIN_PIPELINE, lc.pipelines, &lc.pipeline_count,
                                WGF_GFX_PRIV_PIPELINE_POOL_SIZE, pipeline->id);
    if (shader->twin == SG_INVALID_ID || made == NULL) return false;
    if (made->twin == SG_INVALID_ID) {
        own.shader.id = shader->twin;
        own.label = "wgf-light-cells";
        made->twin = sg_make_pipeline(&own).id;
    }
    pipeline->id = made->twin;
    *desc = &patched->desc;
    return sg_query_pipeline_state(*pipeline) == SG_RESOURCESTATE_VALID;
}

/* ------------------------------------------------------------- the part ---- */

static void end_frame(void)
{
    lc.table_count = 0;
}

static void stop(void)
{
    int i;
    for (i = 0; i < lc.table_capacity; i++) {
        drop_image(&lc.tables[i]);
        free(lc.tables[i].texels);
    }
    free(lc.tables);
    free(lc.cells);
    free(lc.hits);
    if (lc.sampler.id != SG_INVALID_ID) sg_destroy_sampler(lc.sampler);
    wgf_gfx_priv_twins_destroy(WGF_GFX_PRIV_TWIN_PIPELINE, lc.pipelines, lc.pipeline_count);
    wgf_gfx_priv_twins_destroy(WGF_GFX_PRIV_TWIN_SHADER, lc.shaders, lc.shader_count);
    for (i = 0; i < WGF_GFX_PRIV_SHADER_POOL_SIZE; i++) {
        if (lc.patched[i] == NULL) continue;
        free(lc.patched[i]->text);
        free(lc.patched[i]);
    }
    memset(&lc, 0, sizeof(lc));
    wgf_gfx_priv_light_cells = NULL;
}

static wgf_core_priv_part_t part = {.name = "light cells",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_LIGHT_CELLS,
                                    .flush = flush,
                                    .end_frame = end_frame,
                                    .stop = stop};

static const wgf_gfx_priv_light_cells_hooks_t hooks = {begin, set_for,  lit,  build, shadows,
                                                       patch, describe, twin, bind};

static wgf_gfx_priv_layer3d_t *layer_of_at(wgf_actor_t layer, const char *caller)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(layer, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_LAYER3D ? &actor_ptr->as.layer3d : NULL;
}
#define layer_of(...) layer_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

bool wgf_layer3d_set_lighting(wgf_actor_t layer, wgf_layer3d_lighting_t lighting)
{
    wgf_gfx_priv_layer3d_t *layer_ptr = layer_of(layer);
    if (layer_ptr == NULL || (int)lighting < WGF_LAYER3D_LIGHTING_PER_MODEL ||
        lighting > WGF_LAYER3D_LIGHTING_PER_PIXEL) {
        return false;
    }
    layer_ptr->lighting = (int)lighting;
    if (lighting == WGF_LAYER3D_LIGHTING_PER_PIXEL) {
        wgf_core_priv_part_install(&part);
        wgf_gfx_priv_light_cells = &hooks;
    }
    return true;
}

wgf_layer3d_lighting_t wgf_layer3d_get_lighting(wgf_actor_t layer)
{
    const wgf_gfx_priv_layer3d_t *layer_ptr = layer_of(layer);
    return layer_ptr != NULL ? (wgf_layer3d_lighting_t)layer_ptr->lighting : WGF_LAYER3D_LIGHTING_PER_MODEL;
}
