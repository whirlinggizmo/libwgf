#include <math.h>
#include <stdio.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "draw/wgf_gfx_nine_slice_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "sprite/wgf_gfx_sprite_batch_priv.h"
#include "sprite/wgf_gfx_sprite_run_priv.h"
#include "wgf_camera3d.h"
#include "wgf_layer3d.h"
#include "sokol_gfx.h" /* sokol_gl requires it first */
#include "util/sokol_gl.h"
#include "wgf_layer2d.h"
#include "wgf_color.h"
#include "wgf_core_priv.h"
#include "wgf_fs.h"
#include "wgf_log.h"
#include "wgf_platform_priv.h"
#include "wgf_resource.h"
#include "wgf_sprite.h"
#include "wgf_time.h"

/* Sprites on sokol's dummy backend (a headless build): the defaults, each setting read
 * back, sizes before and after the texture is READY, what is refused, and what a
 * layer draws: nothing while the texture is PENDING, the checker once it FAILED, the
 * texture once READY, its quad retained between draws until a setter changes it; and on a 3D
 * layer, its facing and alpha modes, and the instanced batch: alike sprites one draw,
 * see-through ones sorted, culled out of view. References
 * are wgf_gfx_actor_test's. Pixels:
 * wgf_gfx_layer2d_web_test. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static const unsigned char png_2x2[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00,
    0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x08, 0x06, 0x00, 0x00, 0x00, 0x72, 0xb6, 0x0d, 0x24, 0x00,
    0x00, 0x00, 0x12, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0xf0, 0x1f, 0x0c, 0x81,
    0x34, 0x18, 0x00, 0x00, 0x49, 0xc8, 0x09, 0xf7, 0xf9, 0xab, 0xb6, 0x0d, 0x00, 0x00, 0x00, 0x00, 0x49,
    0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};

/* One frame drawing a 3D layer: the sprites it drew, and in `draws` the batches. */
static int drawn_3d(wgf_actor_t layer, int *draws)
{
    wgf_platform_priv_set_size(320, 240);
    wgf_platform_priv_headless_set_dpi_scale(1.0f);
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    wgf_gfx_priv_end_frame();
    if (draws != NULL) *draws = wgf_gfx_priv_sprite_batch_get_draw_calls();
    return wgf_gfx_priv_sprite_batch_get_drawn();
}

/* The quads a 2D layer draws in a frame: immediate mode's (6 vertices a quad) and its runs'
 * (wgf_gfx_sprite_run.c), and the runs' draws. */
static int drawn_runs(wgf_actor_t layer, int *draws)
{
    int before;
    wgf_platform_priv_set_size(320, 240);
    wgf_platform_priv_headless_set_dpi_scale(1.0f);
    wgf_gfx_priv_begin_frame();
    before = sgl_num_vertices();
    wgf_layer2d_draw(layer);
    before = sgl_num_vertices() - before;
    wgf_gfx_priv_end_frame();
    if (draws != NULL) *draws = wgf_gfx_priv_sprite_run_get_draw_calls();
    return before / 6 + wgf_gfx_priv_sprite_run_get_drawn();
}

static int drawn(wgf_actor_t layer)
{
    return drawn_runs(layer, NULL);
}

static void settle(wgf_texture_t texture)
{
    const double start = wgf_time_get_seconds();
    while (wgf_resource_get_status(texture) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - start < 30.0) {
        wgf_core_priv_update();
    }
}

int main(void)
{
    wgf_actor_t layer, sprite;
    wgf_texture_t texture, missing;
    wgf_fs_task_t write;
    int i;

    wgf_core_priv_init();
    wgf_log_set_level(WGF_LOG_LEVEL_ERROR); /* the missing texture warns, on purpose */
    expect(wgf_gfx_priv_start(), "setup");
    write = wgf_fs_write("sprite_test/rgbw.png", png_2x2, (int)sizeof(png_2x2));
    for (i = 0; i < 1000 && wgf_fs_task_get_status(write) == WGF_FS_TASK_STATUS_PENDING; i++) wgf_core_priv_update();
    wgf_fs_task_destroy(write);

    layer = wgf_layer2d_create();
    texture = wgf_texture_create("sprite_test/rgbw.png");
    sprite = wgf_sprite_create(texture);
    wgf_actor_set_parent(sprite, layer);
    expect(wgf_actor_get_kind(sprite) == WGF_ACTOR_KIND_SPRITE && wgf_sprite_get_texture(sprite) == texture,
           "a sprite");
    expect(wgf_sprite_get_pivot(sprite).x == 0.5f && wgf_sprite_get_pivot(sprite).y == 0.5f &&
               wgf_sprite_get_tint(sprite) == WGF_COLOR_WHITE && wgf_sprite_get_source_rect(sprite).z == 0.0f,
           "defaults: centered, white, the whole texture");
    expect(wgf_sprite_get_size(sprite).x == 0.0f, "no size while its texture is PENDING and one isn't set");
    expect(drawn(layer) == 0, "and nothing drawn");
    settle(texture);
    expect(wgf_sprite_get_size(sprite).x == 2.0f && wgf_sprite_get_size(sprite).y == 2.0f, "READY: the texture's size");
    expect(drawn(layer) == 1, "drawn: one quad");
    { /* its quad retained from draw to draw, forgotten by a setter, and not a new sprite's in its slot */
        const int slot = wgf_gfx_priv_actor_index_of(wgf_gfx_priv_actor_of(sprite));
        const wgf_gfx_priv_kept_quad_t *quad = wgf_gfx_priv_sprite_run_quad(slot, false);
        wgf_actor_t other;
        expect(quad != NULL && quad->kept && quad->rect[2] - quad->rect[0] == 2.0f, "drawn: its quad retained");
        wgf_sprite_set_size(sprite, 8, 4);
        quad = wgf_gfx_priv_sprite_run_quad(slot, false);
        expect(quad != NULL && !quad->kept, "a size set: forgotten");
        expect(drawn(layer) == 1, "drawn again");
        quad = wgf_gfx_priv_sprite_run_quad(slot, false);
        expect(quad != NULL && quad->kept && quad->rect[2] - quad->rect[0] == 8.0f &&
                   quad->rect[3] - quad->rect[1] == 4.0f,
               "retained again, at its new size");
        wgf_sprite_set_size(sprite, 0, 0);
        other = wgf_sprite_create(texture);
        wgf_actor_set_parent(other, layer);
        expect(drawn(layer) == 2, "two drawn");
        wgf_actor_destroy(other, WGF_ACTOR_DESTROY_CHILDREN);
        other = wgf_sprite_create(texture);
        quad = wgf_gfx_priv_sprite_run_quad(wgf_gfx_priv_actor_index_of(wgf_gfx_priv_actor_of(other)), false);
        expect(quad == NULL || !quad->kept, "a new sprite: no quad retained for it yet");
        wgf_actor_destroy(other, WGF_ACTOR_DESTROY_CHILDREN);
    }
    { /* a layer's sprites in runs: one draw over 8 textures in any order, a new one past them,
         or for another alpha mode, or after anything immediate mode draws between */
        wgf_actor_t runs = wgf_layer2d_create(), sprites[12];
        wgf_texture_t textures[9];
        int k, draws;
        for (k = 0; k < 9; k++) textures[k] = wgf_texture_create_blank(2, 2);
        for (k = 0; k < 12; k++) {
            sprites[k] = wgf_sprite_create(textures[k % 2]);
            wgf_actor_set_parent(sprites[k], runs);
        }
        expect(drawn_runs(runs, &draws) == 12 && draws == 1, "12 sprites over 2 textures, alternating: one draw");
        for (k = 0; k < 9; k++) wgf_sprite_set_texture(sprites[k], textures[k]);
        expect(drawn_runs(runs, &draws) == 12 && draws == 2, "over 9 textures: two");
        for (k = 0; k < 12; k++) wgf_sprite_set_texture(sprites[k], textures[0]);
        wgf_sprite_set_alpha_mode(sprites[5], WGF_ALPHA_MODE_ADD, 0.5f);
        expect(drawn_runs(runs, &draws) == 12 && draws == 3, "one added among them: before it, it, and after");
        wgf_sprite_set_alpha_mode(sprites[5], WGF_ALPHA_MODE_MASK, 0.5f);
        expect(drawn_runs(runs, &draws) == 12 && draws == 1, "masked, drawn blended as immediate mode does: one");
        wgf_sprite_set_nine_slice(sprites[5], 0.5f, 0.5f, 0.5f, 0.5f);
        expect(drawn_runs(runs, &draws) == 11 + 9 && draws == 2,
               "a nine-slice among them, immediate mode's 9 quads: the run ends before it and begins after");
        wgf_actor_destroy(runs, WGF_ACTOR_DESTROY_CHILDREN);
        for (k = 0; k < 9; k++) wgf_resource_release(textures[k]);
    }

    expect(wgf_sprite_set_source_rect(sprite, 1, 0, 1, 2) && wgf_sprite_get_source_rect(sprite).x == 1.0f &&
               wgf_sprite_get_source_rect(sprite).w == 2.0f && wgf_sprite_get_size(sprite).x == 1.0f,
           "a region: its size");
    expect(wgf_sprite_set_size(sprite, 32, 16) && wgf_sprite_get_size(sprite).x == 32.0f, "a size set");
    expect(wgf_sprite_set_size(sprite, 0, 16) && wgf_sprite_get_size(sprite).x == 1.0f, "unset again: the region's");
    expect(wgf_sprite_set_pivot(sprite, 0, 1) && wgf_sprite_get_pivot(sprite).y == 1.0f, "a pivot");
    expect(wgf_sprite_set_nine_slice(sprite, 4, 4, 6, -1) && wgf_sprite_get_nine_slice(sprite).z == 6.0f &&
               wgf_sprite_get_nine_slice(sprite).w == 0.0f && !wgf_sprite_set_nine_slice(sprite, NAN, 0, 0, 0) &&
               wgf_sprite_set_nine_slice(sprite, 0, 0, 0, 0),
           "a nine-slice's borders, below 0 none; a number that isn't refused; off again");
    { /* the grid: corners at their texels, edges and the middle stretched; a box too small, all scaled */
        const float border[4] = {4, 4, 4, 4};
        float xs[4], ys[4], us[4], vs[4];
        wgf_gfx_priv_nine_slice(0, 0, 100, 50, 0, 0, 1, 1, 16, 16, border, xs, ys, us, vs);
        expect(xs[1] == 4 && xs[2] == 96 && ys[2] == 46 && us[1] == 0.25f && us[2] == 0.75f, "a nine-slice's grid");
        wgf_gfx_priv_nine_slice(0, 0, 4, 50, 0, 0, 1, 1, 16, 16, border, xs, ys, us, vs);
        expect(xs[1] == 2 && xs[2] == 2 && ys[1] == 2, "narrower than its borders: the corners halved together");
    }
    expect(wgf_sprite_set_tint(sprite, WGF_COLOR_RED) && wgf_sprite_get_tint(sprite) == WGF_COLOR_RED, "a tint");
    expect(wgf_sprite_get_alpha_mode(sprite) == WGF_ALPHA_MODE_BLEND && wgf_sprite_get_alpha_cutoff(sprite) == 0.5f &&
               wgf_sprite_set_alpha_mode(sprite, WGF_ALPHA_MODE_MASK, 2.0f) &&
               wgf_sprite_get_alpha_mode(sprite) == WGF_ALPHA_MODE_MASK &&
               wgf_sprite_get_alpha_cutoff(sprite) == 1.0f &&
               !wgf_sprite_set_alpha_mode(sprite, (wgf_alpha_mode_t)7, 0.5f),
           "an alpha mode: blended by default, its cutoff clamped, one that isn't refused");
    expect(wgf_sprite_get_facing(sprite) == WGF_SPRITE_FACING_CAMERA &&
               wgf_sprite_set_facing(sprite, WGF_SPRITE_FACING_FREE) &&
               wgf_sprite_get_facing(sprite) == WGF_SPRITE_FACING_FREE &&
               !wgf_sprite_set_facing(sprite, (wgf_sprite_facing_t)4),
           "a facing: the camera by default, one that isn't refused");
    wgf_sprite_set_alpha_mode(sprite, WGF_ALPHA_MODE_BLEND, 0.5f);
    wgf_sprite_set_facing(sprite, WGF_SPRITE_FACING_CAMERA);

    { /* on a 3D layer: the instanced batch */
        const wgf_actor_t world = wgf_layer3d_create(), camera = wgf_camera3d_create();
        wgf_actor_t field[10];
        int k, draws;
        wgf_actor_set_position(camera, 0, 0, 20);
        wgf_actor_set_parent(camera, world);
        wgf_layer3d_set_camera(world, camera);
        for (k = 0; k < 10; k++) {
            field[k] = wgf_sprite_create(texture);
            wgf_actor_set_position(field[k], (float)k - 5.0f, 0, (float)k * 0.1f);
            wgf_sprite_set_alpha_mode(field[k], WGF_ALPHA_MODE_MASK, 0.5f);
            wgf_actor_set_parent(field[k], world);
        }
        expect(drawn_3d(world, &draws) == 10 && draws == 1, "ten masked sprites of a texture: one draw");
        for (k = 0; k < 10; k++) wgf_sprite_set_alpha_mode(field[k], WGF_ALPHA_MODE_BLEND, 0.5f);
        expect(drawn_3d(world, &draws) == 10 && draws == 1, "ten see-through, sorted, alike neighbours: one draw");
        wgf_sprite_set_alpha_mode(field[5], WGF_ALPHA_MODE_ADD, 0.5f);
        expect(drawn_3d(world, &draws) == 10 && draws == 2,
               "one added among them: drawn after the see-through ones, which stay one draw");
        wgf_sprite_set_alpha_mode(field[5], WGF_ALPHA_MODE_BLEND, 0.5f);
        wgf_sprite_set_tint(field[5], WGF_COLOR_RED); /* the tint is the record's: still alike */
        expect(drawn_3d(world, &draws) == 10 && draws == 1, "a tint of its own: still one draw");
        wgf_actor_set_position(field[0], 0, 0, 40); /* behind the camera */
        expect(drawn_3d(world, &draws) == 9, "one behind the camera: culled");
        wgf_actor_destroy(world, WGF_ACTOR_DESTROY_CHILDREN);
    }

    missing = wgf_texture_create("sprite_test/missing.png");
    expect(wgf_sprite_set_texture(sprite, missing) && wgf_sprite_get_texture(sprite) == missing, "another texture");
    wgf_resource_release(missing);
    settle(missing);
    expect(drawn(layer) == 1, "a FAILED texture: the checker, drawn");
    expect(wgf_sprite_set_texture(sprite, 0) && drawn(layer) == 0, "no texture: nothing");
    expect(!wgf_sprite_set_texture(sprite, layer) && !wgf_sprite_set_texture(sprite, 12345),
           "a handle that isn't a texture is refused");
    expect(wgf_sprite_create(layer) == 0, "and a sprite of one");
    expect(!wgf_sprite_set_tint(layer, WGF_COLOR_RED) && wgf_sprite_get_texture(layer) == 0,
           "sprite calls refuse other kinds of actor");

    wgf_resource_release(texture);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
    write = wgf_fs_rmdir("sprite_test");
    for (i = 0; i < 1000 && wgf_fs_task_get_status(write) == WGF_FS_TASK_STATUS_PENDING; i++) wgf_core_priv_update();
    wgf_fs_task_destroy(write);
    wgf_gfx_priv_stop();
    wgf_core_priv_shutdown();
    return failures == 0 ? 0 : 1;
}
