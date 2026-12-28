#ifndef WGF_GFX_LIGHT_VOLUME_PRIV_H
#define WGF_GFX_LIGHT_VOLUME_PRIV_H

#include <stdbool.h>
#include <stdint.h>

#include "sokol_gfx.h"
#include "layer/wgf_gfx_fog_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "wgf_vec3.h"

struct wgf_gfx_priv_material_t;

/* Light volumes (wgf_gfx_light_volume.c), reached through their hooks, which the first volume created sets, so an
 * application without one doesn't link any of it, nor does a shader have it: the grid's light is added to a lit
 * shader's ambient light as its text is made (patch), as fog is put around one. */

#define WGF_GFX_PRIV_LIGHT_VOLUMES 8  /* in a layer's draw */
#define WGF_GFX_PRIV_FRAME_VOLUMES 31 /* in a frame's: a bit each in a light's `volumes` */

/* What a patched shader has besides, at places that no shader here uses, nor wgf.glsl. */
#define WGF_GFX_PRIV_LIGHT_VOLUME_BLOCK 6
#define WGF_GFX_PRIV_LIGHT_VOLUME_VIEW 20 /* and the next */
#define WGF_GFX_PRIV_LIGHT_VOLUME_SAMPLER 13

typedef struct wgf_gfx_priv_light_volume_hooks_t {
    /* The baked volumes of `layer` found, for its draw under way: the calls to come are about these. False for none. */
    bool (*begin)(wgf_actor_t layer);
    /* A light marked by which of them have it: one that any has doesn't cast, as it lights what is outside alone. */
    void (*mark)(wgf_gfx_priv_layer3d_light_t *light);
    /* The one that lights a box of `material` (NULL: a lit one), counted from 1 among the frame's; 0 for none, or for a
     * material that can't be. */
    int (*choose)(const struct wgf_gfx_priv_material_t *material, wgf_vec3_t lo, wgf_vec3_t hi);
    /* A lit fragment shader's text with the volume's light, the caller's to free: one of the layer's, or a custom one
     * that calls wgf_lit. NULL for another. */
    char *(*patch)(const char *fragment);
    /* What the patched text has, added to its description. */
    void (*describe)(sg_shader_desc *desc);
    /* `plain`'s twin with the light of volume `volume`, its shader's description `desc`, and with `fog` around that
     * (NULL: none), applied, and the volume bound; false when it isn't there: not made, or, unless `now`, still being
     * built (a page's). */
    bool (*apply)(sg_pipeline plain, const sg_shader_desc *desc, int volume, sg_bindings *bindings,
                  const wgf_gfx_priv_fog_block_t *fog, bool now);
    /* Volume `volume` into the bindings, and its block sent: the pipeline is applied, and the bindings aren't yet. */
    void (*bind)(int volume, sg_bindings *bindings);
} wgf_gfx_priv_light_volume_hooks_t;

/* The hooks, NULL until a volume is created (wgf_gfx_light_volume_hooks.c). */
extern const wgf_gfx_priv_light_volume_hooks_t *wgf_gfx_priv_light_volumes;

/* --------------------------------------------------- the bake (wgf_gfx_light_volume_bake.c) ---- */

/* A triangle that stops light: a corner and the two edges from it, its front the side it is counterclockwise from. */
typedef struct wgf_gfx_priv_light_blocker_t {
    wgf_vec3_t corner, along, across;
    bool both; /* it has a front on both sides (a double-sided material's) */
} wgf_gfx_priv_light_blocker_t;

typedef struct wgf_gfx_priv_light_bake_t {
    const wgf_gfx_priv_layer3d_light_t *lights;
    int light_count;
    wgf_gfx_priv_light_blocker_t *blockers; /* put in another order */
    int blocker_count;
    wgf_vec3_t lo, size; /* the box */
    int cells[3];
} wgf_gfx_priv_light_bake_t;

/* The light in each cell, x first, then y, then z, into `color` and `way`, 4 floats a cell each: `color` how much
 * arrives over the sphere, linear, divided by 4 pi; `way` the same as a brightness, times the way it comes from. So the
 * light that a surface facing n reflects, times its color, is `color` spread by how much of it comes from one side
 * (the shader's, wgf_gfx_light_volume.c). False when memory runs out. */
bool wgf_gfx_priv_light_volume_bake(const wgf_gfx_priv_light_bake_t *bake, float *color, float *way);

#endif
