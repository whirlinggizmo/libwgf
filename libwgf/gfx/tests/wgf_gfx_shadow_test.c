#include <math.h>
#include <stdio.h>
#include <string.h>

#include "render/wgf_gfx_render_priv.h"
#include "layer/wgf_gfx_shadow_priv.h"
#include "wgf_actor.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_core_priv.h"
#include "wgf_fs.h"
#include "wgf_light.h"
#include "wgf_log.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_platform_priv.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_layer3d.h"
#include "wgf_time.h"
#include "wgf_gfx_enable_priv.h"

/* Shadows on sokol's dummy backend (a headless build), libwgt's checks (wgrender's): the
 * state a light and a model carry, the fits that decide what a light's map covers, then
 * what the depth pass draws -- which casters, into how many layers -- and the cull that
 * retains a caster out of view whose shadow reaches into it. Pixels: wgf_gfx_shadow_web_test. */

static int failures;

static void check(int ok, const char *what, int line)
{
    if (!ok) {
        printf("FAIL: line %d: %s\n", line, what);
        failures++;
    }
}

#define CHECK(c) check((c) ? 1 : 0, #c, __LINE__)
#define CHECK_NEAR(a, b, eps) check(fabs((double)(a) - (double)(b)) <= (double)(eps), #a " near " #b, __LINE__)

static void test_state(void)
{
    const wgf_actor_t sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    const wgf_actor_t spot = wgf_light_create(WGF_LIGHT_TYPE_SPOT);
    const wgf_actor_t point = wgf_light_create(WGF_LIGHT_TYPE_POINT);
    const wgf_actor_t model = wgf_model_create(0);
    const wgf_color_t blue = wgf_color_make(0, 0, 255, 255);

    CHECK(!wgf_light_is_shadow_casting(sun)); /* off until requested: a map costs a pass */
    CHECK(wgf_light_set_shadow_casting(sun, true) && wgf_light_is_shadow_casting(sun));
    CHECK(wgf_light_set_shadow_casting(sun, false) && !wgf_light_is_shadow_casting(sun));
    /* spot and point lights cast too */
    CHECK(wgf_light_set_shadow_casting(spot, true) && wgf_light_is_shadow_casting(spot));
    CHECK(wgf_light_set_shadow_casting(point, true) && wgf_light_is_shadow_casting(point));
    CHECK(wgf_light_set_shadow_casting(point, false) && !wgf_light_is_shadow_casting(point));

    /* the settings accept sensible values and refuse silly ones */
    CHECK(wgf_light_get_shadow_distance(sun) == 50.0f && wgf_light_get_shadow_map_size(sun) == 2048 &&
          wgf_light_get_shadow_bias(sun).x == 1.0f && wgf_light_get_shadow_bias(sun).y == 4.0f &&
          wgf_light_get_shadow_strength(sun) == 1.0f && wgf_light_get_shadow_color(sun) == 0x000000FFu);
    CHECK(wgf_light_set_shadow_distance(sun, 25.0f));
    CHECK(!wgf_light_set_shadow_distance(sun, 0.0f) && !wgf_light_set_shadow_distance(sun, -5.0f) &&
          wgf_light_get_shadow_distance(sun) == 25.0f);
    CHECK(wgf_light_set_shadow_map_size(sun, 64) && wgf_light_get_shadow_map_size(sun) == 256);
    CHECK(wgf_light_set_shadow_map_size(sun, 9000) && wgf_light_get_shadow_map_size(sun) == 4096);
    CHECK(wgf_light_set_shadow_map_size(sun, 1500) && wgf_light_get_shadow_map_size(sun) == 1024);
    CHECK(!wgf_light_set_shadow_map_size(sun, 0) && !wgf_light_set_shadow_map_size(sun, -256));
    CHECK(wgf_light_set_shadow_bias(sun, 2.0f, 6.0f) && wgf_light_get_shadow_bias(sun).x == 2.0f &&
          wgf_light_get_shadow_bias(sun).y == 6.0f);
    CHECK(!wgf_light_set_shadow_bias(sun, -2.0f, 6.0f) && !wgf_light_set_shadow_bias(sun, 2.0f, -6.0f));
    CHECK(wgf_light_set_shadow_strength(sun, -0.1f) && wgf_light_get_shadow_strength(sun) == 0.0f);
    CHECK(wgf_light_set_shadow_strength(sun, 1.5f) && wgf_light_get_shadow_strength(sun) == 1.0f);
    CHECK(wgf_light_set_shadow_color(sun, blue) && wgf_light_get_shadow_color(sun) == blue);
    CHECK(wgf_light_get_shadow_filter(sun) == WGF_LIGHT_SHADOW_FILTER_SOFT);
    CHECK(wgf_light_set_shadow_filter(sun, WGF_LIGHT_SHADOW_FILTER_HARD) &&
          wgf_light_get_shadow_filter(sun) == WGF_LIGHT_SHADOW_FILTER_HARD);
    CHECK(wgf_light_set_shadow_filter(sun, WGF_LIGHT_SHADOW_FILTER_SOFTER) &&
          wgf_light_get_shadow_filter(sun) == WGF_LIGHT_SHADOW_FILTER_SOFTER);
    CHECK(wgf_light_set_shadow_filter(sun, WGF_LIGHT_SHADOW_FILTER_SOFT) &&
          wgf_light_get_shadow_filter(sun) == WGF_LIGHT_SHADOW_FILTER_SOFT);
    CHECK(!wgf_light_set_shadow_filter(sun, (wgf_light_shadow_filter_t)3) &&
          !wgf_light_set_shadow_filter(sun, (wgf_light_shadow_filter_t)-1) &&
          wgf_light_get_shadow_filter(sun) == WGF_LIGHT_SHADOW_FILTER_SOFT);
    CHECK(!wgf_light_set_shadow_filter(model, WGF_LIGHT_SHADOW_FILTER_HARD) &&
          wgf_light_get_shadow_filter(0) == WGF_LIGHT_SHADOW_FILTER_HARD);
    CHECK(wgf_light_get_shadow_map_size(0) == 0 && wgf_light_get_shadow_strength(0) == 0.0f);
    /* and a call doesn't work on a handle that isn't a light */
    CHECK(!wgf_light_set_shadow_casting(0, true) && !wgf_light_is_shadow_casting(0));
    CHECK(!wgf_light_set_shadow_distance(model, 10.0f) && !wgf_light_set_shadow_map_size(model, 1024));
    CHECK(!wgf_light_set_shadow_bias(0, 1.0f, 1.0f) && !wgf_light_set_shadow_strength(0, 0.5f));
    CHECK(!wgf_light_set_shadow_color(0, blue));

    /* a model casts and receives until it's instructed otherwise */
    CHECK(wgf_model_is_shadow_casting(model) && wgf_model_is_shadow_receiving(model));
    CHECK(wgf_model_set_shadow_casting(model, false) && !wgf_model_is_shadow_casting(model) &&
          wgf_model_is_shadow_receiving(model));
    CHECK(wgf_model_set_shadow_receiving(model, false) && !wgf_model_is_shadow_receiving(model));
    CHECK(!wgf_model_set_shadow_casting(sun, true) && !wgf_model_is_shadow_casting(sun));

    wgf_actor_destroy(model, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(point, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(spot, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(sun, WGF_ACTOR_DESTROY_CHILDREN);
}

/* A point through the light's matrix, in its clip space. */
static wgf_vec3_t to_light_clip(wgf_mat4_t m, wgf_vec3_t world)
{
    const float x = m.m[0] * world.x + m.m[4] * world.y + m.m[8] * world.z + m.m[12];
    const float y = m.m[1] * world.x + m.m[5] * world.y + m.m[9] * world.z + m.m[13];
    const float z = m.m[2] * world.x + m.m[6] * world.y + m.m[10] * world.z + m.m[14];
    const float w = m.m[3] * world.x + m.m[7] * world.y + m.m[11] * world.z + m.m[15];
    return wgf_vec3_make(x / w, y / w, z / w);
}

/* A camera at `position` looking at `target`, 60 degrees tall, as the fits see it. */
static wgf_gfx_priv_shadow_camera_t camera_at(wgf_vec3_t position, wgf_vec3_t target, float aspect)
{
    wgf_gfx_priv_shadow_camera_t cam;
    memset(&cam, 0, sizeof(cam));
    cam.position = position;
    cam.forward = wgf_vec3_normalize(wgf_vec3_sub(target, position));
    cam.up = wgf_vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov = 60.0f * 3.14159265f / 180.0f;
    cam.ortho_height = 10.0f;
    cam.near_z = 0.1f;
    cam.aspect = aspect;
    return cam;
}

static void test_fit(void)
{
    const wgf_gfx_priv_shadow_camera_t cam = camera_at(wgf_vec3_make(0, 4, 10), wgf_vec3_make(0, 0, 0), 16.0f / 9.0f);
    const wgf_vec3_t straight_down = wgf_vec3_make(0.0f, -1.0f, 0.0f);
    wgf_gfx_priv_shadow_camera_t nudged = cam;

    /* what the camera looks at is inside what the light's map covers */
    const wgf_gfx_priv_shadow_fit_t fit = wgf_gfx_priv_shadow_fit_directional(&cam, straight_down, 30.0f, 1024, 50.0f);
    const wgf_vec3_t middle = to_light_clip(fit.view_proj, wgf_vec3_make(0.0f, 0.0f, 0.0f));
    CHECK(middle.x > -1.0f && middle.x < 1.0f && middle.y > -1.0f && middle.y < 1.0f && middle.z > -1.0f &&
          middle.z < 1.0f);
    CHECK(fit.texel_world > 0.0f);
    CHECK(fit.depth_range > 30.0f); /* the slice, plus the pull-back for casters behind it */
    { /* a point far outside the camera's view isn't covered */
        const wgf_vec3_t far_away = to_light_clip(fit.view_proj, wgf_vec3_make(500.0f, 0.0f, 0.0f));
        CHECK(far_away.x < -1.0f || far_away.x > 1.0f);
    }
    { /* a bigger map over the same ground means smaller texels */
        const wgf_gfx_priv_shadow_fit_t coarse =
            wgf_gfx_priv_shadow_fit_directional(&cam, straight_down, 30.0f, 512, 50.0f);
        const wgf_gfx_priv_shadow_fit_t fine = wgf_gfx_priv_shadow_fit_directional(&cam, straight_down,
                                                                                   30.0f, 4096, 50.0f);
        CHECK(fine.texel_world < coarse.texel_world);
        CHECK_NEAR(coarse.texel_world / fine.texel_world, 8.0f, 0.001f);
    }
    /* less distance covers less ground, so its texels are smaller again */
    CHECK(wgf_gfx_priv_shadow_fit_directional(&cam, straight_down, 10.0f, 1024, 50.0f).texel_world < fit.texel_world);
    /* snapped to whole texels: as the camera moves, however little, a place in the world is at the same
       point of whichever texel it falls in, which is what prevents a shadow's edge from crawling */
    {
        const wgf_vec3_t slanted = wgf_vec3_make(0.6f, -2.0f, -1.0f), place = wgf_vec3_make(1.0f, 0.0f, 1.0f);
        const wgf_vec3_t before =
            to_light_clip(wgf_gfx_priv_shadow_fit_directional(&cam, slanted, 30.0f, 1024, 50.0f).view_proj, place);
        int i;
        for (i = 1; i <= 40; i++) {
            wgf_vec3_t after;
            float x, y;
            nudged.position = wgf_vec3_make(0.013f * (float)i, 4.0f + 0.007f * (float)i, 10.0f - 0.031f * (float)i);
            after = to_light_clip(
                wgf_gfx_priv_shadow_fit_directional(&nudged, slanted, 30.0f, 1024, 50.0f).view_proj, place);
            x = (after.x - before.x) * 512.0f, y = (after.y - before.y) * 512.0f; /* in texels */
            CHECK_NEAR(x, roundf(x), 0.02f);
            CHECK_NEAR(y, roundf(y), 0.02f);
        }
    }
    { /* any direction works */
        const wgf_gfx_priv_shadow_fit_t sideways =
            wgf_gfx_priv_shadow_fit_directional(&cam, wgf_vec3_make(1.0f, -0.2f, 0.3f), 20.0f, 1024, 50.0f);
        const wgf_vec3_t seen = to_light_clip(sideways.view_proj, wgf_vec3_make(0.0f, 0.0f, 0.0f));
        CHECK(seen.x > -1.0f && seen.x < 1.0f && seen.y > -1.0f && seen.y < 1.0f);
    }
    { /* nonsense in, something sane out */
        const wgf_gfx_priv_shadow_fit_t degenerate =
            wgf_gfx_priv_shadow_fit_directional(&cam, wgf_vec3_make(0, 0, 0), -5.0f, 0, 0.0f);
        CHECK(degenerate.texel_world > 0.0f && degenerate.depth_range > 0.0f);
    }
}

/* A spot light's map covers its own cone, from where it stands. */
static void test_fit_spot(void)
{
    const wgf_vec3_t at = wgf_vec3_make(0.0f, 6.0f, 0.0f), down = wgf_vec3_make(0.0f, -1.0f, 0.0f);
    const float cos_outer = cosf(0.5f);
    const wgf_gfx_priv_shadow_fit_t fit = wgf_gfx_priv_shadow_fit_spot(at, down, cos_outer, 20.0f, 0.2f, 1024);
    const wgf_vec3_t under = to_light_clip(fit.view_proj, wgf_vec3_make(0.0f, 0.0f, 0.0f));
    const wgf_vec3_t inside = to_light_clip(fit.view_proj, wgf_vec3_make(1.0f, 0.0f, 0.0f));
    const wgf_vec3_t outside = to_light_clip(fit.view_proj, wgf_vec3_make(20.0f, 0.0f, 0.0f));
    const wgf_vec3_t behind = to_light_clip(fit.view_proj, wgf_vec3_make(0.0f, 12.0f, 0.0f));
    CHECK_NEAR(under.x, 0.0f, 1e-3f);
    CHECK_NEAR(under.y, 0.0f, 1e-3f);
    CHECK(under.z > -1.0f && under.z < 1.0f);
    CHECK(inside.x > -1.0f && inside.x < 1.0f && inside.y > -1.0f && inside.y < 1.0f);
    CHECK(outside.x < -1.0f || outside.x > 1.0f);
    CHECK(behind.z < -1.0f || behind.z > 1.0f); /* behind the lamp: behind the projection */
    CHECK_NEAR(fit.depth_range, 20.0f, 1e-3f);
    CHECK(wgf_gfx_priv_shadow_fit_spot(at, down, cosf(0.9f), 20.0f, 0.2f, 1024).texel_world > fit.texel_world);
    CHECK(wgf_gfx_priv_shadow_fit_spot(at, down, cos_outer, 20.0f, 0.2f, 4096).texel_world < fit.texel_world);
    {
        const wgf_gfx_priv_shadow_fit_t silly =
            wgf_gfx_priv_shadow_fit_spot(at, wgf_vec3_make(0, 0, 0), 2.0f, -1.0f, -1.0f, 0);
        CHECK(silly.texel_world > 0.0f && silly.depth_range > 0.0f);
    }
}

/* A point light's six views: each has what is along its axis in its middle, near to far, and a little
 * past a right angle, so between them they cover every way from it. */
static void test_fit_point(void)
{
    static const float ways[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const wgf_vec3_t at = wgf_vec3_make(3.0f, 2.0f, -1.0f);
    int view, i;
    for (view = 0; view < 6; view++) {
        const wgf_gfx_priv_shadow_fit_t fit = wgf_gfx_priv_shadow_fit_point(at, view, 7.0f, 0.07f, 341);
        const wgf_vec3_t way = wgf_vec3_make(ways[view][0], ways[view][1], ways[view][2]);
        const wgf_vec3_t near = to_light_clip(fit.view_proj, wgf_vec3_add(at, wgf_vec3_scale(way, 0.07f)));
        const wgf_vec3_t far = to_light_clip(fit.view_proj, wgf_vec3_add(at, wgf_vec3_scale(way, 7.0f)));
        /* the corner of its right angle */
        const wgf_vec3_t side = wgf_vec3_make(way.x != 0 ? way.x : 1, way.y != 0 ? way.y : 1, way.z != 0 ? way.z : 1);
        const wgf_vec3_t edge = to_light_clip(fit.view_proj, wgf_vec3_add(at, side));
        CHECK_NEAR(near.x, 0.0f, 1e-3f);
        CHECK_NEAR(near.y, 0.0f, 1e-3f);
        CHECK_NEAR(near.z, -1.0f, 1e-3f);
        CHECK_NEAR(far.z, 1.0f, 1e-3f);
        CHECK_NEAR(edge.x, 1.0f - 4.0f / 341.0f, 1e-4f);
        CHECK_NEAR(edge.y, 1.0f - 4.0f / 341.0f, 1e-4f);
        CHECK(fit.perspective && fit.texel_world > 0.0f);
    }
    for (i = -1; i < 2; i += 2) { /* nonsense in, something sane out */
        const wgf_gfx_priv_shadow_fit_t silly = wgf_gfx_priv_shadow_fit_point(at, 0, (float)i * -1.0f, -1.0f, 0);
        CHECK(silly.texel_world > 0.0f && silly.depth_range > 0.0f);
    }
}

static int item_lights;   /* the lights the last frame's first part was lit by */
static int item_shadowed; /* and which of them shadow it */

/* A frame of `layer`, ended: how many casters went into its shadow maps (every layer's),
 * the layers drawn, and the parts the layer retained (drawn, or retained for their shadows). */
static int shadow_draws(wgf_actor_t layer, int *layers, int *kept)
{
    wgf_platform_priv_set_size(64, 64);
    wgf_platform_priv_headless_set_dpi_scale(1.0f);
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    if (kept != NULL) *kept = wgf_gfx_priv_layer3d_get_item_count();
    item_lights = wgf_gfx_priv_layer3d_get_item_lights(0);
    item_shadowed = wgf_gfx_priv_layer3d_get_item_shadowed(0);
    wgf_gfx_priv_end_frame();
    if (layers != NULL) *layers = wgf_gfx_priv_shadow_get_layers();
    return wgf_gfx_priv_shadow_get_casters();
}

static wgf_actor_t add_model(wgf_actor_t layer, wgf_mesh_t mesh, float x, float y, float z)
{
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_actor_set_position(model, x, y, z);
    wgf_actor_set_parent(model, layer);
    return model;
}

/* Casters of one mesh are one draw in a view, whatever sets them apart in the layer's order: the lights
 * that reach them, their materials, their colors, and others between them that the view doesn't have. */
static void test_casters_apart(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create();
    const wgf_actor_t spot = wgf_light_create(WGF_LIGHT_TYPE_SPOT);
    const wgf_mesh_t cube = wgf_mesh_create_cube(1, 1, 1), ball = wgf_mesh_create_sphere(0.5f, 6, 8);
    const wgf_material_t other = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    int i;
    wgf_actor_set_position(camera, 0, 20, 30);
    wgf_actor_look_at(camera, 0, 0, 0, 0, 1, 0);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    wgf_actor_set_position(spot, 0, 8, 0);
    wgf_actor_look_at(spot, 0, 0, 0, 0, 0, -1);
    wgf_light_set_range(spot, 20.0f);
    wgf_light_set_shadow_casting(spot, true);
    wgf_actor_set_parent(spot, layer);
    for (i = 0; i < 6; i++) { /* a lamp over each, that reaches it alone */
        const float x = (float)(i % 3) * 2.0f - 2.0f, z = i < 3 ? -1.0f : 1.0f;
        const wgf_actor_t lamp = wgf_light_create(WGF_LIGHT_TYPE_POINT);
        const wgf_actor_t model = add_model(layer, i % 2 == 0 ? cube : ball, x, 0.5f, z);
        wgf_actor_set_position(lamp, x, 1.5f, z);
        wgf_light_set_range(lamp, 0.8f);
        wgf_actor_set_parent(lamp, layer);
        if (i == 2) CHECK(wgf_model_set_material(model, 0, other));
        wgf_model_set_tint(model, wgf_color_make(255, (unsigned char)(40 * i), 0, 255));
        add_model(layer, i % 2 == 0 ? cube : ball, x, 0.5f, z + 14.0f); /* in the camera's view, not in the light's */
    }
    CHECK(shadow_draws(layer, NULL, NULL) == 6);
    CHECK(wgf_gfx_priv_shadow_get_draw_calls() == 2); /* the cubes, and the balls */
    wgf_resource_release(cube);
    wgf_resource_release(ball);
    wgf_resource_release(other);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
}

/* What the depth pass draws: the casters the light's map reaches, a run of alike ones (the
 * same mesh and primitive) a draw. */
static void test_casters(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create();
    const wgf_actor_t sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL), spot = wgf_light_create(WGF_LIGHT_TYPE_SPOT);
    const wgf_mesh_t cube = wgf_mesh_create_cube(1, 1, 1), plane = wgf_mesh_create_plane(20, 20, 0);
    wgf_actor_t floor, a, b, c, glass;
    int layers, kept;

    wgf_actor_set_position(camera, 0, 5, 12);
    wgf_actor_look_at(camera, 0, 0, 0, 0, 1, 0);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    wgf_actor_set_parent(sun, layer);
    wgf_actor_look_at(sun, -0.3f, -1.0f, -0.2f, 0, 1, 0); /* from the origin, down and away */
    floor = add_model(layer, plane, 0, 0, 0);
    a = add_model(layer, cube, -2, 1, 0);
    b = add_model(layer, cube, 0, 1, 0);
    c = add_model(layer, cube, 2, 1, 0);

    CHECK(shadow_draws(layer, &layers, &kept) == 0 && layers == 0 && kept == 4); /* no light casts: no pass */
    wgf_light_set_shadow_casting(sun, true);
    CHECK(shadow_draws(layer, &layers, NULL) == 4 && layers == 1); /* the floor and the three cubes */
    CHECK(wgf_gfx_priv_shadow_get_draw_calls() == 2);            /* the floor, and the cubes as one */
    wgf_model_set_shadow_casting(floor, false);
    CHECK(shadow_draws(layer, NULL, NULL) == 3); /* a floor that only receives */
    wgf_actor_set_visible(c, false);
    CHECK(shadow_draws(layer, NULL, &kept) == 2 && kept == 3); /* hidden: drawn nowhere, its shadow too */
    wgf_actor_set_visible(c, true);

    /* see-through parts don't cast: a blob shadow would double up */
    glass = add_model(layer, cube, 0, 3, 0);
    wgf_model_set_tint(glass, wgf_color_make(255, 255, 255, 100));
    CHECK(shadow_draws(layer, NULL, NULL) == 3);

    /* a map that isn't sampled is a pass for nothing */
    wgf_model_set_shadow_receiving(floor, false);
    wgf_model_set_shadow_receiving(a, false);
    wgf_model_set_shadow_receiving(b, false);
    wgf_model_set_shadow_receiving(c, false);
    wgf_model_set_shadow_receiving(glass, false);
    CHECK(shadow_draws(layer, &layers, NULL) == 0 && layers == 0);
    wgf_model_set_shadow_receiving(floor, true);

    /* two casting lights: a layer each, the casters drawn into both */
    wgf_actor_set_position(spot, 0, 8, 0);
    wgf_actor_look_at(spot, 0, 0, 0, 0, 0, -1);
    wgf_light_set_range(spot, 20.0f);
    wgf_light_set_shadow_casting(spot, true);
    wgf_actor_set_parent(spot, layer);
    CHECK(shadow_draws(layer, &layers, NULL) == 6 && layers == 2);
    CHECK(wgf_gfx_priv_shadow_get_draw_calls() == 2); /* the cubes as one draw a layer */
    /* a hidden light doesn't shine, so it doesn't cast anything */
    wgf_actor_set_visible(spot, false);
    CHECK(shadow_draws(layer, &layers, NULL) == 3 && layers == 1);

    /* culling retains a caster out of view whose shadow could fall into it -- the sun shines
       down, so a cube high above the view throws its shadow into it -- and drops one whose
       shadow can't */
    {
        const wgf_actor_t high = add_model(layer, cube, 0, 40, 0), aside = add_model(layer, cube, 200, 1, 0);
        CHECK(shadow_draws(layer, NULL, &kept) == 4 && kept == 6); /* floor, 3 cubes, glass, and high's shadow */
        wgf_model_set_shadow_casting(high, false);
        CHECK(shadow_draws(layer, NULL, &kept) == 3 && kept == 5); /* one that doesn't cast: culled as any */
        (void)aside;
    }

    wgf_resource_release(cube);
    wgf_resource_release(plane);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
}

/* A view whose casters all stand as they did isn't drawn again; one that changed is, alone. */
static void test_still(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create();
    const wgf_actor_t lamp = wgf_light_create(WGF_LIGHT_TYPE_POINT);
    const wgf_mesh_t cube = wgf_mesh_create_cube(0.2f, 0.2f, 0.2f), plane = wgf_mesh_create_plane(20, 20, 0);
    wgf_actor_t floor, left, right;
    wgf_actor_set_position(camera, 0, 5, 12);
    wgf_actor_look_at(camera, 0, 0, 0, 0, 1, 0);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    wgf_actor_set_position(lamp, 0, 2, 0);
    wgf_light_set_range(lamp, 8);
    wgf_light_set_shadow_casting(lamp, true);
    wgf_actor_set_parent(lamp, layer);
    floor = add_model(layer, plane, 0, 0, 0);
    wgf_model_set_shadow_casting(floor, false);
    left = add_model(layer, cube, -3, 2, 0);
    right = add_model(layer, cube, 3, 2, 0);
    CHECK(shadow_draws(layer, NULL, NULL) == 2 && wgf_gfx_priv_shadow_get_draw_calls() == 2);
    CHECK(shadow_draws(layer, NULL, NULL) == 2 && wgf_gfx_priv_shadow_get_draw_calls() == 0); /* both retained */
    wgf_light_set_intensity(lamp, 3); /* a flicker isn't a move, and neither is the camera's */
    wgf_actor_set_position(camera, 0.5f, 5, 12);
    wgf_actor_snap(camera);
    CHECK(shadow_draws(layer, NULL, NULL) == 2 && wgf_gfx_priv_shadow_get_draw_calls() == 0);
    wgf_actor_set_position(right, 3, 2.1f, 0);
    wgf_actor_snap(right);
    CHECK(shadow_draws(layer, NULL, NULL) == 2 && wgf_gfx_priv_shadow_get_draw_calls() == 1); /* its view alone */
    wgf_actor_set_visible(left, false);
    CHECK(shadow_draws(layer, NULL, NULL) == 1 && wgf_gfx_priv_shadow_get_draw_calls() == 0); /* cleared alone */
    wgf_actor_set_visible(left, true);
    CHECK(shadow_draws(layer, NULL, NULL) == 2 && wgf_gfx_priv_shadow_get_draw_calls() == 1);
    wgf_light_set_shadow_map_size(lamp, 1024); /* another map: every view */
    CHECK(shadow_draws(layer, NULL, NULL) == 2 && wgf_gfx_priv_shadow_get_draw_calls() == 2);
    wgf_actor_set_position(lamp, 0, 2.1f, 0);
    wgf_actor_snap(lamp);
    CHECK(shadow_draws(layer, NULL, NULL) == 2 && wgf_gfx_priv_shadow_get_draw_calls() == 2);
    wgf_resource_release(cube);
    wgf_resource_release(plane);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
}

/* A layer's 16 casting lights, of which a part is shadowed by the strongest of its own that cast, as many as
 * its model is set to; and a light that starts or stops casting leaves the others' maps as they are. */
static void test_many(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create();
    const wgf_mesh_t cube = wgf_mesh_create_cube(0.2f, 0.2f, 0.2f);
    wgf_actor_t model, lamps[20];
    int layers, i, shadowed;
    wgf_actor_set_position(camera, 0, 5, 12);
    wgf_actor_look_at(camera, 0, 0, 0, 0, 1, 0);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    model = add_model(layer, cube, 0, 0, 0);
    CHECK(wgf_model_get_max_shadows(model) == 4 && wgf_model_get_max_shadows(0) == 0);
    CHECK(wgf_model_set_max_shadows(model, 20) && wgf_model_get_max_shadows(model) == 8);
    CHECK(wgf_model_set_max_shadows(model, -1) && wgf_model_get_max_shadows(model) == 0);
    CHECK(!wgf_model_set_max_shadows(camera, 2) && wgf_model_set_max_shadows(model, 4));
    CHECK(wgf_model_get_max_lights(model) == 8 && wgf_model_get_max_lights(0) == 0);
    CHECK(wgf_model_set_max_lights(model, 20) && wgf_model_get_max_lights(model) == 16);
    CHECK(wgf_model_set_max_lights(model, -1) && wgf_model_get_max_lights(model) == 0);
    CHECK(!wgf_model_set_max_lights(camera, 2) && wgf_model_set_max_lights(model, 8));
    for (i = 0; i < 20; i++) { /* the later, the nearer, and so the stronger */
        lamps[i] = wgf_light_create(WGF_LIGHT_TYPE_POINT);
        wgf_light_set_range(lamps[i], 10);
        wgf_actor_set_position(lamps[i], 0.01f * (float)i, 5.0f - 0.2f * (float)i, 0);
        wgf_light_set_shadow_casting(lamps[i], true);
        wgf_actor_set_parent(lamps[i], layer);
    }
    (void)shadow_draws(layer, &layers, NULL);
    CHECK(layers == 16 && item_lights == 8);
    wgf_model_set_max_lights(model, 5); /* the strongest 5: the last 5, of which the last 4 don't cast */
    (void)shadow_draws(layer, NULL, NULL);
    CHECK(item_lights == 5 && item_shadowed == 0x10);
    wgf_model_set_max_lights(model, 0);
    (void)shadow_draws(layer, NULL, NULL);
    CHECK(item_lights == 0 && item_shadowed == 0);
    wgf_model_set_max_lights(model, 8);
    (void)shadow_draws(layer, NULL, NULL);
    /* its 8 are the last 8, of which the last 4 don't cast, past the 16: the 4 before them shadow it */
    shadowed = item_shadowed;
    CHECK(shadowed == 0xF0);
    /* those four raised: they cast, and are the ones that shadow it */
    for (i = 16; i < 20; i++) CHECK(wgf_light_get_priority(lamps[i]) == 0 && wgf_light_set_priority(lamps[i], 1));
    (void)shadow_draws(layer, &layers, NULL);
    CHECK(layers == 16 && item_lights == 8 && item_shadowed == 0x0F);
    for (i = 16; i < 20; i++) wgf_light_set_priority(lamps[i], 0);
    CHECK(!wgf_light_set_priority(model, 1) && wgf_light_get_priority(model) == 0);
    (void)shadow_draws(layer, NULL, NULL);
    CHECK(item_shadowed == 0xF0);
    wgf_model_set_max_shadows(model, 2);
    (void)shadow_draws(layer, NULL, NULL);
    CHECK(item_shadowed == 0x30);
    wgf_model_set_max_shadows(model, 0);
    CHECK(shadow_draws(layer, NULL, NULL) > 0 && item_shadowed == 0);
    /* each map retained; one light stops, and another starts in its layer: its map alone is drawn */
    CHECK(shadow_draws(layer, NULL, NULL) > 0 && wgf_gfx_priv_shadow_get_draw_calls() == 0);
    wgf_light_set_shadow_casting(lamps[0], false);
    CHECK(shadow_draws(layer, &layers, NULL) > 0 && layers == 16 && wgf_gfx_priv_shadow_get_draw_calls() == 1);
    for (i = 1; i < 14; i++) wgf_light_set_shadow_casting(lamps[i], false);
    CHECK(shadow_draws(layer, &layers, NULL) > 0 && layers == 6 && wgf_gfx_priv_shadow_get_draw_calls() == 3);
    wgf_light_set_shadow_casting(lamps[15], false);
    CHECK(shadow_draws(layer, &layers, NULL) > 0 && layers == 5 && wgf_gfx_priv_shadow_get_draw_calls() == 0);
    /* half of it to spare for a while: a smaller map, drawn whole once */
    for (i = 0; i < 400; i++) (void)shadow_draws(layer, NULL, NULL);
    CHECK(shadow_draws(layer, &layers, NULL) > 0 && layers == 5 && wgf_gfx_priv_shadow_get_draw_calls() == 0);
    wgf_resource_release(cube);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
}

/* A point light: one layer of the map for its six views, a caster drawn into the views it is in; one out
 * of the camera's view retained where its shadow, away from the light, may reach it. And lights past the
 * reach of the view left out, so a layer may have more of them than one draw considers. */
static void test_point(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create();
    const wgf_actor_t lamp = wgf_light_create(WGF_LIGHT_TYPE_POINT);
    const wgf_mesh_t cube = wgf_mesh_create_cube(0.2f, 0.2f, 0.2f), plane = wgf_mesh_create_plane(20, 20, 0);
    wgf_actor_t floor, box, behind, last;
    int layers, kept, i;
    wgf_actor_set_position(camera, 0, 5, 12);
    wgf_actor_look_at(camera, 0, 0, 0, 0, 1, 0);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    wgf_actor_set_position(lamp, 0, 2, 0);
    wgf_light_set_range(lamp, 8);
    wgf_light_set_shadow_casting(lamp, true);
    wgf_actor_set_parent(lamp, layer);
    floor = add_model(layer, plane, 0, 0, 0);
    wgf_model_set_shadow_casting(floor, false);
    box = add_model(layer, cube, 0, 1, 0);
    CHECK(shadow_draws(layer, &layers, NULL) == 1 && layers == 1); /* straight under it: the one view */
    wgf_actor_set_position(box, 1, 1, 0);
    wgf_actor_snap(box);
    CHECK(shadow_draws(layer, &layers, NULL) == 2 && layers == 1); /* between two: both */
    wgf_actor_set_position(box, 30, 1, 0);
    wgf_actor_snap(box);
    CHECK(shadow_draws(layer, NULL, &kept) == 0 && kept == 1); /* past its reach */
    wgf_actor_set_position(box, 1, 1, 0);
    wgf_actor_snap(box);
    /* behind the camera, in the lamp's reach: retained while any of that is in view, whichever way its
       shadow falls, so the camera's moves don't change what the map has */
    behind = add_model(layer, cube, 0, 5, 18);
    wgf_actor_set_position(lamp, 0, 5.5f, 20);
    wgf_actor_snap(lamp);
    (void)shadow_draws(layer, NULL, &kept);
    CHECK(kept == 3);
    wgf_actor_set_position(lamp, 0, 5, 30);
    wgf_actor_set_position(behind, 0, 5, 29);
    wgf_actor_snap(lamp);
    wgf_actor_snap(behind);
    (void)shadow_draws(layer, NULL, &kept);
    CHECK(kept == 2);
    wgf_actor_destroy(behind, WGF_ACTOR_DESTROY_CHILDREN);
    /* 300 lights away from the view, then one in it, which lights the floor */
    wgf_actor_destroy(lamp, WGF_ACTOR_DESTROY_CHILDREN);
    for (i = 0; i < 300; i++) {
        last = wgf_light_create(WGF_LIGHT_TYPE_POINT);
        wgf_light_set_range(last, 3);
        wgf_actor_set_position(last, 100 + (float)i, 0, 0);
        wgf_actor_set_parent(last, layer);
    }
    (void)shadow_draws(layer, NULL, NULL);
    CHECK(item_lights == 0);
    last = wgf_light_create(WGF_LIGHT_TYPE_POINT);
    wgf_light_set_range(last, 3);
    wgf_actor_set_position(last, 0, 1, 0);
    wgf_actor_set_parent(last, layer);
    (void)shadow_draws(layer, NULL, NULL);
    CHECK(item_lights == 1);
    wgf_resource_release(cube);
    wgf_resource_release(plane);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
}

/* A glTF file's root's shadow settings apply to its whole tree: a file of a "body" showing a
 * triangle and an "arm" under it showing it too, its buffer in its own text (a data URI). */
static void test_file_root(void)
{
    static const char gltf[] =
        "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
        "\"nodes\":[{\"name\":\"body\",\"mesh\":0,\"children\":[1]},"
        "{\"name\":\"arm\",\"mesh\":0,\"translation\":[0,1,0]}],"
        "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}],"
        "\"buffers\":[{\"uri\":\"data:application/octet-stream;base64,"
        "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA\",\"byteLength\":36}],"
        "\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],"
        "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","
        "\"min\":[0,0,0],\"max\":[1,1,0]}]}";
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create();
    const wgf_actor_t sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    const wgf_mesh_t plane = wgf_mesh_create_plane(20, 20, 0);
    const wgf_fs_task_t write =
        wgf_fs_write("shadow-test/two.gltf", (const unsigned char *)gltf, (int)sizeof(gltf) - 1);
    const double start = wgf_time_get_seconds();
    wgf_actor_t floor, root;
    wgf_mesh_t file;
    while (wgf_fs_task_get_status(write) == WGF_FS_TASK_STATUS_PENDING && wgf_time_get_seconds() - start < 10.0) {
        wgf_core_priv_update();
    }
    wgf_fs_task_destroy(write);
    file = wgf_mesh_create("shadow-test/two.gltf");
    wgf_actor_set_position(camera, 0, 5, 12);
    wgf_actor_look_at(camera, 0, 0, 0, 0, 1, 0);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    wgf_actor_set_parent(sun, layer);
    wgf_actor_look_at(sun, -0.3f, -1.0f, -0.2f, 0, 1, 0);
    wgf_light_set_shadow_casting(sun, true);
    floor = add_model(layer, plane, 0, 0, 0);
    root = add_model(layer, file, 0, 1, 0);
    while (wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - start < 30.0) {
        wgf_core_priv_update();
    }
    CHECK(wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_READY && wgf_actor_find(root, "body/arm") != 0);
    CHECK(shadow_draws(layer, NULL, NULL) == 3); /* the floor, the body, and the arm */
    wgf_model_set_shadow_casting(root, false);
    CHECK(shadow_draws(layer, NULL, NULL) == 1); /* the root's off: its tree's off, the floor alone */
    wgf_model_set_shadow_casting(root, true);
    wgf_model_set_shadow_casting(wgf_actor_find(root, "body/arm"), false);
    CHECK(shadow_draws(layer, NULL, NULL) == 2); /* a node's own setting: that node alone */
    wgf_model_set_shadow_receiving(floor, false);
    wgf_model_set_shadow_receiving(root, false);
    CHECK(shadow_draws(layer, NULL, NULL) == 0); /* nothing receives, the tree's parts by their root: no pass */
    wgf_model_set_shadow_receiving(root, true);
    CHECK(shadow_draws(layer, NULL, NULL) == 2); /* the tree's parts receive again */
    /* its light layers its root's, and a node's own; left out of a light, it still casts that light's shadow */
    wgf_model_set_light_layer(root, 4);
    CHECK(wgf_model_get_light_layer(wgf_actor_find(root, "body")) == 4);
    wgf_model_set_light_layer(wgf_actor_find(root, "body/arm"), 8);
    CHECK(wgf_model_get_light_layer(wgf_actor_find(root, "body/arm")) == 8 && wgf_model_get_light_layer(root) == 4);
    {
        const int casters = shadow_draws(layer, NULL, NULL);
        wgf_model_set_shadow_receiving(floor, true);
        wgf_light_set_light_mask(sun, 1); /* the floor alone */
        CHECK(shadow_draws(layer, NULL, NULL) == casters && casters == 2);
        wgf_light_set_light_mask(sun, -1);
        wgf_model_set_shadow_receiving(floor, false);
    }
    /* its nodes' count its root's, and a node's own */
    wgf_model_set_max_shadows(root, 7);
    CHECK(wgf_model_get_max_shadows(wgf_actor_find(root, "body")) == 7);
    wgf_model_set_max_shadows(wgf_actor_find(root, "body/arm"), 1);
    CHECK(wgf_model_get_max_shadows(wgf_actor_find(root, "body/arm")) == 1 && wgf_model_get_max_shadows(root) == 7);
    wgf_model_set_max_lights(root, 3);
    wgf_model_set_max_lights(wgf_actor_find(root, "body/arm"), 1);
    CHECK(wgf_model_get_max_lights(wgf_actor_find(root, "body")) == 3 &&
          wgf_model_get_max_lights(wgf_actor_find(root, "body/arm")) == 1);
    wgf_resource_release(plane);
    wgf_resource_release(file);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
}

/* A blob in place of a model's meshes (wgf_model_set_shadow_shape): one caster for a file's
 * whole tree, and one for a model of a mesh; none where casting is off. test_file_root's file. */
static void test_blob(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create();
    const wgf_actor_t sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    const wgf_mesh_t plane = wgf_mesh_create_plane(20, 20, 0), cube_mesh = wgf_mesh_create_cube(1, 1, 1);
    const wgf_mesh_t file = wgf_mesh_create("shadow-test/two.gltf");
    const double start = wgf_time_get_seconds();
    wgf_actor_t root, cube;
    wgf_actor_set_position(camera, 0, 5, 12);
    wgf_actor_look_at(camera, 0, 0, 0, 0, 1, 0);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    wgf_actor_set_parent(sun, layer);
    wgf_actor_look_at(sun, -0.3f, -1.0f, -0.2f, 0, 1, 0);
    wgf_light_set_shadow_casting(sun, true);
    (void)add_model(layer, plane, 0, 0, 0);
    root = add_model(layer, file, -2, 1, 0);
    cube = add_model(layer, cube_mesh, 2, 1, 0);
    while (wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - start < 30.0) {
        wgf_core_priv_update();
    }
    CHECK(wgf_model_get_shadow_shape(root) == WGF_SHADOW_SHAPE_MESH); /* the default */
    CHECK(shadow_draws(layer, NULL, NULL) == 4);                     /* the floor, the body, the arm, the cube */
    CHECK(wgf_model_set_shadow_shape(root, WGF_SHADOW_SHAPE_BLOB) &&
          wgf_model_get_shadow_shape(root) == WGF_SHADOW_SHAPE_BLOB);
    CHECK(shadow_draws(layer, NULL, NULL) == 3); /* the floor, the file's one blob, the cube */
    CHECK(wgf_model_set_shadow_shape(cube, WGF_SHADOW_SHAPE_BLOB));
    CHECK(shadow_draws(layer, NULL, NULL) == 3);       /* the floor and two blobs */
    CHECK(wgf_gfx_priv_shadow_get_draw_calls() == 2); /* the floor, and the blobs as one */
    /* its own radius, 0 for its size at rest, and its strength: 0 doesn't cast it */
    CHECK(wgf_model_get_shadow_blob_radius(cube) == 0.0f && wgf_model_get_shadow_blob_strength(cube) == 0.6f);
    CHECK(wgf_model_set_shadow_blob_radius(cube, 1.5f) && wgf_model_get_shadow_blob_radius(cube) == 1.5f);
    CHECK(wgf_model_set_shadow_blob_strength(cube, 7.0f) && wgf_model_get_shadow_blob_strength(cube) == 1.0f);
    CHECK(shadow_draws(layer, NULL, NULL) == 3 && wgf_gfx_priv_shadow_get_draw_calls() == 2); /* as one still */
    CHECK(wgf_model_set_shadow_blob_strength(cube, 0.0f) && shadow_draws(layer, NULL, NULL) == 2);
    CHECK(wgf_model_set_shadow_blob_strength(cube, 0.5f) && shadow_draws(layer, NULL, NULL) == 3);
    CHECK(!wgf_model_set_shadow_blob_radius(cube, -1.0f) && !wgf_model_set_shadow_blob_radius(cube, NAN) &&
          !wgf_model_set_shadow_blob_strength(cube, INFINITY) && wgf_model_get_shadow_blob_radius(cube) == 1.5f &&
          wgf_model_get_shadow_blob_strength(cube) == 0.5f);
    wgf_model_set_shadow_casting(root, false);
    CHECK(shadow_draws(layer, NULL, NULL) == 2); /* casting off: no blob either */
    wgf_model_set_shadow_casting(root, true);
    wgf_log_set_level(WGF_LOG_LEVEL_ERROR); /* the refusals warn, on purpose */
    CHECK(!wgf_model_set_shadow_shape(cube, (wgf_shadow_shape_t)2) &&
          wgf_model_get_shadow_shape(cube) == WGF_SHADOW_SHAPE_BLOB);
    CHECK(!wgf_model_set_shadow_shape(camera, WGF_SHADOW_SHAPE_BLOB) &&
          wgf_model_get_shadow_shape(camera) == WGF_SHADOW_SHAPE_MESH);
    CHECK(!wgf_model_set_shadow_blob_radius(camera, 1.0f) && wgf_model_get_shadow_blob_radius(camera) == 0.0f &&
          !wgf_model_set_shadow_blob_strength(camera, 1.0f) && wgf_model_get_shadow_blob_strength(camera) == 0.0f);
    wgf_log_set_level(WGF_LOG_LEVEL_INFO);
    CHECK(wgf_model_set_shadow_shape(root, WGF_SHADOW_SHAPE_MESH) && shadow_draws(layer, NULL, NULL) == 4);
    wgf_resource_release(plane);
    wgf_resource_release(cube_mesh);
    wgf_resource_release(file);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
}

/* A layer's shaders built ahead: as it is, and for what may change; each once, and all of them in a few frames. */
static void test_prepare(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create();
    const wgf_mesh_t cube = wgf_mesh_create_cube(1, 1, 1);
    const wgf_actor_t model = add_model(layer, cube, 0, 0, 0);
    int i;
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    wgf_actor_set_enabled(model, false); /* a disabled one counts */
    CHECK(wgf_layer3d_prepare_shaders(model, 0) == 0 && wgf_render_get_waiting_count() == 0);
    wgf_model_set_max_shadows(model, 0); /* none of the shadows' for it */
    CHECK(wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_SHADOWS) == 1);
    wgf_model_set_max_shadows(model, 4);
    CHECK(wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_NONE) == 0 && wgf_render_get_waiting_count() == 1);
    CHECK(wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_HIGHLIGHTS) == 2);
    CHECK(wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_SHADOWS) == 3);
    CHECK(wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_HIGHLIGHTS | WGF_LAYER3D_CHANGE_SHADOWS) == 6);
    CHECK(wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_DECALS) == 0); /* not enabled */
    CHECK(wgf_render_get_waiting_count() == 12);
    for (i = 0; i < 12 && wgf_render_get_waiting_count() > 0; i++) (void)shadow_draws(layer, NULL, NULL);
    CHECK(wgf_render_get_waiting_count() == 0);
    CHECK(wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_HIGHLIGHTS) == 0);
    wgf_resource_release(cube);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
}

int main(void)
{
    wgf_core_priv_init();
    wgf_gfx_priv_enable_gltf();
    wgf_gfx_priv_enable_shadows();
    CHECK(wgf_gfx_priv_start());
    wgf_log_set_level(WGF_LOG_LEVEL_ERROR); /* the refusals warn on purpose */
    test_state();
    test_prepare();
    wgf_log_set_level(WGF_LOG_LEVEL_INFO);
    test_fit();
    test_fit_spot();
    test_fit_point();
    test_casters();
    test_casters_apart();
    test_point();
    test_still();
    test_many();
    test_file_root();
    test_blob();
    wgf_gfx_priv_stop();
    wgf_core_priv_shutdown();
    printf("%s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
