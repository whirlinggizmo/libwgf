#include "mesh/wgf_gfx_soup_priv.h"

#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "mesh/wgf_gfx_mesh_priv.h"
#include "wgf_resource.h"

/* A soup of triangles from models (wgf_gfx_soup_priv.h), moved here from physics3d's mesh body so
 * the ecs's mesh collider makes its triangles the same way. */

static bool grow(void **array, int *capacity, int need, size_t size)
{
    void *grown;
    int c = *capacity > 0 ? *capacity : 256;
    if (need <= *capacity) return true;
    while (c < need) c *= 2;
    grown = realloc(*array, size * (size_t)c);
    if (grown == NULL) return false;
    *array = grown;
    *capacity = c;
    return true;
}

/* Primitive `primitive` of `mesh`, placed by `place`, added to `soup`. */
static void add_primitive(wgf_mesh_t mesh, int primitive, wgf_mat4_t place, wgf_gfx_priv_soup_t *soup)
{
    const float *vertices = NULL;
    const uint32_t *indices = NULL;
    int vertex_count = 0, index_count = 0, i;
    uint32_t base;
    if (!wgf_gfx_priv_mesh_get_triangles(mesh, primitive, &vertices, &vertex_count, &indices, &index_count) ||
        vertex_count == 0 ||
        !grow((void **)&soup->points, &soup->point_capacity, 3 * (soup->point_count + vertex_count), sizeof(float)) ||
        !grow((void **)&soup->indices, &soup->index_capacity, soup->index_count + index_count, sizeof(uint32_t))) {
        return;
    }
    base = (uint32_t)soup->point_count;
    for (i = 0; i < vertex_count; i++) {
        const float *v = vertices + (size_t)i * WGF_GFX_PRIV_MESH_VERTEX_FLOATS;
        const wgf_vec3_t point = wgf_mat4_transform_point(place, wgf_vec3_make(v[0], v[1], v[2]));
        soup->points[3 * soup->point_count] = point.x;
        soup->points[3 * soup->point_count + 1] = point.y;
        soup->points[3 * soup->point_count + 2] = point.z;
        soup->point_count++;
    }
    for (i = 0; i < index_count; i++) soup->indices[soup->index_count++] = base + indices[i];
}

static void gather(wgf_actor_t actor, wgf_mat4_t into, wgf_gfx_priv_soup_t *soup, int depth)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
    int count, i, n;
    if (depth > 32 || actor_ptr == NULL) return;
    if (actor_ptr->type == WGF_ACTOR_KIND_MODEL && actor_ptr->as.model.mesh != 0 &&
        wgf_resource_get_status(actor_ptr->as.model.mesh) == WGF_RESOURCE_STATUS_PENDING) {
        soup->pending = true;
    }
    count = actor_ptr->type == WGF_ACTOR_KIND_MODEL && !actor_ptr->as.model.file_root
                ? wgf_gfx_priv_mesh_get_primitive_count(actor_ptr->as.model.mesh)
                : 0;
    if (count > 0) {
        const wgf_mat4_t place = wgf_mat4_mul(into, wgf_gfx_priv_actor_get_simulated_world(actor));
        for (i = 0; i < count; i++) add_primitive(actor_ptr->as.model.mesh, i, place, soup);
    }
    n = wgf_actor_get_child_count(actor);
    for (i = 0; i < n; i++) gather(wgf_actor_get_child(actor, i), into, soup, depth + 1);
}

void wgf_gfx_priv_soup_gather(wgf_actor_t actor, wgf_mat4_t into, wgf_gfx_priv_soup_t *soup)
{
    gather(actor, into, soup, 0);
}

void wgf_gfx_priv_soup_free(wgf_gfx_priv_soup_t *soup)
{
    free(soup->points);
    free(soup->indices);
    memset(soup, 0, sizeof(*soup));
}

/* The models at and under `actor`: their handles and whether each is READY, folded into one number. */
static uint32_t signature_of(wgf_actor_t actor, int depth)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_silently(actor);
    uint32_t s = 2166136261u;
    int i, n;
    if (actor_ptr == NULL || depth > 32) return s;
    if (actor_ptr->type == WGF_ACTOR_KIND_MODEL) {
        s = (s ^ (uint32_t)actor_ptr->as.model.mesh) * 16777619u;
        s = (s ^ (uint32_t)wgf_resource_get_status(actor_ptr->as.model.mesh)) * 16777619u;
    }
    n = wgf_actor_get_child_count(actor);
    for (i = 0; i < n; i++) s = (s ^ signature_of(wgf_actor_get_child(actor, i), depth + 1)) * 16777619u;
    return s;
}

uint32_t wgf_gfx_priv_soup_signature(wgf_actor_t actor)
{
    return signature_of(actor, 0);
}
