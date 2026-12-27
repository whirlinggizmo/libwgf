#ifndef WGF_GFX_LAYER3D_SHADER_PRIV_H
#define WGF_GFX_LAYER3D_SHADER_PRIV_H

#include <stdbool.h>
#include <stdint.h>

#include "sokol_gfx.h"

/* The lit shader's text that is linked only with the part that draws with it (tools/gen_shaders.py's
 * GROUPS): NULL for a backend the build doesn't have. */
typedef const uint8_t *(*wgf_gfx_priv_shader_texts_t)(sg_backend backend, bool with_shadows);

/* An environment's, or with shadows too, what is for a draw with both; and shadows'. */
const uint8_t *wgf_gfx_priv_environment_shader_text(sg_backend backend, bool with_shadows);
const uint8_t *wgf_gfx_priv_shadows_shader_text(sg_backend backend, bool with_shadows);

/* What the layer reaches each through: set as environments are installed, and shadows enabled. */
void wgf_gfx_priv_layer3d_set_environment_texts(wgf_gfx_priv_shader_texts_t texts);
void wgf_gfx_priv_layer3d_set_shadow_texts(wgf_gfx_priv_shader_texts_t texts);

#endif /* WGF_GFX_LAYER3D_SHADER_PRIV_H */
