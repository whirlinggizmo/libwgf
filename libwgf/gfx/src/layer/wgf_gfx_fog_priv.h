#ifndef WGF_GFX_FOG_PRIV_H
#define WGF_GFX_FOG_PRIV_H

#include <stdbool.h>

#include "sokol_gfx.h"
#include "actor/wgf_gfx_actor_priv.h"
#include "layer/wgf_gfx_shadow_priv.h"
#include "wgf_color.h"
#include "wgf_vec3.h"

/* A 3D layer's fog (wgf_gfx_fog.c), reached through its hooks, which the first fog call sets, so an application
 * without fog doesn't link any of it, nor does a shader have it. Fog is put around a shader that is there: its main
 * renamed, and one of the fog's own after it, which fades what it wrote (wrap). So each shader is without fog until
 * a layer with some is drawn, a custom one too. */

#define WGF_GFX_PRIV_FOG_BLOCK 7   /* the uniform block it adds, which no shader here has */
#define WGF_GFX_PRIV_FOG_VECTORS 8 /* and its size in vec4s */

typedef struct wgf_gfx_priv_fog_block_t {
    float v[WGF_GFX_PRIV_FOG_VECTORS][4];
} wgf_gfx_priv_fog_block_t;

/* What a draw fades to: the fog's color; black, which adds nothing (ADD); or half, which SIMPLE's stains change
 * nothing by. */
typedef enum wgf_gfx_priv_fog_to_t {
    WGF_GFX_PRIV_FOG_TO_COLOR,
    WGF_GFX_PRIV_FOG_TO_NOTHING,
    WGF_GFX_PRIV_FOG_TO_HALF
} wgf_gfx_priv_fog_to_t;

typedef const sg_shader_desc *(*wgf_gfx_priv_fog_desc_t)(sg_backend backend);

typedef struct wgf_gfx_priv_fog_hooks_t {
    /* The fog of `layer` seen through `camera` into `viewport` (in a pass `pass_height` high, clip space's y
     * `flipped` or not, to `far_z`), into `out`; false, for none enabled. */
    bool (*fill)(const wgf_gfx_priv_layer3d_t *layer, const wgf_gfx_priv_shadow_camera_t *camera, float far_z,
                 const int viewport[4], int pass_height, bool flipped, wgf_gfx_priv_fog_block_t *out);
    /* A fragment shader's text with the fog around it, the caller's to free; NULL when it can't be. */
    char *(*wrap)(const char *fragment);
    /* The fog's block added to a description whose text has it. */
    void (*describe)(sg_shader_desc *desc);
    /* `plain`'s twin with the fog, its shader's description `desc`, applied, and `fog` sent; false when it isn't
     * there: not made, or, unless `now`, still being built (a page's). */
    bool (*apply)(sg_pipeline plain, const sg_shader_desc *desc, const wgf_gfx_priv_fog_block_t *fog,
                  wgf_gfx_priv_fog_to_t to, bool now);
    /* The fog sent to the shader applied, which has it. */
    void (*send)(const wgf_gfx_priv_fog_block_t *fog, wgf_gfx_priv_fog_to_t to);
    /* `color` at `at`, seen through the fog: what is drawn in one color (a text's). */
    wgf_color_t (*fade)(const wgf_gfx_priv_fog_block_t *fog, wgf_vec3_t offset, wgf_color_t color);
} wgf_gfx_priv_fog_hooks_t;

/* The hooks, NULL until a fog call: not static, or the compiler would see its one value and link them. */
extern const wgf_gfx_priv_fog_hooks_t *wgf_gfx_priv_fog;

/* The fog of the 3D layer's draw being replayed, NULL without any and outside one. */
extern const wgf_gfx_priv_fog_block_t *wgf_gfx_priv_fog_now;

/* sg_apply_pipeline, for a part that draws on 3D layers with a pipeline of its own: its twin with the fog, where
 * there is some now. `desc` is its shader's description. */
void wgf_gfx_priv_fog_apply_pipeline(sg_pipeline pipeline, wgf_gfx_priv_fog_desc_t desc, wgf_gfx_priv_fog_to_t to);

#endif
