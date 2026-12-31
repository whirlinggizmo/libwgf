#ifndef WGF_RENDER_H
#define WGF_RENDER_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_color.h"
#include "wgf_material.h"
#include "wgf_texture.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The frame gfx draws into: the window.
 *
 * A frame is recorded while the application's frame callback runs, and drawn when it returns. */

/* Sets or gets the color each frame starts cleared to (default: black). */
WGF_API void wgf_render_set_clear_color(wgf_color_t color);
WGF_API wgf_color_t wgf_render_get_clear_color(void);


/* Returns the frame's size in pixels, and how many pixels make one logical pixel.
 *
 * - The DPI scale is 2 on most high-density displays.
 * - Drawing is in logical pixels: the frame is get_width() / get_dpi_scale() of them wide.
 * - While there isn't a surface, these return 0, 0, and 1.
 * - Inside a render target (wgf_render_begin_target), they return the target's size, and 1.
 *   Drawing there is in the target's own pixels, without a presentation (wgf_presentation.h).
 *   A layer's camera sees the target at its aspect ratio. */
WGF_API int wgf_render_get_width(void);
WGF_API int wgf_render_get_height(void);
WGF_API float wgf_render_get_dpi_scale(void);

/* Sets or gets the 3D scale: the fraction of the screen's pixels a 3D layer's view is drawn at
 * (default 1), as Godot's scaling_3d_scale and Unity's render scale.
 *
 * - Below 1, the 3D costs less to draw, at the cost of sharpness: at 0.5, a quarter of the
 *   pixels. Above 1, it is drawn larger and scaled down, smoothing its edges.
 * - Only layers' views on the screen are scaled (wgf_layer3d_draw and _draw_with). 2D, text,
 *   and the UI stay at the screen's pixels, so a HUD stays sharp, and the pointer and the
 *   game's coordinates are as they were. 2D drawn before a view shows where it doesn't draw
 *   anything.
 * - Each view is drawn into a target of its own, at the scale of the visible area, and drawn
 *   back over it. So immediate mode's 3D drawn after a view (wgf_draw_begin_3d) isn't hidden by the
 *   view's models; a layer's 3D shapes (wgf_shape3d.h) are, as they are drawn with it.
 * - A view drawn into a render target (wgf_render_begin_target) is drawn at the target's size,
 *   unscaled: its size is the application's.
 * - An application that never sets it doesn't link any of this.
 *
 * Returns false, without changing anything, for a scale below 0.25 or above 2. */
WGF_API bool wgf_render_set_3d_scale(float scale);
WGF_API float wgf_render_get_3d_scale(void);

/* Sets or gets how many samples a pixel a 3D layer's view of the screen is drawn with, at any time: 4 smooths its
 * edges, 1 doesn't, and 0 (the default) has the window's (WGF_WINDOW_FLAG_MSAA), which are fixed as it opens.
 *
 * - A game whose settings have smooth edges opens its window without MSAA, and sets this.
 * - A view with other samples than the window's is drawn as one at a 3D scale is: into a target of its own, drawn
 *   back over the visible area. What set_3d_scale states of such a view is so here too, and both may be set.
 * - 2D, text, and the UI have the window's samples, whatever this is.
 * - With MSAA in the window as well, the window's samples are drawn and stored too, for the 2D alone.
 * - A view drawn into a render target has the target's (wgf_render_set_target_msaa_samples).
 * - An application that never sets it doesn't link any of this.
 *
 * The getter returns what is drawn with: the window's for 0, and 1 where the GPU can't draw with 4. The setter
 * returns false, without changing anything, for a number that isn't 0, 1, or 4. */
WGF_API bool wgf_render_set_3d_msaa_samples(int samples);
WGF_API int wgf_render_get_3d_msaa_samples(void);

/* Returns frame stats: the last frame's draw calls and triangles, and the bytes the GPU stores.
 *
 * - Draw calls and triangles count every pass: the layers', the shadows', the render
 *   targets', and immediate mode's.
 * - GPU bytes count the buffers and images alive now, at their sizes as created, with each mip
 *   level and slice. A GPU's own padding isn't counted.
 * - The stats are counted as the graphics backend is called, so they cover every draw.
 *
 * Each returns 0 before the first frame. */
WGF_API int wgf_render_get_draw_calls(void);
WGF_API double wgf_render_get_triangle_count(void);
WGF_API double wgf_render_get_gpu_bytes(void);

/* Returns how many shaders are being built: those that models of the last frame require, and those built ahead
 * (wgf_layer3d_prepare_shaders).
 *
 * In a page, a model on the screen isn't drawn until its shader is built, which takes the browser a few frames,
 * or more on a phone. So a loading screen waits until its files are loaded (wgf_resource_get_pending_count),
 * draws the scene behind its cover, and lifts the cover once this is 0. Natively a shader is built as it is
 * first drawn with, and only those built ahead are counted.
 *
 * Shaders of an application's own (wgf_shader.h), and those of particles, trails, outlines, and a layer's look,
 * are built where they are first drawn with, and aren't counted: draw one behind the cover too. */
WGF_API int wgf_render_get_waiting_count(void);

/* Returns whether the GPU context is lost, and whether it was restored this frame.
 *
 * On the web, the browser drops WebGL when a phone backgrounds the page or the GPU resets,
 * and restores it later. Natively the context is never lost, and both calls always return
 * false.
 *
 * While the context is lost (is_context_lost), libwgf doesn't draw anything or send
 * anything to the GPU. Frames, ticks, input, and sound go on.
 * - A draw, a layer's draw, a document's draw, or a target begun doesn't do anything, silently.
 * - A UI is laid out and its buttons answer, but it isn't drawn.
 * - A texture, mesh, shader, font, or other resource that is loading finishes once the
 *   context is back.
 * - A target or blank texture created meanwhile receives its GPU side then.
 *
 * When the context comes back, everything is created again under the same handles, before the
 * next frame is drawn:
 * - shaders and pipelines;
 * - a texture, cubemap, environment, bitmap font's pages, or glTF file's images, read again
 *   from its file as this run has it, with nothing fetched. Each is blank until it is in,
 *   which takes a few frames;
 * - meshes, from their vertices;
 * - a blank texture, with its last write (wgf_texture.h);
 * - fonts' glyphs;
 * - RmlUi's documents' textures.
 *
 * Render targets come back blank. is_context_restored is true once, in the frame the
 * context is back in. A game that draws a target only when its content changes should draw
 * it again in that frame. */
WGF_API bool wgf_render_is_context_lost(void);
WGF_API bool wgf_render_is_context_restored(void);

/* Begins drawing into a render target (wgf_texture_create_target) instead of the screen,
 * until wgf_render_end_target.
 *
 * - Call it inside a frame. Everything then draws into the target: layers, sprites,
 *   particles, text, the UI, and immediate mode.
 * - Targets are drawn before the screen, in the order begun, so the screen shows what they
 *   drew this frame.
 * - A target begun again in the same frame retains what it drew before.
 * - Targets don't nest.
 * - A target isn't read while it is drawn into. Used inside its own pass, it doesn't draw
 *   anything there (warned once).
 * - A frame that ends inside a target ends the target (warned).
 * - In a page, a model drawn in a target for the first time may stop the frame while its shader
 *   compiles. On the screen it appears a few frames late instead. To avoid the stop, draw the
 *   model on the screen for a moment before the target.
 *
 * Returns false (logged) outside a frame, inside another target, for a texture that isn't
 * a target, or past 256 target passes in a frame. */
WGF_API bool wgf_render_begin_target(wgf_texture_t target);
WGF_API void wgf_render_end_target(void);

/* Reads the screen back as this frame ends, after its last pass and before it is shown.
 *
 * - Outside a frame, it reads the next frame.
 * - The read (wgf_texture.h) is DONE then, holding the window's framebuffer at its pixels'
 *   size (wgf_render_get_width times the DPI scale), with the top row first.
 * - In a headless build, the read FAILED.
 * - With wgf_texture_read_save, this takes a screenshot, in two steps:
 *   1. Call this in a frame.
 *   2. In a later frame, once the read is DONE (wgf_texture_read_get_status), save it with
 *      wgf_texture_read_save.
 *
 * Returns 0 if there isn't room for another read (logged). */
WGF_API wgf_texture_read_t wgf_render_read_screen(void);

/* Sets or gets the color a pass into `target` starts cleared to (default: transparent black).
 *
 * The color is stored with the target until changed. For a texture that isn't a render
 * target, the setter returns false, and the getter returns transparent black. */
WGF_API bool wgf_render_set_target_clear_color(wgf_texture_t target, wgf_color_t color);
WGF_API wgf_color_t wgf_render_get_target_clear_color(wgf_texture_t target);

/* Sets or gets how many samples a pixel `target` is drawn with: 4 smooths the edges of what is drawn into it, 1
 * doesn't, and 0 (the default) has the window's (wgf_window_get_msaa_samples).
 *
 * - Set it once the target is created. Setting another number later blanks the target, until it is drawn into again.
 * - Its samples are stored only while it is drawn into, as its depth is (wgf_texture_create_target).
 *
 * The getter returns what is drawn with, and 0 for a texture that isn't a render target. The setter returns false
 * for one, and for a number that isn't 0, 1, or 4. */
WGF_API bool wgf_render_set_target_msaa_samples(wgf_texture_t target, int samples);
WGF_API int wgf_render_get_target_msaa_samples(wgf_texture_t target);

/* Adds, clears, or counts screen effects: post-processing of the finished frame.
 *
 * The finished frame (layers, sprites, text, and the UI) is redrawn by each effect in the
 * order added. The last effect draws onto the screen.
 *
 * - An effect is a custom material (wgf_material_create_custom) whose shader is a screen
 *   effect (wgf.glsl's wgf_screen, wgf_shader.h).
 * - Its parameters are the material's, and can change any frame.
 * - An effect whose shader is still loading is skipped until it is READY. One whose shader
 *   FAILED is skipped.
 * - The chain is taken as each frame begins. Adding or clearing inside a frame shows from
 *   the next frame.
 * - The effects retain their own references to their materials, and release them when
 *   cleared.
 * - There can be up to 8 effects.
 *
 * add returns false (logged) past 8 effects, for anything but a custom material, for a
 * surface shader's material, or before gfx runs (it works from init on). */
WGF_API bool wgf_render_add_effect(wgf_material_t material);
WGF_API void wgf_render_clear_effects(void);
WGF_API int wgf_render_get_effect_count(void);

/* Sets or gets the placeholder: what a texture that has FAILED is drawn as, wherever it is
 * drawn (wgf_texture.h) (default: 0, the built-in magenta and black checker).
 *
 * - Set one of your own to show that an asset is missing your way, or to keep a jam game's
 *   look while one is: a texture that fails then draws your placeholder, stretched over what it
 *   would have filled, with your placeholder's sampling.
 * - It applies at once, to every failed texture, including those that failed before the call.
 * - While your placeholder isn't READY (loading, or failed itself), the built-in checker is
 *   drawn instead.
 * - It retains a reference to your texture, dropped when another one (or 0) is set.
 * - Set 0 to return to the built-in checker.
 * - A model file that fails is drawn as a cube of the built-in checker either way, and a
 *   cubemap that fails as its own checker.
 *
 * set_placeholder returns false for a handle that isn't a texture, or a view
 * (wgf_texture.h, wgf_texture_create_view), leaving the placeholder as it was. */
WGF_API bool wgf_render_set_placeholder(wgf_texture_t texture);
WGF_API wgf_texture_t wgf_render_get_placeholder(void);

/* Clears the depth buffer at this point in the frame, so the 3D drawn after it draws over the
 * 3D drawn before it: a held weapon over the world, a 3D HUD over the scene.
 *
 * - It clears under the clip (wgf_render_push_clip), and only there.
 * - Inside a render target, it clears the target's depth.
 * - Between wgf_draw_begin_3d and its end, it clears the visible area, and 3D immediate mode
 *   goes on as it was.
 * - A 3D layer can clear the depth itself before it draws (wgf_layer3d_set_depth_cleared).
 *
 * Outside a frame it doesn't do anything (warned). */
WGF_API void wgf_render_clear_depth(void);

/* Clips drawing to a rectangle until the matching pop.
 *
 * - The rectangle is in logical pixels from the top-left. Inside a render target, it is in
 *   the target's own pixels.
 * - Everything drawn between push and pop is clipped: immediate mode, and the 2D layers
 *   drawn there.
 * - Clips nest. Each push intersects with the clip it's pushed inside, so a scroll area
 *   inside a panel stays inside the panel.
 * - A width or height of 0 clips everything away.
 * - A render target's pass starts unclipped. The screen's clips apply again when it ends.
 * - Clips go up to 32 deep. A push past that doesn't clip anything more (warned once).
 *
 * Pop every push within the frame, and a target's within its pass. Unmatched pushes are
 * dropped at the end, with a warning, as is a pop without a push. Outside a frame, both
 * calls don't do anything (warned). */
WGF_API void wgf_render_push_clip(float x, float y, float width, float height);
WGF_API void wgf_render_pop_clip(void);

#ifdef __cplusplus
}
#endif

#endif
