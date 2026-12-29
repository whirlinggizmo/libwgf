#include <math.h>
#include <string.h>

#include "layer/wgf_gfx_model_priv.h"
#include "layer/wgf_gfx_shadow_priv.h"
#include "mesh/wgf_gfx_mesh_record_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_log.h"
#include "wgf_model.h"
#include "wgf_resource.h"

/* A model's shadow mesh (wgf_model_set_shadow_mesh): what the layer's draw records for the shadow pass in
 * place of the model's own parts. Linked only by an application that sets one. Its skinned parts read the
 * joint matrices the model's own do, so it is posed once however many meshes read it; and models with one
 * shadow mesh are one draw in a light's view, whatever each of them shows. */

enum { FIT_UNKNOWN, FIT_GOOD, FIT_BAD };

static wgf_gfx_priv_actor_t *model_of_at(wgf_actor_t model, const char *caller)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(model, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_MODEL ? actor_ptr : NULL;
}
#define model_of(...) model_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

/* Whether `skin` of `mine` may be posed by the same one of `shown`'s: the same joints in the same order, by
 * their names, bound in the same place. */
static bool same_skin(const wgf_gfx_priv_mesh_record_t *shown, const wgf_gfx_priv_mesh_record_t *mine, int skin)
{
    const wgf_gfx_priv_mesh_skin_t *a, *b;
    int j, k;
    if (skin >= shown->skin_count || skin >= mine->skin_count) return false;
    a = &shown->skins[skin];
    b = &mine->skins[skin];
    if (a->joint_count != b->joint_count) return false;
    for (j = 0; j < a->joint_count; j++) {
        const int x = a->joints[j], y = b->joints[j];
        const char *name = x >= 0 ? shown->nodes[x].name : NULL, *other = y >= 0 ? mine->nodes[y].name : NULL;
        if ((name == NULL) != (other == NULL) || (name != NULL && strcmp(name, other) != 0)) return false;
        for (k = 0; k < 16; k++) {
            const float at = a->inverse_bind[j].m[k];
            if (!(fabsf(at - b->inverse_bind[j].m[k]) <= 0.001f * (1.0f + fabsf(at)))) return false;
        }
    }
    return true;
}

/* Whether the model's shadow mesh can be drawn in place of what it shows, both loaded: each skin its parts
 * use is the model's too. */
static bool fits(const wgf_gfx_priv_mesh_record_t *shown, const wgf_gfx_priv_mesh_record_t *mine)
{
    int n;
    for (n = 0; n < mine->node_count; n++) {
        if (mine->nodes[n].mesh >= 0 && mine->nodes[n].skin >= 0 && !same_skin(shown, mine, mine->nodes[n].skin)) {
            return false;
        }
    }
    return true;
}

static bool ready(wgf_gfx_priv_actor_t *model_ptr)
{
    const wgf_mesh_t mesh = model_ptr->as.model.shadow_mesh;
    const wgf_gfx_priv_mesh_record_t *shown, *mine;
    if (mesh == 0 || wgf_resource_get_status(mesh) != WGF_RESOURCE_STATUS_READY) return false; /* its own, meanwhile */
    if (model_ptr->as.model.shadow_fit == FIT_UNKNOWN) {
        shown = wgf_gfx_priv_mesh_record(model_ptr->as.model.mesh);
        mine = wgf_gfx_priv_mesh_record(mesh);
        if (shown == NULL || mine == NULL || shown->resource.status != WGF_RESOURCE_STATUS_READY) return false;
        model_ptr->as.model.shadow_fit = fits(shown, mine) ? FIT_GOOD : FIT_BAD;
        if (model_ptr->as.model.shadow_fit == FIT_BAD) {
            wgf_log_warn("wgf_model_set_shadow_mesh: the shadow mesh's joints aren't its model's (by their names, "
                         "their order, and where they are bound): the model casts its own meshes");
        }
    }
    return model_ptr->as.model.shadow_fit == FIT_GOOD;
}

/* Node `node` of `mine`, one without a skin, in the model's layer: where the model has its node of that name,
 * else where the file has it, from the model. */
static wgf_mat4_t place(const wgf_gfx_priv_actor_t *model_ptr, wgf_actor_t model,
                        const wgf_gfx_priv_mesh_record_t *mine, int node)
{
    const wgf_gfx_priv_mesh_record_t *shown = wgf_gfx_priv_mesh_record(model_ptr->as.model.mesh);
    const wgf_gfx_priv_model_tree_t *tree = model_ptr->as.model.tree;
    const char *name = mine->nodes[node].name;
    wgf_mat4_t world = wgf_mat4_identity();
    int n;
    for (n = 0; name != NULL && name[0] != '\0' && shown != NULL && tree != NULL && n < tree->node_count &&
                n < shown->node_count; n++) {
        if (tree->nodes[n] != 0 && shown->nodes[n].name != NULL && strcmp(shown->nodes[n].name, name) == 0) {
            return wgf_gfx_priv_actor_get_world_matrix(tree->nodes[n]);
        }
    }
    for (n = node; n >= 0; n = mine->nodes[n].parent) {
        const wgf_gfx_priv_mesh_node_t *at = &mine->nodes[n];
        world = wgf_mat4_mul(wgf_mat4_from_trs(at->position, at->rotation, at->scale), world);
    }
    return wgf_mat4_mul(wgf_gfx_priv_actor_get_world_matrix(model), world);
}

/* Whether a skin poses all of the mesh's primitives, so that where its node is isn't asked for. */
static bool all_skinned(wgf_mesh_t mesh)
{
    const wgf_gfx_priv_mesh_record_t *part = wgf_gfx_priv_mesh_record(mesh);
    int p;
    for (p = 0; part != NULL && p < part->primitive_count; p++) {
        if (part->primitives[p].skin == NULL) return false;
    }
    return part != NULL;
}

static bool next(wgf_actor_t model, const wgf_gfx_priv_actor_t *model_ptr, int *at, wgf_gfx_priv_shadow_part_t *out)
{
    const wgf_gfx_priv_mesh_record_t *mine = wgf_gfx_priv_mesh_record(model_ptr->as.model.shadow_mesh);
    if (mine == NULL) return false;
    if (mine->nodes == NULL) { /* made in code: one part, where the model is */
        out->mesh = model_ptr->as.model.shadow_mesh;
        out->skin = -1;
        out->world = wgf_gfx_priv_actor_get_world_matrix(model);
        return (*at)++ == 0;
    }
    for (; *at < mine->node_count; (*at)++) {
        const wgf_gfx_priv_mesh_node_t *node = &mine->nodes[*at];
        if (node->mesh < 0 || node->mesh >= mine->part_count) continue;
        out->mesh = mine->parts[node->mesh];
        out->skin = node->skin;
        out->world = node->skin >= 0 && all_skinned(out->mesh) ? wgf_mat4_identity()
                                                                : place(model_ptr, model, mine, *at);
        (*at)++;
        return true;
    }
    return false;
}

static const wgf_gfx_priv_shadow_mesh_hooks_t hooks = {ready, next};

bool wgf_model_set_shadow_mesh(wgf_actor_t model, wgf_mesh_t mesh)
{
    wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    const wgf_gfx_priv_mesh_record_t *shown, *mine = wgf_gfx_priv_mesh_record(mesh);
    if (actor_ptr == NULL || actor_ptr->from_file || (mesh != 0 && mine == NULL)) return false;
    shown = wgf_gfx_priv_mesh_record(actor_ptr->as.model.mesh);
    if (mine != NULL && shown != NULL && mine->resource.status == WGF_RESOURCE_STATUS_READY &&
        shown->resource.status == WGF_RESOURCE_STATUS_READY && !fits(shown, mine)) {
        wgf_log_warn("wgf_model_set_shadow_mesh: the mesh's joints aren't the model's (by their names, their "
                     "order, and where they are bound)");
        return false;
    }
    if (mesh != 0) {
        wgf_gfx_priv_mesh_retain(mesh);
        wgf_gfx_priv_layer3d_set_shadow_mesh_hooks(&hooks);
    }
    wgf_core_priv_resource_release(actor_ptr->as.model.shadow_mesh); /* 0 is passed over */
    actor_ptr->as.model.shadow_mesh = mesh;
    actor_ptr->as.model.shadow_fit = FIT_UNKNOWN;
    return true;
}

wgf_mesh_t wgf_model_get_shadow_mesh(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *actor_ptr = model_of(model);
    return actor_ptr != NULL ? actor_ptr->as.model.shadow_mesh : 0;
}
