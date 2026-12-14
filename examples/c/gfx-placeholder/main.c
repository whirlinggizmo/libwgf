#include <stdbool.h>

#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_color.h"
#include "wgf_draw.h"
#include "wgf_keyboard.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_texture.h"
#include "wgf_window.h"

/* The placeholder: what a texture that failed to load is drawn as. A texture that loads, and
 * two that can't (their files aren't there), drawn side by side: the missing ones as the
 * built-in magenta and black checker, or, with Space, as a placeholder of the game's own
 * (wgf_render_set_placeholder), a texture made in code here: a soft gray with a yellow X.
 *
 *   Space   the built-in checker, or the game's own placeholder
 *   Esc     quit, where quitting means anything */

#define SIDE 16

static wgf_texture_t flame, missing, also_missing, own;
static bool own_set = true;

/* The game's placeholder: SIDE by SIDE texels, gray with a yellow cross corner to corner. */
static wgf_texture_t make_own(void)
{
    static unsigned char pixels[SIDE * SIDE * 4];
    const wgf_texture_t texture = wgf_texture_create_blank(SIDE, SIDE);
    int x, y;
    for (y = 0; y < SIDE; y++) {
        for (x = 0; x < SIDE; x++) {
            unsigned char *p = &pixels[(y * SIDE + x) * 4];
            const bool cross = x == y || x == SIDE - 1 - y;
            p[0] = cross ? 250 : 90;
            p[1] = cross ? 210 : 90;
            p[2] = cross ? 60 : 100;
            p[3] = 255;
        }
    }
    wgf_texture_write(texture, pixels, (int)sizeof(pixels));
    wgf_texture_set_sampling(texture, WGF_TEXTURE_WRAP_CLAMP, WGF_TEXTURE_WRAP_CLAMP, WGF_TEXTURE_FILTER_NEAREST);
    return texture;
}

static void init(void *user)
{
    (void)user;
    wgf_render_set_clear_color(wgf_color_make(24, 26, 34, 255));
    wgf_asset_set_host("../assets");
    flame = wgf_texture_create("textures/flame.png");
    missing = wgf_texture_create("textures/not-there.png");
    also_missing = wgf_texture_create("sprites/not-there-either.png");
    own = make_own();
    wgf_render_set_placeholder(own_set ? own : 0);
}

static void caption(wgf_texture_t texture, const char *name, float x, float y)
{
    const wgf_resource_status_t status = wgf_resource_get_status(texture);
    wgf_draw_text(0, name, x, y, 16, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0,
                  status == WGF_RESOURCE_STATUS_READY    ? "READY"
                  : status == WGF_RESOURCE_STATUS_FAILED ? "FAILED: drawn as the placeholder"
                                                         : "loading...",
                  x, y + 20, 14, WGF_COLOR_LIGHTGRAY);
}

static void frame(void *user)
{
    (void)user;
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
    if (wgf_keyboard_is_pressed(WGF_KEY_SPACE)) {
        own_set = !own_set;
        wgf_render_set_placeholder(own_set ? own : 0);
    }

    wgf_draw_text(0, "libwgf placeholder", 24, 24, 24, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0,
                  own_set ? "the game's own placeholder  [Space: the built-in checker]"
                          : "the built-in checker  [Space: the game's own placeholder]",
                  24, 58, 16, WGF_COLOR_LIGHTGRAY);

    wgf_draw_texture(flame, 24, 110, 200, 200, WGF_COLOR_WHITE);
    caption(flame, "textures/flame.png", 24, 320);
    wgf_draw_texture(missing, 264, 110, 200, 200, WGF_COLOR_WHITE);
    caption(missing, "textures/not-there.png", 264, 320);
    wgf_draw_texture(also_missing, 504, 110, 120, 200, WGF_COLOR_WHITE); /* stretched to what it fills */
    caption(also_missing, "sprites/not-there-either.png", 504, 320);
}

int main(void)
{
    wgf_window_set_title("libwgf placeholder");
    wgf_window_set_size(760, 400);
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
