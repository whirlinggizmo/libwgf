#include "layer/wgf_gfx_layer3d_shader_priv.h"

#include <stddef.h>

/* a headless build's dummy backend accepts the GL one, as in wgf_gfx_layer3d.c */
#if defined(SOKOL_DUMMY_BACKEND) && !defined(SOKOL_GLCORE)
#define SOKOL_GLCORE
#endif
#include "shaders/wgf_gfx_model.glsl.h"

/* The text of the lit shader's functions for a draw with shadows: what shadows (wgf_gfx_shadow.c)
 * install in the layer, linked with them alone. */

const uint8_t *wgf_gfx_priv_shadows_shader_text(sg_backend backend, bool with_shadows)
{
#if defined(SOKOL_GLCORE)
    if (backend == SG_BACKEND_GLCORE) return wgf_gfx_model_text_shadows_glsl410;
#endif
#if defined(SOKOL_GLES3)
    if (backend == SG_BACKEND_GLES3) return wgf_gfx_model_text_shadows_glsl300es;
#endif
    (void)backend;
    (void)with_shadows;
    return NULL;
}
