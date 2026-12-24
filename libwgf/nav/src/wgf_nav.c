#include "wgf_navmesh.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "mesh/wgf_gfx_soup_priv.h"
#include "wgf_core_handle_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_log.h"
#include "wgf_nav_priv.h"

/* Navmeshes (wgf_navmesh.h): a resource of a pool of its own ("nav.navmesh"), each the actors it
 * is built from and Detour's navmesh once built. A part of its own, installed by the first
 * navmesh: each frame it builds again each navmesh whose actors' models or agent changed, once
 * none of them is loading, through the build's hook (Recast's, set by the first actor added). */

static struct {
    bool ready;
    bool installed;
    wgf_core_priv_handle_pool_t pool;
    wgf_nav_priv_navmesh_t *navmeshes;
    wgf_nav_priv_build_t build;
    void (*crowd_free)(void *crowd);
} nav;

wgf_nav_priv_navmesh_t *wgf_nav_priv_navmesh_of_at(wgf_navmesh_t handle, const char *caller)
{
    uint16_t index;
    if (!nav.ready || !wgf_core_priv_handle_pool_resolve_at(&nav.pool, handle, &index, caller)) return NULL;
    return &nav.navmeshes[index];
}
wgf_nav_priv_navmesh_t *wgf_nav_priv_navmesh_of_silently(wgf_navmesh_t handle)
{
    uint16_t index;
    if (!nav.ready || !wgf_core_priv_handle_pool_resolve(&nav.pool, handle, &index)) return NULL;
    return &nav.navmeshes[index];
}
#define navmesh_of(...) wgf_nav_priv_navmesh_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

void wgf_nav_priv_set_build(wgf_nav_priv_build_t build)
{
    nav.build = build;
}

void wgf_nav_priv_set_crowd_free(void (*crowd_free)(void *crowd))
{
    nav.crowd_free = crowd_free;
}

/* Detour's navmesh let go of, and before it the crowd on it. */
static void drop_detour(wgf_nav_priv_navmesh_t *n)
{
    if (n->crowd != NULL) nav.crowd_free(n->crowd);
    n->crowd = NULL;
    wgf_nav_priv_detour_free(n->detour);
    n->detour = NULL;
    n->built++;
}

/* --- building ---------------------------------------------------------------- */

/* The navmesh's actors (the dead left out) and its agent, folded into one number; never 0. */
static uint32_t signature_of(wgf_nav_priv_navmesh_t *n)
{
    uint32_t s = 2166136261u, bits;
    int i, kept = 0;
    for (i = 0; i < n->actor_count; i++) {
        if (wgf_gfx_priv_actor_of_silently(n->actors[i]) == NULL) continue;
        n->actors[kept++] = n->actors[i];
        s = (s ^ wgf_gfx_priv_soup_signature(n->actors[i])) * 16777619u;
    }
    n->actor_count = kept;
    for (i = 0; i < 4; i++) {
        memcpy(&bits, &(&n->agent.radius)[i], sizeof(bits));
        s = (s ^ bits) * 16777619u;
    }
    return s != 0 ? s : 1;
}

/* `n` built again from its actors' triangles, in the world's space. */
static void build(wgf_nav_priv_navmesh_t *n, uint32_t signature)
{
    wgf_gfx_priv_soup_t soup;
    unsigned char *data = NULL;
    int *indices = NULL, size = 0, triangles, i;
    bool built = false;
    if (n->actor_count == 0) { /* its actors all destroyed: empty, without a path */
        drop_detour(n);
        n->signature = signature;
        n->resource.status = WGF_RESOURCE_STATUS_READY;
        return;
    }
    memset(&soup, 0, sizeof(soup));
    for (i = 0; i < n->actor_count; i++) wgf_gfx_priv_soup_gather(n->actors[i], wgf_mat4_identity(), &soup);
    if (soup.pending) { /* a model is loading: built once it is in */
        wgf_gfx_priv_soup_free(&soup);
        n->resource.status = WGF_RESOURCE_STATUS_PENDING;
        return;
    }
    n->signature = signature;
    indices = (int *)malloc(sizeof(int) * (size_t)(soup.index_count > 0 ? soup.index_count : 1));
    if (indices != NULL && soup.index_count >= 3) {
        for (i = 0; i < soup.index_count; i++) indices[i] = (int)soup.indices[i];
        built = nav.build(soup.points, soup.point_count, indices, soup.index_count / 3, &n->agent, &data, &size);
    }
    free(indices);
    triangles = soup.index_count / 3;
    wgf_gfx_priv_soup_free(&soup);
    drop_detour(n);
    n->detour = built ? wgf_nav_priv_detour_make(data, size) : NULL;
    if (n->detour == NULL) {
        wgf_log_error("wgf_navmesh: the navmesh couldn't be built from its actors' %d triangles: nothing an agent "
                      "of radius %g and height %g may walk",
                      triangles, (double)n->agent.radius, (double)n->agent.height);
    }
    n->resource.status = n->detour != NULL ? WGF_RESOURCE_STATUS_READY : WGF_RESOURCE_STATUS_FAILED;
}

static void update(float dt)
{
    uint16_t i;
    (void)dt;
    if (nav.build == NULL) return;
    for (i = 1; i < nav.pool.capacity; i++) {
        wgf_nav_priv_navmesh_t *n = &nav.navmeshes[i];
        uint32_t signature;
        if (!nav.pool.occupied[i] || (n->actor_count == 0 && n->signature == 0)) continue;
        signature = signature_of(n);
        if (signature != n->signature || n->resource.status == WGF_RESOURCE_STATUS_PENDING) build(n, signature);
    }
}

/* --- the resource ------------------------------------------------------------ */

static void free_navmesh(wgf_handle_t handle, void *record)
{
    wgf_nav_priv_navmesh_t *n = (wgf_nav_priv_navmesh_t *)record;
    (void)handle;
    drop_detour(n);
    n->actor_count = 0;
    n->signature = 0;
}

static wgf_core_priv_resource_kind_t resource_kind = {.create = "wgf_navmesh_create", .free = free_navmesh};

static void stop(void)
{
    if (nav.ready) {
        wgf_core_priv_resource_unregister(&nav.pool);
        wgf_core_priv_handle_pool_destroy(&nav.pool);
    }
    memset(&nav, 0, sizeof(nav));
}

static wgf_core_priv_part_t part = {.name = "navmeshes",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_NAVMESHES,
                                    .update = update,
                                    .stop = stop};

static bool ensure_started(void)
{
    if (nav.ready) return true;
    nav.ready = wgf_core_priv_handle_pool_init(&nav.pool, WGF_CORE_PRIV_HANDLE_KIND_NAVMESH, (void **)&nav.navmeshes,
                                               sizeof(wgf_nav_priv_navmesh_t), 4, 65535);
    if (!nav.ready) return false;
    wgf_core_priv_resource_register(&nav.pool, &resource_kind);
    if (!nav.installed) {
        wgf_core_priv_part_install(&part);
        nav.installed = true;
    }
    return true;
}

static wgf_navmesh_t create(void)
{
    wgf_navmesh_t handle;
    wgf_nav_priv_navmesh_t *n;
    if (!ensure_started()) return 0;
    handle = wgf_core_priv_resource_add(WGF_CORE_PRIV_HANDLE_KIND_NAVMESH);
    n = navmesh_of(handle);
    if (n == NULL) {
        wgf_log_error("wgf_navmesh_create: no room for another navmesh");
        return 0;
    }
    n->agent.radius = 0.4f;
    n->agent.height = 1.8f;
    n->agent.step_height = 0.4f;
    n->agent.max_slope = 45.0f;
    n->crowding = 1.0f;
    n->actor_count = 0;
    n->signature = 0;
    n->detour = NULL;
    n->crowd = NULL;
    return handle;
}

/* --- the public calls -------------------------------------------------------- */

wgf_navmesh_t wgf_navmesh_create(void)
{
    return wgf_core_priv_resource_own(create());
}

bool wgf_navmesh_set_agent(wgf_navmesh_t handle, float radius, float height, float step_height, float max_slope)
{
    wgf_nav_priv_navmesh_t *n = navmesh_of(handle);
    if (n == NULL) return false;
    if (!isfinite(radius) || !isfinite(height) || !isfinite(step_height) || radius <= 0.0f || height <= 0.0f ||
        step_height < 0.0f) {
        wgf_log_warn("wgf_navmesh_set_agent: radius %g, height %g, step height %g: each finite, the first two above 0",
                     (double)radius, (double)height, (double)step_height);
        return false;
    }
    if (!(max_slope >= 0.0f && max_slope <= 90.0f)) {
        wgf_log_warn("wgf_navmesh_set_agent: a max slope of %g degrees: from 0 up to 90", (double)max_slope);
        return false;
    }
    n->agent.radius = radius;
    n->agent.height = height;
    n->agent.step_height = step_height;
    n->agent.max_slope = max_slope;
    return true;
}

wgf_vec4_t wgf_navmesh_get_agent(wgf_navmesh_t handle)
{
    const wgf_nav_priv_navmesh_t *n = navmesh_of(handle);
    if (n == NULL) return wgf_vec4_make(0, 0, 0, 0);
    return wgf_vec4_make(n->agent.radius, n->agent.height, n->agent.step_height, n->agent.max_slope);
}

bool wgf_navmesh_set_crowding(wgf_navmesh_t handle, float distance)
{
    wgf_nav_priv_navmesh_t *n = navmesh_of(handle);
    if (n == NULL) return false;
    if (!isfinite(distance) || distance < 0.0f) {
        wgf_log_warn("wgf_navmesh_set_crowding: a distance of %g: finite, and not below 0", (double)distance);
        return false;
    }
    n->crowding = distance;
    return true;
}

float wgf_navmesh_get_crowding(wgf_navmesh_t handle)
{
    const wgf_nav_priv_navmesh_t *n = navmesh_of(handle);
    return n != NULL ? n->crowding : 0.0f;
}

int wgf_navmesh_find_path(wgf_navmesh_t handle, float from_x, float from_y, float from_z, float to_x, float to_y,
                          float to_z, float *points, int count)
{
    const wgf_nav_priv_navmesh_t *n = navmesh_of(handle);
    float from[3], to[3], reach[3];
    if (n == NULL || n->detour == NULL || points == NULL || count < 3) return 0;
    from[0] = from_x, from[1] = from_y, from[2] = from_z;
    to[0] = to_x, to[1] = to_y, to[2] = to_z;
    reach[0] = reach[2] = 2.0f * n->agent.radius;
    reach[1] = n->agent.height;
    return wgf_nav_priv_detour_path(n->detour, from, to, reach, points, count / 3);
}
