#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <GL/gl.h>

#include "decal/wgf_gfx_decal3d_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_core_fs_priv.h"
#include "wgf_decal3d.h"
#include "wgf_gfx_enable_priv.h"
#include "wgf_image.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_window.h"

/* Decals in a window (tools/run_in_xvfb.py, OpenGL on a virtual display), a floor seen from straight above, 100
 * pixels a unit: one over the whole of a square is as the square with the picture as its texture, the same way up,
 * lit alike, shadowed alike; then half clear, tinted, moved, and turned; one over another; on what its mask says;
 * faded at its box's end and off a wall; its roughness, its bumps, and its light; and none, by the layer's mode and
 * by the model's count. */

#define SIZE 400

static int failures, frames;
static wgf_actor_t layer, camera, square, wall, sun, decal, second, character;
static wgf_texture_t picture, normals;
static wgf_material_t stone, painted;
static unsigned char pixels[SIZE * SIZE * 4], wanted[SIZE * SIZE * 4];

static void expect(int ok, const char *what)
{
    if (ok) return;
    printf("FAIL: %s\n", what);
    failures++;
}

static void draw(void)
{
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    wgf_gfx_priv_end_frame();
    glReadPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

/* The pixel over (x, z). */
static const unsigned char *at(float x, float z)
{
    const int column = (int)((x + 2.0f) * 100.0f), row = SIZE - 1 - (int)((z + 2.0f) * 100.0f);
    return &pixels[(row * SIZE + column) * 4];
}

static bool near_color(const unsigned char *p, int r, int g, int b, int slack)
{
    return abs(p[0] - r) <= slack && abs(p[1] - g) <= slack && abs(p[2] - b) <= slack;
}

/* How many channels within the square, but for its quadrants' edges, aren't as wanted. */
static int differing(int slack)
{
    int row, column, c, count = 0;
    for (row = 105; row < 295; row++) {
        for (column = 105; column < 295; column++) {
            if (abs(row - 200) < 8 || abs(column - 200) < 8) continue;
            for (c = 0; c < 3; c++) {
                const int i = (row * SIZE + column) * 4 + c;
                count += abs(pixels[i] - wanted[i]) > slack;
            }
        }
    }
    return count;
}

static void test_same(void)
{
    wgf_actor_set_visible(decal, false);
    wgf_model_set_material(square, 0, painted);
    draw();
    memcpy(wanted, pixels, sizeof(wanted));
    wgf_model_set_material(square, 0, stone);
    draw();
    expect(differing(3) > 10000, "without it, the plain floor");
    wgf_actor_set_visible(decal, true);
    draw();
    expect(wgf_gfx_priv_decal3d_get_fills() > 1 && wgf_gfx_priv_decal3d_get_count() == 1, "its picture is copied");
    expect(differing(2) == 0, "over all of it, as its texture");
    draw();
    expect(wgf_gfx_priv_decal3d_get_fills() == 0 && differing(2) == 0, "and not copied again");
    wgf_light_set_shadow_casting(sun, true); /* the wall's shadow falls across both */
    draw();
    memcpy(wanted, pixels, sizeof(wanted));
    wgf_actor_set_visible(decal, false);
    wgf_model_set_material(square, 0, painted);
    draw();
    expect(differing(2) == 0, "shadowed as its texture is");
    wgf_light_set_shadow_casting(sun, false);
    wgf_model_set_material(square, 0, stone);
    wgf_actor_set_visible(decal, true);
}

static void test_cover(void)
{
    unsigned char plain[4], full[4], half[4];
    wgf_actor_set_visible(decal, false);
    draw();
    memcpy(plain, at(-0.5f, -0.5f), 4);
    wgf_actor_set_visible(decal, true);
    draw();
    memcpy(full, at(-0.5f, -0.5f), 4);
    expect(full[0] > full[1] + 60 && near_color(at(-1.5f, -0.5f), plain[0], plain[1], plain[2], 1),
           "red at its top left, and nothing past its box");
    wgf_decal3d_set_tint(decal, wgf_color_make(255, 255, 255, 128));
    draw();
    memcpy(half, at(-0.5f, -0.5f), 4);
    expect(half[1] > full[1] + 20 && half[1] < plain[1] - 5, "half as much of it");
    wgf_decal3d_set_tint(decal, wgf_color_make(0, 0, 0, 255));
    draw();
    expect(near_color(at(-0.5f, -0.5f), 0, 0, 0, 40) && near_color(at(0.5f, -0.5f), 0, 0, 0, 40), "tinted black");
    wgf_decal3d_set_tint(decal, WGF_COLOR_WHITE);
    wgf_actor_set_rotation(decal, 0, 3.14159265f, 0);
    draw();
    expect(near_color(at(0.5f, 0.5f), full[0], full[1], full[2], 2), "turned half around: red at the bottom right");
    wgf_actor_set_rotation(decal, 0, 0, 0);
    wgf_decal3d_set_size(decal, 1, 1, 1);
    wgf_actor_set_position(decal, 0.5f, 0, 0.5f);
    draw();
    expect(near_color(at(0.25f, 0.25f), full[0], full[1], full[2], 3) &&
               near_color(at(-0.5f, -0.5f), plain[0], plain[1], plain[2], 1), "smaller, and moved");
    wgf_actor_set_scale(decal, 2, 1, 2);
    wgf_actor_set_position(decal, 0, 0, 0);
    draw();
    expect(near_color(at(-0.5f, -0.5f), full[0], full[1], full[2], 2), "scaled by its actor");
    wgf_actor_set_scale(decal, 1, 1, 1);
    wgf_decal3d_set_size(decal, 2, 1, 2);
}

static void test_order_and_masks(void)
{
    unsigned char below[4], plain[4];
    wgf_actor_set_visible(decal, false);
    draw();
    memcpy(plain, at(-0.5f, -0.5f), 4);
    wgf_actor_set_visible(decal, true);
    draw();
    memcpy(below, at(-0.5f, -0.5f), 4);
    wgf_actor_set_visible(second, true); /* plain black, over the left half */
    draw();
    expect(near_color(at(-0.5f, -0.5f), 0, 0, 0, 40) && !near_color(at(0.5f, -0.5f), 0, 0, 0, 40), "the later on top");
    wgf_model_set_max_decals(square, 1);
    draw();
    expect(near_color(at(-0.5f, -0.5f), 0, 0, 0, 40) && near_color(at(0.5f, -0.5f), plain[0], plain[1], plain[2], 1),
           "one at most: the later alone");
    wgf_model_set_max_decals(square, 0);
    draw();
    expect(near_color(at(-0.5f, -0.5f), plain[0], plain[1], plain[2], 1), "none at most: none");
    wgf_model_set_max_decals(square, 8);
    wgf_decal3d_set_decal_mask(second, ~1);
    draw();
    expect(near_color(at(-0.5f, -0.5f), below[0], below[1], below[2], 1), "not on a layer its mask leaves out");
    wgf_model_set_decal_layer(square, 3);
    draw();
    expect(near_color(at(-0.5f, -0.5f), 0, 0, 0, 40), "on one of the model's two");
    wgf_model_set_decal_layer(square, 1);
    wgf_decal3d_set_decal_mask(second, -1);
    wgf_actor_set_visible(second, false);
    wgf_layer3d_set_decal_mode(layer, WGF_DECAL_MODE_NONE);
    draw();
    expect(near_color(at(-0.5f, -0.5f), plain[0], plain[1], plain[2], 1), "a layer without any");
    wgf_layer3d_set_decal_mode(layer, WGF_DECAL_MODE_FULL);
    wgf_actor_set_position(decal, 0, 0.47f, 0); /* the floor near its box's bottom */
    draw();
    expect(at(-0.5f, -0.5f)[1] > below[1] + 10, "faded near its box's end");
    wgf_actor_set_position(decal, 0, 0.6f, 0);
    draw();
    expect(near_color(at(-0.5f, -0.5f), plain[0], plain[1], plain[2], 1), "and past it, nothing");
    wgf_actor_set_position(decal, 0, 0, 0);
}

static void test_surface(void)
{
    int bright, dull, bumpy = 0, i;
    unsigned char plain[4];
    wgf_decal3d_set_texture(decal, 0); /* plain white, so the light is what differs */
    wgf_actor_set_position(sun, 0, 5, 0);
    wgf_actor_look_at(sun, 0, 0, 0, 0, 0, -1); /* from straight above, back into the camera */
    draw();
    dull = at(0, 0)[0];
    memcpy(plain, at(0.5f, 0.5f), 4);
    wgf_decal3d_set_roughness(decal, 0.25f);
    draw();
    bright = at(0, 0)[0];
    expect(bright > dull + 10, "wet: a highlight");
    wgf_decal3d_set_roughness(decal, -1);
    wgf_decal3d_set_normal_texture(decal, normals);
    draw();
    for (i = 0; i < 100; i++) bumpy += abs((int)at(-0.99f + 0.0198f * (float)i, 0.5f)[0] - (int)plain[0]) > 6;
    expect(bumpy > 40, "its bumps");
    wgf_decal3d_set_normal_texture(decal, 0);
    wgf_light_set_intensity(sun, 0);
    wgf_layer3d_set_ambient(layer, WGF_COLOR_WHITE, 0);
    draw();
    expect(near_color(at(0.5f, 0.5f), 0, 0, 0, 1), "dark without light");
    wgf_decal3d_set_emissive(decal, wgf_color_make(0, 0, 255, 255), 1);
    draw();
    expect(at(0.5f, 0.5f)[2] > 180 && at(0.5f, 0.5f)[0] < 60 && near_color(at(1.5f, 0.5f), 0, 0, 0, 1), "its light");
}

/* The layer at SIMPLE: the same places as at FULL, stained rather than painted. */
static void test_simple(void)
{
    unsigned char plain[4], red[4], dim[4];
    wgf_decal3d_set_texture(decal, picture);
    wgf_decal3d_set_emissive(decal, WGF_COLOR_WHITE, 0);
    wgf_decal3d_set_size(decal, 2, 1, 2);
    wgf_light_set_intensity(sun, 2);
    wgf_layer3d_set_ambient(layer, WGF_COLOR_WHITE, 0.2f);
    wgf_layer3d_set_decal_mode(layer, WGF_DECAL_MODE_SIMPLE);
    wgf_actor_set_visible(decal, false);
    draw();
    memcpy(plain, at(-0.5f, -0.5f), 4);
    wgf_actor_set_visible(decal, true);
    draw();
    memcpy(red, at(-0.5f, -0.5f), 4);
    expect(wgf_gfx_priv_decal3d_get_cuts() == 1 && red[0] > red[1] + 80 && red[1] < 40, "red at its top left");
    expect(at(0.5f, -0.5f)[1] > at(0.5f, -0.5f)[0] + 80 && at(-0.5f, 0.5f)[2] > at(-0.5f, 0.5f)[0] + 80,
           "green at its top right, blue at its bottom left");
    expect(near_color(at(-1.5f, 0), plain[0], plain[1], plain[2], 2), "nothing past its box");
    draw();
    expect(wgf_gfx_priv_decal3d_get_cuts() == 0 && near_color(at(-0.5f, -0.5f), red[0], red[1], red[2], 0),
           "cut once");
    wgf_light_set_intensity(sun, 0.5f);
    draw();
    memcpy(dim, at(-0.5f, -0.5f), 4);
    expect(dim[0] < red[0] - 30, "darker as the floor under it is");
    wgf_light_set_intensity(sun, 2);
    wgf_actor_set_position(decal, 1, 0, 1);
    draw();
    expect(wgf_gfx_priv_decal3d_get_cuts() == 1 && near_color(at(0.5f, 0.5f), red[0], red[1], red[2], 3) &&
               near_color(at(-0.5f, -0.5f), plain[0], plain[1], plain[2], 1), "moved, and cut again");
    wgf_actor_set_position(square, 0, 0.1f, 0);
    draw();
    expect(wgf_gfx_priv_decal3d_get_cuts() == 1, "cut again as what it is on moves");
    wgf_actor_set_position(square, 0, 0, 0);
    wgf_actor_set_position(decal, 0, 0, 0);
    wgf_model_set_decal_layer(square, 2);
    wgf_decal3d_set_decal_mask(decal, 1);
    draw();
    expect(near_color(at(-0.5f, -0.5f), plain[0], plain[1], plain[2], 1), "not on what its mask leaves out");
    wgf_decal3d_set_decal_mask(decal, -1);
    wgf_light_set_intensity(sun, 0);
    wgf_layer3d_set_ambient(layer, WGF_COLOR_WHITE, 0);
    wgf_decal3d_set_texture(decal, 0);
    wgf_decal3d_set_emissive(decal, wgf_color_make(0, 0, 255, 255), 1);
    draw();
    expect(at(0.5f, 0.5f)[2] > 180 && at(0.5f, 0.5f)[0] < 20, "its light, in the dark");
}

/* A skinned square 2 across, facing up, all of it one joint's ("bone"): a character at its simplest. */
static const char skinned_square[] =
    "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0,1]}],"
    "\"nodes\":[{\"name\":\"bone\"},{\"name\":\"body\",\"mesh\":0,\"skin\":0}],"
    "\"skins\":[{\"joints\":[0],\"inverseBindMatrices\":4}],"
    "\"materials\":[{\"pbrMetallicRoughness\":{\"metallicFactor\":0,\"roughnessFactor\":1}}],"
    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"JOINTS_0\":2,\"WEIGHTS_0\":3},"
    "\"indices\":5,\"material\":0}]}],"
    "\"bufferViews\":[{\"buffer\":0,\"byteLength\":252}],\"accessors\":["
    "{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\",\"min\":[-1,0,-1],\"max\":[1,0,1]},"
    "{\"bufferView\":0,\"byteOffset\":48,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},"
    "{\"bufferView\":0,\"byteOffset\":96,\"componentType\":5121,\"count\":4,\"type\":\"VEC4\"},"
    "{\"bufferView\":0,\"byteOffset\":112,\"componentType\":5126,\"count\":4,\"type\":\"VEC4\"},"
    "{\"bufferView\":0,\"byteOffset\":176,\"componentType\":5126,\"count\":1,\"type\":\"MAT4\"},"
    "{\"bufferView\":0,\"byteOffset\":240,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}],"
    "\"buffers\":[{\"byteLength\":252,\"uri\":\"data:application/octet-stream;base64,"
    "AACAvwAAAAAAAIC/AACAPwAAAAAAAIC/AACAPwAAAAAAAIA/AACAvwAAAAAAAIA/AAAAAAAAgD8AAAAAAAAAAAAAgD8AAAAAAAAA"
    "AAAAgD8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAACAPwAA"
    "AAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPwAAAAAA"
    "AAAAAAAAAAAAAAAAAIA/AAACAAEAAAADAAIA"
    "\"}]}";

/* A wound under a character's joint: laid on its skin, and carried with it as the joint moves. */
static void test_character(void)
{
    const wgf_actor_t body = character, bone = wgf_model_find_node(body, "bone");
    const wgf_actor_t mark = wgf_decal3d_create(0);
    unsigned char plain[4];
    expect(bone != 0, "the character's file loaded");
    wgf_actor_set_visible(square, false);
    wgf_actor_set_visible(wall, false);
    wgf_actor_set_visible(decal, false);
    wgf_actor_set_visible(second, false);
    wgf_layer3d_set_decal_mode(layer, WGF_DECAL_MODE_FULL);
    wgf_light_set_intensity(sun, 2);
    wgf_actor_set_visible(body, true);
    wgf_decal3d_set_tint(mark, wgf_color_make(0, 0, 0, 255));
    wgf_decal3d_set_size(mark, 0.4f, 0.4f, 0.4f);
    wgf_actor_set_position(mark, -0.5f, 0, -0.5f);
    wgf_actor_set_visible(mark, false);
    wgf_actor_set_parent(mark, bone);
    draw();
    memcpy(plain, at(-0.5f, -0.5f), 4);
    expect(plain[0] > 60, "the character, lit");
    wgf_actor_set_visible(mark, true);
    draw();
    expect(near_color(at(-0.5f, -0.5f), 0, 0, 0, 40) && near_color(at(0.5f, -0.5f), plain[0], plain[1], plain[2], 3),
           "a wound where it was made");
    wgf_actor_set_position(bone, 0.8f, 0, 0.6f);
    draw();
    expect(near_color(at(0.3f, 0.1f), 0, 0, 0, 40) && !near_color(at(-0.1f, -0.3f), 0, 0, 0, 40),
           "carried with its joint");
    wgf_actor_set_rotation(bone, 0, 1.5707963f, 0); /* a quarter turn about up: its corner goes from -x -z to -x +z */
    draw();
    expect(near_color(at(0.8f - 0.5f, 0.6f + 0.5f), 0, 0, 0, 40), "and turned with it");
    wgf_model_set_decal_layer(body, 2);
    wgf_decal3d_set_decal_mask(mark, 1);
    draw();
    expect(!near_color(at(0.3f, 1.1f), 0, 0, 0, 40), "another's wound, by its layer: not shown");
    wgf_actor_destroy(mark, WGF_ACTOR_DESTROY_CHILDREN);
}

static void on_frame(void *user)
{
    (void)user;
    if (++frames < 2 || wgf_model_find_node(character, "bone") == 0) {
        if (frames < 600) return; /* its file loading */
    }
    test_same();
    test_cover();
    test_order_and_masks();
    test_surface();
    test_simple();
    test_character();
    exit(failures == 0 ? 0 : 1);
}

static wgf_actor_t add(wgf_mesh_t mesh, wgf_material_t material, float x, float y, float z)
{
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_resource_release(mesh);
    wgf_model_set_material(model, 0, material);
    wgf_actor_set_position(model, x, y, z);
    wgf_actor_set_parent(model, layer);
    return model;
}

static void on_init(void *user)
{
    wgf_image_t image = wgf_image_create_color(64, 64, WGF_COLOR_WHITE);
    int x, y;
    (void)user;
    for (y = 0; y < 64; y++) { /* red, green, blue, and yellow, from the top left */
        for (x = 0; x < 64; x++) {
            const bool right = x >= 32, low = y >= 32;
            wgf_image_set_pixel(image, x, y,
                                !low ? (right ? wgf_color_make(0, 200, 20, 255) : wgf_color_make(220, 0, 20, 255))
                                     : (right ? wgf_color_make(220, 200, 20, 255) : wgf_color_make(0, 0, 210, 255)));
        }
    }
    picture = wgf_texture_create_from_image(image);
    for (y = 0; y < 64; y++) {
        for (x = 0; x < 64; x++) {
            wgf_image_set_pixel(image, x, y, wgf_color_make(x % 32 < 16 ? 190 : 66, 128, 220, 255));
        }
    }
    normals = wgf_texture_create_from_image(image);
    wgf_resource_release(image);
    layer = wgf_layer3d_create();
    camera = wgf_camera3d_create();
    wgf_camera3d_set_orthographic(camera, true);
    wgf_camera3d_set_ortho_height(camera, 4);
    wgf_actor_set_position(camera, 0, 8, 0);
    wgf_actor_look_at(camera, 0, 0, 0, 0, 0, -1);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    wgf_layer3d_set_ambient(layer, WGF_COLOR_WHITE, 0.2f);
    stone = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_color(stone, "base_color", wgf_color_make(200, 200, 200, 255));
    wgf_material_set_float(stone, "metallic", 0);
    wgf_material_set_float(stone, "roughness", 0.7f);
    painted = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_float(painted, "metallic", 0);
    wgf_material_set_float(painted, "roughness", 0.7f);
    wgf_material_set_texture(painted, "base_color_texture", picture);
    (void)add(wgf_mesh_create_plane(4, 4, 0), stone, 0, -0.001f, 0);
    square = add(wgf_mesh_create_plane(2, 2, 0), stone, 0, 0, 0);
    wall = add(wgf_mesh_create_cube(0.1f, 0.4f, 1), stone, 1.3f, 0.2f, 0);
    (void)wall;
    sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    wgf_light_set_intensity(sun, 2);
    wgf_actor_set_position(sun, 4, 4, 1);
    wgf_actor_look_at(sun, 0, 0, 0, 0, 1, 0);
    wgf_actor_set_parent(sun, layer);
    decal = wgf_decal3d_create(picture);
    wgf_decal3d_set_size(decal, 2, 1, 2);
    wgf_decal3d_set_decal_mask(decal, -1);
    wgf_actor_set_parent(decal, layer);
    second = wgf_decal3d_create(0);
    wgf_decal3d_set_tint(second, WGF_COLOR_BLACK);
    wgf_decal3d_set_size(second, 1, 1, 2);
    wgf_actor_set_position(second, -0.5f, 0, 0);
    wgf_actor_set_parent(second, layer);
    wgf_actor_set_visible(second, false);
    {
        wgf_mesh_t file;
        wgf_core_priv_fs_write("wgf_gfx_decal3d_character.gltf", (const unsigned char *)skinned_square,
                               (int)sizeof(skinned_square) - 1);
        file = wgf_mesh_create("wgf_gfx_decal3d_character.gltf");
        character = wgf_model_create(file);
        wgf_resource_release(file);
        wgf_actor_set_visible(character, false);
        wgf_actor_set_parent(character, layer);
    }
}

int main(void)
{
    wgf_window_set_size(SIZE, SIZE);
    wgf_render_set_clear_color(WGF_COLOR_BLACK);
    wgf_gfx_priv_enable_decals();
    wgf_app_enable_gltf();
    wgf_app_enable_shadows();
    wgf_app_run(on_init, NULL, on_frame, NULL, NULL);
    return 0;
}
