#include "wgf_app.h"

#include "wgf_app_enable_priv.h"
#include "wgf_ecs_enable_priv.h"

/* A file of its own: this call is what links the 2D arcade body's system, so an application that
 * doesn't make it doesn't carry any of it. */

bool wgf_app_enable_arcade2d(void)
{
    wgf_ecs_priv_enable_arcade2d();
    wgf_app_priv_set_enabled(WGF_APP_PRIV_ENABLED_ARCADE2D);
    return true;
}
