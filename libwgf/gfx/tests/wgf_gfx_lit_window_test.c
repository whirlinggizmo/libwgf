#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <GL/gl.h>

#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_camera3d.h"
#include "wgf_environment.h"
#include "wgf_gfx_enable_priv.h"
#include "wgf_color.h"
#include "wgf_core_priv.h"
#include "wgf_decal3d.h"
#include "wgf_image.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_shader.h"
#include "wgf_time.h"
#include "wgf_window.h"

/* A custom shader's wgf_lit and wgf_normal_mapped in a window (tools/run_in_xvfb.py, OpenGL on a virtual
 * display): a sphere, a box, and a floor drawn with a built-in PBR material, and again with a shader of those two
 * calls (libwgf/gfx/tests/shaders/lit.glsl), are the same picture, by each kind of light, with a normal map, with
 * shadows and a shadow's tint, with a light without a highlight and one with half of its own, on metal, and by an
 * environment. */

#define SIZE 256

static int failures, frames;
static wgf_actor_t layer, models[3], sun, lamp, spot;
static wgf_material_t built_in, custom;
static wgf_texture_t bumps, flat;
static wgf_environment_t sky;
static wgf_actor_t stain, over; /* decals */
static unsigned char wanted[SIZE * SIZE * 4], got[SIZE * SIZE * 4];

static void draw(wgf_material_t material, unsigned char *pixels)
{
    int i;
    for (i = 0; i < 3; i++) wgf_model_set_material(models[i], 0, material);
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    wgf_gfx_priv_end_frame();
    glReadPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

static void compare(const char *what)
{
    int i, wrong = 0, most = 0, bright = 0;
    draw(built_in, wanted);
    draw(custom, got);
    for (i = 0; i < SIZE * SIZE * 4; i++) {
        const int off = i % 4 == 3 ? 0 : abs(wanted[i] - got[i]);
        wrong += off > 2;
        most = off > most ? off : most;
        bright += i % 4 != 3 && wanted[i] > 60;
    }
    if (wrong <= 20 && bright > 2000) return; /* a few at an edge, where a derivative differs */
    printf("FAIL: %s: %d channels differ, by %d at most; %d are bright\n", what, wrong, most, bright);
    failures++;
}

/* A frame drawn again as it was sends each draw's own block alone, where its record is: its lights, its
 * shadows, and its material are its shader's already. A custom shader's are sent once a frame, for the frame's
 * time. One value changed is sent. */
static void still(const char *what, wgf_material_t material)
{
    unsigned again, changed;
    draw(material, wanted);
    draw(material, got);
    again = sg_query_stats().prev_frame.gl.num_uniform;
    if (memcmp(wanted, got, sizeof(got)) != 0 || again == 0 || again > (unsigned)wgf_render_get_draw_calls() + 1) {
        printf("FAIL: %s drawn again: %u blocks sent by %d draws, or another picture\n", what, again,
               wgf_render_get_draw_calls());
        failures++;
    }
    wgf_light_set_intensity(sun, 3);
    draw(material, got);
    changed = sg_query_stats().prev_frame.gl.num_uniform;
    if (memcmp(wanted, got, sizeof(got)) == 0 || changed < again) {
        printf("FAIL: %s with a brighter sun: %u blocks sent, %u before it\n", what, changed, again);
        failures++;
    }
    wgf_light_set_intensity(sun, 2);
    draw(material, got);
    if (memcmp(wanted, got, sizeof(got)) != 0) {
        printf("FAIL: %s with the sun as it was: another picture\n", what);
        failures++;
    }
}

static void surface(float r, float g, float b, float metallic, float roughness, wgf_texture_t normals)
{
    wgf_material_set_vec4(built_in, "base_color", r, g, b, 1);
    wgf_material_set_float(built_in, "metallic", metallic);
    wgf_material_set_float(built_in, "roughness", roughness);
    wgf_material_set_texture(built_in, "normal_texture", normals);
    wgf_material_set_vec3(custom, "albedo", r, g, b);
    wgf_material_set_float(custom, "metallic", metallic);
    wgf_material_set_float(custom, "roughness", roughness);
    wgf_material_set_texture(custom, "normal_tex", normals);
}

static void on_frame(void *user)
{
    (void)user;
    if (++frames < 2 || wgf_resource_get_status(custom) == WGF_RESOURCE_STATUS_PENDING ||
        wgf_resource_get_status(sky) == WGF_RESOURCE_STATUS_PENDING) {
        if (wgf_time_get_seconds() < 60.0) return; /* not by frames: a virtual display runs thousands a second */
        failures++;
        printf("FAIL: the shader and the environment load\n");
    }
    wgf_actor_set_visible(lamp, false);
    wgf_actor_set_visible(spot, false);
    surface(0.7f, 0.4f, 0.2f, 0, 0.5f, flat);
    compare("a sun");
    surface(0.7f, 0.4f, 0.2f, 0, 0.5f, bumps);
    compare("a normal map");
    wgf_light_set_shadow_casting(sun, true);
    compare("a sun's shadows");
    wgf_light_set_shadow_color(sun, wgf_color_make(40, 60, 160, 255));
    compare("a tinted shadow");
    wgf_actor_set_visible(lamp, true);
    wgf_actor_set_visible(spot, true);
    compare("a lamp and a spot too");
    wgf_light_set_shadow_casting(lamp, true);
    wgf_light_set_shadow_casting(spot, true);
    compare("each casting");
    wgf_light_set_specular(sun, 0);
    wgf_light_set_specular(lamp, 0.5f);
    compare("one without a highlight, one with half");
    surface(0.9f, 0.6f, 0.3f, 1, 0.3f, bumps);
    compare("metal");
    surface(0.9f, 0.9f, 0.9f, 0.4f, 0.0f, flat);
    compare("mirror smooth");
    wgf_layer3d_set_environment(layer, sky, 0.7f, 0.5f);
    compare("an environment on something smooth");
    surface(0.7f, 0.4f, 0.2f, 0.2f, 0.6f, bumps);
    compare("and on something rough");
    wgf_actor_set_visible(stain, true); /* wet, bumpy, and shining, over the ball, the box, and the floor */
    compare("a decal");
    wgf_actor_set_visible(over, true);
    compare("and one over it");
    wgf_actor_set_visible(stain, false); /* the sun alone, so that the three models' lights are the same */
    wgf_actor_set_visible(over, false);
    wgf_actor_set_visible(lamp, false);
    wgf_actor_set_visible(spot, false);
    still("a built-in material", built_in);
    still("a custom shader", custom);
    exit(failures == 0 ? 0 : 1);
}

static wgf_actor_t add_light(wgf_light_type_t type, float x, float y, float z, float intensity)
{
    const wgf_actor_t light = wgf_light_create(type);
    wgf_actor_set_position(light, x, y, z);
    wgf_actor_look_at(light, 0, 0, 0, 0, 1, 0);
    wgf_light_set_intensity(light, intensity);
    if (type != WGF_LIGHT_TYPE_DIRECTIONAL) wgf_light_set_range(light, 12);
    wgf_actor_set_parent(light, layer);
    return light;
}

static void on_init(void *user)
{
    wgf_mesh_t meshes[3];
    wgf_shader_t shader;
    wgf_image_t image;
    wgf_actor_t camera;
    int x, y, i, waits = 0;
    (void)user;
    wgf_asset_set_host(WGF_TEST_ASSETS);
    sky = wgf_environment_create("environments/studio_small_09_1k.hdr");
    while (wgf_resource_get_status(sky) == WGF_RESOURCE_STATUS_PENDING && waits++ < 100000) wgf_core_priv_update();
    wgf_asset_set_host(WGF_TEST_FILES); /* the other files, once the first is read */
    shader = wgf_shader_create("shaders/lit.wgfshader");
    custom = wgf_material_create_custom(shader);
    built_in = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_resource_release(shader);
    image = wgf_image_create_color(16, 16, wgf_color_make(128, 128, 255, 255));
    flat = wgf_texture_create_from_image(image);
    for (y = 0; y < 16; y++) { /* slopes that differ across and up, so neither may be turned over */
        for (x = 0; x < 16; x++) {
            wgf_image_set_pixel(image, x, y, wgf_color_make(x < 8 ? 190 : 100, y < 8 ? 200 : 128, 220, 255));
        }
    }
    bumps = wgf_texture_create_from_image(image);
    wgf_resource_release(image);
    layer = wgf_layer3d_create();
    camera = wgf_camera3d_create();
    wgf_actor_set_position(camera, 2.5f, 3, 5);
    wgf_actor_look_at(camera, 0, 0.4f, 0, 0, 1, 0);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    wgf_layer3d_set_ambient(layer, wgf_color_make(80, 100, 140, 255), 0.4f);
    meshes[0] = wgf_mesh_create_sphere(0.9f, 24, 32);
    meshes[1] = wgf_mesh_create_cube(1, 1, 1);
    meshes[2] = wgf_mesh_create_plane(8, 8, 0);
    for (i = 0; i < 3; i++) {
        models[i] = wgf_model_create(meshes[i]);
        wgf_resource_release(meshes[i]);
        wgf_actor_set_parent(models[i], layer);
    }
    wgf_actor_set_position(models[0], -1, 0.9f, 0);
    wgf_actor_set_position(models[1], 1.2f, 0.5f, 0.3f);
    wgf_actor_set_rotation(models[1], 0, 0.6f, 0);
    stain = wgf_decal3d_create(bumps);
    wgf_decal3d_set_size(stain, 4, 3, 3);
    wgf_decal3d_set_normal_texture(stain, bumps);
    wgf_decal3d_set_roughness(stain, 0.2f);
    wgf_decal3d_set_emissive(stain, wgf_color_make(60, 200, 90, 255), 0.4f);
    wgf_decal3d_set_tint(stain, wgf_color_make(200, 120, 160, 200));
    wgf_actor_set_rotation(stain, 0.2f, 0.5f, 0.1f);
    wgf_actor_set_parent(stain, layer);
    wgf_actor_set_visible(stain, false);
    over = wgf_decal3d_create(0);
    wgf_decal3d_set_tint(over, wgf_color_make(20, 40, 220, 150));
    wgf_actor_set_position(over, 0.4f, 0.3f, 0.6f);
    wgf_actor_set_scale(over, 1.5f, 2, 1.5f);
    wgf_actor_set_parent(over, layer);
    wgf_actor_set_visible(over, false);
    sun = add_light(WGF_LIGHT_TYPE_DIRECTIONAL, 3, 6, 2, 2);
    lamp = add_light(WGF_LIGHT_TYPE_POINT, -2.5f, 2.5f, 2, 9);
    spot = add_light(WGF_LIGHT_TYPE_SPOT, 3, 4, 3, 20);
}

int main(void)
{
    wgf_window_set_size(SIZE, SIZE);
    wgf_render_set_clear_color(WGF_COLOR_BLACK);
    wgf_app_enable_shadows();
    wgf_app_enable_environments();
    wgf_gfx_priv_enable_decals();
    wgf_app_run(on_init, NULL, on_frame, NULL, NULL);
    return 0;
}
