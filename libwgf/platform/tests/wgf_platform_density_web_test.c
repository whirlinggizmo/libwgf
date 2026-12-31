#include <emscripten.h>
#include <math.h>
#include <stdio.h>

#include "wgf_app.h"
#include "wgf_mouse.h"
#include "wgf_render.h"
#include "wgf_web_canvas.h"
#include "wgf_window.h"

/* The limit of the density (wgf_window_set_max_dpi_scale) in a browser (tools/run_in_browser.py), on a page whose
 * devicePixelRatio is stood in for: a phone's 2.625, limited to 2. The canvas has 2 pixels a CSS pixel, the DPI
 * scale is 2, and the window's size and the pointer are in CSS pixels as ever; and so as the ratio changes with a
 * zoom, below the limit (its own) and above it. */

static int failures, phase, frames;

static void expect(int ok, const char *what)
{
    if (ok) return;
    printf("FAIL: %s\n", what);
    failures++;
}

EM_JS(void, set_ratio, (double ratio), {
    Object.defineProperty(window, "devicePixelRatio", {get : () => ratio, configurable : true});
})

EM_JS(int, canvas_width, (void), { return Module.canvas.width; })
EM_JS(int, canvas_height, (void), { return Module.canvas.height; })

EM_JS(void, point_at, (int x, int y), {
    const rect = Module.canvas.getBoundingClientRect();
    Module.canvas.dispatchEvent(new MouseEvent("mousemove", {
        clientX : rect.left + x,
        clientY : rect.top + y,
        bubbles : true
    }));
})

static void expect_density(float density, const char *what)
{
    expect(fabsf(wgf_render_get_dpi_scale() - density) < 1e-4f, what);
    expect(canvas_width() == (int)(100 * density + 0.5f) && canvas_height() == (int)(60 * density + 0.5f), what);
    expect(wgf_window_get_size().x == 100 && wgf_window_get_size().y == 60, "the size in logical pixels");
    expect(fabsf(wgf_mouse_get_position().x - 40) < 0.01f && fabsf(wgf_mouse_get_position().y - 30) < 0.01f,
           "the pointer in logical pixels");
}

static void on_frame(void *user)
{
    static const float ratios[] = {2.625f, 1.5f, 3.0f};
    static const float densities[] = {2.0f, 1.5f, 2.0f};
    static const char *const names[] = {"2.625 limited to 2", "a zoom out, to 1.5, as it is",
                                        "a zoom in, limited again"};
    (void)user;
    if (frames++ % 4 != 3) { /* a few frames each: what was set, then the pointer's move, is in */
        if (frames % 4 == 2) point_at(40, 30);
        return;
    }
    expect_density(densities[phase], names[phase]);
    if (++phase < 3) {
        set_ratio(ratios[phase]);
        web_canvas_set_size(100, 60);
        return;
    }
    expect(wgf_window_get_max_dpi_scale() == 2 && !wgf_window_set_max_dpi_scale(1), "fixed once the window is open");
    if (failures == 0) printf("wgf_platform_density_web_test: passed\n");
    emscripten_force_exit(failures == 0 ? 0 : 1);
}

int main(void)
{
    set_ratio(2.625);
    web_canvas_set_size(100, 60);
    expect(wgf_window_set_max_dpi_scale(2), "a limit of 2");
    wgf_app_run(NULL, NULL, on_frame, NULL, NULL);
    return 0;
}
