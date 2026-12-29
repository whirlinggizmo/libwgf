#ifndef WGF_GFX_SHADOW_PRIV_H
#define WGF_GFX_SHADOW_PRIV_H

#include <stdbool.h>

#include "mesh/wgf_gfx_mesh_priv.h"
#include "sokol_gfx.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "wgf_light.h"
#include "wgf_mat4.h"
#include "wgf_material.h"
#include "wgf_vec3.h"

/* Shadow maps, libwgt's (wgrender's wgr_shadow): once a frame, before anything is shaded,
 * each casting light of the frame's first layer draw with any (up to 16) draws the casters
 * into its layer of one depth array, and the model shader compares each surface against it
 * through a comparison sampler. A part (wgf_gfx_shadow.c), installed by the first light set
 * to cast, so an application that never casts doesn't link any of it: the layer records what the pass
 * requires as it draws (each light's shadow settings, each part's casting and receiving, and
 * the casters out of view whose shadows reach it), and binds what the pass made, or an
 * empty map when actors didn't cast. */

#define WGF_GFX_PRIV_MAX_SHADOW_LIGHTS 16 /* a layer's draw's; a model is shadowed by up to its lights, 8 */

/* What a light sees: the world -> its clip matrix (GL's -1..1 depth), the world size of
 * one shadow texel, and the world depth its map spans. */
typedef struct wgf_gfx_priv_shadow_fit_t {
    wgf_mat4_t view_proj;
    float texel_world;
    float depth_range;
    bool perspective; /* a spot's: depth stored non-linearly, between these planes */
    float near_z, far_z;
} wgf_gfx_priv_shadow_fit_t;

/* The camera a fit covers the view of: where it is and faces, and its lens. */
typedef struct wgf_gfx_priv_shadow_camera_t {
    wgf_vec3_t position, forward, up;
    bool orthographic;
    float fov, ortho_height, near_z, aspect;
} wgf_gfx_priv_shadow_camera_t;

/* A directional light's view of what the camera sees out to `distance`: an orthographic
 * square around that slice, snapped to whole texels so the shadow doesn't crawl as the
 * camera moves, its near plane pulled back by `pullback` so casters behind the camera
 * still cast. Pure. */
wgf_gfx_priv_shadow_fit_t wgf_gfx_priv_shadow_fit_directional(const wgf_gfx_priv_shadow_camera_t *camera,
                                                              wgf_vec3_t light_direction, float distance, int map_size,
                                                              float pullback);

/* A spot light's view of its own cone: a perspective frustum from `position` along
 * `direction`, wide enough for the outer cone, reaching `distance`. Pure. */
wgf_gfx_priv_shadow_fit_t wgf_gfx_priv_shadow_fit_spot(wgf_vec3_t position, wgf_vec3_t direction, float cos_outer,
                                                       float distance, float near_plane, int map_size);

/* A point light's six views, one each way along the axes (+x, -x, +y, -y, +z, -z), side by side in its
 * one layer of the map, three across and two up, each a third of the map's size. A view is a little
 * wider than a right angle, WGF_GFX_PRIV_POINT_BORDER texels each side, so a filter's samples at its edge are
 * its own. */
#define WGF_GFX_PRIV_POINT_VIEWS 6
#define WGF_GFX_PRIV_POINT_BORDER 2
static inline int wgf_gfx_priv_point_view_size(int map_size)
{
    return map_size / 3;
}

/* View `view` of a point light at `position`, out to `distance`, `view_size` texels across. Across it
 * are the two other axes, in the order the model shader reads them. Pure. */
wgf_gfx_priv_shadow_fit_t wgf_gfx_priv_shadow_fit_point(wgf_vec3_t position, int view, float distance,
                                                        float near_plane, int view_size);

/* How far a casting light's shadows reach: its distance, or a spot or point light's range when nearer. */
static inline float wgf_gfx_priv_shadow_reach(const wgf_gfx_priv_layer3d_light_t *light)
{
    return light->type != WGF_LIGHT_TYPE_DIRECTIONAL && light->range > 0.0f && light->range < light->shadow_distance
               ? light->range
               : light->shadow_distance;
}

/* One casting light's layer, and how the model shader reads it. */
typedef struct wgf_gfx_priv_shadow_slot_t {
    wgf_mat4_t view_proj;            /* world -> that light's clip space; a point light's: -> from the light */
    int layer;                       /* its layer of the map */
    float bias_constant, bias_slope; /* in shadow texels */
    float bias_scale;                /* texels -> the map's depth units; a point light's: a view's share of the map */
    float texel_world;               /* world units one texel covers */
    float strength;
    int filter; /* wgf_light_shadow_filter_t */
    float tint[3]; /* linear */
    bool perspective; /* the fit's */
    bool point;       /* a point light's six views */
    float near_z, far_z;
} wgf_gfx_priv_shadow_slot_t;

/* What a layer draw requires to shade with the frame's shadows: valid once the pass drew its
 * casting lights' maps (a light's slot is its layer3d light's `shadow_slot`). */
typedef struct wgf_gfx_priv_shadow_binding_t {
    bool valid;
    sg_view map;
    sg_sampler sampler;
    int count;
    wgf_gfx_priv_shadow_slot_t slots[WGF_GFX_PRIV_MAX_SHADOW_LIGHTS];
    bool flipped; /* the map's first row is its top */
    float texel;  /* 1 / the map's size */
} wgf_gfx_priv_shadow_binding_t;

/* `slot` as the lit shaders read one (wgf_gfx_model.glsl's u_shadow_*, wgf.glsl's wgf_shadow_*). */
static inline void wgf_gfx_priv_shadow_slot_write(const wgf_gfx_priv_shadow_slot_t *slot, float mat[16],
                                                  float params[4], float tint[4], float extra[4])
{
    int i;
    for (i = 0; i < 16; i++) mat[i] = slot->view_proj.m[i];
    params[0] = (float)(slot->layer * 4 + slot->filter);
    params[1] = slot->texel_world;
    params[2] = slot->bias_constant;
    params[3] = slot->bias_slope;
    for (i = 0; i < 3; i++) tint[i] = slot->tint[i];
    tint[3] = slot->bias_scale;
    extra[0] = slot->strength;
    extra[1] = slot->near_z;
    extra[2] = slot->far_z;
    extra[3] = slot->point ? 2.0f : slot->perspective ? 1.0f : 0.0f;
}

/* The layer draw the pass draws for, from the layer (wgf_gfx_layer3d.c): the frame's first
 * with a casting light, something that casts, and something that receives. Its camera, its
 * casting lights a slot each, its items (into the frame's), and where the pass places its
 * maps. False when there isn't one. */
typedef struct wgf_gfx_priv_shadow_frame_t {
    wgf_gfx_priv_shadow_camera_t camera;
    const wgf_gfx_priv_layer3d_light_t *lights[WGF_GFX_PRIV_MAX_SHADOW_LIGHTS];
    int light_count;
    int first, count;
    wgf_gfx_priv_shadow_binding_t *binding;
} wgf_gfx_priv_shadow_frame_t;
bool wgf_gfx_priv_layer3d_shadow_frame(wgf_gfx_priv_shadow_frame_t *out);

/* Item `item` of the frame's as a caster: an opaque part of a model that casts, its box in
 * the layer, its primitive (its `skin` SG_INVALID_ID unless it is drawn skinned), its material,
 * and its placement and tint's alpha (a blob's strength); it is drawn from its record in the frame's
 * instance texture (wgf_gfx_priv_layer3d_record). False for any other. */
typedef struct wgf_gfx_priv_caster_t {
    wgf_vec3_t lo, hi;
    wgf_gfx_priv_mesh_primitive_t primitive;
    wgf_material_t material;
    const wgf_mat4_t *world; /* until the frame ends */
    float alpha;
} wgf_gfx_priv_caster_t;
bool wgf_gfx_priv_layer3d_caster(int item, wgf_gfx_priv_caster_t *out);
/* Item `item`'s record in the frame's instance texture; -1 for an item with none. */
int wgf_gfx_priv_layer3d_record(int item);
/* The frame's instance records, written before the passes: false when there aren't any, or
 * they didn't fit (models aren't drawn then). */
bool wgf_gfx_priv_layer3d_instances(sg_view *view, sg_sampler *sampler);
/* The frame's joint matrices, which a skinned caster's are among (its record specifies where):
 * false when they weren't written (no skin drawn, or they didn't fit: a skinned part isn't drawn). */
bool wgf_gfx_priv_layer3d_joints(sg_view *view, sg_sampler *sampler);

/* The shadow part's blob source, set as a model is first given a blob (wgf_model_set_shadow_shape):
 * a blob's mesh and material, which the layer's draw flattens and places under each model casting
 * one, and the box of what such a model shows (`shown`) as it is at rest, in the model's space.
 * Until then the layer doesn't cast any blob, or link what makes one. */
typedef bool (*wgf_gfx_priv_blob_source_t)(wgf_mesh_t shown, wgf_vec3_t *lo, wgf_vec3_t *hi, wgf_mesh_t *mesh,
                                           wgf_material_t *material);
void wgf_gfx_priv_layer3d_set_blob_source(wgf_gfx_priv_blob_source_t source);

/* The shadow meshes' part (wgf_gfx_shadow_mesh.c), set as a model is first given one
 * (wgf_model_set_shadow_mesh). `ready`: whether the model casts its shadow mesh now, in place of its own
 * parts. `next`: the shadow mesh's part at `*at` (0 first) or after, `*at` moved past it; false past the
 * last. */
typedef struct wgf_gfx_priv_shadow_part_t {
    wgf_mesh_t mesh;
    int skin;         /* the model's skin that poses its skinned primitives; -1 none */
    wgf_mat4_t world; /* where those that aren't skinned are */
} wgf_gfx_priv_shadow_part_t;
typedef struct wgf_gfx_priv_shadow_mesh_hooks_t {
    bool (*ready)(wgf_gfx_priv_actor_t *model_ptr);
    bool (*next)(wgf_actor_t model, const wgf_gfx_priv_actor_t *model_ptr, int *at, wgf_gfx_priv_shadow_part_t *out);
} wgf_gfx_priv_shadow_mesh_hooks_t;
void wgf_gfx_priv_layer3d_set_shadow_mesh_hooks(const wgf_gfx_priv_shadow_mesh_hooks_t *hooks);

/* The part installed: the first light set to cast. */
void wgf_gfx_priv_shadow_install(void);

/* For tests and the shadow benchmark: the draws the last frame's depth pass made (every
 * layer's; a view's casters of one mesh one), the casters in its maps, those of a view retained from a frame
 * before among them, and how many layers it has. */
int wgf_gfx_priv_shadow_get_draw_calls(void);
int wgf_gfx_priv_shadow_get_casters(void);
int wgf_gfx_priv_shadow_get_layers(void);

#endif
