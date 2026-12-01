#include <emscripten.h>

#include "wgf_platform_priv.h"

/* An autopilot's rotate on the web, in a file of its own: an EM_JS's script is retained in every
 * application whose object is linked, so only an application with the autopilot's runner, which
 * names wgf_platform_rotate.c, which names this, carries it. */

/* The canvas given the size, in CSS pixels, over the page's layout of it (an autopilot's
 * rotate: a page can't turn the phone it is on). */
EM_JS(void, canvas_set_turned_size, (int width, int height), {
    const canvas = Module.canvas;
    if (!canvas) return;
    canvas.style.width = width + "px";
    canvas.style.height = height + "px";
    window.dispatchEvent(new Event("resize")); /* sokol_app sizes its framebuffer on the window's */
})

void wgf_platform_priv_set_turned_size(int width, int height)
{
    canvas_set_turned_size(width, height);
}
