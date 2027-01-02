#include "layer/wgf_gfx_light_cells_priv.h"

/* What reaches the lights read by the pixel (wgf_gfx_light_cells.c): of every 3D layer's application, so small. Not
 * static in the layer's file, or the compiler would see its one value and link them. */

const wgf_gfx_priv_light_cells_hooks_t *wgf_gfx_priv_light_cells;
