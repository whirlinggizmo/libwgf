#include "wgf_app.h"

#include "wgf_app_enable_priv.h"
#include "wgf_gfx_enable_priv.h"

/* A file of its own: this call is what links the shadows, so an application that
 * doesn't make it doesn't carry any of it. */

bool wgf_app_enable_shadows(void)
{
    wgf_gfx_priv_enable_shadows();
    wgf_app_priv_set_enabled(WGF_APP_PRIV_ENABLED_SHADOWS);
    return true;
}
