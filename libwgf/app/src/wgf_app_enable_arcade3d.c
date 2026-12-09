#include "wgf_app.h"

#include "wgf_app_enable_priv.h"
#include "wgf_ecs_enable_priv.h"

/* A file of its own: this call is what links the 3D arcade body's system and box colliders'
 * meetings, so an application that doesn't make it doesn't carry any of it. */

bool wgf_app_enable_arcade3d(void)
{
    wgf_ecs_priv_enable_arcade3d();
    wgf_app_priv_set_enabled(WGF_APP_PRIV_ENABLED_ARCADE3D);
    return true;
}
