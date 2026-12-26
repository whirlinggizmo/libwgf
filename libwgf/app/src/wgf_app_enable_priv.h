#ifndef WGF_APP_ENABLE_PRIV_H
#define WGF_APP_ENABLE_PRIV_H

/* What an application enabled (wgf_app.h, wgf_app_enable_emitters and the rest), recorded by each
 * enable for its query (wgf_app_enable.c): the record is app's, so a query doesn't reference the
 * part it asks about, and doesn't link it. */
typedef enum wgf_app_priv_enabled_t {
    WGF_APP_PRIV_ENABLED_ARCADE2D,
    WGF_APP_PRIV_ENABLED_ARCADE3D,
    WGF_APP_PRIV_ENABLED_BITMAP_FONTS,
    WGF_APP_PRIV_ENABLED_CHARACTERS,
    WGF_APP_PRIV_ENABLED_CLIPS,
    WGF_APP_PRIV_ENABLED_EMITTERS,
    WGF_APP_PRIV_ENABLED_ENVIRONMENTS,
    WGF_APP_PRIV_ENABLED_GLTF,
    WGF_APP_PRIV_ENABLED_PHYSICS2D,
    WGF_APP_PRIV_ENABLED_PHYSICS3D,
    WGF_APP_PRIV_ENABLED_SHADOWS,
    WGF_APP_PRIV_ENABLED_TRAILS,
    WGF_APP_PRIV_ENABLED_DECALS,
    WGF_APP_PRIV_ENABLED_VEHICLES,
    WGF_APP_PRIV_ENABLED_COUNT
} wgf_app_priv_enabled_t;

void wgf_app_priv_set_enabled(wgf_app_priv_enabled_t part);

#endif /* WGF_APP_ENABLE_PRIV_H */
