#include "wgf_layer3d.h"
#include "wgf_render.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "draw/wgf_gfx_draw3d_priv.h"
#include "material/wgf_gfx_material_priv.h"
#include "mesh/wgf_gfx_mesh_priv.h"
#include "mesh/wgf_gfx_mesh_record_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "layer/wgf_gfx_layer3d_shader_priv.h"
#include "render/wgf_gfx_shader_warm_priv.h"
#include "layer/wgf_gfx_environment_priv.h"
#include "layer/wgf_gfx_model_priv.h"
#include "layer/wgf_gfx_outline_priv.h"
#include "layer/wgf_gfx_shadow_priv.h"
#include "sprite/wgf_gfx_sprite3d_priv.h"
#include "layer/wgf_gfx_layer3d_draw_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "layer/wgf_gfx_light_cells_priv.h"
#include "texture/wgf_gfx_texture_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_core_time_priv.h"
#include "wgf_light.h"
#include "wgf_log.h"
#include "wgf_model.h"
#include "wgf_resource.h"

/* the shader's sources and reflection for the build's backend; a headless build's
   dummy backend accepts the GL one, which it only checks the layout of */
#if defined(SOKOL_DUMMY_BACKEND) && !defined(SOKOL_GLCORE)
#define SOKOL_GLCORE
#endif
#include "shaders/wgf_gfx_model.glsl.h"
#include "wgf_math_draw_trig_priv.h"
#include "wgf_platform_priv.h"

/* Layers: libwgt's scene, without its picking. A draw walks the layer's tree as it is
 * now -- its lights (the first 16 that cast shadows each given a slot of the frame's shadow
 * map), then its models, each part of a model's mesh an item: placed, culled against the
 * camera's view (a caster out of view retained for the shadow pass alone when its shadow
 * reaches the view), given its lights; the opaque ones sorted to bring alike ones together,
 * the see-through ones back to front -- and records the items, as a command of the frame's
 * (render/wgf_gfx_render_commands.c).
 *
 * Skinning, libwgt's (wgrender-c's joint texture): a skinned part of a file's node is placed
 * by its file's root and posed on the GPU by its skin's joints, whose matrices -- each joint
 * actor's world taken into the root's space, times its inverse bind matrix -- are written
 * once a frame for each root's skin the first time one of its parts is drawn, all of the
 * frame's in one RGBA32F texture uploaded as the frame flushes, the part's record saying
 * where its skin's begin; so a hundred robots of one file at a hundred poses are one upload
 * and, a part at a time, one instanced draw. A skinned part is culled by the box its joints
 * bound (libwgt's joint bounds).
 *
 * Instancing, libwgt's (wgrender's phase 2), with no API: each item's placement, its
 * normals' matrix, its tint, and whether it mirrors are its record, numbered in drawing order in an
 * RGBA32F texture written whole as the frame flushes (wgf_gfx_instance.glsl); the opaque
 * items, which depth testing allows to be drawn in any order, are sorted by a hash of what a
 * draw sets outside the record -- material, mesh and primitive, the pipeline (blended,
 * double sided, mirrored), shadows received, the lights selected -- and a run of items equal
 * on all of it, compared exactly, goes up as one draw; see-through items preserve their order,
 * and only neighbours alike share a draw. Before the frame's pass the shadow part, when a
 * light casts, draws the first such draw's casters into its map from the same records
 * (wgf_gfx_shadow.c); then the command draws the items with sokol_gfx, between the
 * immediate mode drawn before and after the layer, its background first. An environment's
 * lighting and background are the environment part's (wgf_gfx_environment.c), reached
 * through its hooks: an application with
 * none doesn't link any of it. A part, installed by the first layer made: its end of frame
 * forgets the frame's items, and its stop frees its pipelines and default textures. */

typedef wgf_gfx_priv_layer3d_item_t item_t;

typedef wgf_gfx_priv_layer3d_draw_t layer_draw_t;

/* A text waiting for the sort: what its side layer is recorded from. */
typedef struct text_record_t {
    wgf_actor_t actor;
    wgf_mat4_t plane;
} text_record_t;

/* A see-through sprite waiting for the sort: what it records into the batch. */
typedef struct sprite_record_t {
    wgf_gfx_priv_sprite_quad_t quad;
    sg_view view;
    sg_sampler sampler;
    int mode; /* wgf_alpha_mode_t */
} sprite_record_t;

static wgf_gfx_priv_layer3d_frame_t frame;

/* What the sort orders an item by (sort_items, below), and its room, retained between frames. */
typedef struct sort_key_t {
    float depth;
    int order;
    uint64_t group;
    int item;
    bool blended, additive;
    float nearest; /* an opaque one's group's nearest depth */
} sort_key_t;

/* The actors gather found that a visitor draws, each with its record and its world matrix,
 * in the walk's order. Its room is retained between frames. Drawing doesn't create an actor, so a
 * record stays where gather found it until the draw ends. */
typedef struct seen_t {
    wgf_actor_t actor;
    const wgf_gfx_priv_actor_t *actor_ptr;
    wgf_mat4_t world;
} seen_t;

static struct {
    seen_t *actors;
    int count, capacity;
} seen;

static struct {
    sort_key_t *keys, *spare; /* spare: the merge's */
    int capacity;
} sorting;

#define INSTANCE_TEXELS 8
#define INSTANCES_PER_ROW 128
#define INSTANCE_TEXTURE_WIDTH (INSTANCES_PER_ROW * INSTANCE_TEXELS)
#define INSTANCE_FLOATS (INSTANCE_TEXELS * 4)
#define JOINT_TEXELS 3 /* a joint matrix's rows 0..2 */
#define JOINTS_PER_ROW 256
#define JOINT_TEXTURE_WIDTH (JOINTS_PER_ROW * JOINT_TEXELS)
#define JOINT_FLOATS (JOINT_TEXELS * 4)
#define BLOB_WIDER 1.7f /* a blob past the size it stands for: its outer part fades out */

static wgf_gfx_priv_environment_hooks_t environment_hooks; /* the environment part's, once installed */
/* What converts a sprite with a material into an item, wgf_gfx_sprite_material.c's once a sprite is
 * given one: a layer whose sprites don't have one doesn't link any of it. */
static wgf_gfx_priv_sprite_item_t material_sprite_item;
/* What cuts a nine-slice sprite into its pieces, wgf_gfx_sprite_nine3d.c's once a sprite is
 * given borders. */
static wgf_gfx_priv_sprite_nine_t sprite_nine;
/* What draws a view at the 3D scale, wgf_gfx_layer3d_scale.c's once the scale is set. */
static wgf_gfx_priv_layer3d_scaled_t layer3d_scaled;
/* render's depth clear (wgf_gfx_render_clear_depth.c), set by the first layer set to clear it, so
   an application that doesn't doesn't link it */
static void (*clear_depth)(void);
static wgf_gfx_priv_self_drawn_t emitters_drawn, trails_drawn; /* the particles' and the trails' parts', once
                                                                 installed */

void wgf_gfx_priv_set_sprite_item(wgf_gfx_priv_sprite_item_t fill)
{
    material_sprite_item = fill;
}

void wgf_gfx_priv_set_sprite_nine(wgf_gfx_priv_sprite_nine_t cut)
{
    sprite_nine = cut;
}

void wgf_gfx_priv_set_layer3d_scaled(wgf_gfx_priv_layer3d_scaled_t scaled)
{
    layer3d_scaled = scaled;
}

static wgf_gfx_priv_layer3d_scaled_t layer3d_look; /* wgf_gfx_layer3d_look.c's */
static float layer3d_scale = 1.0f;
static int layer3d_samples; /* 0: the screen's */

void wgf_gfx_priv_layer3d_set_scale(float scale)
{
    layer3d_scale = scale;
}

float wgf_gfx_priv_layer3d_get_scale(void)
{
    return layer3d_scale;
}

void wgf_gfx_priv_layer3d_set_samples(int samples)
{
    layer3d_samples = samples;
}

int wgf_gfx_priv_layer3d_get_samples(void)
{
    return layer3d_samples;
}

void wgf_gfx_priv_set_layer3d_look(wgf_gfx_priv_layer3d_scaled_t look)
{
    layer3d_look = look;
}

void wgf_gfx_priv_set_self_drawn(wgf_actor_kind_t kind, const wgf_gfx_priv_self_drawn_t *drawn)
{
    static const wgf_gfx_priv_self_drawn_t none = {NULL, NULL};
    *(kind == WGF_ACTOR_KIND_TRAIL3D ? &trails_drawn : &emitters_drawn) = drawn != NULL ? *drawn : none;
}

/* The decals' part's (wgf_gfx_decal3d.c), set by the first decal; NULL until then. */
static wgf_gfx_priv_decal_hooks_t decals;

static void (*decal_install)(void);

void wgf_gfx_priv_set_decal_install(void (*install)(void))
{
    decal_install = install;
}

void wgf_gfx_priv_set_decal_hooks(const wgf_gfx_priv_decal_hooks_t *hooks)
{
    if (hooks != NULL) decals = *hooks;
    else memset(&decals, 0, sizeof(decals));
}

static wgf_gfx_priv_decal_simple_t simple_decals; /* wgf_gfx_decal3d_simple.c's */

void wgf_gfx_priv_set_decal_simple(const wgf_gfx_priv_decal_simple_t *simple)
{
    static const wgf_gfx_priv_decal_simple_t none = {NULL, NULL};
    simple_decals = simple != NULL ? *simple : none;
}

bool wgf_gfx_priv_decal_bind(sg_view *view, sg_sampler *sampler)
{
    if (decals.is_ready == NULL || !decals.is_ready()) return false;
    decals.bind(view, sampler);
    return true;
}

void wgf_gfx_priv_decal_apply(const int *selected, int count, int block)
{
    decals.apply(selected, count, block);
}

/* The outlines' part's (wgf_gfx_outline.c), set by the first model given an outline; NULL until then. */
static wgf_gfx_priv_outline_hooks_t outlines;

void wgf_gfx_priv_set_outline_hooks(const wgf_gfx_priv_outline_hooks_t *hooks)
{
    static const wgf_gfx_priv_outline_hooks_t none = {NULL, NULL};
    outlines = hooks != NULL ? *hooks : none;
}

void wgf_gfx_priv_set_environment_hooks(const wgf_gfx_priv_environment_hooks_t *hooks)
{
    if (hooks != NULL) {
        environment_hooks = *hooks;
    } else {
        memset(&environment_hooks, 0, sizeof(environment_hooks));
    }
}

static bool grow(void **items, int *capacity, int needed, size_t size)
{
    void *grown;
    int next;
    if (needed <= *capacity) return true;
    next = *capacity > 0 ? *capacity * 2 : 64;
    while (next < needed) next *= 2;
    grown = realloc(*items, size * (size_t)next);
    if (grown == NULL) {
        wgf_log_error("wgf_gfx_layer: out of memory drawing a layer");
        return false;
    }
    *items = grown;
    *capacity = next;
    return true;
}

static void end_frame(void)
{
    frame.item_count = frame.draw_count = frame.light_count = 0;
    frame.joint_count = 0;
    frame.joints_written = false;
    frame.serial = frame.serial + 1u > 0u ? frame.serial + 1u : 1u; /* 0 is no frame's: a tree's joints never placed */
    frame.shadowed = -1;
    frame.instances_written = false;
    frame.last_draw_calls = frame.draw_calls;
    frame.draw_calls = 0;
}

static void flush(void);

static void forget_awaited(void);

/* What makes the shaders built ahead as a frame flushes, whether or not a model is drawn, set by
 * wgf_layer3d_prepare_shaders. Named here it would link the models' shaders into every 3D layer. */
static void (*make_prepared)(void);

static void stop(void)
{
    int i;
    end_frame();
    free(frame.items);
    free(frame.draws);
    free(frame.lights);
    free(frame.todo);
    free(seen.actors);
    memset(&seen, 0, sizeof(seen));
    free(frame.sprites);
    free(frame.texts);
    free(sorting.keys);
    free(sorting.spare);
    memset(&sorting, 0, sizeof(sorting));
    free(frame.instances);
    free(frame.joints);
    for (i = 0; i < (int)(sizeof(frame.fragments) / sizeof(frame.fragments[0])); i++) free(frame.fragments[i]);
    if (frame.joint_image.id != SG_INVALID_ID) {
        sg_destroy_view(frame.joint_view);
        sg_destroy_image(frame.joint_image);
    }
    if (frame.instance_image.id != SG_INVALID_ID) { /* sokol_gfx is still up, as below */
        sg_destroy_view(frame.instance_view);
        sg_destroy_image(frame.instance_image);
        sg_destroy_sampler(frame.instance_sampler);
    }
    if (frame.ready) { /* sokol_gfx is still up: gfx stops its parts first */
        for (i = 0; i < (int)(sizeof(frame.pipelines) / sizeof(frame.pipelines[0])); i++) {
            if (frame.pipelines[i].id != SG_INVALID_ID) sg_destroy_pipeline(frame.pipelines[i]);
        }
        for (i = 0; i < (int)(sizeof(frame.shaders) / sizeof(frame.shaders[0])); i++) {
            if (frame.shaders[i].id != SG_INVALID_ID) sg_destroy_shader(frame.shaders[i]);
        }
        sg_destroy_view(frame.white_view);
        sg_destroy_view(frame.flat_normal_view);
        sg_destroy_image(frame.white_image);
        sg_destroy_image(frame.flat_normal_image);
        sg_destroy_view(frame.no_shadow_view);
        sg_destroy_image(frame.no_shadow_image);
        sg_destroy_sampler(frame.no_shadow_sampler);
        sg_destroy_view(frame.no_environment_view);
        sg_destroy_image(frame.no_environment_image);
        sg_destroy_view(frame.no_decal_view);
        sg_destroy_image(frame.no_decal_image);
        sg_destroy_view(frame.white_cube_view);
        sg_destroy_image(frame.white_cube_image);
    }
    memset(&frame, 0, sizeof(frame));
    forget_awaited();
}

static wgf_core_priv_part_t part = {.name = "layer",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_LAYER3D,
                                    .flush = flush,
                                    .end_frame = end_frame,
                                    .stop = stop};

/* ------------------------------------------------------------ the layer ---- */

static wgf_gfx_priv_actor_t *layer_of_at(wgf_actor_t layer, const char *caller)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(layer, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_LAYER3D ? actor_ptr : NULL;
}
#define layer_of(...) layer_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

/* A layer released: its environments' references. */
static void layer_free(wgf_actor_t layer, wgf_gfx_priv_actor_t *actor_ptr)
{
    (void)layer;
    if (actor_ptr->as.layer3d.environment != 0) wgf_core_priv_resource_release(actor_ptr->as.layer3d.environment);
    if (actor_ptr->as.layer3d.background != 0) wgf_core_priv_resource_release(actor_ptr->as.layer3d.background);
}

static const wgf_gfx_priv_actor_kind_t actor_kind = {layer_free, NULL, NULL, NULL, NULL, NULL, NULL};

wgf_actor_t wgf_layer3d_create(void)
{
    const wgf_actor_t layer = wgf_gfx_priv_actor_create(WGF_ACTOR_KIND_LAYER3D);
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(layer);
    if (actor_ptr == NULL) return 0;
    actor_ptr->as.layer3d.tonemap = WGF_LAYER3D_TONEMAP_NEUTRAL;
    actor_ptr->as.layer3d.culling = true;
    actor_ptr->as.layer3d.bloom_threshold = 1.0f;
    actor_ptr->as.layer3d.bloom_radius = 0.5f;
    actor_ptr->as.layer3d.contrast = actor_ptr->as.layer3d.saturation = 1.0f;
    actor_ptr->as.layer3d.color_filter = WGF_COLOR_WHITE;
    actor_ptr->as.layer3d.fog = (wgf_gfx_priv_fog_t){.linear_color = 0xC8C8C8FFu, .exponential_color = 0xC8C8C8FFu,
                                                     .floor_color = 0xC8C8C8FFu, .linear_start = 10.0f,
                                                     .linear_end = 100.0f, .exponential_density = 0.02f,
                                                     .floor_density = 0.1f, .floor_falloff = 2.0f};
    actor_ptr->as.layer3d.decal_mode = WGF_DECAL_MODE_FULL;
    wgf_gfx_priv_actor_set_kind(WGF_ACTOR_KIND_LAYER3D, &actor_kind);
    wgf_core_priv_part_install(&part);
    wgf_platform_priv_keep_uniforms();
    wgf_gfx_priv_model_install(); /* the ecs's model component, now that there is somewhere to draw one */
    wgf_gfx_priv_scene3d_install(); /* a scene file's lights and 3D layers alike */
    return layer;
}

bool wgf_layer3d_set_camera(wgf_actor_t layer, wgf_actor_t camera)
{
    wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    if (actor_ptr == NULL || (camera != 0 && wgf_actor_get_kind(camera) != WGF_ACTOR_KIND_CAMERA3D)) return false;
    actor_ptr->as.layer3d.camera = camera;
    return true;
}

wgf_actor_t wgf_layer3d_get_camera(wgf_actor_t layer)
{
    const wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    if (actor_ptr == NULL || wgf_actor_get_kind(actor_ptr->as.layer3d.camera) != WGF_ACTOR_KIND_CAMERA3D) return 0;
    return actor_ptr->as.layer3d.camera;
}

wgf_actor_t wgf_layer3d_find_actor(wgf_actor_t layer, const char *name)
{
    if (wgf_actor_get_kind(layer) != WGF_ACTOR_KIND_LAYER3D) return 0;
    return wgf_gfx_priv_actor_find_on_layer(layer, name);
}

bool wgf_layer3d_set_ambient(wgf_actor_t layer, wgf_color_t color, float intensity)
{
    wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.layer3d.ambient_color = color;
    actor_ptr->as.layer3d.ambient_intensity = intensity > 0.0f ? intensity : 0.0f;
    return true;
}

wgf_color_t wgf_layer3d_get_ambient_color(wgf_actor_t layer)
{
    const wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    return actor_ptr != NULL ? actor_ptr->as.layer3d.ambient_color : 0;
}

float wgf_layer3d_get_ambient_intensity(wgf_actor_t layer)
{
    const wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    return actor_ptr != NULL ? actor_ptr->as.layer3d.ambient_intensity : 0.0f;
}

bool wgf_layer3d_set_tonemap(wgf_actor_t layer, wgf_layer3d_tonemap_t tonemap, float exposure)
{
    wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    if (actor_ptr == NULL || (int)tonemap < WGF_LAYER3D_TONEMAP_NONE || tonemap > WGF_LAYER3D_TONEMAP_ACES)
        return false;
    actor_ptr->as.layer3d.tonemap = tonemap;
    actor_ptr->as.layer3d.exposure = exposure;
    return true;
}

wgf_layer3d_tonemap_t wgf_layer3d_get_tonemap(wgf_actor_t layer)
{
    const wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    return actor_ptr != NULL ? (wgf_layer3d_tonemap_t)actor_ptr->as.layer3d.tonemap : WGF_LAYER3D_TONEMAP_NONE;
}

float wgf_layer3d_get_exposure(wgf_actor_t layer)
{
    const wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    return actor_ptr != NULL ? actor_ptr->as.layer3d.exposure : 0.0f;
}

static bool is_environment(wgf_handle_t handle)
{
    return WGF_CORE_PRIV_HANDLE_KIND(handle) == WGF_CORE_PRIV_HANDLE_KIND_ENVIRONMENT &&
           wgf_core_priv_handle_is_alive(handle);
}

/* `*held` becomes `environment` (0: none), the reference moved: the new one's retained
 * before the old one's released, which may be the same. */
static void hold(wgf_handle_t *held, wgf_handle_t environment)
{
    const wgf_handle_t old = *held;
    if (environment != 0) wgf_core_priv_resource_retain(environment);
    *held = environment;
    if (old != 0) wgf_core_priv_resource_release(old);
}

bool wgf_layer3d_set_environment(wgf_actor_t layer, wgf_environment_t environment, float intensity, float rotation)
{
    wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    if (actor_ptr == NULL || (environment != 0 && !is_environment(environment))) return false;
    hold(&actor_ptr->as.layer3d.environment, environment);
    actor_ptr->as.layer3d.environment_intensity = environment != 0 ? (intensity > 0.0f ? intensity : 0.0f) : 0.0f;
    actor_ptr->as.layer3d.environment_rotation = environment != 0 ? rotation : 0.0f;
    return true;
}

wgf_environment_t wgf_layer3d_get_environment(wgf_actor_t layer)
{
    const wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    return actor_ptr != NULL ? actor_ptr->as.layer3d.environment : 0;
}

float wgf_layer3d_get_environment_intensity(wgf_actor_t layer)
{
    const wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    return actor_ptr != NULL ? actor_ptr->as.layer3d.environment_intensity : 0.0f;
}

float wgf_layer3d_get_environment_rotation(wgf_actor_t layer)
{
    const wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    return actor_ptr != NULL ? actor_ptr->as.layer3d.environment_rotation : 0.0f;
}

bool wgf_layer3d_set_background(wgf_actor_t layer, wgf_environment_t environment, float blur)
{
    wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    if (actor_ptr == NULL || (environment != 0 && !is_environment(environment))) return false;
    hold(&actor_ptr->as.layer3d.background, environment);
    actor_ptr->as.layer3d.background_blur =
        environment != 0 ? (blur < 0.0f ? 0.0f : (blur > 1.0f ? 1.0f : blur)) : 0.0f;
    return true;
}

wgf_environment_t wgf_layer3d_get_background(wgf_actor_t layer)
{
    const wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    return actor_ptr != NULL ? actor_ptr->as.layer3d.background : 0;
}

float wgf_layer3d_get_background_blur(wgf_actor_t layer)
{
    const wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    return actor_ptr != NULL ? actor_ptr->as.layer3d.background_blur : 0.0f;
}

bool wgf_layer3d_set_culling(wgf_actor_t layer, bool culling)
{
    wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.layer3d.culling = culling;
    return true;
}

bool wgf_layer3d_is_culling(wgf_actor_t layer)
{
    const wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    return actor_ptr != NULL && actor_ptr->as.layer3d.culling;
}

bool wgf_layer3d_set_depth_cleared(wgf_actor_t layer, bool cleared)
{
    wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.layer3d.depth_cleared = cleared;
    if (cleared) clear_depth = wgf_render_clear_depth;
    return true;
}

bool wgf_layer3d_is_depth_cleared(wgf_actor_t layer)
{
    const wgf_gfx_priv_actor_t *actor_ptr = layer_of(layer);
    return actor_ptr != NULL && actor_ptr->as.layer3d.depth_cleared;
}

/* ------------------------------------------------------------- the draw ---- */

/* A view's six planes (Gribb and Hartmann), each ax + by + cz + d >= 0 inside, from a
 * view-projection matrix into OpenGL's clip space. */
static void frustum_planes(const wgf_mat4_t *m, float planes[6][4])
{
    int p, c;
    for (p = 0; p < 6; p++) {
        const int row = p / 2;
        const float sign = p % 2 == 0 ? 1.0f : -1.0f;
        float length;
        for (c = 0; c < 4; c++) planes[p][c] = m->m[c * 4 + 3] + sign * m->m[c * 4 + row];
        length = sqrtf(planes[p][0] * planes[p][0] + planes[p][1] * planes[p][1] + planes[p][2] * planes[p][2]);
        if (length > 0.0f) {
            for (c = 0; c < 4; c++) planes[p][c] /= length;
        }
    }
}

/* Whether the box [lo, hi] is wholly outside one of the planes. */
static bool outside(const float planes[6][4], wgf_vec3_t lo, wgf_vec3_t hi)
{
    int p;
    for (p = 0; p < 6; p++) { /* the box's corner furthest along the plane's normal */
        const float x = planes[p][0] >= 0.0f ? hi.x : lo.x, y = planes[p][1] >= 0.0f ? hi.y : lo.y;
        const float z = planes[p][2] >= 0.0f ? hi.z : lo.z;
        if (planes[p][0] * x + planes[p][1] * y + planes[p][2] * z + planes[p][3] < 0.0f) return true;
    }
    return false;
}

/* The box around [lo, hi] placed by `m`, grown a little against rounding. */
static void place_box(const wgf_mat4_t *m, wgf_vec3_t lo, wgf_vec3_t hi, wgf_vec3_t *out_lo, wgf_vec3_t *out_hi)
{
    const wgf_vec3_t center = wgf_mat4_transform_point(*m, wgf_vec3_scale(wgf_vec3_add(lo, hi), 0.5f));
    const wgf_vec3_t half = wgf_vec3_scale(wgf_vec3_sub(hi, lo), 0.5f);
    /* each world axis's reach: the absolute matrix times the half extents */
    const float rx = fabsf(m->m[0]) * half.x + fabsf(m->m[4]) * half.y + fabsf(m->m[8]) * half.z;
    const float ry = fabsf(m->m[1]) * half.x + fabsf(m->m[5]) * half.y + fabsf(m->m[9]) * half.z;
    const float rz = fabsf(m->m[2]) * half.x + fabsf(m->m[6]) * half.y + fabsf(m->m[10]) * half.z;
    const float pad = 1e-3f * (1.0f + rx + ry + rz);
    *out_lo = wgf_vec3_make(center.x - rx - pad, center.y - ry - pad, center.z - rz - pad);
    *out_hi = wgf_vec3_make(center.x + rx + pad, center.y + ry + pad, center.z + rz + pad);
}

/* Converts `color` to linear. Each channel comes from a table of all 256 values, made on first
 * use, since three powf calls a model a frame showed in the profile. Alpha stays as it is. */
static void linear_color(wgf_color_t color, float out[4])
{
    static float linear[256];
    static bool made;
    if (!made) {
        int i;
        for (i = 0; i < 256; i++) linear[i] = wgf_gfx_priv_srgb_to_linear((float)i / 255.0f);
        made = true;
    }
    out[0] = linear[wgf_color_get_red(color)];
    out[1] = linear[wgf_color_get_green(color)];
    out[2] = linear[wgf_color_get_blue(color)];
    out[3] = (float)wgf_color_get_alpha(color) / 255.0f;
}

/* Whether a visitor draws an actor of `type`. */
static bool drawn(int type)
{
    return type == WGF_ACTOR_KIND_LIGHT || type == WGF_ACTOR_KIND_MODEL || type == WGF_ACTOR_KIND_EMITTER3D ||
           type == WGF_ACTOR_KIND_TRAIL3D || type == WGF_ACTOR_KIND_SPRITE || type == WGF_ACTOR_KIND_TEXT ||
           type == WGF_ACTOR_KIND_SHAPE3D || type == WGF_ACTOR_KIND_DECAL3D;
}

/* Walks the tree from `root`, depth first, as a 2D layer walks it. A disabled actor is skipped
 * with its children. Each visible actor a visitor draws is stored in `seen`, with its world
 * matrix. One walk serves every visitor, because an animated model's tree is mostly joints,
 * which visitors don't draw. If memory runs out, what it found stays. */
static void gather(wgf_actor_t root)
{
    int count = 0;
    seen.count = 0;
    if (!grow((void **)&frame.todo, &frame.todo_capacity, 64, sizeof(wgf_actor_t))) return;
    frame.todo[count++] = root;
    while (count > 0) {
        const wgf_actor_t next = frame.todo[--count];
        wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_raw(next); /* a barren node is passed by */
        const wgf_actor_t *children;
        int i, child_count;
        wgf_mat4_t world;
        /* disabled, with its children; or a file's barren node, a rig's bones, nothing under it drawn */
        if (actor_ptr == NULL || !actor_ptr->enabled || actor_ptr->barren) continue;
        world = wgf_gfx_priv_actor_world_of(next, actor_ptr);
        if (actor_ptr->visible && drawn(actor_ptr->type)) {
            if (!grow((void **)&seen.actors, &seen.capacity, seen.count + 1, sizeof(seen_t))) return;
            seen.actors[seen.count].actor = next;
            seen.actors[seen.count].actor_ptr = actor_ptr;
            seen.actors[seen.count].world = world;
            seen.count++;
        }
        children = wgf_gfx_priv_actor_children_of(actor_ptr, &child_count);
        if (!grow((void **)&frame.todo, &frame.todo_capacity, count + child_count, sizeof(wgf_actor_t))) return;
        for (i = child_count - 1; i >= 0; i--) frame.todo[count++] = children[i];
    }
}

/* Calls `visit` for each actor gather retained, in order, with its world matrix. */
typedef void (*visit_t)(wgf_actor_t actor, const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *world, void *user);
static void visit_each(visit_t visit, void *user)
{
    int i;
    for (i = 0; i < seen.count; i++) visit(seen.actors[i].actor, seen.actors[i].actor_ptr, &seen.actors[i].world, user);
}

typedef struct walk_models_t {
    bool culling;
    float planes[6][4];
    wgf_vec3_t eye, forward;
    wgf_vec3_t right, up; /* the camera's: a particle quad's before its spin */
    wgf_gfx_priv_sprite_view_t sprite_view; /* the billboards' axes */
    int sprite_camera;                      /* the batch's camera for this draw; -1 until a sprite */
    bool orthographic;
    bool decals; /* the layer's are laid on what is drawn (FULL) */
    bool simple_decals; /* or drawn over it (SIMPLE) */
    bool cells; /* its models are lit per pixel (wgf_gfx_light_cells.c) */
    wgf_gfx_priv_layer3d_light_here_t light; /* what a part that draws its own actors lights them by */
} walk_models_t;

static void visit_light(wgf_actor_t actor, const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *world,
                        const walk_models_t *w)
{
    const wgf_gfx_priv_layer3d_light_t *light;
    layer_draw_t *draw;
    if (frame.light_count - frame.draws[frame.draw_count].first_light >= WGF_GFX_PRIV_MAX_LAYER_LIGHTS) {
        static bool logged;
        if (!logged) {
            wgf_log_warn("wgf_layer3d_draw: more than %d lights reach the view; the rest don't light it",
                         WGF_GFX_PRIV_MAX_LAYER_LIGHTS);
        }
        logged = true;
        return;
    }
    if (!grow((void **)&frame.lights, &frame.light_capacity, frame.light_count + 1,
              sizeof(wgf_gfx_priv_layer3d_light_t))) {
        return;
    }
    wgf_gfx_priv_light_resolve(actor_ptr, *world, &frame.lights[frame.light_count]);
    frame.lights[frame.light_count].actor = actor;
    draw = &frame.draws[frame.draw_count];
    if (draw->volumes) wgf_gfx_priv_light_volumes->mark(&frame.lights[frame.light_count]);
    light = &frame.lights[frame.light_count];
    /* one whose range ends short of the view doesn't light anything in it. One that casts stays: another
       view of the layer reads the same maps, by the same slots */
    if (w->culling && !light->shadow_casting && light->type != WGF_LIGHT_TYPE_DIRECTIONAL && light->range > 0.0f) {
        const wgf_vec3_t reach = wgf_vec3_make(light->range, light->range, light->range);
        if (outside(w->planes, wgf_vec3_sub(light->position, reach), wgf_vec3_add(light->position, reach))) return;
    }
    if (frame.lights[frame.light_count].shadow_casting && draw->shadow_count < WGF_GFX_PRIV_MAX_SHADOW_LIGHTS) {
        frame.lights[frame.light_count].shadow_slot = draw->shadow_count; /* the first to cast (visit_lights) */
        draw->shadow_lights[draw->shadow_count++] = frame.light_count;
    }
    frame.light_count++;
}

/* The layer's lights, those of a higher priority first, and each priority's in tree order: past the lights a
 * layer has room for, and the ones that can cast, the rest are left out. */
static void visit_lights(walk_models_t *w)
{
    int priority = 0, below = 0, i;
    bool any = false, more;
    for (i = 0; i < seen.count; i++) {
        if (seen.actors[i].actor_ptr->type != WGF_ACTOR_KIND_LIGHT) continue;
        if (!any || seen.actors[i].actor_ptr->as.light.priority > priority) {
            priority = seen.actors[i].actor_ptr->as.light.priority;
        }
        any = true;
    }
    for (more = any; more; priority = below) { /* once, where all have one priority */
        more = false;
        for (i = 0; i < seen.count; i++) {
            const wgf_gfx_priv_actor_t *actor_ptr = seen.actors[i].actor_ptr;
            if (actor_ptr->type != WGF_ACTOR_KIND_LIGHT) continue;
            if (actor_ptr->as.light.priority == priority) {
                visit_light(seen.actors[i].actor, actor_ptr, &seen.actors[i].world, w);
            } else if (actor_ptr->as.light.priority < priority &&
                       (!more || actor_ptr->as.light.priority > below)) {
                below = actor_ptr->as.light.priority;
                more = true;
            }
        }
    }
}

/* Whether a caster out of view at [lo, hi] could still shadow what is in it: its box swept
 * along each casting light as far as that light's shadows reach (wgrender's visible()). */
static bool shadow_reaches_view(const layer_draw_t *draw, const float planes[6][4], wgf_vec3_t lo, wgf_vec3_t hi)
{
    int i;
    for (i = 0; i < draw->shadow_count; i++) {
        const wgf_gfx_priv_layer3d_light_t *light = &frame.lights[draw->shadow_lights[i]];
        const float reach = wgf_gfx_priv_shadow_reach(light);
        const wgf_vec3_t step = wgf_vec3_scale(light->direction, reach);
        const wgf_vec3_t far_lo = wgf_vec3_add(lo, step), far_hi = wgf_vec3_add(hi, step);
        const wgf_vec3_t swept_lo = wgf_vec3_make(fminf(lo.x, far_lo.x), fminf(lo.y, far_lo.y), fminf(lo.z, far_lo.z));
        const wgf_vec3_t swept_hi = wgf_vec3_make(fmaxf(hi.x, far_hi.x), fmaxf(hi.y, far_hi.y), fmaxf(hi.z, far_hi.z));
        if (light->type == WGF_LIGHT_TYPE_POINT) {
            /* all it reaches, where any of that is in view, whichever way each shadow falls: a view of
               its map is retained while the same casters stand in it, however the camera moves */
            const wgf_vec3_t at = light->position, out = wgf_vec3_make(reach, reach, reach);
            const wgf_vec3_t near_lo = wgf_vec3_sub(at, out), near_hi = wgf_vec3_add(at, out);
            if (lo.x <= near_hi.x && hi.x >= near_lo.x && lo.y <= near_hi.y && hi.y >= near_lo.y &&
                lo.z <= near_hi.z && hi.z >= near_lo.z && !outside(planes, near_lo, near_hi)) {
                return true;
            }
            continue;
        }
        if (!outside(planes, swept_lo, swept_hi)) return true;
    }
    return false;
}

/* How a point drawn `offset` nearer the camera moves: along the line from it to the eye, so it
 * stays where it is on the screen (an orthographic camera's lines are its forward's). */
static wgf_vec3_t toward_camera(const walk_models_t *w, wgf_vec3_t at, float offset)
{
    const wgf_vec3_t way = w->orthographic ? wgf_vec3_scale(w->forward, -1.0f)
                                           : wgf_vec3_normalize(wgf_vec3_sub(w->eye, at));
    return wgf_vec3_scale(way, offset);
}

static void visit_shape(wgf_actor_t actor, const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *world, void *user)
{
    layer_draw_t *draw = &frame.draws[frame.draw_count];
    (void)actor;
    (void)user;
    if (actor_ptr->type != WGF_ACTOR_KIND_SHAPE3D || actor_ptr->as.shape3d.kind == 0) return;
    if (draw->shapes < 0) draw->shapes = wgf_gfx_priv_render_begin_side_layer(draw->view_proj.m);
    wgf_gfx_priv_shape3d_draw(actor_ptr, world);
}

/* What an item must agree on to share a draw with another: everything the draw sets
 * outside the instance record -- its material, its primitive's buffers (its mesh and
 * primitive), the pipeline (blended, double sided, mirrored), the shadows it receives, the
 * lights selected for it, and whether it is drawn at all (a caster retained for its shadow
 * alone isn't). The camera and the environment are the layer draw's. libwgt's. */
typedef struct group_key_t {
    wgf_material_t material;
    wgf_mesh_t mesh;
    int primitive;
    bool blended, double_sided, mirrored, skinned, receiving, shadow_only, many_lights;
    unsigned char shadowed;
    int light_count, lights[WGF_GFX_PRIV_MAX_DRAW_LIGHTS];
    int volume, cells;
    int decal_count, decals[WGF_GFX_PRIV_MAX_DRAW_DECALS];
    bool material_sprite; /* and what a sprite's draw sets: its texture and its alpha cutoff */
    uint32_t base_view, base_sampler;
    float cutoff;
} group_key_t;

static void item_key(const item_t *item, group_key_t *key)
{
    const wgf_gfx_priv_material_t *material = item->sided_known ? NULL : wgf_gfx_priv_material_get(item->material);
    int i;
    memset(key, 0, sizeof(*key)); /* the padding too: keys are compared and hashed as bytes */
    key->material = item->material;
    key->mesh = item->mesh;
    key->primitive = item->primitive;
    key->blended = item->blended;
    key->double_sided = item->material_sprite || (item->sided_known ? item->double_sided
                                                                     : material != NULL && material->double_sided);
    key->mirrored = item->mirrored;
    key->material_sprite = item->material_sprite;
    if (item->material_sprite) {
        key->base_view = item->base_view.id;
        key->base_sampler = item->base_sampler.id;
        key->cutoff = item->cutoff;
    }
    key->skinned = item->skinned;
    key->receiving = item->receiving;
    key->shadowed = item->shadowed;
    key->shadow_only = item->shadow_only;
    key->light_count = item->light_count;
    for (i = 0; i < item->light_count; i++) key->lights[i] = item->lights[i];
    key->volume = item->volume;
    key->cells = item->cells;
    key->many_lights = item->many_lights;
    key->decal_count = item->decal_count;
    for (i = 0; i < item->decal_count; i++) key->decals[i] = item->decals[i];
}

/* Whether two items go up as one draw, compared exactly: the hash below only orders them,
 * so a collision costs a split, never a wrong batch. */
static bool same_group(const item_t *a, const item_t *b)
{
    group_key_t ka, kb;
    if (a->self_drawn >= 0 || b->self_drawn >= 0) return false; /* an emitter's or a trail's draw is its own */
    if (a->sprite >= 0 || b->sprite >= 0 || a->sprite_batch >= 0 || b->sprite_batch >= 0) return false; /* sprites' */
    if (a->text >= 0 || b->text >= 0) return false; /* a text's layer is its own */
    item_key(a, &ka);
    item_key(b, &kb);
    return memcmp(&ka, &kb, sizeof(ka)) == 0;
}

/* Hashes the key with FNV-1a, eight bytes at a time, then folds the high bits down. A byte at
 * a time was a tenth of drawing 400 robots. The hash only orders items, so a weak one costs a
 * split draw at worst. */
static uint64_t key_hash(const group_key_t *key)
{
    const unsigned char *bytes = (const unsigned char *)key;
    uint64_t h = 1469598103934665603ULL, word;
    size_t i;
    for (i = 0; i + sizeof(word) <= sizeof(*key); i += sizeof(word)) {
        memcpy(&word, bytes + i, sizeof(word));
        h = (h ^ word) * 1099511628211ULL;
    }
    for (; i < sizeof(*key); i++) h = (h ^ bytes[i]) * 1099511628211ULL;
    return h ^ (h >> 32);
}

/* The joint matrices of skin `skin` of the file root `root` for this frame (placed by
 * `root_world`): written among the frame's the first time the frame requests, each joint's world
 * matrix taken back into the root's space times its inverse bind matrix (a joint not made, or
 * destroyed, the identity), and the box around the skin's posed vertices, in the root's space
 * (libwgt's joint bounds: each weighting joint's bind place moved by its matrix, its reach
 * scaled by its longest axis). Its first matrix into `base`; false when there isn't one (the
 * root doesn't have a tree, or no room). */
static bool place_skin(wgf_actor_t root, int skin, wgf_mat4_t *root_world, int *base, wgf_vec3_t *lo, wgf_vec3_t *hi)
{
    wgf_gfx_priv_actor_t *root_ptr = wgf_gfx_priv_actor_of_silently(root);
    wgf_gfx_priv_model_tree_t *tree =
        root_ptr != NULL && root_ptr->type == WGF_ACTOR_KIND_MODEL ? root_ptr->as.model.tree : NULL;
    const wgf_gfx_priv_mesh_record_t *record = tree != NULL ? wgf_gfx_priv_mesh_record(root_ptr->as.model.mesh) : NULL;
    const wgf_gfx_priv_mesh_skin_t *sk;
    const wgf_mat4_t *space;
    wgf_mat4_t to_root = wgf_mat4_identity();
    bool any = false;
    int j, space_count = 0;
    if (record == NULL || skin < 0 || skin >= tree->skin_count || skin >= record->skin_count) return false;
    *root_world = wgf_gfx_priv_actor_get_world_matrix(root);
    if (tree->joint_serial[skin] == frame.serial) {
        *base = tree->joint_base[skin];
        *lo = tree->skin_lo[skin];
        *hi = tree->skin_hi[skin];
        return *base >= 0;
    }
    tree->joint_serial[skin] = frame.serial;
    tree->joint_base[skin] = -1;
    sk = &record->skins[skin];
    if (sk->joint_count == 0 || !grow((void **)&frame.joints, &frame.joint_capacity,
                                      frame.joint_count + sk->joint_count, sizeof(float) * JOINT_FLOATS)) {
        return false;
    }
    wgf_core_priv_timing_begin(); /* the skinning of a frame's parts */
    /* the joints in the root's space as its player last posed them, one product each and no
       joint's actor read (Defold's); else each joint's actor's world matrix taken into it */
    space = wgf_gfx_priv_model_space(root, &space_count);
    if (space == NULL) to_root = wgf_mat4_invert(*root_world);
    for (j = 0; j < sk->joint_count; j++) {
        float *out = &frame.joints[(size_t)(frame.joint_count + j) * JOINT_FLOATS];
        const int node = sk->joints[j];
        const wgf_mat4_t m = space == NULL ? wgf_gfx_priv_model_joint_matrix(tree, sk, j, &to_root)
                             : node >= 0 && node < space_count ? wgf_mat4_mul(space[node], sk->inverse_bind[j])
                                                               : wgf_mat4_identity();
        int row, col;
        for (row = 0; row < 3; row++) {
            for (col = 0; col < 4; col++) out[row * 4 + col] = m.m[col * 4 + row];
        }
        if (sk->radii[j] >= 0.0f) {
            wgf_vec3_t a, b;
            wgf_gfx_priv_layer3d_sphere_box(&m, sk->centers[j], sk->radii[j], &a, &b);
            *lo = any ? wgf_vec3_min(*lo, a) : a;
            *hi = any ? wgf_vec3_max(*hi, b) : b;
            any = true;
        }
    }
    if (!any) *lo = *hi = wgf_vec3_make(0.0f, 0.0f, 0.0f); /* it doesn't weight anything */
    tree->joint_base[skin] = *base = frame.joint_count;
    tree->skin_lo[skin] = *lo;
    tree->skin_hi[skin] = *hi;
    frame.joint_count += sk->joint_count;
    wgf_core_priv_timing_end(WGF_CORE_PRIV_TIMED_SKINNING);
    return true;
}

/* wgf_model_get_material's, from the record the walk has: the model's own material for
 * the slot, else its mesh's. */
wgf_material_t wgf_gfx_priv_model_material(const wgf_gfx_priv_actor_t *actor_ptr, wgf_mesh_t mesh, int slot)
{
    if (slot < 0 || slot >= WGF_GFX_PRIV_MODEL_MATERIAL_SLOTS) return 0;
    if (actor_ptr->as.model.materials != NULL && actor_ptr->as.model.materials[slot] != 0) {
        return actor_ptr->as.model.materials[slot];
    }
    return wgf_mesh_get_material(mesh, slot);
}

/* Whether `m`, an affine matrix, mirrors what it places: its 3 x 3's determinant is negative,
 * as its 4 x 4's is, without the 4 x 4's adjugate. */
static bool mirrors(const wgf_mat4_t *m)
{
    const float *a = m->m;
    return wgf_vec3_dot(wgf_vec3_make(a[0], a[1], a[2]),
                        wgf_vec3_cross(wgf_vec3_make(a[4], a[5], a[6]), wgf_vec3_make(a[8], a[9], a[10]))) < 0.0f;
}

/* The shadow part's (wgf_gfx_priv_layer3d_set_blob_source): a blob's mesh and material, so an
 * application that doesn't cast a blob doesn't link what makes them. NULL until a model is
 * given one. */
static wgf_gfx_priv_blob_source_t blob_source;

void wgf_gfx_priv_layer3d_set_blob_source(wgf_gfx_priv_blob_source_t source)
{
    blob_source = source;
}

static item_t *new_item(void);

/* A new item for the shadow pass alone, never on the screen. That pass has an order of its own, so in the
 * layer's it is only kept apart from what is drawn there. */
static item_t *new_caster(wgf_mesh_t mesh, wgf_material_t material)
{
    item_t *item = new_item();
    if (item == NULL) return NULL;
    item->mesh = mesh;
    item->material = material;
    item->sided_known = item->casting = item->shadow_only = true;
    item->order = frame.item_count - frame.draws[frame.draw_count].first;
    item->group = 1;
    return item;
}

/* `owner_ptr`'s blob (a model casting one, or a file's root), recorded once a draw, for the
 * shadow pass alone: a flat, round one under the middle of its box at rest, at its origin's height,
 * its strength its tint's alpha. Its radius is its own, or half its box's width and depth's
 * geometric mean: a character's box at rest has its arms out to its sides, and an ellipse as wide
 * would show them. A box, which its pose moves, isn't read. */
static void blob_item(wgf_actor_t owner, const wgf_gfx_priv_actor_t *owner_ptr)
{
    const float strength = owner_ptr->as.model.blob_strength;
    float radius = owner_ptr->as.model.blob_radius, height;
    wgf_vec3_t lo, hi, center, scale, radii;
    wgf_mat4_t world;
    wgf_gfx_priv_mesh_primitive_t primitive;
    wgf_mesh_t blob_mesh;
    wgf_material_t blob_material;
    item_t *item;
    if (strength <= 0.0f) return;
    if (blob_source == NULL || !blob_source(owner_ptr->as.model.mesh, &lo, &hi, &blob_mesh, &blob_material) ||
        !wgf_gfx_priv_mesh_get_primitive(blob_mesh, 0, &primitive)) {
        return;
    }
    world = wgf_gfx_priv_actor_get_world_matrix(owner);
    scale = wgf_mat4_get_scale(world);
    if (radius <= 0.0f) radius = BLOB_WIDER * 0.5f * sqrtf(fmaxf((hi.x - lo.x) * (hi.z - lo.z), 0.0f));
    radius *= sqrtf(fabsf(scale.x * scale.z));
    height = (hi.y - lo.y) * fabsf(scale.y);
    center = wgf_mat4_transform_point(world, wgf_vec3_make(0.5f * (lo.x + hi.x), 0.0f, 0.5f * (lo.z + hi.z)));
    center.y = world.m[13];
    radii = wgf_vec3_make(radius, 0.02f * height + 0.01f, radius);
    item = new_caster(blob_mesh, blob_material);
    if (item == NULL) return;
    item->world = wgf_mat4_from_trs(center, wgf_quat_identity(), radii);
    item->tint[3] = strength;
    item->box_lo = wgf_vec3_sub(center, radii);
    item->box_hi = wgf_vec3_add(center, radii);
    frame.item_count++;
}

/* The shadow meshes' part's (wgf_gfx_priv_layer3d_set_shadow_mesh_hooks). NULL until a model is given one. */
static const wgf_gfx_priv_shadow_mesh_hooks_t *shadow_meshes;

void wgf_gfx_priv_layer3d_set_shadow_mesh_hooks(const wgf_gfx_priv_shadow_mesh_hooks_t *hooks)
{
    shadow_meshes = hooks;
}

/* `owner_ptr`'s shadow mesh (a model casting one, or a file's root), its parts recorded once a draw, for the
 * shadow pass alone, posed by the joints the model's own parts are. */
static void shadow_mesh_items(wgf_actor_t owner, const wgf_gfx_priv_actor_t *owner_ptr)
{
    wgf_gfx_priv_shadow_part_t piece;
    int at = 0, p;
    while (shadow_meshes->next(owner, owner_ptr, &at, &piece)) {
        wgf_vec3_t lo, hi, skin_lo = wgf_vec3_make(0, 0, 0), skin_hi = skin_lo;
        wgf_mat4_t skin_world = wgf_mat4_identity();
        wgf_resource_status_t status;
        int joint_base = -1;
        const int count = wgf_gfx_priv_mesh_get_drawable(piece.mesh, &status, &lo, &hi);
        const bool posed =
            piece.skin >= 0 && place_skin(owner, piece.skin, &skin_world, &joint_base, &skin_lo, &skin_hi);
        for (p = 0; p < count; p++) {
            wgf_gfx_priv_mesh_primitive_t primitive;
            const wgf_gfx_priv_material_t *material;
            item_t *item;
            if (!wgf_gfx_priv_mesh_get_primitive(piece.mesh, p, &primitive)) continue;
            if (piece.skin >= 0 && primitive.skin.id != SG_INVALID_ID && !posed) continue; /* no room for its joints */
            item = new_caster(piece.mesh, wgf_mesh_get_material(piece.mesh, primitive.material));
            if (item == NULL) return;
            material = wgf_gfx_priv_material_get(item->material);
            if (material == NULL) continue;
            item->primitive = p;
            item->skinned = posed && primitive.skin.id != SG_INVALID_ID;
            item->joint_base = item->skinned ? joint_base : 0;
            item->world = item->skinned ? skin_world : piece.world;
            item->tint[3] = (float)wgf_color_get_alpha(owner_ptr->as.model.tint);
            item->blended = material->alpha_mode == WGF_ALPHA_MODE_BLEND || item->tint[3] < 255.0f; /* casts nothing */
            place_box(&item->world, item->skinned ? skin_lo : lo, item->skinned ? skin_hi : hi, &item->box_lo,
                      &item->box_hi);
            frame.item_count++;
        }
    }
}

/* An item's lights as selected, the strongest first: the first `max_shadows` of them that cast are those
 * that shadow it, and those with a highlight are moved first. */
static void finish_lights(const layer_draw_t *draw, item_t *item, int max_shadows)
{
    const wgf_gfx_priv_layer3d_light_t *lights = &frame.lights[draw->first_light];
    int by[WGF_GFX_PRIV_MAX_DRAW_LIGHTS], count = 0, i, k;
    item->shadowed = 0;
    for (i = 0; item->receiving && i < item->light_count && count < max_shadows; i++) {
        if (lights[item->lights[i]].shadow_slot >= 0) by[count++] = item->lights[i];
    }
    item->highlights =
        wgf_gfx_priv_light_highlights_first(lights, item->lights, item->light_count, &item->highlights_whole);
    for (i = 0; i < item->light_count; i++) {
        for (k = 0; k < count; k++) {
            if (by[k] == item->lights[i]) item->shadowed |= (unsigned char)(1u << i);
        }
    }
}

int wgf_gfx_priv_model_max_shadows(const wgf_gfx_priv_actor_t *model_ptr)
{
    const wgf_gfx_priv_actor_t *root_ptr = model_ptr->from_file ? wgf_gfx_priv_actor_raw(model_ptr->file_root) : NULL;
    int count = model_ptr->as.model.max_shadows;
    if (count == 0 && root_ptr != NULL && root_ptr->type == WGF_ACTOR_KIND_MODEL) {
        count = root_ptr->as.model.max_shadows;
    }
    return count > 0 ? count - 1 : WGF_GFX_PRIV_MODEL_SHADOWS;
}

/* A model's decal layers, and how many decals may be laid on it, each found as its light layers are. */
int wgf_gfx_priv_model_decal_layer(const wgf_gfx_priv_actor_t *model_ptr)
{
    const wgf_gfx_priv_actor_t *root_ptr = model_ptr->from_file ? wgf_gfx_priv_actor_raw(model_ptr->file_root) : NULL;
    if (model_ptr->as.model.decal_layer_set) return model_ptr->as.model.decal_layer;
    return root_ptr != NULL && root_ptr->type == WGF_ACTOR_KIND_MODEL && root_ptr->as.model.decal_layer_set
               ? root_ptr->as.model.decal_layer
               : 1;
}

int wgf_gfx_priv_model_max_decals(const wgf_gfx_priv_actor_t *model_ptr)
{
    const wgf_gfx_priv_actor_t *root_ptr = model_ptr->from_file ? wgf_gfx_priv_actor_raw(model_ptr->file_root) : NULL;
    int count = model_ptr->as.model.max_decals;
    if (count == 0 && root_ptr != NULL && root_ptr->type == WGF_ACTOR_KIND_MODEL) count = root_ptr->as.model.max_decals;
    return count > 0 ? count - 1 : WGF_GFX_PRIV_MAX_DRAW_DECALS;
}

static wgf_gfx_priv_actor_t *model_of_at(wgf_actor_t model, const char *caller)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(model, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_MODEL ? actor_ptr : NULL;
}
#define model_of(...) model_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

bool wgf_model_set_decal_layer(wgf_actor_t model, int layers)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.model.decal_layer = layers;
    actor_ptr->as.model.decal_layer_set = true;
    return true;
}

int wgf_model_get_decal_layer(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL ? wgf_gfx_priv_model_decal_layer(actor_ptr) : 0;
}

bool wgf_model_set_max_decals(wgf_actor_t model, int count)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    if (actor_ptr == NULL) return false;
    count = count < 0 ? 0 : (count > WGF_GFX_PRIV_MAX_DRAW_DECALS ? WGF_GFX_PRIV_MAX_DRAW_DECALS : count);
    actor_ptr->as.model.max_decals = (unsigned char)(count + 1);
    return true;
}

int wgf_model_get_max_decals(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL ? wgf_gfx_priv_model_max_decals(actor_ptr) : 0;
}

/* The light layers a model is on: its own, or, a glTF file's node without its own, its root's; 1 by default. */
static int light_layers_of(const wgf_gfx_priv_actor_t *model_ptr)
{
    const wgf_gfx_priv_actor_t *root_ptr = model_ptr->from_file ? wgf_gfx_priv_actor_raw(model_ptr->file_root) : NULL;
    if (model_ptr->as.model.light_layer_set) return model_ptr->as.model.light_layer;
    return root_ptr != NULL && root_ptr->type == WGF_ACTOR_KIND_MODEL && root_ptr->as.model.light_layer_set
               ? root_ptr->as.model.light_layer
               : 1;
}

/* How many lights may light a model, or each of its pixels, found as its light layers are. */
static int max_lights_of(const wgf_gfx_priv_actor_t *model_ptr)
{
    const wgf_gfx_priv_actor_t *root_ptr = model_ptr->from_file ? wgf_gfx_priv_actor_raw(model_ptr->file_root) : NULL;
    int count = model_ptr->as.model.max_lights;
    if (count == 0 && root_ptr != NULL && root_ptr->type == WGF_ACTOR_KIND_MODEL) count = root_ptr->as.model.max_lights;
    return count > 0 ? count - 1 : WGF_GFX_PRIV_MAX_DRAW_LIGHTS;
}

bool wgf_model_set_max_lights(wgf_actor_t model, int count)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    if (actor_ptr == NULL) return false;
    count = count < 0 ? 0 : (count > WGF_GFX_PRIV_MAX_PIXEL_LIGHTS ? WGF_GFX_PRIV_MAX_PIXEL_LIGHTS : count);
    actor_ptr->as.model.max_lights = (unsigned char)(count + 1);
    return true;
}

int wgf_model_get_max_lights(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL ? max_lights_of(actor_ptr) : 0;
}

bool wgf_model_set_light_layer(wgf_actor_t model, int layers)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(model);
    if (actor_ptr == NULL || actor_ptr->type != WGF_ACTOR_KIND_MODEL) return false;
    actor_ptr->as.model.light_layer = layers;
    actor_ptr->as.model.light_layer_set = true;
    return true;
}

int wgf_model_get_light_layer(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(model);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_MODEL ? light_layers_of(actor_ptr) : 0;
}

/* Whether `actor_ptr`'s model casts and receives shadows: its own settings, and a glTF file's
 * node its root's too (wgf_model_set_shadow_casting), so a file's root turns off its tree's. */
void wgf_gfx_priv_model_shadow_settings(const wgf_gfx_priv_actor_t *actor_ptr, bool *casts, bool *receives)
{
    const wgf_gfx_priv_actor_t *root_ptr = actor_ptr->from_file ? wgf_gfx_priv_actor_raw(actor_ptr->file_root) : NULL;
    const bool file = root_ptr != NULL && root_ptr->type == WGF_ACTOR_KIND_MODEL;
    *casts = !actor_ptr->as.model.shadow_off && !(file && root_ptr->as.model.shadow_off);
    *receives = !actor_ptr->as.model.receive_off && !(file && root_ptr->as.model.receive_off);
}

static void visit_decal(wgf_actor_t actor, const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *world, void *user)
{
    const walk_models_t *w = (const walk_models_t *)user;
    (void)actor;
    if (actor_ptr->type == WGF_ACTOR_KIND_DECAL3D) decals.record(actor_ptr, world, w->culling ? w->planes : NULL);
}

static void visit_model(wgf_actor_t actor, const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *world, void *user)
{
    const walk_models_t *w = (const walk_models_t *)user;
    layer_draw_t *draw = &frame.draws[frame.draw_count];
    wgf_mesh_t mesh = actor_ptr->type == WGF_ACTOR_KIND_MODEL ? actor_ptr->as.model.mesh : 0;
    wgf_material_t forced = 0; /* the placeholder's, for a failed mesh */
    wgf_vec3_t lo, hi, box_lo, box_hi;
    wgf_mat4_t skin_world = wgf_mat4_identity();
    float tint[4];
    wgf_color_t tint_color = actor_ptr->as.model.tint;
    wgf_color_t mask_tint;
    float value = actor_ptr->type == WGF_ACTOR_KIND_MODEL ? actor_ptr->as.model.instance_value : 0.0f;
    int count = 0, p, joint_base = -1, max_lights, max_shadows, max_decals;
    bool shadow_only = false, skinned = false, has_skin = false, mirrored, skin_mirrored, casts, receives;
    /* the model whose blob, or shadow mesh, is cast in place of its parts */
    wgf_gfx_priv_actor_t *cast_owner = NULL;
    wgf_actor_t cast_handle = 0;
    bool blob = false;
    wgf_resource_status_t status;
    /* its file's root hidden: nothing */
    if (mesh == 0 || !wgf_gfx_priv_model_file_shown(actor_ptr, &tint_color, &value)) return;
    count = wgf_gfx_priv_mesh_get_drawable(mesh, &status, &lo, &hi);
    if (status == WGF_RESOURCE_STATUS_FAILED) {
        if (!wgf_gfx_priv_model_placeholder(&mesh, &forced)) return; /* the file part's: only a file's mesh fails */
        count = 1;
        lo = wgf_vec3_make(-0.5f, -0.5f, -0.5f);
        hi = wgf_vec3_make(0.5f, 0.5f, 0.5f);
    } else if (actor_ptr->as.model.file_root || status != WGF_RESOURCE_STATUS_READY) {
        return; /* a file's root (its nodes draw), or pending: nothing */
    }
    place_box(world, lo, hi, &box_lo, &box_hi);
    if (forced == 0 && actor_ptr->as.model.skin_root != 0) { /* a file's node showing a skinned mesh */
        wgf_vec3_t skin_lo = wgf_vec3_make(0, 0, 0), skin_hi = skin_lo; /* set by place_skin when it places one */
        for (p = 0; p < count && !has_skin; p++) {
            wgf_gfx_priv_mesh_primitive_t primitive;
            has_skin = wgf_gfx_priv_mesh_get_primitive(mesh, p, &primitive) && primitive.skin.id != SG_INVALID_ID;
        }
        skinned = has_skin && place_skin(actor_ptr->as.model.skin_root, actor_ptr->as.model.skin, &skin_world,
                                         &joint_base, &skin_lo, &skin_hi);
        /* this didn't create anything, but read it again all the same */
        actor_ptr = wgf_gfx_priv_actor_of_silently(actor);
        if (actor_ptr == NULL) return;
        if (skinned) { /* its skinned parts' box, posed, in the layer; with its static parts' */
            wgf_vec3_t a, b;
            place_box(&skin_world, skin_lo, skin_hi, &a, &b);
            box_lo = wgf_vec3_min(box_lo, a);
            box_hi = wgf_vec3_max(box_hi, b);
        }
    }
    wgf_gfx_priv_model_shadow_settings(actor_ptr, &casts, &receives);
    max_lights = max_lights_of(actor_ptr);
    max_shadows = wgf_gfx_priv_model_max_shadows(actor_ptr);
    max_decals = w->decals ? wgf_gfx_priv_model_max_decals(actor_ptr) : 0;
    if (casts && (blob_source != NULL || shadow_meshes != NULL)) { /* its own, or a file's node its root's */
        wgf_gfx_priv_actor_t *owner =
            actor_ptr->from_file ? wgf_gfx_priv_actor_raw(actor_ptr->file_root) : wgf_gfx_priv_actor_raw(actor);
        if (owner != NULL && owner->type == WGF_ACTOR_KIND_MODEL) {
            blob = blob_source != NULL && owner->as.model.shadow_shape == WGF_SHADOW_SHAPE_BLOB;
            if (blob || (shadow_meshes != NULL && shadow_meshes->ready(owner))) {
                cast_owner = owner;
                cast_handle = actor_ptr->from_file ? actor_ptr->file_root : actor;
            }
        }
    }
    if (w->culling && outside(w->planes, box_lo, box_hi)) {
        if (!casts || draw->shadow_count == 0 ||
            !shadow_reaches_view(draw, w->planes, box_lo, box_hi)) {
            return;
        }
        shadow_only = true; /* out of view, its shadow not: the shadow pass's alone */
    }
    linear_color(tint_color, tint);
    mask_tint = wgf_gfx_priv_model_mask_tint(actor_ptr);
    mirrored = mirrors(world);
    skin_mirrored = skinned && mirrors(&skin_world);
    for (p = 0; p < count; p++) {
        wgf_gfx_priv_mesh_primitive_t primitive;
        const wgf_gfx_priv_material_t *material;
        item_t *item;
        if (!wgf_gfx_priv_mesh_get_primitive(mesh, p, &primitive)) continue;
        if (has_skin && primitive.skin.id != SG_INVALID_ID && !skinned) continue; /* its joints didn't have room */
        if (!grow((void **)&frame.items, &frame.item_capacity, frame.item_count + 1, sizeof(item_t))) return;
        item = &frame.items[frame.item_count];
        item->material = forced != 0 ? forced : wgf_gfx_priv_model_material(actor_ptr, mesh, primitive.material);
        material = wgf_gfx_priv_material_get(item->material);
        if (material == NULL) continue; /* a slot with none doesn't draw anything */
        item->sided_known = true;
        item->double_sided = material->double_sided;
        /* a skinned part is placed by its root, posed by its joints (glTF ignores its node's own
           placement); a static one by its node */
        item->skinned = skinned && primitive.skin.id != SG_INVALID_ID;
        item->joint_base = item->skinned ? joint_base : 0;
        item->world = item->skinned ? skin_world : *world;
        item->self_drawn = -1;
        item->sprite = item->sprite_batch = item->text = -1;
        item->sprite_batches = 0;
        item->additive = false;
        item->material_sprite = false;
        item->mirrored = item->skinned ? skin_mirrored : mirrored;
        item->mesh = mesh;
        item->primitive = p;
        memcpy(item->tint, tint, sizeof(tint));
        item->mask_tint = (255 - (int)wgf_color_get_red(mask_tint)) * 65536 +
                          (255 - (int)wgf_color_get_green(mask_tint)) * 256 + 255 - (int)wgf_color_get_blue(mask_tint);
        item->value = value;
        item->blended = material->alpha_mode == WGF_ALPHA_MODE_BLEND || tint[3] < 1.0f;
        item->depth =
            wgf_vec3_dot(wgf_vec3_sub(wgf_vec3_scale(wgf_vec3_add(box_lo, box_hi), 0.5f), w->eye), w->forward);
        item->order = frame.item_count - draw->first;
        item->casting = casts && cast_owner == NULL;
        item->receiving = receives;
        item->shadow_only = shadow_only;
        item->box_lo = box_lo;
        item->box_hi = box_hi;
        item->volume = draw->volumes && !shadow_only ? wgf_gfx_priv_light_volumes->choose(material, box_lo, box_hi) : 0;
        item->cells = 0;
        item->many_lights = max_lights > WGF_GFX_PRIV_MAX_DRAW_LIGHTS;
        if (w->cells && material->shading != WGF_MATERIAL_SHADING_UNLIT && !shadow_only) {
            /* its pixels' cells list them */
            item->cells = wgf_gfx_priv_light_cells->set(light_layers_of(actor_ptr), 1 << item->volume >> 1, max_lights,
                                                        max_shadows, receives);
            wgf_gfx_priv_light_cells->lit(box_lo, box_hi);
        }
        item->light_count = material->shading != WGF_MATERIAL_SHADING_UNLIT && !shadow_only && !w->cells
                                ? wgf_gfx_priv_light_select(&frame.lights[draw->first_light], draw->light_count,
                                                            light_layers_of(actor_ptr), 1 << item->volume >> 1, box_lo,
                                                            box_hi, item->lights,
                                                            max_lights < WGF_GFX_PRIV_MAX_DRAW_LIGHTS
                                                                ? max_lights
                                                                : WGF_GFX_PRIV_MAX_DRAW_LIGHTS)
                                : 0;
        finish_lights(draw, item, max_shadows);
        item->decal_count = max_decals > 0 && !shadow_only && material->shading != WGF_MATERIAL_SHADING_UNLIT
                                ? decals.select(wgf_gfx_priv_model_decal_layer(actor_ptr), box_lo, box_hi, max_decals,
                                                item->decals)
                                : 0;
        item->receives_decals =
            w->simple_decals && !item->skinned && !item->blended && !shadow_only &&
            material->shading != WGF_MATERIAL_SHADING_UNLIT && wgf_gfx_priv_model_max_decals(actor_ptr) > 0;
        if (item->receives_decals) item->decal_layer = wgf_gfx_priv_model_decal_layer(actor_ptr);
        item->outline = 0;
        if (outlines.record != NULL) outlines.record(actor_ptr, item);
        {
            group_key_t key;
            item_key(item, &key);
            item->group = key_hash(&key);
        }
        frame.item_count++;
    }
    if (cast_owner == NULL || draw->shadow_count == 0 ||
        (cast_owner->as.model.blob_frame == frame.serial && cast_owner->as.model.blob_draw == frame.draw_count)) {
        return; /* or cast already, by another of its parts */
    }
    cast_owner->as.model.blob_frame = frame.serial;
    cast_owner->as.model.blob_draw = frame.draw_count;
    if (blob) blob_item(cast_handle, cast_owner);
    else shadow_mesh_items(cast_handle, cast_owner);
}

/* The light of the draw under way, its lights gathered: an environment's from every side is the first of its
 * harmonics, which doesn't turn with it. */
static void light_here(wgf_gfx_priv_layer3d_light_here_t *out)
{
    const layer_draw_t *draw = &frame.draws[frame.draw_count];
    wgf_gfx_priv_env_lighting_t env;
    int i;
    out->lights = &frame.lights[draw->first_light];
    out->count = draw->light_count;
    out->exposure = exp2f(draw->exposure);
    out->select = wgf_gfx_priv_light_select;
    memcpy(out->ambient, draw->ambient, sizeof(out->ambient));
    if (draw->environment != 0 && draw->environment_intensity > 0.0f && environment_hooks.lighting != NULL &&
        environment_hooks.lighting(draw->environment, &env)) {
        for (i = 0; i < 3; i++) out->ambient[i] += env.sh.c[0][i] * 0.282095f * draw->environment_intensity;
    }
}

/* A 3D emitter's particles or a trail's ribbon, recorded through its part's hook: an item drawn with the
 * opaque parts (OPAQUE, MASK), among the see-through ones by where it is (BLEND), or after them (ADD).
 * Not culled, not casting or receiving anything. */
static void visit_self_drawn(wgf_actor_t actor, const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *world,
                             void *user)
{
    const walk_models_t *w = (const walk_models_t *)user;
    const wgf_gfx_priv_self_drawn_t *drawn = actor_ptr->type == WGF_ACTOR_KIND_EMITTER3D ? &emitters_drawn
                                             : actor_ptr->type == WGF_ACTOR_KIND_TRAIL3D ? &trails_drawn
                                                                                         : NULL;
    layer_draw_t *draw = &frame.draws[frame.draw_count];
    item_t *item;
    int index, mode = WGF_ALPHA_MODE_ADD;
    if (drawn == NULL || drawn->record == NULL) return;
    index = drawn->record(actor, world, draw->clip_proj.m, w->right, w->up, &w->light, &mode);
    if (index < 0 || !grow((void **)&frame.items, &frame.item_capacity, frame.item_count + 1, sizeof(item_t))) return;
    item = &frame.items[frame.item_count];
    memset(item, 0, sizeof(*item));
    item->world = wgf_mat4_identity(); /* its record goes unread */
    item->self_drawn = index;
    item->draw_self = drawn->draw;
    item->sprite = item->sprite_batch = item->text = -1;
    item->blended = mode == WGF_ALPHA_MODE_BLEND || mode == WGF_ALPHA_MODE_ADD;
    item->additive = mode == WGF_ALPHA_MODE_ADD;
    item->depth = wgf_vec3_dot(wgf_vec3_sub(wgf_mat4_get_translation(*world), w->eye), w->forward);
    item->order = frame.item_count - draw->first;
    item->group = (uint64_t)index; /* alone */
    frame.item_count++;
}

/* A new item past the frame's last, cleared; NULL out of memory. */
static item_t *new_item(void)
{
    item_t *item;
    if (!grow((void **)&frame.items, &frame.item_capacity, frame.item_count + 1, sizeof(item_t))) return NULL;
    item = &frame.items[frame.item_count];
    memset(item, 0, sizeof(*item));
    item->world = wgf_mat4_identity(); /* its record goes unread */
    item->self_drawn = item->sprite = item->sprite_batch = item->text = -1;
    return item;
}

/* A sprite with a material (wgf_sprite_set_material): an item as a model's part is, which
 * the sprites' material file fills (its quad, placed where the sprite's own drawing would
 * place it, its region and its alpha), lit by the lights that reach it; a see-through one
 * drawn among the see-through parts. It doesn't cast a shadow. */
static void material_sprite(const walk_models_t *w, const wgf_gfx_priv_actor_t *actor_ptr,
                            const wgf_gfx_priv_sprite_quad_t *quad, sg_view view, sg_sampler sampler, wgf_vec3_t at,
                            wgf_vec3_t reach)
{
    layer_draw_t *draw = &frame.draws[frame.draw_count];
    const wgf_gfx_priv_material_t *material = wgf_gfx_priv_material_get(actor_ptr->as.sprite.material);
    item_t *item = material != NULL ? new_item() : NULL;
    group_key_t key;
    if (item == NULL || !material_sprite_item(actor_ptr, quad, &w->sprite_view, item)) return;
    item->base_view = view;
    item->base_sampler = sampler;
    linear_color(wgf_color_make(quad->color[0], quad->color[1], quad->color[2], quad->color[3]), item->tint);
    item->depth = wgf_vec3_dot(wgf_vec3_sub(at, w->eye), w->forward);
    item->order = frame.item_count - draw->first;
    item->receiving = true;
    item->box_lo = wgf_vec3_sub(at, reach);
    item->box_hi = wgf_vec3_add(at, reach);
    item->many_lights = false;
    if (w->cells && material->shading != WGF_MATERIAL_SHADING_UNLIT) {
        item->cells = wgf_gfx_priv_light_cells->set(1, 0, WGF_GFX_PRIV_MAX_DRAW_LIGHTS, WGF_GFX_PRIV_MODEL_SHADOWS,
                                                    true);
        wgf_gfx_priv_light_cells->lit(item->box_lo, item->box_hi);
    }
    item->light_count = material->shading != WGF_MATERIAL_SHADING_UNLIT && !w->cells
                            ? wgf_gfx_priv_light_select(&frame.lights[draw->first_light], draw->light_count, 1,
                                                        0, item->box_lo, item->box_hi, item->lights,
                                                        WGF_GFX_PRIV_MAX_DRAW_LIGHTS)
                            : 0;
    finish_lights(draw, item, WGF_GFX_PRIV_MODEL_SHADOWS);
    item_key(item, &key);
    item->group = key_hash(&key);
    frame.item_count++;
}

/* One quad of a sprite retained: an OPAQUE, MASK, or ADD one for its pass, grouped by texture
 * once the walk is over; a BLEND one an item of its own too, sorted among the see-through
 * parts at its sprite's place (`at`), and recorded after the sort, so alike neighbours share
 * a batch. */
static void keep_sprite_quad(walk_models_t *w, const wgf_gfx_priv_actor_t *actor_ptr,
                             const wgf_gfx_priv_sprite_quad_t *quad, sg_view view, sg_sampler sampler, wgf_vec3_t at,
                             wgf_vec3_t reach)
{
    layer_draw_t *draw = &frame.draws[frame.draw_count];
    int mode;
    if (actor_ptr->as.sprite.material != 0 && material_sprite_item != NULL) { /* shaded as a model's part is */
        material_sprite(w, actor_ptr, quad, view, sampler, at, reach);
        return;
    }
    if (w->sprite_camera < 0) {
        w->sprite_camera = wgf_gfx_priv_sprite_batch_add_camera(draw->clip_proj.m, w->sprite_view.right,
                                                                w->sprite_view.up, w->sprite_view.upright);
        if (w->sprite_camera < 0) return;
    }
    mode = actor_ptr->as.sprite.alpha_mode;
    if (!grow((void **)&frame.sprites, &frame.sprite_capacity, frame.sprite_count + 1, sizeof(sprite_record_t))) {
        return;
    }
    frame.sprites[frame.sprite_count].quad = *quad;
    frame.sprites[frame.sprite_count].view = view;
    frame.sprites[frame.sprite_count].sampler = sampler;
    frame.sprites[frame.sprite_count].mode = mode;
    if (mode != WGF_ALPHA_MODE_BLEND) { /* depth-tested or added: its pass's, any order */
        frame.sprite_count++;
        return;
    }
    {
        item_t *item = new_item();
        if (item == NULL) return;
        item->sprite = frame.sprite_count++;
        item->blended = true;
        item->depth = wgf_vec3_dot(wgf_vec3_sub(at, w->eye), w->forward);
        item->order = frame.item_count - draw->first;
        item->group = (uint64_t)item->sprite;
        frame.item_count++;
    }
}

/* A sprite on the layer (wgf_gfx_sprite3d.c), culled by the box its quad can reach, retained: a
 * nine-slice as its pieces, each a quad of its own. */
static void visit_sprite(wgf_actor_t actor, const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *world, void *user)
{
    walk_models_t *w = (walk_models_t *)user;
    const float *nine = actor_ptr->as.sprite.nine;
    wgf_gfx_priv_sprite_quad_t quad, pieces[9];
    sg_view view;
    sg_sampler sampler;
    wgf_vec3_t at, reach;
    float r;
    int count = 0, i;
    (void)actor;
    if (actor_ptr->type != WGF_ACTOR_KIND_SPRITE ||
        !wgf_gfx_priv_sprite_quad(actor_ptr, *world, &quad, &view, &sampler)) {
        return;
    }
    at = wgf_mat4_get_translation(*world);
    if (actor_ptr->as.sprite.depth_offset != 0.0f) { /* drawn nearer: over what is at its place */
        const wgf_vec3_t shift = toward_camera(w, at, actor_ptr->as.sprite.depth_offset);
        at = wgf_vec3_add(at, shift);
        quad.position[0] += shift.x, quad.position[1] += shift.y, quad.position[2] += shift.z;
    }
    r = wgf_gfx_priv_sprite_radius(actor_ptr, *world);
    reach = wgf_vec3_make(r, r, r);
    if (w->culling && outside((const float(*)[4])w->planes, wgf_vec3_sub(at, reach), wgf_vec3_add(at, reach))) return;
    if (sprite_nine != NULL && (nine[0] > 0.0f || nine[1] > 0.0f || nine[2] > 0.0f || nine[3] > 0.0f)) {
        count = sprite_nine(actor_ptr, *world, &quad, pieces);
    }
    if (count == 0) {
        keep_sprite_quad(w, actor_ptr, &quad, view, sampler, at, reach);
        return;
    }
    for (i = 0; i < count; i++) keep_sprite_quad(w, actor_ptr, &pieces[i], view, sampler, at, reach);
}

/* The sprites of one pass, OPAQUE and MASK (`additive` false) or ADD, recorded grouped by
 * texture and mode: an item containing their batches. */
static void sprite_pass_item(bool additive, int camera)
{
    int first, count, i, held = 0;
    item_t *item;
    wgf_gfx_priv_sprite_batch_begin_unordered();
    for (i = 0; i < frame.sprite_count; i++) {
        const sprite_record_t *r = &frame.sprites[i];
        if (r->mode == WGF_ALPHA_MODE_BLEND || (r->mode == WGF_ALPHA_MODE_ADD) != additive) continue;
        wgf_gfx_priv_sprite_batch_add_3d(&r->quad, r->view, r->sampler, (wgf_alpha_mode_t)r->mode, camera, false);
        held++;
    }
    first = wgf_gfx_priv_sprite_batch_end_unordered(false, &count);
    if (held == 0) return;
    if (first < 0 || (item = new_item()) == NULL) return;
    item->sprite_batch = first;
    item->sprite_batches = count;
    item->blended = item->additive = additive;
    item->order = frame.item_count - frame.draws[frame.draw_count].first;
    item->group = additive ? UINT64_MAX : 0; /* opaque sprites first among the opaque parts */
    frame.item_count++;
}

/* After the sort: the see-through sprites recorded in its order, neighbours alike in one
 * batch (the items after the first of a batch not retaining any of their own). */
static void record_sprites(const layer_draw_t *draw, int camera)
{
    int i, last = -2;
    for (i = draw->first; i < draw->first + draw->count; i++) {
        item_t *item = &frame.items[i];
        const sprite_record_t *r;
        int b;
        if (item->sprite < 0) {
            last = -2;
            continue;
        }
        r = &frame.sprites[item->sprite];
        b = wgf_gfx_priv_sprite_batch_add_3d(&r->quad, r->view, r->sampler, WGF_ALPHA_MODE_BLEND, camera,
                                             last == i - 1);
        if (b >= 0 && last == i - 1 && b == frame.items[i - 1].sprite_batch) {
            item->sprite_batches = 0; /* joined the batch drawn with the item before */
            item->sprite_batch = b;
        } else {
            item->sprite_batch = b;
            item->sprite_batches = b >= 0 ? 1 : 0;
        }
        last = i;
    }
}

/* Opaque first, alike ones together (by their keys' hash, then as found); then the
 * see-through ones, farthest first. */
static int compare_items(const void *lhs, const void *rhs)
{
    const item_t *a = (const item_t *)lhs, *b = (const item_t *)rhs;
    if (a->blended != b->blended) return a->blended ? 1 : -1;
    if (a->additive != b->additive) return a->additive ? 1 : -1;
    if (a->blended && a->depth != b->depth) return a->depth > b->depth ? -1 : 1;
    if (!a->blended && a->group != b->group) return a->group < b->group ? -1 : 1;
    return (a->order > b->order) - (a->order < b->order);
}

/* What the sort orders an item by, small: the items are moved once, after it, not at every
 * swap (an item is about 200 bytes; 16,000 see-through sprites sorted whole were most of a
 * frame). */

/* Whether key `a` draws before key `b`. */
static bool key_before(const sort_key_t *a, const sort_key_t *b)
{
    if (a->blended != b->blended) return b->blended;
    if (a->additive != b->additive) return b->additive;
    if (a->blended && a->depth != b->depth) return a->depth > b->depth;
    if (!a->blended && a->nearest != b->nearest) return a->nearest < b->nearest;
    if (!a->blended && a->group != b->group) return a->group < b->group;
    return a->order < b->order;
}

/* Sorts `count` keys by key_before, with `spare` as room for as many. A merge sort with its
 * comparison inlined: qsort's call for each comparison was a tenth of drawing 400 robots.
 * Runs of 16 are sorted by insertion first. */
static void sort_keys(sort_key_t *keys, sort_key_t *spare, int count)
{
    sort_key_t *from = keys, *to = spare, *swap;
    int width, i, j, lo;
    for (lo = 0; lo < count; lo += 16) {
        const int hi = lo + 16 < count ? lo + 16 : count;
        for (i = lo + 1; i < hi; i++) {
            const sort_key_t key = keys[i];
            for (j = i; j > lo && key_before(&key, &keys[j - 1]); j--) keys[j] = keys[j - 1];
            keys[j] = key;
        }
    }
    for (width = 16; width < count; width *= 2) {
        for (lo = 0; lo < count; lo += 2 * width) {
            const int mid = lo + width < count ? lo + width : count;
            const int hi = lo + 2 * width < count ? lo + 2 * width : count;
            int a = lo, b = mid, k = lo;
            while (a < mid && b < hi) to[k++] = key_before(&from[b], &from[a]) ? from[b++] : from[a++];
            while (a < mid) to[k++] = from[a++];
            while (b < hi) to[k++] = from[b++];
        }
        swap = from;
        from = to;
        to = swap;
    }
    if (from != keys) memcpy(keys, from, sizeof(sort_key_t) * (size_t)count);
}


/* A draw's items in drawing order (key_before's): opaque first, alike ones together, the nearest
 * such group first; then the see-through ones, farthest first; the added ones last. */
static void sort_items(int first, int count)
{
    int i;
    if (count < 2) return;
    if (count > sorting.capacity) {
        sort_key_t *keys = (sort_key_t *)realloc(sorting.keys, sizeof(sort_key_t) * (size_t)count);
        sort_key_t *spare =
            keys != NULL ? (sort_key_t *)realloc(sorting.spare, sizeof(sort_key_t) * (size_t)count) : NULL;
        if (keys != NULL) sorting.keys = keys;
        if (spare != NULL) sorting.spare = spare;
        if (keys == NULL || spare == NULL) { /* out of memory: sorted whole, slower */
            qsort(&frame.items[first], (size_t)count, sizeof(item_t), compare_items);
            return;
        }
        sorting.capacity = count;
    }
    for (i = 0; i < count; i++) {
        const item_t *item = &frame.items[first + i];
        sort_key_t *key = &sorting.keys[i];
        key->depth = item->depth;
        key->order = item->order;
        key->group = item->group;
        key->nearest = 0.0f;
        key->item = first + i;
        key->blended = item->blended;
        key->additive = item->additive;
    }
    sort_keys(sorting.keys, sorting.spare, count);
    { /* the opaque groups, each still together, the nearest first: a pixel hidden by what is already drawn
         isn't shaded, and shading is most of a frame of many lights (2 ms of 24 in a hall of 100, on an
         integrated GPU). A group is as near as its nearest item */
        int from = 0;
        while (from < count && !sorting.keys[from].blended) {
            const uint64_t group = sorting.keys[from].group;
            float nearest = sorting.keys[from].depth;
            int to = from + 1, k;
            for (; to < count && !sorting.keys[to].blended && sorting.keys[to].group == group; to++) {
                if (sorting.keys[to].depth < nearest) nearest = sorting.keys[to].depth;
            }
            for (k = from; k < to; k++) sorting.keys[k].nearest = nearest;
            from = to;
        }
        if (from > 1) sort_keys(sorting.keys, sorting.spare, from);
    }
    /* The items moved into their order where they are, a cycle of the permutation at a time:
     * each item is moved once, and one is held aside per cycle. A copy into a spare array and back
     * moved each twice, which was a tenth of drawing 200 robots on a phone. A key's item is set to
     * -1 once its place is filled. */
    for (i = 0; i < count; i++) {
        item_t held;
        int at = i, from;
        if (sorting.keys[i].item < 0 || sorting.keys[i].item == first + i) continue;
        held = frame.items[first + i];
        while ((from = sorting.keys[at].item - first) != i) {
            frame.items[first + at] = frame.items[first + from];
            sorting.keys[at].item = -1;
            at = from;
        }
        frame.items[first + at] = held;
        sorting.keys[at].item = -1;
    }
}

/* A text on the layer (its kind's place_3d, wgf_gfx_text.c), culled by the box around its
 * block: always a see-through item (its glyphs' edges blend), sorted by where it is. libwgt's. */
static void visit_text(wgf_actor_t actor, const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *world, void *user)
{
    const walk_models_t *w = (const walk_models_t *)user;
    const wgf_gfx_priv_actor_kind_t *kind;
    layer_draw_t *draw = &frame.draws[frame.draw_count];
    wgf_mat4_t plane;
    wgf_vec3_t corners[4], lo, hi, at;
    item_t *item;
    int k;
    if (actor_ptr->type != WGF_ACTOR_KIND_TEXT) return;
    kind = wgf_gfx_priv_actor_get_kind(WGF_ACTOR_KIND_TEXT); /* set: there is text */
    if (kind == NULL || kind->place_3d == NULL ||
        !kind->place_3d(actor_ptr, *world, &w->sprite_view, &plane, corners)) {
        return;
    }
    at = wgf_mat4_get_translation(*world);
    if (actor_ptr->as.text.depth_offset != 0.0f) { /* drawn nearer: over the sprite it labels */
        const wgf_vec3_t shift = toward_camera(w, at, actor_ptr->as.text.depth_offset);
        at = wgf_vec3_add(at, shift);
        plane.m[12] += shift.x, plane.m[13] += shift.y, plane.m[14] += shift.z;
        for (k = 0; k < 4; k++) corners[k] = wgf_vec3_add(corners[k], shift);
    }
    lo = hi = corners[0];
    for (k = 1; k < 4; k++) {
        lo = wgf_vec3_make(fminf(lo.x, corners[k].x), fminf(lo.y, corners[k].y), fminf(lo.z, corners[k].z));
        hi = wgf_vec3_make(fmaxf(hi.x, corners[k].x), fmaxf(hi.y, corners[k].y), fmaxf(hi.z, corners[k].z));
    }
    if (w->culling && outside((const float(*)[4])w->planes, lo, hi)) return;
    if (!grow((void **)&frame.texts, &frame.text_capacity, frame.text_count + 1, sizeof(text_record_t))) return;
    item = new_item();
    if (item == NULL) return;
    frame.texts[frame.text_count].actor = actor;
    frame.texts[frame.text_count].plane = plane;
    item->text = frame.text_count++;
    item->blended = true;
    item->depth = wgf_vec3_dot(wgf_vec3_sub(at, w->eye), w->forward);
    item->order = frame.item_count - draw->first;
    item->group = (uint64_t)item->order; /* alone */
    frame.item_count++;
}

/* Each sorted text's glyphs into a side layer of its own, through the draw's camera, the
 * layer drawn in its place among the see-through items. */
static void record_texts(layer_draw_t *draw)
{
    const wgf_gfx_priv_actor_kind_t *kind = wgf_gfx_priv_actor_get_kind(WGF_ACTOR_KIND_TEXT);
    int i;
    for (i = draw->first; i < draw->first + draw->count; i++) {
        item_t *item = &frame.items[i];
        const text_record_t *text;
        const wgf_gfx_priv_actor_t *actor_ptr;
        if (item->text < 0) continue;
        text = &frame.texts[item->text];
        actor_ptr = wgf_gfx_priv_actor_of(text->actor);
        item->text = -1;
        if (actor_ptr == NULL || kind == NULL || kind->draw_3d == NULL) continue;
        item->text = wgf_gfx_priv_render_begin_side_layer(draw->view_proj.m);
        if (item->text < 0) continue;
        if (draw->fogged) { /* a text is one color: seen through the fog where it is */
            const wgf_vec3_t offset =
                wgf_vec3_sub(wgf_vec3_make(text->plane.m[12], text->plane.m[13], text->plane.m[14]),
                             draw->camera_position);
            wgf_gfx_priv_actor_t seen_text = *actor_ptr;
            wgf_gfx_priv_text_t *colors = &seen_text.as.text;
            colors->color = wgf_gfx_priv_fog->fade(&draw->fog, offset, colors->color);
            colors->outline_color = wgf_gfx_priv_fog->fade(&draw->fog, offset, colors->outline_color);
            colors->shadow_color = wgf_gfx_priv_fog->fade(&draw->fog, offset, colors->shadow_color);
            kind->draw_3d(&seen_text, &text->plane);
        } else {
            kind->draw_3d(actor_ptr, &text->plane);
        }
        wgf_gfx_priv_render_end_side_layer();
    }
}

static void replay(int index);

/* `layer` seen through `camera`, recorded for the frame's end; `screen`: the screen's view,
 * though drawn into a target (the 3D scale's). */
static void draw_through(wgf_actor_t layer, wgf_actor_t camera, bool screen)
{
    const wgf_gfx_priv_actor_t *layer_ptr = layer_of(layer);
    float x, y, width, height, ambient[4];
    walk_models_t w;
    layer_draw_t *draw;
    wgf_mat4_t camera_world;

    if (layer_ptr == NULL || wgf_actor_get_kind(camera) != WGF_ACTOR_KIND_CAMERA3D || !wgf_gfx_priv_is_in_frame()) {
        return;
    }
    if (layer_ptr->as.layer3d.depth_cleared && clear_depth != NULL) clear_depth(); /* in the pass it draws into */
    if (!grow((void **)&frame.draws, &frame.draw_capacity, frame.draw_count + 1, sizeof(layer_draw_t))) return;
    if (frame.serial == 0) frame.serial = 1; /* the first frame's: 0 is none's */
    draw = &frame.draws[frame.draw_count];
    memset(draw, 0, sizeof(*draw));
    draw->shapes = draw->simple_decals = -1;
    wgf_gfx_priv_render_get_visible(&x, &y, &width, &height);
    draw->view_proj = wgf_gfx_priv_camera3d_view_projection(camera, height > 0.0f ? width / height : 1.0f,
                                                            &draw->camera_position);
    draw->clip_proj = wgf_gfx_priv_render_clip(draw->view_proj);
    draw->flipped = wgf_gfx_priv_render_is_flipped();
    draw->screen = screen || wgf_gfx_priv_render_get_pass() == 0;
    draw->layer = layer;
    wgf_gfx_priv_render_get_visible_viewport(draw->viewport);
    layer_ptr = layer_of(layer);
    linear_color(layer_ptr->as.layer3d.ambient_color, ambient);
    draw->ambient[0] = ambient[0] * layer_ptr->as.layer3d.ambient_intensity;
    draw->ambient[1] = ambient[1] * layer_ptr->as.layer3d.ambient_intensity;
    draw->ambient[2] = ambient[2] * layer_ptr->as.layer3d.ambient_intensity;
    draw->tonemap = layer_ptr->as.layer3d.tonemap;
    draw->exposure = layer_ptr->as.layer3d.exposure;
    draw->environment = layer_ptr->as.layer3d.environment;
    draw->environment_intensity = layer_ptr->as.layer3d.environment_intensity;
    draw->environment_rotation = layer_ptr->as.layer3d.environment_rotation;
    draw->background = layer_ptr->as.layer3d.background;
    draw->background_blur = layer_ptr->as.layer3d.background_blur;
    draw->background_intensity = draw->background == draw->environment ? draw->environment_intensity : 1.0f;
    draw->background_rotation = draw->background == draw->environment ? draw->environment_rotation : 0.0f;
    w.culling = layer_ptr->as.layer3d.culling;
    frustum_planes(&draw->view_proj, w.planes);
    camera_world = wgf_gfx_priv_actor_get_world_matrix(camera);
    w.eye = draw->camera_position;
    w.orthographic = wgf_gfx_priv_actor_of(camera)->as.camera3d.orthographic;
    w.forward = wgf_vec3_normalize(wgf_mat4_transform_direction(camera_world, wgf_vec3_make(0.0f, 0.0f, -1.0f)));
    w.right = wgf_vec3_normalize(wgf_mat4_transform_direction(camera_world, wgf_vec3_make(1.0f, 0.0f, 0.0f)));
    w.up = wgf_vec3_normalize(wgf_mat4_transform_direction(camera_world, wgf_vec3_make(0.0f, 1.0f, 0.0f)));
    { /* the camera as the shadow fits see it */
        const wgf_gfx_priv_camera3d_t *lens = &wgf_gfx_priv_actor_of(camera)->as.camera3d;
        draw->shadow_camera.position = draw->camera_position;
        draw->shadow_camera.forward = w.forward;
        draw->shadow_camera.up =
            wgf_vec3_normalize(wgf_mat4_transform_direction(camera_world, wgf_vec3_make(0.0f, 1.0f, 0.0f)));
        draw->shadow_camera.orthographic = lens->orthographic;
        draw->shadow_camera.fov = lens->fov;
        draw->shadow_camera.ortho_height = lens->ortho_height;
        draw->shadow_camera.near_z = lens->near_z;
        draw->shadow_camera.aspect = height > 0.0f ? width / height : 1.0f;
        draw->fogged = wgf_gfx_priv_fog != NULL &&
                       wgf_gfx_priv_fog->fill(&layer_ptr->as.layer3d, &draw->shadow_camera, lens->far_z, draw->viewport,
                                              wgf_render_get_height(), draw->flipped, &draw->fog);
    }

    /* its lights first, every model lit by the same list; then its models */
    draw->first_light = frame.light_count;
    gather(layer);
    frame.draws[frame.draw_count].volumes =
        wgf_gfx_priv_light_volumes != NULL && wgf_gfx_priv_light_volumes->begin(layer);
    visit_lights(&w);
    draw = &frame.draws[frame.draw_count];
    draw->light_count = frame.light_count - draw->first_light;
    draw->first = frame.item_count;
    w.decals = decals.record != NULL && layer_ptr->as.layer3d.decal_mode == WGF_DECAL_MODE_FULL;
    w.simple_decals = decals.record != NULL && simple_decals.cut != NULL &&
                      layer_ptr->as.layer3d.decal_mode == WGF_DECAL_MODE_SIMPLE;
    if (w.decals || w.simple_decals) {
        decals.begin();
        visit_each(visit_decal, &w);
    }
    w.cells = wgf_gfx_priv_light_cells != NULL &&
              layer_ptr->as.layer3d.lighting == WGF_LAYER3D_LIGHTING_PER_PIXEL;
    if (w.cells) wgf_gfx_priv_light_cells->begin();
    visit_each(visit_model, &w);
    if (w.simple_decals) {
        int count;
        const wgf_gfx_priv_decal_record_t *recorded = decals.recorded(&count);
        draw->simple_decals =
            simple_decals.cut(recorded, count, frame.items + draw->first, frame.item_count - draw->first);
    }
    if (emitters_drawn.record != NULL) light_here(&w.light);
    visit_each(visit_self_drawn, &w);
    /* its sprites: the depth-tested ones grouped into one item, the added ones into another,
       each blended one an item of its own until the sort has placed it */
    w.sprite_view = wgf_gfx_priv_sprite_view_of(camera_world);
    w.sprite_camera = -1;
    frame.sprite_count = 0;
    visit_each(visit_sprite, &w);
    if (frame.sprite_count > 0) {
        sprite_pass_item(false, w.sprite_camera);
        sprite_pass_item(true, w.sprite_camera);
    }
    if (w.cells) {
        draw = &frame.draws[frame.draw_count];
        draw->cells = wgf_gfx_priv_light_cells->build(frame.draw_count, draw, &frame.lights[draw->first_light]);
    }
    frame.text_count = 0;
    visit_each(visit_text, &w);
    draw = &frame.draws[frame.draw_count];
    draw->count = frame.item_count - draw->first;
    sort_items(draw->first, draw->count);
    if (frame.sprite_count > 0) record_sprites(draw, w.sprite_camera);
    visit_each(visit_shape, NULL); /* immediate mode: they don't move anything in the pool */
    draw = &frame.draws[frame.draw_count];
    if (draw->shapes >= 0) wgf_gfx_priv_render_end_side_layer();
    if (frame.text_count > 0) record_texts(draw);
    if (wgf_gfx_priv_render_add_command(replay, frame.draw_count)) frame.draw_count++;
}

/* A view with its layer's look where it has one, at the 3D scale where it is set, else as it is. */
static void draw_view(wgf_actor_t layer, wgf_actor_t camera)
{
    if (layer3d_look != NULL && layer3d_look(layer, camera, draw_through)) return;
    if (layer3d_scaled == NULL || !layer3d_scaled(layer, camera, draw_through)) draw_through(layer, camera, false);
}

void wgf_layer3d_draw(wgf_actor_t layer)
{
    wgf_gfx_priv_actor_t *layer_ptr;
    const wgf_actor_t camera = wgf_layer3d_get_camera(layer);
    wgf_core_priv_timing_begin(); /* the drawing of a frame's parts */
    draw_view(layer, camera);
    layer_ptr = wgf_gfx_priv_actor_of_silently(layer);
    if (layer_ptr != NULL && layer_ptr->type == WGF_ACTOR_KIND_LAYER3D && camera != 0) {
        wgf_gfx_priv_render_note_drawn(&layer_ptr->as.layer3d.drawn_frame, &layer_ptr->as.layer3d.drawn_order);
    }
    wgf_core_priv_timing_end(WGF_CORE_PRIV_TIMED_DRAW);
}

void wgf_layer3d_draw_with(wgf_actor_t layer, wgf_actor_t camera)
{
    wgf_core_priv_timing_begin(); /* the drawing of a frame's parts */
    draw_view(layer, camera);
    wgf_core_priv_timing_end(WGF_CORE_PRIV_TIMED_DRAW);
}

/* ------------------------------------------------------------ the replay ---- */

static sg_image one_pixel(uint8_t r, uint8_t g, uint8_t b, uint8_t a, sg_view *view)
{
    const uint8_t pixel[4] = {r, g, b, a};
    sg_image_desc desc;
    sg_view_desc view_desc;
    sg_image image;
    memset(&desc, 0, sizeof(desc));
    desc.width = desc.height = 1;
    desc.pixel_format = SG_PIXELFORMAT_RGBA8;
    desc.data.ptr = pixel;
    desc.data.size = sizeof(pixel);
    image = sg_make_image(&desc);
    memset(&view_desc, 0, sizeof(view_desc));
    view_desc.texture.image = image;
    *view = sg_make_view(&view_desc);
    return image;
}

static sg_backend shader_backend(void)
{
    const sg_backend backend = sg_query_backend();
    return backend == SG_BACKEND_DUMMY ? SG_BACKEND_GLCORE : backend;
}

static void ensure_ready(void)
{
    if (frame.ready) return;
    frame.white_image = one_pixel(255, 255, 255, 255, &frame.white_view);
    frame.flat_normal_image = one_pixel(128, 128, 255, 255, &frame.flat_normal_view);
    frame.sampler = wgf_gfx_priv_texture_sampler(WGF_TEXTURE_WRAP_REPEAT, WGF_TEXTURE_WRAP_REPEAT,
                                                 WGF_TEXTURE_FILTER_LINEAR, true);
    { /* what the shader's shadow map is when actors don't cast: never read, but bound */
        sg_image_desc image;
        sg_sampler_desc sampler;
        sg_view_desc view;
        memset(&image, 0, sizeof(image));
        image.type = SG_IMAGETYPE_ARRAY;
        image.usage.depth_stencil_attachment = true;
        image.width = image.height = 1;
        image.num_slices = 1;
        image.pixel_format = SG_PIXELFORMAT_DEPTH;
        image.sample_count = 1; /* never the window's: an array can't be multisampled */
        frame.no_shadow_image = sg_make_image(&image);
        memset(&view, 0, sizeof(view));
        view.texture.image = frame.no_shadow_image;
        frame.no_shadow_view = sg_make_view(&view);
        memset(&sampler, 0, sizeof(sampler));
        sampler.min_filter = sampler.mag_filter = SG_FILTER_LINEAR;
        sampler.wrap_u = sampler.wrap_v = SG_WRAP_CLAMP_TO_EDGE;
        sampler.compare = SG_COMPAREFUNC_LESS_EQUAL;
        frame.no_shadow_sampler = sg_make_sampler(&sampler);
    }
    { /* what the shader's environment is with none: never read, but bound */
        static const uint8_t black[6 * 4] = {0};
        sg_image_desc image;
        sg_view_desc view;
        memset(&image, 0, sizeof(image));
        image.type = SG_IMAGETYPE_CUBE;
        image.width = image.height = 1;
        image.pixel_format = SG_PIXELFORMAT_RGBA8;
        image.data.ptr = black;
        image.data.size = sizeof(black);
        frame.no_environment_image = sg_make_image(&image);
        memset(&view, 0, sizeof(view));
        view.texture.image = frame.no_environment_image;
        frame.no_environment_view = sg_make_view(&view);
    }
    { /* and for decals */
        static const uint8_t clear[4] = {0};
        sg_image_desc image;
        sg_view_desc view;
        memset(&image, 0, sizeof(image));
        image.type = SG_IMAGETYPE_ARRAY;
        image.width = image.height = image.num_slices = 1;
        image.pixel_format = SG_PIXELFORMAT_RGBA8;
        image.data.ptr = clear;
        image.data.size = sizeof(clear);
        frame.no_decal_image = sg_make_image(&image);
        memset(&view, 0, sizeof(view));
        view.texture.image = frame.no_decal_image;
        frame.no_decal_view = sg_make_view(&view);
    }
    frame.white_cube_image = wgf_gfx_priv_render_white_cube(&frame.white_cube_view);
    frame.ready = true;
}

/* The alpha below which an item's pixel isn't drawn: a sprite's own, a MASK material's cutoff, or 0
 * (none). */
static float alpha_cutoff(const item_t *item, const wgf_gfx_priv_material_t *material)
{
    return item->material_sprite                          ? item->cutoff
           : material->alpha_mode == WGF_ALPHA_MODE_MASK ? material->alpha_cutoff
                                                         : 0.0f;
}

/* What a model's shader is made of: its vertex shader (static, skinned, or a skinned primitive's
 * rigid triangles without the joints' blend), and its fragment shader, unlit, or lit with only
 * the parts the draw uses (shadows, a sun's alone, point and spot lights' alone, or any lights', an
 * environment's light, the material's maps); each with the alpha test or without (a material that doesn't cut any pixel
 * away doesn't pay for it). A phone's GPU sets a shader's registers by all of it, so a part skipped at
 * run time still costs. */
typedef struct {
    bool skinned, rigid, alpha_tested, unlit, shadows, environment, maps;
    /* the shadows are one directional light's, at the hard or soft filter, or point lights' and spots' at
       those, and nothing is cut away: a cheaper lookup's, whose shaders are for that alone, as each is text an
       application downloads */
    bool sun, local;
    /* its light loop's form: every light of the part with all of its highlight, none with any, or neither
       (LIGHTS_FULL and the others; wgf_light_set_specular), or its pixels' own (LIGHTS_CELLS and
       LIGHTS_CELLS_MANY) */
    int lights;
    bool decals; /* a lit one's: some are laid on it (wgf_gfx_model_decals.glsl) */
    bool fogged; /* with the layer's fog around it (wgf_gfx_fog.c) */
    bool baked; /* a lit one's: with a light volume's light (wgf_gfx_light_volume.c) */
} shader_kind_t;

/* where the variants with decals have them, which the shader here doesn't (wgf_gfx_model_blocks.glsl) */
#define VIEW_DECALS 11
#define UB_DECALS 5

/* LIGHTS_CELLS: its pixels' lights, in place of LIGHTS_MIXED's functions (wgf_gfx_light_cells.c); LIGHTS_CELLS_MANY: up
 * to 16 of them, apart, as a pixel of 8 would cost more by it */
enum { LIGHTS_FULL, LIGHTS_PLAIN, LIGHTS_MIXED, LIGHTS_CELLS, LIGHTS_CELLS_MANY, LIGHTS_KINDS };
/* the kinds with decals are numbered after the rest, those with a light volume after all of them, and those with fog
 * after all of those */
enum { DECALS_FROM = 3 * LIGHTS_KINDS, BAKED_FROM = 2 * DECALS_FROM, FOGGED_FROM = 2 * BAKED_FROM };

static const char *fragment_source(sg_backend backend, int fragment, int lights, bool with_decals);

/* Whether a form reads its pixels' lights. */
static bool is_cells(int lights)
{
    return lights == LIGHTS_CELLS || lights == LIGHTS_CELLS_MANY;
}

/* fragment_source's, or, for its pixels' lights, what is made of it once and retained. */
static const char *form_source(int fragment, int lights, bool with_decals)
{
    const bool cells = is_cells(lights);
    char **own = &frame.fragments[((with_decals ? LIGHTS_KINDS : 0) + lights) * MODEL_FRAGMENTS + fragment];
    const char *text;
    if (*own != NULL || (cells && wgf_gfx_priv_light_cells == NULL)) return *own;
    text = fragment_source(shader_backend(), fragment, cells ? LIGHTS_MIXED : lights, with_decals);
    if (cells && text != NULL) text = *own = wgf_gfx_priv_light_cells->patch(text, lights == LIGHTS_CELLS_MANY);
    return text;
}

/* The kind's index in frame.shaders: its light loop's form, its vertex shader's, and its fragment shader's,
 * numbered as fragment_source's table. */
static int shader_index(const shader_kind_t *kind)
{
    const int vertex = !kind->skinned ? 0 : kind->rigid ? 2 : 1;
    const int parts = (kind->shadows ? 1 : 0) + (kind->environment ? 2 : 0) + (kind->maps ? 4 : 0);
    const int whole = (kind->alpha_tested ? 0 : 1) + (kind->unlit ? 0 : 2 + 2 * parts);
    const int fragment = !kind->shadows ? whole : kind->sun ? 18 + parts / 2 : kind->local ? 22 + parts / 2 : whole;
    return ((kind->fogged ? FOGGED_FROM : 0) + (kind->baked ? BAKED_FROM : 0) + (kind->decals ? DECALS_FROM : 0) +
            (kind->unlit ? LIGHTS_FULL : kind->lights) * 3 + vertex) *
               MODEL_FRAGMENTS + fragment;
}

/* The kind's index, taken apart: its fragment shader, its light loop's form, and whether it has decals, a light
 * volume, and fog, each of which is put into the text without it. */
static const char *fragment_of(int index)
{
    const int fragment = index % MODEL_FRAGMENTS, whole = index / (3 * MODEL_FRAGMENTS);
    const int form = whole % (2 * LIGHTS_KINDS), baked = whole % (4 * LIGHTS_KINDS);
    const char *text = form_source(fragment, form % LIGHTS_KINDS, form >= LIGHTS_KINDS);
    if (baked != form && text != NULL) {
        char **own = &frame.fragments[baked * MODEL_FRAGMENTS + fragment];
        if (*own == NULL && wgf_gfx_priv_light_volumes != NULL) *own = wgf_gfx_priv_light_volumes->patch(text);
        text = *own;
    }
    if (whole != baked && text != NULL) {
        char **own = &frame.fragments[whole * MODEL_FRAGMENTS + fragment];
        if (*own == NULL && wgf_gfx_priv_fog != NULL) *own = wgf_gfx_priv_fog->wrap(text);
        text = *own;
    }
    return text;
}

/* Where the texts that environments and shadows link are (wgf_gfx_layer3d_shader_environment.c and _shadows.c):
 * set as each is installed, so an application without one doesn't download its shaders. */
static wgf_gfx_priv_shader_texts_t environment_texts, shadow_texts;

void wgf_gfx_priv_layer3d_set_environment_texts(wgf_gfx_priv_shader_texts_t texts)
{
    environment_texts = texts;
}

void wgf_gfx_priv_layer3d_set_shadow_texts(wgf_gfx_priv_shader_texts_t texts)
{
    shadow_texts = texts;
}

/* A part's text: one of the `shared`, which are in groups (tools/gen_shaders.py's GROUPS), the first of them
 * `text` and each group's first part in `groups`, or the decals' own, numbered after them. NULL for a part
 * the application doesn't link. */
static const uint8_t *part_text(sg_backend backend, int index, const uint8_t *text, const uint32_t *ends,
                                const uint8_t *groups, size_t *size)
{
    const int shared = groups[4];
    const uint32_t from = index > 0 && index < shared ? ends[index - 1] : 0;
    int group = 0;
    *size = 0;
    if (index >= shared) return decals.text(backend, index, shared, size);
    while (index >= groups[group + 1]) group++;
    if (group == 1 || group == 3) text = environment_texts != NULL ? environment_texts(backend, group == 3) : NULL;
    if (group == 2) text = shadow_texts != NULL ? shadow_texts(backend, false) : NULL;
    if (text == NULL) return NULL;
    *size = ends[index] - from;
    return text + from - (groups[group] > 0 ? ends[groups[group] - 1] : 0);
}

/* Fragment shader `fragment`'s text (numbered as shader_index's) for `backend`, for a part whose lights all
 * have a highlight (LIGHTS_FULL), or whose lights don't (the shader's twin, compiled for some of them: for
 * none, with the function that calls the loops swapped for that form's, and the loop with highlights left
 * out). Joined from the functions it shares with the others (tools/gen_shaders.py's share_functions) the first
 * time, and retained. NULL where the backend or the application doesn't have it, or memory ran out. */
static const char *fragment_source(sg_backend backend, int fragment, int lights, bool with_decals)
{
    const uint8_t *parts = NULL, *text = NULL, *groups = NULL, *swap = NULL;
    const uint32_t *ends = NULL;
    const int slot = ((with_decals ? LIGHTS_KINDS : 0) + lights) * MODEL_FRAGMENTS + fragment;
    const bool twin = lights != LIGHTS_FULL && fragment >= 2; /* an unlit one doesn't have any */
    uint8_t list[64];
    size_t length = 0;
    char *joined;
    int count = 0, swaps = 0, i, k;
#define FRAGMENTS(b)                                                                                                   \
    fs_unlit_test_parts_##b, fs_unlit_parts_##b, fs_lit_test_parts_##b, fs_lit_parts_##b,                              \
    fs_lit_shadows_test_parts_##b, fs_lit_shadows_parts_##b, fs_lit_env_test_parts_##b, fs_lit_env_parts_##b,          \
    fs_lit_shadows_env_test_parts_##b, fs_lit_shadows_env_parts_##b, fs_lit_maps_test_parts_##b,                       \
    fs_lit_maps_parts_##b, fs_lit_shadows_maps_test_parts_##b, fs_lit_shadows_maps_parts_##b,                          \
    fs_lit_env_maps_test_parts_##b, fs_lit_env_maps_parts_##b, fs_lit_shadows_env_maps_test_parts_##b,                 \
    fs_lit_shadows_env_maps_parts_##b, fs_lit_sun_parts_##b, fs_lit_sun_env_parts_##b, fs_lit_sun_maps_parts_##b,      \
    fs_lit_sun_env_maps_parts_##b, fs_lit_local_parts_##b, fs_lit_local_env_parts_##b, fs_lit_local_maps_parts_##b,    \
    fs_lit_local_env_maps_parts_##b
#define TWINS(b)                                                                                                       \
    fs_lit_test_some_parts_##b, fs_lit_some_parts_##b, fs_lit_shadows_test_some_parts_##b,                             \
    fs_lit_shadows_some_parts_##b, fs_lit_env_test_some_parts_##b, fs_lit_env_some_parts_##b,                          \
    fs_lit_shadows_env_test_some_parts_##b, fs_lit_shadows_env_some_parts_##b, fs_lit_maps_test_some_parts_##b,        \
    fs_lit_maps_some_parts_##b, fs_lit_shadows_maps_test_some_parts_##b, fs_lit_shadows_maps_some_parts_##b,           \
    fs_lit_env_maps_test_some_parts_##b, fs_lit_env_maps_some_parts_##b,                                               \
    fs_lit_shadows_env_maps_test_some_parts_##b, fs_lit_shadows_env_maps_some_parts_##b, fs_lit_sun_some_parts_##b,    \
    fs_lit_sun_env_some_parts_##b, fs_lit_sun_maps_some_parts_##b, fs_lit_sun_env_maps_some_parts_##b,                 \
    fs_lit_local_some_parts_##b, fs_lit_local_env_some_parts_##b, fs_lit_local_maps_some_parts_##b,                    \
    fs_lit_local_env_maps_some_parts_##b
#if defined(SOKOL_GLCORE)
    static const uint8_t *const glcore[MODEL_FRAGMENTS] = {FRAGMENTS(glsl410)};
    static const uint8_t *const glcore_twins[MODEL_FRAGMENTS - 2] = {TWINS(glsl410)};
    if (backend == SG_BACKEND_GLCORE) {
        parts = twin ? glcore_twins[fragment - 2] : glcore[fragment];
        text = wgf_gfx_model_text_base_glsl410;
        ends = wgf_gfx_model_ends_glsl410;
        groups = wgf_gfx_model_groups_glsl410;
        swap = wgf_gfx_model_lights_glsl410;
        swaps = (int)sizeof(wgf_gfx_model_lights_glsl410);
    }
#endif
#if defined(SOKOL_GLES3)
    static const uint8_t *const gles3[MODEL_FRAGMENTS] = {FRAGMENTS(glsl300es)};
    static const uint8_t *const gles3_twins[MODEL_FRAGMENTS - 2] = {TWINS(glsl300es)};
    if (backend == SG_BACKEND_GLES3) {
        parts = twin ? gles3_twins[fragment - 2] : gles3[fragment];
        text = wgf_gfx_model_text_base_glsl300es;
        ends = wgf_gfx_model_ends_glsl300es;
        groups = wgf_gfx_model_groups_glsl300es;
        swap = wgf_gfx_model_lights_glsl300es;
        swaps = (int)sizeof(wgf_gfx_model_lights_glsl300es);
    }
#endif
#undef FRAGMENTS
#undef TWINS
    if (with_decals) parts = decals.parts(backend, fragment - 2, twin); /* some of them its own */
    if (parts == NULL || frame.fragments[slot] != NULL) return frame.fragments[slot];
    for (i = 1; i <= parts[0] && count < (int)sizeof(list); i++) {
        uint8_t piece = parts[i];
        bool left_out = false;
        if (twin && lights == LIGHTS_PLAIN) { /* swap[0] and [1]: the caller of the loops, for some and for none */
            if (piece == swap[0]) piece = swap[1];
            for (k = 2; k < swaps; k++) left_out = left_out || piece == swap[k]; /* the loops with highlights */
        }
        if (!left_out) list[count++] = piece;
    }
    for (i = 0; i < count; i++) {
        size_t size;
        if (part_text(backend, list[i], text, ends, groups, &size) == NULL) return NULL;
        length += size;
    }
    joined = (char *)malloc(length + 1);
    if (joined == NULL) return NULL;
    length = 0;
    for (i = 0; i < count; i++) {
        size_t size;
        const uint8_t *from = part_text(backend, list[i], text, ends, groups, &size);
        memcpy(joined + length, from, size);
        length += size;
    }
    joined[length] = '\0';
    frame.fragments[slot] = joined;
    return joined;
}

int wgf_gfx_priv_layer3d_patch_all(int *unpatched)
{
    int form, fragment, patched = 0;
    *unpatched = 0;
    for (form = 0; form < 2 * LIGHTS_KINDS; form++) {
        for (fragment = 2; fragment < MODEL_FRAGMENTS; fragment++) { /* past the unlit two */
            const char *text = form_source(fragment, form % LIGHTS_KINDS, form >= LIGHTS_KINDS);
            char *with = text != NULL ? wgf_gfx_priv_light_volumes->patch(text) : NULL;
            patched += with != NULL;
            *unpatched += text != NULL && with == NULL;
            free(with);
        }
    }
    return patched;
}

/* Whether the kind's fragment shader declares the texture at view slot `slot` (wgf_gfx_model.glsl's
 * bindings: the base color 0, the maps 1 to 4, the environment 5 and 6, the shadows 8, the tint
 * mask 10, an unlit material's too). */
static bool declares_view(const shader_kind_t *kind, int slot)
{
    if (slot == VIEW_base_color_tex) return true;
    if (slot == VIEW_tint_mask_tex) return kind->unlit || kind->maps;
    if (kind->unlit) return false;
    if (slot == VIEW_env_tex || slot == VIEW_brdf_tex) return kind->environment;
    if (slot == VIEW_shadow_tex) return kind->shadows;
    if (slot == VIEW_DECALS) return kind->decals;
    return kind->maps;
}

/* The whole description of the kind's vertex shader's program. */
static const sg_shader_desc *vertex_desc(const shader_kind_t *kind)
{
    const sg_backend backend = shader_backend();
    if (kind->decals) return decals.describe(backend, !kind->skinned ? 0 : kind->rigid ? 2 : 1);
    return !kind->skinned ? model_shader_desc(backend)
           : kind->rigid  ? model_rigid_shader_desc(backend)
                          : model_skinned_shader_desc(backend);
}

/* Whether the kind's shader is made, or can be without stopping the frame: what is drawn with it
 * isn't until then, as a model still loading isn't. */
static bool shader_warm(const shader_kind_t *kind)
{
    const int index = shader_index(kind);
    const sg_shader_desc *full;
    if (frame.shaders[index].id != SG_INVALID_ID) return true;
    if (frame.shaders_out) return false;
    full = vertex_desc(kind);
    if (full == NULL || full->vertex_func.source == NULL) return true;
    return wgf_gfx_priv_shader_warm(
        full->vertex_func.source,
        fragment_of(index));
}

/* The kind's shader (wgf_gfx_model.glsl), made the first time it's required: its vertex shader's
 * program, which declares everything, with the kind's fragment shader put in and the fragment
 * bindings it doesn't declare left out. One description a vertex shader, not one a variant, as
 * each description is code: 54 of them were 16 KB of gzip on the web. */
static sg_shader model_shader(const shader_kind_t *kind)
{
    const int index = shader_index(kind);
    if (frame.shaders[index].id == SG_INVALID_ID) {
        const sg_shader_desc *full = vertex_desc(kind);
        sg_shader_desc desc;
        int i, pairs = 0;
        if (full == NULL) return frame.shaders[index];
        desc = *full;
        desc.fragment_func.source = fragment_of(index);
        if (kind->fogged && wgf_gfx_priv_fog != NULL) wgf_gfx_priv_fog->describe(&desc);
        if (kind->unlit || is_cells(kind->lights)) {
            memset(&desc.uniform_blocks[UB_fs_lights], 0, sizeof(desc.uniform_blocks[UB_fs_lights]));
        }
        if (!kind->shadows || is_cells(kind->lights)) { /* the cells' table has them */
            memset(&desc.uniform_blocks[UB_fs_shadows], 0, sizeof(desc.uniform_blocks[UB_fs_shadows]));
        }
        for (i = 0; i < SG_MAX_VIEW_BINDSLOTS; i++) {
            if (desc.views[i].texture.stage == SG_SHADERSTAGE_FRAGMENT && !declares_view(kind, i)) {
                memset(&desc.views[i], 0, sizeof(desc.views[i]));
                memset(&desc.samplers[i], 0, sizeof(desc.samplers[i])); /* each texture's sampler at its slot */
            }
        }
        for (i = 0; i < SG_MAX_TEXTURE_SAMPLER_PAIRS; i++) {
            const sg_shader_texture_sampler_pair pair = desc.texture_sampler_pairs[i];
            memset(&desc.texture_sampler_pairs[i], 0, sizeof(pair));
            if (pair.stage != SG_SHADERSTAGE_NONE && desc.views[pair.view_slot].texture.stage != SG_SHADERSTAGE_NONE) {
                desc.texture_sampler_pairs[pairs++] = pair;
            }
        }
        if (is_cells(kind->lights) && wgf_gfx_priv_light_cells != NULL) wgf_gfx_priv_light_cells->describe(&desc);
        if (kind->baked && wgf_gfx_priv_light_volumes != NULL) wgf_gfx_priv_light_volumes->describe(&desc);
        frame.shaders[index] = sg_make_shader(&desc);
        if (frame.shaders[index].id == SG_INVALID_ID) { /* once, not at every draw */
            wgf_log_error("wgf_layer3d_draw: %d shaders are in use, all there is room for, most of them custom ones: "
                          "models that require another aren't drawn", WGF_GFX_PRIV_SHADER_POOL_SIZE - 1);
            frame.shaders_out = true;
        }
    }
    return frame.shaders[index];
}

/* The shaders being built: those a draw was left out for, and those prepared ahead. Each is made as a frame
 * is drawn, once it can be without a wait, within the load budget, so several ending at once don't stop one. */
static struct {
    shader_kind_t kinds[sizeof(frame.shaders) / sizeof(frame.shaders[0])];
    int count;
} awaited;

static void forget_awaited(void)
{
    awaited.count = 0;
    wgf_gfx_priv_render_set_waiting(0);
}

/* The kind's shader awaited: false when it is there already, or awaited, or there isn't room for one. */
static bool await_shader(const shader_kind_t *kind)
{
    const int index = shader_index(kind);
    int i;
    if (frame.shaders[index].id != SG_INVALID_ID || frame.shaders_out) return false;
    for (i = 0; i < awaited.count; i++) {
        if (shader_index(&awaited.kinds[i]) == index) return false;
    }
    awaited.kinds[awaited.count++] = *kind;
    if (wgf_gfx_priv_shader_is_warmed()) (void)shader_warm(kind); /* started; asked after from the next flush */
    wgf_gfx_priv_render_set_waiting(awaited.count);
    return true;
}

/* Once a frame: as it flushes, where some are built ahead, else at the first model drawn. */
static void make_awaited(void)
{
    static uint32_t made_in;
    const double started = wgf_core_priv_time_monotonic();
    const double budget = (double)wgf_resource_get_load_budget() / 1000.0;
    int i, left = 0;
    bool spent = false;
    if (awaited.count == 0 || made_in == frame.serial || wgf_gfx_priv_render_is_lost()) return;
    made_in = frame.serial;
    for (i = 0; i < awaited.count; i++) {
        const shader_kind_t kind = awaited.kinds[i];
        if (frame.shaders[shader_index(&kind)].id != SG_INVALID_ID || frame.shaders_out) continue;
        if (!spent && shader_warm(&kind)) {
            (void)model_shader(&kind);
            spent = wgf_core_priv_time_monotonic() - started >= budget; /* one at least */
        } else {
            awaited.kinds[left++] = kind;
        }
    }
    awaited.count = left;
    wgf_gfx_priv_render_set_waiting(left);
}

/* Whether a draw on the screen may use the kind's shader: made, or to be made here. In a page it is awaited. */
static bool shader_ready(const shader_kind_t *kind)
{
    if (frame.shaders[shader_index(kind)].id != SG_INVALID_ID || !wgf_gfx_priv_shader_is_warmed()) return true;
    make_awaited();
    if (frame.shaders[shader_index(kind)].id != SG_INVALID_ID) return true;
    await_shader(kind);
    return false;
}

/* The pipeline for see-through or not, double sided or not, a placement that mirrors (its
 * triangles' winding turned), and the kind's shader, made the first time it's required. */
/* The model shaders' locations of a mesh's attributes (wgf_gfx_priv_mesh_layout's order): the
   static one's, and the skinned ones' (the static one's, then joints and weights). */
static const int static_locations[WGF_GFX_PRIV_MESH_ATTR_COUNT] = {
    ATTR_model_position, ATTR_model_normal, ATTR_model_texcoord0, ATTR_model_texcoord1,
    ATTR_model_tangent,  ATTR_model_color0, -1,                   -1};
static const int skinned_locations[WGF_GFX_PRIV_MESH_ATTR_COUNT] = {
    ATTR_model_position, ATTR_model_normal, ATTR_model_texcoord0,       ATTR_model_texcoord1,
    ATTR_model_tangent,  ATTR_model_color0, ATTR_model_skinned_joints, ATTR_model_skinned_weights};

static sg_pipeline pipeline(bool blended, bool double_sided, bool mirrored, const shader_kind_t *kind)
{
    const int key = ((blended ? 1 : 0) | (double_sided ? 2 : 0) | (mirrored ? 4 : 0)) + 8 * shader_index(kind);
    const bool skinned = kind->skinned;
    if (frame.pipelines[key].id == SG_INVALID_ID) {
        sg_pipeline_desc desc;
        memset(&desc, 0, sizeof(desc));
        desc.shader = model_shader(kind);
        /* the skinned shader's attributes are numbered as the static one's, its joints and weights
           after them */
        wgf_gfx_priv_mesh_layout(&desc.layout, skinned ? skinned_locations : static_locations);
        desc.index_type = SG_INDEXTYPE_UINT32;
        desc.cull_mode = double_sided ? SG_CULLMODE_NONE : SG_CULLMODE_BACK;
        desc.face_winding = mirrored ? SG_FACEWINDING_CW : SG_FACEWINDING_CCW;
        desc.depth.compare = SG_COMPAREFUNC_LESS_EQUAL;
        desc.depth.write_enabled = !blended;
        desc.colors[0].write_mask = SG_COLORMASK_RGBA;
        if (blended) {
            desc.colors[0].blend.enabled = true;
            desc.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
            desc.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            desc.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
            desc.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        }
        frame.pipelines[key] = sg_make_pipeline(&desc);
    }
    return frame.pipelines[key];
}

/* The texture a material slot draws with: its own once it can be drawn (the
 * placeholder's once it has FAILED), else `fallback`, which a texture still loading
 * draws as. */
static sg_view texture_view(const wgf_gfx_priv_material_texture_t *texture, sg_view fallback, sg_sampler *sampler)
{
    sg_view view;
    int width, height;
    bool placeholder;
    if (texture->texture != 0 &&
        wgf_gfx_priv_texture_get_binding(texture->texture, &view, sampler, &width, &height, &placeholder)) {
        *sampler = wgf_gfx_priv_texture_sampler(texture->wrap_u, texture->wrap_v, texture->filter, texture->mipmaps);
        return view;
    }
    *sampler = frame.sampler;
    return fallback;
}

/* Whether light `i` of `item`'s, `l`, shadows it: chosen for it, its map drawn. */
static bool shadowed_by(const item_t *item, int i, const wgf_gfx_priv_layer3d_light_t *l,
                        const wgf_gfx_priv_shadow_binding_t *shadow)
{
    return shadow->valid && l->shadow_slot >= 0 && l->shadow_slot < shadow->count && (item->shadowed >> i & 1) != 0;
}

/* Items `first` to `first + count - 1`, alike (same_group), as one draw: their records
 * are side by side in the instance texture. `lit`: the draw's environment, READY, in
 * `env`. */
/* The shadow maps `draw` is shaded with: its own, or, seeing the layer the shadows were
 * fit for, theirs. */
static const wgf_gfx_priv_shadow_binding_t *shadow_of(const layer_draw_t *draw)
{
    const layer_draw_t *fit = frame.shadowed >= 0 && frame.shadowed < frame.draw_count ? &frame.draws[frame.shadowed]
                                                                                       : NULL;
    if (draw->shadow.valid || fit == NULL || fit->layer != draw->layer) return &draw->shadow;
    return &fit->shadow;
}

const wgf_gfx_priv_shadow_binding_t *wgf_gfx_priv_layer3d_shadow_of(int index)
{
    return index >= 0 && index < frame.draw_count ? shadow_of(&frame.draws[index]) : NULL;
}

static void draw_run(const layer_draw_t *draw, int first, int count, bool lit, const wgf_gfx_priv_env_lighting_t *env)
{
    const wgf_gfx_priv_shadow_binding_t *shadow = shadow_of(draw);
    const item_t *item = &frame.items[first];
    const wgf_gfx_priv_material_t *material = wgf_gfx_priv_material_get(item->material);
    wgf_gfx_priv_mesh_primitive_t primitive;
    vs_params_t vs;
    fs_params_t fs;
    fs_scene_t scene;
    fs_shadows_t shadow_data;
    fs_lights_t lights;
    sg_bindings bindings;
    shader_kind_t kind;
    int shadows = 0; /* the lights that shadow it, so far */
    const wgf_gfx_priv_material_texture_t *mask;
    bool masked;
    const bool cells = item->cells > 0 && draw->cells > 0; /* an unlit one doesn't have any */
    int t, i;

    if (material != NULL && material->custom != NULL) { /* drawn by its own shader: the custom part's */
        material->custom->draw(&frame, draw, first, count, shadow, lit ? env : NULL);
        return;
    }
    if (material == NULL || !wgf_gfx_priv_mesh_get_primitive(item->mesh, item->primitive, &primitive)) return;
    if (item->skinned && item->blended) wgf_gfx_priv_mesh_use_file_order(item->mesh, item->primitive, &primitive);
    if (item->skinned && (!frame.joints_written || primitive.skin.id == SG_INVALID_ID)) return; /* no room */
    mask = &material->textures[WGF_GFX_PRIV_MATERIAL_TEXTURE_TINT_MASK];
    memset(&kind, 0, sizeof(kind));
    kind.skinned = item->skinned;
    kind.alpha_tested = alpha_cutoff(item, material) > 0.0f;
    kind.unlit = material->shading == WGF_MATERIAL_SHADING_UNLIT;
    kind.fogged = draw->fogged;
    memset(&bindings, 0, sizeof(bindings));
    wgf_gfx_priv_mesh_bind(&bindings, &primitive, item->skinned ? skinned_locations : static_locations);
    if (item->skinned) {
        bindings.views[VIEW_joint_tex] = frame.joint_view;
        bindings.samplers[SMP_joint_smp] = frame.instance_sampler;
    }
    for (t = 0; t < WGF_GFX_PRIV_MATERIAL_TEXTURE_TINT_MASK; t++) { /* bound at their own numbers */
        bindings.views[t] = texture_view(&material->textures[t],
                                         t == WGF_GFX_PRIV_MATERIAL_TEXTURE_NORMAL ? frame.flat_normal_view
                                                                                   : frame.white_view,
                                         &bindings.samplers[t]);
    }
    bindings.views[VIEW_tint_mask_tex] = texture_view(mask, frame.white_view, &bindings.samplers[SMP_tint_mask_smp]);
    if (item->material_sprite) { /* its own texture, the base color's */
        bindings.views[WGF_GFX_PRIV_MATERIAL_TEXTURE_BASE_COLOR] = item->base_view;
        bindings.samplers[WGF_GFX_PRIV_MATERIAL_TEXTURE_BASE_COLOR] = item->base_sampler;
    }
    bindings.views[VIEW_shadow_tex] = shadow->valid ? shadow->map : frame.no_shadow_view;
    bindings.samplers[SMP_shadow_smp] = shadow->valid ? shadow->sampler : frame.no_shadow_sampler;
    bindings.views[VIEW_env_tex] = lit ? env->cube : frame.no_environment_view;
    bindings.samplers[SMP_env_smp] = lit ? env->cube_sampler : frame.sampler;
    bindings.views[VIEW_brdf_tex] = lit ? env->brdf : frame.white_view;
    bindings.samplers[SMP_brdf_smp] = lit ? env->brdf_sampler : frame.sampler;
    bindings.views[VIEW_instance_tex] = frame.instance_view;
    bindings.samplers[SMP_instance_smp] = frame.instance_sampler;

    memset(&vs, 0, sizeof(vs));
    memcpy(vs.view_proj, draw->clip_proj.m, sizeof(vs.view_proj));
    vs.instance_base[0] = (float)item->record; /* its run's records follow it */

    memset(&fs, 0, sizeof(fs));
    for (i = 0; i < 4; i++) fs.u_base_color[i] = material->base_color[i]; /* the tint is the record's */
    fs.u_emissive[0] = material->emissive[0];
    fs.u_emissive[1] = material->emissive[1];
    fs.u_emissive[2] = material->emissive[2];
    fs.u_emissive[3] = material->normal_scale;
    fs.u_pbr[0] = material->metallic;
    fs.u_pbr[1] = material->roughness;
    fs.u_pbr[2] = material->occlusion_strength;
    /* one still loading isn't there yet: its white placeholder would tint the whole model meanwhile */
    masked = mask->texture != 0 && wgf_resource_get_status(mask->texture) == WGF_RESOURCE_STATUS_READY;
    fs.u_pbr[3] = masked ? (float)(material->tint_mask_channel + 1) : 0.0f;
    fs.u_material[0] = alpha_cutoff(item, material);
    fs.u_material[1] = (float)item->light_count;
    fs.u_material[3] = (float)item->highlights;
    fs.u_material[2] = item->receiving ? 1.0f : 0.0f;
    for (t = 0; t < WGF_GFX_PRIV_MATERIAL_TEXTURE_COUNT; t++) {
        float m[6];
        wgf_gfx_priv_material_uv_matrix(&material->textures[t], m);
        fs.u_uv_row0[t][0] = m[0];
        fs.u_uv_row0[t][1] = m[1];
        fs.u_uv_row0[t][2] = m[2];
        fs.u_uv_row0[t][3] = (float)material->textures[t].texcoord;
        fs.u_uv_row1[t][0] = m[3];
        fs.u_uv_row1[t][1] = m[4];
        fs.u_uv_row1[t][2] = m[5];
    }
    fs.u_uv_row1[0][3] = item->blended ? 0.0f : 1.0f; /* opaque, whatever its texture's alpha is */

    memset(&scene, 0, sizeof(scene));
    memset(&shadow_data, 0, sizeof(shadow_data));
    scene.u_camera_pos[0] = draw->camera_position.x;
    scene.u_camera_pos[1] = draw->camera_position.y;
    scene.u_camera_pos[2] = draw->camera_position.z;
    memcpy(scene.u_ambient, draw->ambient, sizeof(draw->ambient));
    scene.u_tonemap[0] = (float)draw->tonemap;
    scene.u_tonemap[1] = exp2f(draw->exposure);
    if (lit) {
        scene.u_env[0] = draw->environment_intensity;
        scene.u_env[1] = env->max_lod;
        scene.u_env[2] = draw_cos(draw->environment_rotation);
        scene.u_env[3] = draw_sin(draw->environment_rotation);
        for (i = 0; i < 9; i++) memcpy(scene.u_sh[i], env->sh.c[i], sizeof(env->sh.c[i]));
    }
    shadow_data.u_shadow_map[0] = shadow->flipped ? 1.0f : 0.0f;
    shadow_data.u_shadow_map[1] = shadow->texel;

    memset(&lights, 0, sizeof(lights));
    for (i = 0; i < item->light_count; i++) {
        const wgf_gfx_priv_layer3d_light_t *l = &frame.lights[draw->first_light + item->lights[i]];
        lights.u_light_pos_range[i][0] = l->position.x;
        lights.u_light_pos_range[i][1] = l->position.y;
        lights.u_light_pos_range[i][2] = l->position.z;
        lights.u_light_pos_range[i][3] = l->range;
        lights.u_light_dir_type[i][0] = l->direction.x;
        lights.u_light_dir_type[i][1] = l->direction.y;
        lights.u_light_dir_type[i][2] = l->direction.z;
        lights.u_light_dir_type[i][3] = (float)l->type;
        lights.u_light_radiance[i][0] = l->radiance.x;
        lights.u_light_radiance[i][1] = l->radiance.y;
        lights.u_light_radiance[i][2] = l->radiance.z;
        lights.u_light_spot[i][0] = l->cos_inner;
        lights.u_light_spot[i][1] = l->cos_outer;
        lights.u_light_spot[i][3] = l->specular;
        lights.u_light_spot[i][2] = -1.0f;
        if (shadowed_by(item, i, l, shadow)) { /* its slot's data, in the draw's next */
            const bool local = l->type == WGF_LIGHT_TYPE_POINT ||
                               (l->type == WGF_LIGHT_TYPE_SPOT && l->shadow_filter != WGF_LIGHT_SHADOW_FILTER_SOFTER);
            const int at = shadows++;
            wgf_gfx_priv_shadow_slot_write(&shadow->slots[l->shadow_slot], shadow_data.u_shadow_mat[at],
                                           shadow_data.u_shadow_params[at], shadow_data.u_shadow_tint[at],
                                           shadow_data.u_shadow_extra[at]);
            lights.u_light_spot[i][2] = (float)at;
            kind.local = local && !kind.alpha_tested && (kind.local || !kind.shadows);
            kind.sun = !kind.alpha_tested && shadows == 1 && l->type == WGF_LIGHT_TYPE_DIRECTIONAL &&
                       l->shadow_filter != WGF_LIGHT_SHADOW_FILTER_SOFTER;
            kind.shadows = true;
        }
    }
    if (cells) {
        wgf_gfx_priv_cell_shadows_t has = WGF_GFX_PRIV_CELL_SHADOWS_NONE;
        if (item->receiving) {
            has = wgf_gfx_priv_light_cells->shadows(draw, &frame.lights[draw->first_light], item, count, shadow);
        }
        fs.u_material[1] = wgf_gfx_priv_light_cells_code(item->cells, item->receiving);
        kind.shadows = has != WGF_GFX_PRIV_CELL_SHADOWS_NONE;
        kind.sun = has == WGF_GFX_PRIV_CELL_SHADOWS_SUN && !kind.alpha_tested;
        kind.local = has == WGF_GFX_PRIV_CELL_SHADOWS_LOCAL && !kind.alpha_tested;
    }
    if (!kind.unlit) {
        kind.environment = scene.u_env[0] > 0.0f;
        for (t = 0; t < WGF_GFX_PRIV_MATERIAL_TEXTURE_COUNT; t++) {
            if (t != WGF_GFX_PRIV_MATERIAL_TEXTURE_BASE_COLOR && material->textures[t].texture != 0) kind.maps = true;
        }
    } else {
        kind.shadows = false;
    }
    kind.decals = !kind.unlit && item->decal_count > 0 && decals.is_ready();
    if (kind.decals) decals.bind(&bindings.views[VIEW_DECALS], &bindings.samplers[VIEW_DECALS]);
    kind.baked = item->volume > 0;
    kind.lights = cells                                              ? LIGHTS_CELLS + (item->many_lights ? 1 : 0)
                  : item->highlights_whole || item->light_count == 0 ? LIGHTS_FULL
                  : item->highlights == 0                            ? LIGHTS_PLAIN
                                                                     : LIGHTS_MIXED;
    if (cells) wgf_gfx_priv_light_cells->bind(draw->cells, &bindings);

    /* bound: what the kind's shader declares, no more */
    if (!kind.maps) {
        for (t = 0; t < WGF_GFX_PRIV_MATERIAL_TEXTURE_COUNT; t++) {
            if (t == WGF_GFX_PRIV_MATERIAL_TEXTURE_BASE_COLOR || t == WGF_GFX_PRIV_MATERIAL_TEXTURE_TINT_MASK) continue;
            bindings.views[t].id = SG_INVALID_ID;
            bindings.samplers[t].id = SG_INVALID_ID;
        }
        if (!kind.unlit) {
            bindings.views[VIEW_tint_mask_tex].id = SG_INVALID_ID;
            bindings.samplers[SMP_tint_mask_smp].id = SG_INVALID_ID;
        }
    }
    if (!kind.environment) {
        bindings.views[VIEW_env_tex].id = bindings.views[VIEW_brdf_tex].id = SG_INVALID_ID;
        bindings.samplers[SMP_env_smp].id = bindings.samplers[SMP_brdf_smp].id = SG_INVALID_ID;
    }
    if (!kind.shadows) {
        bindings.views[VIEW_shadow_tex].id = SG_INVALID_ID;
        bindings.samplers[SMP_shadow_smp].id = SG_INVALID_ID;
    }
    { /* a skinned primitive's rigid triangles first, without the joints' blend, then the rest */
        const int rigid = item->skinned ? primitive.rigid_index_count : 0;
        int range;
        for (range = 0; range < 2; range++) {
            const int begin = range == 0 ? 0 : rigid, end = range == 0 ? rigid : primitive.index_count;
            if (end <= begin) continue;
            kind.rigid = range == 0;
            /* a render target's shader is waited for: what is drawn into one once is kept */
            if (draw->screen && !shader_ready(&kind)) continue;
            sg_apply_pipeline(pipeline(item->blended, material->double_sided || item->material_sprite,
                                       item->mirrored != draw->flipped, &kind));
            if (kind.baked) wgf_gfx_priv_light_volumes->bind(item->volume, &bindings);
            sg_apply_bindings(&bindings);
            sg_apply_uniforms(UB_vs_params, &SG_RANGE(vs));
            sg_apply_uniforms(UB_fs_params, &SG_RANGE(fs));
            sg_apply_uniforms(UB_fs_scene, &SG_RANGE(scene));
            if (!kind.unlit && !cells) sg_apply_uniforms(UB_fs_lights, &SG_RANGE(lights));
            if (kind.shadows && !cells) sg_apply_uniforms(UB_fs_shadows, &SG_RANGE(shadow_data));
            if (kind.decals) decals.apply(item->decals, item->decal_count, UB_DECALS);
            if (kind.fogged) wgf_gfx_priv_fog->send(&draw->fog, WGF_GFX_PRIV_FOG_TO_COLOR);
            sg_draw(begin, end - begin, count);
            frame.draw_calls++;
        }
    }
}

/* The items from `i` to before `end`, each run of alike ones a draw; those retained for the
 * shadow pass alone (a run of their own) are skipped. */
static void draw_items(const layer_draw_t *draw, int i, int end, bool lit, const wgf_gfx_priv_env_lighting_t *env)
{
    while (i < end) {
        int last = i;
        if (frame.items[i].self_drawn >= 0) { /* an emitter's or a trail's, through the same viewport */
            frame.items[i].draw_self(frame.items[i].self_drawn);
            i++;
            continue;
        }
        if (frame.items[i].text >= 0) { /* a text's side layer, through the same viewport */
            wgf_gfx_priv_render_draw_side_layer(frame.items[i].text);
            sg_apply_viewport(draw->viewport[0], draw->viewport[1], draw->viewport[2], draw->viewport[3], true);
            i++;
            continue;
        }
        if (frame.items[i].sprite_batch >= 0) { /* sprites: their batches, each after the first applying what differs */
            int k;
            for (k = 0; k < frame.items[i].sprite_batches; k++) {
                wgf_gfx_priv_sprite_batch_draw(frame.items[i].sprite_batch + k, k > 0);
            }
            i++;
            continue;
        }
        while (last + 1 < end && same_group(&frame.items[i], &frame.items[last + 1])) last++;
        if (!frame.items[i].shadow_only) draw_run(draw, i, last - i + 1, lit, env);
        i = last + 1;
    }
}

static void replay(int index)
{
    const layer_draw_t *draw;
    wgf_gfx_priv_env_lighting_t env;
    bool lit;
    int i;
    if (index < 0 || index >= frame.draw_count) return;
    ensure_ready();
    draw = &frame.draws[index];
    sg_apply_viewport(draw->viewport[0], draw->viewport[1], draw->viewport[2], draw->viewport[3], true);
    if (draw->background != 0 && environment_hooks.background != NULL) {
        environment_hooks.background(draw->background, draw->clip_proj, draw->background_blur,
                                     draw->background_intensity, draw->background_rotation, draw->tonemap,
                                     draw->exposure);
    }
    wgf_gfx_priv_fog_now = draw->fogged ? &draw->fog : NULL; /* the environment behind the layer isn't fogged */
    memset(&env, 0, sizeof(env));
    lit = draw->environment != 0 && draw->environment_intensity > 0.0f && environment_hooks.lighting != NULL &&
          environment_hooks.lighting(draw->environment, &env);
    i = draw->first; /* the opaque ones first, then the shapes, then the see-through ones */
    while (i < draw->first + draw->count && !frame.items[i].blended) i++;
    if (frame.instances_written) draw_items(draw, draw->first, i, lit, &env); /* else the records didn't fit */
    if (draw->shapes >= 0) { /* sokol_gl's layer, through the same viewport */
        wgf_gfx_priv_render_draw_side_layer(draw->shapes);
        sg_apply_viewport(draw->viewport[0], draw->viewport[1], draw->viewport[2], draw->viewport[3], true);
    }
    if (draw->simple_decals >= 0 && simple_decals.draw != NULL) { /* over what is opaque */
        simple_decals.draw(draw->simple_decals, draw->clip_proj.m);
    }
    if (frame.instances_written && outlines.draw != NULL) { /* over what is opaque, under what is see-through */
        outlines.draw(&frame, draw);
        sg_apply_viewport(draw->viewport[0], draw->viewport[1], draw->viewport[2], draw->viewport[3], true);
    }
    if (frame.instances_written) draw_items(draw, i, draw->first + draw->count, lit, &env);
    wgf_gfx_priv_fog_now = NULL;
}

/* ------------------------------------------------------ the instance records ---- */

/* One item's record: its placement and normals' matrices as rows (what the shader reads,
 * and what allows the placement to cost three texels, not four), its tint, and its tangents'
 * handedness. */
static void write_instance(float *r, const item_t *item)
{
    /* The normals' matrix is the placement's 3 x 3 inverted and transposed. That is its columns'
       cross products over its determinant, the same as a 4 x 4 inverse of an affine matrix and
       far cheaper. With no inverse it is the identity, as wgf_mat4_invert's is. Its fourth
       column is zero, as an affine matrix's is. */
    const float *m = item->world.m;
    const wgf_vec3_t a = wgf_vec3_make(m[0], m[1], m[2]), b = wgf_vec3_make(m[4], m[5], m[6]);
    const wgf_vec3_t c = wgf_vec3_make(m[8], m[9], m[10]);
    const wgf_vec3_t bc = wgf_vec3_cross(b, c), ca = wgf_vec3_cross(c, a), ab = wgf_vec3_cross(a, b);
    const float det = wgf_vec3_dot(a, bc);
    const bool none = det > -1e-12f && det < 1e-12f;
    const float k = none ? 0.0f : 1.0f / det;
    const float normal[3][3] = { /* [column][row] */
        {none ? 1.0f : bc.x * k, none ? 0.0f : bc.y * k, none ? 0.0f : bc.z * k},
        {none ? 0.0f : ca.x * k, none ? 1.0f : ca.y * k, none ? 0.0f : ca.z * k},
        {none ? 0.0f : ab.x * k, none ? 0.0f : ab.y * k, none ? 1.0f : ab.z * k}};
    int row, col;
    for (row = 0; row < 3; row++) {
        for (col = 0; col < 4; col++) r[row * 4 + col] = m[col * 4 + row];
        for (col = 0; col < 3; col++) r[12 + row * 4 + col] = normal[col][row];
        r[12 + row * 4 + 3] = 0.0f;
    }
    memcpy(&r[24], item->tint, sizeof(item->tint)); /* linear already */
    r[23] = item->value; /* texel 5's w, which the normals' matrix leaves free: a shader's to read */
    r[28] = item->skinned ? (float)item->joint_base : 0.0f; /* its skin's first joint matrix */
    r[29] = (item->mirrored ? -1.0f : 1.0f) * (1.0f + (float)item->mask_tint); /* white: 1 alone */
    /* its part of the textures: the whole, but for a sprite's region (the scale where the
       normals' matrix, an affine one's, has zeros) */
    r[15] = item->material_sprite ? item->uv[0] : 1.0f;
    r[19] = item->material_sprite ? item->uv[1] : 1.0f;
    r[30] = item->material_sprite ? item->uv[2] : 0.0f;
    r[31] = item->material_sprite ? item->uv[3] : 0.0f;
}

/* The texture to contain `rows` rows of records, grown by doubling up to the GPU's limit;
 * false when they won't fit. */
static bool ensure_instance_texture(int rows)
{
    const int max_rows = sg_query_limits().max_image_size_2d;
    int height = frame.instance_rows > 0 ? frame.instance_rows : 4;
    sg_image_desc desc;
    sg_view_desc view;
    if (rows <= frame.instance_rows) return true;
    if (rows > max_rows) return false;
    while (height < rows) height *= 2;
    if (height > max_rows) height = max_rows;
    if (frame.instance_image.id != SG_INVALID_ID) {
        sg_destroy_view(frame.instance_view);
        sg_destroy_image(frame.instance_image);
    }
    memset(&desc, 0, sizeof(desc));
    desc.width = INSTANCE_TEXTURE_WIDTH;
    desc.height = height;
    desc.pixel_format = SG_PIXELFORMAT_RGBA32F;
    desc.usage.write_transient = true;
    desc.label = "wgf-instances";
    frame.instance_image = sg_make_image(&desc);
    memset(&view, 0, sizeof(view));
    view.texture.image = frame.instance_image;
    frame.instance_view = sg_make_view(&view);
    frame.instance_rows = height;
    if (frame.instance_sampler.id == SG_INVALID_ID) {
        sg_sampler_desc sampler;
        memset(&sampler, 0, sizeof(sampler));
        sampler.min_filter = sampler.mag_filter = SG_FILTER_NEAREST;
        sampler.wrap_u = sampler.wrap_v = SG_WRAP_CLAMP_TO_EDGE;
        sampler.label = "wgf-instances";
        frame.instance_sampler = sg_make_sampler(&sampler);
    }
    return true;
}

/* The frame's joint matrices up, before its passes: whole rows, the tail unwritten, into a
 * texture grown by doubling up to the GPU's limit. When they don't fit a skinned part isn't
 * drawn, reported once. */
static void flush_joints(void)
{
    const int rows = (frame.joint_count + JOINTS_PER_ROW - 1) / JOINTS_PER_ROW;
    const int max_rows = sg_query_limits().max_image_size_2d;
    sg_write_image_desc write;
    if (frame.joint_count == 0) return;
    if (rows > max_rows || !grow((void **)&frame.joints, &frame.joint_capacity, rows * JOINTS_PER_ROW,
                                 sizeof(float) * JOINT_FLOATS)) {
        if (!frame.joint_overflow_logged) {
            wgf_log_error("wgf_gfx_layer: %d joint matrices in a frame, more than the joint texture contains; no "
                          "skinned part drawn", frame.joint_count);
            frame.joint_overflow_logged = true;
        }
        return;
    }
    if (rows > frame.joint_rows) {
        sg_image_desc desc;
        sg_view_desc view;
        int height = frame.joint_rows > 0 ? frame.joint_rows : 4;
        while (height < rows) height *= 2;
        if (height > max_rows) height = max_rows;
        if (frame.joint_image.id != SG_INVALID_ID) {
            sg_destroy_view(frame.joint_view);
            sg_destroy_image(frame.joint_image);
        }
        memset(&desc, 0, sizeof(desc));
        desc.width = JOINT_TEXTURE_WIDTH;
        desc.height = height;
        desc.pixel_format = SG_PIXELFORMAT_RGBA32F;
        desc.usage.write_transient = true;
        desc.label = "wgf-joints";
        frame.joint_image = sg_make_image(&desc);
        memset(&view, 0, sizeof(view));
        view.texture.image = frame.joint_image;
        frame.joint_view = sg_make_view(&view);
        frame.joint_rows = height;
    }
    memset(&write, 0, sizeof(write));
    write.src.data.ptr = frame.joints;
    write.src.data.size = sizeof(float) * JOINT_FLOATS * (size_t)(rows * JOINTS_PER_ROW);
    write.src.bytes_per_row = (int)sizeof(float) * 4 * JOINT_TEXTURE_WIDTH;
    write.src.bytes_per_slice = (int)sizeof(float) * 4 * JOINT_TEXTURE_WIDTH * rows;
    write.dst.image = frame.joint_image;
    write.size.width = JOINT_TEXTURE_WIDTH;
    write.size.height = rows;
    write.size.num_slices = 1;
    sg_write_image_transient(&write);
    frame.joints_written = true;
}

/* The part's flush, before the frame's passes (the shadow part's among them): each model
 * part's record, numbered in drawing order so a run's are consecutive, written whole rows at
 * a time, the tail unwritten. Sprites and particles don't occupy any (a field of 16,000 sprites
 * would otherwise upload 2 MB of records that aren't read, a frame). */
static void flush(void)
{
    int rows, wanted, records = 0, i;
    sg_write_image_desc write;
    if (make_prepared != NULL) make_prepared();
    for (i = 0; i < frame.item_count; i++) {
        frame.items[i].record = frame.items[i].mesh != 0 ? records++ : -1;
    }
    if (records == 0) { /* no model part: a record isn't read */
        frame.instances_written = frame.item_count > 0;
        return;
    }
    rows = (records + INSTANCES_PER_ROW - 1) / INSTANCES_PER_ROW;
    wanted = rows * INSTANCES_PER_ROW;
    if (wanted > frame.instance_capacity) {
        float *grown = (float *)realloc(frame.instances, sizeof(float) * INSTANCE_FLOATS * (size_t)wanted);
        if (grown == NULL) {
            wgf_log_error("wgf_gfx_layer: out of memory drawing a layer");
            return;
        }
        frame.instances = grown;
        frame.instance_capacity = wanted;
    }
    if (!ensure_instance_texture(rows)) {
        if (!frame.instance_overflow_logged) {
            wgf_log_error("wgf_gfx_layer: %d parts of models in a frame, more than the instance texture contains; none "
                          "drawn", records);
            frame.instance_overflow_logged = true;
        }
        return;
    }
    for (i = 0; i < frame.item_count; i++) {
        const item_t *item = &frame.items[i];
        if (item->record >= 0) write_instance(&frame.instances[(size_t)item->record * INSTANCE_FLOATS], item);
    }
    memset(&write, 0, sizeof(write));
    write.src.data.ptr = frame.instances;
    write.src.data.size = sizeof(float) * INSTANCE_FLOATS * (size_t)wanted;
    write.src.bytes_per_row = (int)sizeof(float) * 4 * INSTANCE_TEXTURE_WIDTH;
    write.src.bytes_per_slice = (int)sizeof(float) * 4 * INSTANCE_TEXTURE_WIDTH * rows;
    write.dst.image = frame.instance_image;
    write.size.width = INSTANCE_TEXTURE_WIDTH;
    write.size.height = rows;
    write.size.num_slices = 1;
    sg_write_image_transient(&write);
    frame.instances_written = true;
    flush_joints(); /* the records' sampler is theirs too */
}

/* ------------------------------------------------- shaders built ahead ---- */

/* What a layer has that its models' shaders depend on (wgf_layer3d_prepare_shaders). */
typedef struct layer_has_t {
    struct lights_has_t {
        bool whole, plain, part;    /* lights of all, of none, and of some of their highlight */
        bool sun, local, soft_edge; /* lights that cast: a sun, points and spots, and one whose filter is any's */
        int suns;                   /* and how many suns */
    } lights[2]; /* for what is outside its light volumes, and for what is in one, without the lights baked there */
    bool volumes;
    bool cells; /* its models are lit per pixel */
    bool environment;
    int decals; /* the decal layers its decals are laid on; 0 without any */
    bool fog, clear; /* seen through fog, and without any: both, where that may change */
} layer_has_t;

/* Awaits a kind, with the layer's fog, without, or both. */
static int await_kind(const layer_has_t *has, shader_kind_t *kind)
{
    int count = 0;
    kind->fogged = false;
    if (has->clear) count += await_shader(kind) ? 1 : 0;
    kind->fogged = true;
    if (has->fog) count += await_shader(kind) ? 1 : 0;
    return count;
}

/* Awaits a material's shaders: what the layer has, crossed with what may change. */
static int prepare_material(const layer_has_t *has, const wgf_gfx_priv_material_t *material, int skins, bool rigid,
                            bool receives, bool lit, bool many, bool decaled, bool baked, unsigned int flags)
{
    const struct lights_has_t *lights = &has->lights[baked ? 1 : 0];
    const bool unlit = material->shading == WGF_MATERIAL_SHADING_UNLIT;
    const bool any_highlight =
        (flags & WGF_LAYER3D_CHANGE_HIGHLIGHTS) != 0 || lights->part || (lights->whole && lights->plain);
    const bool any_shadow = (flags & WGF_LAYER3D_CHANGE_SHADOWS) != 0;
    int count = 0, skin, form, shadow, decal, t;
    shader_kind_t kind;
    memset(&kind, 0, sizeof(kind));
    kind.alpha_tested = material->alpha_mode == WGF_ALPHA_MODE_MASK && material->alpha_cutoff > 0.0f;
    kind.unlit = unlit;
    kind.baked = !unlit && baked;
    kind.environment = !unlit && has->environment;
    for (t = 0; !unlit && t < WGF_GFX_PRIV_MATERIAL_TEXTURE_COUNT; t++) {
        if (t != WGF_GFX_PRIV_MATERIAL_TEXTURE_BASE_COLOR && material->textures[t].texture != 0) kind.maps = true;
    }
    for (skin = 0; skin < (skins && rigid ? 2 : 1); skin++) {
        kind.skinned = skins != 0;
        kind.rigid = skin == 1;
        if (unlit) {
            count += await_kind(has, &kind);
            continue;
        }
        for (form = 0; form < LIGHTS_KINDS; form++) {
            if (form != LIGHTS_FULL && !lit) break; /* by the ambient light alone */
            /* a model no light reaches is drawn as one whose lights are whole */
            if (form != LIGHTS_FULL && !any_highlight && !(form == LIGHTS_PLAIN && lights->plain)) {
                if (!is_cells(form)) continue;
            }
            if (lit && has->cells != is_cells(form)) continue;
            if (is_cells(form) && many != (form == LIGHTS_CELLS_MANY)) continue;
            kind.lights = form;
            for (shadow = 0; shadow < 4; shadow++) { /* none, a sun's alone, points' and spots', any's */
                const bool casting = lights->sun || lights->local;
                bool wanted = shadow == 0;
                if (shadow > 0 && (shadow_texts == NULL || !receives)) break;
                if (shadow == 1) wanted = !kind.alpha_tested && (any_shadow || lights->sun);
                if (shadow == 2) wanted = !kind.alpha_tested && (any_shadow || lights->local);
                if (shadow == 3) {
                    wanted = any_shadow || lights->soft_edge || (lights->sun && lights->local) ||
                             (kind.alpha_tested && casting);
                }
                if (has->cells && shadow > 0 && !any_shadow && !kind.alpha_tested && casting) { /* one for the layer */
                    const bool mixed = lights->soft_edge || (lights->sun && lights->local) || lights->suns > 1;
                    wanted = shadow == (mixed ? 3 : lights->sun ? 1 : 2);
                }
                if (!wanted) continue;
                kind.shadows = shadow > 0;
                kind.sun = shadow == 1;
                kind.local = shadow == 2;
                for (decal = 0; decal < 2; decal++) {
                    if (decal == 1 && !decaled) continue;
                    kind.decals = decal == 1;
                    count += await_kind(has, &kind);
                }
            }
        }
    }
    return count;
}

/* A model's parts' shaders. */
static int prepare_model(const layer_has_t *has, wgf_actor_t actor, const wgf_gfx_priv_actor_t *actor_ptr,
                         unsigned int flags)
{
    const wgf_mesh_t mesh = actor_ptr->as.model.mesh;
    wgf_resource_status_t status = WGF_RESOURCE_STATUS_NONE;
    wgf_vec3_t lo, hi;
    bool casts, receives, lit, decaled, baked = false;
    int count = 0, parts, p;
    if (mesh == 0 || actor_ptr->as.model.file_root) return 0;
    parts = wgf_gfx_priv_mesh_get_drawable(mesh, &status, &lo, &hi);
    if (status != WGF_RESOURCE_STATUS_READY) return 0;
    wgf_gfx_priv_model_shadow_settings(actor_ptr, &casts, &receives);
    if (has->volumes) { /* where it stands now */
        const wgf_mat4_t world = wgf_gfx_priv_actor_get_world_matrix(actor);
        place_box(&world, lo, hi, &lo, &hi);
        baked = wgf_gfx_priv_light_volumes->choose(NULL, lo, hi) > 0;
    }
    /* what the model is set not to have isn't built for it */
    lit = max_lights_of(actor_ptr) > 0 && light_layers_of(actor_ptr) != 0;
    receives = receives && lit && wgf_gfx_priv_model_max_shadows(actor_ptr) > 0;
    decaled = decals.record != NULL && wgf_gfx_priv_model_max_decals(actor_ptr) > 0 &&
              (((flags & WGF_LAYER3D_CHANGE_DECALS) != 0 ? -1 : has->decals) &
               wgf_gfx_priv_model_decal_layer(actor_ptr)) != 0;
    for (p = 0; p < parts; p++) {
        wgf_gfx_priv_mesh_primitive_t primitive;
        const wgf_gfx_priv_material_t *material;
        bool skinned;
        if (!wgf_gfx_priv_mesh_get_primitive(mesh, p, &primitive)) continue;
        material = wgf_gfx_priv_material_get(wgf_gfx_priv_model_material(actor_ptr, mesh, primitive.material));
        if (material == NULL || material->custom != NULL) continue;
        skinned = actor_ptr->as.model.skin_root != 0 && primitive.skin.id != SG_INVALID_ID;
        count += prepare_material(has, material, skinned, skinned && primitive.rigid_index_count > 0, receives,
                                  lit, max_lights_of(actor_ptr) > WGF_GFX_PRIV_MAX_DRAW_LIGHTS, decaled, baked, flags);
    }
    return count;
}

/* A light among those that a model's shaders depend on; one `held` by a volume doesn't cast (visit_light). */
static void note_light(const wgf_gfx_priv_light_t *light, bool held, struct lights_has_t *lights)
{
    const bool sun = light->type == WGF_LIGHT_TYPE_DIRECTIONAL;
    *(light->specular >= 1.0f ? &lights->whole : light->specular > 0.0f ? &lights->part : &lights->plain) = true;
    if (!light->shadow_casting || held) return;
    *(sun ? &lights->sun : &lights->local) = true;
    lights->suns += sun ? 1 : 0;
    if (light->shadow_filter == WGF_LIGHT_SHADOW_FILTER_SOFTER && light->type != WGF_LIGHT_TYPE_POINT) {
        lights->soft_edge = true;
    }
}

int wgf_layer3d_prepare_shaders(wgf_actor_t layer, unsigned int flags)
{
    const wgf_gfx_priv_actor_t *layer_ptr = layer_of(layer);
    layer_has_t has;
    int pass, prepared = 0;
    if (layer_ptr == NULL || !wgf_gfx_priv_render_is_running()) return 0;
    memset(&has, 0, sizeof(has));
    has.environment = layer_ptr->as.layer3d.environment != 0 && environment_texts != NULL;
    {
        const wgf_gfx_priv_fog_t *fog = &layer_ptr->as.layer3d.fog;
        const bool fogged = fog->linear || fog->exponential || fog->floor;
        const bool any = (flags & WGF_LAYER3D_CHANGE_FOG) != 0 && wgf_gfx_priv_fog != NULL;
        has.fog = fogged || any;
        has.clear = !fogged || any;
    }
    if ((flags & WGF_LAYER3D_CHANGE_DECALS) != 0 && decal_install != NULL) decal_install();
    make_prepared = make_awaited;
    has.cells = wgf_gfx_priv_light_cells != NULL &&
                layer_ptr->as.layer3d.lighting == WGF_LAYER3D_LIGHTING_PER_PIXEL;
    has.volumes = wgf_gfx_priv_light_volumes != NULL && wgf_gfx_priv_light_volumes->begin(layer);
    for (pass = 0; pass < 2; pass++) { /* its lights and decals, then its models */
        int count = 0;
        if (!grow((void **)&frame.todo, &frame.todo_capacity, 64, sizeof(wgf_actor_t))) return prepared;
        frame.todo[count++] = layer;
        while (count > 0) {
            const wgf_actor_t next = frame.todo[--count];
            wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_raw(next);
            const wgf_actor_t *children;
            int i, child_count;
            if (actor_ptr == NULL || actor_ptr->barren) continue;
            if (pass == 0 && actor_ptr->type == WGF_ACTOR_KIND_LIGHT) {
                wgf_gfx_priv_layer3d_light_t held;
                held.actor = next;
                held.volumes = 0;
                if (has.volumes) wgf_gfx_priv_light_volumes->mark(&held);
                note_light(&actor_ptr->as.light, held.volumes != 0, &has.lights[0]);
                if (held.volumes == 0) note_light(&actor_ptr->as.light, false, &has.lights[1]);
            } else if (pass == 0 && actor_ptr->type == WGF_ACTOR_KIND_DECAL3D) {
                if (layer_ptr->as.layer3d.decal_mode == WGF_DECAL_MODE_FULL) has.decals |= actor_ptr->as.decal->mask;
            } else if (pass == 1 && actor_ptr->type == WGF_ACTOR_KIND_MODEL) {
                prepared += prepare_model(&has, next, actor_ptr, flags);
            }
            children = wgf_gfx_priv_actor_children_of(actor_ptr, &child_count);
            if (!grow((void **)&frame.todo, &frame.todo_capacity, count + child_count, sizeof(wgf_actor_t))) {
                return prepared;
            }
            for (i = 0; i < child_count; i++) frame.todo[count++] = children[i];
        }
    }
    return prepared;
}

/* ------------------------------------------------- the shadow pass's view ---- */

/* The draw the frame's shadows are fit around: the first with a casting light into the
 * screen, else into a target (a mirror, a minimap). Another draw of the same layer reads
 * its maps where they reach (shadow_of). */
bool wgf_gfx_priv_layer3d_shadow_frame(wgf_gfx_priv_shadow_frame_t *out)
{
    int d, i, s;
    frame.shadowed = -1;
    for (d = 0; d < frame.draw_count * 2; d++) {
        layer_draw_t *draw = &frame.draws[d % frame.draw_count];
        bool casters = false, receivers = false;
        if (draw->shadow_count == 0 || (d < frame.draw_count) != draw->screen) continue;
        for (i = draw->first; i < draw->first + draw->count && !(casters && receivers); i++) {
            casters = casters || (frame.items[i].casting && !frame.items[i].blended);
            receivers = receivers || (frame.items[i].receiving && !frame.items[i].shadow_only);
        }
        if (!casters || !receivers) return false; /* a map that wouldn't show anything */
        out->camera = draw->shadow_camera;
        out->light_count = draw->shadow_count;
        for (s = 0; s < draw->shadow_count; s++) out->lights[s] = &frame.lights[draw->shadow_lights[s]];
        out->first = draw->first;
        out->count = draw->count;
        out->binding = &draw->shadow;
        frame.shadowed = d % frame.draw_count;
        return true;
    }
    return false;
}

bool wgf_gfx_priv_layer3d_caster(int index, wgf_gfx_priv_caster_t *out)
{
    const item_t *item = index >= 0 && index < frame.item_count ? &frame.items[index] : NULL;
    if (item == NULL || !item->casting || item->blended) return false; /* see-through parts don't cast */
    out->lo = item->box_lo;
    out->hi = item->box_hi;
    out->material = item->material;
    out->world = &item->world;
    out->alpha = item->tint[3];
    if (!wgf_gfx_priv_mesh_get_primitive(item->mesh, item->primitive, &out->primitive)) return false;
    if (!item->skinned) out->primitive.skin.id = SG_INVALID_ID; /* drawn as its node places it */
    return !item->skinned || frame.joints_written;
}

int wgf_gfx_priv_layer3d_record(int item)
{
    return item >= 0 && item < frame.item_count ? frame.items[item].record : -1;
}

bool wgf_gfx_priv_layer3d_joints(sg_view *view, sg_sampler *sampler)
{
    *view = frame.joint_view;
    *sampler = frame.instance_sampler;
    return frame.joints_written;
}

bool wgf_gfx_priv_layer3d_instances(sg_view *view, sg_sampler *sampler)
{
    *view = frame.instance_view;
    *sampler = frame.instance_sampler;
    return frame.instances_written;
}

/* For tests: the draws the last frame's shading pass made (a run of alike parts one). */
int wgf_gfx_priv_layer3d_get_draw_calls(void)
{
    return frame.last_draw_calls;
}

/* For tests: how many parts the frame's layer draws drew (after culling), and how many
 * lights the last one's first part was lit by. */
int wgf_gfx_priv_layer3d_get_item_count(void)
{
    return frame.item_count;
}

int wgf_gfx_priv_layer3d_get_item_shadowed(int item)
{
    return item >= 0 && item < frame.item_count ? frame.items[item].shadowed : -1;
}

int wgf_gfx_priv_layer3d_get_item_highlights(int item)
{
    return item >= 0 && item < frame.item_count ? frame.items[item].highlights : -1;
}

int wgf_gfx_priv_layer3d_get_item_lights(int item)
{
    return item >= 0 && item < frame.item_count ? frame.items[item].light_count : -1;
}

bool wgf_gfx_priv_layer3d_get_item_world(int item, wgf_mat4_t *world)
{
    if (item < 0 || item >= frame.item_count) return false;
    *world = frame.items[item].world;
    return true;
}

int wgf_gfx_priv_layer3d_get_joint_count(void)
{
    return frame.joint_count;
}

void wgf_gfx_priv_layer3d_sphere_box(const wgf_mat4_t *m, wgf_vec3_t center, float radius, wgf_vec3_t *lo,
                                     wgf_vec3_t *hi)
{
    /* the sphere placed is an ellipsoid; the box around it reaches, along each axis, the radius
       times the length of the matrix's row for that axis */
    const float *e = m->m;
    const wgf_vec3_t at = wgf_mat4_transform_point(*m, center);
    const wgf_vec3_t reach = wgf_vec3_make(radius * sqrtf(e[0] * e[0] + e[4] * e[4] + e[8] * e[8]),
                                           radius * sqrtf(e[1] * e[1] + e[5] * e[5] + e[9] * e[9]),
                                           radius * sqrtf(e[2] * e[2] + e[6] * e[6] + e[10] * e[10]));
    *lo = wgf_vec3_sub(at, reach);
    *hi = wgf_vec3_add(at, reach);
}

bool wgf_gfx_priv_layer3d_get_joint(int index, wgf_mat4_t *joint)
{
    const float *r;
    int row, col;
    if (index < 0 || index >= frame.joint_count) return false;
    r = &frame.joints[(size_t)index * JOINT_FLOATS];
    *joint = wgf_mat4_identity();
    for (row = 0; row < 3; row++) {
        for (col = 0; col < 4; col++) joint->m[col * 4 + row] = r[row * 4 + col];
    }
    return true;
}
