#include "layer/wgf_gfx_shadow_map_priv.h"
#include "layer/wgf_gfx_layer3d_shader_priv.h"
#include "layer/wgf_gfx_shadow_priv.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "material/wgf_gfx_material_priv.h"
#include "mesh/wgf_gfx_mesh_record_priv.h"
#include "texture/wgf_gfx_texture_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_light.h"
#include "wgf_log.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_resource.h"
#include "wgf_model.h"

/* the shader's sources and reflection for the build's backend; a headless build's dummy
   backend accepts the GL one, which it only checks the layout of */
#if defined(SOKOL_DUMMY_BACKEND) && !defined(SOKOL_GLCORE)
#define SOKOL_GLCORE
#endif
#include "shaders/wgf_gfx_depth.glsl.h"
#include "wgf_math_draw_trig_priv.h"
#include "wgf_gfx_create_priv.h"
#include "wgf_gfx_enable_priv.h"

/* Shadow maps, libwgt's wgt_gfx_shadow.c and its scene's depth pass (wgrender's
 * wgr_shadow): the light and model calls that turn them on and tune them, which install
 * the part, so an application that never casts doesn't link any of this (wgrender's lesson: its
 * setters in the light's file kept the module linked); the fits; the depth array, a layer a
 * casting light, and its comparison sampler; and the pass, as the frame flushes, drawing the
 * layer's casters into each layer, those of one mesh in a view a draw. */

#define SHADOW_PULLBACK 50.0f /* world units the light's near plane is pulled back */
#define MAP_SIZE_MIN 256
#define MAP_SIZE_MAX 4096
#define ROOMY_FRAMES 300 /* a map with twice the layers in use is retained this long */
#define CASTER_SKINNED 1 /* a caster kind's bits: posed by its joints */
#define CASTER_TESTED 2  /* alpha-tested, by its base color texture */
#define CASTER_BLOB 4    /* a blob, alone: its strength a share of the map's texels */
#define CASTER_KINDS 5

static struct {
    sg_image map; /* a depth array: a layer a casting light */
    sg_view map_view;
    sg_view layer_attachment[WGF_GFX_PRIV_MAX_SHADOW_LIGHTS];
    sg_sampler sampler;
    int size, layers; /* 0: none made yet */
    bool coarse;           /* its depth may be 16 bits */
    unsigned own_texture;  /* the map's texture where it isn't sokol's (wgf_gfx_shadow_map_priv.h) */
    bool unsupported; /* the backend can't sample a depth array (reported once) */
    /* by caster kind (CASTER_SKINNED, CASTER_TESTED, or CASTER_BLOB), each made the first time one casts */
    sg_shader shaders[CASTER_KINDS];
    sg_pipeline pipelines[CASTER_KINDS];
    int draw_calls, last_draw_calls, last_layers;
    int casters, last_casters; /* the instances in the maps, every layer's */
    /* what each layer's views have in them (view_print); 0: nothing that can be retained */
    uint64_t prints[WGF_GFX_PRIV_MAX_SHADOW_LIGHTS][WGF_GFX_PRIV_POINT_VIEWS];
    wgf_actor_t owners[WGF_GFX_PRIV_MAX_SHADOW_LIGHTS]; /* whose light each layer was last drawn for */
    int roomy; /* the frames in a row at most half of the layers were used */
    sg_buffer records; /* the frame's instances, view after view: each one's record's number */
    int record_capacity;
    sg_shader clear_shader; /* clears one view of a layer, others retained */
    sg_pipeline clear_pipeline;
} sm;

/* ------------------------------------------------------------------ the calls ---- */

static wgf_gfx_priv_actor_t *light_of_at(wgf_actor_t light, const char *caller)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(light, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_LIGHT ? actor_ptr : NULL;
}
#define light_of(...) light_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

static wgf_gfx_priv_actor_t *model_of_at(wgf_actor_t model, const char *caller)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(model, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_MODEL ? actor_ptr : NULL;
}
#define model_of(...) model_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

bool wgf_light_set_shadow_casting(wgf_actor_t light, bool casting)
{
    wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    if (actor_ptr == NULL) return false;
    if (casting && wgf_gfx_priv_get_light_shadows() == NULL) {
        static bool logged;
        if (!logged) wgf_log_error("wgf_light_set_shadow_casting: shadows aren't enabled (wgf_app_enable_shadows)");
        logged = true;
        return false;
    }
    if (casting) wgf_gfx_priv_shadow_install(); /* the first to cast brings shadows in */
    actor_ptr->as.light.shadow_casting = casting;
    return true;
}

/* Shadows enabled (wgf_app_enable_shadows): a light may cast, and a scene file's light reaches the
 * call that sets it through this pointer. */
void wgf_gfx_priv_enable_shadows(void)
{
    wgf_gfx_priv_set_light_shadows(wgf_light_set_shadow_casting);
    wgf_gfx_priv_layer3d_set_shadow_texts(wgf_gfx_priv_shadows_shader_text); /* here: they may be built ahead */
}

bool wgf_light_is_shadow_casting(wgf_actor_t light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    return actor_ptr != NULL && actor_ptr->as.light.shadow_casting;
}

bool wgf_light_set_shadow_distance(wgf_actor_t light, float distance)
{
    wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    if (actor_ptr == NULL || !(distance > 0.0f) || !isfinite(distance)) return false;
    actor_ptr->as.light.shadow_distance = distance;
    return true;
}

float wgf_light_get_shadow_distance(wgf_actor_t light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    return actor_ptr != NULL ? actor_ptr->as.light.shadow_distance : 0.0f;
}

bool wgf_light_set_shadow_map_size(wgf_actor_t light, int size)
{
    wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    int clamped = MAP_SIZE_MIN;
    if (actor_ptr == NULL || size < 1) return false;
    while (clamped * 2 <= size && clamped < MAP_SIZE_MAX) clamped *= 2; /* a power of two, rounded down */
    actor_ptr->as.light.shadow_map_size = clamped;
    return true;
}

int wgf_light_get_shadow_map_size(wgf_actor_t light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    return actor_ptr != NULL ? actor_ptr->as.light.shadow_map_size : 0;
}

bool wgf_light_set_shadow_strength(wgf_actor_t light, float strength)
{
    wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    if (actor_ptr == NULL || isnan(strength)) return false;
    actor_ptr->as.light.shadow_strength = strength < 0.0f ? 0.0f : (strength > 1.0f ? 1.0f : strength);
    return true;
}

float wgf_light_get_shadow_strength(wgf_actor_t light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    return actor_ptr != NULL ? actor_ptr->as.light.shadow_strength : 0.0f;
}

bool wgf_light_set_shadow_filter(wgf_actor_t light, wgf_light_shadow_filter_t filter)
{
    wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    if (actor_ptr == NULL) return false;
    if ((int)filter < WGF_LIGHT_SHADOW_FILTER_HARD || (int)filter > WGF_LIGHT_SHADOW_FILTER_SOFTER) return false;
    actor_ptr->as.light.shadow_filter = (int)filter;
    return true;
}

wgf_light_shadow_filter_t wgf_light_get_shadow_filter(wgf_actor_t light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    return actor_ptr != NULL ? (wgf_light_shadow_filter_t)actor_ptr->as.light.shadow_filter
                             : WGF_LIGHT_SHADOW_FILTER_HARD;
}

bool wgf_light_set_shadow_color(wgf_actor_t light, wgf_color_t color)
{
    wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.light.shadow_color = color;
    return true;
}

wgf_color_t wgf_light_get_shadow_color(wgf_actor_t light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    return actor_ptr != NULL ? actor_ptr->as.light.shadow_color : 0;
}

bool wgf_light_set_shadow_bias(wgf_actor_t light, float constant, float slope)
{
    wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    if (actor_ptr == NULL || !(constant >= 0.0f) || !(slope >= 0.0f) || !isfinite(constant) || !isfinite(slope)) {
        return false;
    }
    actor_ptr->as.light.shadow_bias_constant = constant;
    actor_ptr->as.light.shadow_bias_slope = slope;
    return true;
}

wgf_vec2_t wgf_light_get_shadow_bias(wgf_actor_t light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    if (actor_ptr == NULL) return wgf_vec2_make(0.0f, 0.0f);
    return wgf_vec2_make(actor_ptr->as.light.shadow_bias_constant, actor_ptr->as.light.shadow_bias_slope);
}

bool wgf_model_set_shadow_casting(wgf_actor_t model, bool casting)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.model.shadow_off = !casting;
    return true;
}

bool wgf_model_is_shadow_casting(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL && !actor_ptr->as.model.shadow_off;
}

bool wgf_model_set_max_shadows(wgf_actor_t model, int count)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    if (actor_ptr == NULL) return false;
    count = count < 0 ? 0 : (count > WGF_GFX_PRIV_MAX_DRAW_LIGHTS ? WGF_GFX_PRIV_MAX_DRAW_LIGHTS : count);
    actor_ptr->as.model.max_shadows = (unsigned char)(count + 1);
    return true;
}

int wgf_model_get_max_shadows(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL ? wgf_gfx_priv_model_max_shadows(actor_ptr) : 0;
}

bool wgf_model_set_shadow_receiving(wgf_actor_t model, bool receiving)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.model.receive_off = !receiving;
    return true;
}

bool wgf_model_is_shadow_receiving(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL && !actor_ptr->as.model.receive_off;
}

/* A blob's mesh and material (wgf_gfx_priv_layer3d_set_blob_source), made the first time one is
 * cast and made again after gfx's stop, which releases every mesh and material: a unit sphere,
 * which the layer flattens and places under its model. */
static wgf_mesh_t blob_mesh;
static wgf_material_t blob_material;
/* A blob's shader, set as a model is first given one, so an application without blobs doesn't link it. */
static const sg_shader_desc *(*blob_shader_desc)(sg_backend backend);

/* What a file shows with its nodes as it has them, its skins posed by those, in its root's space. A
 * skin's joints place its vertices by one matrix each, the same where the file is at rest as it was
 * bound; the joint whose vertices reach the farthest places all of them here, near enough. */
static void rest_box(wgf_gfx_priv_mesh_record_t *file)
{
    wgf_mat4_t *worlds = (wgf_mat4_t *)malloc((size_t)(file->node_count > 0 ? file->node_count : 1) * sizeof(*worlds));
    bool any = false;
    int i, j, c;
    file->rest_known = true;
    file->rest_min = file->bounds_min;
    file->rest_max = file->bounds_max;
    if (worlds == NULL) return;
    for (i = 0; i < file->node_count; i++) { /* a parent is before its children */
        const wgf_gfx_priv_mesh_node_t *node = &file->nodes[i];
        worlds[i] = wgf_mat4_from_trs(node->position, node->rotation, node->scale);
        if (node->parent >= 0) worlds[i] = wgf_mat4_mul(worlds[node->parent], worlds[i]);
    }
    for (i = 0; i < file->node_count; i++) {
        const wgf_gfx_priv_mesh_node_t *node = &file->nodes[i];
        wgf_mat4_t place = worlds[i];
        wgf_vec3_t lo, hi;
        if (node->mesh < 0 || node->mesh >= file->part_count ||
            !wgf_gfx_priv_mesh_get_bounds(file->parts[node->mesh], &lo, &hi)) {
            continue;
        }
        if (node->skin >= 0 && node->skin < file->skin_count) {
            const wgf_gfx_priv_mesh_skin_t *skin = &file->skins[node->skin];
            float reach = -1.0f;
            for (j = 0; j < skin->joint_count; j++) {
                if (skin->joints[j] < 0 || skin->radii[j] <= reach) continue;
                reach = skin->radii[j];
                place = wgf_mat4_mul(worlds[skin->joints[j]], skin->inverse_bind[j]);
            }
        }
        for (c = 0; c < 8; c++) {
            const wgf_vec3_t at = wgf_mat4_transform_point(
                place, wgf_vec3_make((c & 1) ? hi.x : lo.x, (c & 2) ? hi.y : lo.y, (c & 4) ? hi.z : lo.z));
            file->rest_min = any ? wgf_vec3_min(file->rest_min, at) : at;
            file->rest_max = any ? wgf_vec3_max(file->rest_max, at) : at;
            any = true;
        }
    }
    free(worlds);
}

static bool blob_source(wgf_mesh_t shown, wgf_vec3_t *lo, wgf_vec3_t *hi, wgf_mesh_t *mesh, wgf_material_t *material)
{
    wgf_gfx_priv_mesh_record_t *record = wgf_gfx_priv_mesh_record(shown);
    if (record == NULL) return false;
    if (record->nodes != NULL && !record->rest_known) rest_box(record);
    *lo = record->nodes != NULL ? record->rest_min : record->bounds_min;
    *hi = record->nodes != NULL ? record->rest_max : record->bounds_max;
    if (!wgf_handle_is_alive(blob_mesh)) blob_mesh = wgf_gfx_priv_mesh_create_sphere(1.0f, 8, 16);
    if (!wgf_handle_is_alive(blob_material)) blob_material = wgf_gfx_priv_material_create(WGF_MATERIAL_SHADING_UNLIT);
    *mesh = blob_mesh;
    *material = blob_material;
    return blob_mesh != 0 && blob_material != 0;
}

bool wgf_model_set_shadow_shape(wgf_actor_t model, wgf_shadow_shape_t shape)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    if (actor_ptr == NULL) return false;
    if (shape != WGF_SHADOW_SHAPE_MESH && shape != WGF_SHADOW_SHAPE_BLOB) {
        wgf_log_warn("wgf_model_set_shadow_shape: %d isn't a wgf_shadow_shape_t", (int)shape);
        return false;
    }
    actor_ptr->as.model.shadow_shape = (unsigned char)shape;
    if (shape == WGF_SHADOW_SHAPE_BLOB) {
        blob_shader_desc = depth_blob_shader_desc;
        wgf_gfx_priv_layer3d_set_blob_source(blob_source);
    }
    return true;
}

wgf_shadow_shape_t wgf_model_get_shadow_shape(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL ? (wgf_shadow_shape_t)actor_ptr->as.model.shadow_shape : WGF_SHADOW_SHAPE_MESH;
}

bool wgf_model_set_shadow_blob_radius(wgf_actor_t model, float radius)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    if (actor_ptr == NULL || !(radius >= 0.0f) || !isfinite(radius)) return false;
    actor_ptr->as.model.blob_radius = radius;
    return true;
}

float wgf_model_get_shadow_blob_radius(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL ? actor_ptr->as.model.blob_radius : 0.0f;
}

bool wgf_model_set_shadow_blob_strength(wgf_actor_t model, float strength)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    if (actor_ptr == NULL || !isfinite(strength)) return false;
    actor_ptr->as.model.blob_strength = fminf(fmaxf(strength, 0.0f), 1.0f);
    return true;
}

float wgf_model_get_shadow_blob_strength(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL ? actor_ptr->as.model.blob_strength : 0.0f;
}

/* -------------------------------------------------------------------- fitting ---- */

/* The eight corners of what the camera sees between its near plane and `distance`. */
static void view_corners(const wgf_gfx_priv_shadow_camera_t *cam, float distance, wgf_vec3_t out[8])
{
    const wgf_vec3_t forward = wgf_vec3_normalize(cam->forward);
    const wgf_vec3_t right = wgf_vec3_normalize(wgf_vec3_cross(forward, cam->up));
    const wgf_vec3_t up = wgf_vec3_cross(right, forward);
    const float planes[2] = {cam->orthographic ? 0.0f : cam->near_z, distance};
    int p, c;
    for (p = 0; p < 2; p++) {
        const float z = planes[p];
        const float half_height = cam->orthographic ? cam->ortho_height * 0.5f : draw_tan(cam->fov * 0.5f) * z;
        const float half_width = half_height * cam->aspect;
        const wgf_vec3_t centre = wgf_vec3_add(cam->position, wgf_vec3_scale(forward, z));
        for (c = 0; c < 4; c++) {
            const float x = (c & 1) ? half_width : -half_width;
            const float y = (c & 2) ? half_height : -half_height;
            out[p * 4 + c] = wgf_vec3_add(centre, wgf_vec3_add(wgf_vec3_scale(right, x), wgf_vec3_scale(up, y)));
        }
    }
}

wgf_gfx_priv_shadow_fit_t wgf_gfx_priv_shadow_fit_directional(const wgf_gfx_priv_shadow_camera_t *camera,
                                                              wgf_vec3_t light_direction, float distance, int map_size,
                                                              float pullback)
{
    wgf_vec3_t corners[8], centre = wgf_vec3_make(0, 0, 0), dir = wgf_vec3_normalize(light_direction), eye, up;
    wgf_mat4_t light_view;
    wgf_gfx_priv_shadow_fit_t fit;
    float min_x = 1e30f, max_x = -1e30f, min_y = 1e30f, max_y = -1e30f, max_z = -1e30f;
    int i;

    if (!(wgf_vec3_dot(dir, dir) > 0.0f)) dir = wgf_vec3_make(0.0f, -1.0f, 0.0f);
    if (!(distance > 0.0f)) distance = 1.0f;
    if (map_size < 1) map_size = 1;
    view_corners(camera, distance, corners);
    for (i = 0; i < 8; i++) centre = wgf_vec3_add(centre, corners[i]);
    centre = wgf_vec3_scale(centre, 1.0f / 8.0f);

    /* look from far enough back along the light that the whole slice is in front */
    eye = wgf_vec3_sub(centre, wgf_vec3_scale(dir, distance + pullback));
    up = fabsf(dir.y) > 0.99f ? wgf_vec3_make(0.0f, 0.0f, 1.0f) : wgf_vec3_make(0.0f, 1.0f, 0.0f);
    light_view = wgf_mat4_look_at(eye, centre, up);
    for (i = 0; i < 8; i++) {
        const wgf_vec3_t p = wgf_mat4_transform_point(light_view, corners[i]);
        if (p.x < min_x) min_x = p.x;
        if (p.x > max_x) max_x = p.x;
        if (p.y < min_y) min_y = p.y;
        if (p.y > max_y) max_y = p.y;
        if (-p.z > max_z) max_z = -p.z; /* the view looks down -z: depth grows that way */
    }

    /* a square that contains the slice: its size (and so the texel size) stays the same as the camera
       moves, and changes only as it turns */
    {
        const float width = max_x - min_x, height = max_y - min_y;
        const float side = width > height ? width : height;
        const float mid_x = (min_x + max_x) * 0.5f, mid_y = (min_y + max_y) * 0.5f;
        const float texel = side / (float)map_size;
        min_x = mid_x - side * 0.5f;
        min_y = mid_y - side * 0.5f;
        /* snap the corner to whole texels of the world's: the shadow then stays put as the camera
           moves instead of crawling along its edges. The light's view is from a place that moves with
           the camera, so its corner is counted from the world's origin as that view has it */
        if (texel > 0.0f) {
            const float origin_x = light_view.m[12], origin_y = light_view.m[13];
            min_x = origin_x + floorf((min_x - origin_x) / texel) * texel;
            min_y = origin_y + floorf((min_y - origin_y) / texel) * texel;
        }
        max_x = min_x + side;
        max_y = min_y + side;
        fit.texel_world = texel;
    }
    fit.depth_range = max_z + pullback;
    fit.perspective = false;
    fit.near_z = 0.0f;
    fit.far_z = fit.depth_range;
    fit.view_proj = wgf_mat4_mul(wgf_mat4_orthographic(min_x, max_x, min_y, max_y, 0.0f, fit.depth_range), light_view);
    return fit;
}

wgf_gfx_priv_shadow_fit_t wgf_gfx_priv_shadow_fit_spot(wgf_vec3_t position, wgf_vec3_t direction, float cos_outer,
                                                       float distance, float near_plane, int map_size)
{
    wgf_vec3_t dir = wgf_vec3_normalize(direction), up;
    wgf_gfx_priv_shadow_fit_t fit;
    float fovy;

    if (!(wgf_vec3_dot(dir, dir) > 0.0f)) dir = wgf_vec3_make(0.0f, -1.0f, 0.0f);
    if (!(distance > 0.0f)) distance = 1.0f;
    if (!(near_plane > 0.0f) || near_plane >= distance) near_plane = distance * 0.01f;
    if (map_size < 1) map_size = 1;
    /* the whole cone has to fit, with a little margin so its edge isn't on the very last
       texel; a cone at or past a right angle is clamped to something projectable */
    fovy = 2.0f * draw_acos(cos_outer < -0.99f ? -0.99f : (cos_outer > 1.0f ? 1.0f : cos_outer)) * 1.1f;
    if (fovy > 2.8f) fovy = 2.8f; /* about 160 degrees */
    if (fovy < 0.02f) fovy = 0.02f;
    up = fabsf(dir.y) > 0.99f ? wgf_vec3_make(0.0f, 0.0f, 1.0f) : wgf_vec3_make(0.0f, 1.0f, 0.0f);
    fit.depth_range = distance;
    fit.perspective = true;
    fit.near_z = near_plane;
    fit.far_z = distance;
    /* a spot's texels grow with distance; this is the size at the far end, which is where
       its shadow usually lands */
    fit.texel_world = 2.0f * draw_tan(fovy * 0.5f) * distance / (float)map_size;
    fit.view_proj = wgf_mat4_mul(wgf_mat4_perspective(fovy, 1.0f, near_plane, distance),
                                 wgf_mat4_look_at(position, wgf_vec3_add(position, dir), up));
    return fit;
}

wgf_gfx_priv_shadow_fit_t wgf_gfx_priv_shadow_fit_point(wgf_vec3_t position, int view, float distance,
                                                        float near_plane, int view_size)
{
    const int axis = view / 2;
    const int across = axis == 0 ? 2 : 0, up = axis == 1 ? 2 : 1; /* the model shader's */
    const float at[3] = {position.x, position.y, position.z}, way = view % 2 == 0 ? 1.0f : -1.0f;
    float narrow, depth, *m;
    wgf_gfx_priv_shadow_fit_t fit;
    if (!(distance > 0.0f)) distance = 1.0f;
    if (!(near_plane > 0.0f) || near_plane >= distance) near_plane = distance * 0.01f;
    if (view_size < 8 * WGF_GFX_PRIV_POINT_BORDER) view_size = 8 * WGF_GFX_PRIV_POINT_BORDER;
    narrow = 1.0f - 2.0f * (float)WGF_GFX_PRIV_POINT_BORDER / (float)view_size;
    depth = (distance + near_plane) / (distance - near_plane);
    memset(&fit, 0, sizeof(fit));
    m = fit.view_proj.m;
    m[across * 4] = narrow;
    m[12] = -narrow * at[across];
    m[up * 4 + 1] = narrow;
    m[13] = -narrow * at[up];
    m[axis * 4 + 2] = way * depth; /* GL's depth, -1 to 1, of the distance along the axis */
    m[14] = -way * depth * at[axis] - 2.0f * distance * near_plane / (distance - near_plane);
    m[axis * 4 + 3] = way;
    m[15] = -way * at[axis];
    fit.depth_range = distance;
    fit.perspective = true;
    fit.near_z = near_plane;
    fit.far_z = distance;
    fit.texel_world = 2.0f * distance / (narrow * (float)view_size); /* at the far end, as a spot's */
    return fit;
}

static wgf_gfx_priv_shadow_fit_t fit_light(const wgf_gfx_priv_layer3d_light_t *light,
                                           const wgf_gfx_priv_shadow_camera_t *camera, int map_size)
{
    if (light->type == WGF_LIGHT_TYPE_SPOT) { /* a spot only lights its cone, as far as its range */
        const float reach = wgf_gfx_priv_shadow_reach(light);
        return wgf_gfx_priv_shadow_fit_spot(light->position, light->direction, light->cos_outer, reach, reach * 0.01f,
                                            map_size);
    }
    return wgf_gfx_priv_shadow_fit_directional(camera, light->direction, light->shadow_distance, map_size,
                                               SHADOW_PULLBACK);
}

/* ------------------------------------------------------------------------ map ---- */

static bool depth_sampling_supported(void)
{
    const sg_pixelformat_info info = sg_query_pixelformat(SG_PIXELFORMAT_DEPTH);
    return info.depth && info.sample;
}

/* The map and its views let go of. */
static void free_map(void)
{
    int i;
    for (i = 0; i < WGF_GFX_PRIV_MAX_SHADOW_LIGHTS; i++) {
        if (sm.layer_attachment[i].id != SG_INVALID_ID) sg_destroy_view(sm.layer_attachment[i]);
        sm.layer_attachment[i].id = SG_INVALID_ID;
    }
    if (sm.map_view.id != SG_INVALID_ID) sg_destroy_view(sm.map_view);
    if (sm.map.id != SG_INVALID_ID) sg_destroy_image(sm.map);
    wgf_gfx_priv_shadow_map_free(sm.own_texture);
    sm.map_view.id = sm.map.id = SG_INVALID_ID;
    sm.own_texture = 0;
    sm.size = sm.layers = 0;
    memset(sm.prints, 0, sizeof(sm.prints));
    memset(sm.owners, 0, sizeof(sm.owners));
}

/* The map at `size` with room for `layers` lights, made on first use, and again as the size changes, more
 * room is needed, or half of it has been to spare for a while (ROOMY_FRAMES): a game that turns casting on
 * and off as its camera moves doesn't have every light's made again each time. `coarse`: 16 bits of depth
 * suffice (a directional light's depth is even along its range; a spot's is coarsest where its shadow
 * lands), and a map already finer is retained. Returns false (warned once) when the backend can't sample a
 * depth array. */
static bool ensure_map(int size, int layers, bool coarse)
{
    int i;
    sm.roomy = layers * 2 <= sm.layers ? sm.roomy + 1 : 0;
    if (sm.size == size && sm.layers >= layers && sm.roomy < ROOMY_FRAMES && (coarse || !sm.coarse) &&
        sm.map.id != SG_INVALID_ID) {
        return true;
    }
    if (!depth_sampling_supported()) {
        if (!sm.unsupported) {
            wgf_log_warn("wgf_gfx_shadow: this graphics backend can't sample a shadow map; shadows are off");
            sm.unsupported = true;
        }
        return false;
    }
    free_map();
    sm.roomy = 0;
    sm.own_texture = coarse ? wgf_gfx_priv_shadow_map_make(size, layers) : 0;
    sm.coarse = coarse;
    {
        sg_image_desc image;
        sg_view_desc view;
        memset(&image, 0, sizeof(image));
        image.type = SG_IMAGETYPE_ARRAY;
        image.usage.depth_stencil_attachment = true;
        image.width = image.height = size;
        image.num_slices = layers;
        image.pixel_format = SG_PIXELFORMAT_DEPTH;
        image.sample_count = 1;
        image.gl_texture = sm.own_texture;
        image.label = "wgf-shadow-map";
        sm.map = sg_make_image(&image);
        memset(&view, 0, sizeof(view));
        view.texture.image = sm.map;
        sm.map_view = sg_make_view(&view);
        for (i = 0; i < layers; i++) { /* an attachment a layer: a pass writes one */
            memset(&view, 0, sizeof(view));
            view.depth_stencil_attachment.image = sm.map;
            view.depth_stencil_attachment.slice = i;
            sm.layer_attachment[i] = sg_make_view(&view);
        }
    }
    if (sm.sampler.id == SG_INVALID_ID) {
        /* comparison sampling: reading it returns how lit the point is, filtered by the GPU */
        sg_sampler_desc sampler;
        memset(&sampler, 0, sizeof(sampler));
        sampler.min_filter = sampler.mag_filter = SG_FILTER_LINEAR;
        sampler.wrap_u = sampler.wrap_v = SG_WRAP_CLAMP_TO_EDGE;
        sampler.compare = SG_COMPAREFUNC_LESS_EQUAL;
        sm.sampler = sg_make_sampler(&sampler);
    }
    sm.size = size;
    sm.layers = layers;
    return sg_query_image_state(sm.map) == SG_RESOURCESTATE_VALID;
}

/* Open a depth-only pass into layer `layer`, cleared or with what it has, and stored (sokol's default for depth is
 * to discard it, which WebGPU takes at its word). */
static void begin_layer(int layer, bool clear)
{
    sg_pass pass;
    memset(&pass, 0, sizeof(pass));
    pass.action.depth.load_action = clear ? SG_LOADACTION_CLEAR : SG_LOADACTION_LOAD;
    pass.action.depth.store_action = SG_STOREACTION_STORE;
    pass.action.depth.clear_value = 1.0f;
    pass.action.stencil.load_action = SG_LOADACTION_DONTCARE;
    pass.attachments.depth_stencil = sm.layer_attachment[layer];
    pass.label = "wgf-shadow-map";
    sg_begin_pass(&pass);
}

static sg_backend shader_backend(void)
{
    const sg_backend backend = sg_query_backend();
    return backend == SG_BACKEND_DUMMY ? SG_BACKEND_GLCORE : backend;
}

static const sg_shader_desc *caster_shader_desc(int kind)
{
    switch (kind) {
    case CASTER_SKINNED: return depth_skinned_shader_desc(shader_backend());
    case CASTER_TESTED: return depth_test_shader_desc(shader_backend());
    case CASTER_SKINNED | CASTER_TESTED: return depth_skinned_test_shader_desc(shader_backend());
    case CASTER_BLOB: return blob_shader_desc(shader_backend());
    default: return depth_shader_desc(shader_backend());
    }
}

/* Each caster kind's shader's locations of a mesh's attributes (wgf_gfx_priv_mesh_layout's
   order): its position, an alpha-tested one's texture coordinates, a skinned one's joints and weights. */
static const int caster_locations[CASTER_KINDS][WGF_GFX_PRIV_MESH_ATTR_COUNT] = {
    {ATTR_depth_position, -1, -1, -1, -1, -1, -1, -1},
    {ATTR_depth_skinned_position, -1, -1, -1, -1, -1, ATTR_depth_skinned_joints, ATTR_depth_skinned_weights},
    {ATTR_depth_test_position, -1, ATTR_depth_test_texcoord0, -1, -1, -1, -1, -1},
    {ATTR_depth_skinned_test_position, -1, ATTR_depth_skinned_test_texcoord0, -1, -1, -1,
     ATTR_depth_skinned_test_joints, ATTR_depth_skinned_test_weights},
    {ATTR_depth_blob_position, -1, -1, -1, -1, -1, -1, -1},
};

/* And of an instance's record's number, which the pass has in a buffer of its own, after the mesh's. */
static const int record_locations[CASTER_KINDS] = {ATTR_depth_instance, ATTR_depth_skinned_instance,
                                                   ATTR_depth_test_instance, ATTR_depth_skinned_test_instance,
                                                   ATTR_depth_blob_instance};

/* The depth pipeline of a caster kind, depth only and never culled (a one-sided floor
 * still casts), made the first time. */
static sg_pipeline caster_pipeline(int kind)
{
    sg_pipeline_desc desc;
    if (sm.pipelines[kind].id != SG_INVALID_ID) return sm.pipelines[kind];
    sm.shaders[kind] = sg_make_shader(caster_shader_desc(kind));
    memset(&desc, 0, sizeof(desc));
    desc.shader = sm.shaders[kind];
    wgf_gfx_priv_mesh_layout(&desc.layout, caster_locations[kind]);
    desc.layout.buffers[WGF_GFX_PRIV_MESH_BUFFERS].stride = (int)sizeof(float);
    desc.layout.buffers[WGF_GFX_PRIV_MESH_BUFFERS].step_func = SG_VERTEXSTEP_PER_INSTANCE;
    desc.layout.attrs[record_locations[kind]].buffer_index = WGF_GFX_PRIV_MESH_BUFFERS;
    desc.layout.attrs[record_locations[kind]].format = SG_VERTEXFORMAT_FLOAT;
    desc.index_type = SG_INDEXTYPE_UINT32;
    desc.cull_mode = SG_CULLMODE_NONE;
    desc.depth.compare = SG_COMPAREFUNC_LESS_EQUAL;
    desc.depth.write_enabled = true;
    desc.depth.pixel_format = SG_PIXELFORMAT_DEPTH;
    desc.colors[0].pixel_format = SG_PIXELFORMAT_NONE;
    desc.color_count = 0;
    desc.sample_count = 1; /* the map isn't multisampled, whatever the screen is */
    desc.label = "wgf-depth";
    sm.pipelines[kind] = sg_make_pipeline(&desc);
    return sm.pipelines[kind];
}

/* ------------------------------------------------------------------- the pass ---- */

/* The open pass's viewport cleared: a triangle over it at the far end, whatever is there. */
static void clear_view(void)
{
    if (sm.clear_pipeline.id == SG_INVALID_ID) {
        sg_pipeline_desc desc;
        sm.clear_shader = sg_make_shader(depth_clear_shader_desc(shader_backend()));
        memset(&desc, 0, sizeof(desc));
        desc.shader = sm.clear_shader;
        desc.depth.compare = SG_COMPAREFUNC_ALWAYS;
        desc.depth.write_enabled = true;
        desc.depth.pixel_format = SG_PIXELFORMAT_DEPTH;
        desc.colors[0].pixel_format = SG_PIXELFORMAT_NONE;
        desc.sample_count = 1;
        desc.label = "wgf-depth-clear";
        sm.clear_pipeline = sg_make_pipeline(&desc);
    }
    sg_apply_pipeline(sm.clear_pipeline);
    sg_draw(0, 3, 1);
}

/* A view's six planes (Gribb and Hartmann), each ax + by + cz + d >= 0 inside. */
static void frustum_planes(const wgf_mat4_t *m, float planes[6][4])
{
    int p, c;
    for (p = 0; p < 6; p++) {
        const int row = p / 2;
        const float sign = p % 2 == 0 ? 1.0f : -1.0f;
        for (c = 0; c < 4; c++) planes[p][c] = m->m[c * 4 + 3] + sign * m->m[c * 4 + row];
    }
}

static bool outside(float planes[6][4], wgf_vec3_t lo, wgf_vec3_t hi)
{
    int p;
    for (p = 0; p < 6; p++) {
        const float x = planes[p][0] >= 0.0f ? hi.x : lo.x, y = planes[p][1] >= 0.0f ? hi.y : lo.y;
        const float z = planes[p][2] >= 0.0f ? hi.z : lo.z;
        if (planes[p][0] * x + planes[p][1] * y + planes[p][2] * z + planes[p][3] < 0.0f) return true;
    }
    return false;
}

/* How much nearer `light` a blob is cast than it is, so its ground reads it whole: past the light's
 * bias, and the two texels a sample may reach across, on level ground. Nearer, the bias leaves stripes
 * of it, or none. */
static float blob_lift_of(const wgf_gfx_priv_layer3d_light_t *light, float texel_world)
{
    /* a point light's reaches ground at every slant */
    const float slant =
        light->type == WGF_LIGHT_TYPE_POINT ? 1.0f : 1.0f - fabsf(wgf_vec3_normalize(light->direction).y);
    return texel_world * (3.0f + 2.0f * slant + light->shadow_bias_constant + light->shadow_bias_slope * slant);
}

/* A caster of the job's, looked up once for every view it is drawn into. */
typedef struct near_t {
    wgf_gfx_priv_caster_t caster;
    int item, kind;
    uint64_t alike; /* what its draw binds, hashed: those of one draw are together */
    sg_view base_view; /* an alpha-tested one's texture */
    sg_sampler base_sampler;
    float cutoff;
    uint64_t print; /* what it draws, but not where in the frame's records; 0: it may change every frame */
} near_t;

static struct {
    near_t *casters;
    int count, capacity;
    int *order; /* them, alike ones together */
    int *mine; /* of those, the ones the light being drawn could reach; in the same memory, after them */
    int mine_count, order_capacity;
} near;

/* The frame's draws into the maps, planned before any: a buffer is written once a frame, outside of a pass. */
typedef struct caster_draw_t {
    int caster, first, count; /* the first of its casters, and its records in `plan.records` */
} caster_draw_t;

typedef struct view_plan_t {
    wgf_mat4_t view_proj;
    int first_draw, draw_count;
    bool stale; /* to be drawn; else what the map has is retained */
} view_plan_t;

typedef struct layer_plan_t {
    view_plan_t views[WGF_GFX_PRIV_POINT_VIEWS];
    int layer, view_count, across, stale;
    float blob_lift;
} layer_plan_t;

static struct {
    layer_plan_t layers[WGF_GFX_PRIV_MAX_SHADOW_LIGHTS];
    caster_draw_t *draws;
    float *records;
    int draw_count, draw_capacity, record_count, record_capacity;
} plan;

/* Room for `needed` of `*data`'s, doubled as it grows; false without the memory. */
static bool reserve(void **data, int *capacity, int needed, size_t size)
{
    int room = *capacity > 0 ? *capacity : 256;
    void *grown;
    if (needed <= *capacity) return true;
    while (room < needed) room *= 2;
    grown = realloc(*data, (size_t)room * size);
    if (grown == NULL) return false;
    *data = grown;
    *capacity = room;
    return true;
}

/* The casters `light` could reach, by its reach's box: a point light's six views, and each is asked of
 * every caster twice, would otherwise be most of the pass's time. */
static void casters_near(const wgf_gfx_priv_layer3d_light_t *light)
{
    const float reach = wgf_gfx_priv_shadow_reach(light);
    const wgf_vec3_t at = light->position;
    const bool local = light->type != WGF_LIGHT_TYPE_DIRECTIONAL;
    int i;
    near.mine_count = 0;
    for (i = 0; i < near.count; i++) {
        const near_t *n = &near.casters[near.order[i]];
        const wgf_vec3_t lo = n->caster.lo, hi = n->caster.hi;
        if (local && (lo.x > at.x + reach || hi.x < at.x - reach || lo.y > at.y + reach || hi.y < at.y - reach ||
                      lo.z > at.z + reach || hi.z < at.z - reach)) {
            continue;
        }
        near.mine[near.mine_count++] = near.order[i];
    }
}

static uint64_t print_of(uint64_t h, const void *data, size_t size)
{
    const unsigned char *bytes = (const unsigned char *)data;
    size_t i;
    for (i = 0; i + 4 <= size; i += 4) {
        uint32_t word;
        memcpy(&word, bytes + i, 4);
        h = (h ^ word) * 1099511628211ULL;
        h ^= h >> 29;
    }
    return h;
}

static int compare_casters(const void *lhs, const void *rhs)
{
    const int a = *(const int *)lhs, b = *(const int *)rhs;
    const uint64_t x = near.casters[a].alike, y = near.casters[b].alike;
    return x != y ? (x > y) - (x < y) : (a > b) - (a < b);
}

/* The casters of `job`, each with what its draws bind, and their order: alike ones together, whatever
 * lights them and however their colors differ, which the layer's own order goes by. */
static void look_up_casters(const wgf_gfx_priv_shadow_frame_t *job)
{
    bool ordered = true;
    int i;
    near.count = 0;
    if (!reserve((void **)&near.casters, &near.capacity, job->count, sizeof(near_t))) return;
    if (!reserve((void **)&near.order, &near.order_capacity, 2 * job->count, sizeof(int))) return;
    near.mine = near.order + job->count;
    for (i = job->first; i < job->first + job->count; i++) {
        near_t *n = &near.casters[near.count];
        const wgf_gfx_priv_material_t *material;
        memset(n, 0, sizeof(*n));
        if (!wgf_gfx_priv_layer3d_caster(i, &n->caster)) continue;
        material = wgf_gfx_priv_material_get(n->caster.material);
        if (material == NULL) continue;
        n->item = i;
        if (n->caster.primitive.skin.id != SG_INVALID_ID) n->kind |= CASTER_SKINNED;
        if (material->alpha_mode == WGF_ALPHA_MODE_MASK && material->alpha_cutoff > 0.0f) {
            /* a cut-out casts the shape it draws; without a texture, all of it */
            const wgf_gfx_priv_material_texture_t *base = &material->textures[WGF_GFX_PRIV_MATERIAL_TEXTURE_BASE_COLOR];
            sg_sampler sampler;
            int width, height;
            bool placeholder;
            if (base->texture != 0 && wgf_gfx_priv_texture_get_binding(base->texture, &n->base_view, &sampler, &width,
                                                                       &height, &placeholder)) {
                n->kind |= CASTER_TESTED;
                n->base_sampler = wgf_gfx_priv_texture_sampler(base->wrap_u, base->wrap_v, base->filter, base->mipmaps);
                n->cutoff = material->alpha_cutoff;
            }
        }
        if (n->caster.material == blob_material && blob_shader_desc != NULL) n->kind = CASTER_BLOB;
        {
            const uint32_t bound[5] = {n->caster.primitive.positions.id, n->caster.primitive.indices.id,
                                       n->base_view.id, n->base_sampler.id, (uint32_t)n->kind};
            n->alike = print_of(print_of(1469598103934665603ULL, bound, sizeof(bound)), &n->cutoff, sizeof(n->cutoff));
        }
        if (!(n->kind & (CASTER_SKINNED | CASTER_TESTED)) && !n->caster.primitive.changing) {
            const uint32_t drawn[4] = {n->caster.primitive.positions.id, n->caster.primitive.indices.id,
                                       (uint32_t)n->caster.primitive.index_count, (uint32_t)n->kind};
            n->print = print_of(1469598103934665603ULL, drawn, sizeof(drawn));
            n->print = print_of(n->print, n->caster.world->m, sizeof(n->caster.world->m));
            if (n->kind == CASTER_BLOB) n->print = print_of(n->print, &n->caster.alpha, sizeof(n->caster.alpha));
            n->print |= 1u; /* never 0 */
        }
        ordered = ordered && (near.count == 0 || near.casters[near.count - 1].alike <= n->alike);
        near.order[near.count] = near.count;
        near.count++;
    }
    if (!ordered) qsort(near.order, (size_t)near.count, sizeof(int), compare_casters);
}

/* What the light's fit draws, the same whatever order its casters are in; 0 where one of them may
 * change every frame: posed by a skin, cut out by a texture (which may be drawn into), or a mesh whose
 * vertices are. Also counts them. */
static uint64_t view_print(const wgf_mat4_t *view_proj, float planes[6][4], float blob_lift)
{
    uint64_t sum = print_of(print_of(1469598103934665603ULL, view_proj->m, sizeof(view_proj->m)), &blob_lift,
                            sizeof(blob_lift));
    bool still = true;
    int i;
    for (i = 0; i < near.mine_count; i++) {
        const near_t *n = &near.casters[near.mine[i]];
        if (outside(planes, n->caster.lo, n->caster.hi)) continue;
        sm.casters++;
        still = still && n->print != 0;
        sum += n->print;
    }
    return still ? sum | 1u : 0;
}

/* A view's draws, planned: the casters its planes reach, a draw for those alike. False without the memory. */
static bool plan_view(view_plan_t *view, float planes[6][4])
{
    const near_t *last = NULL;
    int i;
    view->first_draw = plan.draw_count;
    if (!reserve((void **)&plan.records, &plan.record_capacity, plan.record_count + near.mine_count, sizeof(float))) {
        return false;
    }
    for (i = 0; i < near.mine_count; i++) {
        const near_t *n = &near.casters[near.mine[i]];
        if (outside(planes, n->caster.lo, n->caster.hi)) continue;
        if (last == NULL || last->alike != n->alike) {
            caster_draw_t *draw;
            if (!reserve((void **)&plan.draws, &plan.draw_capacity, plan.draw_count + 1, sizeof(caster_draw_t))) {
                return false;
            }
            draw = &plan.draws[plan.draw_count++];
            draw->caster = near.mine[i];
            draw->first = plan.record_count;
            draw->count = 0;
            last = n;
        }
        plan.draws[plan.draw_count - 1].count++;
        plan.records[plan.record_count++] = (float)wgf_gfx_priv_layer3d_record(n->item);
    }
    view->draw_count = plan.draw_count - view->first_draw;
    return true;
}

/* One layer's views, `count` of them (a point light's six, or one), planned where they aren't what the
 * layer has already: a view whose casters all stand as they did, and is cast from the same place, is
 * retained. */
static void plan_layer(layer_plan_t *out, int layer, const wgf_gfx_priv_shadow_fit_t *fits, int count, int across,
                       float blob_lift)
{
    int v;
    out->layer = layer;
    out->view_count = count;
    out->across = across;
    out->blob_lift = blob_lift;
    out->stale = 0;
    for (v = 0; v < count; v++) {
        view_plan_t *view = &out->views[v];
        float planes[6][4];
        uint64_t print;
        frustum_planes(&fits[v].view_proj, planes);
        print = view_print(&fits[v].view_proj, planes, blob_lift);
        view->view_proj = fits[v].view_proj;
        view->draw_count = 0;
        view->stale = print == 0 || print != sm.prints[layer][v];
        if (view->stale && !plan_view(view, planes)) print = 0; /* without all of them: drawn again */
        sm.prints[layer][v] = print;
        out->stale += view->stale;
    }
    for (; v < WGF_GFX_PRIV_POINT_VIEWS; v++) sm.prints[layer][v] = 0;
}

/* The planned draws' records on the GPU: false where they aren't, or the instances they number aren't. */
static bool write_records(void)
{
    sg_write_buffer_desc write;
    sg_view instances;
    sg_sampler sampler;
    if (plan.record_count == 0 || !wgf_gfx_priv_layer3d_instances(&instances, &sampler)) return false;
    if (plan.record_capacity > sm.record_capacity) {
        sg_buffer_desc desc;
        if (sm.records.id != SG_INVALID_ID) sg_destroy_buffer(sm.records);
        memset(&desc, 0, sizeof(desc));
        desc.size = sizeof(float) * (size_t)plan.record_capacity;
        desc.usage.vertex_buffer = true;
        desc.usage.write_transient = true;
        desc.label = "wgf-shadow-records";
        sm.records = sg_make_buffer(&desc);
        sm.record_capacity = plan.record_capacity;
    }
    memset(&write, 0, sizeof(write));
    write.src.data.ptr = plan.records;
    write.src.data.size = sizeof(float) * (size_t)plan.record_count;
    write.dst.buffer = sm.records;
    sg_write_buffer_transient(&write);
    return true;
}

/* A view's draws into the open pass's viewport. */
static void draw_view(const view_plan_t *view, float blob_lift)
{
    sg_view instances, joints;
    sg_sampler instance_sampler, joint_sampler;
    const bool posed = wgf_gfx_priv_layer3d_joints(&joints, &joint_sampler);
    int i, applied = -1; /* the caster kind whose pipeline is applied */
    wgf_gfx_priv_layer3d_instances(&instances, &instance_sampler);
    for (i = view->first_draw; i < view->first_draw + view->draw_count; i++) {
        const caster_draw_t *draw = &plan.draws[i];
        const near_t *n = &near.casters[draw->caster];
        const int kind = n->kind;
        sg_bindings bindings;
        memset(&bindings, 0, sizeof(bindings));
        if (kind & CASTER_SKINNED) {
            if (!posed) continue; /* a caster is skinned only with them */
            bindings.views[VIEW_joint_tex] = joints;
            bindings.samplers[SMP_joint_smp] = joint_sampler;
        }
        if (kind & CASTER_TESTED) {
            bindings.views[VIEW_base_color_tex] = n->base_view;
            bindings.samplers[SMP_base_color_smp] = n->base_sampler;
        }
        if (kind != applied) {
            vs_depth_params_t vs;
            memset(&vs, 0, sizeof(vs));
            memcpy(vs.light_view_proj, view->view_proj.m, sizeof(vs.light_view_proj));
            vs.blob[1] = (float)sm.size;
            vs.blob[2] = blob_lift;
            sg_apply_pipeline(caster_pipeline(kind));
            sg_apply_uniforms(UB_vs_depth_params, &SG_RANGE(vs));
            applied = kind;
        }
        wgf_gfx_priv_mesh_bind(&bindings, &n->caster.primitive, caster_locations[kind]);
        if (!(kind & CASTER_TESTED) && n->caster.primitive.shadow_indices.id != SG_INVALID_ID) {
            bindings.index_buffer = n->caster.primitive.shadow_indices; /* each place drawn once: no texture read */
        }
        bindings.vertex_buffers[WGF_GFX_PRIV_MESH_BUFFERS] = sm.records;
        bindings.vertex_buffer_offsets[WGF_GFX_PRIV_MESH_BUFFERS] = draw->first * (int)sizeof(float);
        bindings.views[VIEW_instance_tex] = instances;
        bindings.samplers[SMP_instance_smp] = instance_sampler;
        sg_apply_bindings(&bindings);
        if (kind & CASTER_TESTED) {
            const float values[4] = {n->cutoff, 0.0f, 0.0f, 0.0f};
            sg_apply_uniforms(UB_fs_depth_params, &SG_RANGE(values));
        }
        sg_draw(0, n->caster.primitive.index_count, draw->count);
        sm.draw_calls++;
    }
}

/* One layer as planned. With no view to draw, a pass isn't opened; with some, theirs alone are cleared.
 * `written`: the draws' records are there. */
static void draw_layer(const layer_plan_t *layer, bool written)
{
    int v;
    if (layer->stale == 0) return;
    begin_layer(layer->layer, layer->stale == layer->view_count);
    for (v = 0; v < layer->view_count; v++) {
        if (!layer->views[v].stale) continue;
        if (layer->view_count > 1) {
            sg_apply_viewport(v % 3 * layer->across, v / 3 * layer->across, layer->across, layer->across, false);
        }
        if (layer->stale < layer->view_count) clear_view();
        if (written) draw_view(&layer->views[v], layer->blob_lift);
        else if (layer->views[v].draw_count > 0) sm.prints[layer->layer][v] = 0;
    }
    sg_end_pass();
}

/* Each of the job's lights' layer of the map: the one it had, where it had one, so that what the layer
 * has of it is retained as other lights start or stop casting; else a free one. */
static void assign_layers(const wgf_gfx_priv_shadow_frame_t *job, int layers[WGF_GFX_PRIV_MAX_SHADOW_LIGHTS])
{
    bool taken[WGF_GFX_PRIV_MAX_SHADOW_LIGHTS] = {false};
    int i, k;
    for (i = 0; i < job->light_count; i++) {
        layers[i] = -1;
        for (k = 0; k < sm.layers && layers[i] < 0; k++) {
            if (!taken[k] && sm.owners[k] == job->lights[i]->actor) layers[i] = k;
        }
        if (layers[i] >= 0) taken[layers[i]] = true;
    }
    for (i = 0; i < job->light_count; i++) {
        for (k = 0; k < sm.layers && layers[i] < 0; k++) {
            if (taken[k]) continue;
            layers[i] = k;
            taken[k] = true;
            sm.owners[k] = job->lights[i]->actor;
        }
    }
}

/* The part's flush, before the frame's pass: the layer draw with casting lights, each
 * light's caster drawn into its layer, and how to read them passed to its shading. */
static void flush(void)
{
    wgf_gfx_priv_shadow_frame_t job;
    bool coarse = true;
    int layers[WGF_GFX_PRIV_MAX_SHADOW_LIGHTS], size = 0, i;
    sm.draw_calls = sm.casters = 0;
    plan.draw_count = plan.record_count = 0;
    sm.last_layers = 0;
    if (!wgf_gfx_priv_layer3d_shadow_frame(&job)) {
        sm.last_draw_calls = sm.last_casters = 0;
        return;
    }
    for (i = 0; i < job.light_count; i++) { /* the layers share one size: the largest requested */
        if (job.lights[i]->shadow_map_size > size) size = job.lights[i]->shadow_map_size;
        if (job.lights[i]->type != WGF_LIGHT_TYPE_DIRECTIONAL) coarse = false;
    }
    if (!ensure_map(size, job.light_count, coarse)) {
        sm.last_draw_calls = sm.last_casters = 0;
        return;
    }
    assign_layers(&job, layers);
    look_up_casters(&job);
    for (i = 0; i < job.light_count; i++) {
        const wgf_gfx_priv_layer3d_light_t *light = job.lights[i];
        const bool point = light->type == WGF_LIGHT_TYPE_POINT;
        wgf_gfx_priv_shadow_fit_t fit;
        wgf_gfx_priv_shadow_slot_t *slot = &job.binding->slots[i];
        casters_near(light);
        if (point) {
            const float reach = wgf_gfx_priv_shadow_reach(light);
            const int across = wgf_gfx_priv_point_view_size(size);
            wgf_gfx_priv_shadow_fit_t fits[WGF_GFX_PRIV_POINT_VIEWS];
            int view;
            for (view = 0; view < WGF_GFX_PRIV_POINT_VIEWS; view++) {
                fits[view] = wgf_gfx_priv_shadow_fit_point(light->position, view, reach, reach * 0.01f, across);
            }
            fit = fits[0];
            plan_layer(&plan.layers[i], layers[i], fits, WGF_GFX_PRIV_POINT_VIEWS, across,
                       blob_lift_of(light, fit.texel_world));
        } else {
            fit = fit_light(light, &job.camera, size);
            plan_layer(&plan.layers[i], layers[i], &fit, 1, size, blob_lift_of(light, fit.texel_world));
        }
        slot->view_proj = fit.view_proj;
        slot->point = point;
        if (point) { /* the shader picks the view, and works out its place */
            slot->view_proj = wgf_mat4_from_trs(wgf_vec3_scale(light->position, -1.0f), wgf_quat_identity(),
                                                wgf_vec3_make(1.0f, 1.0f, 1.0f));
        }
        slot->layer = layers[i];
        slot->bias_constant = light->shadow_bias_constant;
        slot->bias_slope = light->shadow_bias_slope;
        /* the bias is given in texels, which is what acne is made of; the shader works in
           the map's depth units, so carry the conversion with it */
        slot->bias_scale = fit.depth_range > 0.0f ? fit.texel_world / fit.depth_range : 0.0f;
        if (point) slot->bias_scale = (float)wgf_gfx_priv_point_view_size(size) / (float)size;
        slot->texel_world = fit.texel_world;
        slot->strength = light->shadow_strength;
        slot->filter = light->shadow_filter;
        slot->tint[0] = light->shadow_tint.x;
        slot->tint[1] = light->shadow_tint.y;
        slot->tint[2] = light->shadow_tint.z;
        slot->perspective = fit.perspective;
        slot->near_z = fit.near_z;
        slot->far_z = fit.far_z;
    }
    {
        const bool written = write_records();
        for (i = 0; i < job.light_count; i++) draw_layer(&plan.layers[i], written);
    }
    job.binding->map = sm.map_view;
    job.binding->sampler = sm.sampler;
    job.binding->flipped = sg_query_features().origin_top_left;
    job.binding->texel = 1.0f / (float)size;
    job.binding->count = job.light_count;
    job.binding->valid = true;
    sm.last_draw_calls = sm.draw_calls;
    sm.last_casters = sm.casters;
    sm.last_layers = job.light_count;
}

int wgf_gfx_priv_shadow_get_draw_calls(void)
{
    return sm.last_draw_calls;
}

int wgf_gfx_priv_shadow_get_casters(void)
{
    return sm.last_casters;
}

int wgf_gfx_priv_shadow_get_layers(void)
{
    return sm.last_layers;
}

static void stop(void)
{
    int i;
    for (i = 0; i < CASTER_KINDS; i++) {
        if (sm.pipelines[i].id == SG_INVALID_ID) continue;
        sg_destroy_pipeline(sm.pipelines[i]);
        sg_destroy_shader(sm.shaders[i]);
    }
    if (sm.clear_pipeline.id != SG_INVALID_ID) {
        sg_destroy_pipeline(sm.clear_pipeline);
        sg_destroy_shader(sm.clear_shader);
    }
    if (sm.records.id != SG_INVALID_ID) sg_destroy_buffer(sm.records);
    if (sm.sampler.id != SG_INVALID_ID) sg_destroy_sampler(sm.sampler);
    free_map();
    free(near.casters);
    free(near.order);
    memset(&near, 0, sizeof(near));
    free(plan.draws);
    free(plan.records);
    memset(&plan, 0, sizeof(plan));
    memset(&sm, 0, sizeof(sm));
}

/* The GPU's context restored: a map whose texture was made here, gone with the context it was in
 * (so not freed: its number may be another's now), is made again as a light next casts. */
static void restore(void)
{
    memset(sm.prints, 0, sizeof(sm.prints)); /* and what the others had in them is gone too */
    if (sm.own_texture == 0) return;
    sm.own_texture = 0;
    free_map();
}

static wgf_core_priv_part_t part = {.name = "shadows",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_SHADOWS,
                                    .flush = flush,
                                    .restore = restore,
                                    .stop = stop};

void wgf_gfx_priv_shadow_install(void)
{
    wgf_core_priv_part_install(&part);
}
