#include <math.h>

#include "wgf_draw.h"
#include "wgf_time.h"

#include "render/wgf_gfx_render_priv.h"
#include "wgf_platform_priv.h"
#include "wgf_presentation.h"

/* The presentation modes (wgf_presentation.h): the fitting each makes of a design over
 * a framebuffer, installed by wgf_presentation_set in platform's transform (which the
 * pointer and touches go through) and, for the bars, in gfx's frame. In gfx, above
 * platform, so one call installs both, and a program that sets no mode links neither. */

static struct {
    wgf_presentation_mode_t mode;
    int width, height;
    int portrait_width, portrait_height; /* 0: none */
    wgf_window_orientation_t orientation;
} presentation;

/* The design for a framebuffer of fb_width by fb_height: the portrait one when it is taller
 * than wide and there is one. */
static void design_of(int fb_width, int fb_height, int *width, int *height)
{
    const bool portrait = presentation.portrait_width > 0 && fb_height > fb_width;
    *width = portrait ? presentation.portrait_width : presentation.width;
    *height = portrait ? presentation.portrait_height : presentation.height;
}

/* The fitting itself, for `mode` and a design of width by height, over a framebuffer
 * of fb_width by fb_height pixels: a uniform scale (but STRETCH's), the design centered,
 * and the visible area what of the logical plane the framebuffer shows, cut to the
 * design but under EXPAND (and FILL, whose design is past the framebuffer anyway). */
static void fit(wgf_presentation_mode_t mode, int width, int height, int fb_width, int fb_height,
                wgf_platform_priv_presentation_t *out)
{
    const float w = (float)width, h = (float)height, fw = (float)fb_width, fh = (float)fb_height;
    const float across = fw / w, down = fh / h;
    float scale = across < down ? across : down;
    float x0, y0, x1, y1;
    if (mode == WGF_PRESENTATION_MODE_FILL) scale = across > down ? across : down;
    if (mode == WGF_PRESENTATION_MODE_INTEGER) scale = scale >= 1.0f ? floorf(scale) : 1.0f;
    out->scale_x = out->scale_y = scale;
    if (mode == WGF_PRESENTATION_MODE_STRETCH) {
        out->scale_x = across;
        out->scale_y = down;
    }
    out->offset_x = (fw - w * out->scale_x) * 0.5f;
    out->offset_y = (fh - h * out->scale_y) * 0.5f;
    if (mode == WGF_PRESENTATION_MODE_INTEGER) { /* on whole pixels, or every edge is blurred */
        out->offset_x = floorf(out->offset_x);
        out->offset_y = floorf(out->offset_y);
    }
    /* the framebuffer's edges, in logical coordinates */
    x0 = -out->offset_x / out->scale_x;
    y0 = -out->offset_y / out->scale_y;
    x1 = (fw - out->offset_x) / out->scale_x;
    y1 = (fh - out->offset_y) / out->scale_y;
    if (mode != WGF_PRESENTATION_MODE_EXPAND) { /* the design's edges, inside the framebuffer's */
        x0 = x0 > 0.0f ? x0 : 0.0f;
        y0 = y0 > 0.0f ? y0 : 0.0f;
        x1 = x1 < w ? x1 : w;
        y1 = y1 < h ? y1 : h;
    }
    out->visible_x = x0;
    out->visible_y = y0;
    out->visible_width = x1 - x0;
    out->visible_height = y1 - y0;
    out->bars = mode == WGF_PRESENTATION_MODE_FIT || mode == WGF_PRESENTATION_MODE_INTEGER;
}

static void fill_bars(void)
{
    wgf_gfx_priv_render_fill_visible();
}

static void fitting(int fb_width, int fb_height, float dpi_scale, wgf_platform_priv_presentation_t *out)
{
    int width, height;
    (void)dpi_scale; /* a design is fitted to the framebuffer's pixels, whatever their density */
    design_of(fb_width, fb_height, &width, &height);
    fit(presentation.mode, width, height, fb_width > 0 ? fb_width : 1, fb_height > 0 ? fb_height : 1, out);
}

bool wgf_presentation_set(wgf_presentation_mode_t mode, int width, int height)
{
    if ((int)mode < WGF_PRESENTATION_MODE_NONE || mode > WGF_PRESENTATION_MODE_INTEGER) return false;
    if (mode == WGF_PRESENTATION_MODE_NONE) {
        presentation.mode = mode;
        presentation.width = presentation.height = 0;
        wgf_platform_priv_set_fitting(NULL, 0, 0);
        return true;
    }
    if (width < 1 || height < 1) return false;
    presentation.mode = mode;
    presentation.width = width;
    presentation.height = height;
    wgf_platform_priv_set_fitting(fitting, width, height);
    wgf_gfx_priv_render_set_bars(fill_bars);
    return true;
}

wgf_presentation_mode_t wgf_presentation_get_mode(void)
{
    return presentation.mode;
}

/* The design in use now, over the window's framebuffer. */
static void design_now(int *width, int *height)
{
    design_of(wgf_platform_priv_get_framebuffer_width(), wgf_platform_priv_get_framebuffer_height(), width, height);
}

int wgf_presentation_get_width(void)
{
    wgf_platform_priv_presentation_t now;
    int width, height;
    if (presentation.mode != WGF_PRESENTATION_MODE_NONE) {
        design_now(&width, &height);
        return width;
    }
    wgf_platform_priv_get_presentation(&now);
    return (int)(now.visible_width + 0.5f);
}

int wgf_presentation_get_height(void)
{
    wgf_platform_priv_presentation_t now;
    int width, height;
    if (presentation.mode != WGF_PRESENTATION_MODE_NONE) {
        design_now(&width, &height);
        return height;
    }
    wgf_platform_priv_get_presentation(&now);
    return (int)(now.visible_height + 0.5f);
}

wgf_vec4_t wgf_presentation_get_visible(void)
{
    wgf_platform_priv_presentation_t now;
    wgf_platform_priv_get_presentation(&now);
    return wgf_vec4_make(now.visible_x, now.visible_y, now.visible_width, now.visible_height);
}

wgf_vec4_t wgf_presentation_get_safe_visible(void)
{
    wgf_platform_priv_presentation_t now;
    float safe[4];
    wgf_platform_priv_get_presentation(&now);
    wgf_platform_priv_get_safe_visible(&now, safe);
    return wgf_vec4_make(safe[0], safe[1], safe[2], safe[3]);
}

/* ---- the orientation held, and the turn screen ------------------------------------------- */

/* The turn screen, over a turned frame: the visible area darkened, and in it a phone as the
 * device is held, turning a quarter to the game's orientation, again every 2.4 seconds. Drawn
 * with no text, so no font and no language. */
static void draw_turn(void)
{
    static const float corners[8] = {-1.0f, -1.0f, 1.0f, -1.0f, 1.0f, 1.0f, -1.0f, 1.0f};
    const wgf_color_t ink = wgf_color_make(235, 238, 245, 255);
    float x, y, width, height, size, t, angle, c, s, across, down, cx, cy;
    float points[8], ends[4];
    int i;
    if (!wgf_platform_priv_is_turned()) return;
    wgf_gfx_priv_render_get_visible(&x, &y, &width, &height);
    wgf_draw_rectangle(x, y, width, height, wgf_color_make(8, 10, 14, 235));
    size = (width < height ? width : height) * 0.3f;
    t = fmodf((float)wgf_time_get_seconds(), 2.4f); /* held, turning, then turned */
    t = t < 0.6f ? 0.0f : (t > 1.4f ? 1.0f : (t - 0.6f) / 0.8f);
    t = t * t * (3.0f - 2.0f * t);
    angle = t * 1.5707963f * (presentation.orientation == WGF_WINDOW_ORIENTATION_LANDSCAPE ? -1.0f : 1.0f);
    c = cosf(angle);
    s = sinf(angle);
    /* the phone as held: its long side along the screen's long side */
    across = height > width ? size * 0.28f : size * 0.5f;
    down = height > width ? size * 0.5f : size * 0.28f;
    cx = x + width * 0.5f;
    cy = y + height * 0.5f;
    for (i = 0; i < 4; i++) {
        const float px = corners[i * 2] * across, py = corners[i * 2 + 1] * down;
        points[i * 2] = cx + px * c - py * s;
        points[i * 2 + 1] = cy + px * s + py * c;
    }
    wgf_draw_polyline(points, 8, true, size * 0.05f, ink); /* 8 floats: the 4 corners */
    /* its speaker, at its top end as held (tall: above; wide: the left), so it reads as a phone */
    {
        const bool tall = height > width;
        const float speaker[4] = {tall ? -0.35f * across : -0.8f * across, tall ? -0.8f * down : -0.35f * down,
                                  tall ? 0.35f * across : -0.8f * across, tall ? -0.8f * down : 0.35f * down};
        for (i = 0; i < 2; i++) {
            ends[i * 2] = cx + speaker[i * 2] * c - speaker[i * 2 + 1] * s;
            ends[i * 2 + 1] = cy + speaker[i * 2] * s + speaker[i * 2 + 1] * c;
        }
    }
    wgf_draw_line(ends[0], ends[1], ends[2], ends[3], size * 0.05f, ink);
}

bool wgf_presentation_set_orientation(wgf_window_orientation_t orientation)
{
    if ((int)orientation < WGF_WINDOW_ORIENTATION_ANY || orientation > WGF_WINDOW_ORIENTATION_PORTRAIT) return false;
    if (orientation != WGF_WINDOW_ORIENTATION_ANY || presentation.orientation != WGF_WINDOW_ORIENTATION_ANY) {
        wgf_window_request_orientation(orientation); /* refused where nothing locks: the turn screen is the answer */
    }
    presentation.orientation = orientation;
    wgf_platform_priv_set_held_orientation((int)orientation);
    wgf_gfx_priv_render_set_overlay(orientation != WGF_WINDOW_ORIENTATION_ANY ? draw_turn : NULL);
    return true;
}

wgf_window_orientation_t wgf_presentation_get_orientation(void)
{
    return presentation.orientation;
}

bool wgf_presentation_is_turned(void)
{
    return wgf_platform_priv_is_turned();
}

bool wgf_presentation_set_portrait(int width, int height)
{
    if (width < 0 || height < 0 || (width == 0) != (height == 0)) return false;
    presentation.portrait_width = width;
    presentation.portrait_height = height;
    return true;
}

wgf_vec2_t wgf_presentation_get_portrait(void)
{
    return wgf_vec2_make((float)presentation.portrait_width, (float)presentation.portrait_height);
}

float wgf_presentation_get_scale(void)
{
    wgf_platform_priv_presentation_t now;
    wgf_platform_priv_get_presentation(&now);
    return now.scale_x;
}
