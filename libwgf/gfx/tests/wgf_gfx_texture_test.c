#include <stdio.h>
#include <string.h>

#include "render/wgf_gfx_render_priv.h"
#include "sokol_gfx.h" /* sokol_gl requires it first */
#include "texture/wgf_gfx_texture_priv.h"
#include "util/sokol_gl.h"
#include "wgf_asset.h"
#include "wgf_color.h"
#include "wgf_core_resource_priv.h"
#include "wgf_core_priv.h"
#include "wgf_draw.h"
#include "wgf_fs.h"
#include "wgf_log.h"
#include "wgf_platform_priv.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_texture.h"
#include "wgf_time.h"

/* Textures on sokol's dummy backend (a headless build): one created before there is a GPU
 * waits for it; a file is decoded, uploaded, and READY at its size; the same path is
 * the same texture; the last reference frees it; a missing or broken file FAILED;
 * sampling reads back and refuses what isn't one; and drawing: a READY texture draws,
 * a PENDING one doesn't draw anything, a FAILED one draws the placeholder. Loaded again
 * (wgf_asset_reload): the same handle, READY all the while, at the new file's size once
 * it is in; a broken file retains what it had; a FAILED one whose file is there now is READY.
 * Compressed: "name.ktx" is this GPU's variant, or the PNG beside it where it doesn't have one,
 * the variant is missing, or it can't be used; a variant named outright doesn't have a fallback.
 * Pixels: wgf_gfx_texture_web_test. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

/* A 4x4 PNG, red: the rock saved again, bigger. */
static const unsigned char boulder_png[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00,
    0x04, 0x00, 0x00, 0x00, 0x04, 0x08, 0x06, 0x00, 0x00, 0x00, 0xa9, 0xf1, 0x9e, 0x7e, 0x00, 0x00, 0x00, 0x12, 0x49,
    0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0xf8, 0xcf, 0xc0, 0xf0, 0x1f, 0x19, 0x33, 0x90, 0x2e, 0x00, 0x00, 0x3c, 0x40,
    0x1f, 0xe1, 0x1a, 0xf3, 0xa5, 0x48, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

/* A 2x2 PNG, one pixel see-through. */
static const unsigned char rock_png[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00,
    0x02, 0x00, 0x00, 0x00, 0x02, 0x08, 0x06, 0x00, 0x00, 0x00, 0x72, 0xb6, 0x0d, 0x24, 0x00, 0x00, 0x00, 0x13, 0x49,
    0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0xf0, 0x1f, 0x08, 0x41, 0xe0, 0x3f, 0x18, 0x00, 0x00, 0x3f,
    0xd2, 0x08, 0xf8, 0x65, 0x89, 0xa5, 0xdd, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

static void begin_frame(void)
{
    wgf_platform_priv_set_size(64, 64);
    wgf_platform_priv_headless_set_dpi_scale(1.0f);
    wgf_gfx_priv_begin_frame();
}

/* Update until `textures` aren't pending, as a frame loop would; a worker decodes,
 * so wait on time, not on a count of updates. */
static void settle(const wgf_texture_t *textures, int count)
{
    const double start = wgf_time_get_seconds();
    for (;;) {
        int i, pending = 0;
        for (i = 0; i < count; i++) pending += wgf_resource_get_status(textures[i]) == WGF_RESOURCE_STATUS_PENDING;
        if (pending == 0 || wgf_time_get_seconds() - start > 30.0) return;
        wgf_core_priv_update();
    }
}

static void remove_file(const char *path)
{
    const wgf_fs_task_t task = wgf_fs_remove(path);
    int i;
    for (i = 0; i < 1000 && wgf_fs_task_get_status(task) == WGF_FS_TASK_STATUS_PENDING; i++) wgf_core_priv_update();
    wgf_fs_task_destroy(task);
}

static void write_file(const char *path, const unsigned char *data, int size)
{
    const wgf_fs_task_t task = wgf_fs_write(path, data, size);
    int i;
    for (i = 0; i < 1000 && wgf_fs_task_get_status(task) == WGF_FS_TASK_STATUS_PENDING; i++) wgf_core_priv_update();
    wgf_fs_task_destroy(task);
}

/* A BC7 KTX file, 4 by 4, one level: its one block. */
static int make_ktx(unsigned char *file)
{
    static const unsigned char identifier[12] = {0xAB, 'K', 'T', 'X', ' ', '1', '1', 0xBB, '\r', '\n', 0x1A, '\n'};
    static const unsigned int fields[13] = {0x04030201u, 0, 1, 0, 0x8E8C, 0x1907, 4, 4, 0, 0, 1, 1, 0};
    int i;
    memset(file, 0, 84);
    memcpy(file, identifier, sizeof(identifier));
    for (i = 0; i < 13; i++) {
        file[12 + i * 4] = (unsigned char)fields[i];
        file[13 + i * 4] = (unsigned char)(fields[i] >> 8);
    }
    file[64] = 16; /* the level's size, then its block */
    return 84;
}

/* `path` loaded (updated until it isn't PENDING), and its status. */
static wgf_resource_status_t load(const char *path, wgf_texture_t *texture)
{
    *texture = wgf_texture_create(path);
    settle(texture, 1);
    return wgf_resource_get_status(*texture);
}

static void compressed(void)
{
    unsigned char ktx[84];
    char out[64];
    wgf_texture_t texture;

    expect(wgf_gfx_priv_texture_ktx_path("a/rock.ktx", out, sizeof(out)) && strcmp(out, "a/rock.png") == 0,
           "the dummy GPU doesn't sample a compressed format: name.ktx is name.png");
    wgf_gfx_priv_texture_set_ktx_support(1 | 2 | 4);
    expect(wgf_gfx_priv_texture_ktx_path("a/rock.ktx", out, sizeof(out)) && strcmp(out, "a/rock.bc7.ktx") == 0,
           "BC7 first");
    wgf_gfx_priv_texture_set_ktx_support(2 | 4);
    expect(wgf_gfx_priv_texture_ktx_path("a/rock.ktx", out, sizeof(out)) && strcmp(out, "a/rock.astc.ktx") == 0,
           "then ASTC");
    wgf_gfx_priv_texture_set_ktx_support(4);
    expect(wgf_gfx_priv_texture_ktx_path("a/rock.ktx", out, sizeof(out)) && strcmp(out, "a/rock.etc2.ktx") == 0,
           "then ETC2");
    expect(wgf_gfx_priv_texture_ktx_path("a/rock.bc7.ktx", out, sizeof(out)) && strcmp(out, "a/rock.bc7.ktx") == 0,
           "a variant named outright is itself");
    expect(!wgf_gfx_priv_texture_ktx_path("a/rock.png", out, sizeof(out)) &&
               !wgf_gfx_priv_texture_ktx_path("a/rock.ktx", out, 8),
           "false for a path that isn't a .ktx, or too long");

    write_file("images/crate.png", rock_png, (int)sizeof(rock_png));
    write_file("images/stone.png", rock_png, (int)sizeof(rock_png));
    write_file("images/stone.bc7.ktx", ktx, make_ktx(ktx));
    wgf_gfx_priv_texture_set_ktx_support(0);
    expect(load("images/crate.ktx", &texture) == WGF_RESOURCE_STATUS_READY &&
               strcmp(wgf_resource_get_path(texture), "images/crate.png") == 0 && wgf_texture_get_width(texture) == 2,
           "with no variant this GPU samples, name.ktx loads name.png");
    wgf_resource_release(texture);
    wgf_gfx_priv_texture_set_ktx_support(1);
    expect(load("images/crate.ktx", &texture) == WGF_RESOURCE_STATUS_READY &&
               strcmp(wgf_resource_get_path(texture), "images/crate.png") == 0,
           "its variant missing, the PNG beside it (warned)");
    wgf_resource_release(texture);
    expect(load("images/stone.ktx", &texture) == WGF_RESOURCE_STATUS_READY &&
               strcmp(wgf_resource_get_path(texture), "images/stone.png") == 0,
           "its variant there but not one the GPU accepts (the dummy doesn't sample any): the PNG");
    wgf_resource_release(texture);
    wgf_gfx_priv_texture_set_ktx_support(-1);
    expect(load("images/stone.bc7.ktx", &texture) == WGF_RESOURCE_STATUS_FAILED,
           "a variant named outright that the GPU can't sample FAILED, with no fallback");
    wgf_resource_release(texture);
    expect(load("images/nothing.ktx", &texture) == WGF_RESOURCE_STATUS_FAILED, "no variant and no PNG: FAILED");
    wgf_resource_release(texture);
}

/* The vertices drawing `texture` records. */
static int drawn(wgf_texture_t texture)
{
    int before;
    begin_frame();
    before = sgl_num_vertices();
    wgf_draw_texture(texture, 0, 0, 16, 16, WGF_COLOR_WHITE);
    before = sgl_num_vertices() - before;
    wgf_gfx_priv_end_frame();
    return before;
}

int main(void)
{
    wgf_texture_t early, rock, again, missing, broken;
    const unsigned char not_an_image[] = "this is not an image";

    wgf_core_priv_init();
    wgf_asset_enable_reload(); /* what wgf serve does, to load its files again */
    wgf_log_set_level(WGF_LOG_LEVEL_ERROR); /* the failures below warn, on purpose */
    write_file("images/rock.png", rock_png, (int)sizeof(rock_png));
    write_file("images/broken.png", not_an_image, (int)sizeof(not_an_image));

    /* before there is a GPU: decoded, then waiting for one */
    early = wgf_texture_create("images/rock.png");
    expect(early != 0 && wgf_resource_get_status(early) == WGF_RESOURCE_STATUS_PENDING, "pending at once");
    {
        int i;
        for (i = 0; i < 200; i++) wgf_core_priv_update();
    }
    expect(wgf_resource_get_status(early) == WGF_RESOURCE_STATUS_PENDING, "with no GPU yet, it waits for one");
    expect(wgf_gfx_priv_start(), "gfx starts");
    settle(&early, 1);
    expect(wgf_resource_get_status(early) == WGF_RESOURCE_STATUS_READY && wgf_texture_get_width(early) == 2 &&
               wgf_texture_get_height(early) == 2,
           "then READY, at its size");
    expect(strcmp(wgf_resource_get_path(early), "images/rock.png") == 0, "the file it read");

    /* one texture a file, reference counted */
    rock = wgf_texture_create("images/rock.png");
    expect(rock == early, "the same path is the same texture");
    again = wgf_texture_create("./images\\rock.png");
    expect(again == early, "and the same path written another way");
    wgf_resource_release(again);
    wgf_resource_release(rock);
    expect(wgf_resource_get_status(early) == WGF_RESOURCE_STATUS_READY, "still retained once");
    wgf_resource_release(early);
    expect(wgf_resource_get_status(early) == WGF_RESOURCE_STATUS_NONE && wgf_texture_get_width(early) == 0,
           "the last reference frees it, and its handle goes stale");

    /* failures */
    missing = wgf_texture_create("images/missing.png");
    broken = wgf_texture_create("images/broken.png");
    {
        const wgf_texture_t both[2] = {missing, broken};
        settle(both, 2);
    }
    expect(wgf_resource_get_status(missing) == WGF_RESOURCE_STATUS_FAILED, "a missing file FAILED");
    expect(wgf_resource_get_status(broken) == WGF_RESOURCE_STATUS_FAILED, "a file that isn't an image FAILED");
    expect(wgf_texture_get_width(broken) == 0, "with no size");

    /* sampling */
    rock = wgf_texture_create("images/rock.png");
    settle(&rock, 1);
    expect(wgf_texture_get_wrap_u(rock) == WGF_TEXTURE_WRAP_CLAMP &&
               wgf_texture_get_filter(rock) == WGF_TEXTURE_FILTER_LINEAR,
           "defaults: clamp, linear");
    expect(wgf_texture_set_sampling(rock, WGF_TEXTURE_WRAP_REPEAT, WGF_TEXTURE_WRAP_MIRROR,
                                    WGF_TEXTURE_FILTER_NEAREST) &&
               wgf_texture_get_wrap_u(rock) == WGF_TEXTURE_WRAP_REPEAT &&
               wgf_texture_get_wrap_v(rock) == WGF_TEXTURE_WRAP_MIRROR &&
               wgf_texture_get_filter(rock) == WGF_TEXTURE_FILTER_NEAREST,
           "sampling reads back");
    expect(wgf_texture_set_sampling(rock, WGF_TEXTURE_WRAP_CLAMP, WGF_TEXTURE_WRAP_CLAMP,
                                    WGF_TEXTURE_FILTER_LINEAR_NO_MIPMAPS) &&
               wgf_texture_get_filter(rock) == WGF_TEXTURE_FILTER_LINEAR_NO_MIPMAPS,
           "smooth from its full image alone");
    expect(!wgf_texture_set_sampling(rock, (wgf_texture_wrap_t)3, WGF_TEXTURE_WRAP_CLAMP, WGF_TEXTURE_FILTER_LINEAR) &&
               !wgf_texture_set_sampling(rock, WGF_TEXTURE_WRAP_CLAMP, WGF_TEXTURE_WRAP_CLAMP,
                                         (wgf_texture_filter_t)3) &&
               !wgf_texture_set_sampling(12345, WGF_TEXTURE_WRAP_CLAMP, WGF_TEXTURE_WRAP_CLAMP,
                                         WGF_TEXTURE_FILTER_LINEAR),
           "a wrap or filter that isn't one, or a handle that isn't a texture, is refused");

    /* drawing */
    expect(drawn(rock) > 0, "a READY texture draws");
    expect(drawn(broken) > 0, "a FAILED one draws the placeholder");
    {
        const wgf_texture_t pending = wgf_texture_create("images/rock.png#another"); /* a new path: a new load */
        expect(wgf_resource_get_status(pending) == WGF_RESOURCE_STATUS_PENDING && drawn(pending) == 0,
               "a PENDING one doesn't draw anything");
        wgf_resource_release(pending);
    }
    expect(drawn(12345) == 0 && drawn(0) == 0, "nothing for a handle that isn't a texture");
    wgf_draw_texture(rock, 0, 0, 16, 16, WGF_COLOR_WHITE); /* outside a frame: nothing, and no harm */

    /* loaded again, in place */
    {
        const double start = wgf_time_get_seconds();
        write_file("images/rock.png", boulder_png, (int)sizeof(boulder_png));
        expect(wgf_asset_reload("images/rock.png") == 1 && wgf_resource_get_status(rock) == WGF_RESOURCE_STATUS_READY &&
                   wgf_texture_get_width(rock) == 2,
               "loading again: READY all the while, at its old size until the new file is in");
        while (wgf_core_priv_resource_is_reloading(rock) && wgf_time_get_seconds() - start < 30.0)
            wgf_core_priv_update();
        expect(wgf_texture_get_width(rock) == 4 && wgf_texture_get_height(rock) == 4 && drawn(rock) > 0,
               "the same handle at the new file's size, drawn");
        write_file("images/rock.png", not_an_image, (int)sizeof(not_an_image));
        expect(wgf_asset_reload("images/rock.png") == 1, "a broken file, loading again");
        while (wgf_core_priv_resource_is_reloading(rock) && wgf_time_get_seconds() - start < 30.0)
            wgf_core_priv_update();
        expect(wgf_resource_get_status(rock) == WGF_RESOURCE_STATUS_READY && wgf_texture_get_width(rock) == 4,
               "retains what it had (one error logged)");
        write_file("images/missing.png", rock_png, (int)sizeof(rock_png));
        expect(wgf_asset_reload("images/missing.png") == 1, "a FAILED texture whose file is there now, loading again");
        while (wgf_core_priv_resource_is_reloading(missing) && wgf_time_get_seconds() - start < 30.0)
            wgf_core_priv_update();
        expect(wgf_resource_get_status(missing) == WGF_RESOURCE_STATUS_READY && wgf_texture_get_width(missing) == 2,
               "READY now");
        remove_file("images/missing.png"); /* missing again for the next run */
    }

    compressed();

    { /* a texture created in code, written */
        static unsigned char pixels[4 * 2 * 4];
        const wgf_texture_t blank = wgf_texture_create_blank(4, 2);
        sg_view view;
        sg_sampler sampler;
        int w = 0, h = 0;
        bool placeholder = true;
        memset(pixels, 0xFF, sizeof(pixels));
        expect(blank != 0 && wgf_resource_get_status(blank) == WGF_RESOURCE_STATUS_READY &&
                   wgf_texture_get_width(blank) == 4,
               "a blank texture, READY at once");
        expect(wgf_gfx_priv_texture_get_binding(blank, &view, &sampler, &w, &h, &placeholder) && !placeholder && w == 4,
               "drawable");
        expect(!wgf_texture_write(blank, pixels, 4) && !wgf_texture_write(blank, NULL, 32) &&
                   !wgf_texture_write(rock, pixels, 32),
               "a size that isn't its, NULL, a texture not created blank: refused");
        expect(wgf_texture_write(blank, pixels, 32) && !wgf_texture_write(blank, pixels, 32), "written; once a frame");
        wgf_gfx_priv_begin_frame();
        wgf_gfx_priv_end_frame();
        expect(wgf_texture_write(blank, pixels, 32), "the next frame: again");
        expect(wgf_texture_create_blank(0, 4) == 0 && wgf_texture_create_blank(4, 20000) == 0,
               "a size of 0 or too large");
        wgf_resource_release(blank);
    }
    { /* the placeholder set: what a FAILED texture binds, the built-in checker's until then and as 0 */
        const wgf_texture_t own = wgf_texture_create_blank(4, 2), strip = wgf_texture_create_blank(8, 8);
        const wgf_texture_t view_of = wgf_texture_create_view(strip, 0, 0, 4, 4);
        const wgf_texture_t pending = wgf_texture_create("images/rock.png#placeholder");
        sg_view view, own_view;
        sg_sampler sampler;
        int w = 0, h = 0, builtin_w = 0;
        bool placeholder = false;
        expect(wgf_render_get_placeholder() == 0 &&
                   wgf_gfx_priv_texture_get_binding(broken, &view, &sampler, &builtin_w, &h, &placeholder) &&
                   placeholder && builtin_w > 0 && builtin_w != 4,
               "the built-in checker at first");
        expect(!wgf_render_set_placeholder(12345) && !wgf_render_set_placeholder(view_of) &&
                   wgf_render_get_placeholder() == 0,
               "a handle that isn't a texture, or a view: refused");
        wgf_gfx_priv_texture_get_binding(own, &own_view, &sampler, &w, &h, &placeholder);
        expect(wgf_render_set_placeholder(own) && wgf_render_get_placeholder() == own, "one of the application's");
        wgf_resource_release(own); /* the placeholder's reference keeps it */
        placeholder = false;
        expect(wgf_gfx_priv_texture_get_binding(broken, &view, &sampler, &w, &h, &placeholder) && placeholder &&
                   w == 4 && h == 2 && view.id == own_view.id,
               "a FAILED texture binds it, failed before the call");
        expect(wgf_gfx_priv_texture_get_binding(rock, &view, &sampler, &w, &h, &placeholder) && !placeholder,
               "a READY one, its own");
        expect(wgf_render_set_placeholder(pending) && wgf_resource_get_status(pending) == WGF_RESOURCE_STATUS_PENDING &&
                   wgf_gfx_priv_texture_get_binding(broken, &view, &sampler, &w, &h, &placeholder) && w == builtin_w,
               "one not READY yet: the built-in checker, the last one's reference dropped");
        expect(!wgf_handle_is_alive(own), "the last one released with it");
        expect(wgf_render_set_placeholder(0) && wgf_render_get_placeholder() == 0 &&
                   wgf_gfx_priv_texture_get_binding(broken, &view, &sampler, &w, &h, &placeholder) && w == builtin_w,
               "0: the built-in checker again");
        wgf_resource_release(pending);
        wgf_resource_release(view_of);
        wgf_resource_release(strip);
    }
    { /* held while a 2D layer walks: the same answer returned again, and never a stale one */
        const wgf_texture_t a = wgf_texture_create_blank(4, 2), b = wgf_texture_create_blank(8, 8);
        sg_view view;
        sg_sampler linear, nearest, other;
        int w = 0, h = 0;
        bool placeholder = true;
        wgf_gfx_priv_texture_hold_bindings(true);
        expect(wgf_gfx_priv_texture_get_binding(a, &view, &linear, &w, &h, &placeholder) && w == 4 &&
                   wgf_gfx_priv_texture_get_binding(b, &view, &other, &w, &h, &placeholder) && w == 8 &&
                   wgf_gfx_priv_texture_get_binding(a, &view, &other, &w, &h, &placeholder) && w == 4 &&
                   other.id == linear.id,
               "held: each texture's own binding, one after another");
        expect(wgf_texture_set_sampling(a, WGF_TEXTURE_WRAP_CLAMP, WGF_TEXTURE_WRAP_CLAMP,
                                        WGF_TEXTURE_FILTER_NEAREST) &&
                   wgf_gfx_priv_texture_get_binding(a, &view, &nearest, &w, &h, &placeholder) &&
                   nearest.id != linear.id,
               "held: its sampling changed, the new sampler");
        wgf_resource_release(a);
        expect(!wgf_gfx_priv_texture_get_binding(a, &view, &other, &w, &h, &placeholder), "held: released, none");
        wgf_gfx_priv_texture_hold_bindings(false);
        wgf_resource_release(b);
    }
    { /* a view: part of a texture, drawn where a whole one is */
        const wgf_texture_t strip = wgf_texture_create_blank(32, 16);
        const wgf_texture_t icon = wgf_texture_create_view(strip, 16, 0, 16, 16);
        const wgf_texture_t corner = wgf_texture_create_view(icon, 8, 4, 8, 8);
        wgf_gfx_priv_texture_uv_t uv = {0, 0, 0, 0};
        wgf_vec4_t region;
        sg_view view, strip_view;
        sg_sampler sampler;
        int w = 0, h = 0, warned = 0, i, vertices;
        bool placeholder = true;
        expect(icon != 0 && wgf_resource_get_status(icon) == WGF_RESOURCE_STATUS_READY &&
                   wgf_texture_get_width(icon) == 16 && wgf_texture_get_height(icon) == 16 &&
                   wgf_texture_get_source(icon) == strip && wgf_texture_get_source(strip) == 0,
               "a view: READY at once, its region's size, its texture's");
        region = wgf_texture_get_region(icon);
        expect(region.x == 16 && region.y == 0 && region.z == 16 && region.w == 16, "its region");
        region = wgf_texture_get_region(strip);
        expect(region.x == 0 && region.y == 0 && region.z == 32 && region.w == 16,
               "a texture's region: the whole of it");
        region = wgf_texture_get_region(corner);
        expect(corner != 0 && wgf_texture_get_source(corner) == strip && region.x == 24 && region.y == 4 &&
                   region.z == 8,
               "a view of a view: of its texture, within its region");
        expect(wgf_gfx_priv_texture_get_binding(strip, &strip_view, &sampler, &w, &h, &placeholder) &&
                   wgf_gfx_priv_texture_get_view_binding(icon, &view, &sampler, &w, &h, &placeholder, &uv) &&
                   !placeholder && view.id == strip_view.id && w == 16 && h == 16 && uv.u0 == 0.5f && uv.v0 == 0.0f &&
                   uv.u1 == 1.0f && uv.v1 == 1.0f,
               "bound as its texture, its size its own, its region in that texture's uvs");
        expect(wgf_gfx_priv_texture_get_view_binding(corner, &view, &sampler, &w, &h, &placeholder, &uv) &&
                   uv.u0 == 0.75f && uv.v0 == 0.25f && uv.u1 == 1.0f && uv.v1 == 0.75f,
               "a view of a view's uvs");
        wgf_log_set_history(32);
        wgf_log_clear_history();
        wgf_log_set_level(WGF_LOG_LEVEL_WARN); /* its warning kept */
        expect(!wgf_gfx_priv_texture_get_binding(icon, &view, &sampler, &w, &h, &placeholder) &&
                   !wgf_gfx_priv_texture_get_binding(icon, &view, &sampler, &w, &h, &placeholder),
               "drawing that shows whole textures: refused");
        wgf_log_set_level(WGF_LOG_LEVEL_ERROR);
        for (i = 0; i < wgf_log_get_history_count(); i++)
            warned += strstr(wgf_log_get_history_line(i), "texture view") != NULL;
        expect(warned == 1, "logged once");
        wgf_gfx_priv_texture_hold_bindings(true);
        expect(!wgf_gfx_priv_texture_get_binding(icon, &view, &sampler, &w, &h, &placeholder) &&
                   wgf_gfx_priv_texture_get_view_binding(icon, &view, &sampler, &w, &h, &placeholder, &uv) &&
                   uv.u0 == 0.5f,
               "held: a refusal isn't passed to drawing that accepts a view");
        wgf_gfx_priv_texture_hold_bindings(false);
        expect(wgf_texture_create_view(strip, 30, 0, 4, 4) == 0 && wgf_texture_create_view(strip, 0, 0, 0, 4) == 0 &&
                   wgf_texture_create_view(strip, -1, 0, 4, 4) == 0 &&
                   wgf_texture_create_view(icon, 10, 0, 8, 8) == 0 &&
                   wgf_texture_create_view(12345, 0, 0, 4, 4) == 0,
               "outside the texture, empty, or outside a view's region, or not a texture: refused");
        expect(!wgf_texture_set_sampling(icon, WGF_TEXTURE_WRAP_REPEAT, WGF_TEXTURE_WRAP_CLAMP,
                                         WGF_TEXTURE_FILTER_LINEAR) &&
                   wgf_texture_set_sampling(icon, WGF_TEXTURE_WRAP_CLAMP, WGF_TEXTURE_WRAP_CLAMP,
                                            WGF_TEXTURE_FILTER_NEAREST) &&
                   wgf_texture_get_filter(icon) == WGF_TEXTURE_FILTER_NEAREST,
               "a view clamps: no other wrap; its filter its own");
        begin_frame();
        vertices = sgl_num_vertices();
        wgf_draw_texture(icon, 0, 0, 16, 16, WGF_COLOR_WHITE);
        expect(sgl_num_vertices() > vertices, "drawn");
        wgf_gfx_priv_end_frame();
        expect(wgf_resource_release(strip) && wgf_resource_get_status(strip) == WGF_RESOURCE_STATUS_READY,
               "the views retain their texture");
        wgf_resource_release(icon);
        expect(wgf_resource_get_status(strip) == WGF_RESOURCE_STATUS_READY, "one view left retains it");
        wgf_resource_release(corner);
        expect(wgf_resource_get_status(strip) == WGF_RESOURCE_STATUS_NONE, "the last released: gone with it");
    }
    { /* released in the frame that draws it: its GPU image retained until the frame is drawn */
        const wgf_texture_t drawn = wgf_texture_create_blank(4, 4);
        int i, errors = 0;
        wgf_log_set_history(32);
        wgf_log_clear_history();
        begin_frame();
        wgf_draw_texture(drawn, 0, 0, 4, 4, WGF_COLOR_WHITE);
        expect(wgf_resource_release(drawn) && wgf_resource_get_status(drawn) == WGF_RESOURCE_STATUS_NONE,
               "released while its draw waits in the frame: gone");
        wgf_gfx_priv_end_frame();
        for (i = 0; i < wgf_log_get_history_count(); i++) errors += wgf_log_get_history_level(i) >= WGF_LOG_LEVEL_ERROR;
        expect(errors == 0, "the frame drawn with it, nothing failing (sokol's validation: the view still alive)");
        wgf_log_set_history(0);
    }

    wgf_resource_release(rock);
    wgf_resource_release(missing);
    wgf_resource_release(broken);
    wgf_gfx_priv_stop();
    wgf_core_priv_shutdown();
    return failures == 0 ? 0 : 1;
}
