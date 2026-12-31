#ifndef WGF_GFX_RENDER_PRIV_H
#define WGF_GFX_RENDER_PRIV_H

#include <stdbool.h>

#include "sokol_gfx.h"
#include "util/sokol_gl.h"
#include "wgf_handle.h"
#include "wgf_mat4.h"

/* The frame, for gfx's own drawing code and app's runtime. */

/* sokol's pools, as wgrender and libwgt size them (sokol's defaults are 128 buffers and
 * images, 256 views): room for every texture a 2D game loads. Its default of 32 shaders is one
 * scene's: a 3D layer has a shader for each of its parts' kinds, up to 234 of them, and each fits,
 * with 150 for the other parts and the application's own. */
#define WGF_GFX_PRIV_BUFFER_POOL_SIZE 4096
#define WGF_GFX_PRIV_IMAGE_POOL_SIZE 2048
#define WGF_GFX_PRIV_VIEW_POOL_SIZE 4096
#define WGF_GFX_PRIV_SHADER_POOL_SIZE 384
#define WGF_GFX_PRIV_PIPELINE_POOL_SIZE 512

/* gfx's start and stop, run by app's runtime once the window exists: sokol_gfx on the
 * window's device (wgf_platform_priv_get_environment). Stopping frees everything gfx
 * retains: its actors, textures, and fonts. False when sokol_gfx couldn't start. */
bool wgf_gfx_priv_start(void);
void wgf_gfx_priv_stop(void);

/* A frame, at the window's size and DPI scale: recorded between begin and end, and
 * drawn at end into the window's swapchain. in_frame: between the two. */
void wgf_gfx_priv_begin_frame(void);
void wgf_gfx_priv_end_frame(void);
bool wgf_gfx_priv_is_in_frame(void);

/* Framebuffer pixels per logical pixel in the frame: the presentation's scale (the DPI scale
 * under NONE; the larger axis's under STRETCH), 1 inside a target; before a frame, the DPI
 * scale. What text is rasterized at, so its glyphs land 1:1 on the pixels. */
float wgf_gfx_priv_render_get_pixel_scale(void);
/* Where a logical point lands on the framebuffer in the frame: offset + logical * scale. */
void wgf_gfx_priv_render_get_presentation(float *offset_x, float *offset_y, float *scale_x, float *scale_y);

/* Between wgf_gfx_priv_start and _stop: the GPU can be used. Drawing is recorded only
 * inside a frame, so a draw outside one can't land in the next. */
bool wgf_gfx_priv_render_is_running(void);

/* The GPU's context (wgf_render.h's is_context_lost), queried from the platform by app's runtime
 * at a frame's start, before anything (a load's finish) can reach the GPU: lost, a call
 * doesn't reach it until it is back, and a frame begun doesn't draw anything (in_frame stays false); back,
 * sokol's objects are made again in place, then every part's restore and the textures' run,
 * before that frame. While lost, a load that would create GPU objects waits
 * (WGF_CORE_PRIV_LOAD_WAIT), and a call that would create them now leaves them to the restore. */
void wgf_gfx_priv_render_update_context(void);
bool wgf_gfx_priv_render_is_lost(void);
/* Whether the context can be lost here at all (the web): what a part retains only for a
 * restore (a blank texture's last write) is retained only where it can. */
bool wgf_gfx_priv_render_can_be_lost(void);

/* A white cube, a texel a face, and a view of it: what a custom shader's textureCube samples
 * with no cubemap set, or one still loading. The caller destroys both. */
sg_image wgf_gfx_priv_render_white_cube(sg_view *view);

/* The frame's immediate mode recording (sokol_gl), for gfx's drawing code: made
 * current, with the 2D projection -- logical pixels from the top-left, y down,
 * blended, no depth -- and an identity model-view. Call before recording, since
 * other code (fontstash) may have changed sokol_gl's state. */
void wgf_gfx_priv_render_set_2d(void);
/* That 2D projection, as a matrix (OpenGL's clip space): what a sokol_gfx draw among the
 * 2D (particles) is seen through. */
wgf_mat4_t wgf_gfx_priv_render_projection_2d(void);
/* The 2D pipeline for an alpha mode (wgf_alpha_mode_t): blended (BLEND and MASK, which
 * immediate mode can't cut out), added, or opaque. */
sgl_pipeline wgf_gfx_priv_render_pipeline_2d(int mode);

/* Immediate mode in 3D (wgf_draw_begin_3d): through `view_proj` (column by column,
 * OpenGL's clip space), into the visible area, depth tested and written; and back to 2D,
 * the whole framebuffer again. */
void wgf_gfx_priv_render_set_3d(const float view_proj[16]);
void wgf_gfx_priv_render_end_3d(void);

/* The frame's commands (wgf_gfx_render_commands.c): `replay(index)` draws with
 * sokol_gfx at this point among the frame's immediate mode, when the frame is drawn,
 * under the clip it was created under, in the open pass. False outside a frame, or out of
 * memory. */
bool wgf_gfx_priv_render_add_command(void (*replay)(int index), int index);
/* Whether a draw can join command `replay(index)`: it is the frame's last, and immediate
 * mode wasn't recorded since, so the pass, clip, viewport, and 2D projection are the ones it was
 * created under. Drawn by that command, the draw lands where a command of its own would. */
bool wgf_gfx_priv_render_is_last_command(void (*replay)(int index), int index);
/* A target's pass, its layers and commands, into the open sokol pass (the targets'
 * drawing; the screen's is the frame's own). */
void wgf_gfx_priv_render_draw_pass(int pass);

/* A command's own immediate mode: from begin to end, immediate mode records into a
 * layer of its own through `view_proj` (depth tested, 3D), which the command draws when
 * it is replayed (draw_side_layer), and the frame's state is as it was after it. */
int wgf_gfx_priv_render_begin_side_layer(const float view_proj[16]);
void wgf_gfx_priv_render_end_side_layer(void);
void wgf_gfx_priv_render_draw_side_layer(int layer);

/* Immediate mode's depth clearing pipeline, made by its first call: the depth always written, no
 * color (wgf_gfx_render_clear_depth.c); the context made current. */
sgl_pipeline wgf_gfx_priv_render_clear_depth_pipeline(void);

/* The 3D pipeline and `view_proj` loaded into immediate mode, an identity model-view;
 * nothing else changed (set_3d's viewport is its own). */
void wgf_gfx_priv_render_load_3d(const float view_proj[16]);

/* For the commands: the immediate mode recording's context; the frame's drawing of a
 * pass's layers and commands (NULL: its one layer); the clip now, and immediate mode's
 * viewport now (the visible area's in 3D, the pass's otherwise), each x, y, width,
 * height in the pass's pixels from its top-left (mirrored in a flipped pass). */
sgl_context wgf_gfx_priv_render_get_context(void);
void wgf_gfx_priv_render_set_drawing(void (*draw)(int pass));
void wgf_gfx_priv_render_get_scissor(int rect[4]);
void wgf_gfx_priv_render_get_viewport(int rect[4]);
/* The visible area, where a 3D view is drawn, in the pass's pixels as above. */
void wgf_gfx_priv_render_get_visible_viewport(int rect[4]);

/* The frame's passes: 0 the screen, then each render target begun
 * (wgf_render_begin_target, wgf_gfx_render_target.c), drawn before the screen. The pass
 * being recorded; and the one entered: `pass` 0 the screen again, its size, presentation,
 * and clips as they were, else the target `texture`'s, `width` by `height` of its own
 * pixels (a DPI scale of 1, no presentation), unclipped. Set by the targets alone. */
int wgf_gfx_priv_render_get_pass(void);
void wgf_gfx_priv_render_enter_pass(int pass, wgf_handle_t texture, int width, int height);
/* The targets' hook, set by every target begun: at the frame's end, before anything is
 * drawn (`draw` false: a target left open is ended), and after the uploads (true: each
 * target's pass drawn, before the screen's). */
void wgf_gfx_priv_render_set_targets(void (*hook)(bool draw));
/* Called as each target's pass is drawn, with its target, and with 0 as it ends (NULL: nothing): the
 * twins' (wgf_gfx_render_twins.c). */
void wgf_gfx_priv_render_set_pass_hook(void (*hook)(wgf_handle_t target));
/* From now on, a pass into a target of another format or number of samples than the screen's is drawn with
 * pipelines of its own, made from the screen's: called by what creates such a target. */
void wgf_gfx_priv_render_enable_twins(void);
/* The format of a layer's picture for bloom and grading (wgf_gfx_layer3d_look.c), whose alpha is brightness. */
#define WGF_GFX_PRIV_PICTURE_FORMAT SG_PIXELFORMAT_RGBA16F
/* The screen effects' hook (wgf_gfx_render_effect.c), set by the first effect added:
 * BEGIN as a frame starts (true: its screen's pass goes through the effects and is
 * recorded flipped, as a target's is on GL), SCREEN before the screen's pass begins
 * (`pass` turned into the frame's texture), and END after it ends, before the commit
 * (the effects drawn, the last onto the screen); the last two don't do anything in a frame
 * without effects. */
typedef enum wgf_gfx_priv_render_effects_t {
    WGF_GFX_PRIV_RENDER_EFFECTS_BEGIN,
    WGF_GFX_PRIV_RENDER_EFFECTS_SCREEN,
    WGF_GFX_PRIV_RENDER_EFFECTS_END
} wgf_gfx_priv_render_effects_t;
void wgf_gfx_priv_render_set_effects(bool (*hook)(wgf_gfx_priv_render_effects_t when, sg_pass *pass));
/* The render target drawn into now, while recording or drawing its pass; 0 the screen. A
 * texture can't be read in the pass that draws into it. The pass draws into `texture`
 * from now until 0 (the targets' draw). */
wgf_handle_t wgf_gfx_priv_render_get_target(void);
void wgf_gfx_priv_render_set_drawing_into(wgf_handle_t texture);

/* GL stores a render target's rows bottom-up (its origin is the bottom-left corner);
 * drawing into one, libwgf flips clip space's y, as libwgt does, so a target is stored
 * top-down and whatever samples it -- a sprite, a material, a custom shader -- need not
 * know. True while recording such a pass: the triangles' winding turns with it, and the
 * pipelines that cull are chosen for the other winding. `clip` is `m` (to clip space)
 * flipped so, when it is. */
bool wgf_gfx_priv_render_is_flipped(void);
wgf_mat4_t wgf_gfx_priv_render_clip(wgf_mat4_t m);

/* What immediate mode retains between frames (its scratch), freed at gfx's stop. */
void wgf_gfx_priv_draw_shutdown(void);
/* Immediate mode's scratch, grown to hold `count` floats: the caller's until its draw call
 * returns; NULL out of memory. */
float *wgf_gfx_priv_draw_scratch(int count);

/* From wgf_presentation_set: how the bars are filled from here on, when a mode has
 * them; and the fill itself, which only that hook reaches. */
void wgf_gfx_priv_render_set_bars(void (*fill)(void));
void wgf_gfx_priv_render_fill_visible(void);

/* What the frame shows, in logical pixels (the presentation's visible area,
 * wgf_presentation.h): where a 2D layer centers its view and the UI lays out. */
void wgf_gfx_priv_render_get_visible(float *x, float *y, float *width, float *height);
/* What is drawn over each frame on the screen, after everything the application drew: the turn
 * screen (wgf_presentation_set_orientation's); NULL for nothing. */
void wgf_gfx_priv_render_set_overlay(void (*draw)(void));
/* The frame's safe area, as wgf_presentation_get_safe_visible: on the screen its visible
 * area less what a phone's notch and corners cover; in a render target, all of it. Where the
 * UI lays out. */
void wgf_gfx_priv_render_get_safe_visible(float *x, float *y, float *width, float *height);

/* The clip drawing is under now (wgf_render_push_clip), in logical pixels; the whole
 * frame when one isn't pushed, which is when this is false. */
bool wgf_gfx_priv_render_get_clip(float *x, float *y, float *width, float *height);

/* The immediate mode recording's room, for tests: it starts at 65536 vertices and
 * 16384 commands, and a frame that runs out has the draws past it dropped, and
 * doubles the room for the frames after it. */
int wgf_gfx_priv_render_get_vertex_capacity(void);
int wgf_gfx_priv_render_get_command_capacity(void);

/* Frames numbered from 1 as they begin: the frame under way, and the last one that
 * ended (0 before any has). */
unsigned wgf_gfx_priv_render_get_frame(void);
unsigned wgf_gfx_priv_render_get_last_frame(void);

/* How many shaders are being built (wgf_render_get_waiting_count): the 3D layers' part's to state. */
void wgf_gfx_priv_render_set_waiting(int count);

/* The seconds since the runtime started, as the frame began: a shader's time, one for a whole frame. */
double wgf_gfx_priv_render_get_frame_seconds(void);

/* The most mipmap levels an image is created with: a 32768 wide one's, and sokol's own limit
 * while it had one. */
#define WGF_GFX_PRIV_MAX_MIPMAPS 16

/* An image created from `desc` (its data unset) with its levels' bytes, `desc->num_mipmaps` of
 * them (1 for 0), each whole and tightly packed (a cube's six faces one after another):
 * made unsealed, each level written, then sealed, as sokol accepts levels that aren't one
 * block. The image, to query its state of. */
sg_image wgf_gfx_priv_render_make_image(const sg_image_desc *desc, const void *const *levels, const size_t *sizes);

/* Bytes sent to a buffer or an image that retains them (one created with usage.copy_dst), the
 * way sokol accepts a write that outlasts its frame: written to a staging buffer and copied
 * from it (wgf_gfx_render_send.c, linked by what sends). The staging buffer is this file's,
 * one for each thing sent to, created at its first send and let go of once it hasn't been
 * sent to for half a second of frames: what is written once doesn't retain one, and what
 * is written every frame doesn't create one every frame. `size` is the same every time for
 * the same buffer or image. One send a frame for each, and none while a pass is open,
 * where sokol can't copy: false then, with nothing sent. A buffer accepts `size` bytes at its
 * start; an image, its whole first level. */
bool wgf_gfx_priv_render_send_buffer(sg_buffer buffer, const void *data, size_t size);
bool wgf_gfx_priv_render_send_image(sg_image image, const void *data, size_t size);
/* The staging buffers' hook, set by the first send: called as each frame ends (false) and
 * as gfx stops (true). */
void wgf_gfx_priv_render_set_staging(void (*hook)(bool stop));
int wgf_gfx_priv_render_get_staging_count(void); /* the staging buffers retained now, for tests */

/* A layer drawn on the screen: the frame it was drawn in and its place among the layers
 * drawn in it (1 first), into `frame` and `order`, the layer's own; nothing outside a frame,
 * or into a render target. The pointer (wgf_gfx_pointer.c) picks the layers drawn in the
 * last frame, the one drawn last first. */
void wgf_gfx_priv_render_note_drawn(unsigned *frame, int *order);

#endif
