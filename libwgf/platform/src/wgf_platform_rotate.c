#include "wgf_platform_priv.h"
#include "wgf_window.h"

/* An autopilot's rotate (wgf_platform_priv.h), in a file of its own: only the autopilot's
 * runner names it, so an application without the runner doesn't link either this or the web's script
 * that resizes the canvas (wgf_platform_rotate_web.c). */

void wgf_platform_priv_rotate(void)
{
    const wgf_vec2_t size = wgf_window_get_size();
    wgf_platform_priv_set_rotated();
    wgf_platform_priv_set_turned_size((int)size.y, (int)size.x);
}
