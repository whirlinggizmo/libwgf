#ifndef WGF_GFX_TEXTURE_PRIV_H
#define WGF_GFX_TEXTURE_PRIV_H

#include "texture/wgf_gfx_decode_priv.h"
#include <stdbool.h>
#include <stddef.h>

#include "sokol_gfx.h"
#include "wgf_color.h"
#include "wgf_texture.h"

/* Textures, for gfx's own drawing code. */

/* The sampler for a wrap on each axis, a filter, and whether to sample the mipmaps a
 * texture has (else its base level only), made the first time it's requested and
 * shared. */
sg_sampler wgf_gfx_priv_texture_sampler(wgf_texture_wrap_t wrap_u, wgf_texture_wrap_t wrap_v,
                                        wgf_texture_filter_t filter, bool mipmaps);

/* Where a texture is in the image bound for it, 0 to 1 across and down: the whole image
 * for a texture, its region of its source's for a view (wgf_texture_create_view). */
typedef struct wgf_gfx_priv_texture_uv_t {
    float u0, v0, u1, v1;
} wgf_gfx_priv_texture_uv_t;

/* What to bind to draw `texture`: its view, sampler, and size; the placeholder
 * checker's once it has FAILED (*is_placeholder set). False -- don't draw anything -- while it
 * is PENDING, for a handle that isn't a texture, or before gfx is set up.
 *
 * get_binding is for drawing that shows whole textures: it refuses a view (warned once a
 * view). get_view_binding also returns where the texture is in what is bound (`uv`): a
 * view's binding is its source's, with the view's size and region, its sampler clamped;
 * a placeholder's uv is the whole checker. */
bool wgf_gfx_priv_texture_get_binding(wgf_texture_t texture, sg_view *view, sg_sampler *sampler, int *width,
                                      int *height, bool *is_placeholder);
bool wgf_gfx_priv_texture_get_view_binding(wgf_texture_t texture, sg_view *view, sg_sampler *sampler, int *width,
                                           int *height, bool *is_placeholder, wgf_gfx_priv_texture_uv_t *uv);

/* The uvs (u0, v0, u1, v1 into `uv`) of the region x, y, width, height of a texture `tw` by
 * `th` texels, in what is bound for it (`at`, get_view_binding's). One call, not inlined at
 * each drawing call, so drawing that never shows a view incurs a call. */
void wgf_gfx_priv_texture_region_uv(const wgf_gfx_priv_texture_uv_t *at, float x, float y, float width, float height,
                                    int tw, int th, float uv[4]);

/* On while a 2D layer walks its actors, which doesn't load or change a texture: get_binding
 * returns the binding it returned last again, for the same texture, without its lookups. Off
 * again when the walk ends. */
void wgf_gfx_priv_texture_hold_bindings(bool on);

/* A render target (wgf_texture_create_target) whose color is of `format`, 0 for the screen's; `plain` with one
 * sample a pixel and no depth, whatever the screen has. */
wgf_texture_t wgf_gfx_priv_texture_create_target_of(int width, int height, sg_pixel_format format, bool plain);

/* A render target's (wgf_texture_create_target): what a pass into it draws into, and its
 * size; false for a texture that isn't one. And what a pass into it starts cleared to
 * (wgf_render_set_target_clear_color), stored with it: transparent black unset, and read
 * back for a texture that isn't one. */
bool wgf_gfx_priv_texture_get_target(wgf_texture_t texture, sg_attachments *attachments, int *width, int *height);
/* Whether `texture` is a live texture (a stale handle warned, as any call's). */
bool wgf_gfx_priv_texture_is_texture(wgf_texture_t texture);
/* A READY texture's RGBA image as it is sampled (a target's with MSAA: the one its samples
 * resolve into; a file's: its largest level), and its size, for reading it back; false for
 * one that isn't READY, a compressed one (KTX), or a handle that isn't a texture. */
bool wgf_gfx_priv_texture_get_readable_image(wgf_texture_t texture, sg_image *image, int *width, int *height);
bool wgf_gfx_priv_texture_set_clear_color(wgf_texture_t texture, wgf_color_t color);
wgf_color_t wgf_gfx_priv_texture_get_clear_color(wgf_texture_t texture);

/* One more reference to `texture`, as a sprite retains on the texture it shows; dropped
 * with wgf_resource_release. Nothing for a handle that isn't a texture. */
void wgf_gfx_priv_texture_retain(wgf_texture_t texture);

/* An image in memory (a glTF's), decoded to RGBA with its mipmaps (wgf_gfx_decode_priv.h):
 * natively on any thread, done at once; in a page the browser's, pending until decoded_wait
 * reports DONE, which a caller queries on the main thread (in its finish, or a step) before it
 * reads it. NULL (warned, naming `what`) when it isn't an image the decoder reads, natively,
 * or for memory; one that FAILED in a page is reported by decoded_wait (warned), and freed by its
 * caller. Freed with decoded_free, or made a texture, READY, on the main thread with
 * create_decoded, which takes it (0 when the GPU didn't). */
void *wgf_gfx_priv_texture_decode(const unsigned char *bytes, int size, const char *what);
/* The same with its first level alone, for a caller that changes its pixels first (an image
 * font's key made transparent): those pixels, RGBA, and its size; then its mipmaps built
 * from them (false for no memory: still made a texture or freed as it is). */
void *wgf_gfx_priv_texture_decode_base(const unsigned char *bytes, int size, const char *what);
unsigned char *wgf_gfx_priv_texture_decoded_base(void *decoded, int *width, int *height);
bool wgf_gfx_priv_texture_decoded_build_mipmaps(void *decoded);
void wgf_gfx_priv_texture_decoded_free(void *decoded);
/* The same, decoded now on every target by stb_image, for a caller that can't wait for one
 * (RmlUi requests a document's images as it lays out): what retains stb_image's decoders in a page,
 * so only an application with documents links them there. */
void *wgf_gfx_priv_texture_decode_now(const unsigned char *bytes, int size, const char *what);
/* Whether a decode is done (its pixels and, unless it is a decode_base's, its mipmaps in),
 * pending (the browser's), or FAILED (warned, naming `what`). Natively always DONE. */
wgf_gfx_priv_decode_state_t wgf_gfx_priv_texture_decoded_wait(void *decoded, const char *what);
/* A decoded image's first level, RGBA, 8 bits a channel, and its size. */
const unsigned char *wgf_gfx_priv_texture_decoded_pixels(const void *decoded, int *width, int *height);
wgf_texture_t wgf_gfx_priv_texture_create_decoded(void *decoded);

struct wgf_gfx_priv_ktx_t; /* texture/wgf_gfx_ktx_priv.h */

/* Compressed textures (KTX). The file to read for `path`, a texture's "name.ktx": this
 * GPU's variant (name.bc7.ktx, name.astc.ktx, name.etc2.ktx, the first it can sample),
 * or name.png when it can't sample any; a variant named outright is itself. False for a
 * path that isn't a .ktx, or too long for `out`. Before gfx runs: name.png. The main
 * thread queries the GPU the first time; a worker may call it only after the main thread
 * has, once gfx runs (a glTF's prepare, after its lister). */
bool wgf_gfx_priv_texture_ktx_path(const char *path, char *out, size_t out_size);
/* The variants this GPU is assumed to sample in place of querying it, bit i the i-th above
 * (0: none, so the PNG); -1 queries it again. For tests. */
void wgf_gfx_priv_texture_set_ktx_support(int mask);
/* A KTX file at `path` read and parsed, on any thread: the file, which *ktx points into,
 * freed with ktx_free; NULL (warned) when it can't be read or isn't one gfx can use. */
void *wgf_gfx_priv_texture_read_ktx(const char *path, const struct wgf_gfx_priv_ktx_t **ktx);
void wgf_gfx_priv_texture_ktx_free(void *file);
/* A texture of its own, READY, from a parsed KTX file, on the main thread: 0 (warned,
 * naming `what`) when this GPU can't sample its format or refused it. */
wgf_texture_t wgf_gfx_priv_texture_create_ktx(const struct wgf_gfx_priv_ktx_t *ktx, const char *what);

/* The placeholder checker, gfx's own (0 before gfx is set up): what a color texture a file
 * names but couldn't provide is drawn with. */
wgf_texture_t wgf_gfx_priv_texture_get_placeholder(void);

/* With the surface: the placeholder made at setup; every texture's GPU objects freed
 * at shutdown, loads still pending cancelled, and every handle gone. */
void wgf_gfx_priv_texture_setup(void);
void wgf_gfx_priv_texture_shutdown(void);

/* A view and its image released (either may be invalid): destroyed at once outside a frame,
 * and inside one once the frame is drawn (wgf_gfx_priv_texture_frame_drawn, after its
 * commit), as the frame's immediate draws and its layers' side layers may still sample them. */
void wgf_gfx_priv_destroy_later(sg_view view, sg_image image);
void wgf_gfx_priv_texture_frame_drawn(void);

/* The GPU's context restored (wgf_gfx_priv_render_update_context): every texture's own
 * sent again, as wgf_render.h states (a file's read again, a blank texture's last write, a
 * target's or blank texture's objects made while lost). */
void wgf_gfx_priv_texture_restore(void);
/* A texture of another file's (a glTF's image, a bitmap font's page) made again in place
 * from what that file's part decoded again: refill_decoded takes the image, as
 * create_decoded does. False (the texture left as it was) when the GPU didn't accept it. */
bool wgf_gfx_priv_texture_refill_decoded(wgf_texture_t texture, void *decoded);
bool wgf_gfx_priv_texture_refill_ktx(wgf_texture_t texture, const struct wgf_gfx_priv_ktx_t *ktx, const char *what);

#endif
