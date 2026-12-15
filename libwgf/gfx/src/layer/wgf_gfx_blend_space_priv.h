#ifndef WGF_GFX_BLEND_SPACE_PRIV_H
#define WGF_GFX_BLEND_SPACE_PRIV_H

#include "wgf_blend_space.h"

/* What the animation player reads of a blend space (wgf_gfx_blend_space.c). */

#define WGF_GFX_PRIV_BLEND_SPACE_POINTS 32

/* A blend space made from numbers, READY, holding libwgf's reference: what the public create's
 * shell returns. */
wgf_blend_space_t wgf_gfx_priv_blend_space_create(void);

/* The points blended at (`x`, `y`): up to three, each its index into the space's points and its
 * weight, the weights summing to 1. Returns how many; 0 for a space without any point, or a
 * handle that isn't one. */
int wgf_gfx_priv_blend_space_weights(wgf_blend_space_t space, float x, float y, int points[3], float weights[3]);

/* Changes each time a point is added; 0 for a handle that isn't a blend space. A player caches
 * its points' clips by it. */
int wgf_gfx_priv_blend_space_version(wgf_blend_space_t space);

#endif
