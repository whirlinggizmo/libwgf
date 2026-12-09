#include "wgf_app.h"

#include "wgf_app_enable_priv.h"
#include "wgf_physics3d_enable_priv.h"

/* A file of its own: this call is what links physics3d's vehicles, so an application that
 * doesn't make it doesn't carry any of it. */

bool wgf_app_enable_vehicles(void)
{
    wgf_physics3d_priv_enable_vehicles();
    wgf_app_priv_set_enabled(WGF_APP_PRIV_ENABLED_VEHICLES);
    return true;
}
