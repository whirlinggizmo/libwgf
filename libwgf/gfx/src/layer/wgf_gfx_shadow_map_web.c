#include "layer/wgf_gfx_shadow_map_priv.h"

#include <GLES3/gl3.h>

#include "sokol_gfx.h"

unsigned wgf_gfx_priv_shadow_map_make(int size, int layers)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    if (texture == 0) return 0;
    sg_reset_state_cache(); /* what is bound is about to change under sokol */
    glBindTexture(GL_TEXTURE_2D_ARRAY, texture);
    glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_DEPTH_COMPONENT16, size, size, layers);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    sg_reset_state_cache();
    return texture;
}

void wgf_gfx_priv_shadow_map_free(unsigned texture)
{
    const GLuint gl_texture = texture;
    if (texture != 0) glDeleteTextures(1, &gl_texture);
}
