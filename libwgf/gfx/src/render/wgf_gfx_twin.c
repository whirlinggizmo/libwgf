#include "render/wgf_gfx_twin_priv.h"

#include <stddef.h>

#include "sokol_gfx.h"

static bool gone(wgf_gfx_priv_twin_kind_t kind, uint32_t id)
{
    const sg_pipeline pipeline = {id};
    const sg_shader shader = {id};
    return (kind == WGF_GFX_PRIV_TWIN_PIPELINE ? sg_query_pipeline_state(pipeline) : sg_query_shader_state(shader)) ==
           SG_RESOURCESTATE_INVALID;
}

static void destroy(wgf_gfx_priv_twin_kind_t kind, uint32_t id)
{
    const sg_pipeline pipeline = {id};
    const sg_shader shader = {id};
    if (kind == WGF_GFX_PRIV_TWIN_PIPELINE) sg_destroy_pipeline(pipeline);
    else sg_destroy_shader(shader);
}

wgf_gfx_priv_twin_t *wgf_gfx_priv_twin_of(wgf_gfx_priv_twin_kind_t kind, wgf_gfx_priv_twin_t *twins, int *count,
                                          int most, uint32_t plain)
{
    int i;
    for (i = 0; i < *count; i++) {
        if (twins[i].plain == plain) return &twins[i];
    }
    for (i = 0; i < *count; i++) {
        if (gone(kind, twins[i].plain)) {
            destroy(kind, twins[i].twin);
            break;
        }
    }
    if (i == most) return NULL;
    if (i == *count) (*count)++;
    twins[i].plain = plain;
    twins[i].twin = SG_INVALID_ID;
    return &twins[i];
}

void wgf_gfx_priv_twins_destroy(wgf_gfx_priv_twin_kind_t kind, const wgf_gfx_priv_twin_t *twins, int count)
{
    int i;
    for (i = 0; i < count; i++) destroy(kind, twins[i].twin);
}
