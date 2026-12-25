#include "wgf_mesh.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "material/wgf_gfx_material_priv.h"
#include "mesh/wgf_gfx_mesh_priv.h"
#include "mesh/wgf_gfx_mesh_record_priv.h"
#include "mesh/wgf_gfx_mesh_shapes_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "wgf_core_handle_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_log.h"
#include "wgf_core_format_priv.h"
#include "wgf_gfx_create_priv.h"

/* Meshes, libwgt's generated half: primitives made on the CPU, uploaded to the GPU the
 * first time they are drawn (so one can be made before gfx starts), reference counted,
 * and shared by their parameters, as wgrender's are: the same shape requested twice is
 * one mesh. Vertices are retained on the CPU after they're uploaded, as libwgt retains them
 * for picking (milestone 2.5's). A part, installed by the first mesh made; its stop at
 * gfx's frees every mesh, before the materials they retain. */

#define KEY_MAX WGF_GFX_PRIV_MESH_KEY_MAX

typedef wgf_gfx_priv_mesh_record_primitive_t primitive_t;
typedef wgf_gfx_priv_mesh_record_t mesh_t;

static bool pool_ready;
static wgf_core_priv_handle_pool_t pool;
static mesh_t *meshes;

static mesh_t *record_of_at(wgf_mesh_t mesh, const char *caller)
{
    uint16_t index;
    if (!pool_ready || !wgf_core_priv_handle_pool_resolve_at(&pool, mesh, &index, caller)) return NULL;
    return &meshes[index];
}
#define record_of(...) record_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

/* A primitive's GPU buffers let go of, to upload again. */
static void destroy_buffers(primitive_t *primitive)
{
    if (primitive->position_buffer.id != SG_INVALID_ID) sg_destroy_buffer(primitive->position_buffer);
    if (primitive->attribute_buffer.id != SG_INVALID_ID) sg_destroy_buffer(primitive->attribute_buffer);
    if (primitive->index_buffer.id != SG_INVALID_ID) sg_destroy_buffer(primitive->index_buffer);
    if (primitive->skin_buffer.id != SG_INVALID_ID) sg_destroy_buffer(primitive->skin_buffer);
    if (primitive->shadow_index_buffer.id != SG_INVALID_ID) sg_destroy_buffer(primitive->shadow_index_buffer);
    if (primitive->ordered_index_buffer.id != SG_INVALID_ID) sg_destroy_buffer(primitive->ordered_index_buffer);
    if (primitive->smooth_normal_buffer.id != SG_INVALID_ID) sg_destroy_buffer(primitive->smooth_normal_buffer);
    primitive->position_buffer.id = primitive->attribute_buffer.id = SG_INVALID_ID;
    primitive->index_buffer.id = primitive->skin_buffer.id = primitive->shadow_index_buffer.id = SG_INVALID_ID;
    primitive->ordered_index_buffer.id = primitive->smooth_normal_buffer.id = SG_INVALID_ID;
}

void wgf_gfx_priv_mesh_free_data(mesh_t *mesh_ptr)
{
    int i;
    for (i = 0; i < mesh_ptr->primitive_count; i++) {
        primitive_t *primitive = &mesh_ptr->primitives[i];
        destroy_buffers(primitive);
        free(primitive->vertices);
        free(primitive->indices);
        free(primitive->skin);
    }
    free(mesh_ptr->primitives);
    free(mesh_ptr->images);
    mesh_ptr->images = NULL;
    mesh_ptr->image_count = 0;
    mesh_ptr->root_node = 0; /* looked for again among the next file's */
    for (i = 0; i < mesh_ptr->material_count; i++) wgf_core_priv_resource_release(mesh_ptr->materials[i]);
    free(mesh_ptr->materials);
    for (i = 0; i < mesh_ptr->part_count; i++) { /* gone already at gfx's stop, when the pool frees all */
        if (wgf_gfx_priv_mesh_record(mesh_ptr->parts[i]) != NULL) wgf_core_priv_resource_release(mesh_ptr->parts[i]);
    }
    free(mesh_ptr->parts);
    mesh_ptr->parts = NULL;
    mesh_ptr->part_count = 0;
    for (i = 0; i < mesh_ptr->node_count; i++) free(mesh_ptr->nodes[i].name);
    free(mesh_ptr->nodes);
    free(mesh_ptr->lights);
    for (i = 0; i < mesh_ptr->skin_count; i++) {
        const wgf_gfx_priv_mesh_skin_t *skin = &mesh_ptr->skins[i];
        free(skin->joints);
        free(skin->inverse_bind);
        free(skin->centers);
        free(skin->radii);
    }
    free(mesh_ptr->skins);
    for (i = 0; i < mesh_ptr->animation_count; i++) {
        wgf_gfx_priv_mesh_animation_t *animation = &mesh_ptr->animations[i];
        int c;
        for (c = 0; c < animation->channel_count; c++) {
            free(animation->channels[c].times);
            free(animation->channels[c].values);
        }
        free(animation->channels);
        free(animation->name);
    }
    free(mesh_ptr->animations);
    free(mesh_ptr->animated);
    mesh_ptr->skins = NULL;
    mesh_ptr->animations = NULL;
    mesh_ptr->animated = NULL;
    mesh_ptr->skin_count = mesh_ptr->animation_count = 0;
    mesh_ptr->primitives = NULL;
    mesh_ptr->materials = NULL;
    mesh_ptr->nodes = NULL;
    mesh_ptr->lights = NULL;
    mesh_ptr->primitive_count = mesh_ptr->material_count = mesh_ptr->node_count = mesh_ptr->light_count = 0;
}

void wgf_gfx_priv_mesh_swap(wgf_mesh_t a, wgf_mesh_t b)
{
    mesh_t *a_ptr = wgf_gfx_priv_mesh_record(a), *b_ptr = wgf_gfx_priv_mesh_record(b);
    mesh_t held;
    if (a_ptr == NULL || b_ptr == NULL || a_ptr == b_ptr) return;
    held = *a_ptr;
    a_ptr->primitives = b_ptr->primitives;
    a_ptr->primitive_count = b_ptr->primitive_count;
    a_ptr->materials = b_ptr->materials;
    a_ptr->material_count = b_ptr->material_count;
    a_ptr->bounds_min = b_ptr->bounds_min;
    a_ptr->bounds_max = b_ptr->bounds_max;
    b_ptr->primitives = held.primitives;
    b_ptr->primitive_count = held.primitive_count;
    b_ptr->materials = held.materials;
    b_ptr->material_count = held.material_count;
    b_ptr->bounds_min = held.bounds_min;
    b_ptr->bounds_max = held.bounds_max;
}

/* What a mesh contains: its primitives (CPU and GPU), its materials, and a file's tree. */
static void free_mesh(wgf_handle_t mesh, void *record)
{
    mesh_t *mesh_ptr = (mesh_t *)record;
    (void)mesh;
    wgf_gfx_priv_mesh_free_data(mesh_ptr);
    free(mesh_ptr->events); /* set in code, and retained across loads: not the file's data */
    mesh_ptr->events = NULL;
    mesh_ptr->event_count = mesh_ptr->event_capacity = 0;
}

/* Its file side (the loader) is set by wgf_mesh_create, glTF's: a kind naming the loader
 * from the start would link cgltf into every application that creates a generated mesh. */
static const wgf_core_priv_loader_t *file_loader;

static const wgf_core_priv_loader_t *loader_of(const char *path)
{
    (void)path;
    return file_loader;
}

static wgf_core_priv_resource_kind_t resource_kind = {.create = "wgf_mesh_create", .free = free_mesh};
static void (*file_load_again)(wgf_mesh_t file); /* glTF's: a file's images read again */

void wgf_gfx_priv_mesh_set_loader(const wgf_core_priv_loader_t *loader, void (*load_again)(wgf_mesh_t file))
{
    file_loader = loader;
    file_load_again = load_again;
    resource_kind.loader = loader_of;
}

static void stop(void)
{
    if (!pool_ready) return;
    wgf_core_priv_resource_unregister(&pool);
    wgf_core_priv_handle_pool_destroy(&pool);
    meshes = NULL;
    pool_ready = false;
}

/* The GPU's context restored: every primitive's buffers dropped (sokol made them again
 * empty), so its next draw sends its vertices again, as its first did, from the copy every
 * mesh retains; a changing one made changing again. A file's images read again by glTF's file. */
static void restore(void)
{
    uint16_t i;
    int p;
    for (i = 1; pool_ready && i < pool.capacity; i++) {
        const wgf_mesh_t mesh = wgf_core_priv_handle_pool_handle_from_index(&pool, i);
        mesh_t *mesh_ptr = &meshes[i];
        if (mesh == 0) continue;
        for (p = 0; p < mesh_ptr->primitive_count; p++) {
            primitive_t *primitive = &mesh_ptr->primitives[p];
            destroy_buffers(primitive);
            primitive->changed = false;
            primitive->written = 0;
        }
    }
    for (i = 1; pool_ready && file_load_again != NULL && i < pool.capacity; i++) {
        const wgf_mesh_t mesh = wgf_core_priv_handle_pool_handle_from_index(&pool, i);
        if (mesh != 0 && meshes[i].image_count > 0) file_load_again(mesh); /* may add: index again after */
    }
}

static wgf_core_priv_part_t part = {.name = "meshes",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_MESHES,
                                    .restore = restore,
                                    .stop = stop};

bool wgf_gfx_priv_mesh_ensure_pool(void)
{
    if (!pool_ready) {
        pool_ready = wgf_core_priv_handle_pool_init(&pool, WGF_CORE_PRIV_HANDLE_KIND_MESH, (void **)&meshes,
                                                    sizeof(mesh_t), 16, 65535);
        if (pool_ready) wgf_core_priv_resource_register(&pool, &resource_kind);
    }
    if (pool_ready) wgf_core_priv_part_install(&part);
    return pool_ready;
}

wgf_gfx_priv_mesh_record_t *wgf_gfx_priv_mesh_record(wgf_mesh_t mesh)
{
    uint16_t index;
    if (!pool_ready || !wgf_core_priv_handle_pool_resolve(&pool, mesh, &index)) return NULL;
    return &meshes[index];
}

/* Tangents for normal mapping from triangle positions and texture coordinates
 * (per-vertex average, orthogonalized against the normal), in glTF's convention: the
 * tangent follows increasing u, and w is the bitangent sign, with bitangent =
 * cross(normal, tangent.xyz) * w pointing toward decreasing v (texture up). Vertices
 * without a usable texture mapping get any tangent perpendicular to their normal.
 * libwgt's (wgrender's wgri_model_generate_tangents). */
void wgf_gfx_priv_mesh_generate_tangents(const float *positions, const float *normals, const float *uvs,
                                        int vertex_count, const uint32_t *indices, int index_count, float *tangents)
{
    float *bitangents = (float *)calloc((size_t)vertex_count * 3, sizeof(float));
    int k, i, c, v;

    memset(tangents, 0, (size_t)vertex_count * 4 * sizeof(float));
    for (k = 0; bitangents != NULL && k + 2 < index_count; k += 3) {
        const uint32_t i0 = indices[k], i1 = indices[k + 1], i2 = indices[k + 2];
        float e1[3], e2[3], sdir[3], tdir[3], du1, dv1, du2, dv2, det;
        if ((int)i0 >= vertex_count || (int)i1 >= vertex_count || (int)i2 >= vertex_count) continue;
        for (c = 0; c < 3; c++) {
            e1[c] = positions[i1 * 3 + c] - positions[i0 * 3 + c];
            e2[c] = positions[i2 * 3 + c] - positions[i0 * 3 + c];
        }
        du1 = uvs[i1 * 2] - uvs[i0 * 2];
        dv1 = uvs[i1 * 2 + 1] - uvs[i0 * 2 + 1];
        du2 = uvs[i2 * 2] - uvs[i0 * 2];
        dv2 = uvs[i2 * 2 + 1] - uvs[i0 * 2 + 1];
        det = du1 * dv2 - du2 * dv1;
        if (det > -1e-12f && det < 1e-12f) continue;
        det = 1.0f / det;
        for (c = 0; c < 3; c++) {
            sdir[c] = (e1[c] * dv2 - e2[c] * dv1) * det;
            tdir[c] = (e2[c] * du1 - e1[c] * du2) * det;
        }
        for (v = 0; v < 3; v++) {
            const uint32_t at = indices[k + v];
            for (c = 0; c < 3; c++) {
                tangents[at * 4 + c] += sdir[c];
                bitangents[at * 3 + c] += tdir[c];
            }
        }
    }
    for (i = 0; i < vertex_count; i++) {
        const wgf_vec3_t n = wgf_vec3_make(normals[i * 3], normals[i * 3 + 1], normals[i * 3 + 2]);
        wgf_vec3_t t = wgf_vec3_make(tangents[i * 4], tangents[i * 4 + 1], tangents[i * 4 + 2]);
        const wgf_vec3_t b = bitangents != NULL
                                 ? wgf_vec3_make(bitangents[i * 3], bitangents[i * 3 + 1], bitangents[i * 3 + 2])
                                 : wgf_vec3_make(0, 0, 0);
        float w = 1.0f;
        t = wgf_vec3_sub(t, wgf_vec3_scale(n, wgf_vec3_dot(n, t)));
        if (wgf_vec3_dot(t, t) < 1e-12f) {
            /* no texture mapping here: any direction perpendicular to the normal */
            t = fabsf(n.x) < 0.9f ? wgf_vec3_make(1, 0, 0) : wgf_vec3_make(0, 1, 0);
            t = wgf_vec3_sub(t, wgf_vec3_scale(n, wgf_vec3_dot(n, t)));
        } else if (wgf_vec3_dot(wgf_vec3_cross(n, t), b) > 0.0f) {
            w = -1.0f; /* the normal map's up (green) points toward decreasing v: bitangent = -dP/dv */
        }
        t = wgf_vec3_normalize(t);
        tangents[i * 4] = t.x;
        tangents[i * 4 + 1] = t.y;
        tangents[i * 4 + 2] = t.z;
        tangents[i * 4 + 3] = w;
    }
    free(bitangents);
}

/* The generated mesh made with `key`, shared (one more reference), or 0. */
static wgf_mesh_t find_mesh(const char *key)
{
    uint16_t i;
    if (!pool_ready) return 0;
    for (i = 1; i < pool.capacity; i++) {
        const wgf_mesh_t mesh = wgf_core_priv_handle_pool_handle_from_index(&pool, i);
        if (mesh != 0 && meshes[i].key[0] != '\0' && strcmp(meshes[i].key, key) == 0) {
            wgf_core_priv_resource_retain(mesh);
            return mesh;
        }
    }
    return 0;
}

/* A mesh of generated geometry, under `key`: one primitive in the vertex layout every
 * shader expects, with generated tangents, both texture coordinate sets the same, white
 * vertex colors, and its bounds, and one material: white, not metallic, roughness 0.5.
 * Takes the shape's arrays. libwgt's (wgrender's create_generated). */
static wgf_mesh_t create_generated(const char *key, wgf_gfx_priv_mesh_shape_t *shape)
{
    const int count = shape->vertex_count;
    const size_t stride = WGF_GFX_PRIV_MESH_VERTEX_FLOATS;
    float *tangents = (float *)calloc((size_t)count * 4, sizeof(float));
    float *vertices = (float *)calloc((size_t)count * stride, sizeof(float));
    primitive_t *primitive = (primitive_t *)calloc(1, sizeof(primitive_t));
    wgf_material_t *materials = (wgf_material_t *)calloc(1, sizeof(wgf_material_t));
    wgf_vec3_t lo = wgf_vec3_make(1e30f, 1e30f, 1e30f), hi = wgf_vec3_make(-1e30f, -1e30f, -1e30f);
    wgf_mesh_t handle = 0;
    mesh_t *mesh_ptr = NULL;
    int i;

    if (tangents != NULL && vertices != NULL && primitive != NULL && materials != NULL) {
        handle = wgf_gfx_priv_mesh_ensure_pool() ? wgf_core_priv_resource_add(WGF_CORE_PRIV_HANDLE_KIND_MESH) : 0;
        mesh_ptr = record_of(handle);
    }
    if (mesh_ptr == NULL) {
        wgf_log_error("wgf_gfx_mesh: out of memory, or no room for another mesh");
        free(tangents);
        free(vertices);
        free(primitive);
        free(materials);
        wgf_gfx_priv_mesh_shape_free(shape);
        return 0;
    }
    wgf_gfx_priv_mesh_generate_tangents(shape->positions, shape->normals, shape->uvs, count, shape->indices,
                                        shape->index_count, tangents);
    for (i = 0; i < count; i++) {
        const float *p = &shape->positions[i * 3];
        float *v = &vertices[(size_t)i * stride];
        memcpy(v, p, 3 * sizeof(float));
        memcpy(v + 3, &shape->normals[i * 3], 3 * sizeof(float));
        memcpy(v + 6, &shape->uvs[i * 2], 2 * sizeof(float));
        memcpy(v + 8, &shape->uvs[i * 2], 2 * sizeof(float)); /* both texture coordinate sets */
        memcpy(v + 10, &tangents[i * 4], 4 * sizeof(float));
        v[14] = v[15] = v[16] = v[17] = 1.0f; /* white */
        lo = wgf_vec3_make(fminf(lo.x, p[0]), fminf(lo.y, p[1]), fminf(lo.z, p[2]));
        hi = wgf_vec3_make(fmaxf(hi.x, p[0]), fmaxf(hi.y, p[1]), fmaxf(hi.z, p[2]));
    }
    free(tangents);
    wgf_core_priv_format(mesh_ptr->key, sizeof(mesh_ptr->key), "%s", key);
    primitive->vertices = vertices;
    primitive->vertex_count = count;
    primitive->indices = shape->indices; /* the mesh's now */
    primitive->index_count = shape->index_count;
    primitive->bounds_min = lo;
    primitive->bounds_max = hi;
    mesh_ptr->primitives = primitive;
    mesh_ptr->primitive_count = 1;
    mesh_ptr->bounds_min = lo;
    mesh_ptr->bounds_max = hi;
    materials[0] = wgf_gfx_priv_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_float(materials[0], "metallic", 0.0f);
    wgf_material_set_float(materials[0], "roughness", 0.5f);
    mesh_ptr->materials = materials;
    mesh_ptr->material_count = materials[0] != 0 ? 1 : 0;
    shape->indices = NULL;
    wgf_gfx_priv_mesh_shape_free(shape);
    return handle;
}

/* A float's bits, in a key: the same sizes are the same key, and float formatting isn't linked. */
static unsigned bits_of(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return (unsigned)bits;
}

/* The mesh `key` names, shared, or made by `made` (false: a size of 0 or less), as
 * `name` with its call's `count` parameters (counts clamped). */
static wgf_mesh_t generate(const char *key, bool made, wgf_gfx_priv_mesh_shape_t *shape, const char *name,
                           const float *params, int count)
{
    const wgf_mesh_t existing = find_mesh(key);
    wgf_mesh_t mesh;
    mesh_t *mesh_ptr;
    if (existing != 0) {
        if (made) wgf_gfx_priv_mesh_shape_free(shape);
        return existing;
    }
    if (!made) {
        wgf_log_error("wgf_mesh_create_%s: its sizes are more than 0 (or it ran out of memory)", name);
        return 0;
    }
    mesh = create_generated(key, shape);
    mesh_ptr = record_of(mesh);
    if (mesh_ptr != NULL) {
        mesh_ptr->shape = name;
        memcpy(mesh_ptr->params, params, sizeof(float) * (size_t)count);
        mesh_ptr->param_count = count;
    }
    return mesh;
}

const char *wgf_gfx_priv_mesh_describe(wgf_mesh_t mesh, float params[4], int *count)
{
    const mesh_t *mesh_ptr = record_of(mesh);
    *count = 0;
    if (mesh_ptr == NULL || mesh_ptr->shape == NULL) return NULL;
    memcpy(params, mesh_ptr->params, sizeof(mesh_ptr->params));
    *count = mesh_ptr->param_count;
    return mesh_ptr->shape;
}

static int clamp_count(int value, int low, int high)
{
    return value < low ? low : (value > high ? high : value);
}

/* Smooth normals for a mesh's corners: each the sum of the faces' around it, weighted by
 * their areas (the cross product's length), made unit length; up for a corner with none. */
static void smooth_normals(const float *positions, int vertex_count, const uint32_t *indices, int index_count,
                           float *normals)
{
    int i;
    for (i = 0; i + 2 < index_count; i += 3) {
        const float *a = &positions[indices[i] * 3], *b = &positions[indices[i + 1] * 3],
                    *c = &positions[indices[i + 2] * 3];
        const wgf_vec3_t n = wgf_vec3_cross(wgf_vec3_make(b[0] - a[0], b[1] - a[1], b[2] - a[2]),
                                            wgf_vec3_make(c[0] - a[0], c[1] - a[1], c[2] - a[2]));
        int k;
        for (k = 0; k < 3; k++) {
            float *out = &normals[indices[i + k] * 3];
            out[0] += n.x;
            out[1] += n.y;
            out[2] += n.z;
        }
    }
    for (i = 0; i < vertex_count; i++) {
        float *n = &normals[i * 3];
        const float length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (length > 0.0f) {
            n[0] /= length;
            n[1] /= length;
            n[2] /= length;
        } else {
            n[0] = n[2] = 0.0f;
            n[1] = 1.0f;
        }
    }
}

/* A mesh made from numbers, of `shape` (taken): its own, never found by another's
 * parameters, and changed in place. */
static wgf_mesh_t create_from_numbers(wgf_gfx_priv_mesh_shape_t *shape)
{
    const wgf_mesh_t mesh = create_generated("", shape);
    mesh_t *mesh_ptr = record_of(mesh);
    if (mesh_ptr != NULL) mesh_ptr->from_numbers = true;
    return mesh;
}

wgf_mesh_t wgf_gfx_priv_mesh_create_triangles(const float *positions, int position_count, const float *normals,
                                     int normal_count, const float *uvs, int uv_count, const int *indices,
                                     int index_count)
{
    wgf_gfx_priv_mesh_shape_t shape;
    const int vertex_count = position_count / 3;
    int triangles, i;
    if (normal_count == 0) normals = NULL; /* a count of 0 is none, whatever the pointer (an empty array) */
    if (uv_count == 0) uvs = NULL;
    if (index_count == 0) indices = NULL;
    triangles = indices != NULL ? index_count : vertex_count;
    if (positions == NULL || position_count < 9 || position_count % 3 != 0 ||
        (normals != NULL && normal_count != position_count) || (normals == NULL && normal_count != 0) ||
        (uvs != NULL && uv_count != vertex_count * 2) || (uvs == NULL && uv_count != 0) ||
        (indices == NULL && index_count != 0) || triangles % 3 != 0 || triangles < 3) {
        wgf_log_error("wgf_mesh_create_triangles: counts that don't fit (positions in threes, normals as many, "
                      "texture coordinates in twos a corner, indices in threes)");
        return 0;
    }
    for (i = 0; indices != NULL && i < index_count; i++) {
        if (indices[i] < 0 || indices[i] >= vertex_count) {
            wgf_log_error("wgf_mesh_create_triangles: index %d is past the %d corners", indices[i], vertex_count);
            return 0;
        }
    }
    memset(&shape, 0, sizeof(shape));
    shape.vertex_count = vertex_count;
    shape.index_count = triangles;
    shape.positions = (float *)malloc(sizeof(float) * (size_t)position_count);
    shape.normals = (float *)calloc((size_t)position_count, sizeof(float));
    shape.uvs = (float *)calloc((size_t)vertex_count * 2, sizeof(float));
    shape.indices = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)triangles);
    if (shape.positions == NULL || shape.normals == NULL || shape.uvs == NULL || shape.indices == NULL) {
        wgf_log_error("wgf_mesh_create_triangles: out of memory");
        wgf_gfx_priv_mesh_shape_free(&shape);
        return 0;
    }
    memcpy(shape.positions, positions, sizeof(float) * (size_t)position_count);
    if (uvs != NULL) memcpy(shape.uvs, uvs, sizeof(float) * (size_t)uv_count);
    for (i = 0; i < triangles; i++) shape.indices[i] = indices != NULL ? (uint32_t)indices[i] : (uint32_t)i;
    if (normals != NULL) {
        memcpy(shape.normals, normals, sizeof(float) * (size_t)normal_count);
    } else {
        smooth_normals(shape.positions, vertex_count, shape.indices, triangles, shape.normals);
    }
    return create_from_numbers(&shape);
}

#define HEIGHTMAP_MAX 4096 /* corners a side: 16M corners at most */

wgf_mesh_t wgf_gfx_priv_mesh_create_heightmap(const float *heights, int height_count, int columns, float width,
                                     float height, float length)
{
    wgf_gfx_priv_mesh_shape_t shape;
    int rows, row, column, at;
    if (heights == NULL || columns < 2 || columns > HEIGHTMAP_MAX || height_count < columns * 2 ||
        height_count % columns != 0 || height_count / columns > HEIGHTMAP_MAX || !(width > 0.0f) ||
        !(length > 0.0f)) {
        wgf_log_error("wgf_mesh_create_heightmap: a grid of %d heights, %d a row: at least 2 rows and columns, at "
                      "most %d, whole rows, and a width and length more than 0",
                      height_count, columns, HEIGHTMAP_MAX);
        return 0;
    }
    rows = height_count / columns;
    memset(&shape, 0, sizeof(shape));
    shape.vertex_count = height_count;
    shape.index_count = (columns - 1) * (rows - 1) * 6;
    shape.positions = (float *)malloc(sizeof(float) * 3 * (size_t)height_count);
    shape.normals = (float *)calloc((size_t)height_count * 3, sizeof(float));
    shape.uvs = (float *)malloc(sizeof(float) * 2 * (size_t)height_count);
    shape.indices = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)shape.index_count);
    if (shape.positions == NULL || shape.normals == NULL || shape.uvs == NULL || shape.indices == NULL) {
        wgf_log_error("wgf_mesh_create_heightmap: out of memory");
        wgf_gfx_priv_mesh_shape_free(&shape);
        return 0;
    }
    for (row = 0; row < rows; row++) {
        for (column = 0; column < columns; column++) {
            const int corner = row * columns + column;
            const float u = (float)column / (float)(columns - 1), v = (float)row / (float)(rows - 1);
            shape.positions[corner * 3] = (u - 0.5f) * width;
            shape.positions[corner * 3 + 1] = heights[corner] * height;
            shape.positions[corner * 3 + 2] = (v - 0.5f) * length;
            shape.uvs[corner * 2] = u;
            shape.uvs[corner * 2 + 1] = v;
        }
    }
    at = 0;
    for (row = 0; row + 1 < rows; row++) {
        for (column = 0; column + 1 < columns; column++) {
            /* a, c along x, b, d a row on along z: a b c and c b d, counterclockwise from +y */
            const uint32_t a = (uint32_t)(row * columns + column), c = a + 1, b = a + (uint32_t)columns, d = b + 1;
            const uint32_t cell[6] = {a, b, c, c, b, d};
            memcpy(&shape.indices[at], cell, sizeof(cell));
            at += 6;
        }
    }
    smooth_normals(shape.positions, shape.vertex_count, shape.indices, shape.index_count, shape.normals);
    return create_from_numbers(&shape);
}

wgf_mesh_t wgf_gfx_priv_mesh_create_plane(float width, float length, int subdivisions)
{
    char key[KEY_MAX];
    wgf_gfx_priv_mesh_shape_t shape;
    subdivisions = clamp_count(subdivisions, 0, WGF_GFX_PRIV_MESH_MAX_SUBDIVISIONS);
    wgf_core_priv_format(key, sizeof(key), "plane %x %x %d", bits_of(width), bits_of(length), subdivisions);
    const float params[4] = {width, length, (float)subdivisions};
    const bool made = wgf_gfx_priv_mesh_shape_plane(width, length, subdivisions, &shape);
    return generate(key, made, &shape, "plane", params, 3);
}

wgf_mesh_t wgf_gfx_priv_mesh_create_cube(float width, float height, float length)
{
    char key[KEY_MAX];
    wgf_gfx_priv_mesh_shape_t shape;
    wgf_core_priv_format(key, sizeof(key), "cube %x %x %x", bits_of(width), bits_of(height), bits_of(length));
    const float params[4] = {width, height, length};
    return generate(key, wgf_gfx_priv_mesh_shape_cube(width, height, length, &shape), &shape, "cube", params, 3);
}

wgf_mesh_t wgf_gfx_priv_mesh_create_sphere(float radius, int rings, int segments)
{
    char key[KEY_MAX];
    wgf_gfx_priv_mesh_shape_t shape;
    rings = clamp_count(rings, WGF_GFX_PRIV_MESH_MIN_RINGS, WGF_GFX_PRIV_MESH_MAX_RINGS);
    segments = clamp_count(segments, WGF_GFX_PRIV_MESH_MIN_SEGMENTS, WGF_GFX_PRIV_MESH_MAX_SEGMENTS);
    wgf_core_priv_format(key, sizeof(key), "sphere %x %d %d", bits_of(radius), rings, segments);
    const float params[4] = {radius, (float)rings, (float)segments};
    return generate(key, wgf_gfx_priv_mesh_shape_sphere(radius, rings, segments, &shape), &shape, "sphere", params, 3);
}

wgf_mesh_t wgf_gfx_priv_mesh_create_cylinder(float radius, float height, int segments)
{
    char key[KEY_MAX];
    wgf_gfx_priv_mesh_shape_t shape;
    segments = clamp_count(segments, WGF_GFX_PRIV_MESH_MIN_SEGMENTS, WGF_GFX_PRIV_MESH_MAX_SEGMENTS);
    wgf_core_priv_format(key, sizeof(key), "cylinder %x %x %d", bits_of(radius), bits_of(height), segments);
    const float params[4] = {radius, height, (float)segments};
    const bool made = wgf_gfx_priv_mesh_shape_cylinder(radius, height, segments, &shape);
    return generate(key, made, &shape, "cylinder", params, 3);
}

wgf_mesh_t wgf_gfx_priv_mesh_create_cone(float radius, float height, int segments)
{
    char key[KEY_MAX];
    wgf_gfx_priv_mesh_shape_t shape;
    segments = clamp_count(segments, WGF_GFX_PRIV_MESH_MIN_SEGMENTS, WGF_GFX_PRIV_MESH_MAX_SEGMENTS);
    wgf_core_priv_format(key, sizeof(key), "cone %x %x %d", bits_of(radius), bits_of(height), segments);
    const float params[4] = {radius, height, (float)segments};
    return generate(key, wgf_gfx_priv_mesh_shape_cone(radius, height, segments, &shape), &shape, "cone", params, 3);
}

wgf_mesh_t wgf_gfx_priv_mesh_create_capsule(float radius, float height, int rings, int segments)
{
    char key[KEY_MAX];
    wgf_gfx_priv_mesh_shape_t shape;
    rings = clamp_count(rings, WGF_GFX_PRIV_MESH_MIN_RINGS, WGF_GFX_PRIV_MESH_MAX_RINGS);
    segments = clamp_count(segments, WGF_GFX_PRIV_MESH_MIN_SEGMENTS, WGF_GFX_PRIV_MESH_MAX_SEGMENTS);
    wgf_core_priv_format(key, sizeof(key), "capsule %x %x %d %d", bits_of(radius), bits_of(height), rings, segments);
    const float params[4] = {radius, height, (float)rings, (float)segments};
    const bool made = wgf_gfx_priv_mesh_shape_capsule(radius, height, rings, segments, &shape);
    return generate(key, made, &shape, "capsule", params, 4);
}

wgf_mesh_t wgf_gfx_priv_mesh_create_torus(float radius, float thickness, int rings, int segments)
{
    char key[KEY_MAX];
    wgf_gfx_priv_mesh_shape_t shape;
    rings = clamp_count(rings, WGF_GFX_PRIV_MESH_MIN_SEGMENTS, WGF_GFX_PRIV_MESH_MAX_SEGMENTS);
    segments = clamp_count(segments, WGF_GFX_PRIV_MESH_MIN_SEGMENTS, WGF_GFX_PRIV_MESH_MAX_SEGMENTS);
    wgf_core_priv_format(key, sizeof(key), "torus %x %x %d %d", bits_of(radius), bits_of(thickness), rings, segments);
    const float params[4] = {radius, thickness, (float)rings, (float)segments};
    const bool made = wgf_gfx_priv_mesh_shape_torus(radius, thickness, rings, segments, &shape);
    return generate(key, made, &shape, "torus", params, 4);
}

int wgf_mesh_get_material_count(wgf_mesh_t mesh)
{
    const mesh_t *mesh_ptr = record_of(mesh);
    return mesh_ptr != NULL ? mesh_ptr->material_count : 0;
}

wgf_material_t wgf_mesh_get_material(wgf_mesh_t mesh, int slot)
{
    const mesh_t *mesh_ptr = record_of(mesh);
    return mesh_ptr != NULL && slot >= 0 && slot < mesh_ptr->material_count ? mesh_ptr->materials[slot] : 0;
}

/* ------------------------------------------------- corners, in place ---- */

enum { AT_POSITION = 0, AT_NORMAL = 3, AT_UV = 6, AT_UV1 = 8, AT_TANGENT = 10, AT_COLOR = 14 };

/* The one part of a READY mesh of one, or NULL. */
static primitive_t *one_part_at(wgf_mesh_t mesh, const char *caller)
{
    mesh_t *mesh_ptr = record_of_at(mesh, caller);
    if (mesh_ptr == NULL || mesh_ptr->resource.status != WGF_RESOURCE_STATUS_READY || mesh_ptr->primitive_count != 1) {
        return NULL;
    }
    return &mesh_ptr->primitives[0];
}

/* The part of a mesh made from numbers that `count` numbers, `per` a corner, change (0 when
 * `empty` allows it), or NULL: the setters' refusals. */
static primitive_t *changing_at(wgf_mesh_t mesh, const float *values, int count, int per, bool empty,
                                const char *caller)
{
    mesh_t *mesh_ptr = record_of_at(mesh, caller);
    primitive_t *primitive;
    if (mesh_ptr == NULL || !mesh_ptr->from_numbers || mesh_ptr->primitive_count != 1) return NULL;
    primitive = &mesh_ptr->primitives[0];
    if (count == 0) return empty ? primitive : NULL;
    return values != NULL && (int64_t)count == (int64_t)primitive->vertex_count * per ? primitive : NULL;
}

/* `count` numbers into the vertices, `per` a corner from `offset`; a count of 0 writes `none`. */
static void write_corners(primitive_t *primitive, int offset, const float *values, int count, int per,
                          const float *none)
{
    int i;
    for (i = 0; i < primitive->vertex_count; i++) {
        memcpy(&primitive->vertices[(size_t)i * WGF_GFX_PRIV_MESH_VERTEX_FLOATS + (size_t)offset],
               count > 0 ? &values[(size_t)i * (size_t)per] : none, sizeof(float) * (size_t)per);
    }
    primitive->changed = true;
}

/* As many whole corners as fit in `count` numbers, `per` a corner from `offset`, out of the
 * mesh's one part; how many numbers. */
static int read_corners(const primitive_t *primitive, int offset, float *out, int count, int per)
{
    int corners, i;
    if (primitive == NULL || out == NULL || count <= 0) return 0;
    corners = count / per < primitive->vertex_count ? count / per : primitive->vertex_count;
    for (i = 0; i < corners; i++) {
        memcpy(&out[(size_t)i * (size_t)per],
               &primitive->vertices[(size_t)i * WGF_GFX_PRIV_MESH_VERTEX_FLOATS + (size_t)offset],
               sizeof(float) * (size_t)per);
    }
    return corners * per;
}

/* One of a part's attributes, `per` a corner from `offset`, copied out (NULL out of memory).
 * Zeroed first, so every float is set though read_corners fills it (GCC's -O3 for MinGW can't
 * see that it does, and warns). */
static float *copy_out(const primitive_t *primitive, int offset, int per)
{
    float *out = (float *)calloc((size_t)per * (size_t)primitive->vertex_count, sizeof(float));
    if (out != NULL) read_corners(primitive, offset, out, per * primitive->vertex_count, per);
    return out;
}

/* A changed part's tangents, made again from its positions, normals, and texture
 * coordinates, as it is sent to the GPU. */
static void remake_tangents(primitive_t *primitive)
{
    const int count = primitive->vertex_count;
    float *positions = copy_out(primitive, AT_POSITION, 3), *normals = copy_out(primitive, AT_NORMAL, 3);
    float *uvs = copy_out(primitive, AT_UV, 2), *tangents = (float *)malloc(sizeof(float) * 4 * (size_t)count);
    if (positions != NULL && normals != NULL && uvs != NULL && tangents != NULL) {
        wgf_gfx_priv_mesh_generate_tangents(positions, normals, uvs, count, primitive->indices,
                                            primitive->index_count, tangents);
        write_corners(primitive, AT_TANGENT, tangents, count * 4, 4, NULL);
        primitive->tangents_stale = false;
    }
    free(positions);
    free(normals);
    free(uvs);
    free(tangents);
}

bool wgf_mesh_set_positions(wgf_mesh_t mesh, const float *positions, int position_count)
{
    primitive_t *primitive = changing_at(mesh, positions, position_count, 3, false, WGF_CORE_PRIV_CALLER);
    mesh_t *mesh_ptr;
    wgf_vec3_t lo = wgf_vec3_make(1e30f, 1e30f, 1e30f), hi = wgf_vec3_make(-1e30f, -1e30f, -1e30f);
    int i;
    if (primitive == NULL) return false;
    write_corners(primitive, AT_POSITION, positions, position_count, 3, NULL);
    for (i = 0; i < primitive->vertex_count; i++) {
        const float *p = &positions[i * 3];
        lo = wgf_vec3_make(fminf(lo.x, p[0]), fminf(lo.y, p[1]), fminf(lo.z, p[2]));
        hi = wgf_vec3_make(fmaxf(hi.x, p[0]), fmaxf(hi.y, p[1]), fmaxf(hi.z, p[2]));
    }
    mesh_ptr = wgf_gfx_priv_mesh_record(mesh);
    primitive->bounds_min = mesh_ptr->bounds_min = lo;
    primitive->bounds_max = mesh_ptr->bounds_max = hi;
    primitive->tangents_stale = true;
    return true;
}

bool wgf_mesh_set_normals(wgf_mesh_t mesh, const float *normals, int normal_count)
{
    primitive_t *primitive = changing_at(mesh, normals, normal_count, 3, true, WGF_CORE_PRIV_CALLER);
    if (primitive == NULL) return false;
    if (normal_count == 0) { /* smooth, from the triangles as they are */
        float *positions = copy_out(primitive, AT_POSITION, 3);
        float *smooth = (float *)calloc((size_t)primitive->vertex_count * 3, sizeof(float));
        const bool made = positions != NULL && smooth != NULL;
        if (made) {
            smooth_normals(positions, primitive->vertex_count, primitive->indices, primitive->index_count, smooth);
            write_corners(primitive, AT_NORMAL, smooth, primitive->vertex_count * 3, 3, NULL);
        } else {
            wgf_log_error("wgf_mesh_set_normals: out of memory");
        }
        free(positions);
        free(smooth);
        if (!made) return false;
    } else {
        write_corners(primitive, AT_NORMAL, normals, normal_count, 3, NULL);
    }
    primitive->tangents_stale = true;
    return true;
}

bool wgf_mesh_set_uvs(wgf_mesh_t mesh, const float *uvs, int uv_count)
{
    static const float none[2] = {0.0f, 0.0f};
    primitive_t *primitive = changing_at(mesh, uvs, uv_count, 2, true, WGF_CORE_PRIV_CALLER);
    if (primitive == NULL) return false;
    write_corners(primitive, AT_UV, uvs, uv_count, 2, none);
    write_corners(primitive, AT_UV1, uvs, uv_count, 2, none); /* both sets */
    primitive->tangents_stale = true;
    return true;
}

static float clamp_unit(float value)
{
    return value > 0.0f ? (value < 1.0f ? value : 1.0f) : 0.0f; /* NaN: 0 */
}

static float linear_to_srgb(float c)
{
    return c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1.0f / 2.4f) - 0.055f;
}

bool wgf_mesh_set_colors(wgf_mesh_t mesh, const float *colors, int color_count)
{
    static const float white[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    primitive_t *primitive = changing_at(mesh, colors, color_count, 4, true, WGF_CORE_PRIV_CALLER);
    int i, c;
    if (primitive == NULL) return false;
    for (i = 0; i < primitive->vertex_count; i++) {
        float *out = &primitive->vertices[(size_t)i * WGF_GFX_PRIV_MESH_VERTEX_FLOATS + AT_COLOR];
        const float *in = color_count > 0 ? &colors[i * 4] : white;
        for (c = 0; c < 3; c++) out[c] = wgf_gfx_priv_srgb_to_linear(clamp_unit(in[c]));
        out[3] = clamp_unit(in[3]);
    }
    primitive->changed = true;
    return true;
}

int wgf_mesh_get_vertex_count(wgf_mesh_t mesh)
{
    const primitive_t *primitive = one_part_at(mesh, WGF_CORE_PRIV_CALLER);
    return primitive != NULL ? primitive->vertex_count : 0;
}

int wgf_mesh_get_positions(wgf_mesh_t mesh, float *positions, int position_count)
{
    return read_corners(one_part_at(mesh, WGF_CORE_PRIV_CALLER), AT_POSITION, positions, position_count, 3);
}

int wgf_mesh_get_normals(wgf_mesh_t mesh, float *normals, int normal_count)
{
    return read_corners(one_part_at(mesh, WGF_CORE_PRIV_CALLER), AT_NORMAL, normals, normal_count, 3);
}

int wgf_mesh_get_uvs(wgf_mesh_t mesh, float *uvs, int uv_count)
{
    return read_corners(one_part_at(mesh, WGF_CORE_PRIV_CALLER), AT_UV, uvs, uv_count, 2);
}

int wgf_mesh_get_colors(wgf_mesh_t mesh, float *colors, int color_count)
{
    const int filled = read_corners(one_part_at(mesh, WGF_CORE_PRIV_CALLER), AT_COLOR, colors, color_count, 4);
    int i;
    for (i = 0; i < filled; i++) {
        if (i % 4 != 3) colors[i] = linear_to_srgb(colors[i]); /* as they were given */
    }
    return filled;
}

/* ------------------------------------------------------------- internal ---- */

bool wgf_gfx_priv_mesh_retain(wgf_mesh_t mesh)
{
    if (record_of(mesh) == NULL) return false;
    wgf_core_priv_resource_retain(mesh);
    return true;
}

bool wgf_gfx_priv_mesh_get_bounds(wgf_mesh_t mesh, wgf_vec3_t *min, wgf_vec3_t *max)
{
    const mesh_t *mesh_ptr = record_of(mesh);
    if (mesh_ptr == NULL || mesh_ptr->resource.status != WGF_RESOURCE_STATUS_READY) return false;
    *min = mesh_ptr->bounds_min;
    *max = mesh_ptr->bounds_max;
    return true;
}

int wgf_gfx_priv_mesh_get_drawable(wgf_mesh_t mesh, wgf_resource_status_t *status, wgf_vec3_t *min, wgf_vec3_t *max)
{
    const mesh_t *mesh_ptr = record_of(mesh);
    *status = mesh_ptr != NULL ? mesh_ptr->resource.status : WGF_RESOURCE_STATUS_NONE;
    if (*status != WGF_RESOURCE_STATUS_READY) return 0;
    *min = mesh_ptr->bounds_min;
    *max = mesh_ptr->bounds_max;
    return mesh_ptr->primitive_count;
}

int wgf_gfx_priv_mesh_get_primitive_count(wgf_mesh_t mesh)
{
    const mesh_t *mesh_ptr = record_of(mesh);
    return mesh_ptr != NULL && mesh_ptr->resource.status == WGF_RESOURCE_STATUS_READY ? mesh_ptr->primitive_count : 0;
}

/* A vertex of a skinned primitive following one joint, its first: every other weight 0. */
static bool rigid_vertex(const primitive_t *primitive, uint32_t vertex)
{
    const float *weights = &primitive->skin[(size_t)vertex * WGF_GFX_PRIV_MESH_SKIN_FLOATS + 4];
    return weights[1] == 0.0f && weights[2] == 0.0f && weights[3] == 0.0f;
}

/* `primitive`'s indices, each vertex replaced by the first with its place and, skinned, its
 * joints and weights, compared to the bit: what a depth pass reads of a vertex, so a hard
 * edge's or a texture seam's copies are drawn once there (a robot's 7,218 vertices are 1,944
 * places). NULL where none is replaced, or out of memory. */
static uint32_t *welded(const primitive_t *primitive)
{
    const int count = primitive->vertex_count;
    unsigned size = 16, mask;
    int *table, i;
    uint32_t *out;
    bool fewer = false;
    while (size < 2u * (unsigned)count) size *= 2;
    mask = size - 1;
    table = (int *)calloc(size, sizeof(int)); /* a vertex's index + 1; 0 empty */
    out = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)(primitive->index_count > 0 ? primitive->index_count : 1));
    if (table == NULL || out == NULL) {
        free(table);
        free(out);
        return NULL;
    }
    for (i = 0; i < primitive->index_count; i++) {
        const uint32_t v = primitive->indices[i];
        const float *at = &primitive->vertices[(size_t)v * WGF_GFX_PRIV_MESH_VERTEX_FLOATS];
        const float *skin =
            primitive->skin != NULL ? &primitive->skin[(size_t)v * WGF_GFX_PRIV_MESH_SKIN_FLOATS] : NULL;
        uint32_t hash = 2166136261u, bits;
        unsigned slot;
        int k;
        for (k = 0; k < 3 + (skin != NULL ? WGF_GFX_PRIV_MESH_SKIN_FLOATS : 0); k++) { /* FNV-1a of their bits */
            memcpy(&bits, k < 3 ? &at[k] : &skin[k - 3], sizeof(bits));
            hash = (hash ^ bits) * 16777619u;
        }
        for (slot = hash & mask;; slot = (slot + 1) & mask) {
            const int first = table[slot] - 1;
            if (first < 0) {
                table[slot] = (int)v + 1;
                out[i] = v;
                break;
            }
            const float *first_at = &primitive->vertices[(size_t)first * WGF_GFX_PRIV_MESH_VERTEX_FLOATS];
            if (memcmp(first_at, at, 3 * sizeof(float)) == 0 &&
                (skin == NULL || memcmp(&primitive->skin[(size_t)first * WGF_GFX_PRIV_MESH_SKIN_FLOATS], skin,
                                        WGF_GFX_PRIV_MESH_SKIN_FLOATS * sizeof(float)) == 0)) {
                out[i] = (uint32_t)first;
                fewer = fewer || (uint32_t)first != v;
                break;
            }
        }
    }
    free(table);
    if (!fewer) {
        free(out);
        return NULL;
    }
    return out;
}

/* A skinned primitive's indices for the GPU: its triangles of rigid vertices first, each part in
 * its order, so a layer draws them without the joints' blend (wgf_gfx_model.glsl's
 * vs_skinned_rigid); how many those are into `rigid`. NULL out of memory: drawn as they are.
 * The order changes what a see-through part draws over itself, so one is drawn from its
 * indices in the file's order instead (wgf_gfx_priv_mesh_use_file_order). */
static uint32_t *rigid_first(const primitive_t *primitive, int *rigid)
{
    uint32_t *out = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)primitive->index_count);
    const int triangles = primitive->index_count / 3;
    int t, n = 0, pass;
    *rigid = 0;
    if (out == NULL) return NULL;
    for (pass = 0; pass < 2; pass++) {
        for (t = 0; t < triangles; t++) {
            const uint32_t *at = &primitive->indices[3 * t];
            const bool rigid_triangle = at[0] < (uint32_t)primitive->vertex_count &&
                                        at[1] < (uint32_t)primitive->vertex_count &&
                                        at[2] < (uint32_t)primitive->vertex_count && rigid_vertex(primitive, at[0]) &&
                                        rigid_vertex(primitive, at[1]) && rigid_vertex(primitive, at[2]);
            if (rigid_triangle == (pass == 0)) {
                memcpy(&out[n], at, sizeof(uint32_t) * 3);
                n += 3;
            }
        }
        if (pass == 0) *rigid = n;
    }
    for (t = 3 * triangles; t < primitive->index_count; t++) out[n++] = primitive->indices[t]; /* a broken tail */
    return out;
}

/* The primitive's buffers made; false (logged) when the GPU didn't accept them. */
/* The record's vertices as the GPU takes them (wgf_gfx_mesh_priv.h): their positions, 3 floats
 * a vertex, at `split`, then the rest of each. */
static void split_vertices(const primitive_t *primitive, float *split)
{
    const size_t count = (size_t)primitive->vertex_count;
    size_t v;
    for (v = 0; v < count; v++) {
        const float *at = &primitive->vertices[v * WGF_GFX_PRIV_MESH_VERTEX_FLOATS];
        memcpy(&split[v * 3], at, sizeof(float) * 3);
        memcpy(&split[count * 3 + v * WGF_GFX_PRIV_MESH_ATTRIBUTE_FLOATS], at + 3,
               sizeof(float) * WGF_GFX_PRIV_MESH_ATTRIBUTE_FLOATS);
    }
}

/* A skinned record's joints and weights packed (wgf_gfx_mesh_priv.h) into `out`. The weights'
 * rounding's remainder goes to the heaviest, so they sum to 255 as they summed to 1. */
static void pack_skin(const primitive_t *primitive, uint8_t *out)
{
    int v, k;
    for (v = 0; v < primitive->vertex_count; v++) {
        const float *from = &primitive->skin[(size_t)v * WGF_GFX_PRIV_MESH_SKIN_FLOATS];
        uint8_t *to = &out[(size_t)v * WGF_GFX_PRIV_MESH_SKIN_BYTES];
        int weights[4], sum = 0, heaviest = 0;
        for (k = 0; k < 4; k++) {
            const float joint = from[k] < 0.0f ? 0.0f : from[k] > 65535.0f ? 65535.0f : from[k];
            const uint16_t packed = (uint16_t)(joint + 0.5f);
            const float weight = from[4 + k] < 0.0f ? 0.0f : from[4 + k] > 1.0f ? 1.0f : from[4 + k];
            memcpy(&to[k * 2], &packed, sizeof(packed));
            weights[k] = (int)(weight * 255.0f + 0.5f);
            sum += weights[k];
            if (from[4 + k] > from[4 + heaviest]) heaviest = k;
        }
        if (sum > 0) weights[heaviest] += 255 - sum;
        for (k = 0; k < 4; k++) {
            to[8 + k] = (uint8_t)(weights[k] < 0 ? 0 : weights[k] > 255 ? 255 : weights[k]);
        }
    }
}

bool wgf_gfx_priv_mesh_upload(primitive_t *primitive)
{
    const size_t count = (size_t)primitive->vertex_count;
    const size_t position_size = sizeof(float) * 3 * count;
    const size_t attribute_size = sizeof(float) * WGF_GFX_PRIV_MESH_ATTRIBUTE_FLOATS * count;
    const unsigned frame = wgf_gfx_priv_render_get_last_frame() + 1; /* the frames ended: one write between two */
    sg_buffer_desc desc;
    float *split;
    if (primitive->position_buffer.id != SG_INVALID_ID && !primitive->changed) return true;
    if (primitive->tangents_stale) remake_tangents(primitive);
    if (primitive->position_buffer.id != SG_INVALID_ID && !primitive->dynamic) {
        /* its first change: made again as buffers the GPU expects to change (the draws
           already made with the old ones retain them until they are done) */
        sg_destroy_buffer(primitive->position_buffer);
        sg_destroy_buffer(primitive->attribute_buffer);
        primitive->position_buffer.id = primitive->attribute_buffer.id = SG_INVALID_ID;
        primitive->dynamic = true;
    }
    split = malloc(position_size + attribute_size + 1);
    if (split == NULL) {
        wgf_log_error("wgf_gfx_mesh: out of memory for a mesh's vertices");
        return false;
    }
    split_vertices(primitive, split);
    if (primitive->position_buffer.id != SG_INVALID_ID) { /* changed, and changing */
        if (primitive->written != frame &&
            wgf_gfx_priv_render_send_buffer(primitive->position_buffer, split, position_size) &&
            wgf_gfx_priv_render_send_buffer(primitive->attribute_buffer, split + 3 * count, attribute_size)) {
            primitive->written = frame;
            primitive->changed = false;
        }
        free(split);
        return true; /* written already this frame, or requested in a pass: the change goes the next */
    }
    memset(&desc, 0, sizeof(desc));
    desc.usage.vertex_buffer = true;
    if (primitive->dynamic) {
        desc.usage.copy_dst = true;
        desc.size = position_size;
        primitive->position_buffer = sg_make_buffer(&desc);
        desc.size = attribute_size;
        primitive->attribute_buffer = sg_make_buffer(&desc);
    } else {
        desc.data.ptr = split;
        desc.data.size = position_size;
        primitive->position_buffer = sg_make_buffer(&desc);
        desc.data.ptr = split + 3 * count;
        desc.data.size = attribute_size;
        primitive->attribute_buffer = sg_make_buffer(&desc);
    }
    primitive->changed = false;
    if (primitive->dynamic && sg_query_buffer_state(primitive->position_buffer) == SG_RESOURCESTATE_VALID &&
        sg_query_buffer_state(primitive->attribute_buffer) == SG_RESOURCESTATE_VALID) {
        if (wgf_gfx_priv_render_send_buffer(primitive->position_buffer, split, position_size) &&
            wgf_gfx_priv_render_send_buffer(primitive->attribute_buffer, split + 3 * count, attribute_size)) {
            primitive->written = frame;
        } else {
            primitive->changed = true; /* made in a pass: its vertices go the next frame */
        }
    }
    free(split);
    if (primitive->index_buffer.id == SG_INVALID_ID) {
        uint32_t *sorted = primitive->skin != NULL ? rigid_first(primitive, &primitive->rigid_index_count) : NULL;
        memset(&desc, 0, sizeof(desc));
        desc.usage.index_buffer = true;
        desc.data.ptr = sorted != NULL ? sorted : primitive->indices;
        desc.data.size = sizeof(uint32_t) * (size_t)primitive->index_count;
        primitive->index_buffer = sg_make_buffer(&desc);
        free(sorted);
    }
    if (primitive->shadow_index_buffer.id == SG_INVALID_ID && !primitive->dynamic) {
        uint32_t *shadow = welded(primitive); /* the GPU not accepting it: the shadow pass draws the other */
        if (shadow != NULL) {
            memset(&desc, 0, sizeof(desc));
            desc.usage.index_buffer = true;
            desc.data.ptr = shadow;
            desc.data.size = sizeof(uint32_t) * (size_t)primitive->index_count;
            primitive->shadow_index_buffer = sg_make_buffer(&desc);
            free(shadow);
        }
    }
    if (primitive->skin != NULL && primitive->skin_buffer.id == SG_INVALID_ID) {
        uint8_t *packed = malloc((size_t)WGF_GFX_PRIV_MESH_SKIN_BYTES * count + 1);
        if (packed == NULL) {
            wgf_log_error("wgf_gfx_mesh: out of memory for a mesh's joints");
            return false;
        }
        pack_skin(primitive, packed);
        memset(&desc, 0, sizeof(desc));
        desc.usage.vertex_buffer = true;
        desc.data.ptr = packed;
        desc.data.size = (size_t)WGF_GFX_PRIV_MESH_SKIN_BYTES * count;
        primitive->skin_buffer = sg_make_buffer(&desc);
        free(packed);
    }
    if (sg_query_buffer_state(primitive->position_buffer) != SG_RESOURCESTATE_VALID ||
        sg_query_buffer_state(primitive->attribute_buffer) != SG_RESOURCESTATE_VALID ||
        sg_query_buffer_state(primitive->index_buffer) != SG_RESOURCESTATE_VALID ||
        (primitive->skin != NULL && sg_query_buffer_state(primitive->skin_buffer) != SG_RESOURCESTATE_VALID)) {
        wgf_log_error("wgf_gfx_mesh: the GPU didn't accept a mesh's buffers");
        return false;
    }
    return true;
}

/* The buffer slots wgf_gfx_priv_mesh_layout and wgf_gfx_priv_mesh_bind agree on. */
enum { SLOT_POSITIONS, SLOT_ATTRIBUTES, SLOT_SKIN };

void wgf_gfx_priv_mesh_layout(sg_vertex_layout_state *layout, const int locations[WGF_GFX_PRIV_MESH_ATTR_COUNT])
{
    /* each attribute's buffer, format, and offset in it */
    static const struct {
        int slot;
        sg_vertex_format format;
        int offset;
    } attrs[WGF_GFX_PRIV_MESH_ATTR_COUNT] = {
        {SLOT_POSITIONS, SG_VERTEXFORMAT_FLOAT3, 0},  {SLOT_ATTRIBUTES, SG_VERTEXFORMAT_FLOAT3, 0},
        {SLOT_ATTRIBUTES, SG_VERTEXFORMAT_FLOAT2, 12}, {SLOT_ATTRIBUTES, SG_VERTEXFORMAT_FLOAT2, 20},
        {SLOT_ATTRIBUTES, SG_VERTEXFORMAT_FLOAT4, 28}, {SLOT_ATTRIBUTES, SG_VERTEXFORMAT_FLOAT4, 44},
        {SLOT_SKIN, SG_VERTEXFORMAT_USHORT4N, 0},     {SLOT_SKIN, SG_VERTEXFORMAT_UBYTE4N, 8},
    };
    static const int strides[3] = {(int)sizeof(float) * 3, (int)sizeof(float) * WGF_GFX_PRIV_MESH_ATTRIBUTE_FLOATS,
                                   WGF_GFX_PRIV_MESH_SKIN_BYTES};
    int a;
    for (a = 0; a < WGF_GFX_PRIV_MESH_ATTR_COUNT; a++) {
        if (locations[a] < 0) continue;
        layout->buffers[attrs[a].slot].stride = strides[attrs[a].slot];
        layout->attrs[locations[a]].buffer_index = attrs[a].slot;
        layout->attrs[locations[a]].format = attrs[a].format;
        layout->attrs[locations[a]].offset = attrs[a].offset;
    }
}

void wgf_gfx_priv_mesh_bind(sg_bindings *bindings, const wgf_gfx_priv_mesh_primitive_t *primitive,
                            const int locations[WGF_GFX_PRIV_MESH_ATTR_COUNT])
{
    int a;
    bindings->vertex_buffers[SLOT_POSITIONS] = primitive->positions;
    for (a = WGF_GFX_PRIV_MESH_ATTR_NORMAL; a <= WGF_GFX_PRIV_MESH_ATTR_COLOR0; a++) {
        if (locations[a] >= 0) bindings->vertex_buffers[SLOT_ATTRIBUTES] = primitive->attributes;
    }
    if (locations[WGF_GFX_PRIV_MESH_ATTR_JOINTS] >= 0) bindings->vertex_buffers[SLOT_SKIN] = primitive->skin;
    bindings->index_buffer = primitive->indices;
}

bool wgf_gfx_priv_mesh_get_primitive(wgf_mesh_t mesh, int index, wgf_gfx_priv_mesh_primitive_t *primitive)
{
    mesh_t *mesh_ptr = record_of(mesh);
    primitive_t *p;
    if (mesh_ptr == NULL || mesh_ptr->resource.status != WGF_RESOURCE_STATUS_READY || index < 0 ||
        index >= mesh_ptr->primitive_count || !wgf_gfx_priv_render_is_running()) {
        return false;
    }
    p = &mesh_ptr->primitives[index];
    if (!wgf_gfx_priv_mesh_upload(p)) return false;
    primitive->positions = p->position_buffer;
    primitive->attributes = p->attribute_buffer;
    primitive->indices = p->index_buffer;
    primitive->skin = p->skin_buffer;
    primitive->index_count = p->index_count;
    primitive->rigid_index_count = p->rigid_index_count;
    primitive->shadow_indices = !p->dynamic && sg_query_buffer_state(p->shadow_index_buffer) == SG_RESOURCESTATE_VALID
                                    ? p->shadow_index_buffer
                                    : (sg_buffer){SG_INVALID_ID};
    primitive->changing = p->dynamic;
    primitive->material = p->material;
    primitive->bounds_min = p->bounds_min;
    primitive->bounds_max = p->bounds_max;
    return true;
}

void wgf_gfx_priv_mesh_use_file_order(wgf_mesh_t mesh, int index, wgf_gfx_priv_mesh_primitive_t *primitive)
{
    mesh_t *mesh_ptr = record_of(mesh);
    primitive_t *p;
    if (primitive->rigid_index_count == 0 || primitive->rigid_index_count == primitive->index_count) return;
    if (mesh_ptr == NULL || index < 0 || index >= mesh_ptr->primitive_count) return;
    p = &mesh_ptr->primitives[index];
    if (p->ordered_index_buffer.id == SG_INVALID_ID) {
        sg_buffer_desc desc;
        memset(&desc, 0, sizeof(desc));
        desc.usage.index_buffer = true;
        desc.data.ptr = p->indices;
        desc.data.size = sizeof(uint32_t) * (size_t)p->index_count;
        p->ordered_index_buffer = sg_make_buffer(&desc);
    }
    if (sg_query_buffer_state(p->ordered_index_buffer) != SG_RESOURCESTATE_VALID) return; /* drawn as uploaded */
    primitive->indices = p->ordered_index_buffer;
    primitive->rigid_index_count = 0;
}

wgf_mesh_t wgf_gfx_priv_mesh_create_from(primitive_t *primitives, int count, const wgf_material_t *materials,
                                         int material_count)
{
    wgf_material_t *own = (wgf_material_t *)calloc((size_t)(material_count > 0 ? material_count : 1),
                                                   sizeof(wgf_material_t));
    const wgf_mesh_t handle = own != NULL && wgf_gfx_priv_mesh_ensure_pool()
                                  ? wgf_core_priv_resource_add(WGF_CORE_PRIV_HANDLE_KIND_MESH)
                                  : 0;
    mesh_t *mesh_ptr = record_of(handle);
    int i;
    if (mesh_ptr == NULL) {
        mesh_t lost;
        wgf_log_error("wgf_gfx_mesh: out of memory, or no room for another mesh");
        memset(&lost, 0, sizeof(lost));
        lost.primitives = primitives;
        lost.primitive_count = count;
        wgf_gfx_priv_mesh_free_data(&lost);
        free(own);
        return 0;
    }
    mesh_ptr->primitives = primitives;
    mesh_ptr->primitive_count = count;
    mesh_ptr->bounds_min = wgf_vec3_make(1e30f, 1e30f, 1e30f);
    mesh_ptr->bounds_max = wgf_vec3_make(-1e30f, -1e30f, -1e30f);
    for (i = 0; i < count; i++) {
        const wgf_vec3_t lo = primitives[i].bounds_min, hi = primitives[i].bounds_max;
        mesh_ptr->bounds_min = wgf_vec3_make(fminf(mesh_ptr->bounds_min.x, lo.x), fminf(mesh_ptr->bounds_min.y, lo.y),
                                             fminf(mesh_ptr->bounds_min.z, lo.z));
        mesh_ptr->bounds_max = wgf_vec3_make(fmaxf(mesh_ptr->bounds_max.x, hi.x), fmaxf(mesh_ptr->bounds_max.y, hi.y),
                                             fmaxf(mesh_ptr->bounds_max.z, hi.z));
    }
    for (i = 0; i < material_count; i++) {
        own[i] = materials[i];
        if (own[i] != 0) wgf_core_priv_resource_retain(own[i]);
    }
    mesh_ptr->materials = own;
    mesh_ptr->material_count = material_count;
    return handle;
}

const float *wgf_gfx_priv_mesh_get_vertices(wgf_mesh_t mesh, int *vertex_count)
{
    const mesh_t *mesh_ptr = record_of(mesh);
    const bool has = mesh_ptr != NULL && mesh_ptr->primitive_count > 0;
    *vertex_count = has ? mesh_ptr->primitives[0].vertex_count : 0;
    return has ? mesh_ptr->primitives[0].vertices : NULL;
}

bool wgf_gfx_priv_mesh_get_triangles(wgf_mesh_t mesh, int primitive, const float **vertices, int *vertex_count,
                                     const uint32_t **indices, int *index_count)
{
    const mesh_t *mesh_ptr = record_of(mesh);
    if (mesh_ptr == NULL || primitive < 0 || primitive >= mesh_ptr->primitive_count) return false;
    *vertices = mesh_ptr->primitives[primitive].vertices;
    *vertex_count = mesh_ptr->primitives[primitive].vertex_count;
    *indices = mesh_ptr->primitives[primitive].indices;
    *index_count = mesh_ptr->primitives[primitive].index_count;
    return *vertices != NULL && *indices != NULL;
}

const uint32_t *wgf_gfx_priv_mesh_get_indices(wgf_mesh_t mesh, int *index_count)
{
    const mesh_t *mesh_ptr = record_of(mesh);
    const bool has = mesh_ptr != NULL && mesh_ptr->primitive_count > 0;
    *index_count = has ? mesh_ptr->primitives[0].index_count : 0;
    return has ? mesh_ptr->primitives[0].indices : NULL;
}

/* ---- the application's creates: each its private function's result, its reference the
 * resource owner's where one is set (wgf_resource.h; WGF_API_CREATE) ---- */

wgf_mesh_t wgf_mesh_create_capsule(float radius, float height, int rings, int segments)
{
    return wgf_core_priv_resource_own(wgf_gfx_priv_mesh_create_capsule(radius, height, rings, segments));
}

wgf_mesh_t wgf_mesh_create_cone(float radius, float height, int segments)
{
    return wgf_core_priv_resource_own(wgf_gfx_priv_mesh_create_cone(radius, height, segments));
}

wgf_mesh_t wgf_mesh_create_cube(float width, float height, float length)
{
    return wgf_core_priv_resource_own(wgf_gfx_priv_mesh_create_cube(width, height, length));
}

wgf_mesh_t wgf_mesh_create_cylinder(float radius, float height, int segments)
{
    return wgf_core_priv_resource_own(wgf_gfx_priv_mesh_create_cylinder(radius, height, segments));
}

wgf_mesh_t wgf_mesh_create_heightmap(const float *heights, int height_count, int columns, float width, float height,
                                     float length)
{
    return wgf_core_priv_resource_own(
        wgf_gfx_priv_mesh_create_heightmap(heights, height_count, columns, width, height, length));
}

wgf_mesh_t wgf_mesh_create_plane(float width, float length, int subdivisions)
{
    return wgf_core_priv_resource_own(wgf_gfx_priv_mesh_create_plane(width, length, subdivisions));
}

wgf_mesh_t wgf_mesh_create_sphere(float radius, int rings, int segments)
{
    return wgf_core_priv_resource_own(wgf_gfx_priv_mesh_create_sphere(radius, rings, segments));
}

wgf_mesh_t wgf_mesh_create_torus(float radius, float thickness, int rings, int segments)
{
    return wgf_core_priv_resource_own(wgf_gfx_priv_mesh_create_torus(radius, thickness, rings, segments));
}

wgf_mesh_t wgf_mesh_create_triangles(const float *positions, int position_count, const float *normals,
                                     int normal_count, const float *uvs, int uv_count, const int *indices,
                                     int index_count)
{
    return wgf_core_priv_resource_own(
        wgf_gfx_priv_mesh_create_triangles(positions, position_count, normals, normal_count, uvs, uv_count, indices,
                                           index_count));
}
