#include "wgf_app.h"

#include "wgf_app_enable_priv.h"

/* What the application enabled, until it exits: set by each enable (a file each,
 * wgf_app_enable_<part>.c, which links its part), read by the queries here, which don't. */
static bool enabled[WGF_APP_PRIV_ENABLED_COUNT];

void wgf_app_priv_set_enabled(wgf_app_priv_enabled_t part)
{
    enabled[part] = true;
}

bool wgf_app_is_arcade2d_enabled(void)
{
    return enabled[WGF_APP_PRIV_ENABLED_ARCADE2D];
}

bool wgf_app_is_arcade3d_enabled(void)
{
    return enabled[WGF_APP_PRIV_ENABLED_ARCADE3D];
}

bool wgf_app_is_bitmap_fonts_enabled(void)
{
    return enabled[WGF_APP_PRIV_ENABLED_BITMAP_FONTS];
}

bool wgf_app_is_characters_enabled(void)
{
    return enabled[WGF_APP_PRIV_ENABLED_CHARACTERS];
}

bool wgf_app_is_clips_enabled(void)
{
    return enabled[WGF_APP_PRIV_ENABLED_CLIPS];
}

bool wgf_app_is_emitters_enabled(void)
{
    return enabled[WGF_APP_PRIV_ENABLED_EMITTERS];
}

bool wgf_app_is_environments_enabled(void)
{
    return enabled[WGF_APP_PRIV_ENABLED_ENVIRONMENTS];
}

bool wgf_app_is_gltf_enabled(void)
{
    return enabled[WGF_APP_PRIV_ENABLED_GLTF];
}

bool wgf_app_is_physics2d_enabled(void)
{
    return enabled[WGF_APP_PRIV_ENABLED_PHYSICS2D];
}

bool wgf_app_is_physics3d_enabled(void)
{
    return enabled[WGF_APP_PRIV_ENABLED_PHYSICS3D];
}

bool wgf_app_is_shadows_enabled(void)
{
    return enabled[WGF_APP_PRIV_ENABLED_SHADOWS];
}

bool wgf_app_is_decals_enabled(void)
{
    return enabled[WGF_APP_PRIV_ENABLED_DECALS];
}

bool wgf_app_is_trails_enabled(void)
{
    return enabled[WGF_APP_PRIV_ENABLED_TRAILS];
}

bool wgf_app_is_vehicles_enabled(void)
{
    return enabled[WGF_APP_PRIV_ENABLED_VEHICLES];
}
