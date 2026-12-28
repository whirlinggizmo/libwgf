#include <math.h>
#include <stdbool.h>
#include <stdio.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_debug.h"
#include "wgf_draw.h"
#include "wgf_keyboard.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_light_volume.h"
#include "wgf_loop.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_window.h"

/* A light volume (wgf_light_volume.h): 12 rooms with 6 lamps each, 72 in all, baked into a grid of cells. The walls
 * stop the light, which falls through the doors into the next room, and the balls that go from room to room are lit by
 * where they are. The white lamp that goes with one is live, as it moves.
 *
 *   SPACE      the lamps baked, or live: then a model is lit by the 8 that reach it most, through the walls
 *   UP, DOWN   smaller or larger cells, baked again
 *   ESC        quit, where quitting means anything */

#define ACROSS 4
#define DEEP 3
#define ROOM 6.0f
#define TALL 2.4f
#define LAMPS (ACROSS * DEEP * 6)
#define BALLS 5

static const wgf_color_t colors[4] = {0xFFB46EFFu, 0x78B4FFFFu, 0xFF7A6EFFu, 0x8CFFA0FFu};

static struct {
    wgf_actor_t layer, camera, volume, lamps[LAMPS], balls[BALLS];
    bool baked;
    float cell, time;
} g = {.baked = true, .cell = 0.5f};

static wgf_material_t matte(int red, int green, int blue)
{
    const wgf_material_t material = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_color(material, "base_color", wgf_color_make(red, green, blue, 255));
    wgf_material_set_float(material, "roughness", 0.9f);
    wgf_material_set_float(material, "metallic", 0.0f);
    return material;
}

static wgf_actor_t place(wgf_mesh_t mesh, wgf_material_t material, float x, float y, float z)
{
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_model_set_material(model, 0, material);
    wgf_actor_set_position(model, x, y, z);
    wgf_actor_set_parent(model, g.layer);
    return model;
}

/* A wall `length` long with a door in its middle, along x or along z. */
static void wall(wgf_material_t material, float x, float z, bool along_x)
{
    const float half = 0.5f * (ROOM - 1.6f);
    const wgf_mesh_t part = along_x ? wgf_mesh_create_cube(half, TALL, 0.3f) : wgf_mesh_create_cube(0.3f, TALL, half);
    int side;
    for (side = -1; side <= 1; side += 2) {
        const float off = (float)side * 0.5f * (half + 1.6f);
        place(part, material, along_x ? x + off : x, 0.5f * TALL, along_x ? z : z + off);
    }
    wgf_resource_release(part);
}

/* The lamps into the volume, or none of them: a volume without a light doesn't light anything. */
static void bake(void)
{
    int i;
    if (g.volume != 0) wgf_actor_destroy(g.volume, WGF_ACTOR_DESTROY_CHILDREN);
    g.volume = wgf_light_volume_create(ROOM * ACROSS + 1, 3, ROOM * DEEP + 1, g.cell);
    wgf_actor_set_position(g.volume, 0, 1.5f, 0); /* its middle: from the floor up */
    wgf_actor_set_parent(g.volume, g.layer);
    for (i = 0; i < LAMPS; i++) wgf_light_set_baked(g.lamps[i], g.baked);
    wgf_light_volume_bake(g.volume);
    wgf_layer3d_prepare_shaders(g.layer, WGF_LAYER3D_CHANGE_NONE);
}

static void init(void *user)
{
    const wgf_mesh_t tile = wgf_mesh_create_plane(ROOM, ROOM, 0), bulb = wgf_mesh_create_sphere(0.07f, 8, 12);
    const wgf_mesh_t ball = wgf_mesh_create_sphere(0.45f, 24, 32);
    const wgf_material_t stone = matte(170, 165, 155), plaster = matte(200, 195, 185), white = matte(235, 235, 235);
    const wgf_actor_t live = wgf_light_create(WGF_LIGHT_TYPE_POINT);
    int x, z, i, k = 0;
    (void)user;
    g.layer = wgf_layer3d_create();
    g.camera = wgf_camera3d_create();
    wgf_layer3d_set_camera(g.layer, g.camera);
    wgf_layer3d_set_ambient(g.layer, WGF_COLOR_WHITE, 0.01f);
    for (z = 0; z < DEEP; z++) {
        for (x = 0; x < ACROSS; x++) {
            const float cx = ROOM * ((float)x - 0.5f * (ACROSS - 1)), cz = ROOM * ((float)z - 0.5f * (DEEP - 1));
            place(tile, stone, cx, 0, cz);
            if (x > 0) wall(plaster, cx - 0.5f * ROOM, cz, false);
            if (z > 0) wall(plaster, cx, cz - 0.5f * ROOM, true);
            for (i = 0; i < 6; i++, k++) { /* along two sides of its room, one color a room */
                const float side = i < 3 ? -1.0f : 1.0f, along = 1.9f * (float)(i % 3 - 1);
                const wgf_color_t color = colors[(x + 2 * z) % 4];
                const wgf_material_t glass = wgf_material_create(WGF_MATERIAL_SHADING_UNLIT);
                const float lx = cx + side * 2.3f, lz = cz + along;
                wgf_material_set_color(glass, "base_color", color);
                /* a bulb doesn't stop its own light */
                wgf_model_set_shadow_casting(place(bulb, glass, lx, 1.3f, lz), false);
                wgf_resource_release(glass);
                g.lamps[k] = wgf_light_create(WGF_LIGHT_TYPE_POINT);
                wgf_light_set_color(g.lamps[k], color);
                wgf_light_set_intensity(g.lamps[k], 2);
                wgf_light_set_range(g.lamps[k], 7);
                wgf_light_set_specular(g.lamps[k], 0);
                wgf_actor_set_position(g.lamps[k], lx, 1.3f, lz);
                wgf_actor_set_parent(g.lamps[k], g.layer);
            }
        }
    }
    for (i = 0; i < BALLS; i++) { /* they move, so the bake is without them */
        g.balls[i] = place(ball, white, 0, 0.45f, 0);
        wgf_model_set_shadow_casting(g.balls[i], false);
    }
    wgf_light_set_intensity(live, 5);
    wgf_light_set_range(live, 4);
    wgf_light_set_specular(live, 0);
    wgf_actor_set_position(live, 0, 1.4f, 0);
    wgf_actor_set_parent(live, g.balls[0]);
    bake();
    wgf_resource_release(tile);
    wgf_resource_release(bulb);
    wgf_resource_release(ball);
    wgf_resource_release(stone);
    wgf_resource_release(plaster);
    wgf_resource_release(white);
}

static void frame(void *user)
{
    const float dt = wgf_loop_get_frame_delta_time();
    char text[160];
    int i;
    (void)user;
    if (wgf_keyboard_is_pressed(WGF_KEY_ESCAPE) && wgf_app_can_quit()) wgf_app_quit();
    if (wgf_keyboard_is_pressed(WGF_KEY_SPACE)) {
        g.baked = !g.baked;
        bake();
    }
    if (wgf_keyboard_is_pressed(WGF_KEY_UP) && g.cell > 0.25f) {
        g.cell *= 0.5f;
        bake();
    }
    if (wgf_keyboard_is_pressed(WGF_KEY_DOWN) && g.cell < 2.0f) {
        g.cell *= 2.0f;
        bake();
    }
    g.time += dt;
    for (i = 0; i < BALLS; i++) { /* through the doors, along the rows and the columns of rooms */
        const float way = sinf(0.35f * g.time + 1.3f * (float)i);
        if (i < DEEP) wgf_actor_set_position(g.balls[i], way * 0.42f * ROOM * ACROSS, 0.45f, ROOM * (float)(i - 1));
        else wgf_actor_set_position(g.balls[i], ROOM * ((float)i - 3.5f), 0.45f, way * 0.42f * ROOM * DEEP);
    }
    wgf_actor_set_position(g.camera, 3 * sinf(0.1f * g.time), 17, 13);
    wgf_actor_look_at(g.camera, 0, 0, 0.8f, 0, 1, 0);
    wgf_layer3d_draw(g.layer);

    snprintf(text, sizeof(text), "SPACE: the %d lamps are %s   UP, DOWN: cells of %.2f", LAMPS,
             g.baked ? "baked" : "live, 8 a model", (double)g.cell);
    wgf_draw_text(0, "libwgf light volume: still lights baked into a grid", 14, 40, 20, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0, text, 14, 70, 14, WGF_COLOR_RAYWHITE);
}

int main(void)
{
    wgf_window_set_size(1280, 720);
    wgf_window_set_title("libwgf: light volume");
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_render_set_clear_color(WGF_COLOR_BLACK);
    wgf_debug_set_fps_visible(true);
    wgf_app_run(init, NULL, frame, NULL, NULL);
}
