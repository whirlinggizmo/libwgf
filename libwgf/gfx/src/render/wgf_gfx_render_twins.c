#include "render/wgf_gfx_render_priv.h"

#include <string.h>

#include "texture/wgf_gfx_texture_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_platform_priv.h"

/* Every pipeline is made for the screen's format and samples, and a pass into a target of others requires its own:
 * each one applied in such a pass is exchanged for its twin, the same but for those, made the first time
 * (exchanged), so nothing that draws knows of this. A part of its own, which what creates such a target enables: a
 * layer's look (wgf_gfx_layer3d_look.c), and samples of a view's or a target's own (wgf_render.h). An application
 * without them doesn't link any of it. */

typedef struct twin_t {
    uint32_t base; /* a pipeline's id, 0 for none */
    sg_pixel_format format;
    int samples;
    sg_pipeline twin;
} twin_t;

static struct {
    twin_t twins[WGF_GFX_PRIV_PIPELINE_POOL_SIZE];
    int count;
    sg_pixel_format format; /* the pass's */
    int samples;
} tw;

/* `pipeline`'s twin for the pass: itself where one can't be made. Few enough to look through. */
static sg_pipeline exchanged(sg_pipeline pipeline)
{
    sg_pipeline_desc desc;
    twin_t *slot = NULL;
    int i;
    for (i = 0; i < tw.count; i++) {
        const twin_t *t = &tw.twins[i];
        if (t->base == pipeline.id && t->samples == tw.samples && t->format == tw.format) return t->twin;
    }
    for (i = 0; i < tw.count && slot == NULL; i++) { /* one whose own was destroyed, a custom shader's */
        const sg_pipeline base = {tw.twins[i].base};
        if (sg_query_pipeline_state(base) == SG_RESOURCESTATE_INVALID) slot = &tw.twins[i];
    }
    if (slot != NULL) {
        sg_destroy_pipeline(slot->twin);
    } else {
        if (tw.count == (int)(sizeof(tw.twins) / sizeof(tw.twins[0]))) return pipeline;
        slot = &tw.twins[tw.count++];
    }
    desc = sg_query_pipeline_desc(pipeline);
    desc.sample_count = tw.samples;
    desc.colors[0].pixel_format = tw.format;
    if (tw.format == WGF_GFX_PRIV_PICTURE_FORMAT && desc.colors[0].blend.enabled &&
        desc.colors[0].blend.dst_factor_rgb == SG_BLENDFACTOR_ONE) {
        desc.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ZERO; /* added light: its alpha isn't brightness */
        desc.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE;
    }
    desc.label = "wgf-twin";
    slot->base = pipeline.id;
    slot->format = tw.format;
    slot->samples = tw.samples;
    slot->twin = sg_make_pipeline(&desc);
    return slot->twin;
}

/* The targets' hook: whether the pass that begins draws into what the screen's pipelines don't. */
static void at_pass(wgf_handle_t target)
{
    const bool other = target != 0 && wgf_gfx_priv_texture_differs_from_screen(target, &tw.format, &tw.samples);
    wgf_platform_priv_set_pipeline_exchange(other ? exchanged : NULL);
}

static void stop(void)
{
    int i;
    for (i = 0; i < tw.count; i++) sg_destroy_pipeline(tw.twins[i].twin); /* sokol_gfx is still up */
    memset(&tw, 0, sizeof(tw));
    wgf_gfx_priv_render_set_pass_hook(NULL);
    wgf_platform_priv_set_pipeline_exchange(NULL);
}

static wgf_core_priv_part_t part = {.name = "pipeline twins",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_TWINS,
                                    .stop = stop};

void wgf_gfx_priv_render_enable_twins(void)
{
    wgf_core_priv_part_install(&part);
    wgf_gfx_priv_render_set_pass_hook(at_pass);
}
