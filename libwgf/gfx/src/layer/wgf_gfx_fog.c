#include "wgf_layer3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "layer/wgf_gfx_fog_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "render/wgf_gfx_shader_warm_priv.h"
#include "wgf_color.h"
#include "wgf_core_part_priv.h"
#include "wgf_log.h"
#include "wgf_math_draw_trig_priv.h"

/* A 3D layer's fog: linear, exponential, and on the floor, each by itself, all that are enabled at once.
 *
 * A pixel's place is worked out from where it is in the pass and how deep, by the camera, so the fog requires
 * nothing of the shader it is put around (wrap), a model's, a particle's, or an application's own. What the shader
 * wrote is faded as it is shown, after the tone mapping, so what is far away ends as exactly the fog's color, which
 * a clear color or a background can match: the floor's first, then the exponential, then the linear, whose end
 * hides all. It is done at every pixel of a 3D layer, each as often as something is drawn there, so what a kind
 * requires is skipped where it is disabled, and the camera's part is worked out beforehand: at a whole screen of
 * the ARPG's M5, on an integrated GPU, a first version without either took 4.4 ms.
 *
 * The block, WGF_GFX_PRIV_FOG_VECTORS vec4s: the way to a pixel from the camera, as a base and what each of its
 * coordinates adds (0 to 3's xyz); how high the camera is over the floor's fog, linear's start, 1 over its length,
 * and exponential's density (their w); each fog's color, with the floor's density, 1 over its falloff, and its
 * falloff (4 to 6); and what is faded to, as a share of the color and what is added, and how much of the floor's
 * is under the camera (7). */

/* GLSL 4.10 and GLSL ES 3.00 alike. What a shader that isn't see-through writes past 1 as its alpha, how bright it
 * is, a bloom's (opaque_alpha, wgf_gfx_display.glsl), fades too. */
static const char before[] = "uniform highp vec4 wgf_fog[8];void wgf_unfogged()";
static const char after[] =
    "void main(){wgf_unfogged();"
    "highp vec3 to=(wgf_fog[0].xyz+wgf_fog[1].xyz*gl_FragCoord.x+wgf_fog[2].xyz*gl_FragCoord.y+"
    "wgf_fog[3].xyz*gl_FragCoord.z)/gl_FragCoord.w;"
    "highp float d=length(to);highp float left=1.;highp float kept;"
    "if(wgf_fog[4].w>0.){highp float up=abs(to.y)<.01?.01:to.y;highp float y=wgf_fog[0].w+up;"
    "y=y<0.?y:wgf_fog[6].w-wgf_fog[6].w*exp(-y*wgf_fog[5].w);"
    "kept=exp(-wgf_fog[4].w*d*(y-wgf_fog[7].z)/up);left*=kept;"
    "OUT.rgb=mix(wgf_fog[6].xyz*wgf_fog[7].x+wgf_fog[7].y,OUT.rgb,kept);}"
    "if(wgf_fog[3].w>0.){kept=exp(-d*wgf_fog[3].w);left*=kept;"
    "OUT.rgb=mix(wgf_fog[5].xyz*wgf_fog[7].x+wgf_fog[7].y,OUT.rgb,kept);}"
    "if(wgf_fog[2].w>0.){kept=1.-clamp((d-wgf_fog[1].w)*wgf_fog[2].w,0.,1.);left*=kept;"
    "OUT.rgb=mix(wgf_fog[4].xyz*wgf_fog[7].x+wgf_fog[7].y,OUT.rgb,kept);}"
    "if(OUT.a>1.)OUT.a=1.+(OUT.a-1.)*left;}\n";

typedef struct twin_t {
    uint32_t plain; /* a pipeline's or a shader's id, 0 none */
    uint32_t fogged;
} twin_t;

static struct {
    twin_t pipelines[WGF_GFX_PRIV_PIPELINE_POOL_SIZE], shaders[WGF_GFX_PRIV_SHADER_POOL_SIZE];
    int pipeline_count, shader_count;
} fog;

/* ------------------------------------------------------------ the shaders ---- */

/* The name of `text`'s output, its length into `length`: what is after the vec4 of its one "out". */
static const char *output_of(const char *text, size_t *length)
{
    const char *at = text;
    while ((at = strstr(at, "out ")) != NULL) {
        const char *end = strchr(at, ';'), *type = strstr(at, "vec4 ");
        const bool word = at == text || !(at[-1] == '_' || (at[-1] >= 'a' && at[-1] <= 'z'));
        if (word && end != NULL && type != NULL && type < end) {
            type += 5;
            *length = (size_t)(end - type);
            return type;
        }
        at += 4;
    }
    return NULL;
}

static char *wrap(const char *fragment)
{
    static const char entry[] = "void main()";
    const char *main_at = strstr(fragment, entry), *output, *from = after, *next;
    size_t name = 0, head, tail, used;
    char *text;
    output = output_of(fragment, &name);
    if (main_at == NULL || output == NULL) return NULL;
    head = (size_t)(main_at - fragment);
    tail = strlen(main_at + sizeof(entry) - 1);
    text = (char *)malloc(strlen(fragment) + sizeof(before) + sizeof(after) + 8 * name + 1);
    if (text == NULL) return NULL;
    memcpy(text, fragment, head);
    used = head;
    memcpy(text + used, before, sizeof(before) - 1);
    used += sizeof(before) - 1;
    memcpy(text + used, main_at + sizeof(entry) - 1, tail);
    used += tail;
    text[used++] = '\n';
    while ((next = strstr(from, "OUT")) != NULL) { /* the output by the shader's name for it */
        memcpy(text + used, from, (size_t)(next - from));
        used += (size_t)(next - from);
        memcpy(text + used, output, name);
        used += name;
        from = next + 3;
    }
    strcpy(text + used, from);
    return text;
}

static void describe(sg_shader_desc *desc)
{
    sg_shader_uniform_block *block = &desc->uniform_blocks[WGF_GFX_PRIV_FOG_BLOCK];
    memset(block, 0, sizeof(*block));
    block->stage = SG_SHADERSTAGE_FRAGMENT;
    block->layout = SG_UNIFORMLAYOUT_STD140;
    block->size = sizeof(float) * 4 * WGF_GFX_PRIV_FOG_VECTORS;
    block->glsl_uniforms[0].type = SG_UNIFORMTYPE_FLOAT4;
    block->glsl_uniforms[0].array_count = WGF_GFX_PRIV_FOG_VECTORS;
    block->glsl_uniforms[0].glsl_name = "wgf_fog";
}

/* `plain`'s place in `twins`: its own; one whose own was destroyed, a custom shader's loaded again; or a new one. */
static twin_t *twin_of(twin_t *twins, int *count, int most, uint32_t plain, bool (*gone)(uint32_t id),
                       void (*destroy)(uint32_t id))
{
    int i;
    for (i = 0; i < *count; i++) {
        if (twins[i].plain == plain) return &twins[i];
    }
    for (i = 0; i < *count; i++) {
        if (gone(twins[i].plain)) {
            destroy(twins[i].fogged);
            break;
        }
    }
    if (i == most) return NULL;
    if (i == *count) (*count)++;
    twins[i].plain = plain;
    twins[i].fogged = SG_INVALID_ID;
    return &twins[i];
}

static bool pipeline_gone(uint32_t id)
{
    const sg_pipeline pipeline = {id};
    return sg_query_pipeline_state(pipeline) == SG_RESOURCESTATE_INVALID;
}

static void destroy_pipeline(uint32_t id)
{
    const sg_pipeline pipeline = {id};
    sg_destroy_pipeline(pipeline);
}

static bool shader_gone(uint32_t id)
{
    const sg_shader shader = {id};
    return sg_query_shader_state(shader) == SG_RESOURCESTATE_INVALID;
}

static void destroy_shader(uint32_t id)
{
    const sg_shader shader = {id};
    sg_destroy_shader(shader);
}

/* The twin of the shader `plain` is made with; SG_INVALID_ID while it is being built, or where there isn't one. */
static uint32_t shader_twin(uint32_t plain, const sg_shader_desc *plain_desc, bool now)
{
    twin_t *twin = twin_of(fog.shaders, &fog.shader_count, WGF_GFX_PRIV_SHADER_POOL_SIZE, plain, shader_gone,
                           destroy_shader);
    sg_shader_desc desc;
    char *text;
    if (twin == NULL || twin->fogged != SG_INVALID_ID || plain_desc == NULL) {
        return twin != NULL ? twin->fogged : SG_INVALID_ID;
    }
    desc = *plain_desc;
    text = desc.fragment_func.source != NULL ? wrap(desc.fragment_func.source) : NULL;
    if (text == NULL) return SG_INVALID_ID;
    if (now || wgf_gfx_priv_shader_warm(desc.vertex_func.source, text)) {
        desc.fragment_func.source = text;
        desc.label = "wgf-fogged";
        describe(&desc);
        twin->fogged = sg_make_shader(&desc).id;
    }
    free(text);
    return twin->fogged;
}

static void send(const wgf_gfx_priv_fog_block_t *values, wgf_gfx_priv_fog_to_t to)
{
    wgf_gfx_priv_fog_block_t block = *values;
    block.v[7][0] = to == WGF_GFX_PRIV_FOG_TO_COLOR ? 1.0f : 0.0f;
    block.v[7][1] = to == WGF_GFX_PRIV_FOG_TO_HALF ? 0.5f : 0.0f;
    sg_apply_uniforms(WGF_GFX_PRIV_FOG_BLOCK, &SG_RANGE(block));
}

static bool apply(sg_pipeline plain, const sg_shader_desc *desc, const wgf_gfx_priv_fog_block_t *values,
                  wgf_gfx_priv_fog_to_t to, bool now)
{
    twin_t *twin = twin_of(fog.pipelines, &fog.pipeline_count, WGF_GFX_PRIV_PIPELINE_POOL_SIZE, plain.id,
                           pipeline_gone, destroy_pipeline);
    sg_pipeline fogged;
    if (twin == NULL) return false;
    if (twin->fogged == SG_INVALID_ID) {
        sg_pipeline_desc pipeline = sg_query_pipeline_desc(plain);
        const uint32_t shader = shader_twin(pipeline.shader.id, desc, now);
        if (shader == SG_INVALID_ID) return false;
        pipeline.shader.id = shader;
        pipeline.label = "wgf-fogged";
        twin->fogged = sg_make_pipeline(&pipeline).id;
    }
    fogged.id = twin->fogged;
    if (sg_query_pipeline_state(fogged) != SG_RESOURCESTATE_VALID) return false;
    sg_apply_pipeline(fogged);
    send(values, to);
    return true;
}

/* -------------------------------------------------------------- the values ---- */

static void store_color(wgf_color_t color, float out[4])
{
    out[0] = (float)wgf_color_get_red(color) / 255.0f;
    out[1] = (float)wgf_color_get_green(color) / 255.0f;
    out[2] = (float)wgf_color_get_blue(color) / 255.0f;
}

static void store_way(wgf_vec3_t way, float out[4])
{
    out[0] = way.x;
    out[1] = way.y;
    out[2] = way.z;
}

/* How much of the floor's fog is below a point `y` over its height, counted from there, as thick as the fog
 * itself where it is whole. */
static float under(float y, float falloff)
{
    return y < 0.0f ? y : falloff * (1.0f - expf(-y / falloff));
}

static bool fill(const wgf_gfx_priv_layer3d_t *layer, const wgf_gfx_priv_shadow_camera_t *camera, float far_z,
                 const int viewport[4], int pass_height, bool flipped, wgf_gfx_priv_fog_block_t *block)
{
    const wgf_gfx_priv_fog_t *f = &layer->fog;
    const wgf_vec3_t forward = camera->forward, side = wgf_vec3_normalize(wgf_vec3_cross(forward, camera->up));
    const wgf_vec3_t over = wgf_vec3_cross(side, forward);
    const float half_height = camera->orthographic ? camera->ortho_height * 0.5f : draw_tan(camera->fov * 0.5f);
    const float half_width = half_height * camera->aspect;
    /* the pass's pixels from its bottom, as GL counts them, to -1 .. 1 across what the camera sees */
    const float left = (float)viewport[0], bottom = (float)(pass_height - viewport[1] - viewport[3]);
    const float x = 2.0f / (float)(viewport[2] > 0 ? viewport[2] : 1);
    const float y = 2.0f / (float)(viewport[3] > 0 ? viewport[3] : 1) * (flipped ? -1.0f : 1.0f);
    const float x0 = -1.0f - left * x, y0 = (flipped ? 1.0f : -1.0f) - bottom * y;
    wgf_vec3_t base = wgf_vec3_add(wgf_vec3_scale(side, half_width * x0), wgf_vec3_scale(over, half_height * y0));
    float(*out)[4] = block->v;
    if (!f->linear && !f->exponential && !f->floor) return false;
    memset(block, 0, sizeof(*block));
    /* in perspective all of it is times how deep the pixel is, which is 1 over gl_FragCoord's w; without, w is 1,
       and the depth is even between the two planes */
    base = wgf_vec3_add(base, wgf_vec3_scale(forward, camera->orthographic ? camera->near_z : 1.0f));
    store_way(base, out[0]);
    store_way(wgf_vec3_scale(side, half_width * x), out[1]);
    store_way(wgf_vec3_scale(over, half_height * y), out[2]);
    if (camera->orthographic) store_way(wgf_vec3_scale(forward, far_z - camera->near_z), out[3]);
    if (f->linear) {
        out[1][3] = f->linear_start;
        out[2][3] = 1.0f / (f->linear_end - f->linear_start);
    }
    if (f->exponential) out[3][3] = f->exponential_density;
    store_color(f->linear_color, out[4]);
    store_color(f->exponential_color, out[5]);
    store_color(f->floor_color, out[6]);
    if (f->floor) {
        const float falloff = f->floor_falloff > 1e-3f ? f->floor_falloff : 1e-3f; /* 0: a flat top */
        out[0][3] = camera->position.y - f->floor_height;
        out[4][3] = f->floor_density;
        out[5][3] = 1.0f / falloff;
        out[6][3] = falloff;
        out[7][2] = under(out[0][3], falloff);
    }
    return true;
}

/* The shader's own arithmetic. */
static wgf_color_t fade(const wgf_gfx_priv_fog_block_t *values, wgf_vec3_t offset, wgf_color_t color)
{
    const float d = wgf_vec3_length(offset), up = fabsf(offset.y) < 0.01f ? 0.01f : offset.y;
    const float along = (d - values->v[1][3]) * values->v[2][3];
    float hidden[3] = {0.0f, 1.0f - expf(-d * values->v[3][3]), fminf(fmaxf(along, 0.0f), 1.0f)}; /* as it is laid */
    float out[3] = {(float)wgf_color_get_red(color), (float)wgf_color_get_green(color),
                    (float)wgf_color_get_blue(color)};
    int kind, k;
    if (values->v[4][3] > 0.0f) {
        hidden[0] = 1.0f - expf(-values->v[4][3] * d *
                                (under(values->v[0][3] + up, values->v[6][3]) - values->v[7][2]) / up);
    }
    for (kind = 0; kind < 3; kind++) {
        for (k = 0; k < 3; k++) out[k] += (values->v[6 - kind][k] * 255.0f - out[k]) * hidden[kind];
    }
    return wgf_color_make((int)(out[0] + 0.5f), (int)(out[1] + 0.5f), (int)(out[2] + 0.5f),
                          (int)wgf_color_get_alpha(color));
}

/* ---------------------------------------------------------------- the part ---- */

static void stop(void)
{
    int i;
    for (i = 0; i < fog.pipeline_count; i++) destroy_pipeline(fog.pipelines[i].fogged);
    for (i = 0; i < fog.shader_count; i++) destroy_shader(fog.shaders[i].fogged);
    memset(&fog, 0, sizeof(fog));
    wgf_gfx_priv_fog = NULL;
    wgf_gfx_priv_fog_now = NULL;
}

static wgf_core_priv_part_t part = {.name = "fog",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_FOG,
                                    .stop = stop};

static const wgf_gfx_priv_fog_hooks_t hooks = {fill, wrap, describe, apply, send, fade};

/* ------------------------------------------------------------ public API ---- */

static wgf_gfx_priv_fog_t *fog_of_at(wgf_actor_t layer, const char *caller)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(layer, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_LAYER3D ? &actor_ptr->as.layer3d.fog : NULL;
}
#define fog_of(...) fog_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

static bool set_enabled(bool *kind, bool enabled)
{
    if (kind == NULL) return false;
    *kind = enabled;
    wgf_core_priv_part_install(&part);
    wgf_gfx_priv_fog = &hooks;
    return true;
}

bool wgf_layer3d_set_linear_fog(wgf_actor_t layer, wgf_color_t color, float start, float end)
{
    wgf_gfx_priv_fog_t *f = fog_of(layer);
    if (f == NULL) return false;
    if (!isfinite(start) || !isfinite(end) || start < 0.0f || end <= start) {
        wgf_log_error("wgf_layer3d_set_linear_fog: from %g to %g: the start is 0 or more, and the end farther",
                      (double)start, (double)end);
        return false;
    }
    f->linear_color = color;
    f->linear_start = start;
    f->linear_end = end;
    return true;
}

wgf_color_t wgf_layer3d_get_linear_fog_color(wgf_actor_t layer)
{
    const wgf_gfx_priv_fog_t *f = fog_of(layer);
    return f != NULL ? f->linear_color : 0;
}

float wgf_layer3d_get_linear_fog_start(wgf_actor_t layer)
{
    const wgf_gfx_priv_fog_t *f = fog_of(layer);
    return f != NULL ? f->linear_start : 0.0f;
}

float wgf_layer3d_get_linear_fog_end(wgf_actor_t layer)
{
    const wgf_gfx_priv_fog_t *f = fog_of(layer);
    return f != NULL ? f->linear_end : 0.0f;
}

bool wgf_layer3d_set_linear_fog_enabled(wgf_actor_t layer, bool enabled)
{
    wgf_gfx_priv_fog_t *f = fog_of(layer);
    return set_enabled(f != NULL ? &f->linear : NULL, enabled);
}

bool wgf_layer3d_is_linear_fog_enabled(wgf_actor_t layer)
{
    const wgf_gfx_priv_fog_t *f = fog_of(layer);
    return f != NULL && f->linear;
}

bool wgf_layer3d_set_exponential_fog(wgf_actor_t layer, wgf_color_t color, float density)
{
    wgf_gfx_priv_fog_t *f = fog_of(layer);
    if (f == NULL || !isfinite(density)) return false;
    f->exponential_color = color;
    f->exponential_density = fmaxf(density, 0.0f);
    return true;
}

wgf_color_t wgf_layer3d_get_exponential_fog_color(wgf_actor_t layer)
{
    const wgf_gfx_priv_fog_t *f = fog_of(layer);
    return f != NULL ? f->exponential_color : 0;
}

float wgf_layer3d_get_exponential_fog_density(wgf_actor_t layer)
{
    const wgf_gfx_priv_fog_t *f = fog_of(layer);
    return f != NULL ? f->exponential_density : 0.0f;
}

bool wgf_layer3d_set_exponential_fog_enabled(wgf_actor_t layer, bool enabled)
{
    wgf_gfx_priv_fog_t *f = fog_of(layer);
    return set_enabled(f != NULL ? &f->exponential : NULL, enabled);
}

bool wgf_layer3d_is_exponential_fog_enabled(wgf_actor_t layer)
{
    const wgf_gfx_priv_fog_t *f = fog_of(layer);
    return f != NULL && f->exponential;
}

bool wgf_layer3d_set_floor_fog(wgf_actor_t layer, wgf_color_t color, float density, float height, float falloff)
{
    wgf_gfx_priv_fog_t *f = fog_of(layer);
    if (f == NULL || !isfinite(density) || !isfinite(height) || !isfinite(falloff)) return false;
    f->floor_color = color;
    f->floor_density = fmaxf(density, 0.0f);
    f->floor_height = height;
    f->floor_falloff = fmaxf(falloff, 0.0f);
    return true;
}

wgf_color_t wgf_layer3d_get_floor_fog_color(wgf_actor_t layer)
{
    const wgf_gfx_priv_fog_t *f = fog_of(layer);
    return f != NULL ? f->floor_color : 0;
}

float wgf_layer3d_get_floor_fog_density(wgf_actor_t layer)
{
    const wgf_gfx_priv_fog_t *f = fog_of(layer);
    return f != NULL ? f->floor_density : 0.0f;
}

float wgf_layer3d_get_floor_fog_height(wgf_actor_t layer)
{
    const wgf_gfx_priv_fog_t *f = fog_of(layer);
    return f != NULL ? f->floor_height : 0.0f;
}

float wgf_layer3d_get_floor_fog_falloff(wgf_actor_t layer)
{
    const wgf_gfx_priv_fog_t *f = fog_of(layer);
    return f != NULL ? f->floor_falloff : 0.0f;
}

bool wgf_layer3d_set_floor_fog_enabled(wgf_actor_t layer, bool enabled)
{
    wgf_gfx_priv_fog_t *f = fog_of(layer);
    return set_enabled(f != NULL ? &f->floor : NULL, enabled);
}

bool wgf_layer3d_is_floor_fog_enabled(wgf_actor_t layer)
{
    const wgf_gfx_priv_fog_t *f = fog_of(layer);
    return f != NULL && f->floor;
}
