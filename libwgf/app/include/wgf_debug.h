#ifndef WGF_DEBUG_H
#define WGF_DEBUG_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_color.h"
#include "wgf_font.h"
#include "wgf_vec2.h"

#ifdef __cplusplus
extern "C" {
#endif

/* For an application under development: a frame-rate overlay, and each frame's stats, read as
 * they are or recorded over a run. */

/* Sets or gets whether the frame-rate overlay is shown, for an application under development
 * (default: false).
 *
 * The overlay reads "<fps> FPS <cost> ms": the frames a second, and a frame's own cost
 * (see wgf_loop.h). The runtime draws it every frame, over everything the application drew,
 * as wgf_debug_set_fps_style specifies. An application that never shows it doesn't link its
 * drawing. */
WGF_API void wgf_debug_set_fps_visible(bool visible);
WGF_API bool wgf_debug_is_fps_visible(void);

/* Sets how the frame-rate overlay is drawn, shown or not.
 *
 * - `font` is the font to draw it in (default: 0, the built-in font).
 * - (x, y) is its position, in logical pixels (default: 12, 10).
 * - `size` is its size (default: 16).
 * - `color` is its color (default: lime, #00FF00).
 *
 * Returns false, and doesn't change anything, if `size` isn't above 0 or a number isn't finite.
 *
 * The getters return each value as it is now. */
WGF_API bool wgf_debug_set_fps_style(wgf_font_t font, float x, float y, float size, wgf_color_t color);
WGF_API wgf_font_t wgf_debug_get_fps_font(void);
WGF_API wgf_vec2_t wgf_debug_get_fps_position(void);
WGF_API float wgf_debug_get_fps_size(void);
WGF_API wgf_color_t wgf_debug_get_fps_color(void);

/* The frame stats you can read.
 *
 * - Each frame is counted as its drawing ends.
 * - A frame's time runs from the previous frame's end. It is real time, whatever the time
 *   scale, and under an autopilot too.
 * - A frame's cost is wgf_loop_get_frame_cost's.
 * - Times and costs are in seconds.
 * - A percentile is the least of the slowest share: P95 is the least of the slowest 5%. So
 *   a single slow frame in twenty shows.
 * - Every stat is 0 when there aren't any frames. */
typedef enum wgf_frame_stat_t {
    WGF_FRAME_STAT_FRAMES = 0,       /* the frames counted */
    WGF_FRAME_STAT_FPS = 1,          /* the frames over their total time */
    WGF_FRAME_STAT_TIME_MEAN = 2,
    WGF_FRAME_STAT_TIME_MEDIAN = 3,
    WGF_FRAME_STAT_TIME_P95 = 4,
    WGF_FRAME_STAT_TIME_P99 = 5,
    WGF_FRAME_STAT_TIME_SLOWEST = 6,
    WGF_FRAME_STAT_COST_MEAN = 7,
    WGF_FRAME_STAT_COST_P95 = 8,
    WGF_FRAME_STAT_COST_SLOWEST = 9
} wgf_frame_stat_t;

/* Returns a stat of the frames in the last half second.
 *
 * Frames are counted from the first call of this or wgf_debug_start_frame_recording. So
 * the first call returns 0, and later ones cover the frames since then, up to the last half
 * second. An application that never queries doesn't count any frames.
 *
 * Returns 0 for a value of `stat` that isn't a stat. */
WGF_API float wgf_debug_get_frame_stat(wgf_frame_stat_t stat);

/* Starts, stops, or reports a recording of frame stats.
 *
 * - A recording runs from the next frame's end until it is stopped. It retains its latest
 *   65,536 frames.
 * - Starting again drops what the recording contained.
 * - Once stopped, its stats are retained for reading (wgf_debug_get_recorded_frame_stat) until
 *   the next start.
 * - Stop returns false, and doesn't retain anything, if a recording wasn't started.
 * - Recording doesn't change the stats of the last half second. */
WGF_API void wgf_debug_start_frame_recording(void);
WGF_API bool wgf_debug_stop_frame_recording(void);
WGF_API bool wgf_debug_is_frame_recording(void);
/* Returns a stat of the stopped recording's frames. Returns 0 while a recording runs, or if
 * there isn't one. */
WGF_API float wgf_debug_get_recorded_frame_stat(wgf_frame_stat_t stat);
/* Copies the stopped recording's frame times, or their costs if `costs` is true, into `out`,
 * oldest first. Writes at most `count`, and returns the number written. */
WGF_API int wgf_debug_get_recorded_frame_times(float *out, int count, bool costs);

#ifdef __cplusplus
}
#endif

#endif
