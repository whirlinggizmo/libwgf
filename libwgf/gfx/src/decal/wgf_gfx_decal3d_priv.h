#ifndef WGF_GFX_DECAL3D_PRIV_H
#define WGF_GFX_DECAL3D_PRIV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "sokol_gfx.h"
#include "wgf_mat4.h"
#include "wgf_vec3.h"

/* Decals (wgf_decal3d.h), a part of their own (wgf_gfx_decal3d.c) that the first one installs, so an application
 * without any links none of it, their shaders' text included. The layer reaches it through these hooks. */

#define WGF_GFX_PRIV_MAX_DRAW_DECALS 8 /* a model's */

typedef struct wgf_gfx_priv_decal_t {
    wgf_texture_t texture, normal_texture; /* a reference held on each; 0 for none */
    float width, height, depth;
    wgf_color_t tint;
    float roughness; /* -1: the surface's */
    wgf_color_t emissive;
    float emissive_intensity;
    int mask;
    struct wgf_gfx_priv_decal_cut_t *cut; /* its piece at SIMPLE (wgf_gfx_decal3d_simple.c), NULL until there is one */
} wgf_gfx_priv_decal_t;

/* A decal in a layer's draw, as the shaders have it. */
typedef struct wgf_gfx_priv_decal_record_t {
    float rows[3][4]; /* the layer -> its box, -0.5 to 0.5 each way */
    float tint[4];    /* linear, and how much it covers */
    float shown[3];   /* the tint, sRGB */
    float glow[4];    /* its light, linear, and its roughness */
    float info[4];    /* its picture's layer of the pictures' texture, its normal map's (-1: none) */
    wgf_vec3_t lo, hi; /* the box around it, in the layer */
    int mask;
    struct wgf_gfx_priv_decal_cut_t **cut; /* its actor's */
} wgf_gfx_priv_decal_record_t;

typedef struct wgf_gfx_priv_decal_hooks_t {
    /* a layer's draw begins: the decals recorded from here on are its own */
    void (*begin)(void);
    /* a decal placed by `world`, in the layer's tree's order; `planes`: the view's, NULL without culling */
    void (*record)(const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *world, const float (*planes)[4]);
    /* the last `most` of the draw's decals that reach the box and are laid on `layers`, in order, into `out` */
    int (*select)(int layers, wgf_vec3_t lo, wgf_vec3_t hi, int most, int *out);
    /* the draw's decals */
    const wgf_gfx_priv_decal_record_t *(*recorded)(int *count);
    /* as a part is drawn: whether its pictures are there; the texture they are in, bound; and the uniforms of
       the decals selected for it, in the block a shader has at `block` */
    bool (*is_ready)(void);
    void (*bind)(sg_view *view, sg_sampler *sampler);
    void (*apply)(const int *decals, int count, int block);
    /* the lit shader's variants with decals (wgf_gfx_model_decals.glsl): which parts a fragment shader is made
       of, the text of one past those it shares, numbered from `shared`, and a vertex shader's description */
    const uint8_t *(*parts)(sg_backend backend, int fragment, bool twin);
    const uint8_t *(*text)(sg_backend backend, int part, int shared, size_t *size);
    const sg_shader_desc *(*describe)(sg_backend backend, int vertex);
} wgf_gfx_priv_decal_hooks_t;
void wgf_gfx_priv_set_decal_hooks(const wgf_gfx_priv_decal_hooks_t *hooks);
/* What sets them without a decal (wgf_layer3d_prepare_shaders), from when decals are enabled. */
void wgf_gfx_priv_set_decal_install(void (*install)(void));

/* A layer's decals at SIMPLE (wgf_gfx_decal3d_simple.c), set by the first layer drawn so: `cut` makes the pieces
 * of `items` in the draw's decals, once its items are recorded, and returns their batch, -1 for none; `draw` draws
 * it over them. */
struct wgf_gfx_priv_layer3d_item_t;
typedef struct wgf_gfx_priv_decal_simple_t {
    int (*cut)(const wgf_gfx_priv_decal_record_t *decals, int decal_count,
               const struct wgf_gfx_priv_layer3d_item_t *items, int item_count);
    void (*draw)(int batch, const float clip_proj[16]);
} wgf_gfx_priv_decal_simple_t;
void wgf_gfx_priv_set_decal_simple(const wgf_gfx_priv_decal_simple_t *simple);
extern void (*wgf_gfx_priv_decal_free_cut)(struct wgf_gfx_priv_decal_cut_t *cut);

/* For a custom shader that lays them: the decals' pictures bound, false where there are none this frame, and a
 * part's decals applied, both through the hooks (wgf_gfx_layer3d.c). */
bool wgf_gfx_priv_decal_bind(sg_view *view, sg_sampler *sampler);
void wgf_gfx_priv_decal_apply(const int *decals, int count, int block);

/* A model's decal layers and how many may be laid on it: its own, or its file's root's. */
int wgf_gfx_priv_model_decal_layer(const wgf_gfx_priv_actor_t *model_ptr);
int wgf_gfx_priv_model_max_decals(const wgf_gfx_priv_actor_t *model_ptr);

/* For tests: the pictures copied in the last frame, and the decals it recorded. */
int wgf_gfx_priv_decal3d_get_fills(void);
int wgf_gfx_priv_decal3d_get_count(void);
int wgf_gfx_priv_decal3d_get_cuts(void); /* at SIMPLE, the pieces it cut */

#endif
