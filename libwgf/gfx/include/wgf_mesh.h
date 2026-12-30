#ifndef WGF_MESH_H
#define WGF_MESH_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_handle.h"
#include "wgf_material.h"
#include "wgf_resource.h"
#include "wgf_vec3.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A mesh: a shape's triangles on the GPU, drawn by the models created from it (wgf_model.h).
 *
 * Each corner has a normal, texture coordinates, and a tangent, so any shading can light it.
 * Each of its parts is drawn with one of its material slots. A mesh is a resource
 * (wgf_resource.h): shared, reference counted, and referenced by its models.
 *
 * Generated meshes are shapes created in code.
 *
 * - They are ready at once, even before gfx starts, since they go to the GPU the first time
 *   they are drawn.
 * - They are centered on the origin, with y up, in units.
 * - They are shared by their parameters. The same shape requested again is the same mesh, with
 *   one more reference.
 * - A generated mesh never changes once created. To size a model differently, scale it, or create
 *   another mesh.
 * - Each has one material slot: white, not metallic, roughness 0.5. To draw a model of it with
 *   another material, see wgf_model_set_material.
 * - A create call returns 0 for a size of 0 or less (logged). Counts are clamped to their
 *   ranges.
 *
 * Other meshes:
 *
 * - A mesh from a file is a glTF file's (wgf_mesh_create, below).
 * - A mesh created from numbers is its own, never shared, and can be changed in place. That is an
 *   application's own triangles (wgf_mesh_create_triangles) or heights
 *   (wgf_mesh_create_heightmap).
 *
 *   plane     flat in x and z, facing +y. subdivisions: 0..256 more cells each way.
 *             Texture coordinates span it once
 *   cube      each face has its own corners (sharp edges), textured 0..1 per face
 *   sphere    rings 2..256 from pole to pole, segments 3..512 around. u runs around,
 *             v pole to pole
 *   cylinder  capped. segments 3..512 around
 *   cone      tip up, its base capped
 *   capsule   height from end to end (at least 2 x radius; less yields a sphere). rings
 *             run across both round ends
 *   torus     around y. radius is to the middle of the tube, thickness is the tube's
 *             radius. rings run around the ring, segments around the tube (3..512) */
typedef wgf_handle_t wgf_mesh_t;

WGF_API_CREATE wgf_mesh_t wgf_mesh_create_plane(float width, float length, int subdivisions);
WGF_API_CREATE wgf_mesh_t wgf_mesh_create_cube(float width, float height, float length);
WGF_API_CREATE wgf_mesh_t wgf_mesh_create_sphere(float radius, int rings, int segments);
WGF_API_CREATE wgf_mesh_t wgf_mesh_create_cylinder(float radius, float height, int segments);
WGF_API_CREATE wgf_mesh_t wgf_mesh_create_cone(float radius, float height, int segments);
WGF_API_CREATE wgf_mesh_t wgf_mesh_create_capsule(float radius, float height, int rings, int segments);
WGF_API_CREATE wgf_mesh_t wgf_mesh_create_torus(float radius, float thickness, int rings, int segments);

/* Creates a mesh of the application's own triangles, such as a road along a centerline, or a
 * terrain.
 *
 * - `positions`: the corners' positions, x, y, z each. `position_count` floats, a multiple
 *   of 3.
 * - `normals`: as many as the positions. With none, smooth normals are generated from the
 *   triangles.
 * - `uvs`: texture coordinates, u, v each. With none, they are 0, 0.
 * - `indices`: the triangles, as indices into the corners, three each, counterclockwise seen
 *   from the front. With none, the corners are taken in threes.
 * - A count of 0 means none, whatever its pointer.
 *
 * The mesh is ready at once, as a generated mesh is. It has one material slot: white, not
 * metallic, roughness 0.5. The arrays are copied.
 *
 * Returns 0 if the counts don't fit, or if an index is past the corners (logged). */
WGF_API_CREATE wgf_mesh_t wgf_mesh_create_triangles(const float *positions, int position_count, const float *normals,
                                             int normal_count, const float *uvs, int uv_count, const int *indices,
                                             int index_count);

/* Creates a terrain from a grid of heights, filled from any array a game creates.
 *
 * - Each row contains `columns` heights along x. The rows run along z, and there are
 *   `height_count` / `columns` of them.
 * - Each height is a corner. Its y is the height times `height`.
 * - The grid spans `width` in x and `length` in z, centered on the origin in both.
 * - Each cell is two triangles facing up (counterclockwise seen from +y). The corners are
 *   shared.
 * - Normals are smooth, generated from the triangles as wgf_mesh_create_triangles generates them.
 * - Texture coordinates span the grid once: u along x, v along z.
 *
 * It is a mesh created from numbers, as wgf_mesh_create_triangles's is. It is its own, ready at
 * once, and can be changed in place by the calls below.
 *
 * Returns 0 (logged) if:
 * - There are fewer than 2 columns or rows, or more than 4096 of either.
 * - `height_count` isn't a whole number of rows.
 * - `width` or `length` is 0 or less. */
WGF_API_CREATE wgf_mesh_t wgf_mesh_create_heightmap(const float *heights, int height_count, int columns, float width,
                                             float height, float length);

/* Changes a mesh created from numbers in place (wgf_mesh_create_triangles,
 * wgf_mesh_create_heightmap).
 *
 * Each call replaces the corners' positions, normals, texture coordinates, or colors from your
 * array, as many as the mesh has corners. The change goes to the GPU when the mesh is next
 * drawn. Its triangles stay as they are. Use it for a deformed terrain, water, or geometry
 * generated each frame.
 *
 * - The first change makes the mesh's vertices a buffer the GPU expects to change. A mesh
 *   never changed retains a buffer that isn't.
 * - The GPU accepts one change a frame. Of several changes in a frame, it draws the last, the
 *   next frame.
 *
 * Each call returns true when it changed the mesh. It returns false, and doesn't change anything:
 * - For a mesh not created from numbers. A generated shape is shared by its parameters, and a
 *   file's mesh is its file's.
 * - For a count that isn't the mesh's corners times 3 (positions and normals), 2 (texture
 *   coordinates), or 4 (colors). A count of 0 is allowed, and yields the default its create
 *   call provides (except for positions, below).
 *
 *   positions  x, y, z each. The mesh's box (wgf_mesh_get_bounds_min, _max) is computed
 *              again. A count of 0 is refused. Its normals stay as they were: set them,
 *              or make them smooth again with a count of 0
 *   normals    x, y, z each, unit length. 0: smooth, generated from the triangles as they are
 *   uvs        u, v each (both texture coordinate sets). 0: all 0, 0
 *   colors     red, green, blue, alpha each, 0..1 (clamped), as a wgf_color_t's channels
 *              are (sRGB, stored linear). The built-in shadings multiply the material's
 *              color by them, and a custom shader reads them as wgf_color. 0: white
 *
 * The tangents follow. A physics body created from the mesh (wgf_body3d.h) retains the shape it was
 * created with: create it again to collide with the new shape. */
WGF_API bool wgf_mesh_set_positions(wgf_mesh_t mesh, const float *positions, int position_count);
WGF_API bool wgf_mesh_set_normals(wgf_mesh_t mesh, const float *normals, int normal_count);
WGF_API bool wgf_mesh_set_uvs(wgf_mesh_t mesh, const float *uvs, int uv_count);
WGF_API bool wgf_mesh_set_colors(wgf_mesh_t mesh, const float *colors, int color_count);

/* Reads the corners of a mesh of one part.
 *
 * This works on any mesh of one part, including a generated shape's and a file's.
 *
 * - get_vertex_count returns how many corners it has. It returns 0 for a handle that isn't a
 *   READY mesh, and for a mesh of several parts or none, as a file's own mesh is.
 * - The others copy the corners' positions, normals, texture coordinates (set 0), or colors
 *   into your array, as many whole corners as fit. Colors are sRGB, as wgf_mesh_set_colors
 *   accepts them: a file's COLOR_0, or white where it doesn't have one.
 *
 * Each copy returns how many numbers it filled. */
WGF_API int wgf_mesh_get_vertex_count(wgf_mesh_t mesh);
WGF_API int wgf_mesh_get_positions(wgf_mesh_t mesh, float *positions, int position_count);
WGF_API int wgf_mesh_get_normals(wgf_mesh_t mesh, float *normals, int normal_count);
WGF_API int wgf_mesh_get_uvs(wgf_mesh_t mesh, float *uvs, int uv_count);
WGF_API int wgf_mesh_get_colors(wgf_mesh_t mesh, float *colors, int color_count);

/* Creates the mesh in a glTF file: a .gltf with its buffers and images beside it, or a .glb.
 *
 * It loads in the background, as a texture does (wgf_resource.h): PENDING, then READY or
 * FAILED. The asset part's search paths find it, and it is shared by its path.
 *
 * It reads all of the file's scene's nodes:
 * - Their meshes. Each glTF mesh is one mesh, shared by every node showing it. Each of its
 *   primitives has a material slot, with glTF's metallic-roughness material. Their textures
 *   load with it. An image in a file of its own is the texture of that path (wgf_texture_create),
 *   which every glTF file naming it shares; one inside the file is its own.
 * - Their names and places.
 * - The lights KHR_lights_punctual provides.
 *
 * A model of it (wgf_model_set_mesh) is the file's root. Once the mesh is READY, the file's
 * node tree becomes the model's children:
 * - A model of the mesh each node shows (wgf_model_get_mesh). Nodes sharing one mesh share
 *   one handle.
 * - A plain actor for a node without a mesh.
 * - Each named and placed as in the file, and found as any actor is (wgf_actor_find).
 * - A light under a node that carries one.
 *
 * The file's own mesh contains the tree and the materials, but not triangles. A model of a
 * PENDING mesh doesn't draw anything. A model of a FAILED one draws the placeholder checker on
 * a unit cube.
 *
 * The file's skins and animations are read too: a model of the mesh poses and plays them (see
 * wgf_model.h). Morph targets, cameras, and `extras` (a node's or the file's own data) are not
 * read, but for a clip's events (wgf_mesh_add_animation_event). A game's data beside its geometry is
 * a file of its own.
 *
 * glTF files are an optional part, enabled with wgf_app_enable_gltf (wgf_app.h).
 *
 * Returns 0 if glTF files aren't enabled (logged once), or `path` is empty, or isn't .gltf or
 * .glb (logged). */
WGF_API_CREATE wgf_mesh_t wgf_mesh_create(const char *path);

/* Creates one mesh of several, drawn with fewer draws.
 *
 * For example, a character's head, body, legs, and feet as one mesh, posed once and drawn as
 * few primitives.
 *
 * `meshes`, `count` of them (1 to 64), are glTF files' meshes or meshes created in code. Each is
 * retained until the merged mesh is created, so you may release them at once. The merged mesh is
 * PENDING until every one of them, and `skeleton`, is READY. Then it is created. It is FAILED if
 * one of them FAILED, or if the skeleton doesn't have a skin.
 *
 * Merging materials:
 * - Primitives whose materials differ only in base color become one primitive. Each color is
 *   multiplied into its vertices' colors, and drawn by a copy of the first material, made
 *   white.
 * - Any other difference separates them: shading, alpha, double sided, metal, roughness,
 *   emission, or a texture or its sampling.
 * - A custom material merges only with itself.
 *
 * With a `skeleton`, the merged mesh is a file's. The skeleton is a glTF file's mesh with a
 * skin, usually one of `meshes`.
 * - Its tree is the skeleton's nodes, with their names, places, and animations. A model of it
 *   is the file's root (wgf_model.h): its joints are actors, wgf_model_find_node finds a
 *   socket, and wgf_model_set_animations assigns it clips.
 * - The skeleton's own meshes are not drawn, except as pieces.
 * - Each piece's skinned primitives are bound to the skeleton's first skin, by their joints'
 *   names. A joint the skeleton hasn't follows its nearest ancestor the skeleton has. A vertex
 *   that doesn't follow a joint follows the skin's first joint.
 * - A piece bound in another bind pose is bound again to the skeleton's.
 * - A piece's primitive that isn't skinned follows the joint its node, or its nearest
 *   ancestor, is named as (a helmet under "Head"). It is placed as its file placed it under
 *   that node.
 * - A primitive that isn't under such a node, and a mesh created in code, stays where it is, under
 *   the root.
 *
 * With a `skeleton` of 0, the merged mesh is a plain one, without a tree. Every primitive is
 * placed where its file placed it at rest, and a skinned one at its bind pose.
 *
 * Lights, and a piece's own animations, aren't carried. A piece loaded again
 * (wgf_asset_reload) doesn't change the merged mesh.
 *
 * Returns 0 (logged) if there aren't any meshes or there are more than 64, if a handle isn't a
 * mesh, or if `skeleton` isn't a glTF file's mesh. */
WGF_API_CREATE wgf_mesh_t wgf_mesh_create_merged(const wgf_mesh_t *meshes, int count, wgf_mesh_t skeleton);

/* Returns how many materials the mesh has, and the material at a slot (wgf_material.h). A
 * file's material's values are read by name (wgf_material_get_vec4(material, "base_color"),
 * wgf_material_get_float(material, "roughness")).
 *
 * The mesh has one material a slot, and a generated mesh has one. The handle is borrowed: it
 * is valid while the mesh is. Changing it changes every model that draws the mesh with it.
 *
 * get_material returns 0 for a slot the mesh hasn't. */
WGF_API int wgf_mesh_get_material_count(wgf_mesh_t mesh);
WGF_API wgf_material_t wgf_mesh_get_material(wgf_mesh_t mesh, int slot);

/* Returns the box around the mesh in its own space: its least and greatest corner.
 *
 * Returns 0, 0, 0 for both while the mesh isn't READY, or if `mesh` isn't a mesh. */
WGF_API wgf_vec3_t wgf_mesh_get_bounds_min(wgf_mesh_t mesh);
WGF_API wgf_vec3_t wgf_mesh_get_bounds_max(wgf_mesh_t mesh);

/* Adds an event to one of a file's animations, or removes its events: a footstep, the moment an
 * attack hits. Each time a model playing the clip passes `time`, it passes the event's name
 * (wgf_model_pop_animation_event).
 *
 * - A file has events of its own: a clip's custom properties (its `extras`) named "event." and the
 *   event's name, each a time in seconds from the clip's start, or an array of them:
 *   `"extras": {"event.hit": 0.433, "event.step": [0.133, 0.667]}`. One outside the
 *   clip is left out (logged). A name is as the file writes it: its escaped letters aren't decoded.
 * - `animation` is the clip's number in the file (wgf_mesh_find_animation), and `time` is in seconds
 *   from its start. `name` is 63 bytes at most. A clip may have several events at one time, and
 *   the same event at several; one added again at the same time is the one already there.
 * - The events are the file's, so each model playing its clips, or obtaining them from it
 *   (wgf_model_set_animations), passes them. A merged mesh has those its skeleton's clips had.
 * - A file loaded again (wgf_asset_reload) has the events it is saved with, and keeps those added
 *   here, on the clip of the same name.
 *
 * remove removes the clip's events named `name`, the file's own too; NULL or "" removes each of its
 * events. It returns true if none had the name.
 *
 * Both return false if `mesh` isn't READY, or if `animation` isn't one of its clips or is a clip
 * without a name. add returns false too if `time` is outside the clip's length, or `name` is NULL,
 * empty, or longer than 63 bytes. */
WGF_API bool wgf_mesh_add_animation_event(wgf_mesh_t mesh, int animation, float time, const char *name);
WGF_API bool wgf_mesh_remove_animation_events(wgf_mesh_t mesh, int animation, const char *name);

/* Finds a file's animation by name (-1 for none), and returns its length in seconds (0 for none):
 * what wgf_model_find_animation and wgf_model_get_animation_duration return, without a model. */
WGF_API int wgf_mesh_find_animation(wgf_mesh_t mesh, const char *name);
WGF_API float wgf_mesh_get_animation_duration(wgf_mesh_t mesh, int animation);

/* Sets or gets the node whose movement is the travel of a file's animations, by name: "root" in a
 * file whose clips step ahead. Until it is set, or set to "", it is the top joint of the file's
 * first skin, or in a file without a skin, the top node its animations move. A file loaded again
 * (wgf_asset_reload) keeps it.
 *
 * set returns false if `mesh` isn't a READY file, or it doesn't have a node named `node`. get
 * returns "" for a file without one. */
WGF_API bool wgf_mesh_set_root_node(wgf_mesh_t mesh, const char *node);
WGF_API const char *wgf_mesh_get_root_node(wgf_mesh_t mesh);

/* Returns the root motion of `animation` by `seconds` from its start: how far it carries the model
 * across its own space, and how far it turns it about up, in radians (-pi to pi, counterclockwise
 * seen from above).
 *
 * It is worked out from the clip's data alone. It doesn't depend on what a model plays, a blend, a
 * fade, or the frame rate, and it doesn't require a model: a server that doesn't draw anything and
 * a client predicting it work out the same movement.
 *
 * The game moves the actor itself. Each tick, move its body by the difference from the last tick's
 * motion, turned as the actor is and scaled as the model is, and play the clip with its root held
 * (wgf_model_set_root_motion_held), so it isn't moved twice:
 *
 *     wgf_vec3_t now = wgf_mesh_get_root_motion(clips, lunge, time);
 *     wgf_vec3_t step = wgf_vec3_sub(now, last);
 *
 * - `seconds` is clamped to the clip's length. A clip that loops travels its whole motion again
 *   each time through: add the motion at its end as it wraps.
 * - y is the root's change of height. A held root still plays its height, so move the body by x and
 *   z alone.
 * - In a clip that turns, the motion is the model's own, about its origin: moved by it and turned by
 *   the turn, with its root held, the model shows what the clip does.
 * - The nodes above the root are taken at rest.
 *
 * Both return 0 if `mesh` isn't a READY file, `animation` isn't one of its clips, or `seconds`
 * isn't finite. */
WGF_API wgf_vec3_t wgf_mesh_get_root_motion(wgf_mesh_t mesh, int animation, float seconds);
WGF_API float wgf_mesh_get_root_turn(wgf_mesh_t mesh, int animation, float seconds);

#ifdef __cplusplus
}
#endif

#endif
