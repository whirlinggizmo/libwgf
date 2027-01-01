#ifndef WGF_PLATFORM_PRIV_H
#define WGF_PLATFORM_PRIV_H

#include <stdbool.h>

#include "sokol_app.h" /* sapp_event: input reads the window's events in sokol's form */
#include "sokol_gfx.h" /* sg_environment, sg_swapchain: what gfx draws with and into */

/* The window system, under gfx and app, as wgrender's wgr_platform: sokol_app
 * (wgf_platform_system_sokol.c, with _native.c or _web.c for what differs), or none
 * in a headless build (wgf_platform_system_headless.c), whose frames run as fast as
 * requested with no window. Sizes here are framebuffer pixels unless named logical. */

typedef struct wgf_platform_priv_desc_t {
    void (*init)(void);
    void (*frame)(void);
    void (*event)(const sapp_event *event);
    void (*shutdown)(void);
    int width, height; /* logical */
    const char *title;
    bool fullscreen;
    bool high_dpi;
    bool vsync;
    bool transparent;
    bool resizable;
    bool decorated;
    bool visible;
    bool msaa; /* request 4 samples a pixel */
} wgf_platform_priv_desc_t;

/* Open the window and run: returns once the application has quit (desktop, headless natively),
 * or at once, the browser (web) or node (headless web) running the frames. */
void wgf_platform_priv_run(const wgf_platform_priv_desc_t *desc);

/* The frames stepped by the caller, where the platform doesn't own its loop (headless): start
 * opens the run and calls init; step runs a frame, and, once a quit is requested, calls shutdown
 * and returns false; stop calls shutdown at once. Where a window system owns the loop (sokol_app,
 * natively, on the web, and on Android), start refuses, and step and stop don't do anything. */
bool wgf_platform_priv_start(const wgf_platform_priv_desc_t *desc);
bool wgf_platform_priv_step(void);
void wgf_platform_priv_stop(void);
void wgf_platform_priv_request_quit(void);

int wgf_platform_priv_get_framebuffer_width(void);
int wgf_platform_priv_get_framebuffer_height(void);
float wgf_platform_priv_get_dpi_scale(void); /* 1 or more, within the application's limit where it is limited */

/* The presentation (wgf_presentation.h) as a transform: a framebuffer pixel is
 * offset + logical * scale, on each axis; the visible area is in logical coordinates;
 * `bars` when what is outside it is the presentation's bars (FIT, INTEGER), which
 * aren't drawn in. */
typedef struct wgf_platform_priv_presentation_t {
    float scale_x, scale_y;
    float offset_x, offset_y;
    float visible_x, visible_y, visible_width, visible_height;
    bool bars;
} wgf_platform_priv_presentation_t;

/* A fitting: the transform for the framebuffer's size and DPI scale. */
typedef void (*wgf_platform_priv_fitting_t)(int framebuffer_width, int framebuffer_height, float dpi_scale,
                                            wgf_platform_priv_presentation_t *out);

/* Now's transform: the fitting's, else NONE's (the DPI scale, no offset, the whole
 * framebuffer visible). */
void wgf_platform_priv_get_presentation(wgf_platform_priv_presentation_t *out);
/* Set by wgf_presentation_set, so an application that never sets a mode doesn't link any of the
 * fitting; NULL for NONE. With a design size, a window whose size the application didn't
 * set opens at it. */
void wgf_platform_priv_set_fitting(wgf_platform_priv_fitting_t fitting, int design_width, int design_height);
/* Whether a mode is set: input maps through the presentation then, else through the
 * DPI scale it is given. */
bool wgf_platform_priv_is_presented(void);
/* Samples a pixel the window's framebuffer has: 1, or what MSAA obtained. */
int wgf_platform_priv_get_sample_count(void);
/* Whether quitting means anything: false on the web, where the page stays. */
bool wgf_platform_priv_can_quit(void);
/* What gfx draws with and into, as sokol_glue provides them to sokol_gfx: the device, as
 * sokol's environment, once the window exists, and the frame's swapchain, each
 * frame. A headless build provides the dummy backend's, at the window's size. As
 * wgrender's wgri_platform_environment and _swapchain. */
sg_environment wgf_platform_priv_get_environment(void);
sg_swapchain wgf_platform_priv_get_swapchain(void);
/* An image's pixels into `rgba` (width * height * 4 bytes, the bottom row of GL's
 * framebuffer first: a render target's top row, since gfx stores them top row first),
 * read on the GPU's own thread outside any pass. Here, not in gfx, since only the file
 * compiling sokol sees the GL calls it loads. False where it can't be read: the dummy
 * backend (headless) or an image GL doesn't have. */
bool wgf_platform_priv_read_image(sg_image image, int width, int height, unsigned char *rgba);
/* The window's framebuffer as the frame left it (after its last pass, before it is shown),
 * `width` by `height` into `rgba`, GL's bottom row first. False where it can't be read
 * (headless). */
bool wgf_platform_priv_read_screen(int width, int height, unsigned char *rgba);
/* Seconds the display shows a frame for, measured. */
double wgf_platform_priv_get_frame_duration(void);

/* The GPU's context, which the web's WebGL loses (a phone backgrounding the page, a GPU
 * reset) and the browser may restore: sokol_app cancels the loss's event (its listener
 * returns true to Emscripten, which calls preventDefault), so the browser restores it; it
 * also sends SUSPENDED and RESUMED, which aren't needed, since the canvas's context is queried
 * here directly (the loss shows there before its event). Natively there isn't a loss (false
 * and 0 always); a headless build is lost when a test specifies so
 * (wgf_platform_priv_headless_set_gpu_lost). */
bool wgf_platform_priv_gpu_is_lost(void);
/* How many times the context has come back since the application started: a loss and its
 * return between two frames show here alone. */
unsigned wgf_platform_priv_gpu_get_restores(void);
/* A page is offered a frame whether or not the GPU has finished the ones before it, so a GPU
 * that is behind is left more and more of them, each shown later after its input (and in some
 * browsers the page stops for a third of a second when there are too many). `sent` is called as
 * a frame's drawing ends, and `is_ready` answers whether the next may be drawn: always, until a
 * frame is unfinished after 250 ms; then false while three are, for a second at most, until the
 * GPU has kept up for a second. Elsewhere the swapchain does this, and they do nothing. */
void wgf_platform_priv_gpu_frame_sent(void);
bool wgf_platform_priv_gpu_is_ready(void);
/* Emscripten's side of a context given back: its tables' objects let go of, and its
 * extensions enabled again. Called by wgf_platform_sokol_impl.c, which declares it itself;
 * defined on the web alone. */
void wgf_platform_priv_gpu_reset(void);
/* sokol_gfx's objects on a context lost, then given back (WebGL2 only; elsewhere these do
 * nothing, and restore returns true): `lost` reads the context's one lost error, so a
 * sokol check doesn't trip on it (the GPU isn't called after it until restore); `restore`
 * creates every live buffer, image, sampler, shader, and view again under its own id, so
 * every handle gfx, sokol_gl, and sokol_fontstash store stays good: sokol's own objects,
 * every shader from what was retained of its description, and every buffer and image empty but
 * those made with at most 16 KB of data, sent again as they were made (a white texture, a
 * quad, a table, the placeholder checker); what is bigger, its owner sends again. False
 * when something couldn't be created. Here, since only the file compiling sokol sees its
 * objects. */
void wgf_platform_priv_gpu_lost(void);
bool wgf_platform_priv_gpu_restore(void);
/* What restore requires, retained from sokol_gfx's creates from now on (true, at gfx's start, on
 * sokol's trace hooks, calling on to those installed before), or let go of (false, at its
 * stop). WebGL2 only: elsewhere it doesn't retain anything. */
void wgf_platform_priv_gpu_keep(bool keep);

/* What each pipeline applied is exchanged for, from here on; NULL for itself (wgf_platform_sokol_impl.c). Set
 * for a pass whose image isn't of the format every pipeline is made for, the screen's. */
void wgf_platform_priv_set_pipeline_exchange(sg_pipeline (*hook)(sg_pipeline pipeline));

/* From here on, a uniform block its shader has already isn't sent again, and one that differs is sent as
 * far as it does (wgf_platform_sokol_impl.c): a 3D layer's draws share most of theirs. On the web, a draw's
 * vertices are set from vertex arrays, and the large blocks of a shader made after this are in uniform buffers. */
void wgf_platform_priv_keep_uniforms(void);

/* A shader's text as sokol_gfx's compiling is given it from here on, to be freed, or NULL where it is `source`
 * itself: what compiles a shader ahead of sokol_gfx compiles this text, or the browser compiles it twice, the second
 * time as it is first drawn with. */
char *wgf_platform_priv_shader_text(const char *source);

/* sokol_app only: maintain the application while the loop runs (true), and allow it to
 * end (false). On the web, main returns while the browser runs the frames, which
 * would otherwise end the application before the first; natively, nothing to do. */
void wgf_platform_priv_sokol_hold(bool hold);

#if defined(__ANDROID__)
/* Android: what sees each of the activity's input events before sokol_app does, returning true
 * for one it took (gamepads' events, wgf_platform_gamepad_android.c, set while pads are open);
 * NULL for none. Defined in wgf_platform_system_android.c. */
typedef struct AInputEvent AInputEvent;
extern bool (*wgf_platform_priv_android_input)(const AInputEvent *event);
/* Android: the calling thread's JNI environment (a JNIEnv *), the thread attached to Java once
 * and detached as it ends; NULL without an activity. */
void *wgf_platform_priv_android_java(void);
#endif
/* sokol_app only: run the window `app` describes. sapp_run where the application owns its
 * entry; on Android it is kept for sokol_main to return, once the application's main has. */
void wgf_platform_priv_sokol_start(const sapp_desc *app);
#if defined(__ANDROID__)
/* sokol_app's window on Android, the activity's (an ANativeWindow), or NULL while it hasn't
 * one: what sokol keeps, read in wgf_platform_sokol_impl.c. */
struct ANativeWindow *wgf_platform_priv_android_window(void);
/* The density the surface is drawn at: the display's, or the application's limit (wgf_window_set_max_dpi_scale), once
 * the window's buffers have its size; and an event's touches placed in the surface's pixels. */
float wgf_platform_priv_android_get_density(void);
void wgf_platform_priv_android_place_touches(sapp_event *event);
/* The application's vsync on sokol_app's surface, which sokol doesn't set on Android: once a
 * surface, called each frame. */
void wgf_platform_priv_android_apply_vsync(void);
/* A key's event raised through sokol_app (wgf_platform_sokol_impl.c): SAPP_EVENTTYPE_KEY_DOWN or
 * _KEY_UP with a sapp_keycode, or _CHAR with a Unicode character; false before events flow. */
bool wgf_platform_priv_android_key(int type, int code, unsigned modifiers, bool repeat);
/* Android's fullscreen, immersive mode: the system bars hidden (a swipe shows them for a moment),
 * the window drawn under them and into a display cutout's strip. Set on the activity's thread,
 * where Android requires it, at the next turn of its looper (wgf_platform_system_android.c);
 * whether it is set. */
void wgf_platform_priv_android_set_immersive(bool immersive);
bool wgf_platform_priv_android_is_immersive(void);
#endif
/* sokol_app only: before each frame, what the page's own elements were given since (the
 * web's on-screen keyboard: wgf_platform_priv_show_keyboard), delivered as the window's
 * events through `deliver`; natively nothing. */
void wgf_platform_priv_sokol_poll(void (*deliver)(const sapp_event *event));

/* Frame pacing, for a target fps: the next frame is due in `wait` seconds (0 or
 * less: now). Natively this sleeps until then and says to run the frame; on the
 * web, where the browser offers frames, it reports whether to run this one. */
bool wgf_platform_priv_pace(double wait);

/* Whether frames wait for a display: true at start. A headless build runs unpaced as
   fast as it can (an autopilot run's, whose time is its own); a window's frames are the
   display's either way. Unpaced, wgf_platform_priv_pace doesn't wait either. */
void wgf_platform_priv_set_paced(bool paced);

void wgf_platform_priv_set_title(const char *title);
/* The window's icon from RGBA pixels, `width` by `height` (`size` bytes, width x height x 4):
 * false where there isn't one to set (headless doesn't store anything). */
bool wgf_platform_priv_set_icon(const unsigned char *rgba, int size, int width, int height);
/* Each frame's end: the window's size stored, for wgf_window_is_resized. */
void wgf_platform_priv_window_end_frame(void);
/* On the web the page sizes the canvas, so this doesn't change anything and returns true. */
bool wgf_platform_priv_set_size(int width, int height); /* logical */
/* Gets the size (logical) the window has before it opens, where the platform knows it: on the
 * web, the canvas's on the page. False natively, where it is the size the application set. */
bool wgf_platform_priv_get_unopened_size(int *width, int *height);
bool wgf_platform_priv_has_fullscreen(void);
void wgf_platform_priv_set_fullscreen(bool fullscreen);
bool wgf_platform_priv_is_fullscreen(void);
#ifdef __EMSCRIPTEN__
/* The web's fullscreen: requested at once, and when the browser refuses (it grants it only
 * inside a tap, a click, or a key press), requested again inside the next one, until granted or
 * no longer wanted. Leaving doesn't require a tap. */
void wgf_platform_priv_web_request_fullscreen(bool fullscreen);
/* Whether the page is in fullscreen now, as the browser reports (document.fullscreenElement),
 * not as sokol_app last set it. */
bool wgf_platform_priv_web_is_fullscreen(void);
#endif
void wgf_platform_priv_set_visible(bool visible);
bool wgf_platform_priv_is_visible(void);
void wgf_platform_priv_set_style(bool resizable, bool decorated);
bool wgf_platform_priv_is_focused(void);
/* Headless only: whether the window reads focused, for a test (focused to start). */
void wgf_platform_priv_set_test_focused(bool focused);

/* Where the window is on the desktop, its top-left in the desktop's coordinates, and
 * the monitors: false, or one monitor the size of the screen, where the platform
 * doesn't place windows (the web; a Wayland desktop). Monitor sizes are logical. */
bool wgf_platform_priv_set_position(int x, int y);
bool wgf_platform_priv_get_position(int *x, int *y);
int wgf_platform_priv_get_monitor_count(void);
int wgf_platform_priv_get_monitor(void);
bool wgf_platform_priv_set_monitor(int monitor);
bool wgf_platform_priv_get_monitor_rect(int monitor, int *x, int *y, int *width, int *height);
const char *wgf_platform_priv_get_monitor_name(int monitor);
void wgf_platform_priv_lock_mouse(bool locked);
bool wgf_platform_priv_is_mouse_locked(void);
void wgf_platform_priv_show_mouse(bool shown);
/* The cursor's shape (sapp_mouse_cursor's values, wgf_mouse_cursor_t's); the clipboard's
 * text (on the web, what the page was last given or pasted); a URL opened in the system's
 * browser (a new tab on the web); and what the device has: touch, a fine pointer (a mouse),
 * and its system (wgf_window_os_t). */
void wgf_platform_priv_set_cursor(int cursor);
void wgf_platform_priv_set_clipboard(const char *text);
const char *wgf_platform_priv_get_clipboard(void);
bool wgf_platform_priv_open_url(const char *url);
/* An on-screen keyboard, for a text field being typed into (the ui's documents request it, as
 * RmlUi does), shown or hidden, the caret at x, y (logical) on a line `height` tall: on the
 * web a hidden input element of the page's, focused there so a phone shows its keyboard,
 * what is typed into it delivered as the window's typed characters, Backspace, and Enter
 * (wgf_platform_priv_sokol_poll); on Android Java's InputMethodManager, its keys arriving as a
 * keyboard's; on a desktop nothing;
 * headless, only stored, for a test. Shown: whether it was last requested. */
void wgf_platform_priv_show_keyboard(bool shown, float x, float y, float height);
bool wgf_platform_priv_is_keyboard_shown(void);
bool wgf_platform_priv_has_touch(void);
bool wgf_platform_priv_has_fine_pointer(void);
int wgf_platform_priv_get_os(void);
/* The safe area's insets in logical pixels, top, right, bottom, left, into `insets`, before
 * they are held to the window's size: on the web the page's CSS safe-area insets less what
 * lies outside the canvas; on Android the system bars' and the cutout's; on a desktop 0. */
void wgf_platform_priv_get_safe_insets(int insets[4]);
/* The safe area in `presentation`'s logical coordinates, as x, y, width, height into `out`:
 * its visible area less what the window's safe insets cover (wgf_window_get_safe_inset_*,
 * from the framebuffer's edges, through its scale and offset). Never past the visible area,
 * nor under 0 across or down. */
void wgf_platform_priv_get_safe_visible(const wgf_platform_priv_presentation_t *presentation, float out[4]);
/* The screen held one way (wgf_window_orientation_t's values), or let go (0): whether the
 * request was made (false natively). The lock granted, read at each frame's start (web:
 * wgf_platform_priv_sokol_poll), ANY natively; whether a lock can be requested. */
bool wgf_platform_priv_request_orientation(int orientation);
/* The orientation the presentation holds the game to (wgf_presentation_set_orientation's,
 * wgf_window_orientation_t's values; 0 for none). */
void wgf_platform_priv_set_held_orientation(int orientation);
int wgf_platform_priv_get_held_orientation(void);
/* Whether the window is held against that orientation: on a device with touch, or in a run an
 * autopilot rotated (wgf_platform_priv_rotate). The app stops ticks while it is. */
bool wgf_platform_priv_is_turned(void);
/* An autopilot's `rotate`: the window's width and height swapped, as a phone turned, and the
 * run a phone's from then on (wgf_platform_priv_is_turned). Natively and headless as
 * wgf_window_set_size; on the web the canvas's size on the page, set in its style. */
void wgf_platform_priv_rotate(void);
/* The run a phone's from now (wgf_platform_priv_rotate's, which is in a file of its own,
 * wgf_platform_rotate.c: only an autopilot's runner names it, so another application doesn't link it or
 * the web's script under it). */
void wgf_platform_priv_set_rotated(void);
/* The window resized for wgf_platform_priv_rotate, as each platform can. */
void wgf_platform_priv_set_turned_size(int width, int height);
int wgf_platform_priv_get_orientation_lock(void);
bool wgf_platform_priv_can_lock_orientation(void);

/* Headless builds only, for tests: the DPI scale the window reports (1 by default). */
void wgf_platform_priv_headless_set_dpi_scale(float scale);
/* Headless builds only, for tests: the safe area's insets the window reports, in logical
 * pixels, as a phone's page reports its notch's (0 by default). */
void wgf_platform_priv_headless_set_safe_insets(int top, int right, int bottom, int left);
/* Headless builds only, for tests: the framebuffer's size, as a resized window's would
 * be, outside a run (a run sets it from the window's size). */
void wgf_platform_priv_headless_set_framebuffer(int width, int height);

/* Headless builds only, for tests: queue an event, delivered before the next
 * frame as sokol_app delivers the window's. False when the queue is full. */
bool wgf_platform_priv_headless_push_event(const sapp_event *event);

/* Headless builds only, for tests: the GPU's context lost (true) or given back (false, which
 * counts a restore), as the web's is; the dummy backend doesn't really lose anything. */
void wgf_platform_priv_headless_set_gpu_lost(bool lost);

/* A named point in startup, for measuring it: on the web a performance mark
 * (performance.mark, which DevTools and tools/measure_example_startup.py read);
 * natively nothing. wgrender's wgri_platform_mark. */
void wgf_platform_priv_mark(const char *name);

/* Whether a UI drawn last frame has a widget at a point (logical pixels), so a finger landing
 * there is the UI's, not a stick's: libwgf's UI (`which` 0) and its documents (1), each set
 * by its first frame. */
void wgf_platform_priv_input_set_ui_hit(int which, bool (*hit)(float x, float y));
bool wgf_platform_priv_input_ui_hit(float x, float y);

#endif
