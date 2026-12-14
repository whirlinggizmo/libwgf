#include <math.h>
#include <stdbool.h>
#include <stddef.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_debug.h"
#include "wgf_draw.h"
#include "wgf_keyboard.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_time.h"
#include "wgf_window.h"

/* Two 3D layers in one frame: a world, and a held weapon over it, each its own layer with its
 * own camera and light. The weapon's layer clears the depth before it draws
 * (wgf_layer3d_set_depth_cleared), so it draws over the world even as the camera walks up to a
 * wall closer than the weapon reaches; with the clear off (Space), the barrel sinks into the
 * wall. A crosshair is drawn last, in 2D. Escape quits where quitting means anything.
 *
 * libwgt's gfx-layers, its scenes libwgf's layers. */

static wgf_actor_t world, weapon, world_camera;
static bool cleared = true;

/* A lit model of `mesh` on `layer`, at (x, y, z), in `color`. */
static wgf_actor_t place(wgf_actor_t layer, wgf_mesh_t mesh, float x, float y, float z, wgf_color_t color)
{
    const wgf_actor_t model = wgf_model_create(mesh);
    const wgf_material_t material = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_color(material, "base_color", color);
    wgf_material_set_float(material, "roughness", 0.7f);
    wgf_model_set_material(model, -1, material);
    wgf_resource_release(material);
    wgf_resource_release(mesh);
    wgf_actor_set_position(model, x, y, z);
    wgf_actor_set_parent(model, layer);
    return model;
}

/* A layer with a camera, a sun, and some ambient light. */
static wgf_actor_t lit_layer(wgf_actor_t *camera)
{
    const wgf_actor_t layer = wgf_layer3d_create(), sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    *camera = wgf_camera3d_create();
    wgf_actor_set_parent(*camera, layer);
    wgf_layer3d_set_camera(layer, *camera);
    wgf_actor_look_at(sun, -0.4f, -1.0f, -0.6f, 0, 1, 0);
    wgf_light_set_intensity(sun, 2.5f);
    wgf_actor_set_parent(sun, layer);
    wgf_layer3d_set_ambient(layer, WGF_COLOR_WHITE, 0.35f);
    return layer;
}

static void init(void *user)
{
    wgf_actor_t weapon_camera, barrel;
    (void)user;
    wgf_render_set_clear_color(wgf_color_make(120, 160, 210, 255));

    world = lit_layer(&world_camera);
    place(world, wgf_mesh_create_plane(40, 40, 0), 0, 0, 0, wgf_color_make(90, 110, 80, 255));
    place(world, wgf_mesh_create_cube(8, 4, 0.5f), 0, 2, -6, wgf_color_make(170, 150, 130, 255)); /* the wall ahead */
    place(world, wgf_mesh_create_cube(1, 3, 1), -3, 1.5f, -3, wgf_color_make(150, 90, 70, 255));
    place(world, wgf_mesh_create_sphere(0.8f, 16, 32), 3, 0.8f, -2, wgf_color_make(70, 90, 160, 255));

    /* the weapon, in front of its own still camera: down and to the right */
    weapon = lit_layer(&weapon_camera);
    place(weapon, wgf_mesh_create_cube(0.12f, 0.15f, 0.5f), 0.3f, -0.26f, -1.0f, wgf_color_make(120, 122, 132, 255));
    barrel = place(weapon, wgf_mesh_create_cylinder(0.035f, 0.6f, 24), 0.3f, -0.21f, -1.45f,
                   wgf_color_make(200, 180, 90, 255));
    wgf_actor_set_rotation(barrel, 3.14159265f / 2.0f, 0, 0); /* lying along the view */
    wgf_layer3d_set_depth_cleared(weapon, cleared);
}

static void frame(void *user)
{
    const float t = (float)wgf_time_get_seconds();
    const float w = (float)wgf_render_get_width() / wgf_render_get_dpi_scale();
    const float h = (float)wgf_render_get_height() / wgf_render_get_dpi_scale();
    (void)user;

    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
    if (wgf_keyboard_is_pressed(WGF_KEY_SPACE)) {
        cleared = !cleared;
        wgf_layer3d_set_depth_cleared(weapon, cleared);
    }

    /* walk up to the wall, closer than the weapon reaches, and back */
    wgf_actor_set_position(world_camera, 0.0f, 1.6f, -5.6f + 4.5f * (0.5f + 0.5f * cosf(t * 0.6f + 1.2f)));
    wgf_actor_look_at(world_camera, 0.0f, 1.6f, -10.0f, 0, 1, 0);

    wgf_layer3d_draw(world);
    wgf_layer3d_draw(weapon); /* over the world when its depth is cleared */

    wgf_draw_line(w * 0.5f - 8.0f, h * 0.5f, w * 0.5f + 8.0f, h * 0.5f, 1.0f, WGF_COLOR_WHITE);
    wgf_draw_line(w * 0.5f, h * 0.5f - 8.0f, w * 0.5f, h * 0.5f + 8.0f, 1.0f, WGF_COLOR_WHITE);
    wgf_draw_text(0, "libwgf layers: a weapon layer over the world", 12, 36, 20, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0,
                  cleared ? "its depth cleared first: always on top  [Space]"
                          : "no depth clear: it sinks into the wall  [Space]",
                  12, 64, 16, WGF_COLOR_RAYWHITE);
}

int main(void)
{
    wgf_window_set_title("libwgf layers");
    wgf_window_set_size(900, 600);
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_debug_set_fps_visible(true);
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
