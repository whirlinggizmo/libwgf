#ifndef WGF_NAV_BUILD_PRIV_H
#define WGF_NAV_BUILD_PRIV_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What nav's C asks of its C++ (wgf_nav_recast.cpp, wgf_nav_detour.cpp), in C's types alone, so the C++
 * sees only Recast, Detour, and this. */

typedef struct wgf_nav_priv_agent_t {
    float radius, height, step_height, max_slope;
} wgf_nav_priv_agent_t;

/* Recast's build: `triangle_count` triangles, three indices each into `points` (x, y, z each), to
 * one tile of Detour's data for `agent`, in `*data` (Detour's allocation) and `*size`. False where the build
 * fails or nothing is walkable (`*data` NULL then). */
typedef bool (*wgf_nav_priv_build_t)(const float *points, int point_count, const int *indices, int triangle_count,
                                     const wgf_nav_priv_agent_t *agent, unsigned char **data, int *size);
bool wgf_nav_priv_build(const float *points, int point_count, const int *indices, int triangle_count,
                        const wgf_nav_priv_agent_t *agent, unsigned char **data, int *size);

/* Detour's navmesh made from a tile's `data` (owned by it from then on, freed with it), with its
 * query; NULL where it can't be (`data` freed). */
void *wgf_nav_priv_detour_make(unsigned char *data, int size);
void wgf_nav_priv_detour_free(void *detour);
/* Its dtNavMesh and its dtNavMeshQuery, for a crowd on it (wgf_nav_crowd.cpp). */
void *wgf_nav_priv_detour_mesh(void *detour);
void *wgf_nav_priv_detour_query(void *detour);

/* A path's corners from `from` to `to`, each end moved onto the navmesh within `reach` (half the
 * box's size each way), into `points`, three floats each, at most `max` corners: their count, 0
 * where the start isn't near it. */
int wgf_nav_priv_detour_path(void *detour, const float from[3], const float to[3], const float reach[3],
                             float *points, int max);

#ifdef __cplusplus
}
#endif

#endif
