#include "wgf_model.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "mesh/wgf_gfx_mesh_priv.h"
#include "mesh/wgf_gfx_mesh_record_priv.h"
#include "layer/wgf_gfx_model_priv.h"
#include "texture/wgf_gfx_texture_priv.h"
#include "wgf_actor.h"
#include "wgf_handle.h"
#include "wgf_light.h"
#include "wgf_log.h"
#include "wgf_resource.h"
#include "wgf_core_resource_priv.h"
#include "wgf_gfx_create_priv.h"

/* A glTF file's models (libwgt's build_tree, its nodes made actors): a model of a file's
 * mesh is the file's root, and once the mesh is READY its node tree is made actors under it,
 * each named and placed as in the file: a model of the node's part of the mesh, a plain
 * actor for a node with none, and a light under a node that carries one. Every root is stored
 * on a list (the loader's mesh_done goes through it), so a root made while its mesh loads
 * receives its tree when it loads, and a mesh loaded again (wgf_asset_reload) has its roots'
 * trees made again in place: each node's actor retained, found by its path, moved and given its
 * new mesh, so the game's handles, components, and children on it stay; a node the file no
 * longer has goes with its actor; a new one is made. And what a model of a FAILED mesh
 * draws, since only a file's mesh can fail. Linked with glTF's file alone, which installs
 * it (wgf_gfx_priv_model_file_install). */

/* Every file root, its mesh pending, READY, or FAILED. */
static wgf_actor_t *roots;
static int root_count, root_capacity;

static void forget(wgf_actor_t root)
{
    int i;
    for (i = 0; i < root_count; i++) {
        if (roots[i] == root) roots[i] = roots[--root_count];
    }
}

/* `root` retained, its tree made as its mesh loads; false out of memory. */
static bool add(wgf_actor_t root)
{
    int i;
    for (i = 0; i < root_count; i++) {
        if (roots[i] == root) return true;
    }
    if (root_count == root_capacity) {
        const int capacity = root_capacity > 0 ? root_capacity * 2 : 16;
        wgf_actor_t *grown = (wgf_actor_t *)realloc(roots, sizeof(wgf_actor_t) * (size_t)capacity);
        if (grown == NULL) return false;
        roots = grown;
        root_capacity = capacity;
    }
    roots[root_count++] = root;
    return true;
}

/* An sRGB channel (0..1) from linear light: a file light's color as a light's. */
static unsigned char to_srgb(float c)
{
    const float s = c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1.0f / 2.4f) - 0.055f;
    return (unsigned char)(s <= 0.0f ? 0 : (s >= 1.0f ? 255 : (int)(s * 255.0f + 0.5f)));
}

/* The light file light `light` is, under `parent`. */
static wgf_actor_t make_light(const wgf_gfx_priv_mesh_light_t *light, wgf_actor_t parent)
{
    const wgf_actor_t actor = wgf_light_create((wgf_light_type_t)light->type);
    if (actor == 0) return 0;
    wgf_light_set_color(actor, wgf_color_make(to_srgb(light->color[0]), to_srgb(light->color[1]),
                                              to_srgb(light->color[2]), 255));
    wgf_light_set_intensity(actor, light->intensity);
    if (light->range > 0.0f) wgf_light_set_range(actor, light->range);
    if (light->type == WGF_LIGHT_TYPE_SPOT) wgf_light_set_spot_cone(actor, light->inner, light->outer);
    wgf_gfx_priv_actor_of(actor)->from_file = true;
    wgf_gfx_priv_actor_of(actor)->file_root = wgf_gfx_priv_actor_of(parent)->file_root;
    wgf_actor_set_parent(actor, parent);
    return actor;
}

static bool among(const wgf_actor_t *list, int count, wgf_actor_t actor)
{
    int i;
    for (i = 0; i < count; i++) {
        if (list[i] == actor) return true;
    }
    return false;
}

/* The file's actor named `name` directly under `parent`, not yet taken by this build; 0 for
 * none (an unnamed node is never found: it is made again). */
static wgf_actor_t find_kept(wgf_actor_t parent, const char *name, const wgf_actor_t *taken, int taken_count)
{
    int i;
    if (name[0] == '\0') return 0;
    for (i = 0; i < wgf_actor_get_child_count(parent); i++) {
        const wgf_actor_t child = wgf_actor_get_child(parent, i);
        const wgf_gfx_priv_actor_t *child_ptr = wgf_gfx_priv_actor_of(child);
        if (child_ptr != NULL && child_ptr->from_file && child_ptr->type != WGF_ACTOR_KIND_LIGHT &&
            strcmp(wgf_actor_get_name(child), name) == 0 && !among(taken, taken_count, child)) {
            return child;
        }
    }
    return 0;
}

/* The file's actors under `actor` that this build didn't take, destroyed, with what is
 * under them; the ones it took gone through for theirs. */
static void drop_untaken(wgf_actor_t actor, const wgf_actor_t *taken, int taken_count, int depth)
{
    int i = 0;
    while (depth < 64 && i < wgf_actor_get_child_count(actor)) {
        const wgf_actor_t child = wgf_actor_get_child(actor, i);
        const wgf_gfx_priv_actor_t *child_ptr = wgf_gfx_priv_actor_of(child);
        if (child_ptr != NULL && child_ptr->from_file && !among(taken, taken_count, child)) {
            wgf_actor_destroy(child, WGF_ACTOR_DESTROY_CHILDREN); /* leaves the list: the same index next */
            continue;
        }
        if (child_ptr != NULL && child_ptr->from_file) drop_untaken(child, taken, taken_count, depth + 1);
        i++;
    }
}

/* Whether `actor`, under a file's root, is barren: a file's node of no kind of its own (not a
 * model or a light) with only barren nodes under it; a game's actor isn't. Each file's node
 * under it is marked, and `driven` set where a game's actor is under a file's node. */
static bool mark_barren(wgf_actor_t actor, bool *driven, int depth)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_raw(actor);
    const wgf_actor_t *children;
    int i, count;
    bool barren;
    if (actor_ptr == NULL) return true;
    if (!actor_ptr->from_file) return false;
    barren = actor_ptr->type == WGF_ACTOR_KIND_PLAIN;
    children = wgf_gfx_priv_actor_children_of(actor_ptr, &count);
    for (i = 0; i < count && depth < 64; i++) {
        const wgf_gfx_priv_actor_t *child_ptr = children[i] != 0 ? wgf_gfx_priv_actor_raw(children[i]) : NULL;
        if (child_ptr != NULL && !child_ptr->from_file) *driven = true;
        if (children[i] != 0 && !mark_barren(children[i], driven, depth + 1)) barren = false;
    }
    actor_ptr = wgf_gfx_priv_actor_raw(actor);
    actor_ptr->barren = barren;
    return barren;
}

/* A tree for `node_count` nodes and `skin_count` skins, its joints not placed in a frame yet;
 * NULL out of memory. */
static wgf_gfx_priv_model_tree_t *make_tree(int node_count, int skin_count)
{
    wgf_gfx_priv_model_tree_t *tree = (wgf_gfx_priv_model_tree_t *)calloc(1, sizeof(wgf_gfx_priv_model_tree_t));
    int s;
    if (tree == NULL) return NULL;
    tree->nodes = (wgf_actor_t *)calloc((size_t)node_count + 1, sizeof(wgf_actor_t));
    tree->joint_serial = (unsigned *)calloc((size_t)skin_count + 1, sizeof(unsigned));
    tree->joint_base = (int *)calloc((size_t)skin_count + 1, sizeof(int));
    tree->skin_lo = (wgf_vec3_t *)calloc((size_t)skin_count + 1, sizeof(wgf_vec3_t));
    tree->skin_hi = (wgf_vec3_t *)calloc((size_t)skin_count + 1, sizeof(wgf_vec3_t));
    if (tree->nodes == NULL || tree->joint_serial == NULL || tree->joint_base == NULL || tree->skin_lo == NULL ||
        tree->skin_hi == NULL) {
        wgf_gfx_priv_model_tree_free(tree);
        return NULL;
    }
    tree->node_count = node_count;
    tree->skin_count = skin_count;
    for (s = 0; s < skin_count; s++) tree->joint_base[s] = -1;
    return tree;
}

/* `root`'s tree, made from its file's mesh's nodes, each under its parent's actor: the
 * actor already there for a node retained (found by its name under its parent's, of the kind
 * the node creates), placed and given its mesh again, and its lights made again. The actors
 * are retained by the root, a node at a time (what an animation moves and a skin's joints are),
 * and a node showing a skinned mesh is placed by its root's skin. */
static void build(wgf_actor_t root, wgf_mesh_t mesh)
{
    const wgf_gfx_priv_mesh_record_t *record = wgf_gfx_priv_mesh_record(mesh);
    wgf_gfx_priv_model_tree_t *tree;
    wgf_gfx_priv_actor_t *root_ptr;
    wgf_actor_t *built, *taken;
    int i, taken_count = 0;
    if (record == NULL) return;
    wgf_gfx_priv_actor_set_file_quiet(true); /* its actors placed by the file, not by a game */
    built = (wgf_actor_t *)calloc((size_t)record->node_count + 1, sizeof(wgf_actor_t));
    taken = (wgf_actor_t *)calloc(2 * (size_t)record->node_count + 1, sizeof(wgf_actor_t));
    if (built == NULL || taken == NULL) {
        free(built);
        free(taken);
        wgf_log_error("wgf_model: out of memory creating a file's tree");
        wgf_gfx_priv_actor_set_file_quiet(false);
        return;
    }
    for (i = 0; i < record->node_count; i++) {
        const wgf_gfx_priv_mesh_node_t *node = &record->nodes[i];
        const wgf_actor_t parent = node->parent >= 0 ? built[node->parent] : root;
        const bool shows = node->mesh >= 0 && node->mesh < record->part_count && record->parts[node->mesh] != 0;
        const wgf_actor_kind_t kind = shows ? WGF_ACTOR_KIND_MODEL : WGF_ACTOR_KIND_PLAIN;
        wgf_actor_t actor;
        wgf_gfx_priv_actor_t *actor_ptr;
        int c;
        if (parent == 0) continue; /* its parent couldn't be made */
        actor = find_kept(parent, node->name, taken, taken_count);
        if (actor != 0 && wgf_actor_get_kind(actor) != kind) actor = 0; /* it became another kind: made anew */
        if (actor == 0) {
            actor = shows ? wgf_model_create(0) : wgf_actor_create();
            actor_ptr = wgf_gfx_priv_actor_of(actor);
            if (actor_ptr == NULL) continue;
            actor_ptr->from_file = true;
            actor_ptr->file_root = root;
            if (node->name[0] != '\0') wgf_actor_set_name(actor, node->name);
            wgf_actor_set_parent(actor, parent);
        }
        actor_ptr = wgf_gfx_priv_actor_of(actor);
        if (shows && actor_ptr->as.model.mesh != record->parts[node->mesh] &&
            wgf_gfx_priv_mesh_retain(record->parts[node->mesh])) {
            if (actor_ptr->as.model.mesh != 0) wgf_core_priv_resource_release(actor_ptr->as.model.mesh);
            actor_ptr->as.model.mesh = record->parts[node->mesh]; /* the nodes showing one mesh share it */
        }
        actor_ptr->position = node->position;
        actor_ptr->rotation = node->rotation;
        actor_ptr->scale = node->scale;
        if (shows) {
            const bool skinned = node->skin >= 0 && node->skin < record->skin_count;
            actor_ptr->as.model.skin_root = skinned ? root : 0;
            actor_ptr->as.model.skin = skinned ? node->skin : 0;
        }
        wgf_gfx_priv_actor_transform_changed(actor);
        built[i] = actor;
        taken[taken_count++] = actor;
        for (c = wgf_actor_get_child_count(actor) - 1; c >= 0; c--) { /* its file's lights, made again */
            const wgf_actor_t child = wgf_actor_get_child(actor, c);
            const wgf_gfx_priv_actor_t *child_ptr = wgf_gfx_priv_actor_of(child);
            if (child_ptr != NULL && child_ptr->from_file && child_ptr->type == WGF_ACTOR_KIND_LIGHT) {
                wgf_actor_destroy(child, WGF_ACTOR_DESTROY_CHILDREN);
            }
        }
        if (node->light >= 0 && node->light < record->light_count) {
            const wgf_actor_t light = make_light(&record->lights[node->light], actor);
            if (light != 0) taken[taken_count++] = light;
        }
    }
    drop_untaken(root, taken, taken_count, 0);
    free(taken);
    tree = make_tree(record->node_count, record->skin_count);
    root_ptr = wgf_gfx_priv_actor_of(root);
    if (tree == NULL || root_ptr == NULL) {
        if (tree == NULL) wgf_log_error("wgf_model: out of memory retaining a file's tree");
        wgf_gfx_priv_model_tree_free(tree);
        free(built);
        wgf_gfx_priv_actor_set_file_quiet(false);
        return;
    }
    memcpy(tree->nodes, built, sizeof(wgf_actor_t) * (size_t)record->node_count);
    free(built);
    { /* which nodes are barren: none of its actors were moved by a game yet, but a game's own
         actor kept under one through a reload drives the tree */
        const wgf_actor_t *children;
        int count;
        children = wgf_gfx_priv_actor_children_of(wgf_gfx_priv_actor_raw(root), &count);
        for (i = 0; i < count; i++) {
            if (children[i] != 0) (void)mark_barren(children[i], &tree->driven, 0);
        }
        root_ptr = wgf_gfx_priv_actor_of(root);
    }
    wgf_gfx_priv_model_tree_free(root_ptr->as.model.tree); /* the one made before a reload */
    root_ptr->as.model.tree = tree;
    wgf_gfx_priv_actor_set_file_quiet(false);
}

void wgf_gfx_priv_model_mesh_done(wgf_mesh_t mesh)
{
    int i;
    for (i = 0; i < root_count; i++) {
        const wgf_actor_t root = roots[i];
        const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(root);
        if (actor_ptr == NULL || actor_ptr->type != WGF_ACTOR_KIND_MODEL || actor_ptr->as.model.mesh != mesh) continue;
        if (wgf_resource_get_status(mesh) == WGF_RESOURCE_STATUS_READY) build(root, mesh);
        wgf_gfx_priv_model_built(root); /* what a scene file put under it, made now (the list may grow) */
    }
    for (i = 0; i < root_count; i++) { /* the other files' roots: one may obtain its clips from this file */
        const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(roots[i]);
        if (actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_MODEL && actor_ptr->as.model.mesh != mesh) {
            wgf_gfx_priv_model_clips_loaded(roots[i], mesh);
        }
    }
}

/* What a failed model draws: a unit cube of the placeholder checker, unlit, made the first
 * time one is drawn and released with every mesh and material at gfx's stop (made again
 * after). */
static wgf_mesh_t placeholder_mesh;
static wgf_material_t placeholder_material;

static bool placeholder(wgf_mesh_t *mesh, wgf_material_t *material)
{
    if (!wgf_handle_is_alive(placeholder_mesh) || !wgf_handle_is_alive(placeholder_material)) {
        placeholder_mesh = wgf_gfx_priv_mesh_create_cube(1.0f, 1.0f, 1.0f);
        placeholder_material = wgf_gfx_priv_material_create(WGF_MATERIAL_SHADING_UNLIT);
        wgf_material_set_texture(placeholder_material, "base_color_texture", wgf_gfx_priv_texture_get_placeholder());
    }
    *mesh = placeholder_mesh;
    *material = placeholder_material;
    return *mesh != 0 && *material != 0;
}

static const wgf_gfx_priv_model_file_t part = {add, forget, build, wgf_gfx_priv_mesh_create, placeholder};

void wgf_gfx_priv_model_file_install(void)
{
    wgf_gfx_priv_model_set_file(&part);
}
