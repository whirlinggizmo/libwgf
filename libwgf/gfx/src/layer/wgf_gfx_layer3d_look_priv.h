#ifndef WGF_GFX_LAYER3D_LOOK_PRIV_H
#define WGF_GFX_LAYER3D_LOOK_PRIV_H

/* For tests: the passes the last frame's looks took after their layers' pictures, the one onto the screen
 * included (wgf_gfx_layer3d_look.c); 0 where no layer had one. */
int wgf_gfx_priv_look_get_passes(void);

#endif
