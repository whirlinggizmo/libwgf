#include "wgf_model.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "mesh/wgf_gfx_mesh_priv.h"
#include "mesh/wgf_gfx_mesh_record_priv.h"
#include "layer/wgf_gfx_blend_space_priv.h"
#include "layer/wgf_gfx_model_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_log.h"
#include "wgf_quat.h"
#include "wgf_trig.h"
#include "wgf_resource.h"
#include "wgf_core_format_priv.h"

/* A glTF file's animations, played on its root (wgf_model.h): libwgt's player
 * (wgt_gfx_animation.c), its clip played as a voice plays a sound, advanced by a part once a
 * frame and written into the tree's own actors, so a joint is an actor that moves (and what
 * hangs under it moves with it), and the skin's joints place the skinned parts when they are
 * drawn (wgf_gfx_layer3d.c). Redesigned from libwgt's: a clip is chosen as it is played, a
 * crossfade blends the clip faded from (still moving, or the pose it held) into the new one
 * over seconds, every animated node starts each pose from the file's rest so what one clip
 * moves and the next doesn't goes back, and a clip moved on is posed at once in the part's
 * update rather than when it is required (libwgt's lazy pose and its clip boxes: the robots
 * benchmark draws every robot it moves). Linked by the first animation call alone, which
 * installs the part. A clip is chosen by its number in the file, and stored by its name too: a
 * file loaded again in place (wgf_asset_reload) may have its clips in another order, and a
 * player goes on in the clip of the name it played. */

#define EVENTS 32 /* a model's events not popped yet: past it, the newest are dropped */

typedef struct trs_t {
    wgf_vec3_t position;
    wgf_quat_t rotation;
    wgf_vec3_t scale;
} trs_t;

/* A layer over the clip below: a clip on a bone and what is under it (`mask`, a node at a
 * time), its weight moving to its target over `fade` seconds; a clip played once fades out
 * as it ends. */
typedef struct layer_t {
    int animation; /* -1 none */
    int state;
    float time, weight, target, fade;
    float time_scale; /* its own, not the model's: 1 until set, retained from one clip to the next */
    bool loop;
    bool fresh; /* played, not moved since: an event at its start is passed as it moves */
    char bone[64]; /* its mask's bone, by name: made again on another file's tree */
    char clip[64]; /* its clip's name, "" unknown or unnamed: found again when the file loads again */
    unsigned char *mask;
    trs_t *layered;
    /* a crossfade from what the layer showed as a clip was played on it: the clip `from` at
       `from_time`, still moving, or (played again amid one) the pose held in `from_pose`, -1.
       `from_cover` is how much of each node was its, of `from_weight`, its weight then */
    bool crossing;
    int from;
    bool from_loop;
    float from_time, from_weight, crossed; /* `crossed`: how far through it is, 0 to 1 */
    trs_t *from_pose;
    float *from_cover;
} layer_t;

struct wgf_gfx_priv_animation_t {
    int animation; /* playing (or stopped at, paused in): into the file's; -1 none */
    char clip[64]; /* its name, "" unknown or unnamed: found again when the file loads again */
    int state;     /* wgf_play_state_t */
    float time;    /* seconds into it */
    float speed;
    bool loop;
    bool fresh; /* played, not moved since: its start the speed specifies, once the file is there */
    /* a crossfade: from `from` at `from_time` (moving on), or from the pose `held` */
    bool fading, from_held;
    int from;
    float from_time, fade, faded;
    trs_t *pose, *held, *scratch; /* a node at a time; the pose last written */
    unsigned char *placed; /* a node at a time: its world matrix made by the last place_tree */
    int *placed_children;  /* a node at a time: how many of its children that placed */
    wgf_gfx_priv_actor_t **node_ptrs; /* a node at a time: its actor, looked up once a place_tree */
    /* a node at a time: its place in the root's space as last posed in these arrays (place_space),
       `spaced` once it is; `stale` while its tree's barren actors aren't brought up to date with
       it (file_sync), and `now_moved` the nodes the clips moved then */
    wgf_mat4_t *space;
    bool spaced, stale;
    const unsigned char *now_moved;
    /* a node at a time: whether a joint's matrix reads its place in `space` (a joint, or a node
       above one), for the record `wanted_from` */
    unsigned char *wanted;
    const wgf_gfx_priv_mesh_record_t *wanted_from;
    int node_count;
    bool listed, posed;
    bool root_held; /* its clips' travel left out (wgf_model_set_root_motion_held) */
    /* a blend space played on the base (wgf_model_play_blend_space), its reference retained; 0
       none. Its points' clips (`blend_clips`, -1 where the file hasn't one), found again when the
       space or the clips' file changes; its position; and `phase`, how far through the blend's
       length it is, 0 to 1, each clip at that fraction of its own length */
    wgf_blend_space_t blend;
    int blend_version;
    const wgf_gfx_priv_mesh_record_t *blend_from;
    int blend_clips[WGF_GFX_PRIV_BLEND_SPACE_POINTS];
    float blend_x, blend_y, phase;
    trs_t *blended; /* a node at a time: a clip of the blend, evaluated before it is added in */
    int blended_count;
    /* the clips' events passed and not popped yet (wgf_model_pop_animation_events), oldest first */
    int events[EVENTS];
    int event_count;
    bool begun; /* played, not moved on since: an event at its start is passed as it moves */
    layer_t layers[WGF_MODEL_LAYERS]; /* over it, in order: each blended over what is under it */
    /* clips from another file (wgf_model_set_animations): its channels applied to this file's
       nodes of the same names (`map`, a source node at a time; -1 none), and the nodes they move */
    wgf_mesh_t source;
    int *map, map_count;
    unsigned char *moved;
};
typedef struct wgf_gfx_priv_animation_t animation_t;

/* The models with a player PLAYING, advanced each update; one leaves when it stops playing
 * or is destroyed. */
static struct {
    wgf_actor_t *models;
    int count, capacity;
} playing;

static bool installed;

/* The blend space let go of: the base plays a clip, or nothing, from here. */
static void leave_blend(animation_t *anim)
{
    if (anim->blend != 0) wgf_core_priv_resource_release(anim->blend);
    anim->blend = 0;
    anim->blend_from = NULL;
    anim->phase = 0.0f;
}

/* ------------------------------------------------------------- the model ---- */

/* `model`'s record when it is a file's root; NULL for anything else. */
static wgf_gfx_priv_actor_t *root_of_at(wgf_actor_t model, const char *caller)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(model, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_MODEL && actor_ptr->as.model.file_root ? actor_ptr
                                                                                                         : NULL;
}
#define root_of(...) root_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

/* The file's record, READY; NULL while it loads, or FAILED. */
static wgf_gfx_priv_mesh_record_t *file_of(const wgf_gfx_priv_actor_t *root_ptr)
{
    return wgf_resource_get_status(root_ptr->as.model.mesh) == WGF_RESOURCE_STATUS_READY
               ? wgf_gfx_priv_mesh_record(root_ptr->as.model.mesh)
               : NULL;
}

static const wgf_gfx_priv_mesh_animation_t *clip_of(const wgf_gfx_priv_mesh_record_t *record, int animation)
{
    return record != NULL && animation >= 0 && animation < record->animation_count ? &record->animations[animation]
                                                                                    : NULL;
}

/* The number of the clip named `name` among `record`'s; -1 for none, or no name. */
static int clip_named(const wgf_gfx_priv_mesh_record_t *record, const char *name)
{
    int i;
    for (i = 0; record != NULL && name[0] != '\0' && i < record->animation_count; i++) {
        if (record->animations[i].name != NULL && strcmp(record->animations[i].name, name) == 0) return i;
    }
    return -1;
}

/* Clip `animation`'s name into `out` (64 bytes), "" for none or one the file doesn't name:
 * what finds the clip again when the file loads again, retained only where reload is enabled
 * (without, the clip is followed by its number). Left as it is while the file loads. */
static void keep_name(char *out, const wgf_gfx_priv_mesh_record_t *record, int animation)
{
    const wgf_gfx_priv_mesh_animation_t *clip = clip_of(record, animation);
    if (record == NULL || !wgf_core_priv_resource_reloads) return;
    wgf_core_priv_format(out, 64, "%s", clip != NULL && clip->name != NULL ? clip->name : "");
}

/* Where its clips come from: another file's (READY; NULL while it loads), or its own. */
static wgf_gfx_priv_mesh_record_t *clips_of(const wgf_gfx_priv_actor_t *root_ptr)
{
    const animation_t *anim = root_ptr->as.model.animation;
    if (anim != NULL && anim->source != 0) {
        return wgf_resource_get_status(anim->source) == WGF_RESOURCE_STATUS_READY
                   ? wgf_gfx_priv_mesh_record(anim->source)
                   : NULL;
    }
    return file_of(root_ptr);
}

/* Its own file's nodes the clips move (made once both files are READY, from another's); NULL
 * for none. */
static const unsigned char *moved_of(animation_t *anim, const wgf_gfx_priv_mesh_record_t *record,
                                     const wgf_gfx_priv_mesh_record_t *clips)
{
    int s, n, c, a;
    if (anim == NULL || anim->source == 0) return record->animated;
    if (clips == NULL) return NULL;
    if (anim->map != NULL && anim->map_count == clips->node_count) return anim->moved;
    free(anim->map);
    free(anim->moved);
    anim->map = (int *)malloc(sizeof(int) * (size_t)(clips->node_count + 1));
    anim->moved = (unsigned char *)calloc((size_t)record->node_count + 1, 1);
    if (anim->map == NULL || anim->moved == NULL) return NULL;
    anim->map_count = clips->node_count;
    for (s = 0; s < clips->node_count; s++) { /* each of its nodes to ours of its name */
        anim->map[s] = -1;
        for (n = 0; n < record->node_count && clips->nodes[s].name != NULL; n++) {
            if (record->nodes[n].name != NULL && strcmp(record->nodes[n].name, clips->nodes[s].name) == 0) {
                anim->map[s] = n;
                break;
            }
        }
    }
    for (a = 0; a < clips->animation_count; a++) {
        for (c = 0; c < clips->animations[a].channel_count; c++) {
            const int node = clips->animations[a].channels[c].node;
            if (node >= 0 && node < clips->node_count && anim->map[node] >= 0) anim->moved[anim->map[node]] = 1;
        }
    }
    return anim->moved;
}

static void free_animation(animation_t *anim)
{
    int n;
    if (anim == NULL) return;
    free(anim->pose);
    free(anim->held);
    free(anim->scratch);
    free(anim->placed);
    free(anim->placed_children);
    free(anim->node_ptrs);
    free(anim->space);
    free(anim->wanted);
    for (n = 0; n < WGF_MODEL_LAYERS; n++) {
        free(anim->layers[n].mask);
        free(anim->layers[n].layered);
        free(anim->layers[n].from_pose);
        free(anim->layers[n].from_cover);
    }
    free(anim->map);
    free(anim->moved);
    free(anim->blended);
    if (anim->source != 0) wgf_core_priv_resource_release(anim->source);
    if (anim->blend != 0) wgf_core_priv_resource_release(anim->blend);
    free(anim);
}

/* ------------------------------------------------------------ sampling ---- */

/* Channel `c` at `t` seconds into `out` (3 floats, or a rotation's 4): before its first key
 * the first, after its last the last; between, linear (a rotation the shorter way, nlerped, or
 * slerped where the loader found two keys far apart), the key
 * before (STEP), or glTF's cubic Hermite spline through its tangents. `hint` is a key to try
 * before searching: the key before `t` in the channel sampled last. A clip's channels usually
 * share their key times, so the hint mostly saves the search. It is left at this channel's key. */
static void sample(const wgf_gfx_priv_mesh_channel_t *c, float t, float out[4], int *hint)
{
    const int comp = c->path == WGF_GFX_PRIV_MESH_PATH_ROTATION ? 4 : 3;
    const bool cubic = c->interpolation == WGF_GFX_PRIV_MESH_LERP_CUBIC;
    const int stride = cubic ? comp * 3 : comp, at = cubic ? comp : 0; /* a key's value within its stride */
    int lo = 0, hi = c->key_count - 1, k;
    bool unit = true; /* a key as it is: its file's loader made each rotation key unit */
    float u, dt;
    if (c->key_count == 1 || t <= c->times[0]) {
        memcpy(out, &c->values[at], sizeof(float) * (size_t)comp);
    } else if (t >= c->times[hi]) {
        memcpy(out, &c->values[(size_t)hi * (size_t)stride + (size_t)at], sizeof(float) * (size_t)comp);
    } else {
        if (*hint >= 0 && *hint < hi && c->times[*hint] <= t && t < c->times[*hint + 1]) {
            lo = *hint;
            hi = lo + 1;
        }
        while (hi - lo > 1) { /* the keys around t: times[lo] <= t < times[hi] */
            const int mid = (lo + hi) / 2;
            if (c->times[mid] <= t) lo = mid;
            else hi = mid;
        }
        *hint = lo;
        dt = c->times[hi] - c->times[lo];
        u = dt > 0.0f ? (t - c->times[lo]) / dt : 0.0f;
        {
            const float *a = &c->values[(size_t)lo * (size_t)stride + (size_t)at];
            const float *b = &c->values[(size_t)hi * (size_t)stride + (size_t)at];
            if (c->interpolation == WGF_GFX_PRIV_MESH_LERP_STEP) {
                memcpy(out, a, sizeof(float) * (size_t)comp);
            } else if (cubic) {
                unit = false; /* a spline's point between unit keys isn't unit */
                const float *out_tangent = a + comp, *in_tangent = b - comp;
                const float u2 = u * u, u3 = u2 * u;
                const float h00 = 2.0f * u3 - 3.0f * u2 + 1.0f, h10 = u3 - 2.0f * u2 + u;
                const float h01 = -2.0f * u3 + 3.0f * u2, h11 = u3 - u2;
                for (k = 0; k < comp; k++) {
                    out[k] = h00 * a[k] + h10 * dt * out_tangent[k] + h01 * b[k] + h11 * dt * in_tangent[k];
                }
            } else if (comp == 4 && c->slerp) { /* keys far apart: turned evenly */
                const wgf_quat_t q = wgf_quat_slerp(wgf_quat_make(a[0], a[1], a[2], a[3]),
                                                    wgf_quat_make(b[0], b[1], b[2], b[3]), u);
                out[0] = q.x, out[1] = q.y, out[2] = q.z, out[3] = q.w;
            } else if (comp == 4) {
                /* nlerp: between keys close together (the loader slerps a channel with keys far
                   apart) it is slerp to the eye, without its trigonometry. Made unit with one
                   reciprocal, not four divides. */
                const float sign = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0.0f ? -1.0f : 1.0f;
                float length;
                for (k = 0; k < 4; k++) out[k] = a[k] + (b[k] * sign - a[k]) * u;
                length = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]);
                if (length > 0.0f) {
                    const float inverse = 1.0f / length;
                    for (k = 0; k < 4; k++) out[k] *= inverse;
                } else {
                    out[0] = out[1] = out[2] = 0.0f;
                    out[3] = 1.0f;
                }
            } else {
                for (k = 0; k < comp; k++) out[k] = a[k] + (b[k] - a[k]) * u;
            }
        }
    }
    if (comp == 4 && !unit) { /* a spline's point made unit */
        const wgf_quat_t q = wgf_quat_normalize(wgf_quat_make(out[0], out[1], out[2], out[3]));
        out[0] = q.x;
        out[1] = q.y;
        out[2] = q.z;
        out[3] = q.w;
    }
}

/* Animation `clip` at `t` into `out`: every node an animation of the file moves at its rest,
 * as the file has it, then this one's channels over it. */
static void evaluate_moving(const wgf_gfx_priv_mesh_record_t *record, const unsigned char *moved, const int *map,
                            const wgf_gfx_priv_mesh_animation_t *clip, float t, trs_t *out)
{
    int n, c, hint = -1;
    for (n = 0; n < record->node_count; n++) {
        if (moved == NULL || !moved[n]) continue;
        out[n].position = record->nodes[n].position;
        out[n].rotation = record->nodes[n].rotation;
        out[n].scale = record->nodes[n].scale;
    }
    for (c = 0; clip != NULL && c < clip->channel_count; c++) {
        const wgf_gfx_priv_mesh_channel_t *channel = &clip->channels[c];
        const int node = map != NULL ? (channel->node >= 0 ? map[channel->node] : -1) : channel->node;
        float v[4];
        if (node < 0 || node >= record->node_count) continue;
        if (channel->at_rest && map == NULL) continue; /* its node's rest, written above */
        sample(channel, t, v, &hint);
        if (channel->path == WGF_GFX_PRIV_MESH_PATH_TRANSLATION) {
            out[node].position = wgf_vec3_make(v[0], v[1], v[2]);
        } else if (channel->path == WGF_GFX_PRIV_MESH_PATH_ROTATION) {
            out[node].rotation = wgf_quat_make(v[0], v[1], v[2], v[3]);
        } else {
            out[node].scale = wgf_vec3_make(v[0], v[1], v[2]);
        }
    }
}

/* ------------------------------------------------------- root motion ---- */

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
        sample(channel, t, v, &hint);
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
                      const wgf_gfx_priv_mesh_animation_t *clip, trs_t *posed)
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

/* `clip` of `clips` at `t` into `out` (evaluate_moving), its root held in place where the model's is
 * (wgf_model_set_root_motion_held). */
static void evaluate(const animation_t *anim, const wgf_gfx_priv_mesh_record_t *record, const unsigned char *moved,
                     wgf_gfx_priv_mesh_record_t *clips, int animation, float t, trs_t *out)
{
    const int *map = anim->source != 0 ? anim->map : NULL;
    const wgf_gfx_priv_mesh_animation_t *clip = clip_of(clips, animation);
    int source, node;
    evaluate_moving(record, moved, map, clip, t, out);
    if (!anim->root_held || clip == NULL || (source = root_node_of(clips)) < 0) return;
    node = map != NULL ? map[source] : source;
    if (node >= 0 && node < record->node_count && moved[node]) hold_root(record, node, source, clip, &out[node]);
}

/* ----------------------------------------------------------- the player ---- */

static float duration_of(const wgf_gfx_priv_mesh_record_t *record, int animation)
{
    const wgf_gfx_priv_mesh_animation_t *clip = clip_of(record, animation);
    return clip != NULL ? clip->duration : 0.0f;
}

/* Where play starts: 0, or with a negative speed its end. */
static float start_of(const animation_t *anim, const wgf_gfx_priv_mesh_record_t *record)
{
    return anim->speed < 0.0f ? duration_of(record, anim->animation) : 0.0f;
}

/* `t` wrapped into [0, duration] (looping) or held there (not). */
static float wrap(float t, float duration, bool loop)
{
    if (duration <= 0.0f) return 0.0f;
    if (loop) {
        t = fmodf(t, duration);
        return t < 0.0f ? t + duration : t;
    }
    return t < 0.0f ? 0.0f : (t > duration ? duration : t);
}

/* ------------------------------------------------------ the blend space ---- */

/* Each point's clip in `clips`, by its animation's name: found again when the space gained a point
 * or the clips' file is another (or loaded again). */
static void blend_found(animation_t *anim, const wgf_gfx_priv_mesh_record_t *clips)
{
    const int version = wgf_gfx_priv_blend_space_version(anim->blend);
    int i, count;
    if (anim->blend_from == clips && anim->blend_version == version) return;
    count = wgf_blend_space_get_count(anim->blend);
    for (i = 0; i < count; i++) anim->blend_clips[i] = clip_named(clips, wgf_blend_space_get_animation(anim->blend, i));
    anim->blend_from = clips;
    anim->blend_version = version;
}

/* The clips the blend plays now, at its position: up to three, each its clip, its weight, the
 * weights summing to 1 (a point whose clip the file hasn't left out), and its point's offset, the
 * fraction of its length it is ahead (`offset` may be NULL). The heaviest first. */
static int blend_now(animation_t *anim, const wgf_gfx_priv_mesh_record_t *clips, int clip[3], float weight[3],
                     float offset[3])
{
    int points[3], i, n = 0, count;
    float weights[3], offsets[3], sum = 0.0f;
    if (anim->blend == 0 || clips == NULL) return 0;
    blend_found(anim, clips);
    count = wgf_gfx_priv_blend_space_weights(anim->blend, anim->blend_x, anim->blend_y, points, weights);
    for (i = 0; i < count; i++) {
        const int c = anim->blend_clips[points[i]];
        if (c < 0 || clip_of(clips, c) == NULL || weights[i] <= 0.0f) continue;
        clip[n] = c;
        offsets[n] = wgf_blend_space_get_offset(anim->blend, points[i]);
        weight[n++] = weights[i];
        sum += weights[i];
    }
    for (i = 0; i < n; i++) weight[i] /= sum;
    for (i = 1; i < n; i++) { /* the heaviest first */
        if (weight[i] > weight[0]) {
            const int c = clip[0];
            const float w = weight[0], o = offsets[0];
            clip[0] = clip[i];
            weight[0] = weight[i];
            offsets[0] = offsets[i];
            clip[i] = c;
            weight[i] = w;
            offsets[i] = o;
        }
    }
    for (i = 0; offset != NULL && i < n; i++) offset[i] = offsets[i];
    return n;
}

/* Where a clip `offset` ahead is at the blend's `phase`, as a fraction of its length: 0 to 1, past
 * 1 from its start again, so a blend not looping ends each clip at 1 where its offset is 0. */
static float ahead(float phase, float offset)
{
    const float at = phase + offset;
    return at > 1.0f ? at - 1.0f : at;
}

/* The blend's length: its clips' lengths averaged by their weights; 0 without a clip. */
static float blend_length(const wgf_gfx_priv_mesh_record_t *clips, const int clip[3], const float weight[3], int n)
{
    float length = 0.0f;
    int i;
    for (i = 0; i < n; i++) length += duration_of(clips, clip[i]) * weight[i];
    return length;
}

/* ------------------------------------------------------------- events ---- */

/* An event passed, queued for wgf_model_pop_animation_events; past the most, dropped. */
static void queue_event(animation_t *anim, int event)
{
    if (anim->event_count < EVENTS) anim->events[anim->event_count++] = event;
}

/* The events of clip `animation` of `clips` from `lo` to `hi` seconds, `lo` included only when
 * `with_lo` and `hi` only when `with_hi`, queued in the order they were passed: `forward`, or
 * from `hi` down. */
static void events_between(animation_t *anim, const wgf_gfx_priv_mesh_record_t *clips, int animation, float lo,
                           float hi, bool with_lo, bool with_hi, bool forward)
{
    const wgf_gfx_priv_mesh_animation_t *clip = clip_of(clips, animation);
    int found[EVENTS], i, j, n = 0;
    if (clip == NULL || clip->name == NULL || clips->event_count == 0) return;
    for (i = 0; i < clips->event_count && n < EVENTS; i++) {
        const wgf_gfx_priv_mesh_event_t *e = &clips->events[i];
        if (strcmp(e->clip, clip->name) != 0) continue;
        if ((e->time > lo || (with_lo && e->time == lo)) && (e->time < hi || (with_hi && e->time == hi))) {
            found[n++] = i;
        }
    }
    for (i = 1; i < n; i++) { /* by time: a clip's events are few */
        const int held = found[i];
        for (j = i - 1; j >= 0 && clips->events[found[j]].time > clips->events[held].time; j--) found[j + 1] = found[j];
        found[j + 1] = held;
    }
    for (i = 0; i < n; i++) queue_event(anim, clips->events[found[forward ? i : n - 1 - i]].event);
}

/* The events a clip passed moving from `from` to `to` seconds (not wrapped: past its length when it
 * looped), its length `duration`: each loop's again. `first`: play just started, so an event at its
 * start is passed too. */
static void events_passed(animation_t *anim, const wgf_gfx_priv_mesh_record_t *clips, int animation, float from,
                          float to, float duration, bool loop, bool first)
{
    if (duration <= 0.0f || clips == NULL || clips->event_count == 0) return;
    if (to >= from) {
        if (!loop || to <= duration) {
            events_between(anim, clips, animation, from, to, first, true, true);
        } else { /* through its end, and from its start again */
            events_between(anim, clips, animation, from, duration, first, true, true);
            events_between(anim, clips, animation, 0.0f, fminf(to - duration, duration), true, true, true);
        }
    } else {
        if (!loop || to >= 0.0f) {
            events_between(anim, clips, animation, to, from, true, first, false);
        } else { /* back through its start, and from its end again */
            events_between(anim, clips, animation, 0.0f, from, true, first, false);
            events_between(anim, clips, animation, fmaxf(duration + to, 0.0f), duration, true, true, false);
        }
    }
}

/* The player's buffers for `count` nodes: false out of memory. A crossfade from a pose held
 * for another tree is released. */
static bool fit(animation_t *anim, int count)
{
    trs_t *pose, *held, *scratch;
    unsigned char *placed;
    int *placed_children;
    wgf_gfx_priv_actor_t **node_ptrs;
    wgf_mat4_t *space;
    unsigned char *wanted;
    if (anim->node_count == count && anim->pose != NULL) return true;
    pose = (trs_t *)calloc((size_t)count + 1, sizeof(trs_t));
    held = (trs_t *)calloc((size_t)count + 1, sizeof(trs_t));
    scratch = (trs_t *)calloc((size_t)count + 1, sizeof(trs_t));
    placed = (unsigned char *)calloc((size_t)count + 1, 1);
    placed_children = (int *)calloc((size_t)count + 1, sizeof(int));
    node_ptrs = (wgf_gfx_priv_actor_t **)calloc((size_t)count + 1, sizeof(*node_ptrs));
    space = (wgf_mat4_t *)calloc((size_t)count + 1, sizeof(*space));
    wanted = (unsigned char *)calloc((size_t)count + 1, 1);
    if (pose == NULL || held == NULL || scratch == NULL || placed == NULL || placed_children == NULL ||
        node_ptrs == NULL || space == NULL || wanted == NULL) {
        free(pose);
        free(held);
        free(scratch);
        free(placed);
        free(placed_children);
        free(node_ptrs);
        free(space);
        free(wanted);
        wgf_log_error("wgf_model: out of memory posing a file's tree");
        return false;
    }
    free(anim->pose);
    free(anim->held);
    free(anim->scratch);
    free(anim->placed);
    free(anim->placed_children);
    free(anim->node_ptrs);
    free(anim->space);
    free(anim->wanted);
    anim->pose = pose;
    anim->held = held;
    anim->scratch = scratch;
    anim->placed = placed;
    anim->placed_children = placed_children;
    anim->node_ptrs = node_ptrs;
    anim->space = space;
    anim->spaced = anim->stale = false;
    anim->wanted = wanted;
    anim->wanted_from = NULL;
    anim->node_count = count;
    anim->posed = false;
    anim->fading = false;
    return true;
}

/* Writes the pose into the tree's actors and computes their world matrices, parents first, as a
 * file's tree lists them. That is cheaper than marking each moved actor dirty and computing its
 * world matrix again as the layer walks it.
 *
 * A node is placed when its parent is the one its file assigns it, and that parent is the
 * root or was placed in this pass. Its world matrix is then its parent's times its own, kept
 * as up to date. Any other node moved is marked dirty, as any actor moved is. A placed node
 * with children of its own (a prop held by a bone, or a node moved under it) has all its
 * children marked dirty too, since only its file's children are placed. */
static void place_tree(wgf_actor_t model, animation_t *anim, const wgf_gfx_priv_model_tree_t *tree,
                       const wgf_gfx_priv_mesh_record_t *record, const unsigned char *moved)
{
    const int count = record->node_count < tree->node_count ? record->node_count : tree->node_count;
    const wgf_gfx_priv_actor_t *root_ptr;
    int n, c;
    if (count <= 0) return;
    (void)wgf_gfx_priv_actor_get_world_matrix(model); /* the root's, up to date first */
    root_ptr = wgf_gfx_priv_actor_of_silently(model);
    wgf_gfx_priv_actor_set_file_quiet(true); /* the file's actors placed by its player */
    memset(anim->placed, 0, (size_t)count);
    memset(anim->placed_children, 0, sizeof(int) * (size_t)count);
    for (n = 0; n < count; n++) {
        wgf_gfx_priv_actor_t *node_ptr = anim->node_ptrs[n] = wgf_gfx_priv_actor_raw(tree->nodes[n]);
        const int parent = record->nodes[n].parent;
        const bool file_parent = parent >= 0 && parent < n;
        const wgf_actor_t expected = file_parent ? tree->nodes[parent] : model;
        const wgf_gfx_priv_actor_t *parent_ptr;
        if (node_ptr == NULL) continue; /* not made, or destroyed since its tree was made */
        if (moved[n]) {
            node_ptr->position = anim->pose[n].position;
            node_ptr->rotation = anim->pose[n].rotation;
            node_ptr->scale = anim->pose[n].scale;
        }
        parent_ptr = file_parent ? anim->node_ptrs[parent] : root_ptr;
        if (parent == -1 || (file_parent && anim->placed[parent])) {
            if (node_ptr->parent == expected && parent_ptr != NULL && !parent_ptr->world_dirty) {
                node_ptr->world = wgf_mat4_mul(parent_ptr->world, wgf_gfx_priv_actor_get_local_matrix(node_ptr));
                node_ptr->world_dirty = false;
                anim->placed[n] = 1;
                if (file_parent) anim->placed_children[parent]++;
                continue;
            }
        }
        if (moved[n]) wgf_gfx_priv_actor_transform_changed(tree->nodes[n]);
    }
    for (n = 0; n < count; n++) { /* children the pass didn't place, under a node it did */
        wgf_gfx_priv_actor_t *node_ptr;
        if (!anim->placed[n] || (node_ptr = anim->node_ptrs[n]) == NULL ||
            node_ptr->live_children == anim->placed_children[n]) {
            continue;
        }
        for (c = 0; c < node_ptr->child_count; c++) {
            if (node_ptr->children[c] != 0) wgf_gfx_priv_actor_transform_changed(node_ptr->children[c]);
        }
    }
    wgf_gfx_priv_actor_set_file_quiet(false);
}

/* The pose placed in the player's arrays: each node's place in the root's space, parents first,
 * from the pose for a node the clips move and from its file's rest for any other (a tree no game
 * moved holds its file's rest). A barren node's actor, a rig's bone mostly, is left as it was,
 * brought up to date only when it is looked up (file_sync), so a frame doesn't touch it: 200
 * robots' bones alone were 2.2 MB, read and written again each frame past a phone's cache. A
 * node something under it draws, under what the clips move, is placed now through its actor.
 * False where a node comes before its parent in its file: its actors are placed instead. */
static bool place_space(animation_t *anim, const wgf_gfx_priv_model_tree_t *tree,
                        const wgf_gfx_priv_mesh_record_t *record, const unsigned char *moved)
{
    const int count = record->node_count < tree->node_count ? record->node_count : tree->node_count;
    int n;
    if (count <= 0) return false;
    for (n = 0; n < count; n++) {
        if (record->nodes[n].parent >= n) return false;
    }
    if (anim->wanted_from != record) { /* the joints, and every node above one */
        int s, j;
        memset(anim->wanted, 0, (size_t)count);
        for (s = 0; s < record->skin_count; s++) {
            for (j = 0; j < record->skins[s].joint_count; j++) {
                n = record->skins[s].joints[j];
                for (; n >= 0 && n < count && !anim->wanted[n]; n = record->nodes[n].parent) anim->wanted[n] = 1;
            }
        }
        anim->wanted_from = record;
    }
    for (n = 0; n < count; n++) {
        const int parent = record->nodes[n].parent;
        anim->placed[n] = moved[n] || (parent >= 0 && anim->placed[parent]); /* under what the clips move */
        if (anim->wanted[n]) { /* a place a joint's matrix reads: not a mesh's node */
            const wgf_gfx_priv_mesh_node_t *rest = &record->nodes[n];
            const wgf_mat4_t local =
                moved[n] ? wgf_mat4_from_trs(anim->pose[n].position, anim->pose[n].rotation, anim->pose[n].scale)
                         : wgf_mat4_from_trs(rest->position, rest->rotation, rest->scale);
            anim->space[n] = parent >= 0 ? wgf_mat4_mul(anim->space[parent], local) : local;
        }
    }
    anim->spaced = anim->stale = true;
    anim->now_moved = moved;
    wgf_gfx_priv_actor_set_file_quiet(true);
    for (n = 0; n < count; n++) { /* what draws under what the clips move: placed through its actor */
        wgf_gfx_priv_actor_t *node_ptr;
        if (!moved[n] || !anim->placed[n] || (node_ptr = wgf_gfx_priv_actor_raw(tree->nodes[n])) == NULL ||
            node_ptr->barren) {
            continue;
        }
        node_ptr->position = anim->pose[n].position;
        node_ptr->rotation = anim->pose[n].rotation;
        node_ptr->scale = anim->pose[n].scale;
        wgf_gfx_priv_actor_transform_changed(tree->nodes[n]);
    }
    wgf_gfx_priv_actor_set_file_quiet(false);
    return true;
}

/* The file hooks (wgf_gfx_priv_actor_set_file_hooks). A barren node of `node_ptr`'s tree looked
 * up while its actors are behind its player's arrays: each barren node's transform written from
 * the pose, its world matrix made again as it is next read. A barren node has only barren nodes
 * under it, so every node under a dirty one is dirty, as the actors require. */
static void file_sync(wgf_gfx_priv_actor_t *node_ptr)
{
    const wgf_gfx_priv_actor_t *root_ptr = wgf_gfx_priv_actor_raw(node_ptr->file_root);
    const wgf_gfx_priv_model_tree_t *tree;
    animation_t *anim;
    int n, count;
    if (root_ptr == NULL || root_ptr->type != WGF_ACTOR_KIND_MODEL || (anim = root_ptr->as.model.animation) == NULL ||
        !anim->stale || (tree = root_ptr->as.model.tree) == NULL) {
        return;
    }
    anim->stale = false;
    count = anim->node_count < tree->node_count ? anim->node_count : tree->node_count;
    for (n = 0; n < count; n++) {
        wgf_gfx_priv_actor_t *at = wgf_gfx_priv_actor_raw(tree->nodes[n]);
        if (at == NULL || !at->barren) continue;
        if (anim->now_moved[n]) {
            at->position = anim->pose[n].position;
            at->rotation = anim->pose[n].rotation;
            at->scale = anim->pose[n].scale;
        }
        at->world_dirty = true;
    }
}

/* A file's node moved, or given a game's actor, by the game: its tree driven through its actors
 * from now on (its looked-up node brought it up to date first). */
static void file_touched(wgf_gfx_priv_actor_t *node_ptr)
{
    wgf_gfx_priv_actor_t *root_ptr = wgf_gfx_priv_actor_raw(node_ptr->file_root);
    if (root_ptr != NULL && root_ptr->type == WGF_ACTOR_KIND_MODEL && root_ptr->as.model.tree != NULL) {
        root_ptr->as.model.tree->driven = true;
    }
}

/* The space hook (wgf_gfx_priv_model_space). */
static const wgf_mat4_t *space_of(wgf_actor_t root, int *count)
{
    const wgf_gfx_priv_actor_t *root_ptr = wgf_gfx_priv_actor_raw(root);
    const animation_t *anim;
    if (root_ptr == NULL || root_ptr->type != WGF_ACTOR_KIND_MODEL || (anim = root_ptr->as.model.animation) == NULL ||
        !anim->spaced || root_ptr->as.model.tree == NULL || root_ptr->as.model.tree->driven) {
        return NULL;
    }
    *count = anim->node_count;
    return anim->space;
}

/* `to` moved toward `other` by `w`, 0 to 1. */
static void toward(trs_t *to, const trs_t *other, float w)
{
    if (w <= 0.0f) return;
    to->position = wgf_vec3_lerp(to->position, other->position, w);
    to->scale = wgf_vec3_lerp(to->scale, other->scale, w);
    to->rotation = wgf_quat_nlerp(to->rotation, other->rotation, w);
}

/* How much of what is under it a layer covers now, 0 to 1: its clip's weight, and amid a crossfade
 * what it is crossed from that far. */
static float layer_weight(const layer_t *layer)
{
    if (!layer->crossing) return layer->weight;
    return layer->from_weight + (layer->weight - layer->from_weight) * layer->crossed;
}

/* The blend space's clips at its position, each at the blend's phase of its own length (its point's
 * offset ahead), added into
 * the pose by their weights, the heaviest first (each nlerped in by its share of what is added so
 * far). Its rest pose where none of its points has a clip in the file. False out of memory. */
static bool blend_pose(animation_t *anim, const wgf_gfx_priv_mesh_record_t *record, const unsigned char *moved,
                       wgf_gfx_priv_mesh_record_t *clips)
{
    int clip[3], i, n, k;
    float weight[3], offset[3], added;
    if (anim->fresh) {
        anim->phase = anim->speed < 0.0f ? 1.0f : 0.0f;
        anim->fresh = false;
    }
    n = blend_now(anim, clips, clip, weight, offset);
    if (n == 0) {
        evaluate(anim, record, moved, clips, -1, 0.0f, anim->pose);
        return true;
    }
    if (n > 1 && anim->blended_count != record->node_count) {
        trs_t *blended = (trs_t *)calloc((size_t)record->node_count + 1, sizeof(trs_t));
        if (blended == NULL) {
            wgf_log_error("wgf_model: out of memory blending a blend space's clips");
            return false;
        }
        free(anim->blended);
        anim->blended = blended;
        anim->blended_count = record->node_count;
    }
    evaluate(anim, record, moved, clips, clip[0], ahead(anim->phase, offset[0]) * duration_of(clips, clip[0]),
             anim->pose);
    added = weight[0];
    for (i = 1; i < n; i++) {
        const float w = weight[i] / (added + weight[i]);
        evaluate(anim, record, moved, clips, clip[i],
                 ahead(anim->phase, offset[i]) * duration_of(clips, clip[i]), anim->blended);
        for (k = 0; k < record->node_count; k++) {
            trs_t *to = &anim->pose[k];
            if (!moved[k]) continue;
            to->position = wgf_vec3_lerp(to->position, anim->blended[k].position, w);
            to->scale = wgf_vec3_lerp(to->scale, anim->blended[k].scale, w);
            to->rotation = wgf_quat_nlerp(to->rotation, anim->blended[k].rotation, w);
        }
        added += weight[i];
    }
    return true;
}

/* The root's tree posed where its player is, written into its actors: the clip at its time,
 * blended from what it fades from by the fade's weight, and its layers over it. Nothing while the
 * file loads, or without a clip. */
static void pose(wgf_actor_t model)
{
    wgf_gfx_priv_actor_t *root_ptr = root_of(model);
    animation_t *anim = root_ptr != NULL ? root_ptr->as.model.animation : NULL;
    const wgf_gfx_priv_model_tree_t *tree = root_ptr != NULL ? root_ptr->as.model.tree : NULL;
    const wgf_gfx_priv_mesh_record_t *record = root_ptr != NULL ? file_of(root_ptr) : NULL;
    wgf_gfx_priv_mesh_record_t *clips = root_ptr != NULL ? clips_of(root_ptr) : NULL;
    const wgf_gfx_priv_mesh_animation_t *clip;
    const unsigned char *moved;
    int n, l;
    if (anim == NULL || tree == NULL || record == NULL || clips == NULL) return;
    moved = moved_of(anim, record, clips);
    clip = clip_of(clips, anim->animation);
    if (moved == NULL || (clip == NULL && anim->blend == 0) || !fit(anim, record->node_count)) return;
    if (anim->blend != 0) {
        if (!blend_pose(anim, record, moved, clips)) return;
    } else {
        if (anim->fresh) {
            anim->time = start_of(anim, clips);
            anim->fresh = false;
        }
        evaluate(anim, record, moved, clips, anim->animation, anim->time, anim->pose);
    }
    if (anim->fading) {
        const float w = anim->fade > 0.0f ? anim->faded / anim->fade : 1.0f;
        const trs_t *from = anim->held;
        if (!anim->from_held) {
            evaluate(anim, record, moved, clips, anim->from, anim->from_time, anim->scratch);
            from = anim->scratch;
        }
        for (n = 0; n < record->node_count; n++) {
            trs_t *to = &anim->pose[n];
            if (!moved[n]) continue;
            to->position = wgf_vec3_lerp(from[n].position, to->position, w);
            to->scale = wgf_vec3_lerp(from[n].scale, to->scale, w);
            to->rotation = wgf_quat_nlerp(from[n].rotation, to->rotation, w);
        }
    }
    for (l = 0; l < WGF_MODEL_LAYERS; l++) { /* each layer over what is under it, in order */
        const layer_t *layer = &anim->layers[l];
        const float w = layer->weight;
        if (layer->animation < 0 || layer->mask == NULL || layer->layered == NULL) continue;
        if (layer_weight(layer) <= 0.0f) continue;
        evaluate(anim, record, moved, clips, layer->animation, layer->time, layer->layered);
        if (layer->crossing && layer->from >= 0) {
            evaluate(anim, record, moved, clips, layer->from, layer->from_time, layer->from_pose);
        }
        for (n = 0; n < record->node_count; n++) {
            trs_t *to = &anim->pose[n];
            if (!moved[n]) continue;
            if (layer->crossing) {
                /* what it showed over what is under it, crossed to its clip over the same */
                const trs_t under = *to;
                toward(to, &layer->from_pose[n], layer->from_cover[n] * layer->from_weight);
                if (layer->mask[n]) {
                    trs_t now = under;
                    toward(&now, &layer->layered[n], w);
                    toward(to, &now, layer->crossed);
                } else {
                    toward(to, &under, layer->crossed);
                }
            } else if (layer->mask[n]) {
                toward(to, &layer->layered[n], w);
            }
        }
    }
    anim->posed = true;
    if (!tree->driven && place_space(anim, tree, record, moved)) return;
    anim->spaced = anim->stale = false; /* placed through its actors */
    place_tree(model, anim, tree, record, moved);
}

/* The blend moved on by `dt` seconds times its speed, through its length (its clips' averaged by
 * their weights now): wrapped when looping, COMPLETE at the end it runs toward when not. The events
 * passed are its heaviest clip's alone, so two runs blended don't both report a footstep. */
static void blend_advance(animation_t *anim, const wgf_gfx_priv_mesh_record_t *clips, float dt)
{
    int clip[3];
    float weight[3], offset[3], length, before, phase, heaviest, from;
    const bool first = anim->begun;
    const int n = blend_now(anim, clips, clip, weight, offset);
    anim->begun = false;
    if (anim->fresh) {
        anim->phase = anim->speed < 0.0f ? 1.0f : 0.0f;
        anim->fresh = false;
    }
    length = blend_length(clips, clip, weight, n);
    if (n == 0 || length <= 0.0f) return;
    heaviest = duration_of(clips, clip[0]);
    before = anim->phase;
    phase = before + dt * anim->speed / length;
    from = ahead(before, offset[0]); /* the heaviest clip's own place, its offset ahead, wrapping where offset */
    events_passed(anim, clips, clip[0], from * heaviest, (from + phase - before) * heaviest, heaviest,
                  anim->loop || offset[0] > 0.0f, first);
    if (!anim->loop && anim->speed > 0.0f && phase >= 1.0f) {
        phase = 1.0f;
        anim->state = WGF_PLAY_STATE_COMPLETE;
    } else if (!anim->loop && anim->speed < 0.0f && phase <= 0.0f) {
        phase = 0.0f;
        anim->state = WGF_PLAY_STATE_COMPLETE;
    } else if (anim->loop) {
        phase -= floorf(phase);
    }
    anim->phase = phase;
}

/* `model` moved on by `dt` seconds times its speed: wrapped when looping, COMPLETE at the end
 * it runs toward when not; its crossfade moved on by `dt` (and what it fades from by its
 * speed), ending when it is through. A model whose file FAILED is COMPLETE, as a voice whose
 * sound failed; one whose file loads is held at its start. */
static void advance(wgf_actor_t model, wgf_gfx_priv_actor_t *root_ptr, float dt)
{
    animation_t *anim = root_ptr->as.model.animation;
    const wgf_gfx_priv_mesh_record_t *record = file_of(root_ptr) != NULL ? clips_of(root_ptr) : NULL;
    float duration;
    int l;
    if (record == NULL) {
        if (wgf_resource_get_status(root_ptr->as.model.mesh) == WGF_RESOURCE_STATUS_FAILED) {
            anim->state = WGF_PLAY_STATE_COMPLETE;
        }
        return;
    }
    if (anim->blend != 0) {
        blend_advance(anim, record, dt);
    } else {
        const bool first = anim->begun;
        float before;
        anim->begun = false;
        if (clip_of(record, anim->animation) == NULL) {
            anim->state = WGF_PLAY_STATE_STOPPED;
            return;
        }
        duration = duration_of(record, anim->animation);
        if (anim->fresh) anim->time = start_of(anim, record);
        anim->fresh = false;
        before = anim->time;
        anim->time += dt * anim->speed;
        events_passed(anim, record, anim->animation, before, anim->time, duration, anim->loop, first);
        if (!anim->loop && anim->speed > 0.0f && anim->time >= duration) {
            anim->time = duration;
            anim->state = WGF_PLAY_STATE_COMPLETE;
        } else if (!anim->loop && anim->speed < 0.0f && anim->time <= 0.0f) {
            anim->time = 0.0f;
            anim->state = WGF_PLAY_STATE_COMPLETE;
        }
        anim->time = wrap(anim->time, duration, anim->loop);
    }
    if (anim->fading) {
        anim->faded += dt;
        if (!anim->from_held) {
            anim->from_time = wrap(anim->from_time + dt * anim->speed, duration_of(record, anim->from), anim->loop);
        }
        if (anim->faded >= anim->fade) anim->fading = false;
    }
    for (l = 0; l < WGF_MODEL_LAYERS; l++) { /* each layer: on in its time, its weight toward its target */
        layer_t *layer = &anim->layers[l];
        float layer_duration, step, before;
        if (layer->animation < 0) continue;
        layer_duration = duration_of(record, layer->animation);
        step = layer->fade > 0.0f ? dt / layer->fade : 1.0f;
        before = layer->time;
        layer->time += dt * layer->time_scale;
        if (layer->target > 0.0f) { /* one fading out doesn't report what it passes */
            events_passed(anim, record, layer->animation, before, layer->time, layer_duration, layer->loop,
                          layer->fresh);
        }
        layer->fresh = false;
        if (layer->crossing) { /* by the frame's time, whatever its clips' time scale is */
            layer->from_time = wrap(layer->from_time + dt * layer->time_scale, duration_of(record, layer->from),
                                    layer->from_loop);
            layer->crossed += step;
            if (layer->target <= 0.0f) layer->from_weight = fmaxf(layer->from_weight - step, 0.0f);
            if (layer->crossed >= 1.0f) layer->crossing = false;
        }
        layer->time = wrap(layer->time, layer_duration, layer->loop);
        if (!layer->loop && layer->state == WGF_PLAY_STATE_PLAYING && layer->time >= layer_duration) {
            /* played once: it fades out from here, from the next update, so a clip played on it as it
               is seen COMPLETE is crossed to from all of this one */
            layer->state = WGF_PLAY_STATE_COMPLETE;
            layer->target = 0.0f;
            if (layer->fade > 0.0f) continue;
        }
        if (layer->weight < layer->target) {
            layer->weight = layer->weight + step > layer->target ? layer->target : layer->weight + step;
        } else if (layer->weight > layer->target) {
            layer->weight = layer->weight - step < layer->target ? layer->target : layer->weight - step;
        }
        if (layer->weight <= 0.0f && layer->target <= 0.0f) {
            layer->animation = -1; /* faded out: gone */
            layer->crossing = false;
            if (layer->state == WGF_PLAY_STATE_PLAYING) layer->state = WGF_PLAY_STATE_STOPPED;
        }
    }
    pose(model);
}

static void update(float dt)
{
    int i, kept = 0;
    for (i = 0; i < playing.count; i++) {
        const wgf_actor_t model = playing.models[i];
        wgf_gfx_priv_actor_t *root_ptr = wgf_gfx_priv_actor_of_silently(model);
        animation_t *anim;
        if (root_ptr == NULL || root_ptr->type != WGF_ACTOR_KIND_MODEL || root_ptr->as.model.animation == NULL) {
            continue; /* destroyed */
        }
        anim = root_ptr->as.model.animation;
        if (anim->state == WGF_PLAY_STATE_PLAYING && !wgf_gfx_priv_actor_is_stopped_in_tree(model))
            advance(model, root_ptr, dt);
        /* posing doesn't create anything, but read it again all the same */
        root_ptr = wgf_gfx_priv_actor_of_silently(model);
        anim = root_ptr->as.model.animation;
        if (anim->state == WGF_PLAY_STATE_PLAYING) {
            playing.models[kept++] = model;
        } else {
            anim->listed = false;
        }
    }
    playing.count = kept;
}

static void stop(void)
{
    free(playing.models);
    memset(&playing, 0, sizeof(playing));
    installed = false;
}

static wgf_core_priv_part_t part = {.name = "animation",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_ANIMATION,
                                    .timed = WGF_CORE_PRIV_TIMED_ANIMATION,
                                    .update = update,
                                    .stop = stop};

static bool mask_of(const wgf_gfx_priv_mesh_record_t *record, const char *bone, unsigned char *mask);

/* A layer of a tree made again, its file's nodes and clips perhaps others now: on in the clip
 * of the name it played, its mask made again from its bone's name for the nodes there are
 * now. False (the layer over) when the file no longer has the clip or the bone. */
static bool layer_again(layer_t *layer, const wgf_gfx_priv_mesh_record_t *file,
                        const wgf_gfx_priv_mesh_record_t *clips)
{
    unsigned char *mask;
    trs_t *layered;
    if (layer->clip[0] != '\0') layer->animation = clip_named(clips, layer->clip);
    if (clip_of(clips, layer->animation) == NULL) return false;
    mask = (unsigned char *)calloc((size_t)file->node_count + 1, 1);
    layered = (trs_t *)calloc((size_t)file->node_count + 1, sizeof(trs_t));
    if (mask == NULL || layered == NULL || !mask_of(file, layer->bone, mask)) {
        free(mask);
        free(layered);
        return false;
    }
    free(layer->mask);
    free(layer->layered);
    layer->mask = mask;
    layer->layered = layered;
    layer->crossing = false; /* what it was crossed from is the last tree's */
    keep_name(layer->clip, clips, layer->animation);
    return true;
}

/* A file's root's tree made (or made again, its file loaded again), or its file FAILED: a
 * clip chosen while it loaded that the file hasn't is dropped, warned; a clip played before
 * the file loaded again is found by its name, and dropped the same when the file no longer
 * has it; its layers the same, their masks made for the nodes the file has now; else the
 * tree posed where the player is. */
static void built(wgf_actor_t model)
{
    wgf_gfx_priv_actor_t *root_ptr = root_of(model);
    animation_t *anim = root_ptr != NULL ? root_ptr->as.model.animation : NULL;
    const wgf_gfx_priv_mesh_record_t *record;
    int l;
    if (anim == NULL) return;
    anim->spaced = anim->stale = false; /* its tree made again: its arrays posed again before they are read */
    anim->wanted_from = NULL;
    record = file_of(root_ptr) != NULL ? clips_of(root_ptr) : NULL;
    if (record == NULL) {
        if (anim->state == WGF_PLAY_STATE_PLAYING && file_of(root_ptr) == NULL) anim->state = WGF_PLAY_STATE_COMPLETE;
        return;
    }
    anim->map_count = -1; /* another file's clips: its nodes matched to this file's again */
    for (l = 0; l < WGF_MODEL_LAYERS; l++) {
        layer_t *layer = &anim->layers[l];
        if (layer->animation >= 0 && !layer_again(layer, file_of(root_ptr), record)) {
            layer->animation = -1;
            layer->weight = 0.0f;
            layer->state = WGF_PLAY_STATE_STOPPED;
        }
    }
    if (anim->animation >= 0 && anim->clip[0] != '\0' && clip_named(record, anim->clip) < 0) {
        wgf_log_warn("wgf_model: %s no longer has the animation \"%s\", which was playing",
                     wgf_resource_get_path(root_ptr->as.model.mesh), anim->clip);
        anim->animation = record->animation_count; /* dropped below */
    } else if (anim->animation >= 0 && anim->clip[0] != '\0') {
        anim->animation = clip_named(record, anim->clip);
    } else if (anim->animation >= record->animation_count) {
        wgf_log_warn("wgf_model: %s has %d animations, not animation %d, played while it loaded",
                     wgf_resource_get_path(root_ptr->as.model.mesh), record->animation_count, anim->animation);
    }
    if (anim->animation >= record->animation_count) {
        anim->animation = -1;
        anim->clip[0] = '\0';
        anim->state = WGF_PLAY_STATE_STOPPED;
        anim->time = 0.0f;
        anim->fresh = anim->fading = false;
        return;
    }
    keep_name(anim->clip, record, anim->animation);
    if (!anim->fresh) anim->time = wrap(anim->time, duration_of(record, anim->animation), anim->loop);
    anim->fading = false; /* a clip wasn't shown to fade from */
    pose(model);
}

static void clips_loaded(wgf_actor_t model, wgf_mesh_t clips);

/* The model's player, made (at rest: no clip, a speed of 1, looping) and the part installed
 * with the first; NULL for a model that isn't a file's root, or out of memory. */
static animation_t *player_of(wgf_actor_t model)
{
    int n;
    wgf_gfx_priv_actor_t *root_ptr = root_of(model);
    animation_t *anim;
    if (root_ptr == NULL) return NULL;
    if (root_ptr->as.model.animation != NULL) return root_ptr->as.model.animation;
    if (!installed) {
        wgf_core_priv_part_install(&part);
        wgf_gfx_priv_add_model_built_hook(built);
        wgf_gfx_priv_set_model_clips_hook(clips_loaded);
        wgf_gfx_priv_model_set_animation_free(free_animation);
        wgf_gfx_priv_actor_set_file_hooks(file_sync, file_touched);
        wgf_gfx_priv_model_set_space_hook(space_of);
        installed = true;
    }
    anim = (animation_t *)calloc(1, sizeof(animation_t));
    if (anim == NULL) {
        wgf_log_error("wgf_model: out of memory for an animation player");
        return NULL;
    }
    anim->animation = anim->from = -1;
    for (n = 0; n < WGF_MODEL_LAYERS; n++) {
        anim->layers[n].animation = -1;
        anim->layers[n].state = WGF_PLAY_STATE_STOPPED;
        anim->layers[n].time_scale = 1.0f;
    }
    anim->speed = 1.0f;
    anim->loop = true;
    root_ptr->as.model.animation = anim;
    return anim;
}

/* `model` on the list of those advanced. */
static void listen(wgf_actor_t model, animation_t *anim)
{
    if (anim->listed) return;
    if (playing.count == playing.capacity) {
        const int capacity = playing.capacity > 0 ? playing.capacity * 2 : 16;
        wgf_actor_t *models = (wgf_actor_t *)realloc(playing.models, (size_t)capacity * sizeof(wgf_actor_t));
        if (models == NULL) {
            wgf_log_error("wgf_model: out of memory for the models playing");
            return;
        }
        playing.models = models;
        playing.capacity = capacity;
    }
    playing.models[playing.count++] = model;
    anim->listed = true;
}

/* The player of `model` when it has one; NULL otherwise. */
static animation_t *existing(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *root_ptr = root_of(model);
    return root_ptr != NULL ? root_ptr->as.model.animation : NULL;
}

/* Another file's mesh done loading, or loaded again: a model that obtains its clips from it
 * (wgf_model_set_animations) goes on in its clips by their names, its nodes matched to the
 * file's again, as when its own file loads again. */
static void clips_loaded(wgf_actor_t model, wgf_mesh_t clips)
{
    const animation_t *anim = existing(model);
    if (anim != NULL && anim->source == clips) built(model);
}

/* ------------------------------------------------------- the public API ---- */

int wgf_model_get_animation_count(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *root_ptr = root_of(model);
    const wgf_gfx_priv_mesh_record_t *record = root_ptr != NULL ? clips_of(root_ptr) : NULL;
    return record != NULL ? record->animation_count : 0;
}

const char *wgf_model_get_animation_name(wgf_actor_t model, int animation)
{
    const wgf_gfx_priv_actor_t *root_ptr = root_of(model);
    const wgf_gfx_priv_mesh_animation_t *clip = root_ptr != NULL ? clip_of(clips_of(root_ptr), animation) : NULL;
    return clip != NULL ? clip->name : "";
}

int wgf_model_find_animation(wgf_actor_t model, const char *name)
{
    const wgf_gfx_priv_actor_t *root_ptr = root_of(model);
    const wgf_gfx_priv_mesh_record_t *record = root_ptr != NULL ? clips_of(root_ptr) : NULL;
    int i;
    if (record == NULL || name == NULL || name[0] == '\0') return -1;
    for (i = 0; i < record->animation_count; i++) {
        if (strcmp(record->animations[i].name, name) == 0) return i;
    }
    return -1;
}

float wgf_model_get_animation_duration(wgf_actor_t model, int animation)
{
    const wgf_gfx_priv_actor_t *root_ptr = root_of(model);
    return root_ptr != NULL ? duration_of(clips_of(root_ptr), animation) : 0.0f;
}

bool wgf_model_play_animation(wgf_actor_t model, int animation, float fade)
{
    const wgf_gfx_priv_actor_t *root_ptr = root_of(model);
    const wgf_gfx_priv_mesh_record_t *record = root_ptr != NULL ? clips_of(root_ptr) : NULL;
    animation_t *anim;
    if (root_ptr == NULL || animation < 0 || isnan(fade) ||
        wgf_resource_get_status(root_ptr->as.model.mesh) == WGF_RESOURCE_STATUS_FAILED ||
        (record != NULL && animation >= record->animation_count)) {
        return false;
    }
    anim = player_of(model);
    if (anim == NULL) return false;
    if (fade > 0.0f && record != NULL && anim->posed && anim->pose != NULL) { /* from what shows now */
        if (anim->state == WGF_PLAY_STATE_PLAYING && !anim->fading && clip_of(record, anim->animation) != NULL) {
            anim->from = anim->animation; /* still moving as it fades */
            anim->from_time = anim->time;
            anim->from_held = false;
        } else { /* a pose held: mid-crossfade, or not moving */
            memcpy(anim->held, anim->pose, sizeof(trs_t) * (size_t)anim->node_count);
            anim->from_held = true;
        }
        anim->fading = true;
        anim->fade = fade;
        anim->faded = 0.0f;
    } else {
        anim->fading = false;
    }
    leave_blend(anim);
    anim->animation = animation;
    anim->clip[0] = '\0';
    keep_name(anim->clip, record, animation);
    anim->state = WGF_PLAY_STATE_PLAYING;
    anim->time = 0.0f;
    anim->fresh = anim->begun = true;
    pose(model);
    listen(model, anim);
    return true;
}

bool wgf_model_play_blend_space(wgf_actor_t model, wgf_blend_space_t space, float fade)
{
    const wgf_gfx_priv_actor_t *root_ptr = root_of(model);
    animation_t *anim;
    if (root_ptr == NULL || !isfinite(fade) || wgf_gfx_priv_blend_space_version(space) == 0 ||
        wgf_resource_get_status(root_ptr->as.model.mesh) == WGF_RESOURCE_STATUS_FAILED) {
        return false;
    }
    anim = player_of(model);
    if (anim == NULL) return false;
    if (fade > 0.0f && anim->posed && anim->pose != NULL) { /* from what shows now, held */
        memcpy(anim->held, anim->pose, sizeof(trs_t) * (size_t)anim->node_count);
        anim->from_held = true;
        anim->fading = true;
        anim->fade = fade;
        anim->faded = 0.0f;
    } else {
        anim->fading = false;
    }
    if (space != anim->blend) {
        wgf_core_priv_resource_retain(space);
        leave_blend(anim);
        anim->blend = space;
    }
    anim->animation = -1;
    anim->clip[0] = '\0';
    anim->state = WGF_PLAY_STATE_PLAYING;
    anim->time = 0.0f;
    anim->fresh = anim->begun = true;
    pose(model);
    listen(model, anim);
    return true;
}

wgf_blend_space_t wgf_model_get_blend_space(wgf_actor_t model)
{
    const animation_t *anim = existing(model);
    return anim != NULL ? anim->blend : 0;
}

bool wgf_model_set_blend_position(wgf_actor_t model, float x, float y)
{
    animation_t *anim;
    if (root_of(model) == NULL || !isfinite(x) || !isfinite(y) || (anim = player_of(model)) == NULL) return false;
    anim->blend_x = x;
    anim->blend_y = y;
    return true;
}

wgf_vec2_t wgf_model_get_blend_position(wgf_actor_t model)
{
    const animation_t *anim = existing(model);
    wgf_vec2_t out = {0.0f, 0.0f};
    if (anim != NULL) {
        out.x = anim->blend_x;
        out.y = anim->blend_y;
    }
    return out;
}

int wgf_model_pop_animation_events(wgf_actor_t model, int *out, int count)
{
    animation_t *anim = existing(model);
    int n;
    if (anim == NULL || out == NULL || count <= 0) return 0;
    n = anim->event_count < count ? anim->event_count : count;
    memcpy(out, anim->events, sizeof(int) * (size_t)n);
    memmove(anim->events, anim->events + n, sizeof(int) * (size_t)(anim->event_count - n));
    anim->event_count -= n;
    return n;
}

int wgf_model_get_animation(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *root_ptr = root_of(model);
    animation_t *anim = root_ptr != NULL ? root_ptr->as.model.animation : NULL;
    int clip[3];
    float weight[3];
    if (anim == NULL) return -1;
    if (anim->blend != 0) return blend_now(anim, clips_of(root_ptr), clip, weight, NULL) > 0 ? clip[0] : -1;
    return anim->animation;
}

float wgf_model_get_animation_weight(wgf_actor_t model)
{
    const animation_t *anim = existing(model);
    if (anim == NULL || anim->animation < 0) return 0.0f;
    if (!anim->fading || anim->fade <= 0.0f) return 1.0f;
    return anim->faded >= anim->fade ? 1.0f : anim->faded / anim->fade;
}

bool wgf_model_pause_animation(wgf_actor_t model)
{
    animation_t *anim = existing(model);
    if (anim == NULL || anim->state != WGF_PLAY_STATE_PLAYING) return false;
    anim->state = WGF_PLAY_STATE_PAUSED;
    return true;
}

bool wgf_model_resume_animation(wgf_actor_t model)
{
    animation_t *anim = existing(model);
    if (anim == NULL || anim->state != WGF_PLAY_STATE_PAUSED) return false;
    anim->state = WGF_PLAY_STATE_PLAYING;
    listen(model, anim);
    return true;
}

bool wgf_model_stop_animation(wgf_actor_t model)
{
    animation_t *anim = existing(model);
    if (root_of(model) == NULL) return false;
    if (anim == NULL) return true; /* never played: stopped already */
    anim->state = WGF_PLAY_STATE_STOPPED;
    anim->time = anim->phase = 0.0f;
    anim->fresh = anim->fading = false;
    pose(model);
    return true;
}

wgf_play_state_t wgf_model_get_animation_state(wgf_actor_t model)
{
    const animation_t *anim = existing(model);
    return anim != NULL ? (wgf_play_state_t)anim->state : WGF_PLAY_STATE_STOPPED;
}

bool wgf_model_set_animation_time_scale(wgf_actor_t model, float time_scale)
{
    animation_t *anim;
    if (root_of(model) == NULL || !isfinite(time_scale) || (anim = player_of(model)) == NULL) return false;
    anim->speed = time_scale;
    if (anim->fresh) pose(model); /* not moved yet: from the end the time scale specifies */
    return true;
}

float wgf_model_get_animation_time_scale(wgf_actor_t model)
{
    const animation_t *anim = existing(model);
    return anim != NULL ? anim->speed : (root_of(model) != NULL ? 1.0f : 0.0f);
}

bool wgf_model_set_animation_loop(wgf_actor_t model, bool loop)
{
    animation_t *anim = player_of(model);
    if (anim == NULL) return false;
    anim->loop = loop;
    return true;
}

bool wgf_model_is_animation_loop(wgf_actor_t model)
{
    const animation_t *anim = existing(model);
    return anim != NULL ? anim->loop : root_of(model) != NULL;
}

bool wgf_model_set_animation_time(wgf_actor_t model, float seconds)
{
    const wgf_gfx_priv_actor_t *root_ptr = root_of(model);
    const wgf_gfx_priv_mesh_record_t *record = root_ptr != NULL ? clips_of(root_ptr) : NULL;
    animation_t *anim;
    if (root_ptr == NULL || !isfinite(seconds) || (anim = player_of(model)) == NULL) return false;
    anim->fresh = false;
    if (anim->blend != 0) { /* its phase, at the blend's length now */
        int clip[3];
        float weight[3];
        const int n = blend_now(anim, record, clip, weight, NULL);
        const float length = blend_length(record, clip, weight, n);
        anim->phase = length > 0.0f ? wrap(seconds, length, anim->loop) / length : 0.0f;
    } else {
        anim->time = record != NULL ? wrap(seconds, duration_of(record, anim->animation), anim->loop) : seconds;
    }
    pose(model);
    return true;
}

float wgf_model_get_animation_time(wgf_actor_t model)
{
    const wgf_gfx_priv_actor_t *root_ptr = root_of(model);
    const animation_t *anim = existing(model);
    if (root_ptr == NULL || anim == NULL) return 0.0f;
    if (anim->blend != 0) {
        int clip[3];
        float weight[3];
        animation_t *player = root_ptr->as.model.animation;
        const int n = blend_now(player, clips_of(root_ptr), clip, weight, NULL);
        const float length = blend_length(clips_of(root_ptr), clip, weight, n);
        return (anim->fresh ? (anim->speed < 0.0f ? 1.0f : 0.0f) : anim->phase) * length;
    }
    return anim->fresh ? start_of(anim, clips_of(root_ptr)) : anim->time;
}

/* ------------------------------------------------------------ the layer ---- */

/* The nodes at and under the file's node named `bone`, into a mask a node at a time; false
 * when it doesn't have one of that name. */
static bool mask_of(const wgf_gfx_priv_mesh_record_t *record, const char *bone, unsigned char *mask)
{
    int n, top = -1;
    for (n = 0; n < record->node_count && top < 0; n++) {
        if (record->nodes[n].name != NULL && strcmp(record->nodes[n].name, bone) == 0) top = n;
    }
    if (top < 0) return false;
    for (n = 0; n < record->node_count; n++) {
        int at = n, depth = 0;
        mask[n] = 0;
        while (at >= 0 && depth++ < record->node_count) {
            if (at == top) {
                mask[n] = 1;
                break;
            }
            at = record->nodes[at].parent;
        }
    }
    return true;
}

/* Layer `index` of `model`'s player; NULL for an index outside them or a model with none. */
static layer_t *layer_of(wgf_actor_t model, int index)
{
    animation_t *anim = existing(model);
    return anim != NULL && index >= 0 && index < WGF_MODEL_LAYERS ? &anim->layers[index] : NULL;
}

/* What `layer` shows now stored as what its next clip is crossed from: its clip, still moving, or
 * amid a crossfade the pose of it, held. False out of memory, or for a layer not posed yet: the
 * clip then comes in from what is under the layer. */
static bool cross_from(const animation_t *anim, layer_t *layer, int node_count)
{
    int n;
    if (layer->mask == NULL || layer->layered == NULL || anim->node_count != node_count) return false;
    if (layer->crossing && layer->crossed <= 0.0f) return true; /* none of its clip shown yet: from what it was from */
    if (layer->from_pose == NULL || layer->from_cover == NULL || !layer->crossing) {
        trs_t *from_pose = (trs_t *)calloc((size_t)node_count + 1, sizeof(trs_t));
        float *from_cover = (float *)calloc((size_t)node_count + 1, sizeof(float));
        if (from_pose == NULL || from_cover == NULL) {
            free(from_pose);
            free(from_cover);
            wgf_log_error("wgf_model: out of memory crossfading a layer");
            return false;
        }
        free(layer->from_pose);
        free(layer->from_cover);
        layer->from_pose = from_pose;
        layer->from_cover = from_cover;
        for (n = 0; n < node_count; n++) from_cover[n] = layer->mask[n] ? 1.0f : 0.0f;
        layer->from = layer->animation;
        layer->from_time = layer->time;
        layer->from_loop = layer->loop;
        layer->from_weight = layer->weight;
    } else {
        const float weight = layer_weight(layer);
        for (n = 0; n < node_count; n++) { /* each node's two, by how much of it each covers */
            const float was = layer->from_cover[n] * layer->from_weight * (1.0f - layer->crossed);
            const float now = layer->mask[n] ? layer->weight * layer->crossed : 0.0f;
            if (was + now > 0.0f) toward(&layer->from_pose[n], &layer->layered[n], now / (was + now));
            layer->from_cover[n] = (was + now) / weight;
        }
        layer->from = -1;
        layer->from_weight = weight;
    }
    layer->crossed = 0.0f;
    return true;
}

bool wgf_model_play_layer_animation(wgf_actor_t model, int index, int animation, const char *bone, float fade,
                                    bool loop)
{
    layer_t *layer = layer_of(model, index);
    wgf_gfx_priv_actor_t *root_ptr = root_of(model);
    const wgf_gfx_priv_mesh_record_t *record = root_ptr != NULL ? file_of(root_ptr) : NULL;
    const wgf_gfx_priv_mesh_record_t *clips = root_ptr != NULL ? clips_of(root_ptr) : NULL;
    unsigned char *mask;
    trs_t *layered;
    bool crossing;
    if (layer == NULL || record == NULL || bone == NULL || clip_of(clips, animation) == NULL || !isfinite(fade)) {
        return false;
    }
    mask = (unsigned char *)calloc((size_t)record->node_count + 1, 1);
    layered = (trs_t *)calloc((size_t)record->node_count + 1, sizeof(trs_t));
    if (mask == NULL || layered == NULL || !mask_of(record, bone, mask)) {
        free(mask);
        free(layered);
        return false;
    }
    crossing = fade > 0.0f && layer->animation >= 0 && layer_weight(layer) > 0.0f &&
               cross_from(existing(model), layer, record->node_count);
    free(layer->mask);
    free(layer->layered);
    layer->mask = mask;
    layer->layered = layered;
    layer->crossing = crossing;
    layer->weight = fade > 0.0f && !crossing ? 0.0f : 1.0f;
    layer->animation = animation;
    keep_name(layer->clip, clips, animation);
    layer->time = 0.0f;
    layer->fresh = true;
    layer->loop = loop;
    wgf_core_priv_format(layer->bone, sizeof(layer->bone), "%s", bone);
    layer->fade = fade > 0.0f ? fade : 0.0f;
    layer->target = 1.0f;
    layer->state = WGF_PLAY_STATE_PLAYING;
    return true;
}

bool wgf_model_stop_layer_animation(wgf_actor_t model, int index, float fade)
{
    layer_t *layer = layer_of(model, index);
    if (layer == NULL || !isfinite(fade)) return false;
    if (layer->animation < 0) return true;
    layer->fade = fade > 0.0f ? fade : 0.0f;
    layer->target = 0.0f;
    if (fade <= 0.0f) {
        layer->weight = 0.0f;
        layer->animation = -1;
        layer->crossing = false;
    }
    layer->state = WGF_PLAY_STATE_STOPPED;
    return true;
}

int wgf_model_get_layer_animation(wgf_actor_t model, int index)
{
    const layer_t *layer = layer_of(model, index);
    return layer != NULL ? layer->animation : -1;
}

wgf_play_state_t wgf_model_get_layer_state(wgf_actor_t model, int index)
{
    const layer_t *layer = layer_of(model, index);
    return layer != NULL ? (wgf_play_state_t)layer->state : WGF_PLAY_STATE_STOPPED;
}

float wgf_model_get_layer_weight(wgf_actor_t model, int index)
{
    const layer_t *layer = layer_of(model, index);
    return layer != NULL && layer->animation >= 0 ? layer_weight(layer) : 0.0f;
}

bool wgf_model_set_layer_time_scale(wgf_actor_t model, int index, float time_scale)
{
    animation_t *anim;
    if (root_of(model) == NULL || index < 0 || index >= WGF_MODEL_LAYERS || !isfinite(time_scale) ||
        time_scale < 0.0f || (anim = player_of(model)) == NULL) {
        return false;
    }
    anim->layers[index].time_scale = time_scale;
    return true;
}

float wgf_model_get_layer_time_scale(wgf_actor_t model, int index)
{
    const layer_t *layer = layer_of(model, index);
    if (index < 0 || index >= WGF_MODEL_LAYERS || root_of(model) == NULL) return 0.0f;
    return layer != NULL ? layer->time_scale : 1.0f;
}

bool wgf_model_set_layer_time(wgf_actor_t model, int index, float seconds)
{
    const wgf_gfx_priv_actor_t *root_ptr = root_of(model);
    layer_t *layer = layer_of(model, index);
    if (root_ptr == NULL || layer == NULL || layer->animation < 0 || !isfinite(seconds)) return false;
    layer->time = wrap(seconds, duration_of(clips_of(root_ptr), layer->animation), layer->loop);
    layer->fresh = false; /* moved by hand: its start's event isn't passed */
    pose(model);
    return true;
}

float wgf_model_get_layer_time(wgf_actor_t model, int index)
{
    const layer_t *layer = layer_of(model, index);
    return layer != NULL && layer->animation >= 0 ? layer->time : 0.0f;
}

/* ------------------------------------------------------ clips from another file ---- */

bool wgf_model_set_animations(wgf_actor_t model, wgf_mesh_t clips)
{
    animation_t *anim;
    int n;
    if (root_of(model) == NULL || (clips != 0 && wgf_gfx_priv_mesh_record(clips) == NULL)) return false;
    anim = player_of(model);
    if (anim == NULL) return false;
    if (clips == anim->source) return true;
    if (clips != 0) wgf_gfx_priv_mesh_retain(clips);
    if (anim->source != 0) wgf_core_priv_resource_release(anim->source);
    anim->source = clips;
    free(anim->map);
    free(anim->moved);
    anim->map = NULL;
    anim->moved = NULL;
    anim->map_count = 0;
    anim->animation = -1; /* another file's clips: what played is gone */
    leave_blend(anim);
    for (n = 0; n < WGF_MODEL_LAYERS; n++) {
        anim->layers[n].animation = -1;
        anim->layers[n].crossing = false;
    }
    anim->state = WGF_PLAY_STATE_STOPPED;
    anim->fading = false;
    return true;
}

wgf_mesh_t wgf_model_get_animations(wgf_actor_t model)
{
    const animation_t *anim = existing(model);
    return anim != NULL ? anim->source : 0;
}

/* ------------------------------------------------------- sync, sockets ---- */

bool wgf_model_sync_animation(wgf_actor_t model, wgf_actor_t from)
{
    int l;
    const animation_t *src = existing(from);
    wgf_gfx_priv_actor_t *root_ptr = root_of(model);
    const wgf_gfx_priv_mesh_record_t *clips = root_ptr != NULL ? clips_of(root_ptr) : NULL;
    animation_t *anim;
    if (src == NULL || root_ptr == NULL || model == from || clips == NULL ||
        (src->blend == 0 && (src->animation < 0 || clip_of(clips, src->animation) == NULL))) {
        return false;
    }
    anim = player_of(model);
    if (anim == NULL) return false;
    if (src->blend != 0) { /* its blend space, at the same position and phase */
        if (anim->blend != src->blend) {
            wgf_core_priv_resource_retain(src->blend);
            leave_blend(anim);
            anim->blend = src->blend;
        }
        anim->blend_x = src->blend_x;
        anim->blend_y = src->blend_y;
        anim->phase = src->fresh ? (src->speed < 0.0f ? 1.0f : 0.0f) : src->phase;
        anim->animation = -1;
        anim->clip[0] = '\0';
    } else {
        leave_blend(anim);
        anim->animation = src->animation;
        keep_name(anim->clip, clips, src->animation);
    }
    anim->state = src->state;
    anim->time = src->blend != 0 ? 0.0f : (src->fresh ? start_of(src, clips) : src->time);
    anim->speed = src->speed;
    anim->loop = src->loop;
    anim->root_held = src->root_held;
    anim->fresh = false;
    anim->fading = false; /* a crossfade's held pose is the other's tree's: the clip as it is now */
    for (l = 0; l < WGF_MODEL_LAYERS; l++) { /* each layer, its mask made again by its bone's name */
        const layer_t *from_layer = &src->layers[l];
        if (from_layer->animation >= 0 && clip_of(clips, from_layer->animation) != NULL &&
            wgf_model_play_layer_animation(model, l, from_layer->animation, from_layer->bone, from_layer->fade,
                                           from_layer->loop)) {
            layer_t *layer = &existing(model)->layers[l];
            layer->state = from_layer->state;
            layer->time = from_layer->time;
            layer->crossing = false; /* as the clip's own crossfade: its layer as it is now */
            layer->weight = from_layer->crossing ? layer_weight(from_layer) : from_layer->weight;
            layer->target = from_layer->target;
            layer->time_scale = from_layer->time_scale;
        } else {
            anim->layers[l].animation = -1;
            anim->layers[l].crossing = false;
            anim->layers[l].state = WGF_PLAY_STATE_STOPPED;
        }
    }
    anim = existing(model);
    if (anim->state == WGF_PLAY_STATE_PLAYING) listen(model, anim);
    pose(model);
    return true;
}

/* The first actor named `name` under `actor`, depth first. */
static wgf_actor_t find_named(wgf_actor_t actor, const char *name)
{
    const int n = wgf_actor_get_child_count(actor);
    int i;
    for (i = 0; i < n; i++) {
        const wgf_actor_t child = wgf_actor_get_child(actor, i);
        wgf_actor_t found;
        if (strcmp(wgf_actor_get_name(child), name) == 0) return child;
        found = find_named(child, name);
        if (found != 0) return found;
    }
    return 0;
}

wgf_actor_t wgf_model_find_node(wgf_actor_t model, const char *name)
{
    if (root_of(model) == NULL || name == NULL || name[0] == '\0') return 0;
    return find_named(model, name);
}

/* ------------------------------------------------------- root motion ---- */

bool wgf_model_set_root_motion_held(wgf_actor_t model, bool held)
{
    animation_t *anim = player_of(model);
    if (anim == NULL) return false;
    if (anim->root_held == held) return true;
    anim->root_held = held;
    pose(model);
    return true;
}

bool wgf_model_is_root_motion_held(wgf_actor_t model)
{
    const animation_t *anim = existing(model);
    return anim != NULL && anim->root_held;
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

int wgf_mesh_find_animation(wgf_mesh_t mesh, const char *name)
{
    return name != NULL ? clip_named(file_ready(mesh), name) : -1;
}

float wgf_mesh_get_animation_duration(wgf_mesh_t mesh, int animation)
{
    return duration_of(file_ready(mesh), animation);
}

/* The travel by `seconds`, clamped to the clip; none without one, a root, or a finite time. */
static root_place_t travel_by(wgf_mesh_t mesh, int animation, float seconds)
{
    const root_place_t none = {wgf_vec3_make(0.0f, 0.0f, 0.0f), wgf_quat_identity()};
    wgf_gfx_priv_mesh_record_t *record = file_ready(mesh);
    const wgf_gfx_priv_mesh_animation_t *clip = clip_of(record, animation);
    const int node = clip != NULL ? root_node_of(record) : -1;
    if (node < 0 || !isfinite(seconds)) return none;
    return travel_of(record, node, clip, wrap(seconds, clip->duration, false));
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

/* ------------------------------------------------------- a clip's events ---- */

bool wgf_mesh_set_animation_event(wgf_mesh_t mesh, int animation, float time, int event)
{
    wgf_gfx_priv_mesh_record_t *record = wgf_gfx_priv_mesh_record(mesh);
    const wgf_gfx_priv_mesh_animation_t *clip;
    int i;
    if (record == NULL || wgf_resource_get_status(mesh) != WGF_RESOURCE_STATUS_READY) return false;
    clip = clip_of(record, animation);
    if (clip == NULL || clip->name == NULL || clip->name[0] == '\0' || strlen(clip->name) >= 64) {
        wgf_log_warn("wgf_mesh_set_animation_event: animation %d isn't a named clip of the file", animation);
        return false;
    }
    if (!isfinite(time) || time < 0.0f || time > clip->duration || event < 0) {
        wgf_log_warn("wgf_mesh_set_animation_event: %s: an event above 0, at a time in [0, %g]", clip->name,
                     (double)clip->duration);
        return false;
    }
    for (i = 0; i < record->event_count; i++) {
        wgf_gfx_priv_mesh_event_t *e = &record->events[i];
        if (e->time != time || strcmp(e->clip, clip->name) != 0) continue;
        if (event == 0) { /* removed */
            record->events[i] = record->events[--record->event_count];
        } else {
            e->event = event;
        }
        return true;
    }
    if (event == 0) return true;
    if (record->event_count == record->event_capacity) {
        const int capacity = record->event_capacity > 0 ? record->event_capacity * 2 : 8;
        wgf_gfx_priv_mesh_event_t *events =
            (wgf_gfx_priv_mesh_event_t *)realloc(record->events, sizeof(*events) * (size_t)capacity);
        if (events == NULL) {
            wgf_log_error("wgf_mesh_set_animation_event: out of memory");
            return false;
        }
        record->events = events;
        record->event_capacity = capacity;
    }
    wgf_core_priv_format(record->events[record->event_count].clip, sizeof(record->events[0].clip), "%s", clip->name);
    record->events[record->event_count].time = time;
    record->events[record->event_count].event = event;
    record->event_count++;
    return true;
}

int wgf_mesh_get_animation_event(wgf_mesh_t mesh, int animation, float time)
{
    const wgf_gfx_priv_mesh_record_t *record = wgf_gfx_priv_mesh_record(mesh);
    const wgf_gfx_priv_mesh_animation_t *clip = record != NULL ? clip_of(record, animation) : NULL;
    int i;
    if (clip == NULL || clip->name == NULL) return 0;
    for (i = 0; i < record->event_count; i++) {
        if (record->events[i].time == time && strcmp(record->events[i].clip, clip->name) == 0) {
            return record->events[i].event;
        }
    }
    return 0;
}
