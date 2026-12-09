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
#include "wgf_environment.h"
#include "wgf_keyboard.h"
#include "wgf_light.h"
#include "wgf_loop.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_resource.h"
#include "wgf_render.h"
#include "wgf_shader.h"
#include "wgf_shape3d.h"
#include "wgf_layer3d.h"
#include "wgf_texture.h"
#include "wgf_window.h"

/* Materials drawn by shaders of your own (wgf_shader.h).
 *
 *   - left: toon shading (lights in flat bands, a rim light) on a walking character's body
 *   - middle: a sphere dissolving and coming back through a noise texture, with a
 *     glowing edge (time, a texture, discard)
 *   - right: a sphere of water rippling in waves (a vertex hook moves the surface)
 *     reflecting the layer's environment
 *
 * The shaders are the .glsl files in examples/shaders, packed for every graphics
 * backend by wgf-pack-shader into the .wgfshader files in examples/assets/shaders
 * (tools/gen_shaders.py). Each loads as any file does, and its material is created at
 * once: the values set on it are retained until the shader has loaded. A sun, a point light
 * circling in front, and an environment (a sunset, lighting only) light the layer.
 *
 *   1 / 2    the sun / the point light on and off
 *   Esc      quit, where quitting means anything
 *
 * libwgt's gfx-shaders (wgrender's shaders), but for its logo, outlined and flashing by its
 * sprite effects shader in the world and in the screen's corner: that shader reads the
 * sprite's own texture, which libwgf doesn't pass a custom shader, and a 2D layer's sprite
 * doesn't use a material (milestone 2.5). The rest is libwgt's. */

#define CHARACTER_PATH "models/woman_casual/woman_casual.glb"
#define CHARACTER_BODY_SLOT 1
#define NOISE_PATH "textures/noise.png"
#define ENVIRONMENT_PATH "environments/venice_sunset_1k.hdr"
#define FLOOR_Y -0.3f
#define SPHERE_Y (FLOOR_Y + 0.5f) /* spheres 1 m across, resting on the floor */

static struct {
    wgf_actor_t layer, camera;
    wgf_actor_t character, dissolving, rippling; /* models */
    wgf_actor_t sun, lamp, lamp_marker;
    wgf_material_t toon; /* the character's body's, once its file's tree is built */
    wgf_environment_t environment; /* retained while it is prepared */
    float load_budget;             /* the default, restored once it is */
    bool sun_on, lamp_on;
    float time;
} g = {.sun_on = true, .lamp_on = true};

/* A material drawn by the shader in examples/assets/shaders/<name>.wgfshader. */
static wgf_material_t custom(const char *path)
{
    const wgf_shader_t shader = wgf_shader_create(path);
    const wgf_material_t material = wgf_material_create_custom(shader);
    wgf_resource_release(shader); /* the material retains its own reference */
    return material;
}

/* `material` in slot `slot` of every model under `actor`: a file's models are its tree's
 * actors, each with its own slots, which accept the file's materials by number. */
static void set_slot_below(wgf_actor_t actor, int slot, wgf_material_t material)
{
    int i;
    for (i = 0; i < wgf_actor_get_child_count(actor); i++) {
        const wgf_actor_t child = wgf_actor_get_child(actor, i);
        if (wgf_actor_get_kind(child) == WGF_ACTOR_KIND_MODEL) wgf_model_set_material(child, slot, material);
        set_slot_below(child, slot, material);
    }
}

/* A model of `mesh` at (x, y, z), on the layer. */
static wgf_actor_t place(wgf_mesh_t mesh, float x, float y, float z)
{
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_resource_release(mesh); /* the model retains it */
    wgf_actor_set_position(model, x, y, z);
    wgf_actor_set_parent(model, g.layer);
    return model;
}

static void init(void *user)
{
    wgf_material_t material;
    (void)user;
    wgf_asset_set_host("../assets"); /* the examples' files: one level above every application */
    wgf_render_set_clear_color(wgf_color_make(20, 22, 28, 255));
    g.layer = wgf_layer3d_create();
    g.camera = wgf_camera3d_create();
    wgf_actor_set_position(g.camera, 0, 1.2f, 5.0f);
    wgf_actor_look_at(g.camera, 0, 0.3f, 0, 0, 1, 0);
    wgf_layer3d_set_camera(g.layer, g.camera);
    wgf_layer3d_set_ambient(g.layer, WGF_COLOR_WHITE, 0.15f);
    g.environment = wgf_environment_create(ENVIRONMENT_PATH);
    wgf_layer3d_set_environment(g.layer, g.environment, 1.0f, 0.0f); /* lighting only: the background stays dark */
    g.load_budget = wgf_resource_get_load_budget();
    wgf_resource_set_load_budget(50.0f); /* more of each frame while the environment is prepared */

    g.sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    wgf_light_set_color(g.sun, wgf_color_make(255, 244, 228, 255));
    wgf_light_set_intensity(g.sun, 1.5f); /* soft: the point light and the environment show too */
    wgf_actor_look_at(g.sun, -0.4f, -0.7f, -0.6f, 0, 1, 0); /* from the origin, shining that way */
    wgf_actor_set_parent(g.sun, g.layer);

    g.lamp = wgf_light_create(WGF_LIGHT_TYPE_POINT);
    wgf_light_set_color(g.lamp, wgf_color_make(120, 190, 255, 255));
    wgf_light_set_intensity(g.lamp, 9.0f); /* falls off with distance squared: ~2.3 at 2 m */
    wgf_light_set_range(g.lamp, 8.0f);
    wgf_actor_set_parent(g.lamp, g.layer);
    g.lamp_marker = wgf_shape3d_create();
    wgf_shape3d_set_sphere(g.lamp_marker, 0.05f);
    wgf_shape3d_set_color(g.lamp_marker, WGF_COLOR_SKYBLUE);
    wgf_actor_set_parent(g.lamp_marker, g.lamp);

    /* a floor, so the models stand somewhere */
    material = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_vec4(material, "base_color", 0.04f, 0.04f, 0.045f, 1.0f); /* dark: the lights show on it */
    wgf_material_set_float(material, "metallic", 0.0f);
    wgf_material_set_float(material, "roughness", 0.8f);
    wgf_model_set_material(place(wgf_mesh_create_plane(6.0f, 6.0f, 0), 0, FLOOR_Y, 0), -1, material);
    wgf_resource_release(material); /* the model retains its own reference */

    /* toon shading on the character's body */
    g.character = place(wgf_mesh_create(CHARACTER_PATH), -1.9f, FLOOR_Y, 0);
    wgf_actor_set_rotation(g.character, 0, 0.4f, 0);
    wgf_actor_set_scale(g.character, 0.5f, 0.5f, 0.5f); /* feet at its origin */
    wgf_model_play_animation(g.character, 3, 0.0f); /* plays once the file is there */
    material = custom("shaders/toon.wgfshader");
    wgf_material_set_color(material, "color", wgf_color_make(255, 196, 120, 255));
    wgf_material_set_float(material, "bands", 3.0f);
    wgf_material_set_float(material, "rim", 0.35f);
    g.toon = material; /* assigned to the body once the file has loaded and its tree is built */

    /* dissolving through a noise texture */
    g.dissolving = place(wgf_mesh_create_sphere(0.5f, 32, 64), 0.0f, SPHERE_Y, 0);
    material = custom("shaders/dissolve.wgfshader");
    wgf_material_set_vec4(material, "color", 0.55f, 0.6f, 0.7f, 1.0f); /* linear */
    wgf_material_set_vec3(material, "edge_color", 4.0f, 1.2f, 0.2f);
    wgf_material_set_float(material, "speed", 0.15f);
    wgf_material_set_double_sided(material, true); /* the inside shows through the holes */
    {
        const wgf_texture_t noise = wgf_texture_create(NOISE_PATH); /* white until it loads */
        wgf_material_set_texture(material, "noise_tex", noise);
        wgf_resource_release(noise); /* the material retains its own reference */
    }
    wgf_model_set_material(g.dissolving, 0, material);
    wgf_resource_release(material);

    /* water, finely divided so its waves are smooth */
    g.rippling = place(wgf_mesh_create_sphere(0.5f, 96, 192), 1.9f, SPHERE_Y, 0);
    material = custom("shaders/wave.wgfshader");
    wgf_material_set_float(material, "amplitude", 0.03f);
    wgf_material_set_float(material, "frequency", 2.5f);
    wgf_material_set_float(material, "wave_speed", 3.0f);
    wgf_material_set_vec4(material, "low_color", 0.0f, 0.03f, 0.1f, 1.0f); /* deep water */
    wgf_material_set_vec4(material, "high_color", 0.05f, 0.3f, 0.35f, 1.0f);
    wgf_material_set_float(material, "roughness", 0.05f);
    wgf_material_set_float(material, "reflectivity", 0.35f); /* real water is 0.02: more, so it shows */
    wgf_model_set_material(g.rippling, 0, material);
    wgf_resource_release(material);
}

static void frame(void *user)
{
    const float dt = wgf_loop_get_frame_delta_time();
    float lx, ly, lz;
    (void)user;

    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
    if (wgf_keyboard_is_pressed(WGF_KEY_1)) wgf_actor_set_enabled(g.sun, g.sun_on = !g.sun_on);
    if (wgf_keyboard_is_pressed(WGF_KEY_2)) wgf_actor_set_enabled(g.lamp, g.lamp_on = !g.lamp_on);

    g.time += dt;
    /* circling in front of the models, facing the camera: always in view, and 1.8 m or
       more from them (closer, it would wash them out) */
    lx = cosf(g.time * 0.7f) * 2.2f;
    ly = 0.8f + sinf(g.time * 0.7f) * 1.0f;
    lz = 1.8f;
    wgf_actor_set_position(g.lamp, lx, ly, lz);
    wgf_actor_set_rotation(g.dissolving, 0, g.time * 0.4f, 0);
    if (g.environment != 0 && wgf_resource_get_status(g.environment) != WGF_RESOURCE_STATUS_PENDING) {
        wgf_resource_set_load_budget(g.load_budget);
        wgf_resource_release(g.environment); /* the layer retains its own reference */
        g.environment = 0;
    }
    if (g.toon != 0 && wgf_actor_get_child_count(g.character) > 0) {
        set_slot_below(g.character, CHARACTER_BODY_SLOT, g.toon);
        wgf_resource_release(g.toon); /* its models retain their own references */
        g.toon = 0;
    }

    wgf_layer3d_draw(g.layer);
    wgf_draw_text(0, "libwgf custom shaders: toon, dissolve, water", 12, 36, 20, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0, wgf_app_can_quit() ? "1 sun, 2 point light, Esc quit" : "1 sun, 2 point light", 12, 64, 16,
                  WGF_COLOR_LIGHTGRAY);
}

int main(void)
{
    wgf_window_set_title("libwgf shaders");
    wgf_window_set_size(960, 540);
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_debug_show_fps(0, 12, 10, 16.0f, wgf_color_make(0, 255, 0, 255));
    wgf_app_enable_environments();
    wgf_app_enable_gltf();
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
