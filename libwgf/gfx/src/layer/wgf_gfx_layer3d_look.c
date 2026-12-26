#include "wgf_layer3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "layer/wgf_gfx_layer3d_look_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "material/wgf_gfx_material_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "texture/wgf_gfx_texture_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_log.h"
#include "wgf_platform_priv.h"
#include "wgf_render.h"
#include "wgf_texture.h"

/* the shader's sources and reflection for the build's backend; a headless build's dummy
   backend accepts the GL one, which it only checks the layout of */
#if defined(SOKOL_DUMMY_BACKEND) && !defined(SOKOL_GLCORE)
#define SOKOL_GLCORE
#endif
#include "shaders/wgf_gfx_look.glsl.h"

/* A 3D layer's look: bloom, contrast, saturation, and a color filter. The layer's view of the screen is drawn
 * into a picture of its own, just as it is on the screen, but of 16-bit floats: colors added on one another past
 * white are retained, and so is how bright each part is, which the layer's shaders write as an alpha past 1
 * where the part isn't see-through (opaque_alpha, wgf_gfx_display.glsl), and the screen's image drops. What is
 * blended over such a part covers its brightness as it does its color. From those the bloom is made, a chain of
 * images each half the one before, and the picture is drawn onto the screen with it added, graded
 * (wgf_gfx_look.glsl).
 *
 * Every pipeline is made for the screen's format, and a pass into another requires its own: each one applied
 * while a picture is drawn is exchanged for its twin, the same but for its format, made the first time
 * (exchanged), so nothing that draws on a layer knows of this. A part of its own, the layer's hook, which the
 * first of these calls sets, so an application without them doesn't link any of it. */

#define MAX_LEVELS 7
#define LEAST_LEVEL 12 /* pixels: the chain ends before a level's shorter side is less */
#define PICTURE_FORMAT SG_PIXELFORMAT_RGBA16F

enum { PROGRAM_FIRST, PROGRAM_DOWN, PROGRAM_UP, PROGRAM_GLOW, PROGRAM_FINAL, PROGRAMS };

typedef struct target_t {
    wgf_texture_t texture;
    int width, height;
} target_t;

/* A view's images: the layer's picture, and its bloom's levels. */
typedef struct view_t {
    target_t picture, levels[MAX_LEVELS];
} view_t;

/* A pass of a view's look, drawn as the frame is. */
typedef struct step_t {
    int program;
    wgf_texture_t source, bloom;
    float texel[4], grade[4], tint[4];
    int viewport[4]; /* the last pass's: its width 0 for all of the target */
    bool turned;
} step_t;

typedef struct twin_t {
    uint32_t base; /* a pipeline's id, 0 for none */
    sg_pipeline twin;
} twin_t;

static struct {
    view_t *views;
    int view_count, view_capacity, used; /* `used`: this frame's */
    unsigned frame;
    step_t *steps;
    int step_count, step_capacity;
    sg_shader shaders[PROGRAMS];
    sg_pipeline pipelines[PROGRAMS];
    twin_t twins[WGF_GFX_PRIV_PIPELINE_POOL_SIZE];
    int twin_count;
} look;

/* --------------------------------------------------- the pictures' pipelines ---- */

/* `pipeline`'s twin for a picture's pass: itself where one can't be made. Few enough to look through. */
static sg_pipeline exchanged(sg_pipeline pipeline)
{
    sg_pipeline_desc desc;
    twin_t *slot = NULL;
    int i;
    for (i = 0; i < look.twin_count; i++) {
        if (look.twins[i].base == pipeline.id) return look.twins[i].twin;
    }
    for (i = 0; i < look.twin_count && slot == NULL; i++) { /* one whose own was destroyed, a custom shader's */
        const sg_pipeline base = {look.twins[i].base};
        if (sg_query_pipeline_state(base) == SG_RESOURCESTATE_INVALID) slot = &look.twins[i];
    }
    if (slot != NULL) {
        sg_destroy_pipeline(slot->twin);
    } else {
        if (look.twin_count == (int)(sizeof(look.twins) / sizeof(look.twins[0]))) return pipeline;
        slot = &look.twins[look.twin_count++];
    }
    desc = sg_query_pipeline_desc(pipeline);
    desc.colors[0].pixel_format = PICTURE_FORMAT;
    if (desc.colors[0].blend.enabled && desc.colors[0].blend.dst_factor_rgb == SG_BLENDFACTOR_ONE) {
        desc.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ZERO; /* added light: its alpha isn't brightness */
        desc.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE;
    }
    desc.label = "wgf-look-twin";
    slot->base = pipeline.id;
    slot->twin = sg_make_pipeline(&desc);
    return slot->twin;
}

/* The targets' hook: whether the pass that begins draws a picture. */
static void at_pass(wgf_texture_t target)
{
    int i;
    bool picture = false;
    for (i = 0; i < look.used && target != 0; i++) picture = picture || look.views[i].picture.texture == target;
    wgf_platform_priv_set_pipeline_exchange(picture ? exchanged : NULL);
}

/* ------------------------------------------------------------- the images ---- */

static void release_target(target_t *target)
{
    if (target->texture != 0) wgf_core_priv_resource_release(target->texture);
    memset(target, 0, sizeof(*target));
}

static bool ensure_target(target_t *target, int width, int height, bool plain)
{
    if (target->texture != 0 && target->width == width && target->height == height) return true;
    release_target(target);
    target->texture = wgf_gfx_priv_texture_create_target_of(width, height, PICTURE_FORMAT, plain);
    target->width = width;
    target->height = height;
    return target->texture != 0;
}

static view_t *next_view(void)
{
    if (look.used == look.view_capacity) {
        const int capacity = look.view_capacity > 0 ? look.view_capacity * 2 : 2;
        view_t *grown = (view_t *)realloc(look.views, sizeof(view_t) * (size_t)capacity);
        if (grown == NULL) return NULL;
        memset(grown + look.view_capacity, 0, sizeof(view_t) * (size_t)(capacity - look.view_capacity));
        look.views = grown;
        look.view_capacity = capacity;
    }
    if (look.used == look.view_count) look.view_count++;
    return &look.views[look.used++];
}

static void release_view(view_t *view)
{
    int i;
    release_target(&view->picture);
    for (i = 0; i < MAX_LEVELS; i++) release_target(&view->levels[i]);
}

/* Whether the GPU draws into such an image, with the screen's samples, and blends there. */
static bool supported(void)
{
    const sg_pixelformat_info info = sg_query_pixelformat(PICTURE_FORMAT);
    const int samples = sg_query_desc().environment.defaults.sample_count;
    static bool logged;
    if (info.render && info.blend && info.filter && (info.msaa || samples <= 1)) {
        return true;
    }
    if (!logged) wgf_log_warn("wgf_layer3d: the GPU can't draw into float images: bloom and grading aren't drawn");
    logged = true;
    return false;
}

/* -------------------------------------------------------------- the passes ---- */

static sg_backend shader_backend(void)
{
    const sg_backend backend = sg_query_backend();
    return backend == SG_BACKEND_DUMMY ? SG_BACKEND_GLCORE : backend;
}

static sg_pipeline pipeline_of(int program)
{
    if (look.pipelines[program].id == SG_INVALID_ID) {
        const sg_backend backend = shader_backend();
        sg_pipeline_desc desc;
        look.shaders[program] = sg_make_shader(program == PROGRAM_FIRST  ? look_first_shader_desc(backend)
                                               : program == PROGRAM_DOWN ? look_down_shader_desc(backend)
                                               : program == PROGRAM_UP   ? look_up_shader_desc(backend)
                                               : program == PROGRAM_GLOW ? look_glow_shader_desc(backend)
                                                                         : look_final_shader_desc(backend));
        memset(&desc, 0, sizeof(desc));
        desc.shader = look.shaders[program];
        if (program >= PROGRAM_GLOW) { /* onto the screen, or the screen effects' image of it */
            desc.depth.compare = SG_COMPAREFUNC_ALWAYS;
            desc.colors[0].blend.enabled = true;
            desc.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_ONE;
            desc.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            desc.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
            desc.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        } else {
            desc.sample_count = 1;
            desc.depth.pixel_format = SG_PIXELFORMAT_NONE;
            desc.colors[0].pixel_format = PICTURE_FORMAT;
        }
        if (program == PROGRAM_UP) { /* a share of the level under it */
            desc.colors[0].blend.enabled = true;
            desc.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
            desc.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            desc.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
            desc.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ZERO;
        }
        desc.label = "wgf-look";
        look.pipelines[program] = sg_make_pipeline(&desc);
    }
    return look.pipelines[program];
}

static sg_sampler linear_sampler(void)
{
    return wgf_gfx_priv_texture_sampler(WGF_TEXTURE_WRAP_CLAMP, WGF_TEXTURE_WRAP_CLAMP, WGF_TEXTURE_FILTER_LINEAR,
                                        false);
}

/* A step's pass, or its place in the screen's: a command's replay. */
static void draw_step(int index)
{
    const step_t *step = &look.steps[index];
    sg_bindings bindings;
    look_view_t view;
    sg_sampler sampler;
    int width, height;
    bool placeholder;
    memset(&bindings, 0, sizeof(bindings));
    memset(&view, 0, sizeof(view));
    view.clip[1] = step->turned ? -1.0f : 1.0f;
    if (!wgf_gfx_priv_texture_get_binding(step->source, &bindings.views[0], &sampler, &width, &height, &placeholder)) {
        return;
    }
    if (step->viewport[2] > 0) {
        sg_apply_viewport(step->viewport[0], step->viewport[1], step->viewport[2], step->viewport[3], true);
    }
    sg_apply_pipeline(pipeline_of(step->program));
    if (step->program >= PROGRAM_GLOW) {
        look_final_t params;
        if (!wgf_gfx_priv_texture_get_binding(step->bloom, &bindings.views[VIEW_bloom_tex], &sampler, &width, &height,
                                              &placeholder)) {
            return;
        }
        bindings.samplers[SMP_picture_smp] = bindings.samplers[SMP_bloom_smp] = linear_sampler();
        memcpy(params.grade, step->grade, sizeof(params.grade));
        memcpy(params.tint, step->tint, sizeof(params.tint));
        sg_apply_bindings(&bindings);
        sg_apply_uniforms(UB_look_view, &SG_RANGE(view));
        sg_apply_uniforms(UB_look_final, &SG_RANGE(params));
    } else {
        look_params_t params;
        bindings.samplers[SMP_look_smp] = linear_sampler();
        memcpy(params.texel, step->texel, sizeof(params.texel));
        sg_apply_bindings(&bindings);
        sg_apply_uniforms(UB_look_view, &SG_RANGE(view));
        sg_apply_uniforms(UB_look_params, &SG_RANGE(params));
    }
    sg_draw(0, 3, 1);
}

static step_t *new_step(int program, wgf_texture_t source)
{
    step_t *step;
    if (look.step_count == look.step_capacity) {
        const int capacity = look.step_capacity > 0 ? look.step_capacity * 2 : 32;
        step_t *grown = (step_t *)realloc(look.steps, sizeof(step_t) * (size_t)capacity);
        if (grown == NULL) return NULL;
        look.steps = grown;
        look.step_capacity = capacity;
    }
    step = &look.steps[look.step_count];
    memset(step, 0, sizeof(*step));
    step->program = program;
    step->source = source;
    return step;
}

/* A pass from `source` into `into`. */
static bool pass(int program, const target_t *source, const target_t *into, float threshold, float share)
{
    step_t *step = new_step(program, source->texture);
    if (step == NULL || !wgf_render_begin_target(into->texture)) return false;
    step->texel[0] = 1.0f / (float)source->width;
    step->texel[1] = 1.0f / (float)source->height;
    step->texel[2] = threshold;
    step->texel[3] = share;
    wgf_gfx_priv_render_add_command(draw_step, look.step_count++);
    wgf_render_end_target();
    return true;
}

/* The bloom of a view's picture, its first level the whole of it: false where there wasn't room. */
static bool make_bloom(view_t *view, float threshold, float radius, int tonemap)
{
    /* what share of each level is what is under it: some and not all, so each shows */
    const float share = 0.05f + 0.9f * radius;
    int width = view->picture.width / 2, height = view->picture.height / 2, count = 0, i; /* the first a quarter */
    while (count < MAX_LEVELS) {
        width = width > 1 ? width / 2 : 1;
        height = height > 1 ? height / 2 : 1;
        if (count > 0 && (width < height ? width : height) < LEAST_LEVEL) break;
        if (!ensure_target(&view->levels[count], width, height, true)) return false;
        count++;
    }
    for (i = 0; i < count; i++) {
        const target_t *source = i == 0 ? &view->picture : &view->levels[i - 1];
        if (!pass(i == 0 ? PROGRAM_FIRST : PROGRAM_DOWN, source, &view->levels[i], threshold, (float)tonemap)) {
            return false;
        }
    }
    for (i = count - 2; i >= 0; i--) {
        if (!pass(PROGRAM_UP, &view->levels[i + 1], &view->levels[i], 0.0f, share)) return false;
    }
    return true;
}

static bool graded(const wgf_gfx_priv_layer3d_t *set)
{
    return set->contrast != 1.0f || set->saturation != 1.0f ||
           (set->color_filter | wgf_color_make(0, 0, 0, 255)) != WGF_COLOR_WHITE;
}

static float linear(int channel)
{
    return wgf_gfx_priv_srgb_to_linear((float)channel / 255.0f);
}

/* The layer's hook: the screen's view of a layer with a look. */
static bool draw_look(wgf_actor_t layer, wgf_actor_t camera,
                      void (*draw)(wgf_actor_t layer, wgf_actor_t camera, bool screen))
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_silently(layer);
    const float scale = wgf_gfx_priv_layer3d_get_scale();
    wgf_gfx_priv_layer3d_t set;
    int viewport[4], width, height;
    bool blooming;
    view_t *view;
    step_t *step;
    if (actor_ptr == NULL || actor_ptr->type != WGF_ACTOR_KIND_LAYER3D ||
        wgf_actor_get_kind(camera) != WGF_ACTOR_KIND_CAMERA3D) {
        return false; /* drawn as it is, to be refused as it is */
    }
    set = actor_ptr->as.layer3d; /* by value: drawing may move the pool */
    if (set.bloom <= 0.0f && !graded(&set)) return false;
    if (!wgf_gfx_priv_is_in_frame() || wgf_gfx_priv_render_get_pass() != 0 || !supported()) return false;
    if (look.frame != wgf_gfx_priv_render_get_frame()) {
        look.frame = wgf_gfx_priv_render_get_frame();
        look.used = look.step_count = 0;
    }
    wgf_gfx_priv_render_get_visible_viewport(viewport);
    width = (int)lroundf((float)viewport[2] * scale);
    height = (int)lroundf((float)viewport[3] * scale);
    if (width < 1 || height < 1) return false;
    view = next_view();
    if (view == NULL || !ensure_target(&view->picture, width, height, false) ||
        !wgf_render_begin_target(view->picture.texture)) {
        return false;
    }
    wgf_gfx_priv_render_set_pass_hook(at_pass);
    draw(layer, camera, true);
    wgf_render_end_target();
    blooming = set.bloom > 0.0f && make_bloom(view, set.bloom_threshold, set.bloom_radius, set.tonemap);
    step = new_step(graded(&set) ? PROGRAM_FINAL : PROGRAM_GLOW, view->picture.texture);
    if (step == NULL) return true; /* out of memory: not drawn, rather than drawn twice */
    step->bloom = blooming ? view->levels[0].texture : view->picture.texture; /* one is always bound */
    step->grade[0] = blooming ? set.bloom : 0.0f;
    step->grade[1] = set.contrast;
    step->grade[2] = set.saturation;
    step->tint[0] = linear(wgf_color_get_red(set.color_filter));
    step->tint[1] = linear(wgf_color_get_green(set.color_filter));
    step->tint[2] = linear(wgf_color_get_blue(set.color_filter));
    memcpy(step->viewport, viewport, sizeof(step->viewport));
    step->turned = !wgf_gfx_priv_render_is_flipped(); /* the picture's top row is its first */
    wgf_gfx_priv_render_add_command(draw_step, look.step_count++);
    return true;
}

/* --------------------------------------------------------------- the part ---- */

static void end_frame(void)
{
    /* the images of views not drawn for a frame go: a layer whose look was turned off, or a second view's */
    const bool drawn = look.frame == wgf_gfx_priv_render_get_last_frame();
    int i;
    for (i = drawn ? look.used : 0; i < look.view_count; i++) release_view(&look.views[i]);
}

static void stop(void)
{
    int i;
    for (i = 0; i < look.view_count; i++) release_view(&look.views[i]);
    for (i = 0; i < look.twin_count; i++) sg_destroy_pipeline(look.twins[i].twin);
    for (i = 0; i < PROGRAMS; i++) { /* sokol_gfx is still up: gfx stops its parts first */
        if (look.pipelines[i].id != SG_INVALID_ID) sg_destroy_pipeline(look.pipelines[i]);
        if (look.shaders[i].id != SG_INVALID_ID) sg_destroy_shader(look.shaders[i]);
    }
    free(look.views);
    free(look.steps);
    memset(&look, 0, sizeof(look));
    wgf_gfx_priv_set_layer3d_look(NULL);
    wgf_gfx_priv_render_set_pass_hook(NULL);
    wgf_platform_priv_set_pipeline_exchange(NULL);
}

static wgf_core_priv_part_t part = {.name = "3d look",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_LOOK3D,
                                    .end_frame = end_frame,
                                    .stop = stop};

int wgf_gfx_priv_look_get_passes(void)
{
    return look.frame == wgf_gfx_priv_render_get_last_frame() ? look.step_count : 0;
}

/* ------------------------------------------------------------ public API ---- */

static wgf_gfx_priv_layer3d_t *layer_of_at(wgf_actor_t layer, const char *caller)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(layer, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_LAYER3D ? &actor_ptr->as.layer3d : NULL;
}
#define layer_of(...) layer_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

/* `value`, clamped to 0 .. `most`, stored in one of a layer's settings, `into` NULL where it isn't a layer. */
static bool store(float *into, float value, float most)
{
    if (into == NULL || !isfinite(value)) return false;
    *into = value < 0.0f ? 0.0f : (value > most ? most : value);
    wgf_core_priv_part_install(&part);
    wgf_gfx_priv_set_layer3d_look(draw_look);
    return true;
}

bool wgf_layer3d_set_bloom(wgf_actor_t layer, float strength)
{
    wgf_gfx_priv_layer3d_t *layer_ptr = layer_of(layer);
    return store(layer_ptr != NULL ? &layer_ptr->bloom : NULL, strength, INFINITY);
}

float wgf_layer3d_get_bloom(wgf_actor_t layer)
{
    const wgf_gfx_priv_layer3d_t *layer_ptr = layer_of(layer);
    return layer_ptr != NULL ? layer_ptr->bloom : 0.0f;
}

bool wgf_layer3d_set_bloom_threshold(wgf_actor_t layer, float brightness)
{
    wgf_gfx_priv_layer3d_t *layer_ptr = layer_of(layer);
    return store(layer_ptr != NULL ? &layer_ptr->bloom_threshold : NULL, brightness, INFINITY);
}

float wgf_layer3d_get_bloom_threshold(wgf_actor_t layer)
{
    const wgf_gfx_priv_layer3d_t *layer_ptr = layer_of(layer);
    return layer_ptr != NULL ? layer_ptr->bloom_threshold : 0.0f;
}

bool wgf_layer3d_set_bloom_radius(wgf_actor_t layer, float radius)
{
    wgf_gfx_priv_layer3d_t *layer_ptr = layer_of(layer);
    return store(layer_ptr != NULL ? &layer_ptr->bloom_radius : NULL, radius, 1.0f);
}

float wgf_layer3d_get_bloom_radius(wgf_actor_t layer)
{
    const wgf_gfx_priv_layer3d_t *layer_ptr = layer_of(layer);
    return layer_ptr != NULL ? layer_ptr->bloom_radius : 0.0f;
}

bool wgf_layer3d_set_contrast(wgf_actor_t layer, float contrast)
{
    wgf_gfx_priv_layer3d_t *layer_ptr = layer_of(layer);
    return store(layer_ptr != NULL ? &layer_ptr->contrast : NULL, contrast, INFINITY);
}

float wgf_layer3d_get_contrast(wgf_actor_t layer)
{
    const wgf_gfx_priv_layer3d_t *layer_ptr = layer_of(layer);
    return layer_ptr != NULL ? layer_ptr->contrast : 0.0f;
}

bool wgf_layer3d_set_saturation(wgf_actor_t layer, float saturation)
{
    wgf_gfx_priv_layer3d_t *layer_ptr = layer_of(layer);
    return store(layer_ptr != NULL ? &layer_ptr->saturation : NULL, saturation, INFINITY);
}

float wgf_layer3d_get_saturation(wgf_actor_t layer)
{
    const wgf_gfx_priv_layer3d_t *layer_ptr = layer_of(layer);
    return layer_ptr != NULL ? layer_ptr->saturation : 0.0f;
}

bool wgf_layer3d_set_color_filter(wgf_actor_t layer, wgf_color_t color)
{
    wgf_gfx_priv_layer3d_t *layer_ptr = layer_of(layer);
    if (layer_ptr == NULL) return false;
    layer_ptr->color_filter = color;
    wgf_core_priv_part_install(&part);
    wgf_gfx_priv_set_layer3d_look(draw_look);
    return true;
}

wgf_color_t wgf_layer3d_get_color_filter(wgf_actor_t layer)
{
    const wgf_gfx_priv_layer3d_t *layer_ptr = layer_of(layer);
    return layer_ptr != NULL ? layer_ptr->color_filter : 0;
}
