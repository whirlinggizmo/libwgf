#include "layer/wgf_gfx_shadow_map_priv.h"

/* Natively, and in a headless web build, the map is sokol's image. */
unsigned wgf_gfx_priv_shadow_map_make(int size, int layers)
{
    (void)size;
    (void)layers;
    return 0;
}

void wgf_gfx_priv_shadow_map_free(unsigned texture)
{
    (void)texture;
}
