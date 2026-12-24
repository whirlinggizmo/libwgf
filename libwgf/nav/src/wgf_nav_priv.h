#ifndef WGF_NAV_PRIV_H
#define WGF_NAV_PRIV_H

#include <stdbool.h>
#include <stdint.h>

#include "wgf_core_resource_priv.h"
#include "wgf_nav_build_priv.h"
#include "wgf_navmesh.h"

#ifdef __cplusplus
extern "C" {
#endif

/* nav's own (wgf_navmesh.h): a navmesh's record (wgf_nav.c), Recast's build from triangles
 * (wgf_nav_recast.cpp), reached through a hook set by the first actor added (wgf_nav_actor.c), so an
 * application that never adds one doesn't link Recast, and Detour's queries (wgf_nav_detour.cpp);
 * and the agents (wgf_nav_agent.h, wgf_nav_agent.c), steered by DetourCrowd (wgf_nav_crowd.cpp), linked by
 * an application that adds one. */

#define WGF_NAV_PRIV_ACTORS 16

typedef struct wgf_nav_priv_navmesh_t {
    wgf_core_priv_resource_t resource; /* first: the resource core's (status, path, references) */
    wgf_nav_priv_agent_t agent;
    float crowding; /* wgf_navmesh_set_crowding's */
    wgf_actor_t actors[WGF_NAV_PRIV_ACTORS];
    int actor_count;
    uint32_t signature; /* its actors' models and its agent, as last built; 0 before */
    void *detour;       /* Detour's navmesh and query (wgf_nav_detour.cpp), or NULL */
    uint32_t built;     /* how many times `detour` was replaced: its agents' places are found again */
    void *crowd;        /* its agents' crowd (wgf_nav_agent.c), or NULL; freed before `detour` */
} wgf_nav_priv_navmesh_t;

/* The navmesh `nav`, or NULL with a warning naming `caller` for a handle that isn't one. */
wgf_nav_priv_navmesh_t *wgf_nav_priv_navmesh_of_at(wgf_navmesh_t nav, const char *caller);

/* The navmesh `nav`, or NULL without a warning. */
wgf_nav_priv_navmesh_t *wgf_nav_priv_navmesh_of_silently(wgf_navmesh_t nav);

/* The agents' hook, set by the first agent added: frees a navmesh's crowd. */
void wgf_nav_priv_set_crowd_free(void (*crowd_free)(void *crowd));

/* The build's hook, set by the first actor added; the frame builds through it. */
void wgf_nav_priv_set_build(wgf_nav_priv_build_t build);

#ifdef __cplusplus
}
#endif

#endif
