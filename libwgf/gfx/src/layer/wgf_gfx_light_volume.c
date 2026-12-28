#include "wgf_light_volume.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "layer/wgf_gfx_environment_priv.h"
#include "layer/wgf_gfx_light_volume_priv.h"
#include "layer/wgf_gfx_model_priv.h"
#include "material/wgf_gfx_material_priv.h"
#include "material/wgf_gfx_shader_priv.h"
#include "mesh/wgf_gfx_mesh_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "render/wgf_gfx_shader_warm_priv.h"
#include "render/wgf_gfx_twin_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_log.h"
#include "wgf_resource.h"

/* Light volumes: a grid over a box of a layer with the light of its still lights in it, baked once.
 *
 * A cell has the color of what arrives and which way it comes from, as one vector: two 3D textures of half floats,
 * read once each a pixel, half a cell off the surface so that a floor doesn't read what is under it. The vector's
 * length beside the color's brightness is how much of the light comes from one side, from none, light all around, to
 * all, a lamp's. The light on a surface is spread by it as Geomerics' reconstruction does (Hazel, "Reconstructing
 * Diffuse Lighting from Spherical Harmonic Data"): exact for a lamp facing the surface, and never below nothing.
 *
 * There is one way for the three colors, so a thing between lamps of different colors has their mix on every side. With
 * a way for each it has their own, for 12 numbers a cell in place of 6. But the reads are what costs: a third texture
 * took 1.1 to 1.5 ms more of the frame below, and a fourth, all of them of 32-bit texels, 1.9, whatever the arithmetic.
 *
 * The light is added to a lit shader's ambient light as its text is made, so the shaders that are there aren't
 * changed, and an application without a volume doesn't have any of it. In the ARPG's M5 at 1080p on an integrated GPU
 * (UHD 630), a frame of 31.3 ms takes 27.0 with 88 of its 100 lights so. */

#define MOST_CELLS 256 /* along a side: what every GPU of GL ES 3 has room for */

typedef struct wgf_gfx_priv_light_volume_t {
    wgf_actor_t actor; /* it */
    wgf_vec3_t size;
    int cells[3];
    /* the last bake: where the box was, its lights, and the textures' texels, retained for a context restored */
    wgf_vec3_t lo;
    wgf_actor_t *lights;
    int light_count;
    uint16_t *texels; /* the color's, then the way's */
    sg_image images[2];
    sg_view views[2];
    struct wgf_gfx_priv_light_volume_t *next;
} volume_t;

/* A baked volume in the frame. */
typedef struct record_t {
    const volume_t *volume; /* read while the draw is recorded alone */
    wgf_vec3_t lo, hi;
    sg_view views[2];
    float block[2][4]; /* the box's low corner, half a cell; and 1 over its size */
} record_t;

typedef struct lit_twin_t {
    uint32_t plain; /* the shader's it was made for */
    sg_shader_desc desc;
    char *text;
} lit_twin_t;

static struct {
    record_t records[WGF_GFX_PRIV_FRAME_VOLUMES];
    int count, first; /* the frame's so far, and the first of the layer's draw under way */
    struct {
        const char *at;
        bool lit;
    } texts[64]; /* custom shaders' */
    int text_count;
    sg_sampler sampler;
    sg_image dropped[2 * WGF_GFX_PRIV_LIGHT_VOLUMES]; /* destroyed once the frame that may show them is over */
    sg_view dropped_views[2 * WGF_GFX_PRIV_LIGHT_VOLUMES];
    int dropped_count;
    wgf_gfx_priv_twin_t pipelines[WGF_GFX_PRIV_PIPELINE_POOL_SIZE], shaders[WGF_GFX_PRIV_SHADER_POOL_SIZE];
    lit_twin_t *lit[WGF_GFX_PRIV_SHADER_POOL_SIZE]; /* each of `shaders`' */
    int pipeline_count, shader_count;
    volume_t *volumes; /* all there are */
} lv;

/* ------------------------------------------------------------ the shaders ---- */

/* GLSL 4.10 and GLSL ES 3.00 alike. */
static const char reading[] =
    "uniform highp vec4 wgf_volume[2];uniform highp sampler3D wgf_volume_color;uniform highp sampler3D wgf_volume_way;"
    "highp vec3 wgf_baked(highp vec3 at,highp vec3 n){"
    "at=(at+n*wgf_volume[0].w-wgf_volume[0].xyz)*wgf_volume[1].xyz;"
    "highp vec3 c=texture(wgf_volume_color,at).xyz;highp vec3 w=texture(wgf_volume_way,at).xyz;"
    "highp float l=length(w);highp float r=min(l/max(dot(c,vec3(.2126,.7152,.0722)),1e-6),1.);"
    "highp float k=(1.-r)/(1.+r);"
    "return c*(k+(1.-k)*(2.+2.*r)*pow(max(.5+.5*dot(w,n)/max(l,1e-6),0.),1.+2.*r));}";
static const char custom_lit[] =
    "highp vec3 wgf_lit(highp vec3 c,highp float m,highp float r,highp vec3 n){m=clamp(m,0.,1.);"
    "return wgf_lit_live(c,m,r,n)+wgf_baked(wgf_world_pos,n)*(c*(1.-m)+mix(vec3(.04),c,m));}";

/* `text` with the parts, each of `count` put in at its place in place of `cut` characters. */
typedef struct put_t {
    const char *at;
    size_t cut;
    const char *text;
    size_t length;
} put_t;

static char *put_in(const char *text, const put_t *parts, int count)
{
    size_t length = strlen(text) + 1, used = 0;
    char *out;
    int i;
    for (i = 0; i < count; i++) length += parts[i].length;
    out = (char *)malloc(length);
    if (out == NULL) return NULL;
    for (i = 0; i < count; i++) {
        const size_t before = (size_t)(parts[i].at - text);
        memcpy(out + used, text, before);
        used += before;
        memcpy(out + used, parts[i].text, parts[i].length);
        used += parts[i].length;
        text = parts[i].at + parts[i].cut;
    }
    strcpy(out + used, text);
    return out;
}

/* The end of the function whose text is from `at`: past its closing brace. */
static const char *end_of(const char *at)
{
    int depth = 0;
    for (; *at != '\0'; at++) {
        if (*at == '{') depth++;
        if (*at == '}' && --depth == 0) return at + 1;
    }
    return NULL;
}

/* One of the layer's: its ambient light, the second of its fs_scene, has the volume's added, by the normal that is
 * lit, which is `n` where a map or a decal bends it, or else what the front's or the back's was stored as. */
static char *patch_model(const char *fragment, const char *main_at)
{
    static const char ambient[] = "fs_scene[1].xyz", bent[] = "vec3 n=", facing[] = "gl_FrontFacing";
    const char *at = strstr(main_at, ambient), *name = "n", *from;
    size_t length = 1;
    char sum[96];
    put_t parts[2];
    if (at == NULL) return NULL;
    if (strstr(main_at, bent) == NULL) {
        const char *to = strstr(main_at, facing);
        while (to != NULL && to > main_at && *to != '=') to--;
        if (to == NULL || to == main_at) return NULL;
        for (from = to; from > main_at && from[-1] != ' '; from--) {}
        name = from;
        length = (size_t)(to - from);
    }
    if (length > 32) return NULL;
    snprintf(sum, sizeof(sum), "(fs_scene[1].xyz+wgf_baked(v_world_pos,%.*s))", (int)length, name);
    parts[0].at = main_at;
    parts[0].cut = 0;
    parts[0].text = reading;
    parts[0].length = sizeof(reading) - 1;
    parts[1].at = at;
    parts[1].cut = sizeof(ambient) - 1;
    parts[1].text = sum;
    parts[1].length = strlen(sum);
    return put_in(fragment, parts, 2);
}

/* A custom one's wgf_lit renamed, and after it one of the same name that calls it and adds the volume's light. */
static char *patch_custom(const char *fragment, const char *lit)
{
    const char *line = lit, *end = end_of(lit);
    put_t parts[3];
    if (end == NULL) return NULL;
    while (line > fragment && line[-1] != ';' && line[-1] != '}' && line[-1] != '\n') line--;
    parts[0].at = line;
    parts[0].cut = 0;
    parts[0].text = reading;
    parts[0].length = sizeof(reading) - 1;
    parts[1].at = lit + sizeof("wgf_lit") - 1;
    parts[1].cut = 0;
    parts[1].text = "_live";
    parts[1].length = sizeof("_live") - 1;
    parts[2].at = end;
    parts[2].cut = 0;
    parts[2].text = custom_lit;
    parts[2].length = sizeof(custom_lit) - 1;
    return put_in(fragment, parts, 3);
}

static char *patch(const char *fragment)
{
    const char *main_at = strstr(fragment, "void main()"), *lit = strstr(fragment, "wgf_lit(");
    if (main_at == NULL) return NULL;
    return lit != NULL ? patch_custom(fragment, lit) : patch_model(fragment, main_at);
}

static void describe(sg_shader_desc *desc)
{
    static const char *const names[2] = {"wgf_volume_color", "wgf_volume_way"};
    sg_shader_uniform_block *block = &desc->uniform_blocks[WGF_GFX_PRIV_LIGHT_VOLUME_BLOCK];
    int i, pair = 0;
    memset(block, 0, sizeof(*block));
    block->stage = SG_SHADERSTAGE_FRAGMENT;
    block->layout = SG_UNIFORMLAYOUT_STD140;
    block->size = sizeof(((record_t *)0)->block);
    block->glsl_uniforms[0].type = SG_UNIFORMTYPE_FLOAT4;
    block->glsl_uniforms[0].array_count = 2;
    block->glsl_uniforms[0].glsl_name = "wgf_volume";
    desc->samplers[WGF_GFX_PRIV_LIGHT_VOLUME_SAMPLER].stage = SG_SHADERSTAGE_FRAGMENT;
    desc->samplers[WGF_GFX_PRIV_LIGHT_VOLUME_SAMPLER].sampler_type = SG_SAMPLERTYPE_FILTERING;
    while (pair < SG_MAX_TEXTURE_SAMPLER_PAIRS &&
           desc->texture_sampler_pairs[pair].stage != SG_SHADERSTAGE_NONE) {
        pair++;
    }
    for (i = 0; i < 2 && pair + i < SG_MAX_TEXTURE_SAMPLER_PAIRS; i++) {
        sg_shader_texture_view *view = &desc->views[WGF_GFX_PRIV_LIGHT_VOLUME_VIEW + i].texture;
        sg_shader_texture_sampler_pair *both = &desc->texture_sampler_pairs[pair + i];
        view->stage = SG_SHADERSTAGE_FRAGMENT;
        view->image_type = SG_IMAGETYPE_3D;
        view->sample_type = SG_IMAGESAMPLETYPE_FLOAT;
        both->stage = SG_SHADERSTAGE_FRAGMENT;
        both->view_slot = (uint8_t)(WGF_GFX_PRIV_LIGHT_VOLUME_VIEW + i);
        both->sampler_slot = WGF_GFX_PRIV_LIGHT_VOLUME_SAMPLER;
        both->glsl_name = names[i];
    }
}

/* The twin of the shader `plain`, made from `*desc`, which its own replaces; SG_INVALID_ID while it is being built, or
 * where there isn't one. */
static uint32_t shader_twin(uint32_t plain, const sg_shader_desc **desc, bool now)
{
    wgf_gfx_priv_twin_t *twin = wgf_gfx_priv_twin_of(WGF_GFX_PRIV_TWIN_SHADER, lv.shaders, &lv.shader_count,
                                                     WGF_GFX_PRIV_SHADER_POOL_SIZE, plain);
    lit_twin_t *lit;
    int at;
    if (twin == NULL) return SG_INVALID_ID;
    at = (int)(twin - lv.shaders);
    if (lv.lit[at] == NULL) lv.lit[at] = (lit_twin_t *)calloc(1, sizeof(lit_twin_t));
    lit = lv.lit[at];
    if (lit == NULL) return SG_INVALID_ID;
    if (lit->plain != plain) {
        free(lit->text);
        lit->text = (*desc)->fragment_func.source != NULL ? patch((*desc)->fragment_func.source) : NULL;
        lit->plain = plain;
        lit->desc = **desc;
        lit->desc.fragment_func.source = lit->text;
        lit->desc.label = "wgf-baked";
        describe(&lit->desc);
    }
    if (lit->text == NULL) return SG_INVALID_ID;
    if (twin->twin == SG_INVALID_ID && (now || wgf_gfx_priv_shader_warm(lit->desc.vertex_func.source, lit->text))) {
        twin->twin = sg_make_shader(&lit->desc).id;
    }
    *desc = &lit->desc;
    return twin->twin;
}

static bool pipeline_twin(sg_pipeline *pipeline, const sg_shader_desc **desc, bool now)
{
    wgf_gfx_priv_twin_t *twin = wgf_gfx_priv_twin_of(WGF_GFX_PRIV_TWIN_PIPELINE, lv.pipelines, &lv.pipeline_count,
                                                     WGF_GFX_PRIV_PIPELINE_POOL_SIZE, pipeline->id);
    sg_pipeline_desc own;
    uint32_t shader;
    if (twin == NULL) return false;
    own = sg_query_pipeline_desc(*pipeline);
    shader = shader_twin(own.shader.id, desc, now); /* and its description */
    if (shader == SG_INVALID_ID) return false;
    if (twin->twin == SG_INVALID_ID) {
        own.shader.id = shader;
        own.label = "wgf-baked";
        twin->twin = sg_make_pipeline(&own).id;
    }
    pipeline->id = twin->twin;
    return sg_query_pipeline_state(*pipeline) == SG_RESOURCESTATE_VALID;
}

/* -------------------------------------------------------------- the draws ---- */

static void record(const volume_t *v)
{
    record_t *r = &lv.records[lv.count++];
    memset(r, 0, sizeof(*r));
    r->volume = v;
    r->lo = v->lo;
    r->hi = wgf_vec3_add(v->lo, v->size);
    r->views[0] = v->views[0];
    r->views[1] = v->views[1];
    r->block[0][0] = v->lo.x;
    r->block[0][1] = v->lo.y;
    r->block[0][2] = v->lo.z;
    r->block[0][3] = 0.5f * fminf(v->size.x / (float)v->cells[0],
                                  fminf(v->size.y / (float)v->cells[1], v->size.z / (float)v->cells[2]));
    r->block[1][0] = 1.0f / v->size.x;
    r->block[1][1] = 1.0f / v->size.y;
    r->block[1][2] = 1.0f / v->size.z;
}

static bool begin(wgf_actor_t layer)
{
    const volume_t *v;
    lv.first = lv.count;
    for (v = lv.volumes; v != NULL; v = v->next) {
        const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_silently(v->actor);
        if (v->views[0].id == SG_INVALID_ID || actor_ptr == NULL || !actor_ptr->visible || actor_ptr->disabled_tree ||
            wgf_gfx_priv_actor_get_root(v->actor) != layer) {
            continue;
        }
        if (lv.count == WGF_GFX_PRIV_FRAME_VOLUMES || lv.count - lv.first == WGF_GFX_PRIV_LIGHT_VOLUMES) break;
        record(v);
    }
    return lv.count > lv.first;
}

static void mark(wgf_gfx_priv_layer3d_light_t *light)
{
    int i, k;
    for (i = lv.first; i < lv.count; i++) {
        const volume_t *v = lv.records[i].volume;
        for (k = 0; k < v->light_count && v->lights[k] != light->actor; k++) {}
        if (k < v->light_count) light->volumes |= 1 << i;
    }
    if (light->volumes != 0) light->shadow_casting = false;
}

static bool within(const record_t *r, wgf_vec3_t lo, wgf_vec3_t hi)
{
    return lo.x <= r->hi.x && hi.x >= r->lo.x && lo.y <= r->hi.y && hi.y >= r->lo.y && lo.z <= r->hi.z &&
           hi.z >= r->lo.z;
}

/* Whether a custom material's shader calls wgf_lit: looked for once in each one's text, by where it is. */
static bool is_lit(const wgf_gfx_priv_material_t *material)
{
    const wgf_gfx_priv_shader_t *shader = wgf_gfx_priv_shader_get(material->shader);
    const sg_shader_desc *desc = shader != NULL ? shader->programs[WGF_GFX_PRIV_SHADER_PROGRAM_MODEL].desc : NULL;
    const char *text = desc != NULL ? desc->fragment_func.source : NULL;
    int i;
    if (text == NULL) return false;
    for (i = 0; i < lv.text_count; i++) {
        if (lv.texts[i].at == text) return lv.texts[i].lit;
    }
    if (lv.text_count == (int)(sizeof(lv.texts) / sizeof(lv.texts[0]))) lv.text_count = 0; /* and all again */
    lv.texts[lv.text_count].at = text;
    lv.texts[lv.text_count].lit = strstr(text, "wgf_lit(") != NULL;
    return lv.texts[lv.text_count++].lit;
}

static int choose(const wgf_gfx_priv_material_t *material, wgf_vec3_t lo, wgf_vec3_t hi)
{
    const wgf_vec3_t middle = wgf_vec3_scale(wgf_vec3_add(lo, hi), 0.5f);
    int i, reached = 0;
    if (material != NULL && (material->shading == WGF_MATERIAL_SHADING_UNLIT ||
                             (material->custom != NULL && !is_lit(material)))) {
        return 0;
    }
    for (i = lv.first; i < lv.count; i++) {
        if (within(&lv.records[i], middle, middle)) return i + 1;
        if (reached == 0 && within(&lv.records[i], lo, hi)) reached = i + 1;
    }
    return reached;
}

static void bind(int volume, sg_bindings *bindings)
{
    const record_t *r = &lv.records[volume - 1];
    bindings->views[WGF_GFX_PRIV_LIGHT_VOLUME_VIEW] = r->views[0];
    bindings->views[WGF_GFX_PRIV_LIGHT_VOLUME_VIEW + 1] = r->views[1];
    bindings->samplers[WGF_GFX_PRIV_LIGHT_VOLUME_SAMPLER] = lv.sampler;
    sg_apply_uniforms(WGF_GFX_PRIV_LIGHT_VOLUME_BLOCK, &SG_RANGE(r->block));
}

static bool apply(sg_pipeline plain, const sg_shader_desc *desc, int volume, sg_bindings *bindings,
                  const wgf_gfx_priv_fog_block_t *fog, bool now)
{
    if (!pipeline_twin(&plain, &desc, now)) return false;
    if (fog == NULL) sg_apply_pipeline(plain);
    else if (!wgf_gfx_priv_fog->apply(plain, desc, fog, WGF_GFX_PRIV_FOG_TO_COLOR, now)) return false;
    bind(volume, bindings);
    return true;
}

/* ---------------------------------------------------------------- the part ---- */

static void drop_now(void)
{
    int i;
    for (i = 0; i < lv.dropped_count; i++) {
        sg_destroy_view(lv.dropped_views[i]);
        sg_destroy_image(lv.dropped[i]);
    }
    lv.dropped_count = 0;
}

/* The volume's textures let go of, once the frame is over. */
static void drop(volume_t *v)
{
    int i;
    if (v->images[0].id == SG_INVALID_ID) return;
    if (lv.dropped_count + 2 > (int)(sizeof(lv.dropped) / sizeof(lv.dropped[0]))) drop_now();
    for (i = 0; i < 2; i++) {
        lv.dropped[lv.dropped_count] = v->images[i];
        lv.dropped_views[lv.dropped_count++] = v->views[i];
        v->images[i].id = v->views[i].id = SG_INVALID_ID;
    }
}

static bool upload(volume_t *v)
{
    const size_t cells = (size_t)v->cells[0] * (size_t)v->cells[1] * (size_t)v->cells[2];
    int i;
    if (lv.sampler.id == SG_INVALID_ID) {
        sg_sampler_desc sampler;
        memset(&sampler, 0, sizeof(sampler));
        sampler.min_filter = sampler.mag_filter = SG_FILTER_LINEAR;
        sampler.wrap_u = sampler.wrap_v = sampler.wrap_w = SG_WRAP_CLAMP_TO_EDGE;
        lv.sampler = sg_make_sampler(&sampler);
    }
    for (i = 0; i < 2; i++) {
        sg_image_desc image;
        sg_view_desc view;
        memset(&image, 0, sizeof(image));
        image.type = SG_IMAGETYPE_3D;
        image.width = v->cells[0];
        image.height = v->cells[1];
        image.num_slices = v->cells[2];
        image.pixel_format = SG_PIXELFORMAT_RGBA16F;
        image.data.ptr = v->texels + 4 * cells * (size_t)i;
        image.data.size = 4 * cells * sizeof(uint16_t);
        image.label = "wgf-light-volume";
        v->images[i] = sg_make_image(&image);
        memset(&view, 0, sizeof(view));
        view.texture.image = v->images[i];
        v->views[i] = sg_make_view(&view);
    }
    if (sg_query_view_state(v->views[0]) == SG_RESOURCESTATE_VALID &&
        sg_query_view_state(v->views[1]) == SG_RESOURCESTATE_VALID) {
        return true;
    }
    drop(v);
    return false;
}

static void end_frame(void)
{
    lv.count = lv.first = 0;
    lv.text_count = 0; /* a shader loaded again may be where another was */
    drop_now();
}

static void restore(void)
{
    volume_t *v;
    for (v = lv.volumes; v != NULL; v = v->next) {
        if (v->images[0].id == SG_INVALID_ID) continue;
        drop(v);
        (void)upload(v);
    }
}

static void stop(void)
{
    int i;
    drop_now();
    if (lv.sampler.id != SG_INVALID_ID) sg_destroy_sampler(lv.sampler);
    wgf_gfx_priv_twins_destroy(WGF_GFX_PRIV_TWIN_PIPELINE, lv.pipelines, lv.pipeline_count);
    wgf_gfx_priv_twins_destroy(WGF_GFX_PRIV_TWIN_SHADER, lv.shaders, lv.shader_count);
    for (i = 0; i < WGF_GFX_PRIV_SHADER_POOL_SIZE; i++) {
        if (lv.lit[i] == NULL) continue;
        free(lv.lit[i]->text);
        free(lv.lit[i]);
    }
    memset(&lv, 0, sizeof(lv));
    wgf_gfx_priv_light_volumes = NULL;
}

static wgf_core_priv_part_t part = {.name = "light volumes",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_LIGHT_VOLUMES,
                                    .end_frame = end_frame,
                                    .restore = restore,
                                    .stop = stop};

static const wgf_gfx_priv_light_volume_hooks_t hooks = {begin,    mark,  choose, patch,
                                                        describe, apply, bind};

static void free_actor(wgf_actor_t actor, wgf_gfx_priv_actor_t *actor_ptr)
{
    volume_t *v = actor_ptr->as.light_volume, **at = &lv.volumes;
    (void)actor;
    if (v == NULL) return;
    while (*at != NULL && *at != v) at = &(*at)->next;
    if (*at == v) *at = v->next;
    drop(v);
    free(v->lights);
    free(v->texels);
    free(v);
    actor_ptr->as.light_volume = NULL;
}

static const wgf_gfx_priv_actor_kind_t kind = {free_actor, NULL, NULL, NULL, NULL, NULL, NULL};

/* ------------------------------------------------------- what a bake reads ---- */

typedef struct found_t {
    wgf_gfx_priv_layer3d_light_t *lights;
    int light_count, light_capacity;
    wgf_gfx_priv_light_blocker_t *blockers;
    int blocker_count, blocker_capacity;
    bool pending, failed; /* a model still loading; no memory */
} found_t;

static bool grow(void **array, int *capacity, int need, size_t size)
{
    void *grown;
    int c = *capacity > 0 ? *capacity : 64;
    if (need <= *capacity) return true;
    while (c < need) c *= 2;
    grown = realloc(*array, size * (size_t)c);
    if (grown == NULL) return false;
    *array = grown;
    *capacity = c;
    return true;
}

/* A part of a model, its triangles. */
static void find_triangles(const wgf_gfx_priv_actor_t *actor_ptr, int primitive, wgf_mat4_t world, bool both,
                           found_t *found)
{
    const float *vertices = NULL;
    const uint32_t *indices = NULL;
    const float *m = world.m;
    const wgf_vec3_t x = wgf_vec3_make(m[0], m[1], m[2]), y = wgf_vec3_make(m[4], m[5], m[6]);
    const wgf_vec3_t z = wgf_vec3_make(m[8], m[9], m[10]);
    const bool mirrored = wgf_vec3_dot(wgf_vec3_cross(x, y), z) < 0.0f; /* its fronts are turned */
    int vertex_count = 0, index_count = 0, i, k;
    if (!wgf_gfx_priv_mesh_get_triangles(actor_ptr->as.model.mesh, primitive, &vertices, &vertex_count, &indices,
                                         &index_count)) {
        return;
    }
    if (!grow((void **)&found->blockers, &found->blocker_capacity, found->blocker_count + index_count / 3,
              sizeof(wgf_gfx_priv_light_blocker_t))) {
        found->failed = true;
        return;
    }
    for (i = 0; i + 2 < index_count; i += 3) {
        wgf_gfx_priv_light_blocker_t *t = &found->blockers[found->blocker_count++];
        wgf_vec3_t at[3];
        for (k = 0; k < 3; k++) {
            const float *v = vertices + (size_t)indices[i + k] * WGF_GFX_PRIV_MESH_VERTEX_FLOATS;
            at[k] = wgf_mat4_transform_point(world, wgf_vec3_make(v[0], v[1], v[2]));
        }
        t->corner = at[0];
        t->along = wgf_vec3_sub(at[mirrored ? 2 : 1], at[0]);
        t->across = wgf_vec3_sub(at[mirrored ? 1 : 2], at[0]);
        t->both = both;
    }
}

/* What stops light of a model: as a shadow's, but as it stands, so not what moves with joints. */
static void find_model(const wgf_gfx_priv_actor_t *actor_ptr, wgf_mat4_t world, found_t *found)
{
    const wgf_mesh_t mesh = actor_ptr->as.model.mesh;
    bool casts, receives;
    wgf_color_t tint = actor_ptr->as.model.tint;
    float value = 0.0f;
    int count, p;
    wgf_gfx_priv_model_shadow_settings(actor_ptr, &casts, &receives);
    if (mesh == 0 || !casts || actor_ptr->as.model.skin_root != 0 ||
        !wgf_gfx_priv_model_file_shown(actor_ptr, &tint, &value) || wgf_color_get_alpha(tint) < 255) {
        return;
    }
    if (wgf_resource_get_status(mesh) == WGF_RESOURCE_STATUS_PENDING) found->pending = true;
    if (actor_ptr->as.model.file_root || wgf_resource_get_status(mesh) != WGF_RESOURCE_STATUS_READY) return;
    count = wgf_gfx_priv_mesh_get_primitive_count(mesh);
    for (p = 0; p < count; p++) {
        wgf_gfx_priv_mesh_primitive_t primitive;
        const wgf_gfx_priv_material_t *material;
        if (!wgf_gfx_priv_mesh_get_primitive(mesh, p, &primitive)) continue;
        material = wgf_gfx_priv_material_get(wgf_gfx_priv_model_material(actor_ptr, mesh, primitive.material));
        if (material == NULL || material->alpha_mode == WGF_ALPHA_MODE_BLEND) continue;
        find_triangles(actor_ptr, p, world, material->double_sided, found);
    }
}

/* The lights and the models that shine and stand at and under `actor`. */
static void find(wgf_actor_t actor, found_t *found)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_silently(actor);
    int count, i;
    if (actor_ptr == NULL || !actor_ptr->enabled || actor_ptr->barren) return;
    if (actor_ptr->visible && actor_ptr->type == WGF_ACTOR_KIND_MODEL) {
        find_model(actor_ptr, wgf_gfx_priv_actor_get_world_matrix(actor), found);
    }
    if (actor_ptr->visible && actor_ptr->type == WGF_ACTOR_KIND_LIGHT && actor_ptr->as.light.baked &&
        actor_ptr->as.light.mask == -1 && actor_ptr->as.light.intensity > 0.0f) {
        if (!grow((void **)&found->lights, &found->light_capacity, found->light_count + 1,
                  sizeof(wgf_gfx_priv_layer3d_light_t))) {
            found->failed = true;
            return;
        }
        wgf_gfx_priv_light_resolve(actor_ptr, wgf_gfx_priv_actor_get_world_matrix(actor),
                                   &found->lights[found->light_count]);
        found->lights[found->light_count++].actor = actor;
    }
    count = wgf_actor_get_child_count(actor);
    for (i = 0; i < count; i++) find(wgf_actor_get_child(actor, i), found);
}

/* The bake's results, retained as the volume's in place of the last ones; false, and those left, without memory. */
static bool retain(volume_t *v, wgf_vec3_t lo, const found_t *found)
{
    const int cells = v->cells[0] * v->cells[1] * v->cells[2];
    wgf_gfx_priv_light_bake_t bake;
    float *color = (float *)malloc(8 * (size_t)cells * sizeof(float));
    uint16_t *texels = (uint16_t *)malloc(8 * (size_t)cells * sizeof(uint16_t));
    wgf_actor_t *lights = (wgf_actor_t *)malloc((size_t)(found->light_count + 1) * sizeof(wgf_actor_t));
    int i;
    memset(&bake, 0, sizeof(bake));
    bake.lights = found->lights;
    bake.light_count = found->light_count;
    bake.blockers = found->blockers;
    bake.blocker_count = found->blocker_count;
    bake.lo = lo;
    bake.size = v->size;
    memcpy(bake.cells, v->cells, sizeof(bake.cells));
    if (color == NULL || texels == NULL || lights == NULL ||
        !wgf_gfx_priv_light_volume_bake(&bake, color, color + 4 * (size_t)cells)) {
        free(color);
        free(texels);
        free(lights);
        return false;
    }
    for (i = 0; i < 8 * cells; i++) texels[i] = wgf_gfx_priv_environment_half_from_float(color[i]);
    for (i = 0; i < found->light_count; i++) lights[i] = found->lights[i].actor;
    free(color);
    free(v->texels);
    free(v->lights);
    v->texels = texels;
    v->lights = lights;
    v->light_count = found->light_count;
    v->lo = lo;
    return true;
}

/* ------------------------------------------------------------ public API ---- */

wgf_actor_t wgf_light_volume_create(float width, float height, float depth, float cell)
{
    const float size[3] = {width, height, depth};
    int cells[3], i;
    volume_t *v;
    wgf_actor_t actor;
    wgf_gfx_priv_actor_t *actor_ptr;
    for (i = 0; i < 3; i++) {
        if (!(size[i] > 0.0f) || !(cell > 0.0f) || !isfinite(size[i]) || !isfinite(cell) ||
            size[i] > cell * MOST_CELLS * 1.0001f) {
            wgf_log_error("wgf_light_volume_create: %g by %g by %g in cells of %g: each is above 0, and a side has %d "
                          "cells at most",
                          (double)width, (double)height, (double)depth, (double)cell, MOST_CELLS);
            return 0;
        }
        cells[i] = (int)ceilf(size[i] / cell - 1e-3f);
        cells[i] = cells[i] < 1 ? 1 : (cells[i] > MOST_CELLS ? MOST_CELLS : cells[i]);
    }
    v = (volume_t *)calloc(1, sizeof(*v));
    if (v == NULL) return 0;
    wgf_core_priv_part_install(&part);
    wgf_gfx_priv_light_volumes = &hooks;
    wgf_gfx_priv_actor_set_kind(WGF_ACTOR_KIND_LIGHT_VOLUME, &kind);
    actor = wgf_gfx_priv_actor_create(WGF_ACTOR_KIND_LIGHT_VOLUME);
    actor_ptr = wgf_gfx_priv_actor_of(actor);
    if (actor_ptr == NULL) {
        free(v);
        return 0;
    }
    v->size = wgf_vec3_make(width, height, depth);
    memcpy(v->cells, cells, sizeof(cells));
    v->actor = actor;
    v->next = lv.volumes;
    lv.volumes = v;
    actor_ptr->as.light_volume = v;
    return actor;
}

bool wgf_light_volume_bake(wgf_actor_t volume)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(volume);
    const char *why = NULL;
    volume_t *v = actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_LIGHT_VOLUME ? actor_ptr->as.light_volume
                                                                                      : NULL;
    wgf_actor_t root;
    found_t found;
    if (v == NULL) return false;
    root = wgf_gfx_priv_actor_get_root(volume);
    memset(&found, 0, sizeof(found));
    if (wgf_actor_get_kind(root) != WGF_ACTOR_KIND_LAYER3D) why = "it isn't on a 3D layer";
    else if (!wgf_gfx_priv_render_is_running() || !sg_query_pixelformat(SG_PIXELFORMAT_RGBA16F).filter) {
        why = "the GPU can't draw with it";
    } else {
        find(root, &found);
        if (found.pending) why = "a model of its layer is still loading";
        else if (found.failed) why = "there isn't enough memory";
        else if (found.light_count == 0) {
            drop(v);
            v->light_count = 0;
        } else {
            const wgf_vec3_t middle = wgf_mat4_get_translation(wgf_gfx_priv_actor_get_world_matrix(volume));
            if (!retain(v, wgf_vec3_sub(middle, wgf_vec3_scale(v->size, 0.5f)), &found)) {
                why = "there isn't enough memory";
            } else {
                drop(v);
                if (!upload(v)) why = "the GPU doesn't have room for it";
            }
        }
    }
    free(found.lights);
    free(found.blockers);
    if (why != NULL) wgf_log_error("wgf_light_volume_bake: %s", why);
    return why == NULL;
}
