#include "wgf_render.h"

#include <math.h>
#include <stdlib.h>

#include "render/wgf_gfx_render_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "texture/wgf_gfx_texture_priv.h"
#include "wgf_actor.h"
#include "wgf_core_part_priv.h"
#include "wgf_draw.h"
#include "wgf_resource.h"
#include "wgf_texture.h"
#include "wgf_window.h"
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
 * is: its size is the application's. A view with samples of its own (wgf_render_set_3d_msaa_samples)
 * is drawn in the same way, at any scale. Its own file, set as layer3d's hook by the first call, so
 * an application that doesn't set either doesn't link any of it. */

#define LEAST_SCALE 0.25f
#define MOST_SCALE 2.0f

typedef struct view_target_t {
    wgf_texture_t texture;
    int width, height, samples;
} view_target_t;

static struct {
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
    const int samples = wgf_gfx_priv_layer3d_get_samples();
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
    if (target->texture == 0 || target->width != width || target->height != height || target->samples != samples) {
        if (target->texture != 0) wgf_core_priv_resource_release(target->texture);
        target->texture = wgf_gfx_priv_texture_create_target_of(width, height, _SG_PIXELFORMAT_DEFAULT, false, samples);
        target->samples = samples;
        target->width = target->texture != 0 ? width : 0;
        target->height = target->texture != 0 ? height : 0;
        if (target->texture == 0) return 0;
        wgf_render_set_target_clear_color(target->texture, wgf_color_make(0, 0, 0, 0));
    }
    scaling.used++;
    return target->texture;
}

/* Whether a view's samples aren't the screen's. */
static bool own_samples(void)
{
    const int samples = wgf_gfx_priv_layer3d_get_samples();
    const sg_pixel_format format = sg_query_desc().environment.defaults.color_format;
    return samples != 0 && wgf_gfx_priv_texture_obtained_samples(samples, format) !=
                               wgf_gfx_priv_texture_obtained_samples(0, format);
}

/* Layer3d's hook: the screen's view, drawn at the scale, with its samples. */
static bool draw_scaled(wgf_actor_t layer, wgf_actor_t camera,
                        void (*draw)(wgf_actor_t layer, wgf_actor_t camera, bool screen))
{
    const float scale = wgf_gfx_priv_layer3d_get_scale();
    int viewport[4], width, height;
    float x, y, w, h;
    wgf_texture_t target;
    wgf_alpha_mode_t mode;
    if (!wgf_gfx_priv_is_in_frame() || wgf_gfx_priv_render_get_pass() != 0) return false;
    if (scale == 1.0f && !own_samples()) return false;
    if (wgf_actor_get_kind(layer) != WGF_ACTOR_KIND_LAYER3D || wgf_actor_get_kind(camera) != WGF_ACTOR_KIND_CAMERA3D) {
        return false; /* drawn as it is, to be refused as it is */
    }
    wgf_gfx_priv_render_get_visible_viewport(viewport);
    width = (int)lroundf((float)viewport[2] * scale);
    height = (int)lroundf((float)viewport[3] * scale);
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
    wgf_gfx_priv_layer3d_set_scale(1.0f);
    wgf_gfx_priv_layer3d_set_samples(0);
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
    wgf_gfx_priv_layer3d_set_scale(scale);
    if (scale == 1.0f && wgf_gfx_priv_layer3d_get_samples() == 0) release_targets();
    return true;
}

float wgf_render_get_3d_scale(void)
{
    return wgf_gfx_priv_layer3d_get_scale();
}

bool wgf_render_set_3d_msaa_samples(int samples)
{
    if (samples != 0 && samples != 1 && samples != 4) return false;
    wgf_core_priv_part_install(&part);
    wgf_gfx_priv_set_layer3d_scaled(draw_scaled);
    wgf_gfx_priv_render_enable_twins();
    wgf_gfx_priv_layer3d_set_samples(samples);
    if (samples == 0 && wgf_gfx_priv_layer3d_get_scale() == 1.0f) release_targets();
    return true;
}

int wgf_render_get_3d_msaa_samples(void)
{
    const int samples = wgf_gfx_priv_layer3d_get_samples();
    if (samples == 0) return wgf_window_get_msaa_samples();
    if (!wgf_gfx_priv_render_is_running()) return samples;
    return wgf_gfx_priv_texture_obtained_samples(samples, sg_query_desc().environment.defaults.color_format);
}
