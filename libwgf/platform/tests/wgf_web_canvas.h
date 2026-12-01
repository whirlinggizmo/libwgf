#ifndef WGF_WEB_CANVAS_H
#define WGF_WEB_CANVAS_H

/* For the web tests: sizes the page's canvas, as a page's CSS does. The page sizes the canvas,
 * never the application (wgf_window_set_size doesn't change anything on the web), and the tests' page is
 * tools/run_in_browser.py's, 64 by 64. A test that requires another size calls this, before the
 * run or during it. */

#include <emscripten.h>

/* Sets the canvas's size on the page, in CSS pixels, and informs the window it was resized. */
EM_JS(void, web_canvas_set_size, (int width, int height), {
    Module.canvas.style.width = width + "px";
    Module.canvas.style.height = height + "px";
    window.dispatchEvent(new Event("resize"));
})

#endif
