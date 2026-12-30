#include "wgf_model.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "material/wgf_gfx_material_priv.h"
#include "mesh/wgf_gfx_mesh_priv.h"
#include "mesh/wgf_gfx_mesh_record_priv.h"
#include "actor/wgf_gfx_actor_priv.h"
#include "layer/wgf_gfx_model_priv.h"
#include "wgf_actor.h"
#include "wgf_resource.h"
#include "wgf_core_handle_priv.h"
#include "wgf_log.h"
#include "wgf_core_resource_priv.h"
#include "wgf_gfx_create_priv.h"

/* Models: actors showing a mesh, retaining references to it and to their own materials,
 * libwgt's. A model of a file's mesh (wgf_mesh_create) is the file's root, its tree made by
 * the file part (wgf_gfx_model_file.c), reached through its hooks, set as glTF is enabled
 * (wgf_app_enable_gltf): an application that doesn't enable it doesn't link any of it. */

static const wgf_gfx_priv_model_file_t *file_part; /* glTF's, once enabled */

void wgf_gfx_priv_model_set_file(const wgf_gfx_priv_model_file_t *part)
{
    file_part = part;
}

bool wgf_gfx_priv_model_has_file(void)
{
    return file_part != NULL;
}

bool wgf_gfx_priv_model_placeholder(wgf_mesh_t *mesh, wgf_material_t *material)
{
    return file_part != NULL && file_part->placeholder(mesh, material);
}

wgf_mat4_t wgf_gfx_priv_model_joint_matrix(const wgf_gfx_priv_model_tree_t *tree, const wgf_gfx_priv_mesh_skin_t *skin,
                                           int joint, const wgf_mat4_t *to_root)
{
    const int node = skin->joints[joint];
    const wgf_actor_t actor = node >= 0 && node < tree->node_count ? tree->nodes[node] : 0;
    const wgf_gfx_priv_actor_t *actor_ptr = actor != 0 ? wgf_gfx_priv_actor_of_silently(actor) : NULL;
    if (actor_ptr == NULL) return wgf_mat4_identity();
    return wgf_mat4_mul(wgf_mat4_mul(*to_root, actor_ptr->world_dirty ? wgf_gfx_priv_actor_get_world_matrix(actor)
                                                                      : actor_ptr->world),
                        skin->inverse_bind[joint]);
}

static wgf_gfx_priv_actor_t *model_of_at(wgf_actor_t model, const char *caller)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(model, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_MODEL ? actor_ptr : NULL;
}
#define model_of(...) model_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

static bool is_material(wgf_material_t material)
{
    return wgf_gfx_priv_material_get(material) != NULL;
}

static void (*animation_free)(struct wgf_gfx_priv_animation_t *animation); /* the animation part's */
static const wgf_mat4_t *(*space_hook)(wgf_actor_t root, int *count); /* the animation part's too */

void wgf_gfx_priv_model_set_space_hook(const wgf_mat4_t *(*space)(wgf_actor_t root, int *count))
{
    space_hook = space;
}

const wgf_mat4_t *wgf_gfx_priv_model_space(wgf_actor_t root, int *count)
{
    return space_hook != NULL ? space_hook(root, count) : NULL;
}

void wgf_gfx_priv_model_set_animation_free(void (*free_animation)(struct wgf_gfx_priv_animation_t *animation))
{
    animation_free = free_animation;
}

void wgf_gfx_priv_model_tree_free(wgf_gfx_priv_model_tree_t *tree)
{
    if (tree == NULL) return;
    free(tree->nodes);
    free(tree->joint_serial);
    free(tree->joint_base);
    free(tree->skin_lo);
    free(tree->skin_hi);
    free(tree);
}

/* A model released: its mesh, its own materials, and a file root's tree and player. */
static void model_free(wgf_actor_t model, wgf_gfx_priv_actor_t *actor_ptr)
{
    int slot;
    if (actor_ptr->as.model.file_root && file_part != NULL) file_part->forget(model);
    wgf_gfx_priv_model_tree_free(actor_ptr->as.model.tree);
    free(actor_ptr->as.model.outline);
    actor_ptr->as.model.outline = NULL;
    actor_ptr->as.model.tree = NULL;
    if (actor_ptr->as.model.animation != NULL && animation_free != NULL) animation_free(actor_ptr->as.model.animation);
    actor_ptr->as.model.animation = NULL;
    wgf_core_priv_resource_release(actor_ptr->as.model.mesh); /* 0 is passed over */
    wgf_core_priv_resource_release(actor_ptr->as.model.shadow_mesh);
    if (actor_ptr->as.model.materials != NULL) {
        for (slot = 0; slot < WGF_GFX_PRIV_MODEL_MATERIAL_SLOTS; slot++) {
            wgf_core_priv_resource_release(actor_ptr->as.model.materials[slot]);
        }
        free(actor_ptr->as.model.materials);
    }
    actor_ptr->as.model.mesh = actor_ptr->as.model.shadow_mesh = 0;
    actor_ptr->as.model.materials = NULL;
}

static const wgf_gfx_priv_actor_kind_t actor_kind = {model_free, NULL, NULL, NULL, NULL, NULL, NULL};

wgf_actor_t wgf_model_create(wgf_mesh_t mesh)
{
    wgf_actor_t model;
    wgf_gfx_priv_actor_t *actor_ptr;
    if (mesh != 0 && WGF_CORE_PRIV_HANDLE_KIND(mesh) != WGF_CORE_PRIV_HANDLE_KIND_MESH) return 0;
    model = wgf_gfx_priv_actor_create(WGF_ACTOR_KIND_MODEL);
    actor_ptr = wgf_gfx_priv_actor_of(model);
    if (actor_ptr == NULL) return 0;
    wgf_gfx_priv_actor_set_kind(WGF_ACTOR_KIND_MODEL, &actor_kind);
    actor_ptr->as.model.tint = 0xFFFFFFFFu;
    actor_ptr->as.model.mask_tint = 0xFFFFFFFFu;
    actor_ptr->as.model.blob_strength = 0.6f;
    if (mesh != 0 && !wgf_model_set_mesh(model, mesh)) {
        wgf_actor_destroy(model, WGF_ACTOR_DESTROY_CHILDREN);
        return 0;
    }
    return model;
}

static wgf_actor_t create_empty(void)
{
    return wgf_model_create(0);
}

/* The generated mesh `shape` names, made with `params` as its create call accepts them. */
static bool set_shape(wgf_actor_t model, const char *shape, const float *params, int count)
{
    wgf_mesh_t mesh = 0;
    bool done;
    if (count >= 3 && strcmp(shape, "plane") == 0) {
        mesh = wgf_gfx_priv_mesh_create_plane(params[0], params[1], (int)params[2]);
    } else if (count >= 3 && strcmp(shape, "cube") == 0) {
        mesh = wgf_gfx_priv_mesh_create_cube(params[0], params[1], params[2]);
    } else if (count >= 3 && strcmp(shape, "sphere") == 0) {
        mesh = wgf_gfx_priv_mesh_create_sphere(params[0], (int)params[1], (int)params[2]);
    } else if (count >= 3 && strcmp(shape, "cylinder") == 0) {
        mesh = wgf_gfx_priv_mesh_create_cylinder(params[0], params[1], (int)params[2]);
    } else if (count >= 3 && strcmp(shape, "cone") == 0) {
        mesh = wgf_gfx_priv_mesh_create_cone(params[0], params[1], (int)params[2]);
    } else if (count >= 4 && strcmp(shape, "capsule") == 0) {
        mesh = wgf_gfx_priv_mesh_create_capsule(params[0], params[1], (int)params[2], (int)params[3]);
    } else if (count >= 4 && strcmp(shape, "torus") == 0) {
        mesh = wgf_gfx_priv_mesh_create_torus(params[0], params[1], (int)params[2], (int)params[3]);
    } else {
        return false;
    }
    done = wgf_model_set_mesh(model, mesh);
    if (mesh != 0) wgf_core_priv_resource_release(mesh); /* the model retains its own */
    return done && mesh != 0;
}

static const char *describe(wgf_actor_t model, float params[4], int *count)
{
    return wgf_gfx_priv_mesh_describe(wgf_model_get_mesh(model), params, count);
}

static bool set_path(wgf_actor_t model, const char *path)
{
    wgf_mesh_t mesh;
    if (file_part == NULL) {
        wgf_log_error("wgf_scene: model path=%s: glTF files aren't enabled (wgf_app_enable_gltf)", path);
        return false;
    }
    mesh = file_part->create(path);
    const bool done = mesh != 0 && wgf_model_set_mesh(model, mesh);
    if (mesh != 0) wgf_core_priv_resource_release(mesh); /* the model retains its own */
    return done;
}

static const char *get_path(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    if (actor_ptr == NULL || !actor_ptr->as.model.file_root) return NULL;
    return wgf_resource_get_path(actor_ptr->as.model.mesh);
}

/* A scene file's cast_shadows= and receive_shadows=: the model's own flags, which the shadow
   part reads, written here so a scene file names them without linking it */
static void set_shadows(wgf_actor_t model, bool cast, bool on)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    if (actor_ptr == NULL) return;
    if (cast) actor_ptr->as.model.shadow_off = !on;
    else actor_ptr->as.model.receive_off = !on;
}

static bool get_shadows(wgf_actor_t model, bool cast)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL && !(cast ? actor_ptr->as.model.shadow_off : actor_ptr->as.model.receive_off);
}

static bool set_surface(wgf_actor_t model, bool metallic, float value)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    const wgf_mesh_t mesh = actor_ptr != NULL ? actor_ptr->as.model.mesh : 0;
    const int count = wgf_mesh_get_material_count(mesh);
    bool done = count > 0;
    int slot;
    if (actor_ptr == NULL || actor_ptr->as.model.file_root) return false;
    for (slot = 0; slot < count && slot < WGF_GFX_PRIV_MODEL_MATERIAL_SLOTS; slot++) {
        wgf_material_t own;
        actor_ptr = model_of(model); /* resolved again: a material set may have moved the pool */
        own = actor_ptr->as.model.materials != NULL ? actor_ptr->as.model.materials[slot] : 0;
        if (own == 0) {
            own = wgf_gfx_priv_material_copy(wgf_mesh_get_material(mesh, slot));
            if (own == 0) {
                done = false; /* a custom material: its numbers are its shader's */
                continue;
            }
            wgf_model_set_material(model, slot, own);
            wgf_core_priv_resource_release(own); /* the model retains its own */
        }
        if (!wgf_material_set_float(own, metallic ? "metallic" : "roughness", value)) done = false;
    }
    return done;
}

static bool get_surface(wgf_actor_t model, float *roughness, float *metallic)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    const wgf_gfx_priv_material_t *own;
    if (actor_ptr == NULL || actor_ptr->as.model.materials == NULL) return false;
    own = wgf_gfx_priv_material_get(actor_ptr->as.model.materials[0]);
    if (own == NULL || own->custom != NULL) return false;
    *roughness = own->roughness;
    *metallic = own->metallic;
    return true;
}

static bool set_placeholder(wgf_actor_t model)
{
    const float size[3] = {1, 1, 1};
    wgf_mesh_t mesh = 0;
    wgf_material_t material = 0;
    if (wgf_gfx_priv_model_placeholder(&mesh, &material)) {
        return wgf_model_set_mesh(model, mesh) && wgf_model_set_material(model, -1, material);
    }
    return set_shape(model, "cube", size, 3) && wgf_model_set_tint(model, WGF_COLOR_MAGENTA);
}

static const wgf_gfx_priv_model_hooks_t hooks = {create_empty, set_shape,          describe, wgf_model_set_tint,
                                                  wgf_model_get_tint, set_path, get_path, set_shadows,
                                                  get_shadows,  set_surface, get_surface, set_placeholder};

void wgf_gfx_priv_model_install(void)
{
    wgf_gfx_priv_set_model_hooks(&hooks);
}

bool wgf_model_set_mesh(wgf_actor_t model, wgf_mesh_t mesh)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    const wgf_gfx_priv_mesh_record_t *record = wgf_gfx_priv_mesh_record(mesh);
    const bool file = record != NULL && record->from_file;
    if (actor_ptr == NULL || actor_ptr->as.model.file_root || actor_ptr->from_file) {
        return false; /* a file's root, or one of its nodes: its tree is the file's */
    }
    if (file && (file_part == NULL || wgf_actor_get_child_count(model) > 0)) return false; /* under no other actors */
    if (mesh != 0 && !wgf_gfx_priv_mesh_retain(mesh)) return false;
    if (file && !file_part->add(model)) {
        wgf_core_priv_resource_release(mesh);
        return false;
    }
    wgf_core_priv_resource_release(actor_ptr->as.model.mesh);
    actor_ptr->as.model.mesh = mesh;
    actor_ptr->as.model.shadow_fit = 0; /* its shadow mesh's joints are to be compared with this one's */
    if (file) {
        actor_ptr->as.model.file_root = true;
        if (wgf_resource_get_status(mesh) == WGF_RESOURCE_STATUS_READY) file_part->build(model, mesh);
    }
    return true;
}

wgf_mesh_t wgf_model_get_mesh(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL ? actor_ptr->as.model.mesh : 0;
}

bool wgf_model_set_tint(wgf_actor_t model, wgf_color_t color)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.model.tint = color;
    return true;
}

bool wgf_model_set_instance_value(wgf_actor_t model, float value)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    if (actor_ptr == NULL || !isfinite(value)) return false;
    actor_ptr->as.model.instance_value = value;
    return true;
}

float wgf_model_get_instance_value(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL ? actor_ptr->as.model.instance_value : 0.0f;
}

bool wgf_model_set_mask_tint(wgf_actor_t model, wgf_color_t color)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.model.mask_tint = color;
    return true;
}

wgf_color_t wgf_model_get_mask_tint(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL ? actor_ptr->as.model.mask_tint : 0;
}

/* Two colors multiplied, a channel at a time. */
static wgf_color_t multiplied(wgf_color_t a, wgf_color_t b)
{
    wgf_color_t out = 0;
    int shift;
    for (shift = 0; shift < 32; shift += 8) {
        const unsigned x = (a >> shift) & 0xFFu, y = (b >> shift) & 0xFFu;
        out |= (wgf_color_t)((x * y + 127u) / 255u) << shift;
    }
    return out;
}

wgf_color_t wgf_gfx_priv_model_mask_tint(const wgf_gfx_priv_actor_t *actor_ptr)
{
    const wgf_gfx_priv_actor_t *root_ptr = actor_ptr->from_file ? wgf_gfx_priv_actor_raw(actor_ptr->file_root) : NULL;
    if (root_ptr == NULL || root_ptr->type != WGF_ACTOR_KIND_MODEL || !root_ptr->as.model.file_root) {
        return actor_ptr->as.model.mask_tint;
    }
    return multiplied(actor_ptr->as.model.mask_tint, root_ptr->as.model.mask_tint);
}

bool wgf_gfx_priv_model_file_shown(const wgf_gfx_priv_actor_t *actor_ptr, wgf_color_t *tint, float *value)
{
    const wgf_gfx_priv_actor_t *root_ptr;
    if (!actor_ptr->from_file) return true;
    root_ptr = wgf_gfx_priv_actor_raw(actor_ptr->file_root); /* its root alone: the nodes between don't tint it */
    if (root_ptr == NULL || root_ptr->type != WGF_ACTOR_KIND_MODEL || !root_ptr->as.model.file_root) return true;
    if (!root_ptr->visible) return false;
    *tint = multiplied(*tint, root_ptr->as.model.tint);
    if (value != NULL) *value += root_ptr->as.model.instance_value; /* the root's, for its whole file */
    return true;
}

wgf_color_t wgf_model_get_tint(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL ? actor_ptr->as.model.tint : 0;
}

bool wgf_model_set_material(wgf_actor_t model, int slot, wgf_material_t material)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    int first, last, s;
    if (actor_ptr == NULL || slot < -1 || slot >= WGF_GFX_PRIV_MODEL_MATERIAL_SLOTS) return false;
    if (material != 0 && !is_material(material)) return false;
    if (actor_ptr->as.model.materials == NULL) {
        if (material == 0) return true; /* nothing of its own to go back from */
        actor_ptr->as.model.materials =
            (wgf_material_t *)calloc(WGF_GFX_PRIV_MODEL_MATERIAL_SLOTS, sizeof(wgf_material_t));
        if (actor_ptr->as.model.materials == NULL) {
            wgf_log_error("wgf_model_set_material: out of memory");
            return false;
        }
    }
    first = slot < 0 ? 0 : slot;
    last = slot < 0 ? WGF_GFX_PRIV_MODEL_MATERIAL_SLOTS - 1 : slot;
    for (s = first; s <= last; s++) {
        wgf_material_t *held = &actor_ptr->as.model.materials[s];
        if (*held == material) continue;
        if (material != 0) wgf_core_priv_resource_retain(material);
        if (*held != 0) wgf_core_priv_resource_release(*held);
        *held = material;
    }
    return true;
}

wgf_material_t wgf_model_get_material(wgf_actor_t model, int slot)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    if (actor_ptr == NULL || slot < 0 || slot >= WGF_GFX_PRIV_MODEL_MATERIAL_SLOTS) return 0;
    if (actor_ptr->as.model.materials != NULL && actor_ptr->as.model.materials[slot] != 0) {
        return actor_ptr->as.model.materials[slot];
    }
    return wgf_mesh_get_material(actor_ptr->as.model.mesh, slot);
}

/* ---- bounds -------------------------------------------------------------------- */

wgf_vec3_t wgf_mesh_get_bounds_min(wgf_mesh_t mesh)
{
    wgf_vec3_t lo, hi;
    return wgf_gfx_priv_mesh_get_bounds(mesh, &lo, &hi) ? lo : wgf_vec3_make(0.0f, 0.0f, 0.0f);
}

wgf_vec3_t wgf_mesh_get_bounds_max(wgf_mesh_t mesh)
{
    wgf_vec3_t lo, hi;
    return wgf_gfx_priv_mesh_get_bounds(mesh, &lo, &hi) ? hi : wgf_vec3_make(0.0f, 0.0f, 0.0f);
}

/* The box around the models at and under `actor` grown into lo, hi; whether any. */
static bool grow_bounds(wgf_actor_t actor, wgf_vec3_t *lo, wgf_vec3_t *hi, bool any, int depth)
{
    int i, n;
    wgf_vec3_t a, b;
    if (depth > 256) return any;
    if (wgf_actor_get_kind(actor) == WGF_ACTOR_KIND_MODEL &&
        wgf_gfx_priv_mesh_get_bounds(wgf_model_get_mesh(actor), &a, &b)) {
        const wgf_mat4_t world = wgf_gfx_priv_actor_get_world_matrix(actor);
        int c;
        for (c = 0; c < 8; c++) {
            const wgf_vec3_t corner = wgf_mat4_transform_point(
                world, wgf_vec3_make(c & 1 ? b.x : a.x, c & 2 ? b.y : a.y, c & 4 ? b.z : a.z));
            *lo = any ? wgf_vec3_min(*lo, corner) : corner;
            *hi = any ? wgf_vec3_max(*hi, corner) : corner;
            any = true;
        }
    }
    n = wgf_actor_get_child_count(actor);
    for (i = 0; i < n; i++) any = grow_bounds(wgf_actor_get_child(actor, i), lo, hi, any, depth + 1);
    return any;
}

wgf_vec3_t wgf_model_get_bounds_min(wgf_actor_t actor)
{
    wgf_vec3_t lo = wgf_vec3_make(0.0f, 0.0f, 0.0f), hi = lo;
    return grow_bounds(actor, &lo, &hi, false, 0) ? lo : wgf_vec3_make(0.0f, 0.0f, 0.0f);
}

wgf_vec3_t wgf_model_get_bounds_max(wgf_actor_t actor)
{
    wgf_vec3_t lo = wgf_vec3_make(0.0f, 0.0f, 0.0f), hi = lo;
    return grow_bounds(actor, &lo, &hi, false, 0) ? hi : wgf_vec3_make(0.0f, 0.0f, 0.0f);
}
