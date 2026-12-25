#include "layer/wgf_gfx_outline_priv.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "material/wgf_gfx_material_priv.h"
#include "mesh/wgf_gfx_mesh_priv.h"
#include "mesh/wgf_gfx_mesh_record_priv.h"
#include "texture/wgf_gfx_texture_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_log.h"
#include "wgf_model.h"
#include "wgf_platform_priv.h"
#include "wgf_render.h"

/* the shader's sources and reflection for the build's backend; a headless build's dummy
   backend accepts the GL one, which it only checks the layout of */
#if defined(SOKOL_DUMMY_BACKEND) && !defined(SOKOL_GLCORE)
#define SOKOL_GLCORE
#endif
#include "shaders/wgf_gfx_outline.glsl.h"

/* Outlines: a layer's outlined models drawn again once its opaque parts are, before its see-through ones. Two
 * bits of the stencil say where the models are, so that a line is drawn outside them alone, and each pixel of
 * one once, however its triangles overlap. Where none of a layer's has a fill:
 *
 *   1  every outlined model, hidden or not                                marks DONE
 *   2  each grown by its line's width, tested as it is outlined (behind   marks DONE, in the line's color
 *      what is there, or before it), where nothing is marked
 *   3  the marks taken off
 *
 * With a fill, 1 is in three, since a fill is drawn where its model is hidden, or seen, alone:
 *
 *   1a every outlined model where it is in plain view                     marks SEEN
 *   1b those outlined where hidden, where they are, and not SEEN          marks DONE, in the fill's color
 *   1c those outlined in plain view, where they are, and SEEN             marks DONE, in the fill's color
 *
 * A layer's priorities are drawn one after another like this, the highest first, the marks taken off after the
 * last: a model is outlined over those of a lower one, not marked yet, and not over those of a higher.
 *
 * So a model isn't hidden by its own body, or by another outlined one in front of it, of its priority or more.
 * A model is grown along its normals, smoothed over each place in its mesh (smooth_normals): at a hard edge
 * its faces' own would part, and the line with them. */

#define SEEN 0x40 /* the stencil's bits: a trail has 0x80, and a document's clip masks count from 1 (ui/) */
#define DONE 0x20
#define MARGIN 0.05f /* how far behind something a model is hidden: a share of its box's largest side */

enum { KIND_SKINNED = 1, KIND_TESTED = 2, KINDS = 4 };
enum { STEP_ALL, STEP_SEEN, STEP_HIDDEN, STEP_HIDDEN_FILL, STEP_VISIBLE_FILL, STEP_VISIBLE_LINE, STEPS };
enum { SLOT_POSITIONS, SLOT_NORMALS, SLOT_SKIN, SLOT_ATTRIBUTES };

/* An outlined model's in the frame: its settings as they were, and the box around its parts. */
typedef struct entry_t {
    const wgf_gfx_priv_actor_t *owner;
    struct wgf_gfx_priv_outline_t settings;
    wgf_vec3_t lo, hi;
} entry_t;

static struct {
    entry_t *entries;
    int count, capacity;
    bool ready;
    sg_shader shaders[KINDS], clear_shader;
    sg_pipeline pipelines[KINDS][STEPS], clear;
    int draw_calls, last_draw_calls;
} ox;

/* ------------------------------------------------------------ the normals ---- */

/* `p`'s normals, each place of the mesh's one, the mean of its triangles' by their areas: made the first time
 * it is outlined, and again as its vertices change. False where the GPU doesn't accept them. */
static bool smooth_normals(wgf_gfx_priv_mesh_record_primitive_t *p)
{
    const int count = p->vertex_count;
    int size = 16, i, k;
    int *slots, *place;
    float *normals;
    sg_buffer_desc desc;
    if (p->smooth_normal_buffer.id != SG_INVALID_ID && p->smoothed == p->written) return true;
    while (size < count * 2) size *= 2;
    slots = (int *)malloc(sizeof(int) * (size_t)size);
    place = (int *)malloc(sizeof(int) * (size_t)(count + 1));
    normals = (float *)calloc((size_t)count * 3 + 1, sizeof(float));
    if (slots == NULL || place == NULL || normals == NULL) {
        free(slots);
        free(place);
        free(normals);
        return false;
    }
    for (i = 0; i < size; i++) slots[i] = -1;
    for (i = 0; i < count; i++) { /* each vertex's first with its place */
        const float *at = p->vertices + (size_t)i * WGF_GFX_PRIV_MESH_VERTEX_FLOATS;
        uint32_t bits[3], hash = 2166136261u, slot;
        memcpy(bits, at, sizeof(bits));
        for (k = 0; k < 3; k++) hash = (hash ^ bits[k]) * 16777619u;
        slot = (hash ^ hash >> 15) & (uint32_t)(size - 1);
        while (slots[slot] >= 0 &&
               memcmp(p->vertices + (size_t)slots[slot] * WGF_GFX_PRIV_MESH_VERTEX_FLOATS, at, sizeof(bits)) != 0) {
            slot = (slot + 1) & (uint32_t)(size - 1);
        }
        if (slots[slot] < 0) slots[slot] = i;
        place[i] = slots[slot];
    }
    for (i = 0; i + 2 < p->index_count; i += 3) {
        const float *v[3];
        wgf_vec3_t a, b, n;
        for (k = 0; k < 3; k++) v[k] = p->vertices + (size_t)p->indices[i + k] * WGF_GFX_PRIV_MESH_VERTEX_FLOATS;
        a = wgf_vec3_make(v[1][0] - v[0][0], v[1][1] - v[0][1], v[1][2] - v[0][2]);
        b = wgf_vec3_make(v[2][0] - v[0][0], v[2][1] - v[0][1], v[2][2] - v[0][2]);
        n = wgf_vec3_cross(a, b);
        for (k = 0; k < 3; k++) {
            float *sum = normals + (size_t)place[p->indices[i + k]] * 3;
            sum[0] += n.x, sum[1] += n.y, sum[2] += n.z;
        }
    }
    for (i = 0; i < count; i++) { /* a place is before the vertices that share it, so its sum is unit by then */
        float *n = normals + (size_t)i * 3;
        if (place[i] == i) {
            const wgf_vec3_t unit = wgf_vec3_normalize(wgf_vec3_make(n[0], n[1], n[2]));
            n[0] = unit.x, n[1] = unit.y, n[2] = unit.z;
        } else {
            memcpy(n, normals + (size_t)place[i] * 3, sizeof(float) * 3);
        }
    }
    if (p->smooth_normal_buffer.id != SG_INVALID_ID) sg_destroy_buffer(p->smooth_normal_buffer);
    memset(&desc, 0, sizeof(desc));
    desc.usage.vertex_buffer = true;
    desc.data.ptr = normals;
    desc.data.size = sizeof(float) * 3 * (size_t)count;
    desc.label = "wgf-outline-normals";
    p->smooth_normal_buffer = sg_make_buffer(&desc);
    p->smoothed = p->written;
    free(slots);
    free(place);
    free(normals);
    return sg_query_buffer_state(p->smooth_normal_buffer) == SG_RESOURCESTATE_VALID;
}

static wgf_gfx_priv_mesh_record_primitive_t *primitive_of(const wgf_gfx_priv_layer3d_item_t *item)
{
    wgf_gfx_priv_mesh_record_t *mesh = wgf_gfx_priv_mesh_record(item->mesh);
    return mesh != NULL && item->primitive < mesh->primitive_count ? &mesh->primitives[item->primitive] : NULL;
}

/* ----------------------------------------------------------- the pipelines ---- */

static sg_backend shader_backend(void)
{
    const sg_backend backend = sg_query_backend();
    return backend == SG_BACKEND_DUMMY ? SG_BACKEND_GLCORE : backend;
}

/* A step's: tested where the model is in plain view, where it is hidden, or not at all, marking `mark` where
 * the marks there are less than it (or wherever it is), and drawing its color or not. */
static sg_pipeline make_pipeline(sg_shader shader, int kind, int step)
{
    const bool hidden = step == STEP_HIDDEN || step == STEP_HIDDEN_FILL, first = step == STEP_ALL || step == STEP_SEEN;
    const uint8_t mark = step == STEP_SEEN ? SEEN : step == STEP_VISIBLE_FILL ? SEEN | DONE : DONE;
    sg_pipeline_desc desc;
    memset(&desc, 0, sizeof(desc));
    desc.shader = shader;
    desc.layout.buffers[SLOT_POSITIONS].stride = (int)sizeof(float) * 3;
    desc.layout.buffers[SLOT_NORMALS].stride = (int)sizeof(float) * 3;
    desc.layout.attrs[ATTR_outline_position].format = SG_VERTEXFORMAT_FLOAT3;
    desc.layout.attrs[ATTR_outline_position].buffer_index = SLOT_POSITIONS;
    desc.layout.attrs[ATTR_outline_normal].format = SG_VERTEXFORMAT_FLOAT3;
    desc.layout.attrs[ATTR_outline_normal].buffer_index = SLOT_NORMALS;
    if (kind & KIND_TESTED) { /* both tested programs' texture coordinates are after the normal */
        desc.layout.buffers[SLOT_ATTRIBUTES].stride = (int)sizeof(float) * WGF_GFX_PRIV_MESH_ATTRIBUTE_FLOATS;
        desc.layout.attrs[ATTR_outline_test_texcoord0].format = SG_VERTEXFORMAT_FLOAT2;
        desc.layout.attrs[ATTR_outline_test_texcoord0].buffer_index = SLOT_ATTRIBUTES;
        desc.layout.attrs[ATTR_outline_test_texcoord0].offset = (int)sizeof(float) * 3;
    }
    if (kind & KIND_SKINNED) {
        const int joints = (kind & KIND_TESTED) ? ATTR_outline_skinned_test_joints : ATTR_outline_skinned_joints;
        const int weights = (kind & KIND_TESTED) ? ATTR_outline_skinned_test_weights : ATTR_outline_skinned_weights;
        desc.layout.buffers[SLOT_SKIN].stride = WGF_GFX_PRIV_MESH_SKIN_BYTES;
        desc.layout.attrs[joints].format = SG_VERTEXFORMAT_USHORT4N;
        desc.layout.attrs[joints].buffer_index = SLOT_SKIN;
        desc.layout.attrs[weights].format = SG_VERTEXFORMAT_UBYTE4N;
        desc.layout.attrs[weights].buffer_index = SLOT_SKIN;
        desc.layout.attrs[weights].offset = 8;
    }
    desc.index_type = SG_INDEXTYPE_UINT32;
    desc.cull_mode = SG_CULLMODE_NONE;
    desc.depth.compare = step == STEP_ALL ? SG_COMPAREFUNC_ALWAYS
                         : hidden         ? SG_COMPAREFUNC_GREATER
                                          : SG_COMPAREFUNC_LESS_EQUAL;
    desc.stencil.enabled = true;
    desc.stencil.front.compare = first ? SG_COMPAREFUNC_ALWAYS : SG_COMPAREFUNC_GREATER;
    desc.stencil.front.fail_op = desc.stencil.front.depth_fail_op = SG_STENCILOP_KEEP;
    desc.stencil.front.pass_op = SG_STENCILOP_REPLACE;
    desc.stencil.back = desc.stencil.front;
    desc.stencil.read_mask = SEEN | DONE;
    desc.stencil.write_mask = desc.stencil.ref = mark;
    if (first || step == STEP_HIDDEN) {
        desc.colors[0].write_mask = SG_COLORMASK_NONE;
    } else {
        desc.colors[0].blend.enabled = true;
        desc.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
        desc.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        desc.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
        desc.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    }
    desc.label = "wgf-outline";
    return sg_make_pipeline(&desc);
}

static sg_pipeline pipeline_of(int kind, int step)
{
    const sg_backend backend = shader_backend();
    if (ox.shaders[kind].id == SG_INVALID_ID) {
        ox.shaders[kind] = sg_make_shader(kind == 0                ? outline_shader_desc(backend)
                                          : kind == KIND_TESTED    ? outline_test_shader_desc(backend)
                                          : kind == KIND_SKINNED   ? outline_skinned_shader_desc(backend)
                                                                   : outline_skinned_test_shader_desc(backend));
    }
    if (ox.pipelines[kind][step].id == SG_INVALID_ID) {
        ox.pipelines[kind][step] = make_pipeline(ox.shaders[kind], kind, step);
    }
    return ox.pipelines[kind][step];
}

static void clear_marks(void)
{
    if (ox.clear.id == SG_INVALID_ID) {
        sg_pipeline_desc desc;
        ox.clear_shader = sg_make_shader(outline_clear_shader_desc(shader_backend()));
        memset(&desc, 0, sizeof(desc));
        desc.shader = ox.clear_shader;
        desc.depth.compare = SG_COMPAREFUNC_ALWAYS;
        desc.stencil.enabled = true;
        desc.stencil.front.compare = SG_COMPAREFUNC_ALWAYS;
        desc.stencil.front.pass_op = SG_STENCILOP_REPLACE;
        desc.stencil.back = desc.stencil.front;
        desc.stencil.write_mask = SEEN | DONE;
        desc.colors[0].write_mask = SG_COLORMASK_NONE;
        desc.label = "wgf-outline-clear";
        ox.clear = sg_make_pipeline(&desc);
    }
    sg_apply_pipeline(ox.clear);
    sg_draw(0, 3, 1);
}

/* --------------------------------------------------------------- the draws ---- */

static const struct wgf_gfx_priv_outline_t *outline_of(const wgf_gfx_priv_actor_t *model_ptr,
                                                       const wgf_gfx_priv_actor_t **owner)
{
    const wgf_gfx_priv_actor_t *root_ptr =
        model_ptr->from_file ? wgf_gfx_priv_actor_raw(model_ptr->file_root) : NULL;
    *owner = model_ptr->as.model.outline != NULL                          ? model_ptr
             : root_ptr != NULL && root_ptr->type == WGF_ACTOR_KIND_MODEL ? root_ptr
                                                                          : model_ptr;
    return (*owner)->as.model.outline;
}

static void record(const wgf_gfx_priv_actor_t *model_ptr, wgf_gfx_priv_layer3d_item_t *item)
{
    const wgf_gfx_priv_actor_t *owner;
    const struct wgf_gfx_priv_outline_t *outline = outline_of(model_ptr, &owner);
    wgf_gfx_priv_mesh_record_primitive_t *primitive;
    entry_t *entry;
    if (outline == NULL || outline->when == WGF_OUTLINE_NONE || item->shadow_only) return;
    if ((outline->width <= 0.0f || wgf_color_get_alpha(outline->color) == 0) &&
        wgf_color_get_alpha(outline->fill) == 0) {
        return; /* it wouldn't show */
    }
    primitive = primitive_of(item);
    if (primitive == NULL || !smooth_normals(primitive)) return;
    entry = ox.count > 0 ? &ox.entries[ox.count - 1] : NULL;
    if (entry == NULL || entry->owner != owner) { /* a model's parts are recorded one after another */
        if (ox.count == ox.capacity) {
            const int capacity = ox.capacity > 0 ? ox.capacity * 2 : 32;
            entry_t *grown = (entry_t *)realloc(ox.entries, sizeof(entry_t) * (size_t)capacity);
            if (grown == NULL) return;
            ox.entries = grown;
            ox.capacity = capacity;
        }
        entry = &ox.entries[ox.count++];
        entry->owner = owner;
        entry->settings = *outline;
        entry->lo = item->box_lo;
        entry->hi = item->box_hi;
    }
    entry->lo = wgf_vec3_min(entry->lo, item->box_lo);
    entry->hi = wgf_vec3_max(entry->hi, item->box_hi);
    item->outline = ox.count;
}

static const entry_t *entry_of(const wgf_gfx_priv_layer3d_item_t *item)
{
    return item->outline > 0 && item->outline <= ox.count ? &ox.entries[item->outline - 1] : NULL;
}

/* Whether `item`'s outline has something to draw in `step`; `line`: grown, else its shape. */
static bool in_step(const entry_t *entry, int step, bool line)
{
    const bool filled = wgf_color_get_alpha(entry->settings.fill) > 0;
    const bool lined = entry->settings.width > 0.0f && wgf_color_get_alpha(entry->settings.color) > 0;
    const bool hidden = (entry->settings.when & WGF_OUTLINE_HIDDEN) != 0;
    const bool visible = (entry->settings.when & WGF_OUTLINE_VISIBLE) != 0;
    if (line) return lined && (step == STEP_HIDDEN_FILL ? hidden : visible);
    switch (step) {
    case STEP_ALL:
    case STEP_SEEN: return true;
    case STEP_HIDDEN: return hidden && !filled; /* marked alone, for its line to stay outside */
    case STEP_HIDDEN_FILL: return hidden && filled;
    default: return visible && filled;
    }
}

/* Whether items `a` and `b` go up in one draw: the same part, looking the same. Their records are one after
 * another as the caller goes through them. */
static bool same_run(const wgf_gfx_priv_layer3d_item_t *a, const wgf_gfx_priv_layer3d_item_t *b)
{
    const entry_t *x = entry_of(a), *y = entry_of(b);
    return y != NULL && !b->shadow_only && a->mesh == b->mesh && a->primitive == b->primitive &&
           a->material == b->material && a->skinned == b->skinned && b->record >= 0 &&
           memcmp(&x->settings, &y->settings, sizeof(x->settings)) == 0;
}

static float margin_of(const entry_t *entry)
{
    const wgf_vec3_t size = wgf_vec3_sub(entry->hi, entry->lo);
    return MARGIN * fmaxf(size.x, fmaxf(size.y, size.z));
}

/* A step over the outlined items of `draw` of a priority, each run of alike ones a draw. */
static void draw_step(const wgf_gfx_priv_layer3d_frame_t *frame, const wgf_gfx_priv_layer3d_draw_t *draw, int priority,
                      int step, bool line, float pixel)
{
    const int end = draw->first + draw->count;
    int applied = -1, i = draw->first;
    while (i < end) {
        const wgf_gfx_priv_layer3d_item_t *item = &frame->items[i];
        const entry_t *entry = entry_of(item);
        const wgf_gfx_priv_mesh_record_primitive_t *smooth;
        const wgf_gfx_priv_material_t *material;
        const wgf_gfx_priv_material_texture_t *base;
        wgf_gfx_priv_mesh_primitive_t primitive;
        wgf_color_t color;
        vs_outline_params_t vs;
        fs_outline_params_t fs;
        sg_bindings bindings;
        float margin;
        int kind = 0, last = i;
        if (entry == NULL || item->shadow_only || item->record < 0 || entry->settings.priority != priority ||
            !in_step(entry, step, line)) {
            i++;
            continue;
        }
        margin = margin_of(entry);
        while (last + 1 < end && same_run(item, &frame->items[last + 1])) {
            last++;
            margin = fmaxf(margin, margin_of(entry_of(&frame->items[last])));
        }
        material = wgf_gfx_priv_material_get(item->material);
        smooth = primitive_of(item);
        if (material == NULL || smooth == NULL || (item->skinned && !frame->joints_written) ||
            !wgf_gfx_priv_mesh_get_primitive(item->mesh, item->primitive, &primitive)) {
            i = last + 1;
            continue;
        }
        memset(&bindings, 0, sizeof(bindings));
        bindings.vertex_buffers[SLOT_POSITIONS] = primitive.positions;
        bindings.vertex_buffers[SLOT_NORMALS] = smooth->smooth_normal_buffer;
        bindings.index_buffer = primitive.indices;
        bindings.views[VIEW_instance_tex] = frame->instance_view;
        bindings.samplers[SMP_instance_smp] = frame->instance_sampler;
        if (item->skinned) {
            kind |= KIND_SKINNED;
            bindings.vertex_buffers[SLOT_SKIN] = primitive.skin;
            bindings.views[VIEW_joint_tex] = frame->joint_view;
            bindings.samplers[SMP_joint_smp] = frame->instance_sampler;
        }
        base = &material->textures[WGF_GFX_PRIV_MATERIAL_TEXTURE_BASE_COLOR];
        memset(&fs, 0, sizeof(fs));
        if (material->alpha_mode == WGF_ALPHA_MODE_MASK && material->alpha_cutoff > 0.0f && base->texture != 0) {
            sg_sampler sampler;
            int width, height;
            bool placeholder;
            if (wgf_gfx_priv_texture_get_binding(base->texture, &bindings.views[VIEW_base_color_tex], &sampler, &width,
                                                 &height, &placeholder)) {
                kind |= KIND_TESTED;
                bindings.samplers[SMP_base_color_smp] =
                    wgf_gfx_priv_texture_sampler(base->wrap_u, base->wrap_v, base->filter, base->mipmaps);
                bindings.vertex_buffers[SLOT_ATTRIBUTES] = primitive.attributes;
                fs.cut[0] = material->alpha_cutoff;
                fs.cut[1] = material->base_color[3];
            }
        }
        if (!(kind & KIND_TESTED) && primitive.shadow_indices.id != SG_INVALID_ID) {
            bindings.index_buffer = primitive.shadow_indices; /* each place drawn once */
        }
        if (kind != applied) {
            sg_apply_pipeline(pipeline_of(kind, step));
            applied = kind;
        }
        sg_apply_bindings(&bindings);
        memset(&vs, 0, sizeof(vs));
        memcpy(vs.view_proj, draw->clip_proj.m, sizeof(vs.view_proj));
        vs.shape[0] = (float)item->record;
        vs.shape[1] = margin;
        vs.shape[2] = line ? entry->settings.width * pixel : 0.0f;
        vs.view[0] = (float)draw->viewport[2];
        vs.view[1] = (float)draw->viewport[3];
        sg_apply_uniforms(UB_vs_outline_params, &SG_RANGE(vs));
        color = line ? entry->settings.color : entry->settings.fill;
        fs.color[0] = (float)wgf_color_get_red(color) / 255.0f;
        fs.color[1] = (float)wgf_color_get_green(color) / 255.0f;
        fs.color[2] = (float)wgf_color_get_blue(color) / 255.0f;
        fs.color[3] = (float)wgf_color_get_alpha(color) / 255.0f;
        sg_apply_uniforms(UB_fs_outline_params, &SG_RANGE(fs));
        sg_draw(0, primitive.index_count, last - i + 1);
        ox.draw_calls++;
        i = last + 1;
    }
}

/* The steps of the outlines of one priority. */
static void draw_priority(const wgf_gfx_priv_layer3d_frame_t *frame, const wgf_gfx_priv_layer3d_draw_t *draw,
                          int priority, bool filled, float pixel)
{
    if (filled) {
        draw_step(frame, draw, priority, STEP_SEEN, false, pixel);
        draw_step(frame, draw, priority, STEP_HIDDEN, false, pixel);
        draw_step(frame, draw, priority, STEP_HIDDEN_FILL, false, pixel);
        draw_step(frame, draw, priority, STEP_VISIBLE_FILL, false, pixel);
    } else {
        draw_step(frame, draw, priority, STEP_ALL, false, pixel);
    }
    draw_step(frame, draw, priority, STEP_HIDDEN_FILL, true, pixel);
    draw_step(frame, draw, priority, STEP_VISIBLE_LINE, true, pixel);
}

static void draw_outlines(const wgf_gfx_priv_layer3d_frame_t *frame, const wgf_gfx_priv_layer3d_draw_t *draw)
{
    /* a width is the screen's pixels: a view drawn at the 3D scale has fewer */
    const float pixel = wgf_platform_priv_get_dpi_scale() * (draw->screen ? wgf_gfx_priv_layer3d_get_scale() : 1.0f);
    bool any = false, filled = false, more = true;
    int priority = 0, below = 0, i;
    if (ox.count == 0) return;
    for (i = draw->first; i < draw->first + draw->count; i++) {
        const entry_t *entry = entry_of(&frame->items[i]);
        if (entry == NULL) continue;
        if (!any || entry->settings.priority > priority) priority = entry->settings.priority;
        any = true;
        filled = filled || wgf_color_get_alpha(entry->settings.fill) > 0;
    }
    if (!any || draw->viewport[2] <= 0 || draw->viewport[3] <= 0) return;
    for (; more; priority = below) { /* once, where all have one priority */
        draw_priority(frame, draw, priority, filled, pixel);
        more = false;
        for (i = draw->first; i < draw->first + draw->count; i++) {
            const entry_t *entry = entry_of(&frame->items[i]);
            if (entry == NULL || entry->settings.priority >= priority) continue;
            if (!more || entry->settings.priority > below) below = entry->settings.priority;
            more = true;
        }
    }
    clear_marks();
}

/* --------------------------------------------------------------- the part ---- */

static void end_frame(void)
{
    ox.count = 0;
    ox.last_draw_calls = ox.draw_calls;
    ox.draw_calls = 0;
}

static void stop(void)
{
    int kind, step;
    for (kind = 0; kind < KINDS; kind++) { /* sokol_gfx is still up: gfx stops its parts first */
        for (step = 0; step < STEPS; step++) {
            if (ox.pipelines[kind][step].id != SG_INVALID_ID) sg_destroy_pipeline(ox.pipelines[kind][step]);
        }
        if (ox.shaders[kind].id != SG_INVALID_ID) sg_destroy_shader(ox.shaders[kind]);
    }
    if (ox.clear.id != SG_INVALID_ID) {
        sg_destroy_pipeline(ox.clear);
        sg_destroy_shader(ox.clear_shader);
    }
    wgf_gfx_priv_set_outline_hooks(NULL);
    free(ox.entries); /* the models' own go with the actors */
    memset(&ox, 0, sizeof(ox));
}

static const wgf_gfx_priv_outline_hooks_t hooks = {record, draw_outlines};
static wgf_core_priv_part_t part = {.name = "outlines",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_OUTLINES,
                                    .end_frame = end_frame,
                                    .stop = stop};

int wgf_gfx_priv_outline_get_draw_calls(void)
{
    return ox.last_draw_calls;
}

/* --------------------------------------------------------------- the calls ---- */

static wgf_gfx_priv_actor_t *model_of_at(wgf_actor_t model, const char *caller)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(model, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_MODEL ? actor_ptr : NULL;
}
#define model_of(...) model_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

static const struct wgf_gfx_priv_outline_t none = {WGF_OUTLINE_NONE, 0xFFFFFFFFu, 0x00000000u, 2.0f, 0};

/* `actor_ptr`'s own settings, made as one is first set: a file's node's begin as its root's. */
static struct wgf_gfx_priv_outline_t *own(wgf_gfx_priv_actor_t *actor_ptr)
{
    if (actor_ptr->as.model.outline == NULL) {
        const wgf_gfx_priv_actor_t *owner;
        const struct wgf_gfx_priv_outline_t *from = outline_of(actor_ptr, &owner);
        struct wgf_gfx_priv_outline_t *made = (struct wgf_gfx_priv_outline_t *)malloc(sizeof(*made));
        if (made == NULL) return NULL;
        memset(made, 0, sizeof(*made)); /* compared as bytes */
        *made = from != NULL ? *from : none;
        actor_ptr->as.model.outline = made;
    }
    return actor_ptr->as.model.outline;
}

static const struct wgf_gfx_priv_outline_t *settings_of(const wgf_gfx_priv_actor_t *actor_ptr)
{
    const wgf_gfx_priv_actor_t *owner;
    const struct wgf_gfx_priv_outline_t *outline = actor_ptr != NULL ? outline_of(actor_ptr, &owner) : NULL;
    return outline != NULL ? outline : &none;
}

bool wgf_model_set_outline(wgf_actor_t model, wgf_outline_t outline)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    struct wgf_gfx_priv_outline_t *settings;
    if (actor_ptr == NULL) return false;
    if ((int)outline < WGF_OUTLINE_NONE || outline > WGF_OUTLINE_BOTH) {
        wgf_log_warn("wgf_model_set_outline: %d isn't a wgf_outline_t", (int)outline);
        return false;
    }
    settings = own(actor_ptr);
    if (settings == NULL) return false;
    settings->when = (int)outline;
    if (outline != WGF_OUTLINE_NONE) {
        wgf_core_priv_part_install(&part);
        wgf_gfx_priv_set_outline_hooks(&hooks);
    }
    return true;
}

wgf_outline_t wgf_model_get_outline(wgf_actor_t model)
{
    return (wgf_outline_t)settings_of(model_of(model))->when;
}

bool wgf_model_set_outline_color(wgf_actor_t model, wgf_color_t color)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    struct wgf_gfx_priv_outline_t *outline = actor_ptr != NULL ? own(actor_ptr) : NULL;
    if (outline == NULL) return false;
    outline->color = color;
    return true;
}

wgf_color_t wgf_model_get_outline_color(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL ? settings_of(actor_ptr)->color : 0;
}

bool wgf_model_set_outline_width(wgf_actor_t model, float width)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    struct wgf_gfx_priv_outline_t *outline;
    if (actor_ptr == NULL || !(width >= 0.0f) || !isfinite(width) || (outline = own(actor_ptr)) == NULL) return false;
    outline->width = width;
    return true;
}

float wgf_model_get_outline_width(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL ? settings_of(actor_ptr)->width : 0.0f;
}

bool wgf_model_set_outline_fill_color(wgf_actor_t model, wgf_color_t color)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    struct wgf_gfx_priv_outline_t *outline = actor_ptr != NULL ? own(actor_ptr) : NULL;
    if (outline == NULL) return false;
    outline->fill = color;
    return true;
}

wgf_color_t wgf_model_get_outline_fill_color(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL ? settings_of(actor_ptr)->fill : 0;
}

bool wgf_model_set_outline_priority(wgf_actor_t model, int priority)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    struct wgf_gfx_priv_outline_t *outline = actor_ptr != NULL ? own(actor_ptr) : NULL;
    if (outline == NULL) return false;
    outline->priority = priority;
    return true;
}

int wgf_model_get_outline_priority(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL ? settings_of(actor_ptr)->priority : 0;
}
