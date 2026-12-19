#ifndef WGF_APP_PRIV_H
#define WGF_APP_PRIV_H

/* What the runtime draws over an application's frame, after its frame callback and before
 * gfx's end: the debug overlay's drawing (wgf_app_debug.c), NULL for none. Set only by
 * a call that shows one, so an application that never does doesn't link any of its drawing. */
typedef void (*wgf_app_priv_overlay_t)(void);
void wgf_app_priv_set_overlay(wgf_app_priv_overlay_t overlay);

/* Where the frame-rate overlay is drawn now, in logical coordinates, at `dpi_scale` framebuffer
 * pixels to a window point: x, y, and its size (wgf_app_debug.c). */
void wgf_app_priv_fps_place(float dpi_scale, float out[3]);

/* Called at each frame's end, after its drawing, with the real time since the frame before's
 * end (0 for the first) and the frame's cost: the frame stats' (wgf_app_frame_stats.c), set
 * by their first call, so an application that never requests them doesn't link any. */
typedef void (*wgf_app_priv_frame_counted_t)(double interval, float cost);
void wgf_app_priv_set_frame_counted(wgf_app_priv_frame_counted_t counted);

/* For tests: the options as a page's query would provide them ("a=1&b"), in place of the
 * application's own (wgf_app_options.c). NULL: the application's again. */
void wgf_app_priv_set_options(const char *query);

#endif
