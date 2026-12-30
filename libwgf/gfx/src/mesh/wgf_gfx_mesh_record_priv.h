#ifndef WGF_GFX_MESH_RECORD_PRIV_H
#define WGF_GFX_MESH_RECORD_PRIV_H

#include <stdbool.h>
#include <stdint.h>

#include "sokol_gfx.h"
#include "wgf_core_load_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_mat4.h"
#include "wgf_mesh.h"
#include "wgf_quat.h"
#include "wgf_texture.h"
#include "wgf_vec3.h"

/* A mesh's record, shared by the mesh's own file (wgf_gfx_mesh.c: generated meshes, an
 * application's triangles, and the calls on every mesh) and glTF's (wgf_gfx_mesh_gltf.c, which
 * fills one from a file), as libwgt's wgt_gfx_mesh_record_priv.h. */

#define WGF_GFX_PRIV_MESH_KEY_MAX 64 /* a generated mesh's: its shape and its parameters' bits */

typedef struct wgf_gfx_priv_mesh_record_primitive_t {
    float *vertices;
    uint32_t *indices;
    int vertex_count, index_count;
    int material; /* its slot in the mesh's materials */
    wgf_vec3_t bounds_min, bounds_max;
    /* SG_INVALID_ID until uploaded; split as wgf_gfx_priv_mesh_primitive_t's */
    sg_buffer position_buffer, attribute_buffer, index_buffer;
    /* a skinned one's (glTF's JOINTS_0 and WEIGHTS_0): WGF_GFX_PRIV_MESH_SKIN_FLOATS a vertex,
       its 4 joints and their 4 weights, beside the vertices, so every other reader of the
       vertices receives one layout; NULL for a primitive with none */
    float *skin;
    sg_buffer skin_buffer;
    /* a skinned one's triangles of rigid vertices (each following its first joint alone), first
       in the uploaded index buffer: how many indices they are (wgf_gfx_priv_mesh_upload). The
       record's own indices keep their order. */
    int rigid_index_count;
    /* a skinned one's indices in the record's order, for a see-through part, whose triangles are
       drawn in the file's order: SG_INVALID_ID until one is drawn so, or where the uploaded
       index buffer is already in that order (wgf_gfx_priv_mesh_use_file_order) */
    sg_buffer ordered_index_buffer;
    /* the shadow pass's indices: each vertex replaced by the first with its place, joints, and
       weights, which is all a depth pass reads (a hard edge's or a seam's copies drawn once);
       SG_INVALID_ID where that isn't fewer vertices, or not made yet (wgf_gfx_priv_mesh_upload) */
    sg_buffer shadow_index_buffer;
    /* its normals smoothed over each place, for an outline's line: SG_INVALID_ID until it is outlined, and made
       again as `written` isn't `smoothed` (wgf_gfx_outline.c) */
    sg_buffer smooth_normal_buffer;
    unsigned smoothed;
    /* a mesh made from numbers changed in place (wgf_mesh_set_positions, ...): its vertices
       changed since they were last sent, its tangents to make again before they are, and
       its vertex buffer one the GPU expects to change (made so by its first change), last
       written in frame `written` (the GPU accepts one write a frame) */
    bool changed, tangents_stale, dynamic;
    unsigned written;
} wgf_gfx_priv_mesh_record_primitive_t;

/* A light a file's node carries (KHR_lights_punctual): what a model's tree creates a light
 * actor from. */
typedef struct wgf_gfx_priv_mesh_light_t {
    int type;        /* wgf_light_type_t */
    float color[3];  /* linear */
    float intensity; /* as the file specifies it */
    float range;     /* 0: none */
    float inner, outer; /* a spot's cone, radians */
} wgf_gfx_priv_mesh_light_t;

/* A file's node, its tree depth first, each node's parent before it: what a model of the
 * file creates an actor from (wgf_model.h). */
typedef struct wgf_gfx_priv_mesh_node_t {
    char *name;
    int parent; /* -1: the file's top */
    wgf_vec3_t position;
    wgf_quat_t rotation;
    wgf_vec3_t scale;
    int mesh;  /* what it shows, into the file's meshes; -1 none: a plain actor */
    int light; /* into the file's lights; -1 none */
    int skin;  /* the skin placing its mesh's skinned primitives, into the file's skins; -1 none */
} wgf_gfx_priv_mesh_node_t;

/* A file's skin: its joints, each a node of the file's (-1: one outside its tree, the
 * identity), with its inverse bind matrix; and what bounds the skin in any pose, made as the
 * file is read (libwgt's joint bounds): each joint's place in the bind pose, in the skinned
 * vertices' space, and how far the vertices it weights reach from there (-1: it weights
 * none). A pose's joint matrix moves a center and scales its radius by its longest axis. */
#define WGF_GFX_PRIV_MESH_MAX_JOINTS 256
typedef struct wgf_gfx_priv_mesh_skin_t {
    int joint_count;
    int *joints;
    wgf_mat4_t *inverse_bind;
    wgf_vec3_t *centers;
    float *radii;
} wgf_gfx_priv_mesh_skin_t;

/* An animation's channel: one node's translation, rotation, or scale over time, its keys'
 * times (seconds, non-decreasing) and values (3 floats a key, a rotation's 4; a cubic
 * spline's each an in-tangent, the value, and an out-tangent). */
enum { WGF_GFX_PRIV_MESH_PATH_TRANSLATION, WGF_GFX_PRIV_MESH_PATH_ROTATION, WGF_GFX_PRIV_MESH_PATH_SCALE };
enum { WGF_GFX_PRIV_MESH_LERP_LINEAR, WGF_GFX_PRIV_MESH_LERP_STEP, WGF_GFX_PRIV_MESH_LERP_CUBIC };
typedef struct wgf_gfx_priv_mesh_channel_t {
    int node; /* into the file's nodes */
    int path, interpolation;
    int key_count;
    float *times, *values;
    /* one key, its node's rest (each number as near as the loader takes a key to be the same):
       the clip leaves the node as its file has it, so sampling skips the channel where the clip
       is its own file's */
    bool at_rest;
    /* a linear rotation with two keys far apart (more than 30 degrees): slerped, not nlerped */
    bool slerp;
} wgf_gfx_priv_mesh_channel_t;

/* A file's animation (a clip): its name ("" for none), its length (its last key's time), and
 * its channels. */
typedef struct wgf_gfx_priv_mesh_animation_t {
    char *name;
    float duration;
    wgf_gfx_priv_mesh_channel_t *channels;
    int channel_count;
} wgf_gfx_priv_mesh_animation_t;

/* An event at a time of a file's clip, the file's own or added in code
 * (wgf_mesh_add_animation_event), stored by the clip's name, so a file loaded again keeps one
 * added in code on the clip of that name. */
#define WGF_GFX_PRIV_MESH_EVENT_NAME_MAX 64 /* a clip's name and an event's, with their ends */
typedef struct wgf_gfx_priv_mesh_event_t {
    char clip[WGF_GFX_PRIV_MESH_EVENT_NAME_MAX], name[WGF_GFX_PRIV_MESH_EVENT_NAME_MAX];
    float time;
    bool from_file; /* read from the file, so replaced as it loads again */
} wgf_gfx_priv_mesh_event_t;

typedef struct wgf_gfx_priv_mesh_record_t {
    wgf_core_priv_resource_t resource; /* first: the resource core's (status, path, references) */
    char key[WGF_GFX_PRIV_MESH_KEY_MAX]; /* a generated mesh's parameters, which find it again; "" for any other */
    const char *shape;                 /* what it was made as ("cube"), and with what: its call's parameters */
    float params[4];
    int param_count;
    wgf_gfx_priv_mesh_record_primitive_t *primitives;
    int primitive_count;
    wgf_material_t *materials; /* one a slot, referenced */
    int material_count;
    wgf_vec3_t bounds_min, bounds_max;
    wgf_gfx_priv_mesh_node_t *nodes; /* a file's; NULL for a mesh made in code */
    int node_count;
    /* A file's meshes, one a glTF mesh, each a mesh of its own (READY, its primitives, the
     * file's materials), referenced: the nodes showing one share it. The file's own record
     * doesn't have primitives. */
    wgf_mesh_t *parts;
    int part_count;
    wgf_gfx_priv_mesh_light_t *lights;
    int light_count;
    wgf_gfx_priv_mesh_skin_t *skins;
    int skin_count;
    wgf_gfx_priv_mesh_animation_t *animations;
    int animation_count;
    unsigned char *animated; /* a node at a time, whether any animation moves it; NULL with none */
    /* its clips' events by their times, then in the order they were added: not freed with what the file made,
       since those added in code are retained when the file loads again; freed with the mesh */
    wgf_gfx_priv_mesh_event_t *events;
    int event_count;
    /* the node carrying its clips' travel (wgf_mesh_set_root_node): its name as set in code, retained
       when the file loads again, "" for the file's own; and the node, looked for once: its number
       and 1, -1 for none, 0 not looked for */
    char root_name[64];
    int root_node;
    /* The images inside a file, made textures, by their place in it (0 for one not made, or in a file of
     * its own), not referenced (its materials retain them): what a GPU context restored reads again. */
    wgf_texture_t *images;
    int image_count;
    /* a file's box as its nodes are at rest, its skins posed by them, in its root's space: made as a
       model of it first casts a blob (wgf_gfx_shadow.c), again when the file is loaded again */
    bool rest_known;
    wgf_vec3_t rest_min, rest_max;
    bool from_file; /* made by wgf_mesh_create: a model of it is its file's tree */
    bool from_numbers; /* made by wgf_mesh_create_triangles or _heightmap: changed in place */
} wgf_gfx_priv_mesh_record_t;

/* The meshes' pool made and their part installed, once; false out of memory. */
bool wgf_gfx_priv_mesh_ensure_pool(void);
/* A mesh's record, without logging; NULL for a handle that isn't a mesh. */
wgf_gfx_priv_mesh_record_t *wgf_gfx_priv_mesh_record(wgf_mesh_t mesh);
/* What a mesh from a path loads through, set by glTF's file (its only reference), and
 * what sends a file's images again when the GPU's context is restored (its file's images
 * read again: `load_again`, for each file mesh READY with images). */
void wgf_gfx_priv_mesh_set_loader(const wgf_core_priv_loader_t *loader, void (*load_again)(wgf_mesh_t file));
/* A primitive's buffers made on the GPU: false when it didn't accept them. */
bool wgf_gfx_priv_mesh_upload(wgf_gfx_priv_mesh_record_primitive_t *primitive);
/* A READY mesh of `count` primitives (the array and what it contains taken) drawn with
 * `materials` (each referenced), not shared by a key: one of a file's meshes. 0 (logged) out
 * of memory or room, the primitives freed. */
wgf_mesh_t wgf_gfx_priv_mesh_create_from(wgf_gfx_priv_mesh_record_primitive_t *primitives, int count,
                                         const wgf_material_t *materials, int material_count);
/* What two meshes draw, traded: their primitives, materials, and bounds (a file's mesh
 * loaded again retains each of its meshes' handles, given the new one's triangles). */
void wgf_gfx_priv_mesh_swap(wgf_mesh_t a, wgf_mesh_t b);
/* An event added to `record`, at `time` of its clip named `clip`, whether or not it has it already.
 * False out of memory, or where either name is "" or too long for one. */
bool wgf_gfx_priv_mesh_add_event(wgf_gfx_priv_mesh_record_t *record, const char *clip, float time, const char *name,
                                 bool from_file);
/* Everything a record (or a load's record, not yet the mesh's) contains, released. */
void wgf_gfx_priv_mesh_free_data(wgf_gfx_priv_mesh_record_t *record);

#endif
