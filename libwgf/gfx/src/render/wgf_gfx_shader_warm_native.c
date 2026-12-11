#include "render/wgf_gfx_shader_warm_priv.h"

/* Natively, and in a headless web build, a shader is made where it is first required. */
bool wgf_gfx_priv_shader_warm(const char *vertex, const char *fragment)
{
    (void)vertex;
    (void)fragment;
    return true;
}

void wgf_gfx_priv_shader_warm_none(void)
{
}
