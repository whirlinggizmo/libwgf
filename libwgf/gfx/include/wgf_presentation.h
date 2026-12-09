#ifndef WGF_PRESENTATION_H
#define WGF_PRESENTATION_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_color.h"
#include "wgf_vec2.h"
#include "wgf_vec4.h"
#include "wgf_window.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The presentation: a design size fitted to any window or screen, a phone's too.
 *
 * Set a mode and a design size first (wgf_presentation_set), so the game fits any screen, and
 * keep a HUD in the safe area (wgf_presentation_get_safe_visible).
 *
 * Without a mode, logical pixels are the window's: a phone held sideways is about 850 by 390 of
 * them, and a game laid out for a 1280 by 720 window doesn't fit it. With one, the design is
 * scaled to whatever the screen is. The world draws to the visible area
 * (wgf_presentation_get_visible), out to the screen's edges; a HUD, buttons, and text go in the
 * safe area, which leaves out what a phone's notch, rounded corners, and home indicator cover.
 * The immediate UI lays out there by itself. A game made for one orientation constrains the phone
 * to it (wgf_presentation_set_orientation). */

/* How a game's design resolution is fitted to the window or the screen.
 *
 * A game is written for a design resolution. Its logical coordinates stay the design's at any
 * window size and in fullscreen. That applies to drawing, 2D layers, the UI, the pointer and
 * touches (mapped back into those coordinates), and an autopilot's mouse. It works the same
 * on the desktop, in a resized browser window, and in fullscreen.
 *
 *   NONE     the default: logical pixels are the window's (a framebuffer pixel divided by
 *            the DPI scale), and the visible area is the window
 *   STRETCH  the design scaled to the window on each axis separately, losing its aspect
 *   FIT      scaled alike on both axes, as large as fits whole, and centered; the rest
 *            is bars (wgf_presentation_set_bar_color), with nothing drawn in them
 *   FILL     scaled alike, as small as covers the window, and centered; whatever is past
 *            the window's edges is cropped
 *   EXPAND   scaled as FIT is, but the visible area grows past the design to the
 *            window's edges, centered on it; the design is the least the game shows,
 *            and a UI anchored to the visible area's edges stays at them
 *   INTEGER  as FIT, at a whole number of framebuffer pixels to a logical one (at
 *            least 1), for pixel art; with bars around it
 *
 * wgf_presentation_set sets the mode and the design size.
 * - Set it any time. It takes effect at the next frame.
 * - An application that never sets a mode doesn't link any of the fitting code.
 * - Natively, a window whose size the application didn't set (wgf_window_set_size) opens at the
 *   design size.
 * - It returns false for a size under 1 (except with NONE, which doesn't accept a size), or a
 *   mode
 *   that isn't one. */
typedef enum wgf_presentation_mode_t {
    WGF_PRESENTATION_MODE_NONE = 0,
    WGF_PRESENTATION_MODE_STRETCH = 1,
    WGF_PRESENTATION_MODE_FIT = 2,
    WGF_PRESENTATION_MODE_FILL = 3,
    WGF_PRESENTATION_MODE_EXPAND = 4,
    WGF_PRESENTATION_MODE_INTEGER = 5
} wgf_presentation_mode_t;

WGF_API bool wgf_presentation_set(wgf_presentation_mode_t mode, int width, int height);
WGF_API wgf_presentation_mode_t wgf_presentation_get_mode(void);

/* Sets or gets the color of the bars (default: black).
 *
 * The bars, under FIT and INTEGER, are the framebuffer outside the visible area. They
 * aren't drawn in. */
WGF_API void wgf_presentation_set_bar_color(wgf_color_t color);
WGF_API wgf_color_t wgf_presentation_get_bar_color(void);
/* Returns the design resolution in use (the portrait one while the window is taller than wide,
 * when there is one: wgf_presentation_set_portrait), or the window's logical size under NONE. */
WGF_API int wgf_presentation_get_width(void);
WGF_API int wgf_presentation_get_height(void);

/* Returns what is visible now, in logical coordinates, as x, y, width, height.
 *
 * - Under STRETCH, FIT, and INTEGER, it is the design area: 0, 0, its width, its height.
 * - Under FILL, it is less of the design area.
 * - Under EXPAND, it is more, with x and y below 0 when it grows.
 *
 * The world, a backdrop, or a 2D layer's view fills this; a HUD anchored to a corner places
 * itself from the safe area (wgf_presentation_get_safe_visible), so a phone's notch doesn't
 * cover it. */
WGF_API wgf_vec4_t wgf_presentation_get_visible(void);

/* Returns the safe area: the visible area less what a phone's notch, rounded corners, and
 * home indicator cover, in logical coordinates, as x, y, width, height.
 *
 * - The world and backgrounds draw to the visible area, to the screen's edges; a HUD, buttons,
 *   and text go in this, where they aren't covered. The immediate UI lays out in it
 *   (wgf_ui.h).
 * - It is the window's safe insets (wgf_window_get_safe_inset_top and the rest, in the window's
 *   pixels) mapped into the design's coordinates: under FIT and INTEGER, bars occupy what
 *   they cover first.
 * - It is the visible area where the screen isn't covered: on a desktop, and in a page
 *   outside fullscreen on most phones. */
WGF_API wgf_vec4_t wgf_presentation_get_safe_visible(void);

/* Sets or gets the orientation the game is made for: LANDSCAPE, PORTRAIT, or ANY, either way
 * (the default).
 *
 * A game made for one orientation sets it, and libwgf constrains a phone to it:
 * - It requests the screen to be locked that way (wgf_window_request_orientation). On the web
 *   Android's Chrome grants it once the page is in fullscreen.
 * - Where there isn't a lock (iOS, or outside fullscreen), while a device with touch is held the
 *   other way (wgf_presentation_is_orientation_correct is false), libwgf suspends the game as
 *   wgf_loop_set_suspended does, and over the frame draws the phone as held, faint, a curved
 *   arrow the way to turn it, and the phone turning that way to a check mark. It is drawn, not
 *   an image, without text.
 * - A desktop's window is never held the wrong way, whatever its shape.
 * - A game that draws its own "turn your device" requests the lock with
 *   wgf_window_request_orientation instead, and reads wgf_window_get_orientation.
 *
 * Returns false for a value that isn't an orientation. */
WGF_API bool wgf_presentation_set_orientation(wgf_window_orientation_t orientation);
WGF_API wgf_window_orientation_t wgf_presentation_get_orientation(void);

/* Returns whether the device is held the way the game is made for
 * (wgf_presentation_set_orientation). False only while a device with touch is held the other
 * way, when libwgf suspends the game and draws the turn screen over it; true without
 * an orientation set, and always on a desktop. */
WGF_API bool wgf_presentation_is_orientation_correct(void);

/* Sets or gets a second design, for portrait, as its width and height: used while the window is
 * taller than wide, in place of wgf_presentation_set's size; 0 by 0 for none (the default).
 *
 * - The mode is wgf_presentation_set's. As the device turns, the design's size changes, and
 *   wgf_presentation_get_width and _height report which one is in use. A game lays out again when
 *   wgf_window_is_orientation_changed reports the window turned.
 * - Under NONE it is retained, and used once a mode is set.
 *
 * Returns false for a size below 0, or one side 0 and not the other. */
WGF_API bool wgf_presentation_set_portrait(int width, int height);
WGF_API wgf_vec2_t wgf_presentation_get_portrait(void);

/* Returns how many framebuffer pixels make a logical pixel, across.
 *
 * Under STRETCH each axis has its own scale, and this returns the horizontal one. */
WGF_API float wgf_presentation_get_scale(void);

#ifdef __cplusplus
}
#endif

#endif
