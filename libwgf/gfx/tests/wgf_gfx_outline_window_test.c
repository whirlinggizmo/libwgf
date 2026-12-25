#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <GL/gl.h>

#include "layer/wgf_gfx_outline_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_layer3d.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_window.h"

/* Outlines in a window (tools/run_in_xvfb.py, OpenGL on a virtual display), each pixel held to where it is
 * of its shape (wgf_model_set_outline). A ball, then a cube with hard edges, stands half behind a wall, seen
 * straight on, so how far a pixel is from its shape's edge is known: the line is the pixels outside it and
 * within its width, where the wall hides them, or where it doesn't, or both; and the fill the pixels inside.
 * Then another ball in front, a hole beside the wall, a camera with a perspective, and none. */

#define SIZE 400
#define ACROSS 4.0f /* units in view: 100 pixels a unit */
#define WIDTH 6.0f

static int failures, frames;
static wgf_actor_t layer, camera, wall, ball, cube, other;
static unsigned char pixels[SIZE * SIZE * 4];

enum { BACK, WALL, SHAPE, LINE, FILL, OTHER, UNKNOWN };

static int draw(void)
{
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    wgf_gfx_priv_end_frame();
    glReadPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    return wgf_gfx_priv_outline_get_draw_calls();
}

static int color_at(int column, int row)
{
    static const unsigned char known[][3] = {{0, 0, 0}, {0, 0, 255}, {0, 255, 0}, {255, 0, 0}, {255, 255, 0},
                                             {255, 255, 255}};
    const unsigned char *p = &pixels[(row * SIZE + column) * 4];
    int i;
    for (i = 0; i < 6; i++) {
        if (memcmp(p, known[i], 3) == 0) return i;
    }
    return UNKNOWN;
}

/* How far, in pixels, (x, y) in units is outside a ball of radius 1, or a cube 1.6 across; below 0 inside. */
static float outside(bool round, float x, float y)
{
    const float dx = fabsf(x) - 0.8f, dy = fabsf(y) - 0.8f;
    if (round) return (sqrtf(x * x + y * y) - 1.0f) * 100.0f;
    return (dx > 0.0f && dy > 0.0f ? sqrtf(dx * dx + dy * dy) : fmaxf(dx, dy)) * 100.0f;
}

/* Every pixel is what it is to be, but for those within a pixel or so of an edge. The wall is left of 0. */
static void compare(const char *what, bool round, bool hidden, bool visible, bool filled, float width)
{
    int row, column, wrong = 0, lines = 0;
    for (row = 0; row < SIZE; row++) {
        for (column = 0; column < SIZE; column++) {
            const float x = ((float)column + 0.5f) / 100.0f - ACROSS * 0.5f, y = ((float)row + 0.5f) / 100.0f - 2.0f;
            const float out = outside(round, x, y);
            const bool walled = x < 0.0f, shown = walled ? hidden : visible;
            const int got = color_at(column, row);
            int want = walled ? WALL : BACK;
            /* a cube's corner is grown along its diagonal: its line is thinner beside it */
            const float thinnest = round ? width : width * 0.6f;
            if (fabsf(x) < 0.03f || fabsf(out) < 1.5f) continue;
            if (shown && out > thinnest - 1.5f && out < width + 1.5f) continue;
            if (out < 0.0f) want = shown && filled ? FILL : walled ? WALL : SHAPE;
            else if (shown && out < width) want = LINE;
            lines += got == LINE;
            wrong += got != want;
        }
    }
    if (wrong == 0 && (width == 0.0f || lines > 200)) return;
    printf("FAIL: %s: %d pixels wrong, %d of the line\n", what, wrong, lines);
    failures++;
}

static void expect(int ok, const char *what)
{
    if (ok) return;
    printf("FAIL: %s\n", what);
    failures++;
}

static void shapes(wgf_actor_t model, bool round)
{
    wgf_model_set_outline(model, WGF_OUTLINE_HIDDEN);
    expect(draw() == 2, "a line is two draws more");
    compare(round ? "a ball hidden" : "a cube hidden", round, true, false, false, WIDTH);
    wgf_model_set_outline(model, WGF_OUTLINE_VISIBLE);
    draw();
    compare(round ? "a ball in view" : "a cube in view", round, false, true, false, WIDTH);
    wgf_model_set_outline(model, WGF_OUTLINE_BOTH);
    draw();
    compare(round ? "a ball, both" : "a cube, both", round, true, true, false, WIDTH);
    wgf_model_set_outline_fill_color(model, WGF_COLOR_YELLOW);
    draw();
    compare("filled, both", round, true, true, true, WIDTH);
    wgf_model_set_outline(model, WGF_OUTLINE_HIDDEN);
    draw();
    compare("filled where hidden", round, true, false, true, WIDTH);
    wgf_model_set_outline_width(model, 0);
    draw();
    compare("a silhouette", round, true, false, true, 0);
    wgf_model_set_outline_width(model, WIDTH);
    wgf_model_set_outline_fill_color(model, 0);
}

static void on_frame(void *user)
{
    int column, row, mine = 0, line = 0;
    (void)user;
    if (++frames < 2) return;
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();

    expect(draw() == 0, "none by default");
    compare("without an outline", true, false, false, false, 0);
    wgf_model_set_outline_color(ball, wgf_color_make(255, 0, 0, 255));
    wgf_model_set_outline_width(ball, WIDTH);
    shapes(ball, true);

    /* a line of half strength is drawn once a pixel, where its triangles overlap too */
    wgf_model_set_outline(ball, WGF_OUTLINE_VISIBLE);
    wgf_model_set_outline_color(ball, wgf_color_make(255, 0, 0, 128));
    draw();
    for (row = 0; row < SIZE; row++) {
        for (column = SIZE / 2 + 3; column < SIZE; column++) {
            const unsigned char red = pixels[(row * SIZE + column) * 4];
            line += red >= 126 && red <= 130;
            mine += red > 130;
        }
    }
    expect(line > 500 && mine == 0, "each pixel of a line once");

    /* another outlined one in front of it: neither is hidden there, and one line is around both */
    wgf_model_set_outline_color(ball, wgf_color_make(255, 0, 0, 255));
    wgf_actor_set_visible(wall, false);
    wgf_actor_set_visible(other, true);
    wgf_model_set_outline(ball, WGF_OUTLINE_HIDDEN);
    wgf_model_set_outline(other, WGF_OUTLINE_HIDDEN);
    wgf_model_set_outline_color(other, wgf_color_make(255, 0, 0, 255));
    draw();
    for (row = 0, line = 0; row < SIZE * SIZE; row++) line += color_at(row % SIZE, row / SIZE) == LINE;
    expect(line == 0, "one outlined in front of another doesn't hide it");
    wgf_model_set_outline_priority(ball, 1); /* but one of a lower priority does: a line on it */
    draw();
    for (row = 0, line = 0; row < SIZE * SIZE; row++) line += color_at(row % SIZE, row / SIZE) == LINE;
    expect(line > 2000 && color_at(SIZE / 2, SIZE / 2) == OTHER, "outlined through one of a lower priority");
    wgf_model_set_outline_fill_color(ball, WGF_COLOR_YELLOW);
    draw();
    expect(color_at(SIZE / 2, SIZE / 2) == FILL, "and filled through it");
    wgf_model_set_outline_priority(other, 2);
    draw();
    for (row = 0, line = 0; row < SIZE * SIZE; row++) line += color_at(row % SIZE, row / SIZE) == LINE;
    expect(line == 0 && color_at(SIZE / 2, SIZE / 2) == OTHER, "nothing over one of a higher");
    wgf_model_set_outline_fill_color(ball, 0);
    wgf_model_set_outline(other, WGF_OUTLINE_NONE); /* what isn't outlined does */
    wgf_model_set_outline_fill_color(ball, WGF_COLOR_YELLOW);
    draw();
    expect(color_at(SIZE / 2, SIZE / 2) == FILL, "one that isn't, does");
    wgf_model_set_outline_fill_color(ball, 0);
    wgf_actor_set_visible(other, false);
    wgf_actor_set_visible(wall, true);

    /* hard edges; then seen in perspective, the line as wide */
    wgf_actor_set_visible(ball, false);
    wgf_actor_set_visible(cube, true);
    wgf_model_set_outline_color(cube, wgf_color_make(255, 0, 0, 255));
    wgf_model_set_outline_width(cube, WIDTH);
    shapes(cube, false);
    wgf_camera3d_set_orthographic(camera, false);
    wgf_camera3d_set_fov(camera, 2.0f * atanf(2.0f / 9.2f)); /* the cube's near face, at 9.2, as it was */
    wgf_model_set_outline(cube, WGF_OUTLINE_BOTH);
    draw();
    compare("in perspective", false, true, true, false, WIDTH);

    wgf_model_set_outline(cube, WGF_OUTLINE_NONE);
    expect(draw() == 0, "and none again");
    exit(failures == 0 ? 0 : 1);
}

static wgf_actor_t shape(wgf_mesh_t mesh, wgf_color_t color, float x, float y, float z)
{
    const wgf_material_t material = wgf_material_create(WGF_MATERIAL_SHADING_UNLIT);
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_material_set_color(material, "base_color", color);
    wgf_model_set_material(model, 0, material);
    wgf_resource_release(material);
    wgf_resource_release(mesh);
    wgf_actor_set_position(model, x, y, z);
    wgf_actor_set_parent(model, layer);
    return model;
}

static void on_init(void *user)
{
    (void)user;
    layer = wgf_layer3d_create();
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 0);
    camera = wgf_camera3d_create();
    wgf_camera3d_set_orthographic(camera, true);
    wgf_camera3d_set_ortho_height(camera, ACROSS);
    wgf_actor_set_position(camera, 0, 0, 10);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    wall = shape(wgf_mesh_create_cube(8, 8, 0.1f), wgf_color_make(0, 0, 255, 255), -4, 0, 3);
    ball = shape(wgf_mesh_create_sphere(1, 48, 64), wgf_color_make(0, 255, 0, 255), 0, 0, 0);
    cube = shape(wgf_mesh_create_cube(1.6f, 1.6f, 1.6f), wgf_color_make(0, 255, 0, 255), 0, 0, 0);
    other = shape(wgf_mesh_create_sphere(1.2f, 48, 64), WGF_COLOR_WHITE, 0, 0, 3);
    wgf_actor_set_visible(cube, false);
    wgf_actor_set_visible(other, false);
}

int main(void)
{
    wgf_window_set_size(SIZE, SIZE);
    wgf_render_set_clear_color(WGF_COLOR_BLACK);
    wgf_app_run(on_init, NULL, on_frame, NULL, NULL);
    return 0;
}
