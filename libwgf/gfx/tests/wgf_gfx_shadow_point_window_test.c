#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <GL/gl.h>

#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_window.h"

/* A point light's shadows in a window (tools/run_in_xvfb.py, OpenGL on a virtual display), each pixel held
 * to where geometry puts them. A light hangs over a floor, a ring of balls around it, and the floor is seen
 * straight down: a pixel is in shadow where the line from the light to it meets a ball. The room is turned
 * so that its floor is on each of the light's six sides, and once askew, so every view of the light's map and
 * the seams between them are on the floor. Then with views retained from a frame before. The pixels are read
 * back from the frame just drawn, and compared to the same frame without shadows. */

#define SIZE 400
#define ACROSS 8.0f /* the floor in view */
#define BALLS 9
#define RADIUS 0.2f
#define LIGHT_UP 1.5f

static int failures, frames;
static wgf_actor_t layer, room, light, floor_model, ball_models[BALLS];
static float balls[BALLS][3];
static unsigned char lit[SIZE * SIZE * 4], shadowed[SIZE * SIZE * 4];

static void draw(unsigned char *pixels)
{
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    wgf_gfx_priv_end_frame();
    glReadPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

/* Whether the line from the light to the floor at (x, z) passes a ball's middle nearer than `radius`. */
static bool blocked(float x, float z, float radius)
{
    const float way[3] = {x, -LIGHT_UP, z};
    const float length = sqrtf(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
    int i;
    for (i = 0; i < BALLS; i++) {
        const float to[3] = {balls[i][0], balls[i][1] - LIGHT_UP, balls[i][2]};
        const float along = (to[0] * way[0] + to[1] * way[1] + to[2] * way[2]) / length;
        const float off = to[0] * to[0] + to[1] * to[1] + to[2] * to[2] - along * along;
        if (along > 0.0f && along < length && off < radius * radius) return true;
    }
    return false;
}

/* The frame with shadows held to the balls as they stand. */
static void compare(const char *what)
{
    int row, column, dark = 0, light_wrong = 0, dark_wrong = 0, i;
    draw(shadowed);
    for (row = 0; row < SIZE; row++) {
        for (column = 0; column < SIZE; column++) {
            const int at = (row * SIZE + column) * 4;
            const float px = ((float)column + 0.5f) / SIZE * ACROSS - ACROSS * 0.5f;
            const float pz = ACROSS * 0.5f - ((float)row + 0.5f) / SIZE * ACROSS;
            const bool inside = blocked(px, pz, RADIUS - 0.04f), near = blocked(px, pz, RADIUS + 0.04f);
            bool under = false;
            for (i = 0; i < BALLS; i++) { /* a ball itself, seen from above */
                const float dx = px - balls[i][0], dz = pz - balls[i][2];
                under = under || dx * dx + dz * dz < (RADIUS + 0.03f) * (RADIUS + 0.03f);
            }
            if (under || inside != near || lit[at] < 20) continue; /* at an edge, either may be right */
            dark += inside;
            if (inside && shadowed[at] > lit[at] / 4) dark_wrong++;
            if (!inside && shadowed[at] < lit[at] - 2) light_wrong++;
        }
    }
    if (dark > 2000 && dark_wrong == 0 && light_wrong == 0) return;
    printf("FAIL: %s: of %d pixels in shadow %d are lit; %d outside are darkened\n", what, dark, dark_wrong,
           light_wrong);
    failures++;
}

static void turned(float x, float y, float z, const char *what)
{
    wgf_actor_set_rotation(room, x, y, z);
    wgf_actor_snap(room);
    wgf_light_set_shadow_casting(light, false);
    draw(lit);
    wgf_light_set_shadow_casting(light, true);
    compare(what);
}

/* A ball at (x, y, z), over the floor. */
static void place(int ball, float x, float y, float z)
{
    balls[ball][0] = x;
    balls[ball][1] = y;
    balls[ball][2] = z;
    wgf_actor_set_position(ball_models[ball], x, y - LIGHT_UP, z);
    wgf_actor_snap(ball_models[ball]);
}

static void on_frame(void *user)
{
    int i, most;
    (void)user;
    if (++frames < 2) return;
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();
    turned(0, 0, 0, "the floor below");
    turned(3.14159265f, 0, 0, "above");
    turned(1.57079633f, 0, 0, "before");
    turned(-1.57079633f, 0, 0, "behind");
    turned(0, 0, 1.57079633f, "to one side");
    turned(0, 0, -1.57079633f, "to the other");
    turned(0.6f, 0.5f, 0.4f, "askew");
    /* nothing moved: the map is as it was drawn. Then one ball moves: the views it was and is in are cleared
       and drawn again, among those retained */
    turned(0, 0, 0, "the floor below, again");
    compare("retained");
    place(0, 0.3f, 0.5f, 0.4f);
    wgf_light_set_shadow_casting(light, false);
    draw(lit);
    wgf_light_set_shadow_casting(light, true);
    compare("one ball moved");
    place(0, 1.5f, 1.2f, 0.2f);
    wgf_light_set_shadow_casting(light, false);
    draw(lit);
    wgf_light_set_shadow_casting(light, true);
    compare("and back to the side");
    /* six more that cast, too faint to see, their maps made first: this one's is the seventh layer, and,
       without a highlight, it is the last of the floor's lights, its shadow the seventh the shader reads */
    wgf_light_set_shadow_casting(light, false);
    for (i = 0; i < 6; i++) {
        const wgf_actor_t faint = wgf_light_create(WGF_LIGHT_TYPE_POINT);
        wgf_light_set_intensity(faint, 0.0001f);
        wgf_actor_set_position(faint, 0.1f * (float)i, 0.5f, 0.2f);
        wgf_light_set_shadow_casting(faint, true);
        wgf_actor_set_parent(faint, layer);
    }
    wgf_light_set_specular(light, 0);
    wgf_model_set_max_shadows(floor_model, 8);
    draw(lit);
    wgf_light_set_shadow_casting(light, true);
    compare("the seventh light's");
    wgf_model_set_max_shadows(floor_model, 1); /* the strongest alone: still this one's */
    compare("the strongest's alone");
    wgf_model_set_max_shadows(floor_model, 0);
    for (i = 0; i < BALLS; i++) wgf_model_set_max_shadows(ball_models[i], 0);
    draw(shadowed);
    for (i = 0, most = 0; i < SIZE * SIZE * 4; i++) { /* but for rounding: the faint ones shadowed it before */
        if (abs(shadowed[i] - lit[i]) > most) most = abs(shadowed[i] - lit[i]);
    }
    if (most > 1) {
        printf("FAIL: a room set to no shadows has some: a pixel differs by %d\n", most);
        failures++;
    }
    exit(failures == 0 ? 0 : 1);
}

static void on_init(void *user)
{
    const wgf_actor_t camera = wgf_camera3d_create();
    const wgf_mesh_t floor_mesh = wgf_mesh_create_plane(30, 30, 0), ball_mesh = wgf_mesh_create_sphere(RADIUS, 32, 48);
    int i;
    (void)user;
    floor_model = wgf_model_create(floor_mesh);
    wgf_app_enable_shadows();
    layer = wgf_layer3d_create();
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 0);
    wgf_layer3d_set_ambient(layer, WGF_COLOR_WHITE, 0);
    room = wgf_actor_create(); /* about the light */
    wgf_actor_set_parent(room, layer);
    wgf_camera3d_set_orthographic(camera, true);
    wgf_camera3d_set_ortho_height(camera, ACROSS);
    wgf_actor_set_parent(camera, room);
    wgf_actor_set_position(camera, 0, 10, 0);
    wgf_actor_set_rotation(camera, -1.57079633f, 0, 0);
    wgf_layer3d_set_camera(layer, camera);
    wgf_actor_set_position(floor_model, 0, -LIGHT_UP, 0);
    wgf_actor_set_parent(floor_model, room);
    light = wgf_light_create(WGF_LIGHT_TYPE_POINT);
    wgf_light_set_intensity(light, 30);
    wgf_light_set_range(light, 8);
    wgf_actor_set_parent(light, layer);
    for (i = 0; i < BALLS; i++) { /* a height that isn't any other's, some over a seam */
        const float turn = 6.2831853f * (float)i / BALLS, away = 1.1f + 0.15f * (float)(i % 3);
        const wgf_actor_t ball = wgf_model_create(ball_mesh);
        ball_models[i] = ball;
        wgf_actor_set_parent(ball, room);
        place(i, away * cosf(turn), 0.35f + 0.07f * (float)i, away * sinf(turn));
    }
}

int main(void)
{
    wgf_window_set_size(SIZE, SIZE);
    wgf_render_set_clear_color(WGF_COLOR_BLACK);
    wgf_app_run(on_init, NULL, on_frame, NULL, NULL);
    return 0;
}
