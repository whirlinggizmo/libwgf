#include "wgf_nav_agent.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "wgf_core_handle_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_ecs_priv.h"
#include "wgf_log.h"
#include "wgf_mat4.h"
#include "wgf_nav_crowd_priv.h"
#include "wgf_nav_priv.h"
#include "wgf_trig.h"

/* Agents (wgf_nav_agent.h): a part of their own, installed by the first one added, whose tick runs
 * before the ecs's systems. Each navmesh with agents has a crowd (DetourCrowd, wgf_nav_crowd.cpp). A
 * tick finds where each agent stands, whether it has arrived, and where it goes (its target, or its
 * place around a target actor), steps the crowds, and sets each body's velocity. */

#define AGENTS_MAX 8192
#define CROWD_MIN 32      /* a crowd's room at first; it doubles */
#define APART 2.2f        /* how far apart two agents' places around a target are, in radii */
#define TOUCHING 2.5f     /* the least reach for a target that is an agent, in radii */
#define INSIDE 0.9f       /* a place around a target, in reaches from it: within the reach */
#define FAR_AWAY 20.0f    /* farther than this from its place, in radii, it walks to the target itself */
#define NEAR_IT 6.0f      /* within this of its place, in radii, an agent held back by the others settles */
#define SETTLE 1.0f       /* the seconds without getting nearer until it does */
#define TURN 6.28318530718f

typedef struct agent_t {
    wgf_actor_t actor;
    wgf_navmesh_t nav; /* retained */
    uint32_t built;    /* the navmesh's, as its places below were found */
    float speed, reach;
    bool steered;
    wgf_actor_t target; /* the actor it follows, or 0 */
    bool seen;          /* `target_at` is where it stood at the last tick */
    float target_at[3];
    float target_moved[2]; /* how far it moved since, across the ground */
    bool has_point;     /* it walks to `point` */
    float point[3];
    bool point_found;   /* the member's goal is `point`'s place, or none */
    bool arrived;
    bool waiting;       /* it stands, short of its reach: at its place in a ring behind the first, or settled */
    bool settled;       /* the others don't let it nearer its place: it waits until that moves, or the group changes */
    float spot[3];      /* its place, as `nearest` began */
    float nearest;      /* the nearest it has been to it, */
    float since;        /* and the seconds since it was */
    int group;          /* its group, as it settled */
    bool warned;        /* that its actor doesn't have a body */
    float velocity[2];  /* as set on its body: x and z in its parent's space */
    wgf_nav_priv_member_t member;
} agent_t;

/* An agent run this tick, in the order the tick works them out. */
typedef struct row_t {
    int agent;
    wgf_navmesh_t nav;
    wgf_actor_t target, actor;
    float reach;    /* as counted (`TOUCHING`) */
    float distance; /* to its target, across the ground */
    bool held;      /* it stands where it is around its target: arrived, or moved by the application */
} row_t;

/* A parent's place in the world, retained for the next agent under it. */
typedef struct space_t {
    wgf_actor_t parent;
    bool set;
    wgf_mat4_t world, inverse;
} space_t;

static struct {
    bool installed;
    agent_t *agents;
    int count, capacity;
    int *slots; /* by an actor's index: its agent's, plus 1; 0 none */
    int slot_count;
    row_t *rows;
    wgf_nav_priv_member_t **members;
    float *angles; /* the places taken in a ring */
    int work_capacity;
} nav_agents;

/* --- the agents -------------------------------------------------------------- */

static agent_t *agent_of_silently(wgf_actor_t actor)
{
    const int index = WGF_CORE_PRIV_HANDLE_INDEX(actor);
    agent_t *a;
    if (index >= nav_agents.slot_count || nav_agents.slots[index] == 0) return NULL;
    a = &nav_agents.agents[nav_agents.slots[index] - 1];
    return a->actor == actor ? a : NULL;
}

/* The agent of `actor`, or NULL: with a warning naming `caller` for a handle that isn't an actor. */
static agent_t *agent_of_at(wgf_actor_t actor, const char *caller)
{
    return wgf_gfx_priv_actor_of_at(actor, caller) != NULL ? agent_of_silently(actor) : NULL;
}
#define agent_of(...) agent_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

/* Out of its navmesh's crowd, which it joins again at its next tick. */
static void leave(agent_t *a)
{
    const wgf_nav_priv_navmesh_t *n = wgf_nav_priv_navmesh_of_silently(a->nav);
    wgf_nav_priv_crowd_leave(n != NULL && n->built == a->built ? n->crowd : NULL, &a->member);
}

static void drop(int index)
{
    agent_t *a = &nav_agents.agents[index];
    leave(a);
    wgf_core_priv_resource_release(a->nav);
    nav_agents.slots[WGF_CORE_PRIV_HANDLE_INDEX(a->actor)] = 0;
    nav_agents.count--;
    if (index != nav_agents.count) {
        *a = nav_agents.agents[nav_agents.count];
        nav_agents.slots[WGF_CORE_PRIV_HANDLE_INDEX(a->actor)] = index + 1;
    }
}

/* Room for another agent, and for `actor`'s index among the slots. */
static bool make_room(wgf_actor_t actor)
{
    const int index = WGF_CORE_PRIV_HANDLE_INDEX(actor);
    if (nav_agents.count == nav_agents.capacity) {
        const int capacity = nav_agents.capacity > 0 ? nav_agents.capacity * 2 : 32;
        agent_t *grown = (agent_t *)realloc(nav_agents.agents, sizeof(agent_t) * (size_t)capacity);
        if (grown == NULL) return false;
        nav_agents.agents = grown;
        nav_agents.capacity = capacity;
    }
    if (index >= nav_agents.slot_count) {
        int count = nav_agents.slot_count > 0 ? nav_agents.slot_count : 64;
        int *grown;
        while (count <= index) count *= 2;
        grown = (int *)realloc(nav_agents.slots, sizeof(int) * (size_t)count);
        if (grown == NULL) return false;
        memset(grown + nav_agents.slot_count, 0, sizeof(int) * (size_t)(count - nav_agents.slot_count));
        nav_agents.slots = grown;
        nav_agents.slot_count = count;
    }
    return true;
}

/* The tick's arrays, for every agent. */
static bool make_work(void)
{
    const size_t capacity = (size_t)nav_agents.capacity;
    row_t *rows;
    wgf_nav_priv_member_t **members;
    float *angles;
    if (nav_agents.work_capacity >= nav_agents.count) return true;
    rows = (row_t *)realloc(nav_agents.rows, sizeof(row_t) * capacity);
    if (rows != NULL) nav_agents.rows = rows;
    members = (wgf_nav_priv_member_t **)realloc(nav_agents.members, sizeof(*members) * capacity);
    if (members != NULL) nav_agents.members = members;
    angles = (float *)realloc(nav_agents.angles, sizeof(float) * capacity);
    if (angles != NULL) nav_agents.angles = angles;
    if (rows == NULL || members == NULL || angles == NULL) return false;
    nav_agents.work_capacity = nav_agents.capacity;
    return true;
}

/* --- where things stand ------------------------------------------------------ */

static wgf_ecs_priv_arcade3d_t *body_of(wgf_actor_t actor, const wgf_gfx_priv_actor_t *actor_ptr)
{
    if (actor_ptr->components == 0 || !wgf_ecs_priv_started()) return NULL;
    return (wgf_ecs_priv_arcade3d_t *)wgf_ecs_priv_get(actor, wgf_ecs_priv_ids()->arcade3d);
}

static const space_t *space_of(space_t *space, wgf_actor_t parent)
{
    if (!space->set || space->parent != parent) {
        space->set = true;
        space->parent = parent;
        space->world = parent != 0 ? wgf_gfx_priv_actor_get_simulated_world(parent) : wgf_mat4_identity();
        space->inverse = wgf_mat4_invert(space->world);
    }
    return space;
}

/* Where an actor stands, in the world: the bottom of its body's shape, or its position without one. */
static void feet_of(wgf_actor_t actor, const wgf_gfx_priv_actor_t *actor_ptr, space_t *space, float out[3])
{
    const float *m = space_of(space, actor_ptr->parent)->world.m;
    const wgf_ecs_priv_arcade3d_t *body = body_of(actor, actor_ptr);
    const wgf_vec3_t p = actor_ptr->position;
    int k;
    for (k = 0; k < 3; k++) out[k] = m[k] * p.x + m[4 + k] * p.y + m[8 + k] * p.z + m[12 + k];
    if (body != NULL) {
        const float up = sqrtf(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]);
        out[1] -= body->height * fabsf(actor_ptr->scale.y) * up * 0.5f;
    }
}

static float level(const float a[3], const float b[3])
{
    const float x = b[0] - a[0], z = b[2] - a[2];
    return sqrtf(x * x + z * z);
}

/* --- places around a target -------------------------------------------------- */

/* An angle in 0 up to a turn. */
static float wrap(float angle)
{
    angle = fmodf(angle, TURN);
    if (angle < 0.0f) angle += TURN;
    return angle < TURN ? angle : 0.0f;
}

/* How far from `from`, one way round (`way` 1 or -1), the first place is that is `gap` from each of
 * the `count` places taken (sorted, 0 up to a turn); a turn for none. */
static float free_from(const float *taken, int count, float gap, float from, int way)
{
    float x, first_off;
    int first = 0, i;
    if (count == 0) return 0.0f;
    while (first < count && taken[first] < from) first++; /* the first taken at `from` or that way of it */
    if (way < 0 && (first == count || taken[first] != from)) first--;
    first = (first + count) % count;
    first_off = wrap((float)way * (taken[first] - from));
    /* clear of the last one that way round, which is just behind `from` */
    x = wrap((float)way * (taken[(first - way + count) % count] - from)) - TURN + gap;
    if (count == 1) x = first_off - TURN + gap;
    if (x < 0.0f) x = 0.0f;
    for (i = 0; i < count; i++) {
        const float off = wrap((float)way * (taken[((first + way * i) % count + count) % count] - from));
        if (off - x >= gap) return x;
        x = fmaxf(x, off + gap);
    }
    return first_off + TURN - x >= gap ? x : TURN;
}

/* Takes the free place nearest `angle` in a ring; false where it is full. */
static bool take(float *taken, int *count, float gap, float *angle)
{
    const float up = free_from(taken, *count, gap, *angle, 1), down = free_from(taken, *count, gap, *angle, -1);
    int i;
    if (up >= TURN && down >= TURN) return false;
    *angle = wrap(up <= down ? *angle + up : *angle - down);
    for (i = (*count)++; i > 0 && taken[i - 1] > *angle; i--) taken[i] = taken[i - 1];
    taken[i] = *angle;
    return true;
}

/* How far ahead of a target that moves `a` aims, x and z: DetourCrowd slows an agent over the last two radii
 * to its goal, in proportion, so one following a goal that moves would trail it by this much. */
static void lead(const agent_t *a, float radius, float dt, float out[2])
{
    const float moved = sqrtf(a->target_moved[0] * a->target_moved[0] + a->target_moved[1] * a->target_moved[1]);
    float ahead;
    out[0] = out[1] = 0.0f;
    if (moved <= 0.0f || a->speed <= 0.0f) return;
    ahead = 2.0f * radius * fminf(moved / dt / a->speed, 1.0f);
    out[0] = a->target_moved[0] / moved * ahead;
    out[1] = a->target_moved[1] / moved * ahead;
}

/* Whether its target walks away from `a`, `distance` off at `target`: it keeps pace, though it has arrived. */
static bool walks_away(const agent_t *a, const float target[3], float distance, float dt)
{
    const float x = target[0] - a->member.feet[0], z = target[2] - a->member.feet[2];
    return distance > 0.0f &&
           (a->target_moved[0] * x + a->target_moved[1] * z) / distance > 0.1f * a->speed * dt;
}

/* Whether `a`, `off` from its place at `spot`, stands where it is as the others don't let it nearer:
 * `group` is a number that changes as its group does. */
static bool settles(agent_t *a, const float spot[3], float off, float radius, int group, float dt)
{
    if (level(a->spot, spot) > radius || (a->settled && a->group != group)) {
        memcpy(a->spot, spot, sizeof(a->spot));
        a->nearest = off;
        a->since = 0.0f;
        a->settled = false;
    }
    if (off < a->nearest - 0.1f * radius) {
        a->nearest = off;
        a->since = 0.0f;
    } else {
        a->since += dt;
    }
    if (a->since > SETTLE && off < NEAR_IT * radius) a->settled = true;
    a->group = group;
    return a->settled;
}

/* The goals of the `count` agents following one target at one reach, those held first and then the
 * nearest first: each its own place around `target`, in the ring at the reach or one behind it. */
static void surround(const row_t *rows, int count, void *crowd, float radius, const float target[3],
                     const wgf_nav_priv_place_t *place, float dt)
{
    const float apart = APART * radius;
    float ring = rows[0].reach * INSIDE;
    int taken = 0, group = count, i;
    bool first = true;
    for (i = 0; i < count; i++) group += rows[i].held ? AGENTS_MAX : 0;
    for (i = 0; i < count; i++) {
        agent_t *a = &nav_agents.agents[rows[i].agent];
        const float *feet = a->member.feet;
        float angle = wrap(wgf_trig_atan2(feet[2] - target[2], feet[0] - target[0])), spot[3];
        float ahead[2], off;
        /* held, it takes the place it is at, or the nearest to it */
        if (rows[i].held && !(a->arrived && walks_away(a, target, rows[i].distance, dt))) {
            take(nav_agents.angles, &taken, apart / ring, &angle);
            a->member.going = !a->arrived;
            a->member.goal = *place;
            a->waiting = a->settled = false;
            continue;
        }
        a->member.going = true;
        if (rows[i].distance > ring + FAR_AWAY * radius) {
            a->member.goal = *place;
            a->waiting = a->settled = false;
            continue;
        }
        while (!take(nav_agents.angles, &taken, apart / ring, &angle)) {
            ring += apart;
            taken = 0;
            first = false;
        }
        lead(a, radius, dt, ahead);
        spot[0] = target[0] + ring * wgf_trig_cos(angle) + ahead[0];
        spot[1] = place->at[1];
        spot[2] = target[2] + ring * wgf_trig_sin(angle) + ahead[1];
        wgf_nav_priv_crowd_along(crowd, place, spot, &a->member.goal);
        off = level(feet, a->member.goal.at);
        a->waiting = settles(a, spot, off, radius, group, dt) ||
                     (!first && off < (a->waiting ? 1.5f : 0.5f) * radius);
        a->member.going = !a->waiting;
    }
}

/* --- the tick ---------------------------------------------------------------- */

static int by_group(const void *x, const void *y)
{
    const row_t *a = (const row_t *)x, *b = (const row_t *)y;
    if (a->nav != b->nav) return a->nav < b->nav ? -1 : 1;
    if (a->target != b->target) return a->target < b->target ? -1 : 1;
    if (a->reach != b->reach) return a->reach < b->reach ? -1 : 1;
    if (a->held != b->held) return a->held ? -1 : 1;
    if (a->distance != b->distance) return a->distance < b->distance ? -1 : 1;
    return a->actor < b->actor ? -1 : (a->actor > b->actor ? 1 : 0);
}

/* Its body's velocity across the ground set, from the world's space, unless it isn't steered. */
static void set_velocity(agent_t *a, space_t *space, float x, float z)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_silently(a->actor);
    const float *m = space_of(space, actor_ptr->parent)->inverse.m;
    wgf_ecs_priv_arcade3d_t *body;
    a->velocity[0] = m[0] * x + m[8] * z;
    a->velocity[1] = m[2] * x + m[10] * z;
    if (!a->steered) return;
    body = body_of(a->actor, actor_ptr);
    if (body != NULL) {
        body->vx = a->velocity[0];
        body->vz = a->velocity[1];
    } else if (!a->warned && a->member.going) {
        a->warned = true;
        wgf_log_warn("wgf_nav_agent: actor %u doesn't have a 3D arcade body, so its agent doesn't move it",
                     (unsigned)a->actor);
    }
}

/* Where `a` stands and how far its target is, into `row`; false for one the crowd is without. */
static bool look(agent_t *a, int index, space_t *space, row_t *row)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_silently(a->actor);
    const wgf_nav_priv_navmesh_t *n = wgf_nav_priv_navmesh_of_silently(a->nav);
    const wgf_gfx_priv_actor_t *target_ptr;
    float to[3], reach;
    if (wgf_gfx_priv_actor_is_stopped_in_tree(a->actor)) {
        leave(a);
        a->seen = false;
        a->velocity[0] = a->velocity[1] = 0.0f;
        return false;
    }
    if (n == NULL || n->built != a->built) { /* its places were on a navmesh that is gone */
        a->member.id = -1;
        a->member.asked = false;
        a->point_found = false;
        a->member.goal.polygon = 0;
        if (n != NULL) a->built = n->built;
    }
    if (n == NULL || n->detour == NULL) {
        a->arrived = false;
        set_velocity(a, space, 0.0f, 0.0f);
        return false;
    }
    feet_of(a->actor, actor_ptr, space, a->member.feet);
    memset(row, 0, sizeof(*row));
    row->agent = index;
    row->actor = a->actor;
    row->nav = a->nav;
    if (a->target != 0) {
        target_ptr = wgf_gfx_priv_actor_of_silently(a->target);
        if (target_ptr == NULL) a->target = 0;
        else feet_of(a->target, target_ptr, space, to);
    }
    if (a->target != 0) {
        a->target_moved[0] = a->seen ? to[0] - a->target_at[0] : 0.0f;
        a->target_moved[1] = a->seen ? to[2] - a->target_at[2] : 0.0f;
        memcpy(a->target_at, to, sizeof(to));
        a->seen = true;
    }
    if (a->target == 0 && !a->has_point) {
        a->arrived = false;
        return true;
    }
    if (a->target == 0) memcpy(to, a->point, sizeof(to));
    reach = a->reach;
    if (a->target != 0 && agent_of_silently(a->target) != NULL) reach = fmaxf(reach, TOUCHING * n->agent.radius);
    reach = fmaxf(reach, 0.1f * n->agent.radius);
    row->target = a->target;
    row->reach = reach;
    row->distance = level(a->member.feet, to);
    a->arrived = fabsf(to[1] - a->member.feet[1]) <= n->agent.height &&
                 row->distance <= (a->arrived ? 1.1f * reach + 0.1f * n->agent.radius : reach);
    row->held = a->arrived || (!a->steered && row->distance <= reach + n->agent.radius);
    return true;
}

/* The crowd on `n`, with room for `count` agents: made, or made again with more. */
static void *crowd_for(wgf_nav_priv_navmesh_t *n, const row_t *rows, int count)
{
    int capacity = wgf_nav_priv_crowd_capacity(n->crowd), i;
    if (n->crowd != NULL && capacity >= count) return n->crowd;
    if (capacity < CROWD_MIN) capacity = CROWD_MIN;
    while (capacity < count) capacity *= 2;
    wgf_nav_priv_crowd_free(n->crowd);
    for (i = 0; i < count; i++) wgf_nav_priv_crowd_leave(NULL, &nav_agents.agents[rows[i].agent].member);
    n->crowd = wgf_nav_priv_crowd_make(n->detour, capacity, n->agent.radius, n->agent.height);
    return n->crowd;
}

/* The goals of the agents of one navmesh, in their groups. */
static void aim(const row_t *rows, int count, const wgf_nav_priv_navmesh_t *n, space_t *space, float dt)
{
    int i, end;
    for (i = 0; i < count; i = end) {
        agent_t *a = &nav_agents.agents[rows[i].agent];
        wgf_nav_priv_place_t place;
        float target[3];
        end = i + 1;
        if (rows[i].target == 0) {
            if (a->has_point && !a->point_found) {
                a->point_found = true;
                if (!wgf_nav_priv_crowd_place(n->crowd, a->point, true, &a->member.goal)) a->member.goal.polygon = 0;
            }
            a->member.going = a->has_point && !a->arrived && a->member.goal.polygon != 0;
            continue;
        }
        while (end < count && rows[end].target == rows[i].target && rows[end].reach == rows[i].reach) end++;
        feet_of(rows[i].target, wgf_gfx_priv_actor_of_silently(rows[i].target), space, target);
        if (wgf_nav_priv_crowd_place(n->crowd, target, true, &place)) {
            surround(rows + i, end - i, n->crowd, n->agent.radius, target, &place, dt);
        } else { /* off the navmesh: on toward where it was last */
            int k;
            for (k = i; k < end; k++) {
                a = &nav_agents.agents[rows[k].agent];
                a->member.going = !a->arrived && !a->waiting && a->member.goal.polygon != 0;
            }
        }
    }
}

static void tick(float dt)
{
    space_t space = {0};
    int count = 0, i, k, end;
    if (dt <= 0.0f) return;
    for (i = 0; i < nav_agents.count;) {
        if (wgf_gfx_priv_actor_of_silently(nav_agents.agents[i].actor) == NULL) drop(i);
        else i++;
    }
    if (nav_agents.count == 0 || !make_work()) return;
    for (i = 0; i < nav_agents.count; i++) {
        if (look(&nav_agents.agents[i], i, &space, &nav_agents.rows[count])) count++;
    }
    qsort(nav_agents.rows, (size_t)count, sizeof(row_t), by_group);
    for (i = 0; i < count; i = end) {
        const row_t *rows = &nav_agents.rows[i];
        wgf_nav_priv_navmesh_t *n = wgf_nav_priv_navmesh_of_silently(rows->nav);
        for (end = i + 1; end < count && nav_agents.rows[end].nav == rows->nav; end++) {}
        if (crowd_for(n, rows, end - i) == NULL) {
            for (k = i; k < end; k++) set_velocity(&nav_agents.agents[nav_agents.rows[k].agent], &space, 0.0f, 0.0f);
            continue;
        }
        aim(rows, end - i, n, &space, dt);
        for (k = i; k < end; k++) {
            agent_t *a = &nav_agents.agents[nav_agents.rows[k].agent];
            a->member.speed = a->speed;
            a->member.steered = a->steered;
            nav_agents.members[k - i] = &a->member;
        }
        wgf_nav_priv_crowd_step(n->crowd, nav_agents.members, end - i, dt);
        for (k = i; k < end; k++) {
            agent_t *a = &nav_agents.agents[nav_agents.rows[k].agent];
            set_velocity(a, &space, a->member.velocity[0], a->member.velocity[1]);
        }
    }
}

static void stop(void)
{
    while (nav_agents.count > 0) drop(nav_agents.count - 1);
    free(nav_agents.agents);
    free(nav_agents.slots);
    free(nav_agents.rows);
    free(nav_agents.members);
    free(nav_agents.angles);
    memset(&nav_agents, 0, sizeof(nav_agents));
}

static wgf_core_priv_part_t part = {.name = "nav agents",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_NAV_AGENTS,
                                    .timed = WGF_CORE_PRIV_TIMED_PHYSICS,
                                    .tick = tick,
                                    .stop = stop};

/* --- the public calls -------------------------------------------------------- */

bool wgf_nav_agent_add(wgf_actor_t actor, wgf_navmesh_t nav)
{
    const wgf_nav_priv_navmesh_t *n = wgf_nav_priv_navmesh_of_at(nav, WGF_CORE_PRIV_CALLER);
    agent_t *a;
    int index;
    if (n == NULL || wgf_gfx_priv_actor_of(actor) == NULL) return false;
    a = agent_of_silently(actor);
    if (a != NULL) {
        if (a->nav == nav) return true;
        leave(a);
        wgf_core_priv_resource_retain(nav);
        wgf_core_priv_resource_release(a->nav);
    } else {
        if (nav_agents.count == AGENTS_MAX) {
            wgf_log_warn("wgf_nav_agent_add: there are %d agents already", AGENTS_MAX);
            return false;
        }
        if (!make_room(actor)) {
            wgf_log_error("wgf_nav_agent_add: no memory for another agent");
            return false;
        }
        index = WGF_CORE_PRIV_HANDLE_INDEX(actor);
        /* one whose actor was destroyed, and its index reused, since the last tick */
        if (nav_agents.slots[index] != 0) drop(nav_agents.slots[index] - 1);
        a = &nav_agents.agents[nav_agents.count++];
        nav_agents.slots[index] = nav_agents.count;
        memset(a, 0, sizeof(*a));
        a->actor = actor;
        a->speed = 3.5f;
        a->reach = 0.5f;
        a->steered = true;
        a->member.id = -1;
        wgf_core_priv_resource_retain(nav);
        wgf_nav_priv_set_crowd_free(wgf_nav_priv_crowd_free);
        if (!nav_agents.installed) {
            wgf_core_priv_part_install(&part);
            nav_agents.installed = true;
        }
    }
    a->nav = nav;
    a->built = n->built;
    a->point_found = false;
    a->member.goal.polygon = 0;
    return true;
}

bool wgf_nav_agent_remove(wgf_actor_t actor)
{
    if (agent_of(actor) == NULL) return false;
    drop(nav_agents.slots[WGF_CORE_PRIV_HANDLE_INDEX(actor)] - 1);
    return true;
}

bool wgf_nav_agent_set_speed(wgf_actor_t actor, float speed)
{
    agent_t *a = agent_of(actor);
    if (a == NULL) return false;
    if (!isfinite(speed) || speed < 0.0f) {
        wgf_log_warn("wgf_nav_agent_set_speed: a speed of %g: finite, and not below 0", (double)speed);
        return false;
    }
    a->speed = speed;
    return true;
}

float wgf_nav_agent_get_speed(wgf_actor_t actor)
{
    const agent_t *a = agent_of(actor);
    return a != NULL ? a->speed : 0.0f;
}

bool wgf_nav_agent_set_reach(wgf_actor_t actor, float distance)
{
    agent_t *a = agent_of(actor);
    if (a == NULL) return false;
    if (!isfinite(distance) || distance < 0.0f) {
        wgf_log_warn("wgf_nav_agent_set_reach: a distance of %g: finite, and not below 0", (double)distance);
        return false;
    }
    a->reach = distance;
    return true;
}

float wgf_nav_agent_get_reach(wgf_actor_t actor)
{
    const agent_t *a = agent_of(actor);
    return a != NULL ? a->reach : 0.0f;
}

/* Its target cleared, for another, or none. */
static void clear_target(agent_t *a)
{
    a->target = 0;
    a->has_point = false;
    a->point_found = false;
    a->seen = false;
    a->arrived = false;
    a->waiting = a->settled = false;
    a->nearest = 1e9f;
    a->since = 0.0f;
    a->member.going = false;
    a->member.goal.polygon = 0;
}

bool wgf_nav_agent_set_target(wgf_actor_t actor, float x, float y, float z)
{
    agent_t *a = agent_of(actor);
    if (a == NULL) return false;
    if (!isfinite(x) || !isfinite(y) || !isfinite(z)) {
        wgf_log_warn("wgf_nav_agent_set_target: %g, %g, %g isn't finite", (double)x, (double)y, (double)z);
        return false;
    }
    if (a->has_point && a->point[0] == x && a->point[1] == y && a->point[2] == z) return true;
    clear_target(a);
    a->has_point = true;
    a->point[0] = x, a->point[1] = y, a->point[2] = z;
    return true;
}

bool wgf_nav_agent_set_target_actor(wgf_actor_t actor, wgf_actor_t target)
{
    agent_t *a = agent_of(actor);
    if (a == NULL || wgf_gfx_priv_actor_of(target) == NULL) return false;
    if (target == actor) {
        wgf_log_warn("wgf_nav_agent_set_target_actor: actor %u can't follow itself", (unsigned)actor);
        return false;
    }
    if (a->target == target) return true;
    clear_target(a);
    a->target = target;
    return true;
}

wgf_vec3_t wgf_nav_agent_get_target(wgf_actor_t actor)
{
    const agent_t *a = agent_of(actor);
    if (a == NULL || !a->has_point) return wgf_vec3_make(0.0f, 0.0f, 0.0f);
    return wgf_vec3_make(a->point[0], a->point[1], a->point[2]);
}

wgf_actor_t wgf_nav_agent_get_target_actor(wgf_actor_t actor)
{
    const agent_t *a = agent_of(actor);
    return a != NULL && wgf_gfx_priv_actor_of_silently(a->target) != NULL ? a->target : 0;
}

bool wgf_nav_agent_clear_target(wgf_actor_t actor)
{
    agent_t *a = agent_of(actor);
    if (a == NULL) return false;
    clear_target(a);
    return true;
}

bool wgf_nav_agent_has_arrived(wgf_actor_t actor)
{
    const agent_t *a = agent_of(actor);
    return a != NULL && a->arrived;
}

bool wgf_nav_agent_set_steered(wgf_actor_t actor, bool steered)
{
    agent_t *a = agent_of(actor);
    if (a == NULL) return false;
    a->steered = steered;
    return true;
}

bool wgf_nav_agent_is_steered(wgf_actor_t actor)
{
    const agent_t *a = agent_of(actor);
    return a != NULL && a->steered;
}

wgf_vec3_t wgf_nav_agent_get_velocity(wgf_actor_t actor)
{
    const agent_t *a = agent_of(actor);
    return a != NULL ? wgf_vec3_make(a->velocity[0], 0.0f, a->velocity[1]) : wgf_vec3_make(0.0f, 0.0f, 0.0f);
}
