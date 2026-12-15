#include <math.h>
#include <stdio.h>
#include <string.h>

#include "wgf_actor.h"
#include "wgf_arcade3d.h"
#include "wgf_collider.h"
#include "wgf_component.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_priv.h"
#include "wgf_ecs_enable_priv.h"
#include "wgf_layer3d.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_platform_priv.h"
#include "wgf_resource.h"
#include "wgf_world.h"
#include "render/wgf_gfx_render_priv.h"

/* A 3D arcade body with a capsule on a mesh collider: a small level of models made in code (a floor,
 * a low step and a high one, a 30 degree ramp, a 60 degree slope, and a wall) under one actor whose
 * collider is a mesh. The capsule (radius 0.35, height 1.8, step height 0.4) lands and stands; steps
 * up the low step and stays off the high one; walks up the ramp and is stopped by the slope; walks
 * off the step staying grounded; slides along the wall. Two stairs of the ARPG suite's kit, in
 * their shapes: one of boards with open risers (a board's underside over the next riser, which reads
 * as a ceiling), and one of chamfered risers (a riser's top bevelled steeper than the max slope), each
 * of 0.375 steps, climbed to the top. cast_ray and overlap_sphere meet the mesh, and the settings and
 * their refusals. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static int near(float a, float b, float within)
{
    return fabsf(a - b) <= within;
}

static void ticks(int n)
{
    int i;
    for (i = 0; i < n; i++) wgf_core_priv_part_tick(1.0f / 60.0f);
}

/* A model of `mesh` under `level` at x, y, z. */
static void piece(wgf_actor_t level, wgf_mesh_t mesh, float x, float y, float z)
{
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_resource_release(mesh);
    wgf_actor_set_position(model, x, y, z);
    wgf_actor_set_parent(model, level);
}

/* A quad of two triangles, a to b to c to d counter-clockwise seen from its front, both faces. */
static void quad(wgf_actor_t level, const float a[3], const float b[3], const float c[3], const float d[3])
{
    const float p[12] = {a[0], a[1], a[2], b[0], b[1], b[2], c[0], c[1], c[2], d[0], d[1], d[2]};
    const int i[12] = {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2};
    piece(level, wgf_mesh_create_triangles(p, 12, NULL, 0, NULL, 0, i, 12), 0, 0, 0);
}

/* The hero walking along +z from z0 at x for `ticks` ticks: the highest its centre rose. */
static float climb(wgf_actor_t hero, float x, float z0, int count)
{
    float top = 0.0f;
    int i;
    wgf_actor_set_position(hero, x, 0.9f, z0);
    wgf_arcade3d_set_velocity(hero, 0, 0, 0);
    for (i = 0; i < count; i++) {
        wgf_arcade3d_set_velocity(hero, 0, wgf_arcade3d_get_velocity(hero).y, 3);
        ticks(1);
        if (wgf_actor_get_position(hero).y > top) top = wgf_actor_get_position(hero).y;
    }
    return top;
}

/* A slope of two triangles, its low edge from (x0, 0, z0) to (x1, 0, z1), rising by `rise` over
 * `run` along (dx, dz). */
static void slope(wgf_actor_t level, float x0, float z0, float x1, float z1, float dx, float dz, float run, float rise)
{
    const float p[12] = {x0, 0, z0, x1, 0, z1, x1 + dx * run, rise, z1 + dz * run, x0 + dx * run, rise, z0 + dz * run};
    const int i[12] = {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2}; /* both faces */
    piece(level, wgf_mesh_create_triangles(p, 12, NULL, 0, NULL, 0, i, 12), 0, 0, 0);
}

int main(void)
{
    wgf_actor_t layer, level, hero;
    float hits[7];
    wgf_actor_t met[4];
    int i;

    wgf_core_priv_init();
    wgf_ecs_priv_enable_arcade3d();
    wgf_platform_priv_set_size(320, 240);
    expect(wgf_gfx_priv_start(), "gfx starts");
    layer = wgf_layer3d_create();
    level = wgf_actor_create();
    wgf_actor_set_parent(level, layer);
    piece(level, wgf_mesh_create_cube(40, 1, 40), 0, -0.5f, 0);   /* the floor: its top at 0 */
    piece(level, wgf_mesh_create_cube(2, 0.3f, 2), 5, 0.15f, 0);   /* a low step, 0.3 */
    piece(level, wgf_mesh_create_cube(2, 0.6f, 2), 5, 0.3f, 6);    /* a high step, 0.6 */
    piece(level, wgf_mesh_create_cube(1, 4, 12), -12, 2, 10);      /* a wall along z at x = -12 */
    slope(level, -2, -1, -2, 1, -1, 0, 4, 4 * tanf(0.5235988f));   /* 30 degrees, rising along -x */
    slope(level, -1, -3, 1, -3, 0, -1, 2, 2 * tanf(1.0471976f));   /* 60 degrees, rising along -z */
    for (i = 0; i < 4; i++) { /* boards, 0.1875 thick, open risers of 0.375, along +z at x = 12 */
        const float top = 0.375f * (float)(i + 1);
        piece(level, wgf_mesh_create_cube(2, 0.1875f, 0.6f), 12, top - 0.09375f, 2 + 0.5f * (float)i);
    }
    piece(level, wgf_mesh_create_cube(2, 1.5f, 3), 12, 0.75f, 5.2f); /* the landing at the top */
    for (i = 0; i < 4; i++) { /* chamfered risers at x = 16: 0.3 up, then 0.075 more over 0.0675 */
        const float y = 0.375f * (float)i, z = 2 + 0.5f * (float)i;
        const float r0[3] = {15, y, z}, r1[3] = {17, y, z}, r2[3] = {17, y + 0.3f, z}, r3[3] = {15, y + 0.3f, z};
        const float c2[3] = {17, y + 0.375f, z + 0.0675f}, c3[3] = {15, y + 0.375f, z + 0.0675f};
        const float t2[3] = {17, y + 0.375f, z + 0.5f}, t3[3] = {15, y + 0.375f, z + 0.5f};
        quad(level, r0, r1, r2, r3);  /* the riser, facing -z */
        quad(level, r3, r2, c2, c3);  /* its chamfer */
        quad(level, c3, c2, t2, t3);  /* the tread */
    }
    piece(level, wgf_mesh_create_cube(2, 1.5f, 3), 16, 0.75f, 5.5f); /* the landing at the top */
    wgf_actor_add_component(level, WGF_COMPONENT_COLLIDER);
    expect(wgf_collider_set_mesh(level) && wgf_collider_get_shape(level) == WGF_COLLIDER_SHAPE_MESH, "a mesh collider");

    hero = wgf_actor_create();
    wgf_actor_set_parent(hero, layer);
    wgf_actor_set_position(hero, 0, 2, 0);
    wgf_actor_add_component(hero, WGF_COMPONENT_ARCADE3D);
    expect(wgf_arcade3d_get_shape(hero) == WGF_ARCADE3D_SHAPE_BOX &&
               near(wgf_arcade3d_get_max_slope(hero), 0.785398f, 1e-4f) &&
               wgf_arcade3d_get_step_height(hero) == 0 && wgf_arcade3d_get_capsule(hero).x == 0,
           "a box by default, a 45 degree slope, no step");
    expect(wgf_arcade3d_set_capsule(hero, 0.35f, 1.8f) && wgf_arcade3d_get_shape(hero) == WGF_ARCADE3D_SHAPE_CAPSULE &&
               near(wgf_arcade3d_get_capsule(hero).y, 1.8f, 1e-6f) && wgf_arcade3d_set_step_height(hero, 0.4f) &&
               wgf_arcade3d_set_gravity(hero, 20),
           "a capsule, its step height, gravity");
    expect(!wgf_arcade3d_set_capsule(hero, 0.5f, 0.9f) && !wgf_arcade3d_set_capsule(hero, 0, 1) &&
               !wgf_arcade3d_set_capsule(hero, NAN, 2) && !wgf_arcade3d_set_step_height(hero, -1) &&
               !wgf_arcade3d_set_max_slope(hero, 2.0f) && !wgf_arcade3d_set_max_slope(hero, NAN),
           "a height under twice the radius, no radius, a step below 0, a slope past upright refused");

    /* lands, stands */
    ticks(60);
    expect(near(wgf_actor_get_position(hero).y, 0.9f, 0.01f) && wgf_arcade3d_is_grounded(hero) &&
               near(wgf_arcade3d_get_ground_normal(hero).y, 1, 1e-4f) && wgf_arcade3d_get_blocked(hero).y == -1,
           "landed on the floor: its centre 0.9 up, grounded, the ground level");
    ticks(30);
    expect(near(wgf_actor_get_position(hero).y, 0.9f, 0.01f) && wgf_arcade3d_get_air_time(hero) == 0, "it stands");

    /* up the low step, onto it */
    wgf_arcade3d_set_velocity(hero, 4, 0, 0);
    for (i = 0; i < 120 && wgf_actor_get_position(hero).x < 5; i++) ticks(1);
    expect(wgf_actor_get_position(hero).x >= 5 && near(wgf_actor_get_position(hero).y, 1.2f, 0.02f) &&
               wgf_arcade3d_is_grounded(hero),
           "stepped up the 0.3 step, standing on it");
    /* off its far side, down, grounded all the way */
    {
        int airborne = 0;
        for (i = 0; i < 60; i++) {
            ticks(1);
            if (!wgf_arcade3d_is_grounded(hero)) airborne++;
        }
        expect(wgf_actor_get_position(hero).x > 7 && near(wgf_actor_get_position(hero).y, 0.9f, 0.02f) && airborne == 0,
               "stepped down off it, grounded each tick");
    }
    /* the high step stops it */
    wgf_actor_set_position(hero, 5, 0.9f, 3);
    wgf_arcade3d_set_velocity(hero, 0, 0, 4);
    ticks(90);
    expect(wgf_actor_get_position(hero).z < 4.66f && near(wgf_actor_get_position(hero).y, 0.9f, 0.02f) &&
               wgf_arcade3d_get_blocked(hero).z == 1 && near(wgf_arcade3d_get_velocity(hero).z, 0, 1e-4f),
           "the 0.6 step is a wall: stopped before it, its velocity that way stopped");

    /* up the ramp */
    wgf_actor_set_position(hero, 0, 0.9f, 0);
    wgf_arcade3d_set_velocity(hero, -3, 0, 0);
    ticks(80); /* 4 along: 2 up its slope */
    {
        const float x = wgf_actor_get_position(hero).x, y = wgf_actor_get_position(hero).y;
        const float ground = (-2 - x) * tanf(0.5235988f);
        expect(x < -3 && y > 0.9f + ground * 0.8f && wgf_arcade3d_is_grounded(hero) &&
                   wgf_arcade3d_get_ground_normal(hero).x > 0.4f,
               "walked up the 30 degree ramp, grounded, the ground tilted");
    }
    /* the steep slope stops it */
    wgf_actor_set_position(hero, 0, 0.9f, 0);
    wgf_arcade3d_set_velocity(hero, 0, 0, -3);
    ticks(90);
    expect(wgf_actor_get_position(hero).y < 1.3f && wgf_actor_get_position(hero).z > -3.5f,
           "the 60 degree slope is a wall: it doesn't climb it");

    /* along the wall: into it at an angle, sliding */
    wgf_actor_set_position(hero, -10, 0.9f, 6);
    for (i = 0; i < 60; i++) { /* held, as a key is */
        wgf_arcade3d_set_velocity(hero, -3, wgf_arcade3d_get_velocity(hero).y, 3);
        ticks(1);
    }
    expect(near(wgf_actor_get_position(hero).x, -11.15f, 0.03f) && wgf_actor_get_position(hero).z > 8.5f &&
               wgf_arcade3d_get_blocked(hero).x == -1,
           "slid along the wall, held off it by its radius");

    /* the kit's two awkward stairs */
    expect(climb(hero, 12, 0.5f, 150) > 1.5f + 0.9f - 0.02f, "up the stair of boards with open risers to its landing");
    expect(climb(hero, 16, 0.5f, 150) > 1.5f + 0.9f - 0.02f, "up the stair of chamfered risers to its landing");

    /* the queries meet the mesh */
    expect(wgf_collider_cast_ray(layer, 5, 5, 0, 0, -1, 0, 10, -1, met, 4, hits, 7) == 1 && met[0] == level &&
               near(hits[1], 0.3f, 1e-4f) && near(hits[4], 1, 1e-4f) && near(hits[6], 4.7f, 1e-4f),
           "a ray down meets the low step's top: its point, its normal, its distance");
    expect(wgf_collider_overlap_sphere(layer, 0, 0.2f, 0, 0.25f, -1, met, 4) == 1 && met[0] == level &&
               wgf_collider_overlap_sphere(layer, 0, 2, 0, 0.25f, -1, met, 4) == 0,
           "a sphere touching the floor overlaps the mesh; one above it doesn't");

    { /* the dump names the mesh and the capsule as a scene file's lines do */
        const char *dumped = wgf_world_dump();
        expect(strstr(dumped, "collider mesh=true") != NULL &&
                   strstr(dumped, "arcade3d capsule=0.349999994,1.79999995") != NULL &&
                   strstr(dumped, "step_height=0.400000006") != NULL,
               "the dump: collider mesh=true, arcade3d capsule= with its step height");
    }

    wgf_world_clear();
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_gfx_priv_stop();
    wgf_core_priv_shutdown();
    if (failures == 0) printf("wgf_ecs_capsule_test: all passed\n");
    return failures == 0 ? 0 : 1;
}
