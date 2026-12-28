#include "layer/wgf_gfx_fog_priv.h"

/* What reaches the fog (wgf_gfx_fog.c): of every 3D layer's application, so small. */

const wgf_gfx_priv_fog_hooks_t *wgf_gfx_priv_fog;
const wgf_gfx_priv_fog_block_t *wgf_gfx_priv_fog_now;

void wgf_gfx_priv_fog_apply_pipeline(sg_pipeline pipeline, wgf_gfx_priv_fog_desc_t desc, wgf_gfx_priv_fog_to_t to)
{
    if (wgf_gfx_priv_fog != NULL && wgf_gfx_priv_fog_now != NULL) {
        const sg_backend backend = sg_query_backend();
        if (wgf_gfx_priv_fog->apply(pipeline, desc(backend == SG_BACKEND_DUMMY ? SG_BACKEND_GLCORE : backend),
                                    wgf_gfx_priv_fog_now, to, true)) {
            return;
        }
    }
    sg_apply_pipeline(pipeline);
}
