#ifndef WGF_GFX_SHADER_WARM_PRIV_H
#define WGF_GFX_SHADER_WARM_PRIV_H

#include <stdbool.h>

/* Whether a shader of these two sources can be made without a wait, called each frame until it
 * can. In a page the first call starts their compiling and linking in the browser, without
 * requesting the outcome, which would stop the page until it is known (a phone's browser takes
 * hundreds of milliseconds over a lit shader); once they have ended, sokol's own compiling of
 * the same sources is answered from the browser's cache. Natively always true. The sources are
 * static strings, known by their addresses. */
bool wgf_gfx_priv_shader_warm(const char *vertex, const char *fragment);
/* Whether a shader has to be waited for at all: in a page, unless a test turned it off (below). */
bool wgf_gfx_priv_shader_is_warmed(void);
/* Every shader ready at its first call from now on: for a test that reads its first frames. */
void wgf_gfx_priv_shader_warm_none(void);

#endif
