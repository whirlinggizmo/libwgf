#include <math.h>
#include <stdio.h>

#include "render/wgf_gfx_render_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "layer/wgf_gfx_layer3d_draw_priv.h"
#include "wgf_camera3d.h"
#include "wgf_light.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_platform_priv.h"
#include "wgf_resource.h"
#include "wgf_layer3d.h"

/* Layers, lights, and models on sokol's dummy backend: their settings and refusals,
 * what a model retains, which models a layer's draw retains (culled against the camera's
 * view, or not), which lights reach which, and which parts go up as one draw (libwgt's
 * instancing). Pixels: wgf_gfx_layer3d_web_test. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static int near(float a, float b)
{
    return fabsf(a - b) < 1e-4f;
}

/* One frame drawing `layer`: how many parts it retained. */
static int drawn(wgf_actor_t layer)
{
    int count;
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    count = wgf_gfx_priv_layer3d_get_item_count();
    wgf_gfx_priv_end_frame();
    return count;
}

/* One frame drawing `layer`: how many parts it retained; `draws`, the draws they required. */
static int drawn_in(wgf_actor_t layer, int *draws)
{
    const int count = drawn(layer);
    *draws = wgf_gfx_priv_layer3d_get_draw_calls();
    return count;
}

/* Opaque parts are drawn the nearest first, alike ones still together: two kinds of cube, one kind near the
 * camera and one far, then seen from the other side. */
static void test_nearest_first(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create();
    const wgf_mesh_t cube = wgf_mesh_create_cube(0.2f, 0.2f, 0.2f);
    const wgf_material_t red = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    const wgf_material_t blue = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    int side, i, draws;
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    for (i = 0; i < 6; i++) { /* red at z -1 and 1.5 (one of them the nearest either way), blue at z 0 and 0.5 */
        const wgf_actor_t model = wgf_model_create(cube);
        wgf_model_set_material(model, 0, i % 2 == 0 ? red : blue);
        const float z = i == 0 ? -1.0f : i == 2 ? 1.5f : 0.25f * (float)i;
        wgf_actor_set_position(model, 0.4f * (float)(i / 2) - 0.4f, 0, z);
        wgf_actor_set_parent(model, layer);
    }
    for (side = -1; side <= 1; side += 2) {
        wgf_mat4_t first, last;
        wgf_actor_set_position(camera, 0, 0, 5.0f * (float)side);
        wgf_actor_look_at(camera, 0, 0, 0, 0, 1, 0);
        wgf_gfx_priv_begin_frame();
        wgf_layer3d_draw(layer);
        expect(wgf_gfx_priv_layer3d_get_item_count() == 6 && wgf_gfx_priv_layer3d_get_item_world(0, &first) &&
                   wgf_gfx_priv_layer3d_get_item_world(5, &last),
               "six parts");
        wgf_gfx_priv_end_frame();
        draws = wgf_gfx_priv_layer3d_get_draw_calls();
        /* the reds have the nearest cube from either side, so they are first, and the blues last */
        expect(draws == 2 && (near(first.m[14], -1.0f) || near(first.m[14], 1.5f) || near(first.m[14], 1.0f)) &&
                   (near(last.m[14], 0.25f) || near(last.m[14], 0.75f) || near(last.m[14], 1.25f)),
               "the kind with the nearest cube is drawn first, each kind one draw");
    }
    /* a blue one brought nearest: the blues first */
    {
        wgf_mat4_t first;
        const wgf_actor_t model = wgf_model_create(cube);
        wgf_model_set_material(model, 0, blue);
        wgf_actor_set_position(model, 0, 0.5f, 3);
        wgf_actor_set_parent(model, layer);
        wgf_gfx_priv_begin_frame();
        wgf_layer3d_draw(layer);
        expect(wgf_gfx_priv_layer3d_get_item_world(0, &first) && first.m[14] != -1.0f && first.m[14] != 1.5f &&
                   !near(first.m[14], 1.0f),
               "another kind brought nearest is drawn first");
        wgf_gfx_priv_end_frame();
    }
    wgf_resource_release(cube);
    wgf_resource_release(red);
    wgf_resource_release(blue);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
}

/* Models that agree on everything but where they stand, and their tint, go up as one draw;
 * libwgt's test of it. */
static void test_instancing(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create();
    const wgf_mesh_t cube = wgf_mesh_create_cube(0.2f, 0.2f, 0.2f);
    wgf_actor_t cubes[50], glass[3];
    wgf_material_t materials[50];
    int i, draws;
    wgf_actor_set_position(camera, 0, 0, 20);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    for (i = 0; i < 50; i++) {
        cubes[i] = wgf_model_create(cube);
        wgf_actor_set_position(cubes[i], (float)(i % 10) - 4.5f, (float)(i / 10) - 2.0f, 0);
        wgf_model_set_tint(cubes[i], wgf_color_make((unsigned char)(i * 5), 100, 200, 255)); /* a tint each */
        wgf_actor_set_parent(cubes[i], layer);
    }
    expect(drawn_in(layer, &draws) == 50 && draws == 1, "50 cubes sharing a mesh and a material: one draw");
    for (i = 0; i < 50; i++) {
        materials[i] = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
        wgf_model_set_material(cubes[i], 0, materials[i]);
    }
    expect(drawn_in(layer, &draws) == 50 && draws == 50, "a material each: a draw each");
    for (i = 0; i < 50; i++) wgf_model_set_material(cubes[i], 0, i % 2 == 0 ? materials[0] : materials[1]);
    expect(drawn_in(layer, &draws) == 50 && draws == 2, "two materials, interleaved in the tree: sorted together");
    for (i = 0; i < 50; i++) {
        wgf_model_set_material(cubes[i], 0, 0);
        wgf_resource_release(materials[i]);
    }
    for (i = 0; i < 10; i++) wgf_actor_set_scale(cubes[i], -1, 1, 1);
    expect(drawn_in(layer, &draws) == 50 && draws == 2, "mirrored ones apart: two draws");
    for (i = 0; i < 10; i++) wgf_actor_set_scale(cubes[i], 1, 1, 1);
    for (i = 0; i < 10; i++) wgf_model_set_shadow_receiving(cubes[i], false);
    expect(drawn_in(layer, &draws) == 50 && draws == 2, "ones that don't receive shadows apart");
    for (i = 0; i < 10; i++) wgf_model_set_shadow_receiving(cubes[i], true);
    { /* a light's highlight: all of it by default, clamped; those with one are a part's first lights */
        const wgf_actor_t plain = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
        const wgf_actor_t shiny = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
        int with, lights;
        expect(wgf_light_get_specular(plain) == 1.0f && wgf_light_set_specular(plain, 7.0f) &&
                   wgf_light_get_specular(plain) == 1.0f && wgf_light_set_specular(plain, -1.0f) &&
                   wgf_light_get_specular(plain) == 0.0f && !wgf_light_set_specular(plain, NAN) &&
                   !wgf_light_set_specular(layer, 0.5f) && wgf_light_get_specular(layer) == 0.0f,
               "a light's highlight: its default, clamped, refused");
        wgf_actor_set_parent(plain, layer); /* found first, and as strong */
        wgf_actor_set_parent(shiny, layer);
        wgf_gfx_priv_begin_frame();
        wgf_layer3d_draw(layer);
        lights = wgf_gfx_priv_layer3d_get_item_lights(0);
        with = wgf_gfx_priv_layer3d_get_item_highlights(0);
        wgf_gfx_priv_end_frame();
        expect(lights == 2 && with == 1, "one of a part's two lights has a highlight");
        wgf_light_set_specular(plain, 0.5f);
        wgf_gfx_priv_begin_frame();
        wgf_layer3d_draw(layer);
        with = wgf_gfx_priv_layer3d_get_item_highlights(0);
        wgf_gfx_priv_end_frame();
        expect(with == 2, "both, once it has some");
        wgf_actor_destroy(plain, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(shiny, WGF_ACTOR_DESTROY_CHILDREN);
    }
    { /* which lights a part takes: by priority, then strength, then order; and only those that reach it */
        const wgf_vec3_t lo = wgf_vec3_make(-1, -1, -1), hi = wgf_vec3_make(1, 1, 1);
        wgf_gfx_priv_layer3d_light_t lights[12];
        int taken[8], count;
        memset(lights, 0, sizeof(lights));
        for (i = 0; i < 12; i++) { /* the later, the stronger */
            lights[i].type = WGF_LIGHT_TYPE_POINT;
            lights[i].position = wgf_vec3_make(0, 3, 0);
            lights[i].range = 5;
            lights[i].radiance = wgf_vec3_make(1.0f + (float)i, 0, 0);
            lights[i].mask = -1;
        }
        count = wgf_gfx_priv_light_select(lights, 12, 1, 0, lo, hi, taken, 8);
        expect(count == 8 && taken[0] == 11 && taken[7] == 4, "the 8 strongest");
        lights[0].priority = 5; /* the weakest, always */
        lights[2].priority = 1;
        lights[1].priority = 9; /* out of reach: not taken */
        lights[1].position = wgf_vec3_make(0, 30, 0);
        lights[11].priority = -1; /* the strongest, last */
        count = wgf_gfx_priv_light_select(lights, 12, 1, 0, lo, hi, taken, 8);
        expect(count == 8 && taken[0] == 0 && taken[1] == 2 && taken[2] == 10 && taken[7] == 5, "by priority first");
        lights[0].mask = 2; /* the one raised most, and the strongest but one, not for layer 1 */
        lights[10].mask = ~1;
        count = wgf_gfx_priv_light_select(lights, 12, 1, 0, lo, hi, taken, 8);
        expect(count == 8 && taken[0] == 2 && taken[1] == 9 && taken[7] == 3, "lights that leave it out take no place");
        count = wgf_gfx_priv_light_select(lights, 12, 6, 0, lo, hi, taken, 8);
        expect(count == 8 && taken[0] == 0 && taken[2] == 10, "on two layers: lit by a light of either");
        expect(wgf_gfx_priv_light_select(lights, 12, 0, 0, lo, hi, taken, 8) == 0, "on none: by no light");
    }
    { /* alike models on two light layers, and a light for one of them: two draws, each with its lights */
        const wgf_actor_t light = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
        wgf_actor_set_parent(light, layer);
        expect(wgf_light_get_light_mask(light) == -1 && wgf_model_get_light_layer(cubes[0]) == 1, "the defaults");
        expect(drawn_in(layer, &draws) == 50 && draws == 1, "one light for all: one draw");
        for (i = 0; i < 10; i++) wgf_model_set_light_layer(cubes[i], 2);
        expect(drawn_in(layer, &draws) == 50 && draws == 1, "on another layer, lit alike: one draw still");
        expect(wgf_light_set_light_mask(light, ~2) && wgf_light_get_light_mask(light) == ~2, "a mask");
        expect(drawn_in(layer, &draws) == 50 && draws == 2, "ten left out: drawn apart");
        for (i = 0; i < 10; i++) wgf_model_set_light_layer(cubes[i], 1);
        expect(!wgf_model_set_light_layer(light, 1) && !wgf_light_set_light_mask(cubes[0], 1) &&
                   wgf_model_get_light_layer(light) == 0 && wgf_light_get_light_mask(0) == 0,
               "refused for another kind");
        wgf_actor_destroy(light, WGF_ACTOR_DESTROY_CHILDREN);
    }
    { /* 300 lights, past the 256 a layer has room for: the last of them lights a part when it is raised */
        wgf_actor_t many[300];
        for (i = 0; i < 300; i++) {
            many[i] = wgf_light_create(WGF_LIGHT_TYPE_POINT);
            wgf_light_set_range(many[i], 0.5f);
            wgf_actor_set_position(many[i], 0, -3, 0); /* in view, and near none of them */
            wgf_actor_set_parent(many[i], layer);
        }
        wgf_light_set_range(many[299], 100);
        for (i = 0; i < 2; i++) {
            int lights;
            wgf_light_set_priority(many[299], i);
            wgf_gfx_priv_begin_frame();
            wgf_layer3d_draw(layer);
            lights = wgf_gfx_priv_layer3d_get_item_lights(0);
            wgf_gfx_priv_end_frame();
            expect(lights == i, i == 0 ? "past the 256: left out" : "past the 256, raised: taken");
        }
        for (i = 0; i < 300; i++) wgf_actor_destroy(many[i], WGF_ACTOR_DESTROY_CHILDREN);
    }
    { /* a point light that reaches only the left of them: two sets of lights */
        const wgf_actor_t light = wgf_light_create(WGF_LIGHT_TYPE_POINT);
        wgf_light_set_range(light, 2.0f);
        wgf_actor_set_position(light, -4.0f, 0, 0);
        wgf_actor_set_parent(light, layer);
        expect(drawn_in(layer, &draws) == 50 && draws == 2, "different lights: apart");
        wgf_actor_destroy(light, WGF_ACTOR_DESTROY_CHILDREN);
    }
    /* see-through ones preserve their back-to-front order: alike neighbours share a draw, but
       two alike either side of one that differs aren't joined across it */
    {
        const wgf_material_t other = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
        for (i = 0; i < 3; i++) {
            glass[i] = wgf_model_create(cube);
            wgf_model_set_tint(glass[i], wgf_color_make(255, 255, 255, 100));
            wgf_actor_set_position(glass[i], 0, 4, (float)i); /* far to near */
            wgf_actor_set_parent(glass[i], layer);
        }
        expect(drawn_in(layer, &draws) == 53 && draws == 2, "three see-through alike, neighbours: one draw");
        wgf_model_set_material(glass[1], 0, other);
        wgf_resource_release(other);
        expect(drawn_in(layer, &draws) == 53 && draws == 4, "the middle one apart: the outer two not joined across it");
    }
    wgf_resource_release(cube);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
}

int main(void)
{
    wgf_actor_t layer, camera, model, behind, light, near_light, far_light, group;
    wgf_mesh_t cube;
    wgf_material_t own, gold;

    expect(wgf_gfx_priv_start(), "setup");
    expect(sg_query_desc().shader_pool_size >= 3 * 3 * MODEL_FRAGMENTS + 64,
           "room for every kind of part's shader at once, and others");
    wgf_platform_priv_set_size(640, 480);

    layer = wgf_layer3d_create();
    expect(wgf_actor_get_kind(layer) == WGF_ACTOR_KIND_LAYER3D, "a layer is an actor of its type");
    expect(wgf_layer3d_get_camera(layer) == 0 && wgf_layer3d_get_ambient_intensity(layer) == 0.0f &&
               wgf_layer3d_get_tonemap(layer) == WGF_LAYER3D_TONEMAP_NEUTRAL &&
               wgf_layer3d_get_exposure(layer) == 0.0f &&
               wgf_layer3d_is_culling(layer),
           "its defaults: no camera, no ambient, neutral, culling");
    expect(wgf_layer3d_set_ambient(layer, WGF_COLOR_WHITE, -2.0f) && wgf_layer3d_get_ambient_intensity(layer) == 0.0f &&
               wgf_layer3d_set_ambient(layer, WGF_COLOR_BLUE, 0.25f) &&
               wgf_layer3d_get_ambient_color(layer) == WGF_COLOR_BLUE,
           "ambient: its intensity clamped");
    expect(!wgf_layer3d_set_tonemap(layer, (wgf_layer3d_tonemap_t)5, 0.0f) &&
               wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_ACES, 1.5f) &&
               near(wgf_layer3d_get_exposure(layer), 1.5f),
           "tone mapping, and one that isn't refused");
    group = wgf_actor_create();
    expect(!wgf_actor_set_parent(layer, group), "a layer is always a root");
    camera = wgf_camera3d_create();
    expect(!wgf_layer3d_set_camera(layer, group) && wgf_layer3d_set_camera(layer, camera) &&
               wgf_layer3d_get_camera(layer) == camera,
           "its camera: a 3D camera, or refused");

    /* models */
    cube = wgf_mesh_create_cube(1, 1, 1);
    expect(wgf_model_create(group) == 0, "a model of something that isn't a mesh: none");
    model = wgf_model_create(cube);
    expect(model != 0 && wgf_model_get_mesh(model) == cube && wgf_model_get_tint(model) == WGF_COLOR_WHITE,
           "a model of the cube, white");
    expect(wgf_model_get_material(model, 0) == wgf_mesh_get_material(cube, 0), "drawn with the mesh's material");
    own = wgf_material_create(WGF_MATERIAL_SHADING_UNLIT);
    expect(wgf_model_set_material(model, 0, own) && wgf_model_get_material(model, 0) == own,
           "its own material in slot 0");
    expect(wgf_resource_release(own) && wgf_material_get_shading(own) == WGF_MATERIAL_SHADING_UNLIT,
           "the model retains a reference of its own");
    expect(!wgf_model_set_material(model, 32, own) && !wgf_model_set_material(model, 0, cube),
           "a slot out of range, or not a material: refused");
    gold = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    expect(wgf_model_set_material(model, -1, gold) && wgf_model_get_material(model, 31) == gold,
           "-1: every slot");
    expect(wgf_model_set_material(model, -1, 0) && wgf_model_get_material(model, 0) == wgf_mesh_get_material(cube, 0),
           "0: back to the mesh's");
    wgf_resource_release(gold);
    expect(wgf_resource_get_status(gold) == WGF_RESOURCE_STATUS_NONE, "a material that models don't retain is freed");
    wgf_actor_set_parent(model, layer);

    /* the draw: in view, out of view, culling off */
    wgf_actor_set_position(camera, 0, 0, 5);
    expect(drawn(layer) == 1, "a cube in front of the camera: drawn");
    behind = wgf_model_create(cube);
    wgf_actor_set_parent(behind, layer);
    wgf_actor_set_position(behind, 0, 0, 10);
    expect(drawn(layer) == 1, "one behind the camera: culled");
    wgf_layer3d_set_culling(layer, false);
    expect(drawn(layer) == 2, "culling off: drawn");
    wgf_layer3d_set_culling(layer, true);
    wgf_actor_set_visible(model, false);
    expect(drawn(layer) == 0, "a hidden model: not drawn");
    wgf_actor_set_visible(model, true);
    wgf_actor_set_parent(model, group);
    wgf_actor_set_parent(group, layer);
    wgf_actor_set_enabled(group, false);
    expect(drawn(layer) == 0, "under a disabled actor: not drawn");
    wgf_actor_set_enabled(group, true);
    expect(drawn(layer) == 1, "enabled again");
    wgf_layer3d_set_camera(layer, 0);
    expect(drawn(layer) == 0, "no camera: nothing");
    wgf_layer3d_set_camera(layer, camera);

    /* lights: a directional reaches everything; a point light only within its range */
    light = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    expect(wgf_light_create((wgf_light_type_t)3) == 0, "a light type that isn't one: none");
    expect(wgf_light_get_type(light) == WGF_LIGHT_TYPE_DIRECTIONAL && wgf_light_get_color(light) == WGF_COLOR_WHITE &&
               near(wgf_light_get_intensity(light), 1.0f) && wgf_light_get_range(light) == 0.0f &&
               near(wgf_light_get_spot_cone(light).y, 3.14159265f / 4.0f),
           "a light's defaults");
    expect(wgf_light_set_intensity(light, -1.0f) && wgf_light_get_intensity(light) == 0.0f &&
               wgf_light_set_spot_cone(light, 2.0f, 9.0f) && near(wgf_light_get_spot_cone(light).y, 1.5707963f) &&
               near(wgf_light_get_spot_cone(light).x, 1.5707963f),
           "intensity and cone clamped");
    wgf_light_set_intensity(light, 3.0f);
    wgf_actor_set_parent(light, layer);
    near_light = wgf_light_create(WGF_LIGHT_TYPE_POINT);
    wgf_light_set_range(near_light, 2.0f);
    wgf_actor_set_parent(near_light, layer);
    wgf_actor_set_position(near_light, 0, 1.5f, 0);
    far_light = wgf_light_create(WGF_LIGHT_TYPE_POINT);
    wgf_light_set_range(far_light, 2.0f);
    wgf_actor_set_parent(far_light, layer);
    wgf_actor_set_position(far_light, 50, 0, 0);
    wgf_model_set_material(model, 0, 0);
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    expect(wgf_gfx_priv_layer3d_get_item_lights(0) == 2, "the sun and the lamp near it light it; the far lamp doesn't");
    wgf_gfx_priv_end_frame();
    wgf_actor_set_visible(light, false);
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    expect(wgf_gfx_priv_layer3d_get_item_lights(0) == 1, "a hidden light doesn't shine on anything");
    wgf_gfx_priv_end_frame();

    /* a spot facing away from the model's center: it reaches a model only as large as to be
       in its cone (a floor ahead of a headlight) */
    {
        const wgf_actor_t spot = wgf_light_create(WGF_LIGHT_TYPE_SPOT);
        wgf_actor_set_visible(near_light, false);
        wgf_light_set_range(spot, 10.0f);
        wgf_actor_set_parent(spot, layer);
        wgf_actor_set_position(spot, 0, 1, 3);
        wgf_actor_look_at(spot, 0, 0, 8, 0, 1, 0); /* ahead, a little down */
        wgf_gfx_priv_begin_frame();
        wgf_layer3d_draw(layer);
        expect(wgf_gfx_priv_layer3d_get_item_lights(0) == 0, "a spot facing away from a small model misses it");
        wgf_gfx_priv_end_frame();
        wgf_actor_set_scale(model, 20, 0.1f, 20); /* a floor under the spot, its center behind it */
        wgf_gfx_priv_begin_frame();
        wgf_layer3d_draw(layer);
        expect(wgf_gfx_priv_layer3d_get_item_lights(0) == 1, "and reaches one its cone falls on past its center");
        wgf_gfx_priv_end_frame();
        wgf_actor_set_scale(model, 1, 1, 1);
    }

    /* destroyed: its camera gone, the layer doesn't have one; a model releases its mesh */
    wgf_actor_destroy(camera, WGF_ACTOR_DESTROY_CHILDREN);
    expect(wgf_layer3d_get_camera(layer) == 0, "a destroyed camera leaves the layer with none");
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
    expect(wgf_resource_release(cube) && wgf_resource_get_status(cube) == WGF_RESOURCE_STATUS_NONE,
           "the models gone, the mesh's last reference was the caller's");

    test_instancing();
    test_nearest_first();
    wgf_gfx_priv_stop();
    printf("%s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
