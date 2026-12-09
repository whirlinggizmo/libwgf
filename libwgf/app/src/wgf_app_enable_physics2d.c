#include "wgf_app.h"

#include "wgf_app_enable_priv.h"
#include "wgf_physics2d_enable_priv.h"

/* A file of its own: this call is what links physics2d, Box2D included, so an application that
 * doesn't make it doesn't carry any of it. */

bool wgf_app_enable_physics2d(void)
{
    wgf_physics2d_priv_enable();
    wgf_app_priv_set_enabled(WGF_APP_PRIV_ENABLED_PHYSICS2D);
    return true;
}
