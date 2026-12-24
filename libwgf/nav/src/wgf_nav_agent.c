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
#define FAR_AWAY 20.0f    /* farther than this from a ring, in places, it walks to the target itself */
#define MOVED 0.25f       /* its place is found on the navmesh again once it moved this, in radii */
#define KEPT 0.5f         /* how far another may stand into its place before it isn't its own, in places */
#define SETTLE 0.5f       /* the seconds without getting nearer its place until an agent gives it up */
#define REST 2.0f         /* the seconds it stands then, doubled each time, up to */
#define REST_MOST 16.0f
#define RINGS 32
#define LEVEL 9           /* the rings filled on the target's own floor alone, before any behind them or elsewhere */
#define SECTORS 128       /* the parts of a ring that are, or aren't, on that floor */
#define SCENES 8          /* the groups whose rings are known at once */
#define PROMOTED 2        /* the agents given a nearer ring's room in a tick, a group, */
#define ASIDE 1.5f        /* where it is at most so many places to their side: farther, they would shuffle round */
#define WOKEN 8           /* the nearest at rest looked at in a tick, a group, for a clear way to the target, */
#define CLEAR 1.8f        /* which nobody stands within so many radii of */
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
    /* its place around a target actor, its own until the target walks away from it, another stands
       in it, or there is room nearer: its ring (0 at the reach, -1 for none), and its angle */
    int ring;
    float angle;
    float around[2];    /* where the target was as it was given, x and z */
    float spot[2];      /* where the member's goal was last looked for, x and z; `spotted` once it was */
    bool spotted;
    bool waiting;       /* at its place in a ring behind the first: it stands */
    /* the others don't let it nearer its place: the nearest it came, and the seconds since; it then
       gives the place up and stands for `rest` seconds, longer each time */
    float nearest, since, rest, rested;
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
    float bearing;  /* from its target, 0 up to a turn */
    bool held;      /* it takes the room where it stands: arrived, moved by the application, or at rest */
} row_t;

/* The room taken in a ring: a bit for each of its angles, set where a place can't be. */
#define ANGLES 2048
#define WORDS (ANGLES / 32)
typedef struct ring_t {
    uint32_t taken[WORDS];
} ring_t;

/* Where the rings around one target are on its own floor, a straight walk from it: looked at as each
 * part is asked for, and again once the target has moved as far as places are given anew. */
typedef struct scene_t {
    wgf_navmesh_t nav;
    wgf_actor_t target;
    float reach;
    uint32_t built;
    float at[3];
    uint32_t known[LEVEL][SECTORS / 32], off[LEVEL][SECTORS / 32];
    int used; /* the tick it was last asked in */
} scene_t;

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
    int work_capacity;
    scene_t scenes[SCENES];
    int ticks;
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
    if (nav_agents.work_capacity >= nav_agents.count) return true;
    rows = (row_t *)realloc(nav_agents.rows, sizeof(row_t) * capacity);
    if (rows != NULL) nav_agents.rows = rows;
    members = (wgf_nav_priv_member_t **)realloc(nav_agents.members, sizeof(*members) * capacity);
    if (members != NULL) nav_agents.members = members;
    if (rows == NULL || members == NULL) return false;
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

/* An angle in 0 up to a turn, from one within a few turns of it. */
static float wrap(float angle)
{
    while (angle < 0.0f) angle += TURN;
    while (angle >= TURN) angle -= TURN;
    return angle;
}

/* The room one standing `distance` from the target takes in a ring at `ring` from it, whose places are
 * `gap` of a turn, `apart`, from each other: half the angle it covers. One inside the first ring covers
 * its own way in, as if it stood in the ring; one clear of the ring, 0. */
static float width_of(float distance, float ring, float apart, float gap, bool first)
{
    float c;
    if (first && distance <= ring) return gap;
    if (fabsf(distance - ring) >= apart) return 0.0f;
    if (distance <= 0.0f) return ring < apart ? TURN : 0.0f;
    c = (ring * ring + distance * distance - apart * apart) / (2.0f * ring * distance);
    if (c >= 1.0f) return 0.0f;
    return c <= -1.0f ? TURN : wgf_trig_acos(c);
}

/* The angles nearer than `width` to `angle` taken. */
static void take(ring_t *ring, float angle, float width)
{
    const float each = TURN / (float)ANGLES;
    int first = (int)floorf((angle - width) / each) + 1, last = (int)ceilf((angle + width) / each) - 1;
    if (last - first >= ANGLES) first = 0, last = ANGLES - 1;
    while (first <= last) { /* a word at a time */
        const int at = first & (ANGLES - 1), bit = at & 31;
        const int count = last - first + 1 < 32 - bit ? last - first + 1 : 32 - bit;
        ring->taken[at >> 5] |= (count == 32 ? 0xFFFFFFFFu : (1u << count) - 1u) << bit;
        first += count;
    }
}

/* The bit `angle`, in 0 up to a turn, is in. */
static int bit_of(float angle)
{
    return (int)(angle * ((float)ANGLES / TURN)) & (ANGLES - 1);
}

/* The free angle nearest `from`, by how far round it is (its sign the way): 0 where `from` is free, else
 * to the middle of a bit, so that rounding doesn't put the angle in the next one; a turn for none. */
static float free_near(const ring_t *ring, float from)
{
    const int at = bit_of(from);
    int up = 0, down = 0;
    while (up < ANGLES) { /* past the words that are full, then bit by bit */
        const int a = (at + up) & (ANGLES - 1);
        if ((a & 31) == 0 && ring->taken[a >> 5] == 0xFFFFFFFFu) up += 32;
        else if ((ring->taken[a >> 5] >> (a & 31) & 1u) == 0) break;
        else up++;
    }
    if (up == 0) return 0.0f;
    if (up >= ANGLES) return TURN;
    while (down < up) { /* no farther than the other way */
        const int a = (at - down) & (ANGLES - 1);
        if ((a & 31) == 31 && ring->taken[a >> 5] == 0xFFFFFFFFu) down += 32;
        else if ((ring->taken[a >> 5] >> (a & 31) & 1u) == 0) break;
        else down++;
    }
    return ((float)(down < up ? at - down : at + up) + 0.5f) * (TURN / (float)ANGLES) - from;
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

/* `a` given the place at `angle` in `ring`. */
static void give(agent_t *a, int ring, float angle, const float target[3])
{
    a->ring = ring;
    a->angle = wrap(angle);
    a->around[0] = target[0];
    a->around[1] = target[2];
    a->nearest = 1e9f;
    a->since = 0.0f;
    a->waiting = false;
}

/* The scene of a group, as it is now, or a new one in the place of the least lately asked for. */
static scene_t *scene_of(const row_t *row, uint32_t built, const float target[3], float radius)
{
    scene_t *scene = &nav_agents.scenes[0];
    int i;
    for (i = 0; i < SCENES; i++) {
        scene_t *s = &nav_agents.scenes[i];
        if (s->nav == row->nav && s->target == row->target && s->reach == row->reach && s->built == built) {
            scene = s;
            break;
        }
        if (s->used < scene->used) scene = s;
    }
    if (i == SCENES || level(scene->at, target) > 2.0f * radius || fabsf(scene->at[1] - target[1]) > 0.5f * radius) {
        memset(scene, 0, sizeof(*scene));
        scene->nav = row->nav;
        scene->target = row->target;
        scene->reach = row->reach;
        scene->built = built;
        memcpy(scene->at, target, sizeof(scene->at));
    }
    scene->used = nav_agents.ticks;
    return scene;
}

/* What the rings are filled in: a crowd, around a place, `apart` from each other. */
typedef struct around_t {
    void *crowd;
    const float *target;
    const wgf_nav_priv_place_t *place;
    float radius, apart; /* an agent's, and between two */
    scene_t *scene;
} around_t;

/* Whether the place at `angle` in ring `ring`, `away` from the target, isn't on its floor, or is
 * behind a wall. */
static bool elsewhere(const around_t *around, int ring, float away, float angle)
{
    const int sector = bit_of(angle) / (ANGLES / SECTORS);
    const uint32_t bit = 1u << (sector & 31);
    uint32_t *known = &around->scene->known[ring][sector >> 5], *off = &around->scene->off[ring][sector >> 5];
    if ((*known & bit) == 0) {
        const float middle = ((float)sector + 0.5f) * (TURN / (float)SECTORS);
        const float spot[3] = {around->target[0] + away * wgf_trig_cos(middle), around->place->at[1],
                               around->target[2] + away * wgf_trig_sin(middle)};
        wgf_nav_priv_place_t there;
        wgf_nav_priv_crowd_along(around->crowd, around->place, spot, &there);
        *known |= bit;
        if (level(spot, there.at) > around->radius ||
            fabsf(there.at[1] - around->place->at[1]) > 1.5f * around->radius) {
            *off |= bit;
        }
    }
    return (*off & bit) != 0;
}

/* The free angle nearest `from` in a ring, as free_near's; where `on_floor`, one on the target's own:
 * the parts of the ring that aren't are taken as they are met, each with the free bit it was met by, so
 * a part is met once. */
static float place_near(const around_t *around, ring_t *taken, int ring, float away, bool on_floor, float from)
{
    enum { EACH = ANGLES / SECTORS };
    int bit, end;
    for (;;) {
        const float off = free_near(taken, from);
        const float angle = wrap(from + (off >= TURN ? 0.0f : off));
        if (off >= TURN || !on_floor || !elsewhere(around, ring, away, angle)) return off;
        for (bit = bit_of(angle) & ~(EACH - 1), end = bit + EACH; bit < end; bit++) {
            taken->taken[bit >> 5] |= 1u << (bit & 31);
        }
    }
}

/* The places in one ring, at `away` from the target, of those who see it (`sees`) or of those who
 * don't: those who have one there and still may, then those without one, the nearest first, then a few
 * from the rings behind, the one with the shortest walk to it first, as those farther off don't get
 * past those who stand before them. `full` once there isn't room. Returns how many are left without a
 * place, or with one behind it. */
static int fill_ring_with(const around_t *around, const row_t *rows, int count, int ring, float away, bool on_floor,
                          float gap, bool sees, ring_t *taken, bool *full)
{
    int left = 0, promoted, i;
    for (i = 0; i < count; i++) {
        agent_t *a = &nav_agents.agents[rows[i].agent];
        if (rows[i].held || a->ring != ring || a->member.sees != sees) continue;
        if (fabsf(free_near(taken, a->angle)) > KEPT * gap || /* another stands there */
            (on_floor && elsewhere(around, ring, away, a->angle))) {
            a->ring = -1;
            continue;
        }
        take(taken, a->angle, gap);
    }
    for (i = 0; i < count; i++) {
        agent_t *a = &nav_agents.agents[rows[i].agent];
        float off;
        if (rows[i].held || (a->ring >= 0 && a->ring <= ring) || a->member.sees != sees) continue;
        left++;
        if (*full || a->ring > ring || rows[i].distance > away + FAR_AWAY * around->apart) continue;
        off = place_near(around, taken, ring, away, on_floor, rows[i].bearing);
        if (off >= TURN) {
            *full = true;
            continue;
        }
        give(a, ring, rows[i].bearing + off, around->target);
        take(taken, a->angle, gap);
        left--;
    }
    for (promoted = 0; !*full && promoted < PROMOTED; promoted++) {
        agent_t *best = NULL;
        float least = 0.0f, best_angle = 0.0f;
        for (i = 0; i < count; i++) {
            agent_t *a = &nav_agents.agents[rows[i].agent];
            float off, angle, x, z, walk;
            if (rows[i].held || a->ring <= ring || a->member.sees != sees) continue;
            if (best != NULL && rows[i].distance - away >= least) break; /* the rest are farther from all of it */
            off = place_near(around, taken, ring, away, on_floor, rows[i].bearing);
            if (off >= TURN) {
                *full = true;
                break;
            }
            if (fabsf(off) > ASIDE * gap) continue;
            angle = rows[i].bearing + off;
            x = around->target[0] + away * wgf_trig_cos(angle) - a->member.feet[0];
            z = around->target[2] + away * wgf_trig_sin(angle) - a->member.feet[2];
            walk = sqrtf(x * x + z * z);
            if (best == NULL || walk < least) best = a, least = walk, best_angle = angle;
        }
        if (*full || best == NULL) break;
        give(best, ring, best_angle, around->target);
        take(taken, best->angle, gap);
        left--;
    }
    return left;
}

/* The places in one ring, at `away` from the target: around those who stand there, first those who see
 * the target, then the others, who would leave places empty until they have come. Returns how many are
 * left without a place, or with one behind it. */
static int fill_ring(const around_t *around, const row_t *rows, int count, int ring, float away, bool on_floor)
{
    const float apart = around->apart, gap = 2.0f * wgf_trig_asin(fminf(apart / (2.0f * away), 1.0f));
    const int most = (int)(1.5f * TURN / gap); /* at the target, however closely they stand */
    int inside = 0, left, i;
    bool full = false;
    ring_t taken;
    memset(&taken, 0, sizeof(taken));
    for (i = 0; i < count; i++) {
        float width;
        if (!rows[i].held) continue;
        width = width_of(rows[i].distance, away, apart, gap, ring == 0);
        if (width <= 0.0f) continue;
        take(&taken, rows[i].bearing, width);
        if (ring == 0 && ++inside >= most) full = true;
    }
    left = fill_ring_with(around, rows, count, ring, away, on_floor, gap, true, &taken, &full);
    return left + fill_ring_with(around, rows, count, ring, away, on_floor, gap, false, &taken, &full);
}

/* Whether the others keep `a`, `off` from its place, from getting nearer it: it gives it up, and
 * stands for a while. */
static bool gives_up(agent_t *a, float off, float radius, float dt)
{
    if (off < a->nearest - 0.1f * radius) {
        a->nearest = off;
        a->since = 0.0f;
        return false;
    }
    a->since += dt;
    if (a->since <= SETTLE) return false;
    a->rest = a->rest > 0.0f ? fminf(2.0f * a->rest, REST_MOST) : REST;
    a->rested = 0.0f;
    a->ring = -1;
    return true;
}

/* How far ring `ring` is from the target. */
static float away_of(int ring, float first, float apart)
{
    return first + (float)(ring < LEVEL ? ring : ring - LEVEL + 1) * apart;
}

/* The nearest few of those at rest go on, where nobody stands between them and the target any more.
 * `rows` are those held first, then the others, each the nearest first. */
static void wake(row_t *rows, int count, const float target[3], float radius)
{
    int i, j, looked = 0;
    for (i = 0; i < count && looked < WOKEN; i++) {
        agent_t *a = &nav_agents.agents[rows[i].agent];
        const float x = target[0] - a->member.feet[0], z = target[2] - a->member.feet[2], away = rows[i].distance;
        bool clear = true;
        if (a->arrived || !a->steered || a->rest <= a->rested) continue;
        looked++;
        if (a->rested < SETTLE || away <= 0.0f) continue;
        for (j = 0; j < count && clear; j++) {
            const float *feet = nav_agents.agents[rows[j].agent].member.feet;
            const float dx = feet[0] - a->member.feet[0], dz = feet[2] - a->member.feet[2];
            const float along = (dx * x + dz * z) / away, across = fabsf(dx * z - dz * x) / away;
            clear = j == i || along <= 0.0f || along >= away || across >= CLEAR * radius;
        }
        if (clear) a->rested = a->rest;
    }
}

/* The goals of the `count` agents following one target at one reach, the nearest first: each its
 * own place around `target`, in the ring at the reach or one behind it. */
static void surround(row_t *rows, int count, void *crowd, float radius, const float target[3],
                     const wgf_nav_priv_place_t *place, uint32_t built, float dt)
{
    const float apart = APART * radius, first = rows[0].reach * INSIDE;
    const around_t around = {crowd, target, place, radius, apart, scene_of(&rows[0], built, target, radius)};
    int ring, i;
    wake(rows, count, target, radius);
    for (i = 0; i < count; i++) {
        agent_t *a = &nav_agents.agents[rows[i].agent];
        const float x = target[0] - a->around[0], z = target[2] - a->around[1];
        rows[i].bearing = wrap(wgf_trig_atan2(a->member.feet[2] - target[2], a->member.feet[0] - target[0]));
        if (x * x + z * z > 4.0f * radius * radius) { /* the target went: places anew, from where each is now */
            a->ring = -1;
            a->rest = a->rested = 0.0f;
            a->around[0] = target[0];
            a->around[1] = target[2];
        }
        a->member.target = *place;
        if (a->member.turned && (rows[i].held || a->member.sees)) a->member.turned = false;
        if (a->member.turned) rows[i].held = true;
        if (rows[i].held) a->ring = -1;
        if (a->arrived) a->rest = a->rested = 0.0f;
        if (a->rest > a->rested && !rows[i].held) { /* at rest where it stands */
            a->rested += dt;
            rows[i].held = true;
        }
    }
    /* the first ring is wherever the reach is; those behind it, on the target's own floor while there is
       room, and then anywhere, a ring numbered LEVEL more */
    for (ring = 0; ring < LEVEL; ring++) {
        if (fill_ring(&around, rows, count, ring, away_of(ring, first, apart), ring > 0) == 0) break;
    }
    for (; ring >= LEVEL && ring < LEVEL + RINGS; ring++) {
        if (fill_ring(&around, rows, count, ring, away_of(ring, first, apart), false) == 0) break;
    }
    for (i = 0; i < count; i++) {
        agent_t *a = &nav_agents.agents[rows[i].agent];
        const bool follows = a->arrived && walks_away(a, target, rows[i].distance, dt);
        const wgf_nav_priv_place_t goal = a->member.goal;
        float spot[3], ahead[2], away, angle, off;
        a->member.goal = *place;
        a->member.patient = false;
        if (a->member.turned) { /* on its other way, to the target itself */
            a->waiting = a->spotted = false;
            a->member.patient = a->member.going = true;
            continue;
        }
        if (rows[i].held && !follows) {
            a->waiting = a->spotted = false;
            a->member.going = !a->arrived && !a->steered; /* the way it would go, for one not steered */
            continue;
        }
        a->member.going = true;
        if (!follows && a->ring < 0) { /* far off yet, or without room: to the target itself */
            a->waiting = a->spotted = false;
            continue;
        }
        away = follows ? first : away_of(a->ring, first, apart);
        angle = follows ? rows[i].bearing : a->angle;
        lead(a, radius, dt, ahead);
        spot[0] = target[0] + away * wgf_trig_cos(angle) + ahead[0];
        spot[1] = place->at[1];
        spot[2] = target[2] + away * wgf_trig_sin(angle) + ahead[1];
        if (!a->spotted || fabsf(spot[0] - a->spot[0]) > MOVED * radius ||
            fabsf(spot[2] - a->spot[1]) > MOVED * radius) {
            wgf_nav_priv_crowd_along(crowd, place, spot, &a->member.goal);
            a->spot[0] = spot[0];
            a->spot[1] = spot[2];
            a->spotted = true;
        } else {
            a->member.goal = goal; /* as it was */
        }
        if (follows) continue;
        a->member.patient = true;
        off = level(a->member.feet, a->member.goal.at);
        a->waiting = a->ring > 0 && off < (a->waiting ? 2.0f : 1.0f) * radius;
        /* held up on its way, behind a wall or on another floor, it goes on: it isn't its place that is taken */
        a->member.going = !a->waiting && !(a->member.sees && gives_up(a, off, radius, dt));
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
        a->point_found = a->spotted = false;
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
    a->member.patient = false;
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
    row->held = a->arrived || !a->steered;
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
static void aim(row_t *rows, int count, const wgf_nav_priv_navmesh_t *n, space_t *space, float dt)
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
            a->member.target = a->member.goal;
            a->member.going = a->has_point && !a->arrived && a->member.goal.polygon != 0;
            continue;
        }
        while (end < count && rows[end].target == rows[i].target && rows[end].reach == rows[i].reach) end++;
        feet_of(rows[i].target, wgf_gfx_priv_actor_of_silently(rows[i].target), space, target);
        if (wgf_nav_priv_crowd_place(n->crowd, target, true, &place)) {
            surround(rows + i, end - i, n->crowd, n->agent.radius, target, &place, n->built, dt);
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
    nav_agents.ticks++;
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
        row_t *rows = &nav_agents.rows[i];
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
        wgf_nav_priv_crowd_step(n->crowd, nav_agents.members, end - i, n->crowding, dt);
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
        a->ring = -1;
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
    a->point_found = a->spotted = false;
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
    a->waiting = a->spotted = false;
    a->ring = -1;
    a->rest = a->rested = 0.0f;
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
