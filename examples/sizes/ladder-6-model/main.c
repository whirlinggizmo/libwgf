#include <stddef.h>

#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_camera3d.h"
#include "wgf_layer2d.h"
#include "wgf_color.h"
#include "wgf_draw.h"
#include "wgf_component.h"
#include "wgf_light.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_motion.h"
#include "wgf_actor.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_shape2d.h"
#include "wgf_sprite.h"
#include "wgf_layer3d.h"
#include "wgf_texture.h"
#include "wgf_ui.h"
#include "wgf_window.h"

/* The feature cost ladder's step 6 (tools/measure_sizes.py, docs/benchmarks.md): the
 * skeleton (examples/c/app-skeleton) and, each adding one thing to the one before,
 *   1. text: one line drawn in the built-in font (fontstash, stb_truetype, the font).
 *   2. textures: one image loaded and drawn (the texture loader, stb_image).
 *   3. 2D sprites: the image as a sprite actor on a 2D layer (actors, 2D layers, sprites).
 *   4. ecs: a shape with motion on the layer2d (its store, the systems).
 *   5. ui: a panel with a label and a button (Clay, the widgets).
 *   6. 3D model: a lit glTF model on a layer behind it all (the layer, its shader,
 *      lights, meshes, materials, and the glTF loader, cgltf).
 * Each step's size less the one before is what its feature costs on its own. Nothing to
 * look at for its own sake: it is measured, not shown. */

static wgf_texture_t tiles;
static wgf_actor_t world;
static wgf_actor_t layer;

static void init(void *user)
{
    (void)user;
    wgf_render_set_clear_color(WGF_COLOR_RAYWHITE);
    wgf_asset_set_host("../assets");
    tiles = wgf_texture_create("textures/tiles.png");
    layer = wgf_layer3d_create();
    {
        const wgf_actor_t camera = wgf_camera3d_create();
        const wgf_mesh_t car = wgf_mesh_create("models/toy_car.glb");
        const wgf_actor_t model = wgf_model_create(car);
        const wgf_actor_t sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
        wgf_resource_release(car);
        wgf_actor_set_position(camera, 2, 2, 4);
        wgf_actor_look_at(camera, 0, 0, 0, 0, 1, 0);
        wgf_layer3d_set_camera(layer, camera);
        wgf_actor_set_rotation(sun, -0.8f, 0.4f, 0);
        wgf_actor_set_parent(sun, layer);
        wgf_actor_set_parent(model, layer);
    }
    world = wgf_layer2d_create();
    {
        const wgf_actor_t sprite = wgf_sprite_create(tiles);
        wgf_actor_set_position(sprite, 400, 300, 0);
        wgf_actor_set_parent(sprite, world);
    }
    {
        const wgf_actor_t ship = wgf_shape2d_create();
        wgf_actor_set_parent(ship, world);
        wgf_actor_set_position(ship, 200, 300, 0);
        wgf_shape2d_set_circle(ship, 30);
        wgf_actor_add_component(ship, WGF_COMPONENT_MOTION);
        wgf_motion_set_spin(ship, 0, 0, 1);
    }
}

static void frame(void *user)
{
    (void)user;
    wgf_layer3d_draw(layer);
    wgf_draw_text(0, "libwgf", 40, 40, 32, WGF_COLOR_DARKGRAY);
    wgf_draw_texture(tiles, 40, 100, 128, 128, WGF_COLOR_WHITE);
    wgf_layer2d_draw(world);
    if (wgf_ui_begin()) {
        wgf_ui_begin_panel("panel");
        wgf_ui_label("libwgf", 0);
        wgf_ui_button("button", "Button");
        wgf_ui_end_panel();
        wgf_ui_end();
    }
}

int main(void)
{
    wgf_window_set_title("ladder-6-model");
    wgf_window_set_size(800, 600);
    wgf_app_enable_gltf();
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
