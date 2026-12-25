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
 * their refusals. And one that stands, whose ticks are passed by while nothing changes, answers whatever
 * does: a push, a door, a lift, a floor gone, its settings. And one keeps the triangles near it from tick to
 * tick, and goes where one that doesn't does. */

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

static wgf_actor_t box(wgf_actor_t parent, float x, float y, float z, float w, float h, float d)
{
    const wgf_actor_t actor = wgf_actor_create();
    wgf_actor_set_parent(actor, parent);
    wgf_actor_set_position(actor, x, y, z);
    wgf_actor_add_component(actor, WGF_COMPONENT_COLLIDER);
    wgf_collider_set_box(actor, w, h, d);
    return actor;
}

/* One standing on the level's floor, then on a box: each thing that changes under it, or at it. */
static void standing(wgf_actor_t layer, wgf_actor_t level, wgf_actor_t hero)
{
    wgf_actor_t door, lift;
    wgf_vec3_t at;
    int cells[1] = {1};
    int i;
    wgf_arcade3d_set_velocity(hero, 0, 0, 0);
    wgf_actor_set_position(hero, -8, 0.9f, 10);
    ticks(120);
    at = wgf_actor_get_position(hero);
    ticks(120);
    expect(wgf_actor_get_position(hero).x == at.x && wgf_actor_get_position(hero).y == at.y &&
               wgf_actor_get_position(hero).z == at.z && near(at.y, 0.9f, 0.01f) && wgf_arcade3d_is_grounded(hero) &&
               wgf_arcade3d_get_blocked(hero).y == -1,
           "standing, it stays exactly there, grounded");
    wgf_arcade3d_set_velocity(hero, 1, 0, 0);
    ticks(30);
    expect(near(wgf_actor_get_position(hero).x, at.x + 0.5f, 0.02f), "set moving, it goes");
    wgf_arcade3d_set_velocity(hero, 0, 5, 0);
    ticks(5);
    expect(wgf_actor_get_position(hero).y > 1.1f && !wgf_arcade3d_is_grounded(hero), "and jumps");
    ticks(120);
    expect(near(wgf_actor_get_position(hero).y, 0.9f, 0.01f), "and lands");

    /* a door slides into it, and appears in it */
    at = wgf_actor_get_position(hero);
    door = box(layer, at.x - 2, 1, at.z, 1, 2, 2);
    ticks(30);
    expect(wgf_actor_get_position(hero).x == at.x, "a door beside it doesn't move it");
    for (i = 0; i < 90; i++) {
        const wgf_vec3_t p = wgf_actor_get_position(door);
        wgf_actor_set_position(door, p.x + 0.02f, p.y, p.z);
        ticks(1);
    }
    expect(wgf_actor_get_position(hero).x > at.x + 0.6f, "one that slides into it pushes it");
    wgf_actor_destroy(door, WGF_ACTOR_DESTROY_CHILDREN);
    ticks(60);
    at = wgf_actor_get_position(hero);
    door = box(layer, at.x - 0.7f, 1, at.z, 1, 2, 2);
    ticks(5);
    expect(wgf_actor_get_position(hero).x > at.x + 0.1f, "one that appears in it, too");
    wgf_actor_destroy(door, WGF_ACTOR_DESTROY_CHILDREN);

    /* on a lift: still, then up, then gone */
    lift = box(layer, -8, 3, 14, 3, 0.5f, 3);
    wgf_actor_set_position(hero, -8, 4.2f, 14);
    ticks(120);
    at = wgf_actor_get_position(hero);
    expect(near(at.y, 4.15f, 0.01f) && wgf_arcade3d_is_grounded(hero), "standing on a lift");
    for (i = 0; i < 60; i++) {
        const wgf_vec3_t p = wgf_actor_get_position(lift);
        wgf_actor_set_position(lift, p.x + 0.01f, p.y + 0.02f, p.z);
        ticks(1);
    }
    expect(near(wgf_actor_get_position(hero).y, 5.35f, 0.05f) && near(wgf_actor_get_position(hero).x, -7.4f, 0.05f),
           "carried as it sets off");
    ticks(60);
    wgf_actor_set_enabled(lift, false);
    ticks(10);
    expect(wgf_actor_get_position(hero).y < 5.2f, "falling once the lift isn't solid");
    ticks(120);
    expect(near(wgf_actor_get_position(hero).y, 0.9f, 0.01f), "to the floor");
    wgf_actor_destroy(lift, WGF_ACTOR_DESTROY_CHILDREN);

    /* a grid cell set where it stands, and its settings */
    ticks(60);
    at = wgf_actor_get_position(hero);
    expect(wgf_arcade3d_set_grid(layer, cells, 1, 1, 1, 0.3f, at.x - 0.15f, 0, at.z - 0.15f), "a cell under it");
    ticks(10);
    expect(near(wgf_actor_get_position(hero).y, 1.2f, 0.02f), "it stands on the cell");
    wgf_arcade3d_clear_grid(layer);
    ticks(30);
    expect(near(wgf_actor_get_position(hero).y, 0.9f, 0.01f), "and on the floor as it is cleared");
    ticks(30);
    wgf_arcade3d_set_capsule(hero, 0.35f, 2.4f);
    ticks(10);
    expect(near(wgf_actor_get_position(hero).y, 1.2f, 0.02f), "taller, it stands higher");
    wgf_arcade3d_set_capsule(hero, 0.35f, 1.8f);
    ticks(60);
    wgf_arcade3d_set_solid_mask(hero, 4);
    ticks(10);
    expect(wgf_actor_get_position(hero).y < 0.8f, "with a mask the floor isn't in, it falls");
    wgf_arcade3d_set_solid_mask(hero, -1);

    /* the level's mesh changed: a block put under it */
    wgf_actor_set_position(hero, -8, 0.9f, 10);
    wgf_arcade3d_set_velocity(hero, 0, 0, 0);
    ticks(60);
    piece(level, wgf_mesh_create_cube(1, 0.3f, 1), -8, 0.15f, 10);
    ticks(10);
    expect(near(wgf_actor_get_position(hero).y, 1.2f, 0.02f), "a block added to the level lifts it");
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

/* Ledges of every height, walked into at speeds from a creep to a sprint, held as a key is: up each no higher
 * than the step height, 0.4, and stopped by any higher, a box's or a mesh's. */
static void ledges(wgf_actor_t layer, wgf_actor_t hero)
{
    static const float speeds[] = {0.5f, 2, 5.07f, 9, 14};
    int kind, high, fast, i;
    for (kind = 0; kind < 2; kind++) {
        for (high = 1; high <= 24; high++) {
            const float height = 0.05f * (float)high - 0.01f; /* 0.04 to 1.19: none at 0.4 itself */
            wgf_actor_t ledge;
            if (kind == 0) {
                ledge = box(layer, -16, height * 0.5f, -10, 2, height, 0.8f);
            } else {
                ledge = wgf_actor_create();
                wgf_actor_set_parent(ledge, layer);
                piece(ledge, wgf_mesh_create_cube(2, height, 0.8f), -16, height * 0.5f, -10);
                wgf_actor_add_component(ledge, WGF_COMPONENT_COLLIDER);
                wgf_collider_set_mesh(ledge);
            }
            for (fast = 0; fast < 5; fast++) {
                float top = 0;
                wgf_actor_set_position(hero, -16, 0.9f, -11.5f);
                wgf_arcade3d_set_velocity(hero, 0, 0, 0);
                ticks(2);
                for (i = 0; i < (int)(120 / speeds[fast]) + 20; i++) {
                    wgf_arcade3d_set_velocity(hero, 0, wgf_arcade3d_get_velocity(hero).y, speeds[fast]);
                    ticks(1);
                    top = fmaxf(top, wgf_actor_get_position(hero).y - 0.9f);
                }
                if (height < 0.4f ? !near(top, height, 0.02f) : top > 0.02f) {
                    printf("FAIL: a ledge %.2f high (%s) at %.2f a second: up %.2f\n", height,
                           kind == 0 ? "a box" : "a mesh", speeds[fast], top);
                    failures++;
                }
            }
            wgf_actor_destroy(ledge, WGF_ACTOR_DESTROY_CHILDREN);
        }
    }
}

/* Two walk one winding way over all of the level: one with the triangles near it kept from tick to tick, and
 * one that finds them anew each tick, since its mask is another. They stay together. */
static void wandering(wgf_actor_t layer, wgf_actor_t hero)
{
    const wgf_actor_t other = wgf_actor_create();
    float farthest = 0.0f, way = 0.0f;
    int i;
    wgf_actor_set_parent(other, layer);
    wgf_actor_add_component(other, WGF_COMPONENT_ARCADE3D);
    wgf_arcade3d_set_capsule(other, 0.35f, 1.8f);
    wgf_arcade3d_set_step_height(other, 0.4f);
    wgf_arcade3d_set_gravity(other, 20);
    for (i = 0; i < 12000; i++) {
        const float turn = 0.021f * (float)i + 3.0f * sinf(0.0137f * (float)i);
        const float vx = 4 * cosf(turn), vz = 4 * sinf(turn);
        wgf_vec3_t a, b;
        if (i % 120 == 0) { /* together again, somewhere else */
            const float x = -15.0f + 33.0f * fabsf(sinf(0.37f * (float)i));
            const float z = -6.0f + 14.0f * fabsf(sinf(0.61f * (float)i));
            wgf_actor_set_position(hero, x, 3, z);
            wgf_actor_set_position(other, x, 3, z);
            wgf_arcade3d_set_velocity(hero, 0, 0, 0);
            wgf_arcade3d_set_velocity(other, 0, 0, 0);
        }
        wgf_arcade3d_set_solid_mask(other, i % 2 == 0 ? -1 : 0x7fffffff);
        wgf_arcade3d_set_velocity(hero, vx, wgf_arcade3d_get_velocity(hero).y, vz);
        wgf_arcade3d_set_velocity(other, vx, wgf_arcade3d_get_velocity(other).y, vz);
        ticks(1);
        a = wgf_actor_get_position(hero), b = wgf_actor_get_position(other);
        farthest = fmaxf(farthest, fmaxf(fabsf(a.x - b.x), fmaxf(fabsf(a.y - b.y), fabsf(a.z - b.z))));
        way += wgf_arcade3d_is_grounded(hero) ? 1.0f : 0.0f;
    }
    printf("wandering: %.6f apart at the most, grounded %.0f%% of it\n", (double)farthest, (double)way / 120.0);
    expect(farthest < 0.02f, "what is kept of a capsule's surroundings doesn't change its way");
    wgf_arcade3d_set_velocity(hero, 0, 0, 0);
    wgf_actor_destroy(other, WGF_ACTOR_DESTROY_CHILDREN);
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

    ledges(layer, hero);
    wandering(layer, hero);
    standing(layer, level, hero);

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
