#include "wgf_navmesh.h"

#include "actor/wgf_gfx_actor_priv.h"
#include "wgf_core_handle_priv.h"
#include "wgf_log.h"
#include "wgf_nav_priv.h"

/* A navmesh's actors (wgf_navmesh.h): a file of its own, the one that names Recast's build, so an
 * application that never adds an actor doesn't link Recast. */

bool wgf_navmesh_add_actor(wgf_navmesh_t nav, wgf_actor_t actor)
{
    wgf_nav_priv_navmesh_t *n = wgf_nav_priv_navmesh_of_at(nav, WGF_CORE_PRIV_CALLER);
    int i;
    if (n == NULL) return false;
    if (wgf_gfx_priv_actor_of_silently(actor) == NULL) {
        wgf_log_warn("wgf_navmesh_add_actor: %u isn't an actor", (unsigned)actor);
        return false;
    }
    for (i = 0; i < n->actor_count; i++) {
        if (n->actors[i] == actor) return true;
    }
    if (n->actor_count == WGF_NAV_PRIV_ACTORS) {
        wgf_log_warn("wgf_navmesh_add_actor: the navmesh has %d actors already", WGF_NAV_PRIV_ACTORS);
        return false;
    }
    wgf_nav_priv_set_build(wgf_nav_priv_build);
    n->actors[n->actor_count++] = actor;
    n->resource.status = WGF_RESOURCE_STATUS_PENDING; /* built at the next frame, once its models are in */
    return true;
}
