#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_arcade3d.h"
#include "wgf_collider.h"
#include "wgf_component.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_priv.h"
#include "wgf_core_time_priv.h"
#include "wgf_ecs_enable_priv.h"
#include "wgf_handle.h"
#include "wgf_layer3d.h"
#include "wgf_log.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_nav_agent.h"
#include "wgf_navmesh.h"
#include "wgf_platform_priv.h"
#include "wgf_resource.h"

/* Agents on a room 24 by 24 with a wall across it (x from -12 to 7 at z = 0) and a floor 3 above it
 * at one side, capsules stepped by the ecs as a game's are. One walks around the wall to a place and
 * stops at its reach; one follows an actor that moves; two walk through each other's way without
 * meeting; twenty surround an actor, none inside another; thirty at a door spread to the next, and
 * wait at a stair's foot, not on it; sixteen look for places around an actor on a pillar, from every
 * bearing; sixty come into an alley one after another; three hundred don't stand in one another; one
 * that isn't steered is the application's, avoided, and still says where it would go; one paused,
 * disabled, or off the navmesh isn't steered; one above its target hasn't arrived. The settings, their
 * refusals, and what goes with an actor destroyed. With a number of agents as its argument, how long a
 * tick is. */

#define DT (1.0f / 60.0f)
#define RADIUS 0.35f
#define HEIGHT 1.8f

static int failures;
static wgf_actor_t layer, level;
static wgf_navmesh_t nav;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static void piece(float w, float h, float d, float x, float y, float z)
{
    const wgf_mesh_t mesh = wgf_mesh_create_cube(w, h, d);
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_resource_release(mesh);
    wgf_actor_set_position(model, x, y, z);
    wgf_actor_set_parent(model, level);
}

/* A capsule standing at x, y, z, with an agent. */
static wgf_actor_t walker(float x, float y, float z)
{
    const wgf_actor_t actor = wgf_actor_create();
    wgf_actor_set_parent(actor, layer);
    wgf_actor_set_position(actor, x, y + 0.5f * HEIGHT, z);
    wgf_actor_add_component(actor, WGF_COMPONENT_ARCADE3D);
    wgf_arcade3d_set_capsule(actor, RADIUS, HEIGHT);
    wgf_arcade3d_set_step_height(actor, 0.4f);
    wgf_arcade3d_set_gravity(actor, 20.0f);
    wgf_nav_agent_add(actor, nav);
    return actor;
}

static void tick(void)
{
    wgf_core_priv_part_tick_begin();
    wgf_core_priv_part_tick(DT);
}

static float apart(wgf_actor_t a, wgf_actor_t b)
{
    const wgf_vec3_t p = wgf_actor_get_position(a), q = wgf_actor_get_position(b);
    return sqrtf((p.x - q.x) * (p.x - q.x) + (p.z - q.z) * (p.z - q.z));
}

static float from(wgf_actor_t a, float x, float z)
{
    const wgf_vec3_t p = wgf_actor_get_position(a);
    return sqrtf((p.x - x) * (p.x - x) + (p.z - z) * (p.z - z));
}

static float fast(wgf_actor_t a)
{
    const wgf_vec3_t v = wgf_arcade3d_get_velocity(a);
    return sqrtf(v.x * v.x + v.z * v.z);
}

static void to_a_place(void)
{
    const wgf_actor_t a = walker(-6, 0, -5);
    float widest = -100.0f, fastest = 0.0f;
    int i;
    expect(!wgf_nav_agent_has_arrived(a), "not arrived without a target");
    expect(wgf_nav_agent_set_target(a, -6, 0, 5), "a target");
    for (i = 0; i < 900 && !wgf_nav_agent_has_arrived(a); i++) {
        tick();
        widest = fmaxf(widest, wgf_actor_get_position(a).x);
        fastest = fmaxf(fastest, fast(a));
    }
    expect(wgf_nav_agent_has_arrived(a) && from(a, -6, 5) <= 0.5f, "it arrives within its reach");
    expect(widest > 7.0f, "around the wall's end");
    expect(fastest > 3.4f && fastest < 3.51f, "at its speed");
    expect(i > 420 && i < 700, "in the time the way requires");
    for (i = 0; i < 30; i++) tick();
    expect(wgf_nav_agent_has_arrived(a) && fast(a) == 0.0f, "it stands there");
    wgf_actor_set_position(a, -3, 0.5f * HEIGHT, 5);
    tick();
    expect(!wgf_nav_agent_has_arrived(a), "carried off, it hasn't arrived");
    for (i = 0; i < 120; i++) tick();
    expect(wgf_nav_agent_has_arrived(a), "and walks back");
    expect(wgf_nav_agent_clear_target(a), "cleared");
    expect(!wgf_nav_agent_has_arrived(a), "a cleared target isn't arrived at");
    /* where it can't be reached: as near as can be */
    expect(wgf_nav_agent_set_target(a, -6, 0, 20), "a place outside");
    for (i = 0; i < 300; i++) tick();
    expect(!wgf_nav_agent_has_arrived(a) && wgf_actor_get_position(a).z > 10.0f, "as near as the navmesh allows");
    wgf_actor_destroy(a, WGF_ACTOR_DESTROY_CHILDREN);
}

static void after_an_actor(void)
{
    const wgf_actor_t a = walker(-8, 0, 8), prey = wgf_actor_create();
    int i, arrived = 0;
    wgf_actor_set_parent(prey, layer);
    wgf_actor_set_position(prey, 8, 0, 8);
    expect(wgf_nav_agent_set_target_actor(a, prey), "a target actor");
    wgf_nav_agent_set_reach(a, 1.0f);
    for (i = 0; i < 1500; i++) { /* it runs around the wall's end and back, slower than the agent */
        const float along = (float)i / 1500.0f;
        wgf_actor_set_position(prey, 8 + 2 * along, 0, 8 - 16 * along);
        tick();
        if (i > 900 && wgf_nav_agent_has_arrived(a)) arrived++;
    }
    printf("beside it %d ticks of 600, %.2f away\n", arrived, (double)apart(a, prey));
    expect(arrived > 590, "it keeps up with an actor that moves");
    expect(apart(a, prey) < 1.5f, "and is beside it at the end");
    wgf_actor_destroy(prey, WGF_ACTOR_DESTROY_CHILDREN);
    tick();
    tick();
    expect(!wgf_nav_agent_has_arrived(a) && fast(a) < 3.5f, "its target destroyed, it stops");
    for (i = 0; i < 30; i++) tick();
    expect(fast(a) == 0.0f, "and stands");
    wgf_actor_destroy(a, WGF_ACTOR_DESTROY_CHILDREN);
}

static void past_each_other(void)
{
    const wgf_actor_t a = walker(-6, 0, 6), b = walker(6, 0, 6);
    float nearest = 100.0f;
    int i;
    wgf_nav_agent_set_target(a, 6, 0, 6);
    wgf_nav_agent_set_target(b, -6, 0, 6);
    for (i = 0; i < 400; i++) {
        tick();
        nearest = fminf(nearest, apart(a, b));
    }
    expect(wgf_nav_agent_has_arrived(a) && wgf_nav_agent_has_arrived(b), "two walk past each other");
    expect(nearest > 1.9f * RADIUS, "without meeting");
    wgf_actor_destroy(a, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(b, WGF_ACTOR_DESTROY_CHILDREN);
}

static void around_a_hero(void)
{
    wgf_actor_t pack[20];
    const wgf_actor_t hero = walker(3, 0, 6);
    float nearest = 100.0f;
    int i, k, moved = 0, arrived = 0, sides[4] = {0, 0, 0, 0};
    wgf_nav_agent_set_steered(hero, false);
    for (i = 0; i < 20; i++) { /* all from one side */
        pack[i] = walker(-9.0f + (float)(i % 5), 0, 4.0f + (float)(i / 5));
        wgf_nav_agent_set_reach(pack[i], 1.5f);
        wgf_nav_agent_set_target_actor(pack[i], hero);
    }
    for (i = 0; i < 2400; i++) {
        tick();
        if (i == 150 || i == 200) { /* their navmesh built again under them, as they come and as they gather */
            wgf_navmesh_set_agent(nav, RADIUS, HEIGHT, i == 150 ? 0.4f : 0.45f, 45);
            wgf_core_priv_part_update(DT);
        }
    }
    for (i = 0; i < 20; i++) {
        const wgf_vec3_t p = wgf_actor_get_position(pack[i]);
        if (wgf_nav_agent_has_arrived(pack[i])) {
            arrived++;
            sides[(p.x > 3 ? 1 : 0) + (p.z > 6 ? 2 : 0)]++;
        }
        for (k = 0; k < i; k++) nearest = fminf(nearest, apart(pack[i], pack[k]));
        nearest = fminf(nearest, apart(pack[i], hero));
        moved += fast(pack[i]) > 0.0f;
    }
    printf("surrounded by %d (%d %d %d %d), %.2f apart, %d moving\n", arrived, sides[0], sides[1], sides[2],
           sides[3], (double)nearest, moved);
    expect(arrived >= 6, "as many as fit arrive"); /* 6 to 9, by where they start */
    expect(sides[0] > 0 && sides[1] > 0 && sides[2] > 0 && sides[3] > 0, "on every side of it");
    expect(nearest > 1.9f * RADIUS, "none inside another");
    expect(moved <= 1, "and stand"); /* but for one that tries again, after its rest */
    expect(from(hero, 3, 6) < 0.001f, "it isn't pushed");
    for (i = 0; i < 20; i++) wgf_actor_destroy(pack[i], WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(hero, WGF_ACTOR_DESTROY_CHILDREN);
}

/* Fifty around a hero that stands, as an action game's: each that arrives lunges in to 1.1 of it, not
 * steered, rests, and is steered again. Those behind stand but for those who go somewhere, and the
 * front is filled by where they stand, not only on the side they came from. `shift` moves their starts;
 * returns how often one turned back. */
static int a_fight(float shift)
{
    enum { PACK = 50 };
    wgf_actor_t pack[PACK];
    float busy[PACK] = {0}, was[PACK][2] = {{0}}, widest = 0.0f, bearings[PACK];
    const wgf_actor_t hero = walker(1, 0, 6);
    int i, k, n = 0, jumps = 0, moving = 0;
    wgf_nav_agent_set_steered(hero, false);
    for (i = 0; i < PACK; i++) {
        const float aside = shift * sinf(13.0f * (float)i);
        pack[i] = walker(-11.0f + 0.8f * (float)(i % 10) + aside, 0, 3.0f + 0.8f * (float)(i / 10));
        wgf_nav_agent_set_speed(pack[i], 3);
        wgf_nav_agent_set_reach(pack[i], 1.7f);
        wgf_nav_agent_set_target_actor(pack[i], hero);
    }
    for (k = 0; k < 1500; k++) {
        for (i = 0; i < PACK; i++) {
            const wgf_vec3_t p = wgf_actor_get_position(pack[i]), h = wgf_actor_get_position(hero);
            if (busy[i] > 0.0f) {
                const float away = apart(pack[i], hero), in = busy[i] > 1.0f && away > 1.1f ? 4.0f / away : 0.0f;
                wgf_arcade3d_set_velocity(pack[i], (h.x - p.x) * in, wgf_arcade3d_get_velocity(pack[i]).y,
                                          (h.z - p.z) * in);
                busy[i] -= DT;
                if (busy[i] <= 0.0f) wgf_nav_agent_set_steered(pack[i], true);
            } else if (wgf_nav_agent_has_arrived(pack[i]) && (k + 7 * i) % 40 == 0) {
                wgf_nav_agent_set_steered(pack[i], false);
                busy[i] = 1.4f;
            }
        }
        tick();
        for (i = 0; i < PACK; i++) { /* how often one that is steered turns by over 45 degrees */
            const wgf_vec3_t v = wgf_arcade3d_get_velocity(pack[i]);
            const float speed = fast(pack[i]), before = sqrtf(was[i][0] * was[i][0] + was[i][1] * was[i][1]);
            if (k >= 1200 && busy[i] <= 0.0f && speed > 0.1f) {
                moving++;
                if (before > 0.1f && v.x * was[i][0] + v.z * was[i][1] < 0.707f * speed * before) jumps++;
            }
            was[i][0] = busy[i] > 0.0f ? 0.0f : v.x;
            was[i][1] = busy[i] > 0.0f ? 0.0f : v.z;
        }
    }
    for (i = 0; i < PACK; i++) { /* the widest way around the hero without one within the reach */
        const wgf_vec3_t p = wgf_actor_get_position(pack[i]);
        float bearing;
        if (apart(pack[i], hero) > 1.9f) continue;
        bearing = atan2f(p.z - 6, p.x - 1);
        for (k = n++; k > 0 && bearings[k - 1] > bearing; k--) bearings[k] = bearings[k - 1];
        bearings[k] = bearing;
    }
    for (i = 0; i < n; i++) {
        widest = fmaxf(widest, i + 1 < n ? bearings[i + 1] - bearings[i] : bearings[0] + 6.2832f - bearings[i]);
    }
    printf("a fight: %d jumps in 5 s, %.1f moving; %d at the hero, the widest gap %.2f\n", jumps,
           (double)moving / 300.0, n, (double)widest);
    expect(n >= 9 && widest < 1.6f, "the front is filled, all around");
    for (i = 0; i < PACK; i++) wgf_actor_destroy(pack[i], WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(hero, WGF_ACTOR_DESTROY_CHILDREN);
    return jumps;
}

/* The fight over six starts a few millimetres apart: one or two squeezed among the others turn back and
 * forth until they give up, now and then, so a single start says little of it. */
static void fights(void)
{
    int i, jumps = 0;
    for (i = 0; i < 6; i++) jumps += a_fight(0.001f * (float)i);
    printf("fights: %.1f jumps each\n", (double)jumps / 6.0);
    expect(jumps < 6 * 15, "those that wait don't jitter");
}

/* Thirty behind a wall 24 long with two doors: one just wide enough straight ahead, one ten to its
 * side, and an actor behind the first. How long until 28 are through, with `crowding`; how many went
 * by the far door, and how often one through the wall came back. */
static int doors(float crowding, int *far_door, int *back)
{
    enum { PACK = 30 };
    const wgf_actor_t room = wgf_actor_create(), was_level = level, hero = wgf_actor_create();
    const wgf_navmesh_t was_nav = nav;
    wgf_actor_t pack[PACK];
    bool through[PACK] = {false};
    int i, t, n = 0;
    *far_door = *back = 0;
    wgf_actor_set_parent(room, layer);
    level = room;
    piece(24, 1, 24, 60, -0.5f, 0);
    piece(11.4f, 3, 1, 53.7f, 1.5f, 0);  /* x from 48 to 59.4, a door 1.2 wide, */
    piece(8.8f, 3, 1, 65, 1.5f, 0);      /* from 60.6 to 69.4, and another, to 70.6 */
    piece(1.4f, 3, 1, 71.3f, 1.5f, 0);
    wgf_actor_add_component(room, WGF_COMPONENT_COLLIDER);
    wgf_collider_set_mesh(room);
    nav = wgf_navmesh_create();
    wgf_navmesh_set_agent(nav, RADIUS, HEIGHT, 0.4f, 45);
    wgf_navmesh_add_actor(nav, room);
    expect(wgf_navmesh_get_crowding(nav) == 1.0f && wgf_navmesh_set_crowding(nav, crowding) &&
               wgf_navmesh_get_crowding(nav) == crowding,
           "a navmesh's crowding");
    wgf_core_priv_part_update(DT);
    wgf_actor_set_parent(hero, layer);
    wgf_actor_set_position(hero, 60, 0, -9);
    for (i = 0; i < PACK; i++) {
        pack[i] = walker(56.0f + 0.8f * (float)(i % 10), 0, 3.0f + 0.8f * (float)(i / 10));
        wgf_nav_agent_set_target_actor(pack[i], hero);
        wgf_nav_agent_set_reach(pack[i], 1.5f);
    }
    for (t = 0; t < 3600 && n < PACK - 2; t++) {
        tick();
        for (i = 0; i < PACK; i++) {
            const wgf_vec3_t p = wgf_actor_get_position(pack[i]);
            if (!through[i] && p.z < -0.6f) {
                through[i] = true;
                n++;
                if (p.x > 65) (*far_door)++;
            } else if (through[i] && p.z > 0.6f) {
                through[i] = false;
                n--;
                (*back)++;
            }
        }
    }
    if (crowding > 0.0f) { /* a path asked for is the shortest still, through the near door */
        float p[3 * 8];
        const int corners = wgf_navmesh_find_path(nav, 60, 0, 6, 60, 0, -6, p, 3 * 8);
        expect(corners >= 2 && fabsf(p[3 * (corners - 1) / 2]) < 65.0f && corners < 5, "a path found ignores a crowd");
    }
    for (i = 0; i < PACK; i++) wgf_actor_destroy(pack[i], WGF_ACTOR_DESTROY_CHILDREN);
    tick();
    wgf_actor_destroy(hero, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(room, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_resource_release(nav);
    nav = was_nav;
    level = was_level;
    return t;
}

/* Thirty on the floor and up a stair 4 wide, an actor at its foot: those without room beside it wait on
 * its own floor, where there is room, not on the stair, but for three behind those who fill its foot. */
static void at_the_foot_of_a_stair(void)
{
    enum { PACK = 30, STEPS = 8 };
    const wgf_actor_t room = wgf_actor_create(), was_level = level, hero = wgf_actor_create();
    const wgf_navmesh_t was_nav = nav;
    wgf_actor_t pack[PACK];
    int i, up = 0, waiting = 0;
    wgf_actor_set_parent(room, layer);
    level = room;
    piece(24, 1, 24, 60, -0.5f, 0);
    for (i = 0; i < STEPS; i++) { /* 0.3 up and 0.5 on each, to a floor 2.4 up behind it */
        const float top = 0.3f * (float)(i + 1);
        piece(4, top, 0.5f, 60, 0.5f * top, -2.25f - 0.5f * (float)i);
    }
    piece(24, 2.4f, 6, 60, 1.2f, -9);
    wgf_actor_add_component(room, WGF_COMPONENT_COLLIDER);
    wgf_collider_set_mesh(room);
    nav = wgf_navmesh_create();
    wgf_navmesh_set_agent(nav, RADIUS, HEIGHT, 0.4f, 45);
    wgf_navmesh_add_actor(nav, room);
    wgf_core_priv_part_update(DT);
    wgf_actor_set_parent(hero, layer);
    wgf_actor_set_position(hero, 60, 0, -1);
    for (i = 0; i < PACK; i++) {
        const bool above = i % 3 == 0;
        pack[i] = walker(56.0f + 0.8f * (float)(i % 10), above ? 2.4f : 0.0f, above ? -8.0f - (float)(i / 10) : 6.0f);
        wgf_nav_agent_set_target_actor(pack[i], hero);
        wgf_nav_agent_set_reach(pack[i], 1.5f);
    }
    for (i = 0; i < 2400; i++) tick();
    for (i = 0; i < PACK; i++) {
        if (wgf_nav_agent_has_arrived(pack[i])) continue;
        waiting++;
        up += wgf_actor_get_position(pack[i]).y > 0.5f * HEIGHT + 0.9f;
        wgf_actor_destroy(pack[i], WGF_ACTOR_DESTROY_CHILDREN);
        pack[i] = 0;
    }
    printf("at the foot of a stair: %d wait, %d of them up it\n", waiting, up);
    expect(waiting > 10 && up <= 3, "those that wait do so on the target's floor");
    for (i = 0; i < PACK; i++) {
        if (pack[i] != 0) wgf_actor_destroy(pack[i], WGF_ACTOR_DESTROY_CHILDREN);
    }
    tick();
    wgf_actor_destroy(hero, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(room, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_resource_release(nav);
    nav = was_nav;
    level = was_level;
}

/* Sixty after an actor at the end of an alley 3 wide, a floor 3 up over the wall behind it, which kills
 * those within 2 of it each 0.7 seconds: the others come in as there is room, and it is hardly ever alone. */
static void an_alley(void)
{
    enum { PACK = 60, TICKS = 3000 };
    const wgf_actor_t room = wgf_actor_create(), was_level = level, hero = wgf_actor_create();
    const wgf_navmesh_t was_nav = nav;
    wgf_actor_t pack[PACK];
    int i, t, left = PACK, alone = 0, alone_since = 0, longest = 0, met = 0, ticks = 0;
    wgf_actor_set_parent(room, layer);
    level = room;
    piece(24, 1, 24, 60, -0.5f, 0);
    piece(1, 3, 9, 58, 1.5f, -7.5f); /* the alley, x from 58.5 to 61.5 and z from -11 to -3 */
    piece(1, 3, 9, 62, 1.5f, -7.5f);
    piece(24, 3, 4, 60, 1.5f, -13);
    wgf_actor_add_component(room, WGF_COMPONENT_COLLIDER);
    wgf_collider_set_mesh(room);
    nav = wgf_navmesh_create();
    wgf_navmesh_set_agent(nav, RADIUS, HEIGHT, 0.4f, 45);
    wgf_navmesh_add_actor(nav, room);
    wgf_core_priv_part_update(DT);
    wgf_actor_set_parent(hero, layer);
    wgf_actor_set_position(hero, 60.3f, 0, -10.4f);
    for (i = 0; i < PACK; i++) {
        pack[i] = walker(54.0f + 1.2f * (float)(i % 11), 0, 1.0f + 1.2f * (float)(i / 11));
        wgf_nav_agent_set_target_actor(pack[i], hero);
        wgf_nav_agent_set_reach(pack[i], 1.4f);
    }
    for (t = 0; t < TICKS && left > 15; t++) {
        bool near = false;
        tick();
        for (i = 0; i < PACK; i++) {
            if (pack[i] == 0 || apart(pack[i], hero) > 2.0f) continue;
            near = true;
            if (t < 600 || t % 42 != 0) continue; /* they crowd in for 10 seconds first */
            wgf_actor_destroy(pack[i], WGF_ACTOR_DESTROY_CHILDREN);
            pack[i] = 0;
            left--;
        }
        if (near && met == 0) met = 1;
        if (t < 600) continue;
        ticks++;
        alone += !near;
        alone_since = near ? 0 : alone_since + 1;
        if (alone_since > longest) longest = alone_since;
    }
    printf("an alley: %d of %d left after %.1f s, alone %d%% of it, %.1f s at most\n", left, PACK, (double)t / 60.0,
           100 * alone / (ticks > 0 ? ticks : 1), (double)longest / 60.0);
    expect(met == 1 && left <= 15 && longest < 120, "those that wait come in as there is room");
    for (i = 0; i < PACK; i++) {
        if (pack[i] != 0) wgf_actor_destroy(pack[i], WGF_ACTOR_DESTROY_CHILDREN);
    }
    tick();
    wgf_actor_destroy(hero, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(room, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_resource_release(nav);
    nav = was_nav;
    level = was_level;
}

/* Three hundred after an actor, in the open or at the end of the alley: however packed, they don't stand in
 * one another, pairs with their middles nearer than 0.5 counted after 10 seconds and 20. */
static void packed(bool alley)
{
    enum { PACK = 300 };
    const wgf_actor_t room = wgf_actor_create(), was_level = level, hero = wgf_actor_create();
    const wgf_navmesh_t was_nav = nav;
    static wgf_actor_t pack[PACK];
    int i, k, t, in = 0;
    wgf_actor_set_parent(room, layer);
    level = room;
    piece(50, 1, 50, 100, -0.5f, 0);
    if (alley) {
        piece(1, 3, 9, 98, 1.5f, -7.5f);
        piece(1, 3, 9, 102, 1.5f, -7.5f);
        piece(24, 3, 4, 100, 1.5f, -13);
    }
    wgf_actor_add_component(room, WGF_COMPONENT_COLLIDER);
    wgf_collider_set_mesh(room);
    nav = wgf_navmesh_create();
    wgf_navmesh_set_agent(nav, RADIUS, HEIGHT, 0.4f, 45);
    wgf_navmesh_add_actor(nav, room);
    wgf_core_priv_part_update(DT);
    wgf_actor_set_parent(hero, layer);
    wgf_actor_set_position(hero, 100.3f, 0, alley ? -10.4f : 0.0f);
    for (i = 0; i < PACK; i++) {
        const float a = 2.4f * (float)i, away = 0.55f * sqrtf((float)i);
        pack[i] = walker((alley ? 100.0f : 112.0f) + away * cosf(a), 0, (alley ? 11.0f : 0.0f) + away * sinf(a));
        wgf_nav_agent_set_target_actor(pack[i], hero);
        wgf_nav_agent_set_reach(pack[i], 1.4f);
        wgf_nav_agent_set_speed(pack[i], 3);
    }
    for (t = 1; t <= 1200; t++) {
        tick();
        if (t % 600 != 0) continue;
        for (i = 0; i < PACK; i++) {
            for (k = 0; k < i; k++) in += apart(pack[i], pack[k]) < 0.5f;
        }
    }
    printf("three hundred %s: %d pairs in one another\n", alley ? "in an alley" : "in the open", in);
    expect(in <= 10, "a packed crowd doesn't stand in itself");
    for (i = 0; i < PACK; i++) wgf_actor_destroy(pack[i], WGF_ACTOR_DESTROY_CHILDREN);
    tick();
    wgf_actor_destroy(hero, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(room, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_resource_release(nav);
    nav = was_nav;
    level = was_level;
}

/* Sixteen moved around an actor on a pillar, too far from it for the ring at their reach: those behind it
 * are off the actor's floor all the way round, and looking through them ends from every bearing. */
static void around_a_pillar(void)
{
    enum { PACK = 16, TICKS = 1000 };
    const float AWAY = 17.5f;
    const wgf_actor_t room = wgf_actor_create(), was_level = level, hero = wgf_actor_create();
    const wgf_navmesh_t was_nav = nav;
    wgf_actor_t pack[PACK];
    int i, t;
    wgf_actor_set_parent(room, layer);
    level = room;
    piece(38, 1, 38, 0, -0.5f, 0);
    piece(3, 3, 3, 0, 1.5f, 0);
    wgf_actor_add_component(room, WGF_COMPONENT_COLLIDER);
    wgf_collider_set_mesh(room);
    nav = wgf_navmesh_create();
    wgf_navmesh_set_agent(nav, RADIUS, HEIGHT, 0.4f, 45);
    wgf_navmesh_add_actor(nav, room);
    wgf_core_priv_part_update(DT);
    wgf_actor_set_parent(hero, layer);
    wgf_actor_set_position(hero, 0, 3, 0);
    for (i = 0; i < PACK; i++) { /* each at a reach of its own, so each looks through rings of its own */
        pack[i] = walker(AWAY, 0, 0);
        wgf_nav_agent_set_target_actor(pack[i], hero);
        wgf_nav_agent_set_reach(pack[i], 2.0f + 0.01f * (float)i);
    }
    for (t = 0; t < TICKS; t++) {
        for (i = 0; i < PACK; i++) {
            const float angle = 6.2831853f * (float)(t * PACK + i) / (float)(TICKS * PACK);
            wgf_actor_set_position(pack[i], AWAY * cosf(angle), 0.5f * HEIGHT, AWAY * sinf(angle));
            wgf_nav_agent_clear_target(pack[i]); /* without a place again */
            wgf_nav_agent_set_target_actor(pack[i], hero);
        }
        tick();
    }
    for (i = 0; i < PACK; i++) {
        expect(!wgf_nav_agent_has_arrived(pack[i]), "none arrives at an actor on a pillar");
        wgf_actor_destroy(pack[i], WGF_ACTOR_DESTROY_CHILDREN);
    }
    tick();
    wgf_actor_destroy(hero, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(room, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_resource_release(nav);
    nav = was_nav;
    level = was_level;
}

static void a_crowd_at_a_door(void)
{
    int far_door, back;
    const int alone = doors(0, &far_door, &back), all_near = far_door;
    const int spread = doors(1, &far_door, &back);
    printf("a crowd at a door: %.1f s without crowding (%d by the far one), %.1f with it (%d, %d back)\n",
           (double)alone / 60.0, all_near, (double)spread / 60.0, far_door, back);
    expect(all_near == 0, "without crowding, all by the near door");
    expect(far_door >= 5 && spread < alone, "with it, some go by the far one, and all are through sooner");
    expect(back <= 1, "and don't turn back");
}

static void not_steered(void)
{
    const wgf_actor_t a = walker(-6, 0, 6), other = walker(-3, 0, 6);
    int i;
    float nearest = 100.0f;
    wgf_nav_agent_set_steered(a, false);
    expect(!wgf_nav_agent_is_steered(a), "not steered");
    wgf_nav_agent_set_target(a, 6, 0, 6);
    wgf_arcade3d_set_velocity(a, 0, 0, 1);
    for (i = 0; i < 10; i++) tick();
    expect(wgf_arcade3d_get_velocity(a).z == 1.0f, "its velocity is the application's");
    expect(wgf_nav_agent_get_velocity(a).x > 0.3f, "and the velocity it would have is toward its target");
    wgf_nav_agent_clear_target(a);
    tick();
    expect(wgf_nav_agent_get_velocity(a).x == 0.0f, "0 without one");
    wgf_nav_agent_set_steered(a, true);
    tick();
    expect(fast(a) < 1.0f, "steered again, without a target, it stops");
    wgf_nav_agent_set_steered(a, false);
    wgf_arcade3d_set_velocity(a, 0, 0, 0);
    wgf_actor_set_position(a, 0, 0.5f * HEIGHT, 6);
    wgf_nav_agent_set_target(other, 6, 0, 6);
    for (i = 0; i < 300; i++) {
        tick();
        nearest = fminf(nearest, apart(a, other));
    }
    expect(wgf_nav_agent_has_arrived(other) && nearest > 1.9f * RADIUS, "another goes around it");
    wgf_actor_destroy(a, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(other, WGF_ACTOR_DESTROY_CHILDREN);
}

static void stopped(void)
{
    const wgf_actor_t a = walker(-6, 0, 6), above = walker(9, 3, 9), below = wgf_actor_create();
    wgf_vec3_t was;
    int i;
    wgf_nav_agent_set_target(a, 6, 0, 6);
    for (i = 0; i < 30; i++) tick();
    wgf_actor_set_paused(a, true);
    tick();
    was = wgf_actor_get_position(a);
    for (i = 0; i < 30; i++) tick();
    expect(wgf_actor_get_position(a).x == was.x && wgf_nav_agent_get_velocity(a).x == 0.0f, "paused, it stands");
    wgf_actor_set_paused(a, false);
    for (i = 0; i < 30; i++) tick();
    expect(wgf_actor_get_position(a).x > was.x + 1.0f, "and goes on to its target after");
    wgf_actor_set_enabled(a, false);
    for (i = 0; i < 5; i++) tick();
    wgf_actor_set_enabled(a, true);
    for (i = 0; i < 300; i++) tick();
    expect(wgf_nav_agent_has_arrived(a), "as after it was disabled");
    wgf_actor_set_position(a, 0, 60, 0);
    tick();
    tick();
    expect(fast(a) == 0.0f, "off the navmesh, it isn't steered");

    /* a floor above its target */
    wgf_actor_set_parent(below, layer);
    wgf_actor_set_position(below, 9, 0, 9);
    wgf_nav_agent_set_target_actor(above, below);
    wgf_nav_agent_set_reach(above, 1.5f);
    for (i = 0; i < 20; i++) tick();
    expect(from(above, 9, 9) < 1.5f && !wgf_nav_agent_has_arrived(above), "a floor above its target, not arrived");
    wgf_actor_destroy(a, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(above, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(below, WGF_ACTOR_DESTROY_CHILDREN);
}

/* Under a parent moved, turned, and scaled, an agent walks to the same place of the world. */
static void under_a_parent(void)
{
    const wgf_actor_t parent = wgf_actor_create(), a = wgf_actor_create();
    wgf_vec3_t p;
    int i;
    wgf_actor_set_parent(parent, layer);
    wgf_actor_set_position(parent, 2, 0, 3);
    wgf_actor_set_rotation(parent, 0, 1.0f, 0);
    wgf_actor_set_scale(parent, 2, 2, 2);
    wgf_actor_set_parent(a, parent);
    wgf_actor_set_position(a, 0, 0.45f, 1);
    wgf_actor_add_component(a, WGF_COMPONENT_ARCADE3D);
    wgf_arcade3d_set_capsule(a, 0.175f, 0.9f);
    wgf_nav_agent_add(a, nav);
    wgf_nav_agent_set_target(a, -6, 0, 6);
    for (i = 0; i < 400; i++) tick();
    p = wgf_actor_get_world_position(a);
    expect(wgf_nav_agent_has_arrived(a) && fabsf(p.x + 6) < 0.5f && fabsf(p.z - 6) < 0.5f, "under a turned parent");
    wgf_actor_destroy(parent, WGF_ACTOR_DESTROY_CHILDREN);
}

static void settings(void)
{
    const wgf_actor_t a = walker(0, 0, 6), bare = wgf_actor_create();
    int i;
    expect(wgf_nav_agent_get_speed(a) == 3.5f && wgf_nav_agent_get_reach(a) == 0.5f && wgf_nav_agent_is_steered(a),
           "the defaults");
    expect(wgf_nav_agent_set_speed(a, 2) && wgf_nav_agent_get_speed(a) == 2.0f, "a speed");
    expect(wgf_nav_agent_set_reach(a, 0) && wgf_nav_agent_get_reach(a) == 0.0f, "a reach");
    expect(wgf_nav_agent_add(a, nav) && wgf_nav_agent_get_speed(a) == 2.0f, "added again, as it was");
    expect(!wgf_nav_agent_set_speed(bare, 1) && !wgf_nav_agent_set_target(bare, 0, 0, 0) &&
               !wgf_nav_agent_remove(bare) && !wgf_nav_agent_is_steered(bare) && wgf_nav_agent_get_speed(bare) == 0.0f,
           "an actor without an agent");
    wgf_log_set_level(WGF_LOG_LEVEL_FATAL); /* the refusals log, on purpose */
    expect(!wgf_navmesh_set_crowding(nav, -1) && !wgf_navmesh_set_crowding(nav, NAN) &&
               !wgf_navmesh_set_crowding(a, 1) && wgf_navmesh_get_crowding(a) == 0.0f,
           "crowdings refused");
    expect(!wgf_nav_agent_set_speed(a, -1) && !wgf_nav_agent_set_speed(a, NAN), "speeds refused");
    expect(!wgf_nav_agent_set_reach(a, -1) && !wgf_nav_agent_set_reach(a, INFINITY), "reaches refused");
    expect(!wgf_nav_agent_set_target(a, NAN, 0, 0), "a place refused");
    expect(!wgf_nav_agent_set_target_actor(a, a) && !wgf_nav_agent_set_target_actor(a, nav), "targets refused");
    expect(!wgf_nav_agent_add(a, 0) && !wgf_nav_agent_add(nav, nav), "adds refused");
    /* its target, a place or an actor */
    expect(wgf_nav_agent_get_target(a).z == 0.0f && wgf_nav_agent_get_target_actor(a) == 0, "without a target");
    expect(wgf_nav_agent_set_target(a, 1, 0, 6) && wgf_nav_agent_get_target(a).z == 6.0f, "a place");
    expect(wgf_nav_agent_set_target_actor(a, bare) && wgf_nav_agent_get_target_actor(a) == bare &&
               wgf_nav_agent_get_target(a).z == 0.0f,
           "an actor instead");
    /* without a body it isn't moved */
    wgf_actor_set_parent(bare, layer);
    wgf_actor_set_position(bare, 4, 0, 6);
    expect(wgf_nav_agent_add(bare, nav) && wgf_nav_agent_set_target(bare, -4, 0, 6), "an agent without a body");
    for (i = 0; i < 10; i++) tick();
    wgf_log_set_level(WGF_LOG_LEVEL_WARN);
    expect(wgf_actor_get_position(bare).x == 4.0f && wgf_nav_agent_get_velocity(bare).x < 0.0f, "isn't moved");
    expect(wgf_nav_agent_remove(a) && !wgf_nav_agent_remove(a), "removed");
    /* a number of them come and gone at once, their actors' indices used again */
    for (i = 0; i < 100; i++) {
        const wgf_actor_t b = walker((float)(i % 10), 0, 6);
        if (i % 7 == 0) tick();
        wgf_actor_destroy(b, WGF_ACTOR_DESTROY_CHILDREN);
    }
    tick();
    wgf_actor_destroy(a, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(bare, WGF_ACTOR_DESTROY_CHILDREN);
}

/* `count` agents chasing one that walks around the room: the milliseconds of a tick. */
static void timed(int count)
{
    wgf_actor_t *pack = (wgf_actor_t *)malloc(sizeof(wgf_actor_t) * (size_t)count);
    const wgf_actor_t hero = walker(9, 0, 9);
    double started, agents = 0;
    int i;
    wgf_nav_agent_set_steered(hero, false);
    for (i = 0; i < count; i++) {
        pack[i] = walker(-11.0f + 0.8f * (float)(i % 27), 0, 1.5f + 0.8f * (float)(i / 27 % 12));
        wgf_nav_agent_set_reach(pack[i], 1.5f);
        wgf_nav_agent_set_target_actor(pack[i], hero);
    }
    for (i = 0; i < 600; i++) {
        const wgf_core_priv_part_t *p;
        const float turn = (float)i * 0.01f;
        wgf_arcade3d_set_velocity(hero, 3 * cosf(turn), 0, -3 * sinf(turn));
        wgf_core_priv_part_tick_begin();
        for (p = wgf_core_priv_part_list(); p != NULL; p = p->next) {
            if (p->tick == NULL) continue;
            started = wgf_core_priv_time_monotonic();
            p->tick(DT);
            if (strcmp(p->name, "nav agents") == 0) agents += wgf_core_priv_time_monotonic() - started;
        }
    }
    printf("%d agents: %.3f ms a tick\n", count, agents / 600.0 * 1000.0);
    for (i = 0; i < count; i++) wgf_actor_destroy(pack[i], WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(hero, WGF_ACTOR_DESTROY_CHILDREN);
    free(pack);
}

int main(int argc, char **argv)
{
    wgf_actor_t early;
    int i;
    wgf_core_priv_init();
    wgf_ecs_priv_enable_arcade3d();
    wgf_platform_priv_set_size(320, 240);
    expect(wgf_gfx_priv_start(), "gfx starts");
    layer = wgf_layer3d_create();
    level = wgf_actor_create();
    wgf_actor_set_parent(level, layer);
    piece(24, 1, 24, 0, -0.5f, 0);
    piece(19, 3, 1, -2.5f, 1.5f, 0);
    piece(5, 0.5f, 5, 9.5f, 2.75f, 9.5f); /* a floor 3 above the other, without a way up */
    wgf_actor_add_component(level, WGF_COMPONENT_COLLIDER);
    wgf_collider_set_mesh(level);
    nav = wgf_navmesh_create();
    wgf_navmesh_set_agent(nav, RADIUS, HEIGHT, 0.4f, 45);
    wgf_navmesh_add_actor(nav, level);

    /* an agent before its navmesh is built */
    early = walker(0, 0, 6);
    wgf_nav_agent_set_target(early, 4, 0, 6);
    tick();
    expect(fast(early) == 0.0f, "it waits for its navmesh");
    wgf_core_priv_part_update(DT);
    for (i = 0; i < 60; i++) tick();
    expect(wgf_actor_get_position(early).x > 2.0f, "and walks once it is built");
    wgf_navmesh_set_agent(nav, RADIUS, HEIGHT, 0.45f, 45);
    wgf_core_priv_part_update(DT); /* built again under it */
    for (i = 0; i < 120; i++) tick();
    expect(wgf_nav_agent_has_arrived(early), "and on one built again");
    wgf_actor_destroy(early, WGF_ACTOR_DESTROY_CHILDREN);

    if (argc > 1) {
        timed(atoi(argv[1]));
    } else {
        to_a_place();
        after_an_actor();
        past_each_other();
        around_a_hero();
        fights();
        a_crowd_at_a_door();
        at_the_foot_of_a_stair();
        around_a_pillar();
        an_alley();
        packed(false);
        packed(true);
        not_steered();
        stopped();
        under_a_parent();
        settings();
    }

    /* the navmesh is retained by its agents, and freed with the last of them */
    early = walker(0, 0, 6);
    tick(); /* the agents of the actors destroyed go */
    wgf_resource_release(nav);
    expect(wgf_handle_is_alive(nav), "its agent retains the navmesh");
    wgf_nav_agent_remove(early);
    expect(!wgf_handle_is_alive(nav), "until it is removed");
    wgf_core_priv_shutdown();
    if (failures == 0) printf("wgf_nav_agent_test: all passed\n");
    return failures == 0 ? 0 : 1;
}
