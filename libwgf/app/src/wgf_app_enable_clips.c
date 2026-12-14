#include "wgf_app.h"

#include "wgf_app_enable_priv.h"
#include "wgf_gfx_enable_priv.h"

/* A file of its own: this call is what links the clips, so an application that doesn't make it
 * doesn't carry any of them. */

bool wgf_app_enable_clips(void)
{
    wgf_gfx_priv_enable_clips();
    wgf_app_priv_set_enabled(WGF_APP_PRIV_ENABLED_CLIPS);
    return true;
}
