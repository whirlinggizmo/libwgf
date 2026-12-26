#include <math.h>
#include <string.h>

#include "layer/wgf_gfx_animation_priv.h"
#include "mesh/wgf_gfx_mesh_priv.h"
#include "wgf_core_format_priv.h"
#include "wgf_log.h"
#include "wgf_mat4.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_resource.h"
#include "wgf_trig.h"

/* Root motion: the travel a clip gives its root, returned for the application to move the model by
 * (wgf_mesh_get_root_motion), and the root held in place as the model is posed
 * (wgf_model_set_root_motion_held). Linked by those calls alone: the player (wgf_gfx_animation.c)
 * reaches it through the hook the last sets. */

/* Whether a node above `node` is one of `skin`'s joints, or without a skin one the clips move. */
static bool under_any(const wgf_gfx_priv_mesh_record_t *record, int node, const wgf_gfx_priv_mesh_skin_t *skin)
{
    int at = record->nodes[node].parent, j;
    for (; at >= 0; at = record->nodes[at].parent) {
        if (skin == NULL) {
            if (record->animated != NULL && record->animated[at]) return true;
            continue;
        }
        for (j = 0; j < skin->joint_count; j++) {
            if (skin->joints[j] == at) return true;
        }
    }
    return false;
}

/* The node carrying the file's travel: the one named by wgf_mesh_set_root_node, or its first skin's
 * top joint, or in a file of clips without a skin the top node they move. -1 for none. */
static int root_node_of(wgf_gfx_priv_mesh_record_t *record)
{
    int n, found = -1;
    if (record->root_node != 0) return record->root_node > 0 ? record->root_node - 1 : -1;
    if (record->root_name[0] != '\0') {
        for (n = 0; n < record->node_count && found < 0; n++) {
            if (record->nodes[n].name != NULL && strcmp(record->nodes[n].name, record->root_name) == 0) found = n;
        }
    } else if (record->skin_count > 0) {
        const wgf_gfx_priv_mesh_skin_t *skin = &record->skins[0];
        for (n = 0; n < skin->joint_count && found < 0; n++) {
            if (skin->joints[n] >= 0 && !under_any(record, skin->joints[n], skin)) found = skin->joints[n];
        }
    } else {
        for (n = 0; n < record->node_count && found < 0 && record->animated != NULL; n++) {
            if (record->animated[n] && !under_any(record, n, NULL)) found = n;
        }
    }
    record->root_node = found >= 0 ? found + 1 : -1;
    return found;
}

/* A node's place and turn: its own, or in the model's space. */
typedef struct root_place_t {
    wgf_vec3_t position;
    wgf_quat_t rotation;
} root_place_t;

/* What is above `node` in its file, at rest: into the model's space from the node's parent's. */
static wgf_mat4_t above(const wgf_gfx_priv_mesh_record_t *record, int node, wgf_quat_t *rotation)
{
    wgf_mat4_t m = wgf_mat4_identity();
    int at;
    *rotation = wgf_quat_identity();
    for (at = record->nodes[node].parent; at >= 0; at = record->nodes[at].parent) {
        const wgf_gfx_priv_mesh_node_t *n = &record->nodes[at];
        m = wgf_mat4_mul(wgf_mat4_from_trs(n->position, n->rotation, n->scale), m);
        *rotation = wgf_quat_mul(n->rotation, *rotation);
    }
    return m;
}

/* Where `clip` has its node `node` at `t`, in its parent's space: `rest` where it doesn't move it. */
static root_place_t root_at(const wgf_gfx_priv_mesh_animation_t *clip, int node, float t, root_place_t rest)
{
    int c, hint = -1;
    for (c = 0; c < clip->channel_count; c++) {
        const wgf_gfx_priv_mesh_channel_t *channel = &clip->channels[c];
        float v[4];
        if (channel->node != node || channel->path == WGF_GFX_PRIV_MESH_PATH_SCALE) continue;
        wgf_gfx_priv_animation_sample(channel, t, v, &hint);
        if (channel->path == WGF_GFX_PRIV_MESH_PATH_TRANSLATION) rest.position = wgf_vec3_make(v[0], v[1], v[2]);
        else rest.rotation = wgf_quat_make(v[0], v[1], v[2], v[3]);
    }
    return rest;
}

/* The turn about up from `from` to `to`: what is left of the turn between them with its tilt out. */
static wgf_quat_t turn_between(wgf_quat_t from, wgf_quat_t to)
{
    const wgf_quat_t d = wgf_quat_mul(to, wgf_quat_conjugate(from));
    const float length = sqrtf(d.y * d.y + d.w * d.w);
    return length > 1e-6f ? wgf_quat_make(0.0f, d.y / length, 0.0f, d.w / length) : wgf_quat_identity();
}

/* The root's travel in `clip` by `t`: how far the model itself moves (its place, x, y, and z) and
 * turns, so that moved so with the root held it shows what the clip does. */
static root_place_t travel_of(const wgf_gfx_priv_mesh_record_t *record, int node,
                              const wgf_gfx_priv_mesh_animation_t *clip, float t)
{
    const root_place_t rest = {record->nodes[node].position, record->nodes[node].rotation};
    const root_place_t first = root_at(clip, node, 0.0f, rest), now = root_at(clip, node, t, rest);
    wgf_quat_t turned;
    const wgf_mat4_t m = above(record, node, &turned);
    root_place_t travel;
    travel.rotation = turn_between(wgf_quat_mul(turned, first.rotation), wgf_quat_mul(turned, now.rotation));
    travel.position = wgf_vec3_sub(wgf_mat4_transform_point(m, now.position),
                                   wgf_quat_rotate(travel.rotation, wgf_mat4_transform_point(m, first.position)));
    return travel;
}

/* The model's node `node` posed by `clip` (whose own node it is is `source`) held where the clip has
 * it at its start, across the ground and about up; its height and its tilt are the clip's. */
static void hold_root(const wgf_gfx_priv_mesh_record_t *record, int node, int source,
                      const wgf_gfx_priv_mesh_animation_t *clip, wgf_gfx_priv_trs_t *posed)
{
    const root_place_t rest = {record->nodes[node].position, record->nodes[node].rotation};
    const root_place_t first = root_at(clip, source, 0.0f, rest);
    wgf_quat_t turned, turn, now;
    const wgf_mat4_t m = above(record, node, &turned);
    const wgf_vec3_t start = wgf_mat4_transform_point(m, first.position);
    wgf_vec3_t place = wgf_mat4_transform_point(m, posed->position);
    now = wgf_quat_mul(turned, posed->rotation);
    turn = turn_between(wgf_quat_mul(turned, first.rotation), now);
    place.x = start.x;
    place.z = start.z;
    posed->position = wgf_mat4_transform_point(wgf_mat4_invert(m), place);
    posed->rotation = wgf_quat_mul(wgf_quat_conjugate(turned), wgf_quat_mul(wgf_quat_conjugate(turn), now));
}

/* The hook: the root found in the clips' file, and held where the tree has it. */
static void hold(const wgf_gfx_priv_mesh_record_t *record, const unsigned char *moved, const int *map,
                 wgf_gfx_priv_mesh_record_t *clips, const wgf_gfx_priv_mesh_animation_t *clip, wgf_gfx_priv_trs_t *out)
{
    const int source = root_node_of(clips);
    const int node = source < 0 ? -1 : map != NULL ? map[source] : source;
    if (node >= 0 && node < record->node_count && moved[node]) hold_root(record, node, source, clip, &out[node]);
}

bool wgf_model_set_root_motion_held(wgf_actor_t model, bool held)
{
    return wgf_gfx_priv_animation_hold_root(model, held, hold);
}

/* `mesh`'s record when it is a READY file's; NULL for anything else. */
static wgf_gfx_priv_mesh_record_t *file_ready(wgf_mesh_t mesh)
{
    wgf_gfx_priv_mesh_record_t *record = wgf_gfx_priv_mesh_record(mesh);
    if (record == NULL || !record->from_file) return NULL;
    return wgf_resource_get_status(mesh) == WGF_RESOURCE_STATUS_READY ? record : NULL;
}

bool wgf_mesh_set_root_node(wgf_mesh_t mesh, const char *node)
{
    wgf_gfx_priv_mesh_record_t *record = file_ready(mesh);
    int n;
    if (record == NULL) return false;
    if (node == NULL) node = "";
    for (n = 0; node[0] != '\0' && n < record->node_count; n++) {
        if (record->nodes[n].name != NULL && strcmp(record->nodes[n].name, node) == 0) break;
    }
    if (strlen(node) >= sizeof(record->root_name) || (node[0] != '\0' && n == record->node_count)) {
        wgf_log_warn("wgf_mesh_set_root_node: %s doesn't have a node named \"%s\"", wgf_resource_get_path(mesh), node);
        return false;
    }
    wgf_core_priv_format(record->root_name, sizeof(record->root_name), "%s", node);
    record->root_node = 0;
    return true;
}

const char *wgf_mesh_get_root_node(wgf_mesh_t mesh)
{
    wgf_gfx_priv_mesh_record_t *record = file_ready(mesh);
    const int node = record != NULL ? root_node_of(record) : -1;
    return node >= 0 && record->nodes[node].name != NULL ? record->nodes[node].name : "";
}

/* The travel by `seconds`, clamped to the clip; none without one, a root, or a finite time. */
static root_place_t travel_by(wgf_mesh_t mesh, int animation, float seconds)
{
    const root_place_t none = {wgf_vec3_make(0.0f, 0.0f, 0.0f), wgf_quat_identity()};
    wgf_gfx_priv_mesh_record_t *record = file_ready(mesh);
    const wgf_gfx_priv_mesh_animation_t *clip =
        record != NULL && animation >= 0 && animation < record->animation_count ? &record->animations[animation] : NULL;
    const int node = clip != NULL ? root_node_of(record) : -1;
    if (node < 0 || !isfinite(seconds)) return none;
    return travel_of(record, node, clip, fminf(fmaxf(seconds, 0.0f), clip->duration));
}

wgf_vec3_t wgf_mesh_get_root_motion(wgf_mesh_t mesh, int animation, float seconds)
{
    return travel_by(mesh, animation, seconds).position;
}

float wgf_mesh_get_root_turn(wgf_mesh_t mesh, int animation, float seconds)
{
    const wgf_quat_t turn = travel_by(mesh, animation, seconds).rotation;
    /* a quaternion and its negative are one turn: the one within half a turn */
    return 2.0f * (turn.w < 0.0f ? wgf_trig_atan2(-turn.y, -turn.w) : wgf_trig_atan2(turn.y, turn.w));
}
