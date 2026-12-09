#include "wgf_app.h"

#include "wgf_app_enable_priv.h"
#include "wgf_physics3d_enable_priv.h"

/* A file of its own: this call is what links physics3d's characters, so an application that
 * doesn't make it doesn't carry any of it. */

bool wgf_app_enable_characters(void)
{
    wgf_physics3d_priv_enable_characters();
    wgf_app_priv_set_enabled(WGF_APP_PRIV_ENABLED_CHARACTERS);
    return true;
}
