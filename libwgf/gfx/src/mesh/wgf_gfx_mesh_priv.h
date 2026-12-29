#ifndef WGF_GFX_MESH_PRIV_H
#define WGF_GFX_MESH_PRIV_H

#include <stdbool.h>
#include <stdint.h>

#include "sokol_gfx.h"
#include "wgf_mesh.h"
#include "wgf_vec3.h"

/* Meshes, for the layer's drawing: libwgt's, its generated meshes' half (glTF's comes
 * at milestone 2, step 6). A mesh is primitives, each its own triangles drawn with one
 * of the mesh's material slots. A vertex is wgrender's 18 floats, so one layout serves
 * every shader: position 3, normal 3, texture coordinates 2 and 2 (a second set),
 * tangent 4 (w the bitangent's sign), color 4. Indices are 32 bits. */

enum { WGF_GFX_PRIV_MESH_VERTEX_FLOATS = 18 };

/* A skinned primitive's vertex's 4 joints (as floats, into its skin's joints) and their 4
 * weights, summing to 1. */
enum { WGF_GFX_PRIV_MESH_SKIN_FLOATS = 8 };

/* The GPU's buffers of a primitive split what a pass reads: a buffer of positions (3 floats a
 * vertex), which is all a phone's GPU reads to sort triangles into its tiles and all the
 * shadow maps' pass reads; a buffer of the rest (WGF_GFX_PRIV_MESH_ATTRIBUTE_FLOATS a vertex,
 * from the normal on, in the vertex's order); and a skinned one's joints and weights packed
 * (WGF_GFX_PRIV_MESH_SKIN_BYTES a vertex): its 4 joints as 16-bit numbers (a shader reads each
 * as a fraction of 65535), then their 4 weights as bytes (255 the whole). A phone's GPU reads
 * vertices slowly: 50 skinned models of 7,669 vertices, lit and shadowed, took 33.1 ms a frame
 * on the moto g power 2021 with all of a vertex's floats in one buffer, and 28.8 split so. */
enum { WGF_GFX_PRIV_MESH_ATTRIBUTE_FLOATS = WGF_GFX_PRIV_MESH_VERTEX_FLOATS - 3 };
enum { WGF_GFX_PRIV_MESH_SKIN_BYTES = 12 };

/* What drawing a primitive requires: its buffers, uploaded the first time they're requested,
 * how many indices to draw (a skinned one's rigid triangles first), its material slot, and its
 * box in the mesh's space. */
typedef struct wgf_gfx_priv_mesh_primitive_t {
    sg_buffer positions, attributes, indices;
    sg_buffer skin; /* a skinned one's joints and weights; SG_INVALID_ID for one with none */
    int index_count;
    int rigid_index_count; /* a skinned one's first indices whose vertices follow one joint each */
    /* the shadow pass's: its indices, each vertex the first of its place (and joints and
       weights); SG_INVALID_ID where they are the same, or its vertices change */
    sg_buffer shadow_indices;
    bool changing; /* its vertices change in place (wgf_mesh_set_positions, ...) */
    int material;
    wgf_vec3_t bounds_min, bounds_max;
} wgf_gfx_priv_mesh_primitive_t;

/* One more reference to `mesh`; false when it isn't a mesh. */
bool wgf_gfx_priv_mesh_retain(wgf_mesh_t mesh);

/* The box around the whole mesh, in its own space; false when it isn't a ready mesh. */
bool wgf_gfx_priv_mesh_get_bounds(wgf_mesh_t mesh, wgf_vec3_t *min, wgf_vec3_t *max);

/* How many primitives it has (0 for a handle that isn't a ready mesh), and primitive
 * `index`, its buffers uploaded: false when it hasn't that one, gfx isn't running, or
 * the GPU didn't accept them. */
int wgf_gfx_priv_mesh_get_primitive_count(wgf_mesh_t mesh);
/* What a layer drawing it reads first, in one lookup: its status, and, READY, its bounds
 * (as get_bounds returns them) and how many primitives it has, returned; 0 otherwise. */
int wgf_gfx_priv_mesh_get_drawable(wgf_mesh_t mesh, wgf_resource_status_t *status, wgf_vec3_t *min, wgf_vec3_t *max);
bool wgf_gfx_priv_mesh_get_primitive(wgf_mesh_t mesh, int index, wgf_gfx_priv_mesh_primitive_t *primitive);
/* `primitive` (as get_primitive returned it) drawn from its indices in the file's order, all of
 * its triangles blended: for a see-through skinned part, whose rigid triangles drawn first would
 * change what it draws over itself. The buffer is made the first time one is drawn so; where it
 * can't be, `primitive` is left as it was. */
void wgf_gfx_priv_mesh_use_file_order(wgf_mesh_t mesh, int index, wgf_gfx_priv_mesh_primitive_t *primitive);

/* A vertex's attributes, in the vertex's order, then a skinned one's: a shader's locations of
 * them index wgf_gfx_priv_mesh_layout's `locations`. */
typedef enum wgf_gfx_priv_mesh_attr_t {
    WGF_GFX_PRIV_MESH_ATTR_POSITION,
    WGF_GFX_PRIV_MESH_ATTR_NORMAL,
    WGF_GFX_PRIV_MESH_ATTR_TEXCOORD0,
    WGF_GFX_PRIV_MESH_ATTR_TEXCOORD1,
    WGF_GFX_PRIV_MESH_ATTR_TANGENT,
    WGF_GFX_PRIV_MESH_ATTR_COLOR0,
    WGF_GFX_PRIV_MESH_ATTR_JOINTS,
    WGF_GFX_PRIV_MESH_ATTR_WEIGHTS,
    WGF_GFX_PRIV_MESH_ATTR_COUNT
} wgf_gfx_priv_mesh_attr_t;

/* The vertex buffers a primitive's layout may read: a caller's own come after them. */
#define WGF_GFX_PRIV_MESH_BUFFERS 3

/* `layout` reading a primitive's buffers as wgf_gfx_priv_mesh_bind binds them: `locations[a]` the
 * shader's location of attribute `a`, -1 for one it doesn't read. */
void wgf_gfx_priv_mesh_layout(sg_vertex_layout_state *layout, const int locations[WGF_GFX_PRIV_MESH_ATTR_COUNT]);

/* `primitive`'s buffers into `bindings`, as the layout of the same `locations` reads them
 * (its skin's only when the shader reads joints). */
void wgf_gfx_priv_mesh_bind(sg_bindings *bindings, const wgf_gfx_priv_mesh_primitive_t *primitive,
                            const int locations[WGF_GFX_PRIV_MESH_ATTR_COUNT]);

/* Tangents (4 floats a vertex) from positions, normals, and texture coordinates, in
 * glTF's convention. */
void wgf_gfx_priv_mesh_generate_tangents(const float *positions, const float *normals, const float *uvs,
                                        int vertex_count, const uint32_t *indices, int index_count, float *tangents);


/* What a generated mesh was made as -- "plane", "cube", "sphere", "cylinder", "cone",
 * "capsule", or "torus" -- and its create call's parameters after their clamps, in its
 * order, into `params` (how many: `count`); NULL for anything else. The ecs's dump writes
 * a model's mesh with it. */
const char *wgf_gfx_priv_mesh_describe(wgf_mesh_t mesh, float params[4], int *count);

/* For tests: primitive 0's vertices and indices as made, and how many of each; NULL
 * when it isn't a mesh. */
const float *wgf_gfx_priv_mesh_get_vertices(wgf_mesh_t mesh, int *vertex_count);
const uint32_t *wgf_gfx_priv_mesh_get_indices(wgf_mesh_t mesh, int *index_count);

/* Primitive `primitive`'s vertices (WGF_GFX_PRIV_MESH_VERTEX_FLOATS each) and indices, as
 * made, retained after they are uploaded: what physics makes a convex or mesh body of, a model's
 * mesh at a time. False for a primitive it hasn't. */
bool wgf_gfx_priv_mesh_get_triangles(wgf_mesh_t mesh, int primitive, const float **vertices, int *vertex_count,
                                     const uint32_t **indices, int *index_count);

#endif
