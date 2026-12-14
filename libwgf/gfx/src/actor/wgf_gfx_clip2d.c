#include "wgf_clip2d.h"

#include <math.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "wgf_core_handle_priv.h"
#include "wgf_gfx_enable_priv.h"
#include "wgf_log.h"
#include "wgf_render.h"

/* 2D clips (wgf_clip2d.h), libwgt's wgt_clip: as a 2D layer's walk enters a clip's children, the
 * box around its rectangle, placed in the frame's logical pixels, is pushed as a clip
 * (wgf_render_push_clip, which intersects it with any clip it is inside), and popped as the walk
 * leaves them. Picks test the rectangle itself (wgf_gfx_pick2d.c). A part enabled by a call
 * (wgf_app_enable_clips), which a scene file's clip2d lines reach through the pointer the enable
 * sets; its own file, so an application that doesn't enable clips doesn't link any of it. */

static void enter_children(const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *placed)
{
    const float w = actor_ptr->as.clip2d_size[0], h = actor_ptr->as.clip2d_size[1];
    const float corners[8] = {0.0f, 0.0f, w, 0.0f, w, h, 0.0f, h};
    float lo_x = INFINITY, lo_y = INFINITY, hi_x = -INFINITY, hi_y = -INFINITY;
    int i;
    for (i = 0; i < 4; i++) {
        const wgf_vec3_t at =
            wgf_mat4_transform_point(*placed, wgf_vec3_make(corners[2 * i], corners[2 * i + 1], 0.0f));
        lo_x = fminf(lo_x, at.x);
        lo_y = fminf(lo_y, at.y);
        hi_x = fmaxf(hi_x, at.x);
        hi_y = fmaxf(hi_y, at.y);
    }
    if (!isfinite(lo_x) || !isfinite(lo_y) || !isfinite(hi_x) || !isfinite(hi_y)) {
        lo_x = lo_y = hi_x = hi_y = 0.0f; /* placed where nothing is: everything under it clipped */
    }
    wgf_render_push_clip(lo_x, lo_y, hi_x - lo_x, hi_y - lo_y);
}

static void leave_children(const wgf_gfx_priv_actor_t *actor_ptr)
{
    (void)actor_ptr;
    wgf_render_pop_clip();
}

static const wgf_gfx_priv_actor_kind_t kind = {
    .enter_children_2d = enter_children,
    .leave_children_2d = leave_children,
};

static float *size_of_at(wgf_actor_t clip, const char *caller)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(clip, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_CLIP2D ? actor_ptr->as.clip2d_size : NULL;
}
#define size_of(...) size_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

static bool enabled;

wgf_actor_t wgf_clip2d_create(void)
{
    static bool logged;
    wgf_actor_t clip;
    float *size;
    if (!enabled) {
        if (!logged) wgf_log_error("wgf_clip2d_create: clips aren't enabled (wgf_app_enable_clips)");
        logged = true;
        return 0;
    }
    clip = wgf_gfx_priv_actor_create(WGF_ACTOR_KIND_CLIP2D);
    size = size_of(clip);
    if (size == NULL) return 0;
    size[0] = size[1] = 0.0f;
    wgf_gfx_priv_actor_set_kind(WGF_ACTOR_KIND_CLIP2D, &kind);
    return clip;
}

bool wgf_clip2d_set_size(wgf_actor_t clip, float width, float height)
{
    float *size = size_of(clip);
    if (size == NULL) return false;
    size[0] = width > 0.0f ? width : 0.0f; /* NaN too */
    size[1] = height > 0.0f ? height : 0.0f;
    return true;
}

wgf_vec2_t wgf_clip2d_get_size(wgf_actor_t clip)
{
    const float *size = size_of(clip);
    return size != NULL ? wgf_vec2_make(size[0], size[1]) : wgf_vec2_make(0.0f, 0.0f);
}

static const wgf_gfx_priv_clip2d_scene_file_t scene_file = {wgf_clip2d_create, wgf_clip2d_set_size,
                                                             wgf_clip2d_get_size};

void wgf_gfx_priv_enable_clips(void)
{
    enabled = true;
    wgf_gfx_priv_set_clip2d_scene_file(&scene_file);
}
