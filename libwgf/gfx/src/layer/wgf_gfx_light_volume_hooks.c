#include "layer/wgf_gfx_light_volume_priv.h"

/* What reaches the light volumes (wgf_gfx_light_volume.c): of every 3D layer's application, so small. Not static in
 * the layer's file, or the compiler would see its one value and link them. */

const wgf_gfx_priv_light_volume_hooks_t *wgf_gfx_priv_light_volumes;
