#ifndef WGF_GFX_ENABLE_PRIV_H
#define WGF_GFX_ENABLE_PRIV_H

#ifdef __cplusplus
extern "C" {
#endif

/* gfx's optional parts enabled: what app's public calls are shells over (wgf_app.h,
 * wgf_app_enable_emitters and the rest), and what gfx's own tests call. Each sets the hooks its
 * part is reached through, and is the reference that links the part; until it is called the
 * part's create, or the call that asks for it, is refused with one error naming app's call, and
 * a scene file's line for it is skipped. Each lasts until the application exits. */
void wgf_gfx_priv_enable_emitters(void);     /* wgf_emitter2d_create, wgf_emitter3d_create */
void wgf_gfx_priv_enable_gltf(void);         /* wgf_mesh_create, a scene file's model path= */
void wgf_gfx_priv_enable_environments(void); /* wgf_environment_create */
void wgf_gfx_priv_enable_shadows(void);      /* wgf_light_set_shadow_casting */
void wgf_gfx_priv_enable_clips(void);        /* wgf_clip2d_create */
void wgf_gfx_priv_enable_trails(void);       /* wgf_trail3d_create */
void wgf_gfx_priv_enable_decals(void);       /* wgf_decal3d_create */
void wgf_gfx_priv_enable_bitmap_fonts(void); /* wgf_font_create of a .fnt or an image of glyphs */

#ifdef __cplusplus
}
#endif

#endif /* WGF_GFX_ENABLE_PRIV_H */
