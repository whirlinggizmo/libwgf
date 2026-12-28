#include "wgf_layer3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "decal/wgf_gfx_decal3d_priv.h"
#include "layer/wgf_gfx_layer3d_draw_priv.h"
#include "material/wgf_gfx_material_priv.h"
#include "mesh/wgf_gfx_mesh_priv.h"
#include "mesh/wgf_gfx_mesh_record_priv.h"
#include "wgf_core_part_priv.h"

/* the shader's sources and reflection for the build's backend; a headless build's dummy
   backend accepts the GL one, which it only checks the layout of */
#if defined(SOKOL_DUMMY_BACKEND) && !defined(SOKOL_GLCORE)
#define SOKOL_GLCORE
#endif
#include "shaders/wgf_gfx_decal_simple.glsl.h"

/* A layer's decals at SIMPLE (wgf_layer3d_set_decal_mode), for a GPU that can't afford FULL's: each decal's piece
 * of the surfaces in its box, their triangles cut by its six sides, is made once and retained, until the decal or
 * what it is on moves. The pieces are drawn over the layer's opaque parts in one draw, which multiplies what is
 * there (wgf_gfx_decal_simple.glsl), and those with a light of their own in another, which adds it. So it costs
 * the pixels a decal covers, and no light, and a model it is on is drawn as if there weren't any.
 *
 * A skinned model isn't cut: its triangles aren't where they are drawn. A part of its own, which
 * wgf_layer3d_set_decal_mode installs, so an application that doesn't call that doesn't link it. */

#define MOST_CORNERS 9 /* a triangle cut by six sides has at most */

typedef struct corner_t {
    wgf_vec3_t at, inside; /* in the layer, and in the decal's box */
} corner_t;

/* A corner of a piece as it is retained. */
typedef struct piece_t {
    float at[3], inside[3], facing;
} piece_t;

/* A decal's piece. */
struct wgf_gfx_priv_decal_cut_t {
    uint64_t key; /* of what it was cut from: the decal's box, and each part's mesh and place */
    piece_t *corners;
    int count, capacity;
};

typedef struct vertex_t {
    float at[3], inside[4], color[4];
} vertex_t;

typedef struct batch_t {
    int first, stains, lights; /* its vertices: the stains', then the lights' */
} batch_t;

static struct {
    vertex_t *vertices;
    int count, capacity;
    batch_t *batches; /* a layer's draw's each */
    int batch_count, batch_capacity;
    sg_buffer buffer;
    int buffer_capacity;
    sg_shader shaders[2];
    sg_pipeline pipelines[2]; /* the stains', the lights' */
    int cuts, last_cuts;
} sx;

static bool reserve(void **items, int *capacity, int needed, size_t size)
{
    int next = *capacity > 0 ? *capacity : 64;
    void *grown;
    if (needed <= *capacity) return true;
    while (next < needed) next *= 2;
    grown = realloc(*items, size * (size_t)next);
    if (grown == NULL) return false;
    *items = grown;
    *capacity = next;
    return true;
}

/* ------------------------------------------------------------- the cutting ---- */

static float axis_of(wgf_vec3_t v, int axis)
{
    return axis == 0 ? v.x : axis == 1 ? v.y : v.z;
}

/* What of the polygon `in` is within one side of the box, where `axis` times `side` is at most 0.5. */
static int cut_side(const corner_t *in, int count, corner_t *out, int axis, float side)
{
    int made = 0, i;
    for (i = 0; i < count; i++) {
        const corner_t *a = &in[i], *b = &in[(i + 1) % count];
        const float da = 0.5f - side * axis_of(a->inside, axis), db = 0.5f - side * axis_of(b->inside, axis);
        if (da >= 0.0f && made < MOST_CORNERS) out[made++] = *a;
        if ((da >= 0.0f) != (db >= 0.0f) && made < MOST_CORNERS) {
            const float t = da / (da - db);
            out[made].at = wgf_vec3_add(a->at, wgf_vec3_scale(wgf_vec3_sub(b->at, a->at), t));
            out[made].inside = wgf_vec3_add(a->inside, wgf_vec3_scale(wgf_vec3_sub(b->inside, a->inside), t));
            made++;
        }
    }
    return made;
}

static wgf_vec3_t into_box(const float rows[3][4], wgf_vec3_t p)
{
    return wgf_vec3_make(rows[0][0] * p.x + rows[0][1] * p.y + rows[0][2] * p.z + rows[0][3],
                         rows[1][0] * p.x + rows[1][1] * p.y + rows[1][2] * p.z + rows[1][3],
                         rows[2][0] * p.x + rows[2][1] * p.y + rows[2][2] * p.z + rows[2][3]);
}

static float faded(float x, float from, float to)
{
    const float t = x <= from ? 0.0f : x >= to ? 1.0f : (x - from) / (to - from);
    return t * t * (3.0f - 2.0f * t);
}

/* `item`'s triangles in the decal's box, cut by it, onto the end of `cut`. */
static void cut_item(struct wgf_gfx_priv_decal_cut_t *cut, const float rows[3][4],
                     const wgf_gfx_priv_layer3d_item_t *item)
{
    const wgf_vec3_t up = wgf_vec3_normalize(wgf_vec3_make(rows[1][0], rows[1][1], rows[1][2]));
    const float *vertices;
    const uint32_t *indices;
    int vertex_count, index_count, i, k;
    if (!wgf_gfx_priv_mesh_get_triangles(item->mesh, item->primitive, &vertices, &vertex_count, &indices,
                                         &index_count)) {
        return;
    }
    for (i = 0; i + 2 < index_count; i += 3) {
        corner_t polygon[2][MOST_CORNERS + 1];
        wgf_vec3_t normal;
        float facing;
        int count = 3, from = 0, axis, corner;
        bool apart = false;
        for (k = 0; k < 3; k++) {
            const float *v = vertices + (size_t)indices[i + k] * WGF_GFX_PRIV_MESH_VERTEX_FLOATS;
            polygon[0][k].at = wgf_mat4_transform_point(item->world, wgf_vec3_make(v[0], v[1], v[2]));
            polygon[0][k].inside = into_box(rows, polygon[0][k].at);
        }
        for (axis = 0; axis < 3 && !apart; axis++) { /* most are wholly past one side */
            const float a = axis_of(polygon[0][0].inside, axis), b = axis_of(polygon[0][1].inside, axis);
            const float c = axis_of(polygon[0][2].inside, axis);
            apart = (a > 0.5f && b > 0.5f && c > 0.5f) || (a < -0.5f && b < -0.5f && c < -0.5f);
        }
        if (apart) continue;
        normal = wgf_vec3_cross(wgf_vec3_sub(polygon[0][1].at, polygon[0][0].at),
                                wgf_vec3_sub(polygon[0][2].at, polygon[0][0].at));
        normal = wgf_vec3_scale(wgf_vec3_normalize(normal), item->mirrored ? -1.0f : 1.0f);
        facing = faded(wgf_vec3_dot(normal, up), 0.1f, 0.45f); /* as FULL's */
        if (facing <= 0.0f) continue;
        for (axis = 0; axis < 6 && count >= 3; axis++) {
            count = cut_side(polygon[from], count, polygon[1 - from], axis / 2, axis % 2 == 0 ? 1.0f : -1.0f);
            from = 1 - from;
        }
        if (count < 3 ||
            !reserve((void **)&cut->corners, &cut->capacity, cut->count + 3 * (count - 2), sizeof(piece_t))) {
            continue;
        }
        for (corner = 1; corner + 1 < count; corner++) { /* a fan */
            for (k = 0; k < 3; k++) {
                const corner_t *c = &polygon[from][k == 0 ? 0 : corner + k - 1];
                piece_t *p = &cut->corners[cut->count++];
                p->at[0] = c->at.x, p->at[1] = c->at.y, p->at[2] = c->at.z;
                p->inside[0] = c->inside.x, p->inside[1] = c->inside.y, p->inside[2] = c->inside.z;
                p->facing = facing;
            }
        }
    }
}

static uint64_t hashed(uint64_t h, const void *data, size_t size)
{
    const unsigned char *bytes = (const unsigned char *)data;
    size_t i;
    for (i = 0; i < size; i++) h = (h ^ bytes[i]) * 1099511628211ULL;
    return h;
}

/* Whether the decal is laid on the item: a lit part it reaches, on a layer of its mask, that isn't skinned. */
static bool reaches(const wgf_gfx_priv_decal_record_t *decal, const wgf_gfx_priv_layer3d_item_t *item)
{
    return item->receives_decals && (decal->mask & item->decal_layer) != 0 && item->box_lo.x <= decal->hi.x &&
           item->box_hi.x >= decal->lo.x && item->box_lo.y <= decal->hi.y && item->box_hi.y >= decal->lo.y &&
           item->box_lo.z <= decal->hi.z && item->box_hi.z >= decal->lo.z;
}

/* The decal's piece, cut again where it or what it reaches isn't as it was. */
static const struct wgf_gfx_priv_decal_cut_t *piece_of(const wgf_gfx_priv_decal_record_t *decal,
                                                       const wgf_gfx_priv_layer3d_item_t *items, int count)
{
    struct wgf_gfx_priv_decal_cut_t *cut = *decal->cut;
    uint64_t key = hashed(1469598103934665603ULL, decal->rows, sizeof(decal->rows));
    int i;
    for (i = 0; i < count; i++) {
        const wgf_gfx_priv_mesh_record_t *mesh;
        if (!reaches(decal, &items[i])) continue;
        mesh = wgf_gfx_priv_mesh_record(items[i].mesh);
        if (mesh == NULL || items[i].primitive >= mesh->primitive_count) continue;
        key = hashed(key, &items[i].mesh, sizeof(items[i].mesh));
        key = hashed(key, &items[i].primitive, sizeof(items[i].primitive));
        key = hashed(key, &mesh->primitives[items[i].primitive].written, sizeof(unsigned));
        key = hashed(key, items[i].world.m, sizeof(items[i].world.m));
    }
    if (cut != NULL && cut->key == key) return cut;
    if (cut == NULL) {
        cut = (struct wgf_gfx_priv_decal_cut_t *)calloc(1, sizeof(*cut));
        if (cut == NULL) return NULL;
        *decal->cut = cut;
    }
    cut->key = key;
    cut->count = 0;
    for (i = 0; i < count; i++) {
        if (reaches(decal, &items[i])) cut_item(cut, decal->rows, &items[i]);
    }
    sx.cuts++;
    return cut;
}

/* ------------------------------------------------------- the layer's hooks ---- */

static bool write_piece(const struct wgf_gfx_priv_decal_cut_t *cut, const wgf_gfx_priv_decal_record_t *decal,
                        const float color[4])
{
    int i;
    if (!reserve((void **)&sx.vertices, &sx.capacity, sx.count + cut->count, sizeof(vertex_t))) return false;
    for (i = 0; i < cut->count; i++) {
        vertex_t *v = &sx.vertices[sx.count++];
        memcpy(v->at, cut->corners[i].at, sizeof(v->at));
        memcpy(v->inside, cut->corners[i].inside, sizeof(cut->corners[i].inside));
        v->inside[3] = decal->info[0];
        v->color[0] = color[0];
        v->color[1] = color[1];
        v->color[2] = color[2];
        v->color[3] = color[3] * cut->corners[i].facing;
    }
    return true;
}

static int cut_all(const wgf_gfx_priv_decal_record_t *decals, int decal_count, const wgf_gfx_priv_layer3d_item_t *items,
                   int item_count)
{
    batch_t *batch;
    int pass, i;
    if (decal_count == 0 ||
        !reserve((void **)&sx.batches, &sx.batch_capacity, sx.batch_count + 1, sizeof(batch_t))) {
        return -1;
    }
    batch = &sx.batches[sx.batch_count];
    batch->first = sx.count;
    batch->stains = 0;
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < decal_count; i++) {
            const wgf_gfx_priv_decal_record_t *d = &decals[i];
            const bool light = d->glow[0] > 0.0f || d->glow[1] > 0.0f || d->glow[2] > 0.0f;
            const struct wgf_gfx_priv_decal_cut_t *cut;
            float color[4];
            if (pass == 1 && !light) continue;
            cut = piece_of(d, items, item_count);
            if (cut == NULL || cut->count == 0) continue;
            color[0] = pass == 0 ? d->shown[0] : d->glow[0] * d->tint[0];
            color[1] = pass == 0 ? d->shown[1] : d->glow[1] * d->tint[1];
            color[2] = pass == 0 ? d->shown[2] : d->glow[2] * d->tint[2];
            color[3] = d->tint[3];
            (void)write_piece(cut, d, color);
        }
        if (pass == 0) batch->stains = sx.count - batch->first;
    }
    batch->lights = sx.count - batch->first - batch->stains;
    return sx.batch_count++;
}

static sg_pipeline pipeline_of(int pass)
{
    if (sx.pipelines[pass].id == SG_INVALID_ID) {
        sg_backend backend = sg_query_backend();
        sg_pipeline_desc desc;
        if (backend == SG_BACKEND_DUMMY) backend = SG_BACKEND_GLCORE;
        sx.shaders[pass] =
            sg_make_shader(pass == 0 ? decal_stain_shader_desc(backend) : decal_light_shader_desc(backend));
        memset(&desc, 0, sizeof(desc));
        desc.shader = sx.shaders[pass];
        desc.layout.attrs[ATTR_decal_stain_position].format = SG_VERTEXFORMAT_FLOAT3;
        desc.layout.attrs[ATTR_decal_stain_inside].format = SG_VERTEXFORMAT_FLOAT4;
        desc.layout.attrs[ATTR_decal_stain_color].format = SG_VERTEXFORMAT_FLOAT4;
        desc.cull_mode = SG_CULLMODE_NONE;
        desc.depth.compare = SG_COMPAREFUNC_LESS_EQUAL;
        desc.depth.bias = -2.0f; /* over the surface it is cut from, whatever its rounding */
        desc.depth.bias_slope_scale = -2.0f;
        desc.colors[0].write_mask = SG_COLORMASK_RGB; /* how bright the surface is stays (wgf_gfx_look.glsl) */
        desc.colors[0].blend.enabled = true;
        desc.colors[0].blend.src_factor_rgb = pass == 0 ? SG_BLENDFACTOR_DST_COLOR : SG_BLENDFACTOR_ONE;
        desc.colors[0].blend.dst_factor_rgb = pass == 0 ? SG_BLENDFACTOR_SRC_COLOR : SG_BLENDFACTOR_ONE;
        desc.label = "wgf-decal-simple";
        sx.pipelines[pass] = sg_make_pipeline(&desc);
    }
    return sx.pipelines[pass];
}

static void draw_batch(int index, const float clip_proj[16])
{
    simple_params_t params;
    const batch_t *batch;
    int pass;
    if (index < 0 || index >= sx.batch_count || sx.buffer.id == SG_INVALID_ID) return;
    batch = &sx.batches[index];
    memcpy(params.view_proj, clip_proj, sizeof(params.view_proj));
    for (pass = 0; pass < 2; pass++) {
        const int first = pass == 0 ? batch->first : batch->first + batch->stains;
        const int count = pass == 0 ? batch->stains : batch->lights;
        sg_bindings bindings;
        if (count == 0) continue;
        memset(&bindings, 0, sizeof(bindings));
        bindings.vertex_buffers[0] = sx.buffer;
        if (!wgf_gfx_priv_decal_bind(&bindings.views[VIEW_picture_tex], &bindings.samplers[SMP_picture_smp])) return;
        wgf_gfx_priv_fog_apply_pipeline(pipeline_of(pass),
                                        pass == 0 ? decal_stain_shader_desc : decal_light_shader_desc,
                                        pass == 0 ? WGF_GFX_PRIV_FOG_TO_HALF : WGF_GFX_PRIV_FOG_TO_NOTHING);
        sg_apply_bindings(&bindings);
        sg_apply_uniforms(UB_simple_params, &SG_RANGE(params));
        sg_draw(first, count, 1);
    }
}

static void free_cut(struct wgf_gfx_priv_decal_cut_t *cut)
{
    if (cut != NULL) free(cut->corners);
    free(cut);
}

static const wgf_gfx_priv_decal_simple_t simple = {cut_all, draw_batch};

/* --------------------------------------------------------------- the part ---- */

static void flush(void)
{
    sg_write_buffer_desc write;
    if (sx.count == 0) return;
    if (sx.count > sx.buffer_capacity) {
        sg_buffer_desc desc;
        if (sx.buffer.id != SG_INVALID_ID) sg_destroy_buffer(sx.buffer);
        memset(&desc, 0, sizeof(desc));
        desc.size = sizeof(vertex_t) * (size_t)sx.capacity;
        desc.usage.vertex_buffer = true;
        desc.usage.write_transient = true;
        desc.label = "wgf-decals-simple";
        sx.buffer = sg_make_buffer(&desc);
        sx.buffer_capacity = sx.capacity;
    }
    memset(&write, 0, sizeof(write));
    write.src.data.ptr = sx.vertices;
    write.src.data.size = sizeof(vertex_t) * (size_t)sx.count;
    write.dst.buffer = sx.buffer;
    sg_write_buffer_transient(&write);
}

static void end_frame(void)
{
    sx.last_cuts = sx.cuts;
    sx.count = sx.batch_count = sx.cuts = 0;
}

static void stop(void)
{
    int pass;
    if (sx.buffer.id != SG_INVALID_ID) sg_destroy_buffer(sx.buffer); /* sokol_gfx is still up */
    for (pass = 0; pass < 2; pass++) {
        if (sx.pipelines[pass].id == SG_INVALID_ID) continue;
        sg_destroy_pipeline(sx.pipelines[pass]);
        sg_destroy_shader(sx.shaders[pass]);
    }
    wgf_gfx_priv_set_decal_simple(NULL);
    free(sx.vertices);
    free(sx.batches);
    memset(&sx, 0, sizeof(sx));
}

static wgf_core_priv_part_t part = {.name = "simple decals",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_SIMPLE_DECALS,
                                    .flush = flush,
                                    .end_frame = end_frame,
                                    .stop = stop};

int wgf_gfx_priv_decal3d_get_cuts(void)
{
    return sx.last_cuts;
}

/* ------------------------------------------------------------ public API ---- */

static wgf_gfx_priv_layer3d_t *layer_of_at(wgf_actor_t layer, const char *caller)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(layer, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_LAYER3D ? &actor_ptr->as.layer3d : NULL;
}
#define layer_of(...) layer_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

bool wgf_layer3d_set_decal_mode(wgf_actor_t layer, wgf_decal_mode_t mode)
{
    wgf_gfx_priv_layer3d_t *layer_ptr = layer_of(layer);
    if (layer_ptr == NULL || (int)mode < WGF_DECAL_MODE_NONE || mode > WGF_DECAL_MODE_FULL) return false;
    layer_ptr->decal_mode = (int)mode;
    if (mode == WGF_DECAL_MODE_SIMPLE) {
        wgf_core_priv_part_install(&part);
        wgf_gfx_priv_set_decal_simple(&simple);
        wgf_gfx_priv_decal_free_cut = free_cut;
    }
    return true;
}

wgf_decal_mode_t wgf_layer3d_get_decal_mode(wgf_actor_t layer)
{
    const wgf_gfx_priv_layer3d_t *layer_ptr = layer_of(layer);
    return layer_ptr != NULL ? (wgf_decal_mode_t)layer_ptr->decal_mode : WGF_DECAL_MODE_NONE;
}
