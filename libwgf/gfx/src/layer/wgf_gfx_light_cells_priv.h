#ifndef WGF_GFX_LIGHT_CELLS_PRIV_H
#define WGF_GFX_LIGHT_CELLS_PRIV_H

#include <stdbool.h>

#include "sokol_gfx.h"
#include "layer/wgf_gfx_layer3d_draw_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "layer/wgf_gfx_shadow_priv.h"
#include "wgf_vec3.h"

/* A layer's lights read by the pixel (wgf_gfx_light_cells.c), reached through these hooks, which the first
 * wgf_layer3d_set_lighting(WGF_LAYER3D_LIGHTING_PER_PIXEL) sets, so an application without it doesn't link any of it:
 * the functions that read a model's own lights are replaced in a lit shader's text as it is made (patch). */

/* What a patched shader has besides, at places that no shader here uses, nor wgf.glsl, nor a light volume. */
#define WGF_GFX_PRIV_LIGHT_CELLS_VIEW 22
#define WGF_GFX_PRIV_LIGHT_CELLS_SAMPLER 12

typedef enum wgf_gfx_priv_cell_shadows_t { /* which shadows a run's shader has: shader_kind_t's three */
    WGF_GFX_PRIV_CELL_SHADOWS_NONE,
    WGF_GFX_PRIV_CELL_SHADOWS_SUN,
    WGF_GFX_PRIV_CELL_SHADOWS_LOCAL,
    WGF_GFX_PRIV_CELL_SHADOWS_ANY
} wgf_gfx_priv_cell_shadows_t;

typedef struct wgf_gfx_priv_light_cells_hooks_t {
    /* A layer's draw under way, its lights gathered: the calls to set and lit are about it until build. */
    void (*begin)(void);
    /* The lists, counted from 1, for a model on `layers`, without the lights baked into the volumes `left_out`, lit by
     * `max_lights` and shadowed by `max_shadows` where it `receives`; 0 for one that no light can light. */
    int (*set)(int layers, int left_out, int max_lights, int max_shadows, bool receives);
    /* Something lit has the box [lo, hi]. */
    void (*lit)(wgf_vec3_t lo, wgf_vec3_t hi);
    /* The table of draw `index` of the frame's, `draw`, whose lights are `lights`, counted from 1; 0: no room. */
    int (*build)(int index, const wgf_gfx_priv_layer3d_draw_t *draw, const wgf_gfx_priv_layer3d_light_t *lights);
    /* The shadows that a run of `count` items, whose boxes the casting lights may reach, requires. */
    wgf_gfx_priv_cell_shadows_t (*shadows)(const wgf_gfx_priv_layer3d_draw_t *draw,
                                           const wgf_gfx_priv_layer3d_light_t *lights,
                                           const wgf_gfx_priv_layer3d_item_t *items, int count,
                                           const wgf_gfx_priv_shadow_binding_t *shadow);
    /* A lit fragment shader's text that reads the cells, the caller's to free: one of the layer's, of its form for
     * lights some of which have a highlight, or a custom one that reads lights; `many`: up to 16 of a pixel's, not 8.
     * NULL for another. */
    char *(*patch)(const char *fragment, bool many);
    /* What the patched text has, added to its description. */
    void (*describe)(sg_shader_desc *desc);
    /* `*pipeline` and `*desc` replaced by their twins that read the cells, where the shader reads lights; false when
     * they aren't there: not made, or, unless `now`, still being built (a page's). `*reads`: it has the table. */
    bool (*twin)(sg_pipeline *pipeline, const sg_shader_desc **desc, bool now, bool *reads);
    /* Table `table` into the bindings. */
    void (*bind)(int table, sg_bindings *bindings);
} wgf_gfx_priv_light_cells_hooks_t;

/* The hooks, NULL until a layer is lit so (wgf_gfx_light_cells_hooks.c). */
extern const wgf_gfx_priv_light_cells_hooks_t *wgf_gfx_priv_light_cells;

/* What a model's uniform has for its lists `set`, from 1: they are numbered from 0, and 64 more where it doesn't
 * receive shadows. */
static inline float wgf_gfx_priv_light_cells_code(int set, bool receives)
{
    return (float)(set - 1 + (receives ? 0 : 64));
}

/* The shadow maps that draw `index` of the frame's is shaded with (wgf_gfx_layer3d.c). */
const wgf_gfx_priv_shadow_binding_t *wgf_gfx_priv_layer3d_shadow_of(int index);

#endif
