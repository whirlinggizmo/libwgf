#include "wgf_render.h"

#include <math.h>
#include <stdlib.h>

#include "render/wgf_gfx_render_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "wgf_actor.h"
#include "wgf_core_part_priv.h"
#include "wgf_draw.h"
#include "wgf_resource.h"
#include "wgf_texture.h"
#include "wgf_core_resource_priv.h"
#include "wgf_gfx_create_priv.h"

/* The 3D scale (wgf_render_set_3d_scale), as Godot's scaling_3d_scale and Unity's render
 * scale: a layer's view of the screen drawn into a target of its own at the scale of the
 * visible area's pixels, cleared to nothing, then drawn back over the visible area where the
 * view was drawn, so 2D, text, and the UI before and after it stay at the screen's pixels.
 * The target's colors are premultiplied by their alpha (the layer's pipelines add alpha as
 * premultiplying does), so it is drawn back PREMULTIPLIED, and 2D under it shows where it
 * didn't draw anything. Each view drawn in a frame has a target of its own, as every target's pass
 * is drawn before the screen's. A view drawn into the application's own target is drawn as it
 * is: its size is the application's. Its own file, set as layer3d's hook by the first call, so
 * an application that doesn't set a scale doesn't link any of it. */

#define LEAST_SCALE 0.25f
#define MOST_SCALE 2.0f

typedef struct view_target_t {
    wgf_texture_t texture;
    int width, height;
} view_target_t;

static struct {
    float scale; /* 0 before the first call: 1 */
    view_target_t *targets;
    int count, capacity; /* targets made */
    int used;            /* this frame's */
    unsigned frame;
} scaling;

static void release_targets(void)
{
    int i;
    for (i = 0; i < scaling.count; i++) {
        if (scaling.targets[i].texture != 0) wgf_core_priv_resource_release(scaling.targets[i].texture);
    }
    free(scaling.targets);
    scaling.targets = NULL;
    scaling.count = scaling.capacity = scaling.used = 0;
}

/* This frame's next target, at width by height: 0 when one can't be had. */
static wgf_texture_t next_target(int width, int height)
{
    view_target_t *target;
    if (scaling.frame != wgf_gfx_priv_render_get_frame()) {
        scaling.frame = wgf_gfx_priv_render_get_frame();
        scaling.used = 0;
    }
    if (scaling.used == scaling.capacity) {
        const int capacity = scaling.capacity > 0 ? scaling.capacity * 2 : 2;
        view_target_t *grown = (view_target_t *)realloc(scaling.targets, sizeof(view_target_t) * (size_t)capacity);
        if (grown == NULL) return 0;
        scaling.targets = grown;
        scaling.capacity = capacity;
    }
    if (scaling.used == scaling.count) {
        scaling.targets[scaling.count].texture = 0;
        scaling.targets[scaling.count].width = scaling.targets[scaling.count].height = 0;
        scaling.count++;
    }
    target = &scaling.targets[scaling.used];
    if (target->texture == 0 || target->width != width || target->height != height) {
        if (target->texture != 0) wgf_core_priv_resource_release(target->texture);
        target->texture = wgf_gfx_priv_texture_create_target(width, height);
        target->width = target->texture != 0 ? width : 0;
        target->height = target->texture != 0 ? height : 0;
        if (target->texture == 0) return 0;
        wgf_render_set_target_clear_color(target->texture, wgf_color_make(0, 0, 0, 0));
    }
    scaling.used++;
    return target->texture;
}

/* Layer3d's hook: the screen's view, drawn at the scale. */
static bool draw_scaled(wgf_actor_t layer, wgf_actor_t camera,
                        void (*draw)(wgf_actor_t layer, wgf_actor_t camera, bool screen))
{
    int viewport[4], width, height;
    float x, y, w, h;
    wgf_texture_t target;
    wgf_alpha_mode_t mode;
    if (scaling.scale == 1.0f || !wgf_gfx_priv_is_in_frame() || wgf_gfx_priv_render_get_pass() != 0) return false;
    if (wgf_actor_get_kind(layer) != WGF_ACTOR_KIND_LAYER3D || wgf_actor_get_kind(camera) != WGF_ACTOR_KIND_CAMERA3D) {
        return false; /* drawn as it is, to be refused as it is */
    }
    wgf_gfx_priv_render_get_visible_viewport(viewport);
    width = (int)lroundf((float)viewport[2] * scaling.scale);
    height = (int)lroundf((float)viewport[3] * scaling.scale);
    if (width < 1 || height < 1) return false;
    wgf_gfx_priv_render_get_visible(&x, &y, &w, &h);
    target = next_target(width, height);
    if (target == 0 || !wgf_render_begin_target(target)) return false;
    draw(layer, camera, true);
    wgf_render_end_target();
    mode = wgf_draw_get_blend_mode();
    wgf_draw_set_blend_mode(WGF_ALPHA_MODE_PREMULTIPLIED);
    wgf_draw_texture(target, x, y, w, h, WGF_COLOR_WHITE);
    wgf_draw_set_blend_mode(mode);
    return true;
}

static void stop(void)
{
    release_targets();
    scaling.scale = 0.0f;
    wgf_gfx_priv_layer3d_set_scale(1.0f);
    wgf_gfx_priv_set_layer3d_scaled(NULL);
}

static wgf_core_priv_part_t part = {.name = "3d scale",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_SCALE3D,
                                    .stop = stop};

/* ------------------------------------------------------------ public API ---- */

bool wgf_render_set_3d_scale(float scale)
{
    if (!(scale >= LEAST_SCALE && scale <= MOST_SCALE)) return false; /* NaN too */
    wgf_core_priv_part_install(&part);
    wgf_gfx_priv_set_layer3d_scaled(draw_scaled);
    scaling.scale = scale;
    wgf_gfx_priv_layer3d_set_scale(scale);
    if (scale == 1.0f) release_targets();
    return true;
}

float wgf_render_get_3d_scale(void)
{
    return wgf_gfx_priv_layer3d_get_scale();
}
