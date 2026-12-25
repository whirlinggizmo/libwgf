#ifndef WGF_GFX_OUTLINE_PRIV_H
#define WGF_GFX_OUTLINE_PRIV_H

#include "actor/wgf_gfx_actor_priv.h"
#include "layer/wgf_gfx_layer3d_draw_priv.h"

/* Outlines (wgf_model_set_outline), a part of their own (wgf_gfx_outline.c) that the first model given one
 * installs, so an application without any doesn't link it. The layer reaches it through these hooks: which
 * models have one, as their parts are recorded, and drawing them, after the layer's opaque parts. */

/* A model's: its own, malloc'd as it is first set. */
struct wgf_gfx_priv_outline_t {
    int when; /* wgf_outline_t */
    wgf_color_t color, fill;
    float width; /* pixels */
    int priority;
};

typedef struct wgf_gfx_priv_outline_hooks_t {
    /* the part `item`, of `model_ptr`'s, recorded: its outline, where it has one, retained for the frame */
    void (*record)(const wgf_gfx_priv_actor_t *model_ptr, wgf_gfx_priv_layer3d_item_t *item);
    /* the outlines of `draw`'s items in `frame`, in its viewport */
    void (*draw)(const wgf_gfx_priv_layer3d_frame_t *frame, const wgf_gfx_priv_layer3d_draw_t *draw);
} wgf_gfx_priv_outline_hooks_t;
void wgf_gfx_priv_set_outline_hooks(const wgf_gfx_priv_outline_hooks_t *hooks);

/* For tests: the draws the last frame's outlines made. */
int wgf_gfx_priv_outline_get_draw_calls(void);

#endif
