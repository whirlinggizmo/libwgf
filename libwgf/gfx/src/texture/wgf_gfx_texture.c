#include "wgf_texture.h"
#include "wgf_render.h"
#include "wgf_handle.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "render/wgf_gfx_render_priv.h"
#include "stb_image.h"
#include "texture/wgf_gfx_ktx_priv.h"
#include "texture/wgf_gfx_decode_priv.h"
#include "texture/wgf_gfx_texture_priv.h"
#include "wgf_asset_priv.h" /* a resource made from a path: the asset part locates it */
#include "wgf_core_fs_priv.h"
#include "wgf_core_handle_priv.h"
#include "wgf_core_load_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_log.h"
#include "wgf_core_format_priv.h"
#include "wgf_gfx_create_priv.h"

/* Textures: a resource, loaded on create through core's load pipeline. A worker reads
 * and decodes the file (stb_image) and builds its mipmaps, or reads a compressed (KTX)
 * file as it is; the main thread uploads it. Or a render target, drawn into
 * (wgf_texture_create_target). libwgt's, without what isn't drawn yet: the copy of the
 * alpha picking reads (milestone 2.5's). */

#define CHECKER_SIZE 64
#define CHECKER_SQUARE 8

typedef struct texture_t {
    wgf_core_priv_resource_t resource; /* first: the resource core's (status, path, references) */
    int width;
    int height;
    sg_image image;
    sg_view view;
    wgf_texture_wrap_t wrap_u;
    wgf_texture_wrap_t wrap_v;
    wgf_texture_filter_t filter;
    /* a render target (wgf_texture_create_target): drawn into, as the screen is */
    bool target;
    wgf_color_t clear_color; /* what a pass into it starts cleared to */
    int samples;             /* 0: the screen's (wgf_render_set_target_msaa_samples) */
    sg_pixel_format format;  /* its color's, where it isn't the screen's (create_target_of); 0 otherwise */
    bool plain;              /* one sample a pixel and no depth, whatever the screen has */
    sg_image images[2];     /* its samples (with MSAA), its depth */
    sg_view attachments[3]; /* color, resolve (with MSAA), depth */
    unsigned drawn_into;    /* the last frame it was: idle, it lets go of its samples and its depth */
    /* made blank (wgf_texture_create_blank): written by the application */
    bool blank;
    uint32_t written; /* the frame it was last written in, + 1 */
    unsigned char *kept; /* its last write, where the GPU's context can be lost (the web): sent again on its return */
    bool compressed;  /* a KTX file's levels, as they are: not read back */
    /* a view (wgf_texture_create_view): its region of `source`, a texture that isn't a view,
       at x, y, `width` by `height` texels; no GPU objects of its own */
    wgf_texture_t source;
    int x, y;
    bool warned; /* reported once that something that can't draw part of a texture was given it */
} texture_t;

typedef struct decoded_t {
    int width;
    int height;
    int mip_count;
    unsigned char *levels[WGF_GFX_PRIV_MAX_MIPMAPS]; /* malloc'd (stb_image's level 0 too) */
    wgf_gfx_priv_decode_t *pending; /* a file's decode under way (the browser's); NULL once its pixels are in */
    bool base;                      /* its first level alone, its mipmaps built by its caller (decode_base) */
} decoded_t;

static bool pool_ready;
static wgf_core_priv_handle_pool_t texture_pool;
static texture_t *textures;

/* The built-in placeholder, a texture of gfx's own, drawn for a texture that FAILED:
 * made at setup, never released before shutdown. */
static wgf_texture_t placeholder;
static sg_view placeholder_view;
/* The application's placeholder (wgf_render_set_placeholder), a reference held: drawn for a
 * texture that FAILED while it is READY itself; 0 for the built-in one. */
static wgf_texture_t chosen;
static sg_sampler samplers[3][3][3][2]; /* wrap u, wrap v, filter, mipmaps */

static texture_t *texture_of_at(wgf_texture_t texture, const char *caller)
{
    uint16_t index;
    if (!pool_ready || !wgf_core_priv_handle_pool_resolve_at(&texture_pool, texture, &index, caller)) return NULL;
    return &textures[index];
}
#define texture_of(...) texture_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

static wgf_core_priv_resource_kind_t resource_kind; /* defined below, with what it names */

static bool ensure_pool(void)
{
    if (pool_ready) return true;
    pool_ready = wgf_core_priv_handle_pool_init(&texture_pool, WGF_CORE_PRIV_HANDLE_KIND_TEXTURE, (void **)&textures,
                                                sizeof(texture_t), 16, 65535);
    if (pool_ready) wgf_core_priv_resource_register(&texture_pool, &resource_kind);
    return pool_ready;
}

sg_sampler wgf_gfx_priv_texture_sampler(wgf_texture_wrap_t wrap_u, wgf_texture_wrap_t wrap_v,
                                        wgf_texture_filter_t filter, bool mipmaps)
{
    static const sg_wrap wraps[3] = {SG_WRAP_REPEAT, SG_WRAP_CLAMP_TO_EDGE, SG_WRAP_MIRRORED_REPEAT};
    sg_sampler *sampler = &samplers[wrap_u][wrap_v][filter][mipmaps ? 1 : 0];
    if (sampler->id == SG_INVALID_ID) {
        sg_sampler_desc desc;
        const sg_filter f = filter == WGF_TEXTURE_FILTER_NEAREST ? SG_FILTER_NEAREST : SG_FILTER_LINEAR;
        memset(&desc, 0, sizeof(desc));
        desc.min_filter = f;
        desc.mag_filter = f;
        if (mipmaps && filter != WGF_TEXTURE_FILTER_LINEAR_NO_MIPMAPS) {
            desc.mipmap_filter = f;
            desc.max_lod = 1000.0f; /* every level there is */
        } else { /* the base level only (none built, or LINEAR_NO_MIPMAPS): the nearest level, the
                    LOD kept under a half. Not a max_lod of 0, which sokol reads as unset: every level */
            desc.mipmap_filter = SG_FILTER_NEAREST;
            desc.max_lod = 0.25f;
        }
        desc.wrap_u = wraps[wrap_u];
        desc.wrap_v = wraps[wrap_v];
        *sampler = sg_make_sampler(&desc);
    }
    return *sampler;
}

/* An image of `format` with `mip_count` levels, each `sizes` bytes, and a view of it;
 * false, with nothing made, when the GPU refused. */
static bool make_image_of(int width, int height, sg_pixel_format format, int mip_count,
                          const unsigned char *const *levels, const size_t *sizes, const char *label, sg_image *image,
                          sg_view *view)
{
    sg_image_desc image_desc;
    sg_view_desc view_desc;
    memset(&image_desc, 0, sizeof(image_desc));
    image_desc.width = width;
    image_desc.height = height;
    image_desc.num_mipmaps = mip_count;
    image_desc.pixel_format = format;
    image_desc.label = label;
    *image = wgf_gfx_priv_render_make_image(&image_desc, (const void *const *)levels, sizes);
    if (sg_query_image_state(*image) != SG_RESOURCESTATE_VALID) {
        sg_destroy_image(*image);
        return false;
    }
    memset(&view_desc, 0, sizeof(view_desc));
    view_desc.texture.image = *image;
    *view = sg_make_view(&view_desc);
    if (sg_query_view_state(*view) != SG_RESOURCESTATE_VALID) {
        sg_destroy_view(*view);
        sg_destroy_image(*image);
        return false;
    }
    return true;
}

/* An RGBA image of `mip_count` levels, each half the last, and a view of it. */
static bool make_image(int width, int height, int mip_count, unsigned char *const *levels, sg_image *image,
                       sg_view *view)
{
    const unsigned char *pointers[WGF_GFX_PRIV_MAX_MIPMAPS];
    size_t sizes[WGF_GFX_PRIV_MAX_MIPMAPS];
    int level, w = width, h = height;
    for (level = 0; level < mip_count; level++) {
        pointers[level] = levels[level];
        sizes[level] = (size_t)w * (size_t)h * 4;
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    return make_image_of(width, height, SG_PIXELFORMAT_RGBA8, mip_count, pointers, sizes, "wgf-texture", image, view);
}

/* --- the loader ------------------------------------------------------------ */

static void discard(void *prepared)
{
    decoded_t *decoded = (decoded_t *)prepared;
    int level;
    wgf_gfx_priv_decode_cancel(decoded->pending);
    stbi_image_free(decoded->levels[0]);
    for (level = 1; level < decoded->mip_count; level++) free(decoded->levels[level]);
    free(decoded);
}

/* Fill levels 1.. from level 0. Each level averages 2x2 texels of the previous one (the
 * last row or column repeats for odd sizes), in the stored color space, as libwgt's. */
static bool build_mipmaps(decoded_t *decoded)
{
    int lw = decoded->width, lh = decoded->height;

    decoded->mip_count = 1;
    while ((lw > 1 || lh > 1) && decoded->mip_count < WGF_GFX_PRIV_MAX_MIPMAPS) {
        const unsigned char *src = decoded->levels[decoded->mip_count - 1];
        const int sw = lw, sh = lh;
        unsigned char *dst;
        int x, y, c;
        lw = lw > 1 ? lw / 2 : 1;
        lh = lh > 1 ? lh / 2 : 1;
        dst = (unsigned char *)malloc((size_t)lw * (size_t)lh * 4);
        if (dst == NULL) return false;
        for (y = 0; y < lh; y++) {
            const int y0 = y * 2 < sh ? y * 2 : sh - 1, y1 = y * 2 + 1 < sh ? y * 2 + 1 : sh - 1;
            for (x = 0; x < lw; x++) {
                const int x0 = x * 2 < sw ? x * 2 : sw - 1, x1 = x * 2 + 1 < sw ? x * 2 + 1 : sw - 1;
                for (c = 0; c < 4; c++) {
                    const int sum = src[(y0 * sw + x0) * 4 + c] + src[(y0 * sw + x1) * 4 + c] +
                                    src[(y1 * sw + x0) * 4 + c] + src[(y1 * sw + x1) * 4 + c];
                    dst[(y * lw + x) * 4 + c] = (unsigned char)((sum + 2) / 4);
                }
            }
        }
        decoded->levels[decoded->mip_count++] = dst;
    }
    return true;
}

/* A decode done: its pixels taken, its mipmaps made. False (logged) when it FAILED, or for
 * memory; the decoded then discarded by its caller. */
static bool complete(decoded_t *decoded, const char *what)
{
    wgf_gfx_priv_decode_t *pending = decoded->pending;
    decoded->pending = NULL;
    decoded->levels[0] = wgf_gfx_priv_decode_take(pending, &decoded->width, &decoded->height);
    decoded->mip_count = 1;
    if (decoded->levels[0] == NULL) return false;
    if (!decoded->base && !build_mipmaps(decoded)) {
        wgf_log_warn("wgf_gfx_texture: %s: out of memory", what);
        return false;
    }
    return true;
}

/* The file decoded to RGBA with its mipmaps: on a worker natively; in a page its decode started,
 * the browser's, and waited for in finish. NULL (logged) when it can't be read or isn't an
 * image the decoder reads. */
static void *prepare(const char *path)
{
    unsigned char *bytes;
    int size;
    decoded_t *decoded;
    if (!wgf_core_priv_fs_read(path, &bytes, &size)) {
        wgf_log_warn("wgf_gfx_texture: %s: couldn't be read", path);
        return NULL;
    }
    decoded = (decoded_t *)calloc(1, sizeof(decoded_t));
    if (decoded != NULL) {
        decoded->pending = wgf_gfx_priv_decode_start(bytes, size, path);
        if (decoded->pending == NULL || (wgf_gfx_priv_decode_poll(decoded->pending) != WGF_GFX_PRIV_DECODE_PENDING &&
                                         !complete(decoded, path))) {
            discard(decoded);
            decoded = NULL;
        }
    }
    wgf_core_priv_fs_read_free(bytes);
    return decoded;
}

/* The binding last returned while a 2D layer walks its actors (wgf_gfx_priv_texture_hold_bindings):
 * neighbouring sprites mostly share a texture, and a walk doesn't load or change one,
 * so the same answer is returned again without its lookups. Anything here that changes what a
 * texture binds forgets it. */
static struct {
    bool on;
    wgf_texture_t texture; /* 0: none retained */
    bool ok, placeholder;
    sg_view view;
    sg_sampler sampler;
    int width, height;
    wgf_gfx_priv_texture_uv_t uv;
    bool whole; /* returned to a caller that doesn't accept a region: uv not set */
} held;

static void forget_binding(void)
{
    held.texture = 0;
}

void wgf_gfx_priv_texture_hold_bindings(bool on)
{
    held.on = on;
    held.texture = 0;
}

/* A texture's new image, READY: loaded again (wgf_asset_reload), the old image goes
 * only now the new one is made. */
static void loaded(wgf_handle_t resource, texture_t *texture_ptr, sg_image image, sg_view view, int width, int height)
{
    forget_binding();
    wgf_gfx_priv_destroy_later(texture_ptr->view, texture_ptr->image);
    texture_ptr->image = image;
    texture_ptr->view = view;
    texture_ptr->width = width;
    texture_ptr->height = height;
    wgf_core_priv_resource_loaded(resource, NULL);
}

static wgf_core_priv_load_step_t finish(void *prepared, wgf_handle_t resource)
{
    decoded_t *decoded = (decoded_t *)prepared;
    texture_t *texture_ptr = texture_of(resource);
    sg_image image = {SG_INVALID_ID};
    sg_view view = {SG_INVALID_ID};
    if (texture_ptr == NULL) return WGF_CORE_PRIV_LOAD_FAILED;
    if (decoded->pending != NULL) { /* the browser's decode: waited for, then its pixels taken */
        if (wgf_gfx_priv_decode_poll(decoded->pending) == WGF_GFX_PRIV_DECODE_PENDING) return WGF_CORE_PRIV_LOAD_WAIT;
        if (!complete(decoded, texture_ptr->resource.found)) return WGF_CORE_PRIV_LOAD_FAILED;
    }
    if (!wgf_gfx_priv_render_is_running()) return WGF_CORE_PRIV_LOAD_MORE; /* no GPU yet: wait for one */
    if (wgf_gfx_priv_render_is_lost()) return WGF_CORE_PRIV_LOAD_WAIT; /* the GPU's context lost: until it is back */
    if (!make_image(decoded->width, decoded->height, decoded->mip_count, decoded->levels, &image, &view)) {
        wgf_log_warn("wgf_gfx_texture: %s: the GPU didn't accept it (%d by %d)", texture_ptr->resource.found,
                     decoded->width, decoded->height);
        return WGF_CORE_PRIV_LOAD_FAILED;
    }
    loaded(resource, texture_ptr, image, view, decoded->width, decoded->height);
    return WGF_CORE_PRIV_LOAD_DONE;
}

static void fail(wgf_handle_t resource)
{
    wgf_core_priv_resource_failed(resource);
}

static const wgf_core_priv_loader_t loader = {"texture", prepare, finish, discard, fail, NULL, true, NULL};

/* --- compressed textures (KTX) ---------------------------------------------- */

/* textures/rock.ktx names a texture compressed for GPUs (tools/compress_textures.py):
 * rock.bc7.ktx (desktops), rock.astc.ktx (phones), rock.etc2.ktx (older phones), and
 * rock.png for anything else. The first this GPU can sample is the one loaded. libwgt's
 * (wgrender's). */
static const struct {
    const char *suffix;
    sg_pixel_format format;
} KTX_VARIANTS[] = {
    {".bc7.ktx", SG_PIXELFORMAT_BC7_RGBA},
    {".astc.ktx", SG_PIXELFORMAT_ASTC_4x4_RGBA},
    {".etc2.ktx", SG_PIXELFORMAT_ETC2_RGBA8},
};
enum { KTX_VARIANT_COUNT = sizeof(KTX_VARIANTS) / sizeof(KTX_VARIANTS[0]) };

/* Bit i: variant i usable; -1 not queried yet. Queried from the GPU on the main thread, the
 * first time a path is mapped once gfx runs (a create, or a glTF's lister, which runs in
 * a frame), not at gfx's setup, so an application that doesn't load a texture doesn't link any of this.
 * A glTF's prepare on a worker maps again only after its lister did, so it reads what
 * its job's queueing published. Before gfx runs there isn't a GPU to query: the PNG loads,
 * and it is queried later. A test's mask, when set (>= 0), in its place. */
static int ktx_supported = -1;
static int ktx_override = -1;

static bool ends_with(const char *s, const char *suffix)
{
    const size_t n = strlen(s), m = strlen(suffix);
    return n >= m && strcmp(s + n - m, suffix) == 0;
}

void wgf_gfx_priv_texture_set_ktx_support(int mask)
{
    ktx_override = mask;
}

/* Which variant `path` names outright (name.bc7.ktx), or -1. */
static int variant_of(const char *path)
{
    int i;
    for (i = 0; i < KTX_VARIANT_COUNT; i++) {
        if (ends_with(path, KTX_VARIANTS[i].suffix)) return i;
    }
    return -1;
}

bool wgf_gfx_priv_texture_ktx_path(const char *path, char *out, size_t out_size)
{
    int mask, i;
    size_t stem;
    if (path == NULL || !ends_with(path, ".ktx")) return false;
    if (ktx_supported < 0 && wgf_gfx_priv_render_is_running()) {
        ktx_supported = 0;
        for (i = 0; i < KTX_VARIANT_COUNT; i++) {
            if (sg_query_pixelformat(KTX_VARIANTS[i].format).sample) ktx_supported |= 1 << i;
        }
    }
    mask = ktx_override >= 0 ? ktx_override : ktx_supported > 0 ? ktx_supported : 0;
    if (variant_of(path) >= 0) return wgf_core_priv_format(out, out_size, "%s", path) < (int)out_size;
    stem = strlen(path) - 4;
    for (i = 0; i < KTX_VARIANT_COUNT; i++) {
        if ((mask >> i) & 1) {
            return wgf_core_priv_format(out, out_size, "%.*s%s", (int)stem, path,
                                        KTX_VARIANTS[i].suffix) < (int)out_size;
        }
    }
    return wgf_core_priv_format(out, out_size, "%.*s.png", (int)stem,
                                path) < (int)out_size; /* no compressed format here */
}

typedef struct ktx_file_t {
    unsigned char *bytes; /* the file; ktx points into it */
    wgf_gfx_priv_ktx_t ktx;
} ktx_file_t;

static void discard_ktx(void *prepared)
{
    ktx_file_t *file = (ktx_file_t *)prepared;
    if (file == NULL) return;
    if (file->bytes != NULL) wgf_core_priv_fs_read_free(file->bytes);
    free(file);
}

/* A KTX file read and parsed, on any thread: NULL (warned) when it can't be read or isn't one gfx can use. */
static void *prepare_ktx(const char *path)
{
    int size = 0;
    const char *error = NULL;
    ktx_file_t *file = (ktx_file_t *)calloc(1, sizeof(*file));
    if (file == NULL) return NULL;
    if (!wgf_core_priv_fs_read(path, &file->bytes, &size)) {
        wgf_log_warn("wgf_gfx_texture: %s: couldn't be read", path);
        discard_ktx(file);
        return NULL;
    }
    if (!wgf_gfx_priv_ktx_parse(file->bytes, (size_t)size, &file->ktx, &error)) {
        wgf_log_warn("wgf_gfx_texture: %s: %s", path, error);
        discard_ktx(file);
        return NULL;
    }
    return file;
}

/* The compressed levels as they are, in an image and its view: false (warned, naming
 * `what`) when this GPU can't sample the format, or refused it. */
static bool make_ktx_image(const wgf_gfx_priv_ktx_t *ktx, const char *what, sg_image *image, sg_view *view)
{
    if (!sg_query_pixelformat(ktx->format).sample) {
        wgf_log_warn("wgf_gfx_texture: %s: this GPU can't sample its format", what);
        return false;
    }
    if (!make_image_of(ktx->width, ktx->height, ktx->format, ktx->mip_count, ktx->levels, ktx->sizes,
                       "wgf-texture-ktx", image, view)) {
        wgf_log_warn("wgf_gfx_texture: %s: the GPU didn't accept it (%d by %d)", what, ktx->width, ktx->height);
        return false;
    }
    return true;
}

static wgf_core_priv_load_step_t finish_ktx(void *prepared, wgf_handle_t resource)
{
    const wgf_gfx_priv_ktx_t *ktx = &((const ktx_file_t *)prepared)->ktx;
    texture_t *texture_ptr = texture_of(resource);
    sg_image image = {SG_INVALID_ID};
    sg_view view = {SG_INVALID_ID};
    if (texture_ptr == NULL) return WGF_CORE_PRIV_LOAD_FAILED;
    if (!wgf_gfx_priv_render_is_running()) return WGF_CORE_PRIV_LOAD_MORE; /* no GPU yet: wait for one */
    if (wgf_gfx_priv_render_is_lost()) return WGF_CORE_PRIV_LOAD_WAIT; /* the GPU's context lost: until it is back */
    if (!make_ktx_image(ktx, texture_ptr->resource.found, &image, &view)) return WGF_CORE_PRIV_LOAD_FAILED;
    texture_ptr->compressed = true;
    loaded(resource, texture_ptr, image, view, ktx->width, ktx->height);
    return WGF_CORE_PRIV_LOAD_DONE;
}

/* This GPU's variant of a plain "name.ktx" missing or unusable: the PNG beside it, a
 * load of its own, the texture PENDING all the while. Here, where the file was looked
 * for, so the web (where a file isn't known to exist before it is fetched) falls back as
 * natively. libwgt queried the file system first, at the create. A variant named outright
 * doesn't have a fallback. */
static void fail_ktx(wgf_handle_t resource)
{
    texture_t *texture_ptr = texture_of(resource);
    char png[WGF_CORE_PRIV_FS_PATH_MAX];
    if (texture_ptr != NULL && ends_with(texture_ptr->resource.path, ".ktx") &&
        variant_of(texture_ptr->resource.path) < 0 &&
        wgf_core_priv_format(png, sizeof(png), "%.*s.png", (int)(strlen(texture_ptr->resource.path) - 4),
                 texture_ptr->resource.path) < (int)sizeof(png)) {
        wgf_log_warn("wgf_gfx_texture: %s not loaded; using %s instead", texture_ptr->resource.found, png);
        wgf_core_priv_format(texture_ptr->resource.found, sizeof(texture_ptr->resource.found), "%s", png);
        if (wgf_core_priv_load_request(&loader, png, resource)) return;
    }
    fail(resource);
}

static const wgf_core_priv_loader_t ktx_loader = {"compressed texture", prepare_ktx, finish_ktx, discard_ktx,
                                                  fail_ktx, NULL, true, NULL};

/* --- an image of another file's (a glTF's) ------------------------------------ */

/* A decode started, `base` its first level alone: done at once natively (NULL, warned, when it
 * FAILED), pending in a page until wgf_gfx_priv_texture_decoded_wait reports it is done. */
static decoded_t *start_decode(const unsigned char *bytes, int size, const char *what, bool base)
{
    decoded_t *decoded = (decoded_t *)calloc(1, sizeof(decoded_t));
    if (decoded == NULL) return NULL;
    decoded->base = base;
    decoded->pending = wgf_gfx_priv_decode_start(bytes, size, what);
    if (decoded->pending == NULL || (wgf_gfx_priv_decode_poll(decoded->pending) != WGF_GFX_PRIV_DECODE_PENDING &&
                                     !complete(decoded, what))) {
        discard(decoded);
        return NULL;
    }
    return decoded;
}

void *wgf_gfx_priv_texture_decode_base(const unsigned char *bytes, int size, const char *what)
{
    return start_decode(bytes, size, what, true);
}

wgf_gfx_priv_decode_state_t wgf_gfx_priv_texture_decoded_wait(void *data, const char *what)
{
    decoded_t *decoded = (decoded_t *)data;
    if (decoded == NULL) return WGF_GFX_PRIV_DECODE_FAILED;
    if (decoded->pending == NULL) return WGF_GFX_PRIV_DECODE_DONE;
    if (wgf_gfx_priv_decode_poll(decoded->pending) == WGF_GFX_PRIV_DECODE_PENDING) return WGF_GFX_PRIV_DECODE_PENDING;
    return complete(decoded, what) ? WGF_GFX_PRIV_DECODE_DONE : WGF_GFX_PRIV_DECODE_FAILED;
}

unsigned char *wgf_gfx_priv_texture_decoded_base(void *data, int *width, int *height)
{
    decoded_t *decoded = (decoded_t *)data;
    *width = decoded->width;
    *height = decoded->height;
    return decoded->levels[0];
}

bool wgf_gfx_priv_texture_decoded_build_mipmaps(void *data)
{
    return build_mipmaps((decoded_t *)data);
}

void *wgf_gfx_priv_texture_decode(const unsigned char *bytes, int size, const char *what)
{
    return start_decode(bytes, size, what, false);
}

void *wgf_gfx_priv_texture_decode_now(const unsigned char *bytes, int size, const char *what)
{
    int comp;
    decoded_t *decoded = (decoded_t *)calloc(1, sizeof(decoded_t));
    if (decoded == NULL) return NULL;
    decoded->levels[0] = stbi_load_from_memory(bytes, size, &decoded->width, &decoded->height, &comp, 4);
    decoded->mip_count = 1;
    if (decoded->levels[0] == NULL) {
        wgf_log_warn("wgf_gfx_texture: %s: not an image it can read (%s)", what, stbi_failure_reason());
        free(decoded);
        return NULL;
    }
    if (!build_mipmaps(decoded)) {
        wgf_log_warn("wgf_gfx_texture: %s: out of memory", what);
        discard(decoded);
        return NULL;
    }
    return decoded;
}

const unsigned char *wgf_gfx_priv_texture_decoded_pixels(const void *data, int *width, int *height)
{
    const decoded_t *decoded = (const decoded_t *)data;
    *width = decoded->width;
    *height = decoded->height;
    return decoded->levels[0];
}

void wgf_gfx_priv_texture_decoded_free(void *decoded)
{
    if (decoded != NULL) discard(decoded);
}

wgf_texture_t wgf_gfx_priv_texture_create_decoded(void *decoded_data)
{
    decoded_t *decoded = (decoded_t *)decoded_data;
    wgf_texture_t texture = 0;
    texture_t *texture_ptr;
    if (decoded == NULL) return 0;
    if (ensure_pool()) texture = wgf_core_priv_resource_add(WGF_CORE_PRIV_HANDLE_KIND_TEXTURE);
    texture_ptr = texture_of(texture);
    if (texture_ptr == NULL || !make_image(decoded->width, decoded->height, decoded->mip_count, decoded->levels,
                                           &texture_ptr->image, &texture_ptr->view)) {
        if (texture != 0) wgf_core_priv_resource_release(texture);
        discard(decoded);
        return 0;
    }
    texture_ptr->width = decoded->width;
    texture_ptr->height = decoded->height; /* READY as it was added: made from numbers */
    discard(decoded);
    return texture;
}

/* A texture's image made again from pixels, in place, under its handle (the GPU's context
 * restored): the old image and view go once the new are made. */
static bool refill(texture_t *texture_ptr, sg_image image, sg_view view, int width, int height)
{
    forget_binding();
    wgf_gfx_priv_destroy_later(texture_ptr->view, texture_ptr->image);
    texture_ptr->image = image;
    texture_ptr->view = view;
    texture_ptr->width = width;
    texture_ptr->height = height;
    return true;
}

bool wgf_gfx_priv_texture_refill_decoded(wgf_texture_t texture, void *decoded_data)
{
    decoded_t *decoded = (decoded_t *)decoded_data;
    texture_t *texture_ptr = texture_of(texture);
    sg_image image = {SG_INVALID_ID};
    sg_view view = {SG_INVALID_ID};
    bool made = false;
    if (texture_ptr != NULL && decoded != NULL &&
        make_image(decoded->width, decoded->height, decoded->mip_count, decoded->levels, &image, &view)) {
        made = refill(texture_ptr, image, view, decoded->width, decoded->height);
    }
    if (decoded != NULL) discard(decoded);
    return made;
}

wgf_texture_t wgf_gfx_priv_texture_get_placeholder(void)
{
    return placeholder;
}

/* --- the public API --------------------------------------------------------- */

/* The file to read for `path`: for a plain "name.ktx", this GPU's variant, or the PNG
 * when it doesn't have one. */
static void map_path(const char *path, char *out, size_t out_size)
{
    if (!wgf_gfx_priv_texture_ktx_path(path, out, out_size)) wgf_core_priv_format(out, out_size, "%s", path);
}

static const wgf_core_priv_loader_t *loader_of(const char *path)
{
    return ends_with(path, ".ktx") ? &ktx_loader : &loader;
}

static void init_texture(void *record)
{
    texture_t *texture_ptr = (texture_t *)record;
    texture_ptr->wrap_u = WGF_TEXTURE_WRAP_CLAMP;
    texture_ptr->wrap_v = WGF_TEXTURE_WRAP_CLAMP;
    texture_ptr->filter = WGF_TEXTURE_FILTER_LINEAR;
}

/* A target's own GPU objects, freed through a hook wgf_texture_create_target sets, so an
 * application that doesn't create one doesn't link any of it. */
static void (*free_target)(texture_t *texture_ptr);
static void (*release_idle)(void); /* set by the first target, as free_target is */

/* What a record contains past the header: its GPU image once it has one. */
/* A view's parts (wgf_texture_create_view's), reached through these, which it sets, so an
 * application that doesn't create a view doesn't link any of them. */
static void (*release_view_source)(texture_t *view);
static bool (*view_binding)(texture_t *view, sg_view *bound, sg_sampler *sampler, int *width, int *height,
                            bool *is_placeholder, wgf_gfx_priv_texture_uv_t *uv);

static void free_texture(wgf_handle_t texture, void *record)
{
    texture_t *texture_ptr = (texture_t *)record;
    (void)texture;
    forget_binding();
    wgf_gfx_priv_destroy_later(texture_ptr->view, texture_ptr->image);
    if (free_target != NULL) free_target(texture_ptr);
    free(texture_ptr->kept);
    texture_ptr->kept = NULL;
    if (texture_ptr->source != 0 && release_view_source != NULL) release_view_source(texture_ptr);
}

/* Its file side (map, loader) is set by wgf_texture_create, the only way a texture comes
 * from a file: gfx's start creates the placeholder, so a kind naming the loader from the
 * start would link the image decoder into every application, those that don't load an image too
 * (libwgt's measurement, its HISTORY's "Release web sizes"). */
static wgf_core_priv_resource_kind_t resource_kind = {.create = "wgf_texture_create",
                                                      .init = init_texture,
                                                      .free = free_texture};

wgf_texture_t wgf_gfx_priv_texture_create(const char *path)
{
    resource_kind.map = map_path;
    resource_kind.loader = loader_of;
    return ensure_pool() ? wgf_asset_priv_resource_create(WGF_CORE_PRIV_HANDLE_KIND_TEXTURE, path) : 0;
}

/* What a frame released, destroyed once it is drawn. */
static struct {
    sg_view *views;
    sg_image *images;
    int count, capacity;
} late;

void wgf_gfx_priv_destroy_later(sg_view view, sg_image image)
{
    if (view.id == SG_INVALID_ID && image.id == SG_INVALID_ID) return;
    if (wgf_gfx_priv_is_in_frame()) {
        if (late.count == late.capacity) {
            const int capacity = late.capacity > 0 ? late.capacity * 2 : 16;
            sg_view *views = realloc(late.views, sizeof(sg_view) * (size_t)capacity);
            sg_image *images = views != NULL ? realloc(late.images, sizeof(sg_image) * (size_t)capacity) : NULL;
            if (views != NULL) late.views = views;
            if (images != NULL) {
                late.images = images;
                late.capacity = capacity;
            }
        }
        if (late.count < late.capacity) {
            late.views[late.count] = view;
            late.images[late.count] = image;
            late.count++;
            return;
        }
        wgf_log_error("wgf_gfx_texture: no memory to retain a texture until its frame is drawn: freed now");
    }
    if (view.id != SG_INVALID_ID) sg_destroy_view(view);
    if (image.id != SG_INVALID_ID) sg_destroy_image(image);
}

void wgf_gfx_priv_texture_frame_drawn(void)
{
    int i;
    for (i = 0; i < late.count; i++) {
        if (late.views[i].id != SG_INVALID_ID) sg_destroy_view(late.views[i]);
        if (late.images[i].id != SG_INVALID_ID) sg_destroy_image(late.images[i]);
    }
    late.count = 0;
    if (release_idle != NULL) release_idle();
}

static void free_target_objects(texture_t *texture_ptr)
{
    int i; /* invalid ids are ignored: a texture that isn't a target doesn't have any */
    const sg_image none = {SG_INVALID_ID};
    const sg_view nothing = {SG_INVALID_ID};
    for (i = 0; i < 3; i++) wgf_gfx_priv_destroy_later(texture_ptr->attachments[i], none);
    for (i = 0; i < 2; i++) wgf_gfx_priv_destroy_later(nothing, texture_ptr->images[i]);
}

/* The pixel format of a target's image, and of its samples. */
static sg_pixel_format target_format(const texture_t *t)
{
    const sg_pixel_format screen = sg_query_desc().environment.defaults.color_format;
    return t->format != _SG_PIXELFORMAT_DEFAULT ? t->format
           : screen != _SG_PIXELFORMAT_DEFAULT  ? screen
                                                : SG_PIXELFORMAT_RGBA8;
}

int wgf_gfx_priv_texture_obtained_samples(int samples, sg_pixel_format format)
{
    const int screen = sg_query_desc().environment.defaults.sample_count;
    if (samples == 0) return screen > 1 ? screen : 1;
    return samples > 1 && sg_query_pixelformat(format).msaa ? samples : 1;
}

/* The samples a target is drawn with: the screen's or its own, but for a plain one. */
static int samples_of(const texture_t *t)
{
    return t->plain ? 1 : wgf_gfx_priv_texture_obtained_samples(t->samples, target_format(t));
}

/* What a target requires only while it is drawn into: its samples, and its depth. Made with it, let go of once it
 * hasn't been drawn into for a while (release_idle_targets), and made again as it is. */
static bool make_target_scratch(texture_t *t)
{
    const sg_environment_defaults env = sg_query_desc().environment.defaults;
    const int samples = samples_of(t);
    sg_image_desc image;
    sg_view_desc view;
    if (t->plain || t->images[1].id != SG_INVALID_ID) return true;
    if (samples > 1) {
        memset(&image, 0, sizeof(image));
        image.usage.color_attachment = true;
        image.width = t->width;
        image.height = t->height;
        image.pixel_format = target_format(t);
        image.sample_count = samples;
        image.label = "wgf-target-samples";
        t->images[0] = sg_make_image(&image);
        memset(&view, 0, sizeof(view));
        view.color_attachment.image = t->images[0];
        t->attachments[0] = sg_make_view(&view);
    }
    memset(&image, 0, sizeof(image));
    image.usage.depth_stencil_attachment = true;
    image.width = t->width;
    image.height = t->height;
    image.pixel_format = env.depth_format != _SG_PIXELFORMAT_DEFAULT ? env.depth_format : SG_PIXELFORMAT_DEPTH_STENCIL;
    image.sample_count = samples;
    image.label = "wgf-target-depth";
    t->images[1] = sg_make_image(&image);
    memset(&view, 0, sizeof(view));
    view.depth_stencil_attachment.image = t->images[1];
    t->attachments[2] = sg_make_view(&view);
    return sg_query_image_state(t->images[1]) == SG_RESOURCESTATE_VALID;
}

/* A target's GPU objects, libwgt's: the screen's pixel format, samples, and a depth buffer,
 * so every pipeline made for the screen draws into it; with samples, the image drawn is
 * resolved into the one sampled. False when the GPU didn't accept them. */
static bool make_target_objects(texture_t *t)
{
    const int samples = samples_of(t);
    sg_image_desc image;
    sg_view_desc view;
    memset(&image, 0, sizeof(image));
    image.usage.color_attachment = samples == 1;
    image.usage.resolve_attachment = samples > 1;
    image.width = t->width;
    image.height = t->height;
    image.pixel_format = target_format(t);
    image.sample_count = 1;
    image.label = "wgf-target-color";
    t->image = sg_make_image(&image);
    memset(&view, 0, sizeof(view));
    if (samples > 1) view.resolve_attachment.image = t->image;
    else view.color_attachment.image = t->image;
    t->attachments[samples > 1 ? 1 : 0] = sg_make_view(&view);
    memset(&view, 0, sizeof(view));
    view.texture.image = t->image;
    t->view = sg_make_view(&view);
    return make_target_scratch(t) && sg_query_image_state(t->image) == SG_RESOURCESTATE_VALID &&
           sg_query_view_state(t->view) == SG_RESOURCESTATE_VALID;
}

#define IDLE_FRAMES 60 /* a target not drawn into for this long lets go of its samples and its depth */

/* Every IDLE_FRAMES frames: a picture drawn once retains its image alone, a fifth of what it was with 4 samples. */
static void release_idle_targets(void)
{
    const unsigned now = wgf_gfx_priv_render_get_last_frame();
    static unsigned looked;
    uint16_t i;
    if (now - looked < IDLE_FRAMES) return;
    looked = now;
    for (i = 1; pool_ready && i < texture_pool.capacity; i++) {
        const sg_view nothing = {SG_INVALID_ID};
        const sg_image none = {SG_INVALID_ID};
        texture_t *t = &textures[i];
        if (!texture_pool.occupied[i] || !t->target || t->images[1].id == SG_INVALID_ID ||
            now - t->drawn_into < IDLE_FRAMES) {
            continue;
        }
        if (t->images[0].id != SG_INVALID_ID) { /* without samples, the first attachment is the image itself */
            wgf_gfx_priv_destroy_later(t->attachments[0], t->images[0]);
            t->attachments[0].id = SG_INVALID_ID;
            t->images[0].id = SG_INVALID_ID;
        }
        wgf_gfx_priv_destroy_later(t->attachments[2], t->images[1]);
        t->attachments[2] = nothing;
        t->images[1] = none;
    }
}

wgf_texture_t wgf_gfx_priv_texture_create_target(int width, int height)
{
    return wgf_gfx_priv_texture_create_target_of(width, height, _SG_PIXELFORMAT_DEFAULT, false, 0);
}

wgf_texture_t wgf_gfx_priv_texture_create_target_of(int width, int height, sg_pixel_format format, bool plain,
                                                    int samples)
{
    wgf_texture_t texture = 0;
    texture_t *t;
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384) {
        wgf_log_error("wgf_texture_create_target: a size of %dx%d", width, height);
        return 0;
    }
    if (!wgf_gfx_priv_render_is_running()) {
        wgf_log_error("wgf_texture_create_target: gfx isn't running (create targets in init or later)");
        return 0;
    }
    if (ensure_pool()) texture = wgf_core_priv_resource_add(WGF_CORE_PRIV_HANDLE_KIND_TEXTURE);
    t = texture_of(texture);
    if (t == NULL) return 0;
    free_target = free_target_objects;
    release_idle = release_idle_targets;
    t->width = width;
    t->height = height; /* READY as it was added: made from numbers */
    t->target = true;
    t->format = format;
    t->plain = plain;
    t->samples = samples;
    t->clear_color = 0x00000000u; /* transparent black */
    t->drawn_into = wgf_gfx_priv_render_get_last_frame();
    if (wgf_gfx_priv_render_is_lost()) return texture; /* its GPU objects made when the context is back */
    if (!make_target_objects(t)) {
        wgf_log_error("wgf_texture_create_target: the GPU didn't accept a %dx%d target", width, height);
        wgf_core_priv_resource_release(texture);
        return 0;
    }
    return texture;
}

/* A target's GPU objects as `samples` has them: its image too, as one drawn into and one resolved into differ. */
static bool remake_target(texture_t *t, int samples)
{
    const sg_view nothing = {SG_INVALID_ID};
    const sg_image none = {SG_INVALID_ID};
    int i;
    forget_binding();
    wgf_gfx_priv_destroy_later(t->view, t->image);
    free_target_objects(t);
    t->view = nothing;
    t->image = none;
    for (i = 0; i < 3; i++) t->attachments[i] = nothing;
    for (i = 0; i < 2; i++) t->images[i] = none;
    t->samples = samples;
    return make_target_objects(t);
}

bool wgf_gfx_priv_texture_set_target_samples(wgf_texture_t texture, int samples)
{
    texture_t *t = texture_of(texture);
    int before, had;
    if (t == NULL || !t->target || (samples != 0 && samples != 1 && samples != 4)) return false;
    before = t->samples;
    had = samples_of(t);
    t->samples = samples;
    if (samples_of(t) == had || t->image.id == SG_INVALID_ID) return true; /* or made when the context is back */
    if (remake_target(t, samples)) return true;
    wgf_log_error("wgf_render_set_target_msaa_samples: the GPU didn't accept %d for a %dx%d target", samples, t->width,
                  t->height);
    remake_target(t, before);
    return false;
}

int wgf_gfx_priv_texture_get_target_samples(wgf_texture_t texture)
{
    const texture_t *t = texture_of(texture);
    return t != NULL && t->target ? samples_of(t) : 0;
}

bool wgf_gfx_priv_texture_differs_from_screen(wgf_texture_t texture, sg_pixel_format *format, int *samples)
{
    const texture_t *t = texture_of(texture);
    if (t == NULL || !t->target || t->plain) return false;
    *format = target_format(t);
    *samples = samples_of(t);
    return t->format != _SG_PIXELFORMAT_DEFAULT || *samples != wgf_gfx_priv_texture_obtained_samples(0, *format);
}

/* A blank texture's GPU objects: an image the application writes, and its view. */
static bool make_blank_objects(texture_t *t)
{
    sg_image_desc image;
    sg_view_desc view;
    memset(&image, 0, sizeof(image));
    image.usage.copy_dst = true;
    image.width = t->width;
    image.height = t->height;
    image.pixel_format = SG_PIXELFORMAT_RGBA8;
    image.label = "wgf-texture-blank";
    t->image = sg_make_image(&image);
    memset(&view, 0, sizeof(view));
    view.texture.image = t->image;
    t->view = sg_make_view(&view);
    return sg_query_image_state(t->image) == SG_RESOURCESTATE_VALID;
}

wgf_texture_t wgf_gfx_priv_texture_create_blank(int width, int height)
{
    wgf_texture_t texture = 0;
    texture_t *t;
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384) {
        wgf_log_error("wgf_texture_create_blank: a size of %dx%d", width, height);
        return 0;
    }
    if (!wgf_gfx_priv_render_is_running()) {
        wgf_log_error("wgf_texture_create_blank: gfx isn't running (create textures in init or later)");
        return 0;
    }
    if (ensure_pool()) texture = wgf_core_priv_resource_add(WGF_CORE_PRIV_HANDLE_KIND_TEXTURE);
    t = texture_of(texture);
    if (t == NULL) return 0;
    t->width = width;
    t->height = height; /* READY as it was added: made from numbers */
    t->blank = true;
    if (wgf_gfx_priv_render_is_lost()) return texture; /* its GPU objects made when the context is back */
    if (!make_blank_objects(t)) {
        wgf_log_error("wgf_texture_create_blank: the GPU didn't accept a %dx%d texture", width, height);
        wgf_core_priv_resource_release(texture);
        return 0;
    }
    return texture;
}

/* A view's binding: its source's, with its own size and region, its sampler clamped. */
static bool binding_of(wgf_texture_t texture, sg_view *view, sg_sampler *sampler, int *width, int *height,
                       bool *is_placeholder, wgf_gfx_priv_texture_uv_t *uv);

static bool bind_view(texture_t *texture_ptr, sg_view *view, sg_sampler *sampler, int *width, int *height,
                      bool *is_placeholder, wgf_gfx_priv_texture_uv_t *uv)
{
    const texture_t *source_ptr = texture_of(texture_ptr->source);
    int sw, sh;
    if (uv == NULL) {
        if (!texture_ptr->warned)
            wgf_log_warn("wgf_gfx_texture: a texture view (wgf_texture_create_view) draws only in 2D drawing, "
                         "sprites, and the UI: here it doesn't draw anything");
        texture_ptr->warned = true;
        return false;
    }
    if (source_ptr == NULL ||
        !binding_of(texture_ptr->source, view, sampler, &sw, &sh, is_placeholder, uv))
        return false;
    *width = texture_ptr->width;
    *height = texture_ptr->height;
    if (!*is_placeholder && sw > 0 && sh > 0) {
        *sampler = wgf_gfx_priv_texture_sampler(WGF_TEXTURE_WRAP_CLAMP, WGF_TEXTURE_WRAP_CLAMP,
                                                texture_ptr->filter,
                                                !source_ptr->target && !source_ptr->blank);
        uv->u0 = (float)texture_ptr->x / (float)sw;
        uv->v0 = (float)texture_ptr->y / (float)sh;
        uv->u1 = (float)(texture_ptr->x + texture_ptr->width) / (float)sw;
        uv->v1 = (float)(texture_ptr->y + texture_ptr->height) / (float)sh;
    }
    return true;
}

/* A view's reference to its source released; at shutdown the source may have gone first. */
static void release_source(texture_t *view)
{
    if (wgf_handle_is_alive(view->source)) wgf_core_priv_resource_release(view->source); /* is_alive doesn't warn */
    view->source = 0;
}

wgf_texture_t wgf_gfx_priv_texture_create_view(wgf_texture_t texture, int x, int y, int width, int height)
{
    const texture_t *of = texture_of(texture);
    const texture_t *root;
    wgf_texture_t source, view = 0;
    texture_t *v;
    int limit_w = 0, limit_h = 0; /* the room it must fit: unknown (0) while a file loads */
    if (of == NULL || texture == placeholder) return 0;
    if (of->source != 0) { /* a view of a view: within its region, a view of its source */
        limit_w = of->width;
        limit_h = of->height;
    } else if (of->resource.status == WGF_RESOURCE_STATUS_READY) {
        limit_w = of->width;
        limit_h = of->height;
    }
    if (x < 0 || y < 0 || width <= 0 || height <= 0 || width > 16384 || height > 16384 ||
        (limit_w > 0 && (x > limit_w - width || y > limit_h - height))) {
        wgf_log_warn("wgf_texture_create_view: a region of %dx%d at %d,%d outside the texture", width, height, x, y);
        return 0;
    }
    source = of->source != 0 ? of->source : texture;
    if (of->source != 0) {
        x += of->x;
        y += of->y;
    }
    if (ensure_pool()) view = wgf_core_priv_resource_add(WGF_CORE_PRIV_HANDLE_KIND_TEXTURE);
    v = texture_of(view);
    root = texture_of(source); /* resolved again: adding may have moved the records */
    if (v == NULL || root == NULL) return 0;
    release_view_source = release_source;
    view_binding = bind_view;
    wgf_core_priv_resource_retain(source);
    v->source = source; /* READY as it was added: made from numbers */
    v->x = x;
    v->y = y;
    v->width = width;
    v->height = height;
    v->filter = root->filter;
    return view;
}

wgf_texture_t wgf_texture_get_source(wgf_texture_t texture)
{
    const texture_t *texture_ptr = texture_of(texture);
    return texture_ptr != NULL ? texture_ptr->source : 0;
}

wgf_vec4_t wgf_texture_get_region(wgf_texture_t texture)
{
    const texture_t *texture_ptr = texture_of(texture);
    wgf_vec4_t region = {0.0f, 0.0f, 0.0f, 0.0f};
    if (texture_ptr == NULL) return region;
    region.x = (float)texture_ptr->x;
    region.y = (float)texture_ptr->y;
    region.z = (float)texture_ptr->width;
    region.w = (float)texture_ptr->height;
    return region;
}

/* Its last write retained, where the GPU's context can be lost, to send again when it is back. */
static void keep_write(texture_t *t, const unsigned char *data, int size)
{
    if (!wgf_gfx_priv_render_can_be_lost()) return;
    if (t->kept == NULL) t->kept = (unsigned char *)malloc((size_t)size);
    if (t->kept != NULL) memcpy(t->kept, data, (size_t)size);
}

bool wgf_texture_write(wgf_texture_t texture, const unsigned char *data, int size)
{
    texture_t *t = texture_of(texture);
    uint32_t frame;
    if (t == NULL || !t->blank || data == NULL || (int64_t)size != (int64_t)t->width * t->height * 4) return false;
    if (wgf_gfx_priv_render_is_lost()) { /* retained, and sent when the context is back */
        keep_write(t, data, size);
        return true;
    }
    frame = wgf_gfx_priv_render_get_last_frame() + 1; /* the frames ended: one write between two */
    if (t->written == frame) return false; /* the GPU accepts one write a frame */
    if (!wgf_gfx_priv_render_send_image(t->image, data, (size_t)size)) return false;
    t->written = frame;
    keep_write(t, data, size);
    return true;
}

/* The GPU's context restored (wgf_gfx_priv_render_update_context): sokol's objects are
 * made again empty under their ids, so what a texture contains is sent again: a file's read
 * again with its own loader (blank until it is in), a blank texture's last write, and a
 * target or blank texture made while the context was lost its objects. A texture of
 * another file's (a glTF's images, a bitmap font's pages) is its part's to send again. */
void wgf_gfx_priv_texture_restore(void)
{
    uint16_t i;
    for (i = 1; pool_ready && i < texture_pool.capacity; i++) {
        const wgf_texture_t texture = wgf_core_priv_handle_pool_handle_from_index(&texture_pool, i);
        texture_t *t = &textures[i];
        if (texture == 0 || t->resource.status != WGF_RESOURCE_STATUS_READY) continue;
        if (t->target || t->blank) {
            if (t->image.id == SG_INVALID_ID) {
                const bool made = t->target ? make_target_objects(t) : make_blank_objects(t);
                if (!made) wgf_log_warn("wgf_gfx_texture: the GPU didn't accept a %dx%d texture", t->width, t->height);
            }
            if (t->blank && t->kept != NULL) {
                wgf_gfx_priv_render_send_image(t->image, t->kept, (size_t)t->width * (size_t)t->height * 4);
                t->written = wgf_gfx_priv_render_get_last_frame() + 1;
            }
            continue;
        }
        /* through the kind's hook, which wgf_texture_create sets: an application that doesn't load a
           file doesn't link an image decoder */
        if (t->resource.path[0] != '\0' && !t->resource.permanent && resource_kind.loader != NULL) {
            wgf_core_priv_resource_load_again(texture, resource_kind.loader(t->resource.found));
        }
    }
}

bool wgf_gfx_priv_texture_get_target(wgf_texture_t texture, sg_attachments *attachments, int *width, int *height)
{
    texture_t *texture_ptr = texture_of(texture);
    if (texture_ptr == NULL || !texture_ptr->target) return false;
    texture_ptr->drawn_into = wgf_gfx_priv_render_get_last_frame();
    if (texture_ptr->image.id != SG_INVALID_ID && !make_target_scratch(texture_ptr)) return false;
    memset(attachments, 0, sizeof(*attachments));
    attachments->colors[0] = texture_ptr->attachments[0];
    attachments->resolves[0] = texture_ptr->attachments[1];
    attachments->depth_stencil = texture_ptr->attachments[2];
    *width = texture_ptr->width;
    *height = texture_ptr->height;
    return true;
}

bool wgf_gfx_priv_texture_is_texture(wgf_texture_t texture)
{
    return texture_of(texture) != NULL;
}

bool wgf_gfx_priv_texture_get_readable_image(wgf_texture_t texture, sg_image *image, int *width, int *height)
{
    const texture_t *texture_ptr = texture_of(texture);
    if (texture_ptr == NULL || texture_ptr->resource.status != WGF_RESOURCE_STATUS_READY || texture_ptr->compressed ||
        texture_ptr->image.id == SG_INVALID_ID) {
        return false;
    }
    *image = texture_ptr->image;
    *width = texture_ptr->width;
    *height = texture_ptr->height;
    return true;
}

bool wgf_gfx_priv_texture_set_clear_color(wgf_texture_t texture, wgf_color_t color)
{
    texture_t *texture_ptr = texture_of(texture);
    if (texture_ptr == NULL || !texture_ptr->target) return false;
    texture_ptr->clear_color = color;
    return true;
}

wgf_color_t wgf_gfx_priv_texture_get_clear_color(wgf_texture_t texture)
{
    const texture_t *texture_ptr = texture_of(texture);
    return texture_ptr != NULL && texture_ptr->target ? texture_ptr->clear_color : 0x00000000u;
}

void wgf_gfx_priv_texture_retain(wgf_texture_t texture)
{
    if (texture_of(texture) != NULL) wgf_core_priv_resource_retain(texture);
}

int wgf_texture_get_width(wgf_texture_t texture)
{
    const texture_t *texture_ptr = texture_of(texture);
    return texture_ptr != NULL ? texture_ptr->width : 0;
}

int wgf_texture_get_height(wgf_texture_t texture)
{
    const texture_t *texture_ptr = texture_of(texture);
    return texture_ptr != NULL ? texture_ptr->height : 0;
}

bool wgf_texture_set_sampling(wgf_texture_t texture, wgf_texture_wrap_t wrap_u, wgf_texture_wrap_t wrap_v,
                              wgf_texture_filter_t filter)
{
    texture_t *texture_ptr = texture_of(texture);
    if (texture_ptr == NULL || (int)wrap_u < 0 || wrap_u > WGF_TEXTURE_WRAP_MIRROR || (int)wrap_v < 0 ||
        wrap_v > WGF_TEXTURE_WRAP_MIRROR || (int)filter < 0 || filter > WGF_TEXTURE_FILTER_LINEAR_NO_MIPMAPS) {
        return false;
    }
    if (texture_ptr->source != 0 && (wrap_u != WGF_TEXTURE_WRAP_CLAMP || wrap_v != WGF_TEXTURE_WRAP_CLAMP))
        return false; /* a region repeated would show its neighbours */
    forget_binding();
    texture_ptr->wrap_u = wrap_u;
    texture_ptr->wrap_v = wrap_v;
    texture_ptr->filter = filter;
    return true;
}

wgf_texture_wrap_t wgf_texture_get_wrap_u(wgf_texture_t texture)
{
    const texture_t *texture_ptr = texture_of(texture);
    return texture_ptr != NULL ? texture_ptr->wrap_u : WGF_TEXTURE_WRAP_REPEAT;
}

wgf_texture_wrap_t wgf_texture_get_wrap_v(wgf_texture_t texture)
{
    const texture_t *texture_ptr = texture_of(texture);
    return texture_ptr != NULL ? texture_ptr->wrap_v : WGF_TEXTURE_WRAP_REPEAT;
}

wgf_texture_filter_t wgf_texture_get_filter(wgf_texture_t texture)
{
    const texture_t *texture_ptr = texture_of(texture);
    return texture_ptr != NULL ? texture_ptr->filter : WGF_TEXTURE_FILTER_LINEAR;
}

bool wgf_render_set_placeholder(wgf_texture_t texture)
{
    const texture_t *texture_ptr = texture != 0 ? texture_of(texture) : NULL;
    if (texture != 0 && (texture_ptr == NULL || texture_ptr->source != 0 || texture == placeholder)) return false;
    if (texture == chosen) return true;
    if (texture != 0) wgf_core_priv_resource_retain(texture);
    if (chosen != 0) wgf_core_priv_resource_release(chosen);
    chosen = texture;
    return true;
}

wgf_texture_t wgf_render_get_placeholder(void)
{
    return chosen;
}

/* --- for gfx's drawing ------------------------------------------------------ */

static bool binding_of(wgf_texture_t texture, sg_view *view, sg_sampler *sampler, int *width, int *height,
                       bool *is_placeholder, wgf_gfx_priv_texture_uv_t *uv)
{
    texture_t *texture_ptr = texture_of(texture);
    if (texture_ptr == NULL || !wgf_gfx_priv_render_is_running()) return false;
    if (texture_ptr->source != 0) /* a view: its source's binding, and its region of it */
        return view_binding != NULL && view_binding(texture_ptr, view, sampler, width, height, is_placeholder, uv);
    if (uv != NULL) {
        uv->u0 = uv->v0 = 0.0f;
        uv->u1 = uv->v1 = 1.0f;
    }
    if (texture_ptr->target && texture == wgf_gfx_priv_render_get_target()) {
        static bool warned; /* a pass can't read the target it draws into */
        if (!warned) wgf_log_warn("wgf_gfx_texture: a render target drawn into itself doesn't draw anything");
        warned = true;
        return false;
    }
    if (texture_ptr->resource.status == WGF_RESOURCE_STATUS_READY) {
        *view = texture_ptr->view;
        /* a target or a blank doesn't have mipmaps */
        *sampler = wgf_gfx_priv_texture_sampler(texture_ptr->wrap_u, texture_ptr->wrap_v, texture_ptr->filter,
                                                !texture_ptr->target && !texture_ptr->blank);
        *width = texture_ptr->width;
        *height = texture_ptr->height;
        *is_placeholder = false;
        return true;
    }
    if (texture_ptr->resource.status != WGF_RESOURCE_STATUS_FAILED) return false; /* still loading: nothing yet */
    if (chosen != 0 && texture != chosen && binding_of(chosen, view, sampler, width, height, is_placeholder, uv)) {
        *is_placeholder = true; /* the application's, READY (not a view: refused as one) */
        return true;
    }
    if (placeholder_view.id == SG_INVALID_ID) return false;
    *view = placeholder_view;
    *sampler = wgf_gfx_priv_texture_sampler(WGF_TEXTURE_WRAP_REPEAT, WGF_TEXTURE_WRAP_REPEAT,
                                            WGF_TEXTURE_FILTER_NEAREST, false);
    *width = CHECKER_SIZE;
    *height = CHECKER_SIZE;
    *is_placeholder = true;
    return true;
}

/* Never inlined: every drawing call that shows a texture calls these, and the link-time
 * optimizer would copy them into each (0.4 to 0.7 KB a call; gfx-draw 0.9 KB of gzip). */
#if defined(__GNUC__) || defined(__clang__)
#define NOT_INLINED __attribute__((noinline))
#elif defined(_MSC_VER)
#define NOT_INLINED __declspec(noinline)
#else
#define NOT_INLINED
#endif

NOT_INLINED void wgf_gfx_priv_texture_region_uv(const wgf_gfx_priv_texture_uv_t *at, float x, float y, float width,
                                                float height, int tw, int th, float uv[4])
{
    uv[0] = at->u0 + (at->u1 - at->u0) * (x / (float)tw);
    uv[1] = at->v0 + (at->v1 - at->v0) * (y / (float)th);
    uv[2] = at->u0 + (at->u1 - at->u0) * ((x + width) / (float)tw);
    uv[3] = at->v0 + (at->v1 - at->v0) * ((y + height) / (float)th);
}

bool wgf_gfx_priv_texture_get_binding(wgf_texture_t texture, sg_view *view, sg_sampler *sampler, int *width,
                                      int *height, bool *is_placeholder)
{
    return wgf_gfx_priv_texture_get_view_binding(texture, view, sampler, width, height, is_placeholder, NULL);
}

NOT_INLINED bool wgf_gfx_priv_texture_get_view_binding(wgf_texture_t texture, sg_view *view, sg_sampler *sampler,
                                                       int *width, int *height, bool *is_placeholder,
                                                       wgf_gfx_priv_texture_uv_t *uv)
{
    /* held for callers that accept a region alike: one that can't is informed again (a view refused) */
    if (held.on && texture != 0 && texture == held.texture && (uv == NULL) == held.whole) {
        *view = held.view;
        *sampler = held.sampler;
        *width = held.width;
        *height = held.height;
        *is_placeholder = held.placeholder;
        if (uv != NULL) *uv = held.uv;
        return held.ok;
    }
    if (!binding_of(texture, view, sampler, width, height, is_placeholder, uv)) {
        if (held.on) {
            held.texture = texture;
            held.ok = false;
            held.whole = uv == NULL;
        }
        return false;
    }
    if (held.on) {
        held.texture = texture;
        held.ok = true;
        held.view = *view;
        held.sampler = *sampler;
        held.width = *width;
        held.height = *height;
        held.placeholder = *is_placeholder;
        held.whole = uv == NULL;
        if (uv != NULL) held.uv = *uv;
    }
    return true;
}

void wgf_gfx_priv_texture_setup(void)
{
    static unsigned char checker[CHECKER_SIZE * CHECKER_SIZE * 4];
    unsigned char *const levels[1] = {checker};
    texture_t *texture_ptr;
    int x, y;
    for (y = 0; y < CHECKER_SIZE; y++) {
        for (x = 0; x < CHECKER_SIZE; x++) { /* magenta and near-black squares, as libwgt's */
            const bool magenta = ((x / CHECKER_SQUARE) + (y / CHECKER_SQUARE)) % 2 == 0;
            unsigned char *p = &checker[(y * CHECKER_SIZE + x) * 4];
            p[0] = magenta ? 255 : 20;
            p[1] = 0;
            p[2] = magenta ? 255 : 20;
            p[3] = 255;
        }
    }
    placeholder = ensure_pool() ? wgf_core_priv_resource_add(WGF_CORE_PRIV_HANDLE_KIND_TEXTURE) : 0;
    texture_ptr = texture_of(placeholder);
    if (texture_ptr == NULL) {
        wgf_log_error("wgf_gfx_texture: no room for the placeholder");
        placeholder = 0;
        return;
    }
    texture_ptr->resource.permanent = true; /* a built-in: never freed */
    if (!make_image(CHECKER_SIZE, CHECKER_SIZE, 1, levels, &texture_ptr->image, &texture_ptr->view)) {
        wgf_log_error("wgf_gfx_texture: couldn't create the placeholder");
        texture_ptr->resource.status = WGF_RESOURCE_STATUS_FAILED;
        return;
    }
    texture_ptr->width = texture_ptr->height = CHECKER_SIZE;
    placeholder_view = texture_ptr->view;
}

void wgf_gfx_priv_texture_shutdown(void)
{
    int u, v, f, m;
    wgf_gfx_priv_texture_frame_drawn(); /* outside a frame now: what one released goes */
    free(late.views);
    free(late.images);
    memset(&late, 0, sizeof(late));
    placeholder = chosen = 0; /* freed with the rest */
    placeholder_view.id = SG_INVALID_ID;
    ktx_supported = -1; /* another GPU, perhaps, at the next start */
    if (pool_ready) {
        wgf_core_priv_resource_unregister(&texture_pool);
        wgf_core_priv_handle_pool_destroy(&texture_pool);
        pool_ready = false;
    }
    for (u = 0; u < 3; u++) {
        for (v = 0; v < 3; v++) {
            for (f = 0; f < 3; f++) {
                for (m = 0; m < 2; m++) {
                    if (samplers[u][v][f][m].id != SG_INVALID_ID) sg_destroy_sampler(samplers[u][v][f][m]);
                    samplers[u][v][f][m].id = SG_INVALID_ID;
                }
            }
        }
    }
}

/* ---- the application's creates: each its private function's result, its reference the
 * resource owner's where one is set (wgf_resource.h; WGF_API_CREATE) ---- */

wgf_texture_t wgf_texture_create(const char *path)
{
    return wgf_core_priv_resource_own(wgf_gfx_priv_texture_create(path));
}

wgf_texture_t wgf_texture_create_blank(int width, int height)
{
    return wgf_core_priv_resource_own(wgf_gfx_priv_texture_create_blank(width, height));
}

wgf_texture_t wgf_texture_create_target(int width, int height)
{
    return wgf_core_priv_resource_own(wgf_gfx_priv_texture_create_target(width, height));
}

wgf_texture_t wgf_texture_create_view(wgf_texture_t texture, int x, int y, int width, int height)
{
    return wgf_core_priv_resource_own(wgf_gfx_priv_texture_create_view(texture, x, y, width, height));
}
