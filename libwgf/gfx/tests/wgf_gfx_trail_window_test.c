#include <stdio.h>
#include <stdlib.h>

#include <GL/gl.h>

#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_core_part_priv.h"
#include "wgf_layer3d.h"
#include "wgf_render.h"
#include "wgf_trail3d.h"
#include "wgf_window.h"

/* A trail's pixels in a window (tools/run_in_xvfb.py, OpenGL on a virtual display), added over black in one
 * color for all of its life. The blade turns about a point of its own, so neighbouring parts of the ribbon
 * cross as they are seen, and it goes on round until the ribbon lies over itself: each pixel has the
 * ribbon's color once, wherever it folds. A second trail over the first adds its own to it. The pixels are
 * read back from the frame just drawn. */

#define SIZE 256
#define SHADE 100 /* the ribbon's color, on black: 200 at an alpha of a half */

static int failures, frames;
static wgf_actor_t layer, hand, trail;

/* How many pixels are the ribbon's color once, how many twice, and how many anything between or over. */
static void count(int *once, int *twice, int *other)
{
    static unsigned char pixels[SIZE * SIZE * 4];
    int i;
    *once = *twice = *other = 0;
    glReadPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    for (i = 0; i < SIZE * SIZE; i++) {
        const int red = pixels[i * 4];
        if (red >= SHADE - 2 && red <= SHADE + 2) (*once)++;
        else if (red >= 2 * SHADE - 4 && red <= 2 * SHADE + 4) (*twice)++;
        else if (red > 2) (*other)++;
    }
}

static void swing(int steps, float turn)
{
    int i;
    for (i = 0; i < steps; i++) {
        wgf_actor_set_rotation(hand, 0, 0, wgf_actor_get_rotation(hand).z + turn);
        wgf_actor_snap(hand);
        wgf_core_priv_part_update(1.0f / 60.0f);
        wgf_gfx_priv_begin_frame();
        wgf_layer3d_draw(layer);
        wgf_gfx_priv_end_frame();
    }
}

static wgf_actor_t ribbon(void)
{
    const wgf_actor_t made = wgf_trail3d_create();
    wgf_trail3d_set_edge(made, -0.3f, 0, 0, 2, 0, 0);
    wgf_trail3d_set_life(made, 10);
    wgf_trail3d_set_color(made, wgf_color_make(200, 0, 0, 128), wgf_color_make(200, 0, 0, 128));
    wgf_trail3d_set_emitting(made, true);
    wgf_actor_set_parent(made, hand);
    return made;
}

static void expect(int ok, const char *what, int once, int twice, int other)
{
    if (ok) return;
    printf("FAIL: %s: %d pixels once, %d twice, %d neither\n", what, once, twice, other);
    failures++;
}

static void on_frame(void *user)
{
    int once, twice, other;
    (void)user;
    if (++frames < 2) return;
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();

    swing(20, 0.05f);
    count(&once, &twice, &other);
    expect(once > 2000 && twice == 0 && other == 0, "parts that cross are drawn once", once, twice, other);
    swing(130, 0.05f);
    count(&once, &twice, &other);
    expect(once > 10000 && twice == 0 && other == 0, "a ribbon over itself is, too", once, twice, other);

    ribbon();
    swing(20, 0.05f);
    count(&once, &twice, &other);
    expect(once > 5000 && twice > 2000 && other == 0, "another ribbon adds to it", once, twice, other);

    wgf_trail3d_clear(trail);
    wgf_trail3d_set_emitting(trail, false);
    swing(1, 0.05f);
    count(&once, &twice, &other);
    expect(once > 2000 && twice == 0 && other == 0, "and is drawn as before without it", once, twice, other);
    exit(failures == 0 ? 0 : 1);
}

static void on_init(void *user)
{
    const wgf_actor_t camera = wgf_camera3d_create();
    (void)user;
    wgf_app_enable_trails();
    layer = wgf_layer3d_create();
    wgf_camera3d_set_orthographic(camera, true);
    wgf_camera3d_set_ortho_height(camera, 5);
    wgf_actor_set_position(camera, 0, 0, 10);
    wgf_layer3d_set_camera(layer, camera);
    hand = wgf_actor_create();
    wgf_actor_set_parent(hand, layer);
    trail = ribbon();
}

int main(void)
{
    wgf_window_set_size(SIZE, SIZE);
    wgf_render_set_clear_color(WGF_COLOR_BLACK);
    wgf_app_run(on_init, NULL, on_frame, NULL, NULL);
    return 0;
}
