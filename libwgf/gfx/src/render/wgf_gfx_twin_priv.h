#ifndef WGF_GFX_TWIN_PRIV_H
#define WGF_GFX_TWIN_PRIV_H

#include <stdbool.h>
#include <stdint.h>

/* Pipelines and shaders made from others that are there, a twin each: with fog around it (wgf_gfx_fog.c), or with a
 * light volume's light (wgf_gfx_light_volume.c). */
typedef struct wgf_gfx_priv_twin_t {
    uint32_t plain; /* a pipeline's or a shader's id, 0 none */
    uint32_t twin;
} wgf_gfx_priv_twin_t;

typedef enum wgf_gfx_priv_twin_kind_t { WGF_GFX_PRIV_TWIN_PIPELINE, WGF_GFX_PRIV_TWIN_SHADER } wgf_gfx_priv_twin_kind_t;

/* `plain`'s place among the `*count` in `twins`: its own; one whose own was destroyed, a custom shader's loaded again,
 * whose twin is destroyed too; or a new one. Its `twin` is SG_INVALID_ID until it is made. NULL past `most`. */
wgf_gfx_priv_twin_t *wgf_gfx_priv_twin_of(wgf_gfx_priv_twin_kind_t kind, wgf_gfx_priv_twin_t *twins, int *count,
                                          int most, uint32_t plain);

/* All of them destroyed. */
void wgf_gfx_priv_twins_destroy(wgf_gfx_priv_twin_kind_t kind, const wgf_gfx_priv_twin_t *twins, int count);

#endif
