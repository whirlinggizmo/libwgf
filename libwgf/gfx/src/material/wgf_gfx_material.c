#include "wgf_material.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#include "material/wgf_gfx_material_priv.h"
#include "texture/wgf_gfx_texture_priv.h"
#include "wgf_core_handle_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_log.h"
#include "wgf_math_draw_trig_priv.h"
#include "wgf_gfx_create_priv.h"

/* Materials, libwgt's (wgrender's wgr_material): a resource created from numbers, its
 * parameters set by name from a table; a custom material's, by its shader's names, are the
 * custom part's (wgf_gfx_material_custom.c), reached through the material's hooks. A part, installed by the
 * first material created, so an application that doesn't create one doesn't link any of it; its stop at
 * gfx's frees every material, after the meshes retaining theirs. */

#define MATERIALS_INITIAL 64 /* slots to start with; the pool doubles as needed */

static bool pool_ready;
static wgf_core_priv_handle_pool_t pool;
static wgf_gfx_priv_material_t *materials; /* grown by the pool: don't hold a pointer across a create */

/* ------------------------------------------------------------ parameters ---- */

typedef wgf_gfx_priv_material_kind_t param_kind_t;
/* the kinds, by shorter names */
#define PARAM_INT WGF_GFX_PRIV_MATERIAL_INT
#define PARAM_FLOAT WGF_GFX_PRIV_MATERIAL_FLOAT
#define PARAM_VEC2 WGF_GFX_PRIV_MATERIAL_VEC2
#define PARAM_VEC3 WGF_GFX_PRIV_MATERIAL_VEC3
#define PARAM_VEC4 WGF_GFX_PRIV_MATERIAL_VEC4
#define PARAM_TEXTURE WGF_GFX_PRIV_MATERIAL_TEXTURE

typedef struct param_t {
    const char *name;
    param_kind_t kind;
    size_t offset; /* into wgf_gfx_priv_material_t, or the texture slot for PARAM_TEXTURE */
} param_t;

#define TEXTURE_PARAMS(prefix, slot)                                                                    \
    {prefix, PARAM_TEXTURE, slot},                                                                      \
        {prefix "_texcoord", PARAM_INT, offsetof(wgf_gfx_priv_material_t, textures[slot].texcoord)},    \
        {prefix "_offset", PARAM_VEC2, offsetof(wgf_gfx_priv_material_t, textures[slot].offset)},       \
        {prefix "_rotation", PARAM_FLOAT, offsetof(wgf_gfx_priv_material_t, textures[slot].rotation)},  \
        {prefix "_scale", PARAM_VEC2, offsetof(wgf_gfx_priv_material_t, textures[slot].scale)}

static const param_t PARAMS[] = {
    {"base_color", PARAM_VEC4, offsetof(wgf_gfx_priv_material_t, base_color)},
    TEXTURE_PARAMS("base_color_texture", WGF_GFX_PRIV_MATERIAL_TEXTURE_BASE_COLOR),
    {"metallic", PARAM_FLOAT, offsetof(wgf_gfx_priv_material_t, metallic)},
    {"roughness", PARAM_FLOAT, offsetof(wgf_gfx_priv_material_t, roughness)},
    TEXTURE_PARAMS("metallic_roughness_texture", WGF_GFX_PRIV_MATERIAL_TEXTURE_METALLIC_ROUGHNESS),
    TEXTURE_PARAMS("normal_texture", WGF_GFX_PRIV_MATERIAL_TEXTURE_NORMAL),
    {"normal_scale", PARAM_FLOAT, offsetof(wgf_gfx_priv_material_t, normal_scale)},
    TEXTURE_PARAMS("occlusion_texture", WGF_GFX_PRIV_MATERIAL_TEXTURE_OCCLUSION),
    {"occlusion_strength", PARAM_FLOAT, offsetof(wgf_gfx_priv_material_t, occlusion_strength)},
    {"emissive", PARAM_VEC3, offsetof(wgf_gfx_priv_material_t, emissive)},
    TEXTURE_PARAMS("emissive_texture", WGF_GFX_PRIV_MATERIAL_TEXTURE_EMISSIVE),
    TEXTURE_PARAMS("tint_mask_texture", WGF_GFX_PRIV_MATERIAL_TEXTURE_TINT_MASK),
    {"tint_mask_channel", PARAM_INT, offsetof(wgf_gfx_priv_material_t, tint_mask_channel)},
};

static wgf_gfx_priv_material_t *resolve_at(wgf_material_t handle, const char *caller)
{
    uint16_t index = 0;
    if (!pool_ready || !wgf_core_priv_handle_pool_resolve_at(&pool, handle, &index, caller)) return NULL;
    return &materials[index];
}
#define resolve(...) resolve_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

/* Parameter `name` of a built-in shading's material; NULL for no material, a parameter it
 * doesn't have, or one whose kind isn't `kind` (or `alt_kind`), logged when `log` is set. */
static const param_t *lookup(const wgf_gfx_priv_material_t *material_ptr, const char *name, param_kind_t kind,
                             param_kind_t alt_kind, bool log)
{
    const param_t *param = NULL;
    size_t i;
    if (material_ptr == NULL) return NULL;
    for (i = 0; param == NULL && name != NULL && i < sizeof(PARAMS) / sizeof(PARAMS[0]); i++) {
        if (strcmp(PARAMS[i].name, name) == 0) param = &PARAMS[i];
    }
    if (param == NULL) {
        if (log) wgf_log_warn("wgf_gfx_material: no parameter '%s'", name != NULL ? name : "(null)");
        return NULL;
    }
    if (param->kind != kind && param->kind != alt_kind) {
        if (log) wgf_log_warn("wgf_gfx_material: parameter '%s' is of another kind", name);
        return NULL;
    }
    return param;
}

/* The values of parameter `name` (`kind`), found when a setter's (`log`) or a getter's;
 * a custom material's from its custom part, created by a setter. */
static float *lookup_values(wgf_material_t material, const char *name, param_kind_t kind, bool log)
{
    wgf_gfx_priv_material_t *material_ptr = resolve(material);
    const param_t *param_ptr;
    if (material_ptr != NULL && material_ptr->custom != NULL) {
        return material_ptr->custom->value(material_ptr, name, kind, log);
    }
    param_ptr = lookup(material_ptr, name, kind, kind, log);
    return param_ptr != NULL ? (float *)((char *)material_ptr + param_ptr->offset) : NULL;
}

/* Texture parameter `name` that `want`s (WGF_GFX_PRIV_MATERIAL_WANT_*): a texture's, a
 * cubemap's (a custom material's alone), or either. */
static wgf_gfx_priv_material_texture_t *lookup_texture(wgf_material_t material, const char *name, bool log, int want)
{
    wgf_gfx_priv_material_t *material_ptr = resolve(material);
    const param_t *param_ptr;
    if (material_ptr != NULL && material_ptr->custom != NULL) {
        return material_ptr->custom->texture(material_ptr, name, log, want);
    }
    if (material_ptr != NULL && want == WGF_GFX_PRIV_MATERIAL_WANT_CUBE) {
        if (log) wgf_log_warn("wgf_gfx_material: a built-in material doesn't have a cubemap '%s'",
                              name != NULL ? name : "");
        return NULL;
    }
    param_ptr = lookup(material_ptr, name, PARAM_TEXTURE, PARAM_TEXTURE, log);
    return param_ptr != NULL ? &material_ptr->textures[param_ptr->offset] : NULL;
}

/* What a material contains past the header: its textures, and a custom one's values. */
static void clear(wgf_handle_t material, void *record)
{
    wgf_gfx_priv_material_t *material_ptr = (wgf_gfx_priv_material_t *)record;
    int i;
    (void)material;
    if (material_ptr->custom != NULL) material_ptr->custom->clear(material_ptr);
    for (i = 0; i < WGF_GFX_PRIV_MATERIAL_TEXTURE_COUNT; i++) {
        if (material_ptr->textures[i].texture != 0) wgf_core_priv_resource_release(material_ptr->textures[i].texture);
    }
}

static const wgf_core_priv_resource_kind_t resource_kind = {.create = "wgf_material_create", .free = clear};

static void stop(void)
{
    if (!pool_ready) return;
    wgf_core_priv_resource_unregister(&pool);
    wgf_core_priv_handle_pool_destroy(&pool);
    materials = NULL;
    pool_ready = false;
}

static wgf_core_priv_part_t part = {.name = "materials",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_MATERIALS,
                                    .stop = stop};

/* -------------------------------------------------------------- internal ---- */

float wgf_gfx_priv_srgb_to_linear(float c)
{
    return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

/* An 8-bit sRGB channel from linear light (0..1): wgf_gfx_priv_srgb_to_linear's inverse. */
static unsigned char linear_to_srgb(float c)
{
    const float s = c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1.0f / 2.4f) - 0.055f;
    return (unsigned char)(!(s > 0.0f) ? 0 : (s >= 1.0f ? 255 : (int)(s * 255.0f + 0.5f)));
}

void wgf_gfx_priv_material_uv_matrix(const wgf_gfx_priv_material_texture_t *texture, float m[6])
{
    const float c = draw_cos(texture->rotation), s = draw_sin(texture->rotation);
    m[0] = c * texture->scale[0];
    m[1] = s * texture->scale[1];
    m[2] = texture->offset[0];
    m[3] = -s * texture->scale[0];
    m[4] = c * texture->scale[1];
    m[5] = texture->offset[1];
}

const wgf_gfx_priv_material_t *wgf_gfx_priv_material_get(wgf_material_t material)
{
    return resolve(material);
}

wgf_material_t wgf_gfx_priv_material_copy(wgf_material_t material)
{
    const wgf_gfx_priv_material_t *from = resolve(material);
    wgf_material_t copy;
    wgf_gfx_priv_material_t *to;
    int i;
    if (from == NULL || from->custom != NULL) return 0;
    copy = wgf_gfx_priv_material_create(from->shading == WGF_MATERIAL_SHADING_UNLIT ? WGF_MATERIAL_SHADING_UNLIT
                                                                           : WGF_MATERIAL_SHADING_PBR);
    from = resolve(material); /* resolved again: the add may have moved the pool */
    to = resolve(copy);
    if (from == NULL || to == NULL) return copy;
    memcpy((char *)to + sizeof(to->resource), (const char *)from + sizeof(from->resource),
           sizeof(*to) - sizeof(to->resource));
    for (i = 0; i < WGF_GFX_PRIV_MATERIAL_TEXTURE_COUNT; i++) {
        if (to->textures[i].texture != 0) wgf_core_priv_resource_retain(to->textures[i].texture);
    }
    return copy;
}

wgf_material_t wgf_gfx_priv_material_copy_white(wgf_material_t material)
{
    const wgf_material_t copy = wgf_gfx_priv_material_copy(material);
    wgf_gfx_priv_material_t *to = resolve(copy);
    if (to != NULL) to->base_color[0] = to->base_color[1] = to->base_color[2] = to->base_color[3] = 1.0f;
    return copy;
}

wgf_gfx_priv_material_t *wgf_gfx_priv_material_make_custom(wgf_material_t material)
{
    wgf_gfx_priv_material_t *material_ptr = resolve(material);
    if (material_ptr != NULL) material_ptr->shading = WGF_MATERIAL_SHADING_CUSTOM;
    return material_ptr;
}

/* ------------------------------------------------------------ public API ---- */

wgf_material_t wgf_gfx_priv_material_create(wgf_material_shading_t shading)
{
    wgf_material_t handle;
    wgf_gfx_priv_material_t *material_ptr;
    int i;

    if (shading != WGF_MATERIAL_SHADING_PBR && shading != WGF_MATERIAL_SHADING_UNLIT) {
        wgf_log_error("wgf_material_create: no shading %d", (int)shading);
        return 0;
    }
    if (!pool_ready) {
        pool_ready = wgf_core_priv_handle_pool_init(&pool, WGF_CORE_PRIV_HANDLE_KIND_MATERIAL, (void **)&materials,
                                                    sizeof(wgf_gfx_priv_material_t), MATERIALS_INITIAL, 65535);
        if (pool_ready) wgf_core_priv_resource_register(&pool, &resource_kind);
    }
    wgf_core_priv_part_install(&part);
    handle = pool_ready ? wgf_core_priv_resource_add(WGF_CORE_PRIV_HANDLE_KIND_MATERIAL) : 0;
    material_ptr = resolve(handle);
    if (material_ptr == NULL) return 0;
    material_ptr->shading = shading;
    material_ptr->alpha_mode = WGF_ALPHA_MODE_OPAQUE;
    material_ptr->alpha_cutoff = 0.5f;
    material_ptr->base_color[0] = material_ptr->base_color[1] = material_ptr->base_color[2] =
        material_ptr->base_color[3] = 1.0f;
    material_ptr->metallic = 1.0f;
    material_ptr->roughness = 1.0f;
    material_ptr->normal_scale = 1.0f;
    material_ptr->occlusion_strength = 1.0f;
    for (i = 0; i < WGF_GFX_PRIV_MATERIAL_TEXTURE_COUNT; i++) {
        material_ptr->textures[i].scale[0] = material_ptr->textures[i].scale[1] = 1.0f;
        material_ptr->textures[i].mipmaps = true;
    }
    return handle;
}

bool wgf_material_set_shading(wgf_material_t material, wgf_material_shading_t shading)
{
    wgf_gfx_priv_material_t *material_ptr = resolve(material);
    if (material_ptr == NULL || material_ptr->custom != NULL ||
        (shading != WGF_MATERIAL_SHADING_PBR && shading != WGF_MATERIAL_SHADING_UNLIT)) {
        return false;
    }
    material_ptr->shading = shading;
    return true;
}

wgf_material_shading_t wgf_material_get_shading(wgf_material_t material)
{
    const wgf_gfx_priv_material_t *material_ptr = resolve(material);
    return material_ptr != NULL ? material_ptr->shading : WGF_MATERIAL_SHADING_PBR;
}

bool wgf_material_set_alpha_mode(wgf_material_t material, wgf_alpha_mode_t mode, float cutoff)
{
    wgf_gfx_priv_material_t *material_ptr = resolve(material);
    if (material_ptr == NULL || (int)mode < WGF_ALPHA_MODE_OPAQUE || mode > WGF_ALPHA_MODE_BLEND) return false;
    material_ptr->alpha_mode = mode;
    material_ptr->alpha_cutoff = cutoff < 0.0f ? 0.0f : cutoff;
    return true;
}

wgf_alpha_mode_t wgf_material_get_alpha_mode(wgf_material_t material)
{
    const wgf_gfx_priv_material_t *material_ptr = resolve(material);
    return material_ptr != NULL ? material_ptr->alpha_mode : WGF_ALPHA_MODE_OPAQUE;
}

float wgf_material_get_alpha_cutoff(wgf_material_t material)
{
    const wgf_gfx_priv_material_t *material_ptr = resolve(material);
    return material_ptr != NULL ? material_ptr->alpha_cutoff : 0.0f;
}

bool wgf_material_set_double_sided(wgf_material_t material, bool double_sided)
{
    wgf_gfx_priv_material_t *material_ptr = resolve(material);
    if (material_ptr == NULL) return false;
    material_ptr->double_sided = double_sided;
    return true;
}

bool wgf_material_is_double_sided(wgf_material_t material)
{
    const wgf_gfx_priv_material_t *material_ptr = resolve(material);
    return material_ptr != NULL && material_ptr->double_sided;
}

bool wgf_material_set_int(wgf_material_t material, const char *name, int value)
{
    wgf_gfx_priv_material_t *material_ptr = resolve(material);
    const param_t *param_ptr;
    int most;
    if (material_ptr != NULL && material_ptr->custom != NULL) { /* its shader's int, stored in a float's bits */
        float *values = material_ptr->custom->value(material_ptr, name, PARAM_INT, true);
        if (values != NULL) memcpy(values, &value, sizeof(value));
        return values != NULL;
    }
    param_ptr = lookup(material_ptr, name, PARAM_INT, PARAM_INT, true);
    if (param_ptr == NULL) return false;
    most = param_ptr->offset == offsetof(wgf_gfx_priv_material_t, tint_mask_channel) ? 3 : 1;
    if (value < 0 || value > most) { /* a channel, or a texture coordinate set */
        wgf_log_warn("wgf_gfx_material: '%s' is from 0 to %d, not %d", name, most, value);
        return false;
    }
    *(int *)((char *)material_ptr + param_ptr->offset) = value;
    return true;
}

int wgf_material_get_int(wgf_material_t material, const char *name)
{
    wgf_gfx_priv_material_t *material_ptr = resolve(material);
    const param_t *param_ptr;
    int value = 0;
    if (material_ptr != NULL && material_ptr->custom != NULL) {
        const float *values = material_ptr->custom->value(material_ptr, name, PARAM_INT, false);
        if (values != NULL) memcpy(&value, values, sizeof(value));
        return value;
    }
    param_ptr = lookup(material_ptr, name, PARAM_INT, PARAM_INT, false);
    return param_ptr != NULL ? *(const int *)((const char *)material_ptr + param_ptr->offset) : 0;
}

bool wgf_material_set_float(wgf_material_t material, const char *name, float value)
{
    float *values = lookup_values(material, name, PARAM_FLOAT, true);
    if (values == NULL) return false;
    values[0] = value;
    return true;
}

float wgf_material_get_float(wgf_material_t material, const char *name)
{
    const float *values = lookup_values(material, name, PARAM_FLOAT, false);
    return values != NULL ? values[0] : 0.0f;
}

bool wgf_material_set_vec2(wgf_material_t material, const char *name, float x, float y)
{
    float *values = lookup_values(material, name, PARAM_VEC2, true);
    if (values == NULL) return false;
    values[0] = x;
    values[1] = y;
    return true;
}

wgf_vec2_t wgf_material_get_vec2(wgf_material_t material, const char *name)
{
    const float *values = lookup_values(material, name, PARAM_VEC2, false);
    return values != NULL ? wgf_vec2_make(values[0], values[1]) : wgf_vec2_make(0.0f, 0.0f);
}

bool wgf_material_set_vec3(wgf_material_t material, const char *name, float x, float y, float z)
{
    float *values = lookup_values(material, name, PARAM_VEC3, true);
    if (values == NULL) return false;
    values[0] = x;
    values[1] = y;
    values[2] = z;
    return true;
}

wgf_vec3_t wgf_material_get_vec3(wgf_material_t material, const char *name)
{
    const float *values = lookup_values(material, name, PARAM_VEC3, false);
    return values != NULL ? wgf_vec3_make(values[0], values[1], values[2]) : wgf_vec3_make(0.0f, 0.0f, 0.0f);
}

bool wgf_material_set_vec4(wgf_material_t material, const char *name, float x, float y, float z, float w)
{
    float *values = lookup_values(material, name, PARAM_VEC4, true);
    if (values == NULL) return false;
    values[0] = x;
    values[1] = y;
    values[2] = z;
    values[3] = w;
    return true;
}

wgf_vec4_t wgf_material_get_vec4(wgf_material_t material, const char *name)
{
    const float *values = lookup_values(material, name, PARAM_VEC4, false);
    return values != NULL ? wgf_vec4_make(values[0], values[1], values[2], values[3])
                          : wgf_vec4_make(0.0f, 0.0f, 0.0f, 0.0f);
}

bool wgf_material_set_color(wgf_material_t material, const char *name, wgf_color_t color)
{
    wgf_gfx_priv_material_t *material_ptr = resolve(material);
    const param_t *param_ptr = NULL;
    float *values;
    if (material_ptr != NULL && material_ptr->custom != NULL) {
        values = material_ptr->custom->value(material_ptr, name, WGF_GFX_PRIV_MATERIAL_COLOR, true);
    } else {
        param_ptr = lookup(material_ptr, name, PARAM_VEC3, PARAM_VEC4, true);
        values = param_ptr != NULL ? (float *)((char *)material_ptr + param_ptr->offset) : NULL;
    }
    if (values == NULL) return false;
    values[0] = wgf_gfx_priv_srgb_to_linear((float)wgf_color_get_red(color) / 255.0f);
    values[1] = wgf_gfx_priv_srgb_to_linear((float)wgf_color_get_green(color) / 255.0f);
    values[2] = wgf_gfx_priv_srgb_to_linear((float)wgf_color_get_blue(color) / 255.0f);
    if (param_ptr == NULL || param_ptr->kind == PARAM_VEC4) {
        values[3] = (float)wgf_color_get_alpha(color) / 255.0f; /* alpha is linear */
    }
    return true;
}

wgf_color_t wgf_material_get_color(wgf_material_t material, const char *name)
{
    const float *values = lookup_values(material, name, PARAM_VEC4, false);
    float alpha = 1.0f;
    if (values != NULL) alpha = values[3];
    else values = lookup_values(material, name, PARAM_VEC3, false);
    if (values == NULL) return 0;
    alpha = alpha <= 0.0f ? 0.0f : (alpha >= 1.0f ? 1.0f : alpha);
    return wgf_color_make(linear_to_srgb(values[0]), linear_to_srgb(values[1]), linear_to_srgb(values[2]),
                          (unsigned char)(int)(alpha * 255.0f + 0.5f));
}

bool wgf_material_set_texture(wgf_material_t material, const char *name, wgf_texture_t texture)
{
    wgf_gfx_priv_material_texture_t *slot_ptr = lookup_texture(material, name, true, WGF_GFX_PRIV_MATERIAL_WANT_2D);
    if (slot_ptr == NULL) return false;
    if (texture != 0 && (WGF_CORE_PRIV_HANDLE_KIND(texture) != WGF_CORE_PRIV_HANDLE_KIND_TEXTURE ||
                         wgf_resource_get_status(texture) == WGF_RESOURCE_STATUS_NONE)) {
        wgf_log_warn("wgf_gfx_material: '%s' accepts a texture", name);
        return false;
    }
    if (slot_ptr->texture != texture) {
        if (texture != 0) wgf_gfx_priv_texture_retain(texture); /* before releasing, in case they're the same */
        if (slot_ptr->texture != 0) wgf_core_priv_resource_release(slot_ptr->texture);
        slot_ptr->texture = texture;
    }
    return true;
}

wgf_texture_t wgf_material_get_texture(wgf_material_t material, const char *name)
{
    const wgf_gfx_priv_material_texture_t *slot_ptr =
        lookup_texture(material, name, false, WGF_GFX_PRIV_MATERIAL_WANT_2D);
    return slot_ptr != NULL ? slot_ptr->texture : 0;
}

bool wgf_material_set_cubemap(wgf_material_t material, const char *name, wgf_cubemap_t cubemap)
{
    wgf_gfx_priv_material_texture_t *slot_ptr;
    if (cubemap != 0 && (WGF_CORE_PRIV_HANDLE_KIND(cubemap) != WGF_CORE_PRIV_HANDLE_KIND_CUBEMAP ||
                         wgf_resource_get_status(cubemap) == WGF_RESOURCE_STATUS_NONE)) {
        wgf_log_warn("wgf_material_set_cubemap: '%s' accepts a cubemap (wgf_cubemap_create)", name != NULL ? name : "");
        return false;
    }
    slot_ptr = lookup_texture(material, name, true, WGF_GFX_PRIV_MATERIAL_WANT_CUBE);
    if (slot_ptr == NULL) return false;
    if (slot_ptr->texture != cubemap) {
        if (cubemap != 0) wgf_core_priv_resource_retain(cubemap); /* before releasing, in case they're the same */
        if (slot_ptr->texture != 0) wgf_core_priv_resource_release(slot_ptr->texture);
        slot_ptr->texture = cubemap;
    }
    return true;
}

wgf_cubemap_t wgf_material_get_cubemap(wgf_material_t material, const char *name)
{
    const wgf_gfx_priv_material_texture_t *slot_ptr =
        lookup_texture(material, name, false, WGF_GFX_PRIV_MATERIAL_WANT_CUBE);
    return slot_ptr != NULL ? slot_ptr->texture : 0;
}

bool wgf_material_set_texture_sampling(wgf_material_t material, const char *name, wgf_texture_wrap_t wrap_u,
                                       wgf_texture_wrap_t wrap_v, wgf_texture_filter_t filter)
{
    wgf_gfx_priv_material_texture_t *texture_ptr =
        lookup_texture(material, name, true, WGF_GFX_PRIV_MATERIAL_WANT_EITHER);
    if (texture_ptr == NULL) return false;
    if ((int)wrap_u < WGF_TEXTURE_WRAP_REPEAT || wrap_u > WGF_TEXTURE_WRAP_MIRROR ||
        (int)wrap_v < WGF_TEXTURE_WRAP_REPEAT || wrap_v > WGF_TEXTURE_WRAP_MIRROR ||
        (int)filter < WGF_TEXTURE_FILTER_LINEAR || filter > WGF_TEXTURE_FILTER_LINEAR_NO_MIPMAPS) {
        return false;
    }
    texture_ptr->wrap_u = wrap_u;
    texture_ptr->wrap_v = wrap_v;
    texture_ptr->filter = filter;
    return true;
}

bool wgf_gfx_priv_material_set_texture_mipmaps(wgf_material_t material, const char *name, bool mipmaps)
{
    wgf_gfx_priv_material_texture_t *texture_ptr =
        lookup_texture(material, name, true, WGF_GFX_PRIV_MATERIAL_WANT_EITHER);
    if (texture_ptr == NULL) return false;
    texture_ptr->mipmaps = mipmaps;
    return true;
}

wgf_texture_wrap_t wgf_material_get_texture_wrap_u(wgf_material_t material, const char *name)
{
    const wgf_gfx_priv_material_texture_t *texture_ptr =
        lookup_texture(material, name, false, WGF_GFX_PRIV_MATERIAL_WANT_EITHER);
    return texture_ptr != NULL ? texture_ptr->wrap_u : WGF_TEXTURE_WRAP_REPEAT;
}

wgf_texture_wrap_t wgf_material_get_texture_wrap_v(wgf_material_t material, const char *name)
{
    const wgf_gfx_priv_material_texture_t *texture_ptr =
        lookup_texture(material, name, false, WGF_GFX_PRIV_MATERIAL_WANT_EITHER);
    return texture_ptr != NULL ? texture_ptr->wrap_v : WGF_TEXTURE_WRAP_REPEAT;
}

wgf_texture_filter_t wgf_material_get_texture_filter(wgf_material_t material, const char *name)
{
    const wgf_gfx_priv_material_texture_t *texture_ptr =
        lookup_texture(material, name, false, WGF_GFX_PRIV_MATERIAL_WANT_EITHER);
    return texture_ptr != NULL ? texture_ptr->filter : WGF_TEXTURE_FILTER_LINEAR;
}

/* ---- the application's creates: each its private function's result, its reference the
 * resource owner's where one is set (wgf_resource.h; WGF_API_CREATE) ---- */

wgf_material_t wgf_material_create(wgf_material_shading_t shading)
{
    return wgf_core_priv_resource_own(wgf_gfx_priv_material_create(shading));
}
