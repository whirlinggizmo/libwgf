#include <math.h>
#include <stdio.h>

#include "wgf_app_priv.h"
#include "wgf_debug.h"
#include "wgf_draw.h"
#include "wgf_loop.h"
#include "wgf_presentation.h"
#include "wgf_render.h"
#include "wgf_core_format_priv.h"

/* The frame-rate overlay (wgf_debug.h): libwgt's wgt_loop_draw_fps and wgrender-c's
 * wgr_debug_enable_fps, as a setting the runtime draws, with the frame's cost beside
 * the rate. */

static struct {
    bool visible;
    wgf_font_t font;
    float x, y, size;
    wgf_color_t color;
} fps = {false, 0, 12.0f, 10.0f, 16.0f, 0x00FF00FFu}; /* lime */

/* Its style's numbers are window points from the safe area's top left: a logical pixel is the
 * presentation's scale in framebuffer pixels, a window point the DPI scale, so it is as large on
 * any screen and in any mode, and in the corner under EXPAND and FILL too. */
void wgf_app_priv_fps_place(float dpi_scale, float out[3])
{
    const wgf_vec4_t safe = wgf_presentation_get_safe_visible();
    const float scale = wgf_presentation_get_scale();
    const float points = scale > 0.0f && dpi_scale > 0.0f ? dpi_scale / scale : 1.0f; /* logical pixels a point */
    out[0] = safe.x + fps.x * points;
    out[1] = safe.y + fps.y * points;
    out[2] = fps.size * points;
}

static void draw_fps(void)
{
    char text[48];
    float place[3];
    static float cost; /* smoothed as the fps is, so the readout holds still */
    int tenths;
    cost = cost > 0.0f ? cost + 0.05f * (wgf_loop_get_frame_cost() - cost) : wgf_loop_get_frame_cost();
    tenths = (int)(cost * 10000.0f + 0.5f); /* integers: no float formatting linked */
    wgf_core_priv_format(text, sizeof(text), "%d FPS %d.%d ms", (int)(wgf_loop_get_fps() + 0.5f), tenths / 10,
                         tenths % 10);
    wgf_app_priv_fps_place(wgf_render_get_dpi_scale(), place);
    wgf_draw_text(fps.font, text, place[0], place[1], place[2], fps.color);
}

void wgf_debug_set_fps_visible(bool visible)
{
    fps.visible = visible;
    wgf_app_priv_set_overlay(visible ? draw_fps : NULL);
}

bool wgf_debug_is_fps_visible(void)
{
    return fps.visible;
}

bool wgf_debug_set_fps_style(wgf_font_t font, float x, float y, float size, wgf_color_t color)
{
    if (!isfinite(x) || !isfinite(y) || !isfinite(size) || !(size > 0.0f)) return false;
    fps.font = font;
    fps.x = x;
    fps.y = y;
    fps.size = size;
    fps.color = color;
    return true;
}

wgf_font_t wgf_debug_get_fps_font(void)
{
    return fps.font;
}

wgf_vec2_t wgf_debug_get_fps_position(void)
{
    return wgf_vec2_make(fps.x, fps.y);
}

float wgf_debug_get_fps_size(void)
{
    return fps.size;
}

wgf_color_t wgf_debug_get_fps_color(void)
{
    return fps.color;
}
