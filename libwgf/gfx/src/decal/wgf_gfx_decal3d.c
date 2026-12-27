#include "wgf_decal3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "decal/wgf_gfx_decal3d_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "material/wgf_gfx_material_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "texture/wgf_gfx_texture_priv.h"
#include "wgf_core_format_priv.h"
#include "wgf_core_handle_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_gfx_create_priv.h"
#include "wgf_gfx_enable_priv.h"
#include "wgf_log.h"

/* the shaders' sources and reflection for the build's backend; a headless build's dummy
   backend accepts the GL one, which it only checks the layout of */
#if defined(SOKOL_DUMMY_BACKEND) && !defined(SOKOL_GLCORE)
#define SOKOL_GLCORE
#endif
#include "shaders/wgf_gfx_decal_fill.glsl.h"
#include "shaders/wgf_gfx_model_decals.glsl.h"

/* 3D decals (wgf_decal3d.h), a layer's at FULL: laid on a surface by the shader that lights it, a model by up to
 * 8 of them, picked as its lights are. As a layer's draw begins its decals are recorded, each its box's rows in
 * the world and its numbers (a record); the layer asks which reach each part (selected), and a part with any is
 * drawn by a variant of its shader that lays them (lay_decals, wgf_gfx_model_blocks.glsl), so one without costs
 * what it did.
 *
 * A shader has room for one texture more, not for one a decal, so their pictures are copied into the layers of one
 * array texture: square, all of one size, the largest there is among them, with their mipmaps. A picture has a
 * layer from the first frame it is drawn in, copied as the frame flushes, before its passes; one not drawn for a
 * while gives its layer up. */

#define MOST_PICTURES 64
#define MOST_SIZE 1024
#define PICTURE_FRAMES 600 /* a picture not drawn for so long lets another have its layer */

typedef struct picture_t {
    wgf_texture_t texture;
    bool used, normal; /* a normal map's isn't multiplied by its alpha */
    bool filled;
    unsigned frame; /* it was last drawn in */
} picture_t;

typedef wgf_gfx_priv_decal_record_t record_t;

void (*wgf_gfx_priv_decal_free_cut)(struct wgf_gfx_priv_decal_cut_t *cut); /* wgf_gfx_decal3d_simple.c's */

static struct {
    record_t *records;
    int count, capacity, first; /* `first`: the draw's under way */
    picture_t pictures[MOST_PICTURES];
    bool ready; /* this frame's are in the texture */
    int slices, size;
    sg_image image;
    sg_view view;
    sg_sampler sampler;
    sg_shader shader;
    sg_pipeline pipeline;
    int fills, last_fills, last_count;
} dx;

/* ---------------------------------------------------------- the pictures ---- */

static bool drawable(wgf_texture_t texture)
{
    return texture == 0 || wgf_resource_get_status(texture) == WGF_RESOURCE_STATUS_READY;
}

/* The layer of `texture`, given one: -1 where every layer has a picture drawn lately. */
static int layer_of_picture(wgf_texture_t texture, bool normal)
{
    const unsigned now = wgf_gfx_priv_render_get_frame();
    static bool logged;
    int i, room = -1;
    for (i = 0; i < MOST_PICTURES; i++) {
        picture_t *p = &dx.pictures[i];
        if (p->used && p->texture == texture && p->normal == normal) {
            p->frame = now;
            return i;
        }
        if (room < 0 && !p->used) room = i;
    }
    for (i = 0; i < MOST_PICTURES && room < 0; i++) {
        if (now - dx.pictures[i].frame > PICTURE_FRAMES) room = i;
    }
    if (room < 0) {
        if (!logged) {
            wgf_log_warn("wgf_decal3d: more than %d different pictures at once: a decal isn't drawn", MOST_PICTURES);
        }
        logged = true;
        return -1;
    }
    memset(&dx.pictures[room], 0, sizeof(dx.pictures[room]));
    dx.pictures[room].texture = texture;
    dx.pictures[room].normal = normal;
    dx.pictures[room].used = true;
    dx.pictures[room].frame = now;
    return room;
}

static bool source_of(const picture_t *p, sg_view *view, int *size)
{
    sg_sampler sampler;
    int width, height;
    bool placeholder;
    if (p->texture == 0) {
        *size = 1;
        return true;
    }
    if (!wgf_gfx_priv_texture_get_binding(p->texture, view, &sampler, &width, &height, &placeholder)) return false;
    *size = width > height ? width : height;
    return true;
}

static void destroy_image(void)
{
    if (dx.image.id == SG_INVALID_ID) return;
    wgf_gfx_priv_destroy_later(dx.view, dx.image);
    dx.image.id = dx.view.id = SG_INVALID_ID;
    dx.slices = dx.size = 0;
}

/* The texture, with `slices` layers of `size`: made again, and each picture to be copied again, as it grows. */
static bool ensure_image(int slices, int size)
{
    sg_image_desc desc;
    sg_view_desc view;
    int levels = 1, room = 4, i;
    if (dx.image.id != SG_INVALID_ID && slices <= dx.slices && size <= dx.size) return true;
    while (room < slices) room *= 2;
    if (size < dx.size) size = dx.size;
    if (room < dx.slices) room = dx.slices;
    destroy_image();
    while (size >> levels > 0) levels++;
    memset(&desc, 0, sizeof(desc));
    desc.type = SG_IMAGETYPE_ARRAY;
    desc.usage.color_attachment = true;
    desc.width = desc.height = size;
    desc.num_slices = room;
    desc.num_mipmaps = levels;
    desc.pixel_format = SG_PIXELFORMAT_RGBA8;
    desc.sample_count = 1;
    desc.label = "wgf-decals";
    dx.image = sg_make_image(&desc);
    memset(&view, 0, sizeof(view));
    view.texture.image = dx.image;
    dx.view = sg_make_view(&view);
    dx.slices = room;
    dx.size = size;
    for (i = 0; i < MOST_PICTURES; i++) dx.pictures[i].filled = false;
    return sg_query_image_state(dx.image) == SG_RESOURCESTATE_VALID;
}

static void ensure_pipeline(void)
{
    sg_backend backend = sg_query_backend();
    sg_pipeline_desc desc;
    sg_sampler_desc sampler;
    if (dx.pipeline.id != SG_INVALID_ID) return;
    if (backend == SG_BACKEND_DUMMY) backend = SG_BACKEND_GLCORE;
    dx.shader = sg_make_shader(decal_fill_shader_desc(backend));
    memset(&desc, 0, sizeof(desc));
    desc.shader = dx.shader;
    desc.sample_count = 1;
    desc.depth.pixel_format = SG_PIXELFORMAT_NONE;
    desc.colors[0].pixel_format = SG_PIXELFORMAT_RGBA8;
    desc.label = "wgf-decal-fill";
    dx.pipeline = sg_make_pipeline(&desc);
    memset(&sampler, 0, sizeof(sampler));
    sampler.min_filter = sampler.mag_filter = sampler.mipmap_filter = SG_FILTER_LINEAR;
    sampler.wrap_u = sampler.wrap_v = SG_WRAP_CLAMP_TO_EDGE;
    sampler.max_anisotropy = 4; /* a floor is seen at a slant */
    dx.sampler = sg_make_sampler(&sampler);
}

/* `p`'s picture copied into layer `slice`, each mipmap level a pass of its own. */
static bool fill(const picture_t *p, int slice)
{
    sg_view source;
    int size, level;
    source.id = SG_INVALID_ID;
    if (!source_of(p, &source, &size)) return false;
    for (level = 0; dx.size >> level > 0; level++) {
        sg_view_desc desc;
        sg_view target;
        sg_pass pass;
        sg_bindings bindings;
        fill_params_t params;
        memset(&desc, 0, sizeof(desc));
        desc.color_attachment.image = dx.image;
        desc.color_attachment.mip_level = level;
        desc.color_attachment.slice = slice;
        target = sg_make_view(&desc);
        memset(&pass, 0, sizeof(pass));
        pass.action.colors[0].load_action = SG_LOADACTION_CLEAR; /* a plain white one is that alone */
        pass.action.colors[0].clear_value.r = pass.action.colors[0].clear_value.g = 1.0f;
        pass.action.colors[0].clear_value.b = pass.action.colors[0].clear_value.a = 1.0f;
        pass.attachments.colors[0] = target;
        pass.label = "wgf-decal-fill";
        sg_begin_pass(&pass);
        if (source.id != SG_INVALID_ID) {
            memset(&bindings, 0, sizeof(bindings));
            bindings.views[VIEW_fill_tex] = source;
            bindings.samplers[SMP_fill_smp] =
                wgf_gfx_priv_texture_sampler(WGF_TEXTURE_WRAP_CLAMP, WGF_TEXTURE_WRAP_CLAMP, WGF_TEXTURE_FILTER_LINEAR,
                                             true);
            memset(&params, 0, sizeof(params));
            params.fill[0] = 1.0f / (float)(dx.size >> level);
            params.fill[1] = p->normal ? 0.0f : 1.0f;
            sg_apply_pipeline(dx.pipeline);
            sg_apply_bindings(&bindings);
            sg_apply_uniforms(UB_fill_params, &SG_RANGE(params));
            sg_draw(0, 3, 1);
        }
        sg_end_pass();
        sg_destroy_view(target);
        dx.fills++;
    }
    return true;
}

/* Before the frame's passes: the pictures drawn in it that aren't in the texture yet, copied there. */
static void flush(void)
{
    const unsigned now = wgf_gfx_priv_render_get_frame();
    int slices = 0, size = dx.size > 0 ? dx.size : 64, i;
    if (dx.count == 0) return;
    for (i = 0; i < MOST_PICTURES; i++) {
        sg_view source;
        int wanted;
        if (!dx.pictures[i].used || dx.pictures[i].frame != now) continue;
        slices = i + 1;
        if (!dx.pictures[i].filled && source_of(&dx.pictures[i], &source, &wanted)) {
            while (size < wanted && size < MOST_SIZE) size *= 2;
        }
    }
    ensure_pipeline();
    if (!ensure_image(slices, size)) return;
    for (i = 0; i < slices; i++) {
        picture_t *p = &dx.pictures[i];
        if (p->used && !p->filled && p->frame == now) p->filled = fill(p, i);
    }
    dx.ready = true;
}

/* ------------------------------------------------------- the layer's hooks ---- */

static void begin(void)
{
    dx.first = dx.count;
}

static bool in_view(const float (*planes)[4], wgf_vec3_t lo, wgf_vec3_t hi)
{
    int p;
    for (p = 0; planes != NULL && p < 6; p++) {
        const float x = planes[p][0] >= 0.0f ? hi.x : lo.x, y = planes[p][1] >= 0.0f ? hi.y : lo.y;
        const float z = planes[p][2] >= 0.0f ? hi.z : lo.z;
        if (planes[p][0] * x + planes[p][1] * y + planes[p][2] * z + planes[p][3] < 0.0f) return false;
    }
    return true;
}

static float linear(int channel)
{
    return wgf_gfx_priv_srgb_to_linear((float)channel / 255.0f);
}

static void record(const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *world, const float (*planes)[4])
{
    wgf_gfx_priv_decal_t *d = actor_ptr->as.decal;
    const float cover = (float)wgf_color_get_alpha(d->tint) / 255.0f;
    wgf_mat4_t box, inverse;
    record_t *r;
    int picture, bumps = -1, i, k;
    if (cover <= 0.0f || d->mask == 0 || !drawable(d->texture)) return;
    if (dx.count == dx.capacity) {
        const int capacity = dx.capacity > 0 ? dx.capacity * 2 : 64;
        record_t *grown = (record_t *)realloc(dx.records, sizeof(record_t) * (size_t)capacity);
        if (grown == NULL) return;
        dx.records = grown;
        dx.capacity = capacity;
    }
    r = &dx.records[dx.count];
    box = *world;
    for (i = 0; i < 3; i++) {
        box.m[i] *= d->width;
        box.m[4 + i] *= d->height;
        box.m[8 + i] *= d->depth;
    }
    { /* the box around it: its middle, and how far its three halves reach along each axis */
        const wgf_vec3_t middle = wgf_mat4_get_translation(box);
        wgf_vec3_t reach;
        reach.x = 0.5f * (fabsf(box.m[0]) + fabsf(box.m[4]) + fabsf(box.m[8]));
        reach.y = 0.5f * (fabsf(box.m[1]) + fabsf(box.m[5]) + fabsf(box.m[9]));
        reach.z = 0.5f * (fabsf(box.m[2]) + fabsf(box.m[6]) + fabsf(box.m[10]));
        r->lo = wgf_vec3_sub(middle, reach);
        r->hi = wgf_vec3_add(middle, reach);
    }
    if (!in_view(planes, r->lo, r->hi)) return;
    if (wgf_vec3_length(wgf_vec3_make(box.m[0], box.m[1], box.m[2])) <= 0.0f ||
        wgf_vec3_length(wgf_vec3_make(box.m[4], box.m[5], box.m[6])) <= 0.0f ||
        wgf_vec3_length(wgf_vec3_make(box.m[8], box.m[9], box.m[10])) <= 0.0f) {
        return; /* scaled to nothing */
    }
    picture = layer_of_picture(d->texture, false);
    if (picture < 0) return;
    if (d->normal_texture != 0 && drawable(d->normal_texture)) bumps = layer_of_picture(d->normal_texture, true);
    inverse = wgf_mat4_invert(box);
    for (i = 0; i < 3; i++) {
        for (k = 0; k < 4; k++) r->rows[i][k] = inverse.m[k * 4 + i];
    }
    r->tint[0] = linear(wgf_color_get_red(d->tint));
    r->tint[1] = linear(wgf_color_get_green(d->tint));
    r->tint[2] = linear(wgf_color_get_blue(d->tint));
    r->tint[3] = cover;
    r->shown[0] = (float)wgf_color_get_red(d->tint) / 255.0f;
    r->shown[1] = (float)wgf_color_get_green(d->tint) / 255.0f;
    r->shown[2] = (float)wgf_color_get_blue(d->tint) / 255.0f;
    r->cut = &d->cut;
    r->glow[0] = linear(wgf_color_get_red(d->emissive)) * d->emissive_intensity;
    r->glow[1] = linear(wgf_color_get_green(d->emissive)) * d->emissive_intensity;
    r->glow[2] = linear(wgf_color_get_blue(d->emissive)) * d->emissive_intensity;
    r->glow[3] = d->roughness;
    r->info[0] = (float)picture;
    r->info[1] = (float)bumps;
    r->info[2] = r->info[3] = 0.0f;
    r->mask = d->mask;
    dx.count++;
}

static int selected(int layers, wgf_vec3_t lo, wgf_vec3_t hi, int most, int *out)
{
    int found = 0, i;
    for (i = dx.count - 1; i >= dx.first && found < most; i--) { /* the last ones, which are on top */
        const record_t *r = &dx.records[i];
        if ((r->mask & layers) == 0 || r->hi.x < lo.x || r->lo.x > hi.x || r->hi.y < lo.y || r->lo.y > hi.y ||
            r->hi.z < lo.z || r->lo.z > hi.z) {
            continue;
        }
        out[found++] = i;
    }
    for (i = 0; i < found / 2; i++) { /* in order again */
        const int other = out[i];
        out[i] = out[found - 1 - i];
        out[found - 1 - i] = other;
    }
    return found;
}

static const record_t *recorded(int *count)
{
    *count = dx.count - dx.first;
    return dx.records + dx.first;
}

static bool is_ready(void)
{
    return dx.ready;
}

static void bind(sg_view *view, sg_sampler *sampler)
{
    *view = dx.view;
    *sampler = dx.sampler;
}

static void apply(const int *decals, int count, int block)
{
    fs_decals_t params;
    int i;
    memset(&params, 0, sizeof(params));
    for (i = 0; i < count; i++) {
        const record_t *r = &dx.records[decals[i]];
        memcpy(params.u_decal_rows[i * 3], r->rows, sizeof(r->rows));
        memcpy(params.u_decal_tint[i], r->tint, sizeof(r->tint));
        memcpy(params.u_decal_glow[i], r->glow, sizeof(r->glow));
        memcpy(params.u_decal_info[i], r->info, sizeof(r->info));
    }
    params.u_decal_info[0][3] = (float)count;
    sg_apply_uniforms(block, &SG_RANGE(params));
}

/* The parts of the lit shader's variants with decals, numbered as wgf_gfx_layer3d.c's own from its first lit one:
 * those whose lights all have a highlight, or their twins. */
static const uint8_t *parts_of(sg_backend backend, int fragment, bool twin)
{
#define VARIANTS(b, k)                                                                                                 \
    fs_lit_test##k##_decals_parts_##b, fs_lit##k##_decals_parts_##b, fs_lit_shadows_test##k##_decals_parts_##b,        \
    fs_lit_shadows##k##_decals_parts_##b, fs_lit_env_test##k##_decals_parts_##b, fs_lit_env##k##_decals_parts_##b,     \
    fs_lit_shadows_env_test##k##_decals_parts_##b, fs_lit_shadows_env##k##_decals_parts_##b,                           \
    fs_lit_maps_test##k##_decals_parts_##b, fs_lit_maps##k##_decals_parts_##b,                                         \
    fs_lit_shadows_maps_test##k##_decals_parts_##b, fs_lit_shadows_maps##k##_decals_parts_##b,                         \
    fs_lit_env_maps_test##k##_decals_parts_##b, fs_lit_env_maps##k##_decals_parts_##b,                                 \
    fs_lit_shadows_env_maps_test##k##_decals_parts_##b, fs_lit_shadows_env_maps##k##_decals_parts_##b,                 \
    fs_lit_sun##k##_decals_parts_##b, fs_lit_sun_env##k##_decals_parts_##b, fs_lit_sun_maps##k##_decals_parts_##b,     \
    fs_lit_sun_env_maps##k##_decals_parts_##b, fs_lit_local##k##_decals_parts_##b,                                     \
    fs_lit_local_env##k##_decals_parts_##b, fs_lit_local_maps##k##_decals_parts_##b,                                   \
    fs_lit_local_env_maps##k##_decals_parts_##b
    enum { LIT = 24 };
    if (fragment < 0 || fragment >= LIT) return NULL;
#if defined(SOKOL_GLCORE)
    if (backend == SG_BACKEND_GLCORE) {
        static const uint8_t *const whole[LIT] = {VARIANTS(glsl410, )};
        static const uint8_t *const twins[LIT] = {VARIANTS(glsl410, _some)};
        return (twin ? twins : whole)[fragment];
    }
#endif
#if defined(SOKOL_GLES3)
    if (backend == SG_BACKEND_GLES3) {
        static const uint8_t *const whole[LIT] = {VARIANTS(glsl300es, )};
        static const uint8_t *const twins[LIT] = {VARIANTS(glsl300es, _some)};
        return (twin ? twins : whole)[fragment];
    }
#endif
#undef VARIANTS
    return NULL;
}

static const uint8_t *text_of(sg_backend backend, int part, int shared, size_t *size)
{
    const uint8_t *text = NULL;
    const uint32_t *ends = NULL;
    const int at = part - shared;
#if defined(SOKOL_GLCORE)
    if (backend == SG_BACKEND_GLCORE) {
        text = wgf_gfx_model_decals_text_glsl410;
        ends = wgf_gfx_model_decals_ends_glsl410;
    }
#endif
#if defined(SOKOL_GLES3)
    if (backend == SG_BACKEND_GLES3) {
        text = wgf_gfx_model_decals_text_glsl300es;
        ends = wgf_gfx_model_decals_ends_glsl300es;
    }
#endif
    if (text == NULL) return NULL;
    *size = ends[at] - (at > 0 ? ends[at - 1] : 0);
    return text + (at > 0 ? ends[at - 1] : 0);
}

static const sg_shader_desc *describe(sg_backend backend, int vertex)
{
    return vertex == 0   ? decal_model_shader_desc(backend)
           : vertex == 1 ? decal_model_skinned_shader_desc(backend)
                         : decal_model_rigid_shader_desc(backend);
}

static const wgf_gfx_priv_decal_hooks_t hooks = {begin, record, selected, recorded, is_ready,
                                                 bind,  apply,  parts_of, text_of,  describe};

/* --------------------------------------------------------------- the part ---- */

static void end_frame(void)
{
    dx.last_count = dx.count;
    dx.last_fills = dx.fills;
    dx.count = dx.first = dx.fills = 0;
    dx.ready = false;
}

/* The GPU's context is back: the pictures are to be copied again. */
static void restore(void)
{
    int i;
    for (i = 0; i < MOST_PICTURES; i++) dx.pictures[i].filled = false;
}

static void stop(void)
{
    destroy_image();
    if (dx.pipeline.id != SG_INVALID_ID) { /* sokol_gfx is still up: gfx stops its parts first */
        sg_destroy_pipeline(dx.pipeline);
        sg_destroy_shader(dx.shader);
        sg_destroy_sampler(dx.sampler);
    }
    wgf_gfx_priv_set_decal_hooks(NULL);
    free(dx.records); /* the decals themselves go with the actors */
    memset(&dx, 0, sizeof(dx));
}

static wgf_core_priv_part_t part = {.name = "decals",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_DECALS,
                                    .flush = flush,
                                    .end_frame = end_frame,
                                    .restore = restore,
                                    .stop = stop};

int wgf_gfx_priv_decal3d_get_fills(void)
{
    return dx.last_fills;
}

int wgf_gfx_priv_decal3d_get_count(void)
{
    return dx.last_count;
}

static void free_actor(wgf_actor_t actor, wgf_gfx_priv_actor_t *actor_ptr)
{
    wgf_gfx_priv_decal_t *d = actor_ptr->as.decal;
    (void)actor;
    if (d == NULL) return;
    if (d->texture != 0) wgf_core_priv_resource_release(d->texture);
    if (d->normal_texture != 0) wgf_core_priv_resource_release(d->normal_texture);
    if (d->cut != NULL) wgf_gfx_priv_decal_free_cut(d->cut); /* set: it made it */
    free(d);
    actor_ptr->as.decal = NULL;
}

static const wgf_gfx_priv_actor_kind_t kind = {free_actor, NULL, NULL, NULL, NULL, NULL, NULL};
static bool enabled;

/* ------------------------------------------------------ the public calls ---- */

static wgf_gfx_priv_decal_t *decal_of_at(wgf_actor_t decal, const char *caller)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(decal, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_DECAL3D ? actor_ptr->as.decal : NULL;
}
#define DECAL(...) decal_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

/* `*held` is `texture`, retained, and what it was let go of: false where it isn't a texture. */
static bool hold(wgf_texture_t *held, wgf_texture_t texture)
{
    if (texture != 0 && !wgf_gfx_priv_texture_is_texture(texture)) return false;
    if (texture != 0) wgf_core_priv_resource_retain(texture);
    if (*held != 0) wgf_core_priv_resource_release(*held);
    *held = texture;
    return true;
}

/* The part and the layer's hooks: by the first decal, or as the shaders for one are built ahead. */
static void install(void)
{
    wgf_core_priv_part_install(&part);
    wgf_gfx_priv_set_decal_hooks(&hooks);
}

wgf_actor_t wgf_decal3d_create(wgf_texture_t texture)
{
    static bool logged;
    wgf_gfx_priv_decal_t *d;
    wgf_gfx_priv_actor_t *actor_ptr;
    wgf_actor_t actor;
    if (!enabled) {
        if (!logged) wgf_log_error("wgf_decal3d_create: decals aren't enabled (wgf_app_enable_decals)");
        logged = true;
        return 0;
    }
    d = (wgf_gfx_priv_decal_t *)calloc(1, sizeof(*d));
    if (d == NULL) return 0;
    install();
    wgf_gfx_priv_actor_set_kind(WGF_ACTOR_KIND_DECAL3D, &kind);
    actor = wgf_gfx_priv_actor_create(WGF_ACTOR_KIND_DECAL3D);
    actor_ptr = wgf_gfx_priv_actor_of(actor);
    if (actor_ptr == NULL) {
        free(d);
        return 0;
    }
    d->width = d->height = d->depth = 1.0f;
    d->tint = d->emissive = WGF_COLOR_WHITE;
    d->roughness = -1.0f;
    d->mask = -1;
    actor_ptr->as.decal = d;
    if (!hold(&d->texture, texture)) wgf_log_warn("wgf_decal3d_create: not a texture: the decal is plain");
    return actor;
}

bool wgf_decal3d_set_texture(wgf_actor_t decal, wgf_texture_t texture)
{
    wgf_gfx_priv_decal_t *d = DECAL(decal);
    return d != NULL && hold(&d->texture, texture);
}

wgf_texture_t wgf_decal3d_get_texture(wgf_actor_t decal)
{
    const wgf_gfx_priv_decal_t *d = DECAL(decal);
    return d != NULL ? d->texture : 0;
}

bool wgf_decal3d_set_size(wgf_actor_t decal, float width, float height, float depth)
{
    wgf_gfx_priv_decal_t *d = DECAL(decal);
    if (d == NULL || !(width > 0.0f) || !(height > 0.0f) || !(depth > 0.0f) || !isfinite(width) ||
        !isfinite(height) || !isfinite(depth)) {
        return false;
    }
    d->width = width;
    d->height = height;
    d->depth = depth;
    return true;
}

wgf_vec3_t wgf_decal3d_get_size(wgf_actor_t decal)
{
    const wgf_gfx_priv_decal_t *d = DECAL(decal);
    return d != NULL ? wgf_vec3_make(d->width, d->height, d->depth) : wgf_vec3_make(0, 0, 0);
}

bool wgf_decal3d_set_tint(wgf_actor_t decal, wgf_color_t color)
{
    wgf_gfx_priv_decal_t *d = DECAL(decal);
    if (d == NULL) return false;
    d->tint = color;
    return true;
}

wgf_color_t wgf_decal3d_get_tint(wgf_actor_t decal)
{
    const wgf_gfx_priv_decal_t *d = DECAL(decal);
    return d != NULL ? d->tint : 0;
}

bool wgf_decal3d_set_normal_texture(wgf_actor_t decal, wgf_texture_t texture)
{
    wgf_gfx_priv_decal_t *d = DECAL(decal);
    return d != NULL && hold(&d->normal_texture, texture);
}

wgf_texture_t wgf_decal3d_get_normal_texture(wgf_actor_t decal)
{
    const wgf_gfx_priv_decal_t *d = DECAL(decal);
    return d != NULL ? d->normal_texture : 0;
}

bool wgf_decal3d_set_roughness(wgf_actor_t decal, float roughness)
{
    wgf_gfx_priv_decal_t *d = DECAL(decal);
    if (d == NULL || isnan(roughness)) return false;
    d->roughness = roughness < 0.0f ? -1.0f : (roughness > 1.0f ? 1.0f : roughness);
    return true;
}

float wgf_decal3d_get_roughness(wgf_actor_t decal)
{
    const wgf_gfx_priv_decal_t *d = DECAL(decal);
    return d != NULL ? d->roughness : 0.0f;
}

bool wgf_decal3d_set_emissive(wgf_actor_t decal, wgf_color_t color, float intensity)
{
    wgf_gfx_priv_decal_t *d = DECAL(decal);
    if (d == NULL || !isfinite(intensity)) return false;
    d->emissive = color;
    d->emissive_intensity = intensity > 0.0f ? intensity : 0.0f;
    return true;
}

wgf_color_t wgf_decal3d_get_emissive_color(wgf_actor_t decal)
{
    const wgf_gfx_priv_decal_t *d = DECAL(decal);
    return d != NULL ? d->emissive : 0;
}

float wgf_decal3d_get_emissive_intensity(wgf_actor_t decal)
{
    const wgf_gfx_priv_decal_t *d = DECAL(decal);
    return d != NULL ? d->emissive_intensity : 0.0f;
}

bool wgf_decal3d_set_decal_mask(wgf_actor_t decal, int mask)
{
    wgf_gfx_priv_decal_t *d = DECAL(decal);
    if (d == NULL) return false;
    d->mask = mask;
    return true;
}

int wgf_decal3d_get_decal_mask(wgf_actor_t decal)
{
    const wgf_gfx_priv_decal_t *d = DECAL(decal);
    return d != NULL ? d->mask : 0;
}

/* ----------------------------------------------------- a scene file's line ---- */

static wgf_actor_t create_plain(void)
{
    return wgf_decal3d_create(0);
}

static void apply_key(wgf_actor_t decal, const char *key, const double *n, wgf_color_t color, const char *text)
{
    const float a = (float)n[0];
    if (strcmp(key, "texture") == 0 || strcmp(key, "normal_texture") == 0) {
        const wgf_texture_t texture = text[0] != '\0' ? wgf_gfx_priv_texture_create(text) : 0;
        if (key[0] == 't') wgf_decal3d_set_texture(decal, texture);
        else wgf_decal3d_set_normal_texture(decal, texture);
        if (texture != 0) wgf_core_priv_resource_release(texture); /* the decal retains its own */
    } else if (strcmp(key, "size") == 0) wgf_decal3d_set_size(decal, a, (float)n[1], (float)n[2]);
    else if (strcmp(key, "tint") == 0) wgf_decal3d_set_tint(decal, color);
    else if (strcmp(key, "roughness") == 0) wgf_decal3d_set_roughness(decal, a);
    else if (strcmp(key, "emissive") == 0) {
        wgf_decal3d_set_emissive(decal, color, wgf_decal3d_get_emissive_intensity(decal));
    } else if (strcmp(key, "emissive_intensity") == 0) {
        wgf_decal3d_set_emissive(decal, wgf_decal3d_get_emissive_color(decal), a);
    } else if (strcmp(key, "decal_mask") == 0) wgf_decal3d_set_decal_mask(decal, (int)n[0]);
}

static const char *line(wgf_actor_t decal)
{
    static char text[1024];
    const wgf_gfx_priv_decal_t *d = DECAL(decal);
    int at = 0;
    text[0] = '\0';
    if (d == NULL) return text;
    at = wgf_core_priv_format(text, sizeof(text), "decal3d");
    if (d->texture != 0) {
        at += wgf_core_priv_format(text + at, sizeof(text) - (size_t)at, " texture=\"%s\"",
                                   wgf_core_priv_resource_get(d->texture)->path);
    }
    if (d->normal_texture != 0) {
        at += wgf_core_priv_format(text + at, sizeof(text) - (size_t)at, " normal_texture=\"%s\"",
                                   wgf_core_priv_resource_get(d->normal_texture)->path);
    }
    if (at >= (int)sizeof(text) - 200) return text; /* paths longer than any there are */
    wgf_core_priv_format(text + at, sizeof(text) - (size_t)at,
                         " size=%.9g,%.9g,%.9g tint=#%08X roughness=%.9g emissive=#%08X emissive_intensity=%.9g "
                         "decal_mask=%d",
                         (double)d->width, (double)d->height, (double)d->depth, (unsigned)d->tint,
                         (double)d->roughness, (unsigned)d->emissive, (double)d->emissive_intensity, d->mask);
    return text;
}

static const wgf_gfx_priv_decal3d_scene_file_t scene_file = {create_plain, apply_key, line};

void wgf_gfx_priv_enable_decals(void)
{
    enabled = true;
    wgf_gfx_priv_set_decal3d_scene_file(&scene_file);
    wgf_gfx_priv_set_decal_install(install);
}
