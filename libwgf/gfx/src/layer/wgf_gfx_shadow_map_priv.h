#ifndef WGF_GFX_SHADOW_MAP_PRIV_H
#define WGF_GFX_SHADOW_MAP_PRIV_H

/* A 16-bit depth array for a shadow map, its GL texture, where its 32-bit one is slow to
 * allocate; 0 where sokol's own image is used. In a page, as a browser writes zeros to a depth
 * texture before its first use, and on a phone that stops the page: about 300 ms for a map of
 * 2048 by 2048 at 32 bits, about 100 at 16. sokol doesn't have a 16-bit depth format. */
unsigned wgf_gfx_priv_shadow_map_make(int size, int layers);
void wgf_gfx_priv_shadow_map_free(unsigned texture);

#endif
