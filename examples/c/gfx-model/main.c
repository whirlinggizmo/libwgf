#include <math.h>
#include <stdbool.h>
#include <stddef.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_debug.h"
#include "wgf_draw.h"
#include "wgf_fly.h"
#include "wgf_keyboard.h"
#include "wgf_light.h"
#include "wgf_loop.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_layer3d.h"
#include "wgf_window.h"

/* A glTF file on a lit layer, under a circling camera: a model of it is created at once, and
 * the file's nodes appear under it once it has loaded (tools/gen_model.py's toy car: a body,
 * a see-through cabin, four wheels, emissive headlights, and a spot light at each). Its parts
 * are found by name, as any actor is: the wheels turn, and H switches the headlights' lights.
 * O stops the camera, and C flies it instead (wgf_fly.h): free (the mouse looks, WASD or the
 * arrows move, Space and Left Control rise and fall), then first person (on the ground, at
 * eye height), then circling again. Escape lands a flying camera, and otherwise quits where
 * quitting means anything.
 *
 * libwgt's model example, on a model of libwgf's own: libwgt's is a skinned character,
 * playing its animation, which is gfx-skinning's here. */

#define MODEL_PATH "models/toy_car.glb"

static const char *const wheel_names[4] = {"toy_car/body/wheel_fl", "toy_car/body/wheel_fr", "toy_car/body/wheel_rl",
                                            "toy_car/body/wheel_rr"};

static struct {
    wgf_actor_t layer, camera, car;
    bool orbit, lights;
    float angle, roll;
    wgf_fly_mode_t fly; /* NONE: circling */
} g = {.orbit = true, .lights = true};

/* The camera circling, flown free, or walked in first person, in that order. */
static void next_camera(void)
{
    g.fly = g.fly == WGF_FLY_MODE_NONE ? WGF_FLY_MODE_FREE
            : g.fly == WGF_FLY_MODE_FREE ? WGF_FLY_MODE_FIRST_PERSON
                                         : WGF_FLY_MODE_NONE;
    if (g.fly == WGF_FLY_MODE_FIRST_PERSON) { /* down to eye height, looking level */
        const wgf_vec3_t at = wgf_actor_get_position(g.camera);
        wgf_actor_set_position(g.camera, at.x, 1.2f, at.z);
        wgf_fly_set_look(g.camera, wgf_fly_get_look(g.camera).x, 0.0f);
    }
    wgf_fly_set_mode(g.camera, g.fly);
}

static void init(void *user)
{
    wgf_mesh_t mesh;
    wgf_actor_t sun, floor;
    wgf_material_t ground;
    (void)user;
    wgf_asset_set_host("../assets");
    wgf_render_set_clear_color(wgf_color_make(20, 22, 28, 255));

    g.camera = wgf_camera3d_create();
    g.layer = wgf_layer3d_create();
    wgf_layer3d_set_camera(g.layer, g.camera);
    wgf_layer3d_set_ambient(g.layer, WGF_COLOR_WHITE, 0.2f);
    sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    wgf_actor_look_at(sun, -0.5f, -1.0f, -0.4f, 0, 1, 0); /* from the origin, shining that way */
    wgf_light_set_intensity(sun, 2.0f);
    wgf_actor_set_parent(sun, g.layer);

    mesh = wgf_mesh_create_plane(14.0f, 14.0f, 0);
    floor = wgf_model_create(mesh);
    wgf_resource_release(mesh); /* the model retains its own reference */
    ground = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_vec4(ground, "base_color", 0.12f, 0.12f, 0.13f, 1.0f);
    wgf_material_set_float(ground, "roughness", 0.9f);
    wgf_model_set_material(floor, -1, ground);
    wgf_resource_release(ground);
    wgf_actor_set_parent(floor, g.layer);

    mesh = wgf_mesh_create(MODEL_PATH); /* loading: its model doesn't draw anything until it is READY */
    g.car = wgf_model_create(mesh);
    wgf_resource_release(mesh);
    wgf_actor_set_parent(g.car, g.layer);
}

static void frame(void *user)
{
    const float dt = wgf_loop_get_frame_delta_time();
    /* loaded: its mesh READY, and with that its nodes created and its animations there */
    const bool loaded = wgf_resource_get_status(wgf_model_get_mesh(g.car)) == WGF_RESOURCE_STATUS_READY;
    int i;
    (void)user;
    if (wgf_keyboard_is_pressed(WGF_KEY_ESCAPE) && g.fly != WGF_FLY_MODE_NONE) {
        wgf_fly_set_mode(g.camera, g.fly = WGF_FLY_MODE_NONE); /* landed: circling again */
    } else if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) {
        wgf_app_quit();
    }
    if (wgf_keyboard_is_pressed(WGF_KEY_C)) next_camera();
    if (wgf_keyboard_is_pressed(WGF_KEY_O)) g.orbit = !g.orbit;
    if (loaded && wgf_keyboard_is_pressed(WGF_KEY_H)) {
        g.lights = !g.lights;
        wgf_actor_set_enabled(wgf_actor_find(g.car, "toy_car/body/headlight_l/headlight_l_beam"), g.lights);
        wgf_actor_set_enabled(wgf_actor_find(g.car, "toy_car/body/headlight_r/headlight_r_beam"), g.lights);
    }
    if (g.fly == WGF_FLY_MODE_NONE) { /* flying, wgf_fly moves it before the frame */
        if (g.orbit) g.angle += dt * 0.25f;
        wgf_actor_set_position(g.camera, 7.0f * sinf(g.angle), 3.0f, 7.0f * cosf(g.angle));
        wgf_actor_look_at(g.camera, 0, 0.5f, 0, 0, 1, 0);
    }
    g.roll += dt * 3.0f; /* the wheels, found by name */
    for (i = 0; loaded && i < 4; i++) wgf_actor_set_rotation(wgf_actor_find(g.car, wheel_names[i]), g.roll, 0, 0);

    wgf_layer3d_draw(g.layer);
    wgf_draw_text(0, loaded ? "libwgf glTF model: " MODEL_PATH : "libwgf glTF model: loading " MODEL_PATH,
                  12, 36, 20, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0, wgf_app_can_quit() ? "O: the camera   C: fly it   H: the headlights   ESC: quit"
                                        : "O: the camera   C: fly it   H: the headlights",
                  12, 64, 16, WGF_COLOR_LIGHTGRAY);
    if (g.fly != WGF_FLY_MODE_NONE) {
        wgf_draw_text(0, g.fly == WGF_FLY_MODE_FREE ? "free: mouse looks, WASD moves, Space / Ctrl up and down, "
                                                      "ESC lands"
                                                    : "first person: mouse looks, WASD walks, ESC lands",
                      12, 86, 16, WGF_COLOR_GRAY);
    }
}

int main(void)
{
    wgf_window_set_title("libwgf model");
    wgf_window_set_size(1000, 600);
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_window_set_resizable(true);
    wgf_debug_show_fps(0, 12, 10, 16.0f, wgf_color_make(0, 255, 0, 255));
    wgf_app_enable_gltf();
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
