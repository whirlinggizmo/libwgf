#include "wgf_draw.h"

#include <math.h>

#include "draw/wgf_gfx_rounded_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "sokol_gfx.h" /* sokol_gl requires it first */
#include "util/sokol_gl.h"
#include "wgf_render.h"
#include "wgf_math_draw_trig_priv.h"

/* A border, as CSS draws one (wgrender-c's wgr_shape2d_draw_border): the band between the box's
 * outline, each corner rounded by its own radius, and the outline inset by each side's width,
 * each inner corner rounded by its outer radius less the wider of the two sides meeting there
 * (a circle, where CSS's is an ellipse when the two differ). The two outlines have the same
 * number of points, a corner's arc each, so the band is filled point for point. Its own file, so
 * an application not drawing any doesn't link any of it. */

#define HALF_PI 1.57079632679489661923f
#define PI 3.14159265358979323846f
#define POINTS (4 * (WGF_GFX_PRIV_ROUNDED_MAX_SEGMENTS + 1))

/* The outline of x, y, width by height, each corner its own radius (already clamped), each
 * corner `segments` edges: clockwise on the screen from the top-left corner's arc, as
 * wgf_gfx_priv_rounded_points. */
static int outline(float x, float y, float width, float height, const float radii[4], int segments, float *out)
{
    const float start[4] = {PI, PI + HALF_PI, 0.0f, HALF_PI};
    int corner, i, n = 0;
    for (corner = 0; corner < 4; corner++) {
        const float r = radii[corner];
        const float cx = corner == 0 || corner == 3 ? x + r : x + width - r;
        const float cy = corner < 2 ? y + r : y + height - r;
        for (i = 0; i <= segments; i++) {
            const wgf_vec2_t turn = draw_cos_sin(start[corner] + HALF_PI * (float)i / (float)segments);
            out[2 * n] = cx + turn.x * r;
            out[2 * n + 1] = cy + turn.y * r;
            n++;
        }
    }
    return n;
}

void wgf_draw_border(float x, float y, float width, float height, float left, float top, float right, float bottom,
                     float radius_top_left, float radius_top_right, float radius_bottom_right,
                     float radius_bottom_left, wgf_color_t color)
{
    float outer[2 * POINTS], inner[2 * POINTS];
    const float l = fmaxf(left, 0.0f), t = fmaxf(top, 0.0f), r = fmaxf(right, 0.0f), b = fmaxf(bottom, 0.0f);
    /* borders wider than the box fill it: the inside stays within the box */
    const float ix = x + fminf(l, width), iy = y + fminf(t, height);
    const float iw = fmaxf(width - l - r, 0.0f), ih = fmaxf(height - t - b, 0.0f);
    const float wanted[4] = {radius_top_left, radius_top_right, radius_bottom_right, radius_bottom_left};
    const float sides[4] = {fmaxf(l, t), fmaxf(r, t), fmaxf(r, b), fmaxf(l, b)};
    float radii[4], inner_radii[4], largest = 0.0f;
    int corner, n, i, segments;
    if (!wgf_gfx_priv_is_in_frame()) return;
    if (!(width > 0.0f) || !(height > 0.0f) || !(l + t + r + b > 0.0f)) return;
    for (corner = 0; corner < 4; corner++) {
        radii[corner] = wgf_gfx_priv_rounded_radius(width, height, wanted[corner]);
        inner_radii[corner] = wgf_gfx_priv_rounded_radius(iw, ih, radii[corner] - sides[corner]);
        largest = fmaxf(largest, radii[corner]);
    }
    segments = wgf_gfx_priv_rounded_segments(largest * wgf_render_get_dpi_scale());
    n = outline(x, y, width, height, radii, segments, outer);
    outline(ix, iy, iw, ih, inner_radii, segments, inner);
    sgl_begin_triangles();
    sgl_c4b((uint8_t)wgf_color_get_red(color), (uint8_t)wgf_color_get_green(color),
            (uint8_t)wgf_color_get_blue(color), (uint8_t)wgf_color_get_alpha(color));
    for (i = 0; i < n; i++) {
        const int j = (i + 1) % n;
        sgl_v2f(inner[2 * i], inner[2 * i + 1]);
        sgl_v2f(outer[2 * i], outer[2 * i + 1]);
        sgl_v2f(outer[2 * j], outer[2 * j + 1]);
        sgl_v2f(inner[2 * i], inner[2 * i + 1]);
        sgl_v2f(outer[2 * j], outer[2 * j + 1]);
        sgl_v2f(inner[2 * j], inner[2 * j + 1]);
    }
    sgl_end();
}
