#include "wgf_render.h"

#include <stdbool.h>

#include "render/wgf_gfx_render_priv.h"
#include "wgf_log.h"

/* The depth cleared where the frame is now (wgf_render_clear_depth), libwgt's way: one triangle
 * over the whole viewport at the far plane among immediate mode, its depth written whatever was
 * there, no color written, under the clip. A draw inside the pass, where ending and beginning the
 * pass again would drop what multisampling holds. Immediate mode's pipeline and matrices are left
 * as they were, so it can be called between wgf_draw_begin_3d and its end. Its own file, reached
 * by a layer through the hook its set_depth_cleared sets, so an application that doesn't clear
 * the depth doesn't link it. */

void wgf_render_clear_depth(void)
{
    sgl_pipeline pipeline;
    if (!wgf_gfx_priv_is_in_frame()) {
        static bool warned;
        if (!wgf_gfx_priv_render_is_lost() && !warned) {
            wgf_log_warn("wgf_render_clear_depth outside a frame doesn't do anything");
        }
        warned = true;
        return;
    }
    pipeline = wgf_gfx_priv_render_clear_depth_pipeline(); /* the frame's context made current */
    sgl_push_pipeline();
    sgl_load_pipeline(pipeline);
    sgl_matrix_mode_projection();
    sgl_push_matrix();
    sgl_load_identity();
    sgl_matrix_mode_modelview();
    sgl_push_matrix();
    sgl_load_identity();
    sgl_begin_triangles();
    sgl_v3f(-1.0f, -1.0f, 1.0f); /* z = w: depth 1, the far plane, on every backend */
    sgl_v3f(3.0f, -1.0f, 1.0f);
    sgl_v3f(-1.0f, 3.0f, 1.0f);
    sgl_end();
    sgl_pop_matrix();
    sgl_matrix_mode_projection();
    sgl_pop_matrix();
    sgl_matrix_mode_modelview();
    sgl_pop_pipeline();
}
