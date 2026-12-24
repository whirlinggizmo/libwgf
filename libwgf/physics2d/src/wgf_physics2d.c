#include "wgf_body2d.h"
#include "wgf_physics2d.h"

#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "wgf_component.h"
#include "wgf_core_format_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_draw.h"
#include "wgf_ecs_priv.h"
#include "wgf_log.h"
#include "wgf_mat4.h"
#include "wgf_physics2d_enable_priv.h"
#include "wgf_physics2d_priv.h"
#include "wgf_quat.h"
#include "wgf_layer2d.h"
#include "wgf_trig.h"
#include "wgf_world.h"

/* physics2d (wgf_physics2d.h): the body component, the ecs's through its hooks for a part's
 * components (wgf_ecs_priv.h), its data the store's; each tick, after the ecs's systems, the
 * world made to match it (a body whose settings changed created again, one the application moved
 * placed where it is), stepped, and the actors set where it placed them; then contacts and the
 * sensors' overlaps raised as the ecs's events. A part (wgf_core_part_priv.h): installed by the
 * first call that starts physics, so an application that doesn't create a body doesn't link any of
 * it, Box2D included. */

#define GRAVITY_METERS 9.81f
#define SUBSTEPS 4
#define TOUCHES 8 /* the most bodies a character's contacts count at once */

typedef struct body_t {
    b2BodyId id; /* Box2D's; b2_nullBodyId until created */
    int type, shape;
    float size[2], offset[2], mass, friction, bounce, rolling, damping[2], gravity_scale;
    int points;      /* a shape of points': its slot in physics.point_sets + 1 (x and y in turn); 0 none */
    int point_count; /* floats */
    int layer, mask;
    bool fixed_rotation, bullet;
    bool shape_set; /* its shape set, so a character doesn't receive a person's */
    bool dirty; /* created again at the next tick */
    float velocity[2], spin, impulse[2];
    bool moving_set, impulse_set; /* a velocity or a push waiting for the body to be created, or to run again */
    wgf_gfx_priv_stop_t stopped; /* what its body was last stopped for (hold) */
    b2MassData mass_data;        /* a paused dynamic body's, whose mass in the world is 0 */
    /* a kinematic body's or a sensor's velocity and spin, as the game set them, which it moves by;
       and whether its tick moved it to where its actor was placed instead (Box2D's velocity then
       the one reaching there, the game's given back after the step) */
    float drive[2], drive_spin;
    bool targeted;
    b2Transform target; /* where its actor was placed, which a move faster than Box2D's fastest finishes with a jump */
    wgf_vec3_t placed;            /* its actor's position and rotation as physics last left them */
    wgf_quat_t placed_rotation;
    /* a character's: the steps it climbs, the steepest ground it stands on; as its last tick
       left it, whether it stands, the ground's normal and its velocity where it stands, and the
       bodies it touches (its contacts, its own: Box2D's are filtered out) */
    float step, max_slope;
    bool grounded;
    float ground[2], ground_velocity[2];
    wgf_actor_t touching[TOUCHES];
    int touching_count;
} body_t;

/* A pair of actors touching (a contact) or overlapping (a sensor and what it found), counted by
 * their shapes touching, so a chain's segments begin and end once: an open-addressed table. */
typedef struct pair_t {
    wgf_actor_t a, b; /* a contact's in order of handle; a sensor's the sensor first */
    int count;        /* 0: the slot is free */
    bool sensor;
} pair_t;

static struct {
    bool started;
    float units; /* a meter's, as set; 0 the default, 1 */
    float gravity[2];
    bool gravity_set;
    b2WorldId world;
    wgf_ecs_priv_id_t body_id;
    wgf_ecs_priv_query_t *bodies;
    pair_t *pairs;
    int pair_capacity, pair_count;
    float **point_sets; /* the bodies' points, malloc'd: physics2d's, so a stop frees them without the store */
    int point_set_capacity;
} physics;

static const float *points_of(const body_t *b)
{
    return b->points > 0 ? physics.point_sets[b->points - 1] : NULL;
}

static void forget_points(body_t *b)
{
    if (b->points > 0) {
        free(physics.point_sets[b->points - 1]);
        physics.point_sets[b->points - 1] = NULL;
    }
    b->points = 0;
    b->point_count = 0;
}

/* `points` (malloc'd) the body's, in a free slot: false, and freed, where there isn't room. */
static bool keep_points(body_t *b, float *points, int count)
{
    int i;
    forget_points(b);
    for (i = 0; i < physics.point_set_capacity && physics.point_sets[i] != NULL; i++) {
    }
    if (i == physics.point_set_capacity) {
        const int capacity = i > 0 ? 2 * i : 16;
        float **grown = (float **)realloc(physics.point_sets, sizeof(float *) * (size_t)capacity);
        if (grown == NULL) {
            free(points);
            return false;
        }
        memset(grown + i, 0, sizeof(float *) * (size_t)(capacity - i));
        physics.point_sets = grown;
        physics.point_set_capacity = capacity;
    }
    physics.point_sets[i] = points;
    b->points = i + 1;
    b->point_count = count;
    return true;
}

static bool start(void);

/* Enabled (wgf_app_enable_physics2d): stored apart from `physics`, which a stop clears, since an
 * enable outlives a world. */
static bool enabled;

static float units_per_meter(void)
{
    return physics.units > 0.0f ? physics.units : 1.0f;
}

/* ---- the components' data ------------------------------------------------------------- */

static body_t *body_of(wgf_actor_t actor)
{
    if (!physics.started) return NULL;
    return (body_t *)wgf_ecs_priv_get(actor, physics.body_id);
}

/* A setter's body: physics started, the actor's body, its settings to be created again. */
static body_t *changing(wgf_actor_t actor)
{
    body_t *b;
    if (!start()) return NULL;
    b = body_of(actor);
    if (b != NULL) b->dirty = true;
    return b;
}

static bool made(const body_t *b)
{
    return B2_IS_NON_NULL(b->id) && !b->dirty;
}

/* Created, and neither paused nor disabled: its velocity is the world's body's. */
static bool running(const body_t *b)
{
    return made(b) && b->stopped == WGF_GFX_PRIV_STOP_NONE;
}

/* ---- where an actor is ---------------------------------------------------------------- */

/* The actor's place in its tree's root's space, the simulation's (not where it is drawn): x, y,
 * and its turn about z. */
static void world_pose(wgf_actor_t actor, float position[2], float *angle)
{
    const wgf_mat4_t world = wgf_gfx_priv_actor_get_simulated_world(actor);
    const wgf_vec3_t p = wgf_mat4_get_translation(world);
    const wgf_quat_t q = wgf_mat4_get_rotation(world);
    position[0] = p.x;
    position[1] = p.y;
    *angle = 2.0f * wgf_trig_atan2(q.z, q.w);
    if (*angle > 3.14159265f) *angle -= 6.28318531f;
    if (*angle < -3.14159265f) *angle += 6.28318531f;
}

/* The actor placed at x, y, turned `angle` about z, in its root's space, as its own transform
 * under its parent; its depth preserved. */
static void put_actor(wgf_actor_t actor, const float position[2], float angle)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
    const wgf_vec2_t half = wgf_trig_cos_sin(angle * 0.5f);
    wgf_vec3_t p;
    wgf_quat_t q = wgf_quat_make(0.0f, 0.0f, half.y, half.x);
    if (actor_ptr == NULL) return;
    p = wgf_vec3_make(position[0], position[1],
                      wgf_mat4_get_translation(wgf_gfx_priv_actor_get_simulated_world(actor)).z);
    if (actor_ptr->parent != 0) {
        const wgf_mat4_t parent = wgf_gfx_priv_actor_get_simulated_world(actor_ptr->parent);
        const wgf_mat4_t local = wgf_mat4_mul(wgf_mat4_invert(parent), wgf_mat4_from_trs(p, q, wgf_vec3_make(1, 1, 1)));
        p = wgf_mat4_get_translation(local);
        q = wgf_mat4_get_rotation(local);
    }
    actor_ptr->position = p;
    actor_ptr->rotation = wgf_quat_normalize(q);
    wgf_gfx_priv_actor_transform_changed(actor);
}

/* A kinematic body or a sensor: moved by its velocity, or by its actor (a Box2D kinematic body). */
static bool driven(const body_t *b)
{
    return b->type == WGF_BODY2D_TYPE_KINEMATIC || b->type == WGF_BODY2D_TYPE_SENSOR;
}

static bool same_place(const body_t *b, const wgf_gfx_priv_actor_t *actor_ptr)
{
    return b->placed.x == actor_ptr->position.x && b->placed.y == actor_ptr->position.y &&
           b->placed.z == actor_ptr->position.z && b->placed_rotation.x == actor_ptr->rotation.x &&
           b->placed_rotation.y == actor_ptr->rotation.y && b->placed_rotation.z == actor_ptr->rotation.z &&
           b->placed_rotation.w == actor_ptr->rotation.w;
}

static void note_place(body_t *b, wgf_actor_t actor)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
    if (actor_ptr == NULL) return;
    b->placed = actor_ptr->position;
    b->placed_rotation = actor_ptr->rotation;
}

static b2Transform transform_of(wgf_actor_t actor);

b2Transform wgf_physics2d_priv_transform(wgf_actor_t actor)
{
    return transform_of(actor);
}

static b2Transform transform_of(wgf_actor_t actor)
{
    float p[2], angle;
    b2Transform t;
    world_pose(actor, p, &angle);
    t.p.x = p[0];
    t.p.y = p[1];
    t.q = b2MakeRot(angle);
    return t;
}

/* ---- pairs touching ---------------------------------------------------------------------- */

static uint32_t pair_hash(wgf_actor_t a, wgf_actor_t b, bool sensor)
{
    uint32_t h = (uint32_t)a * 2654435761u ^ ((uint32_t)b + 0x9E3779B9u) * 2246822519u;
    h ^= sensor ? 0x85EBCA6Bu : 0u;
    return h ^ (h >> 15);
}

/* The slot of a pair, or the free slot it would go in. */
static int pair_slot(wgf_actor_t a, wgf_actor_t b, bool sensor)
{
    const uint32_t mask = (uint32_t)physics.pair_capacity - 1u;
    uint32_t i = pair_hash(a, b, sensor) & mask;
    while (physics.pairs[i].count > 0 &&
           !(physics.pairs[i].a == a && physics.pairs[i].b == b && physics.pairs[i].sensor == sensor)) {
        i = (i + 1u) & mask;
    }
    return (int)i;
}

static bool pairs_room(void)
{
    pair_t *old = physics.pairs, *grown;
    const int old_capacity = physics.pair_capacity, capacity = old_capacity > 0 ? old_capacity * 2 : 256;
    int i;
    if (physics.pair_count + 1 <= old_capacity / 2) return true;
    grown = (pair_t *)calloc((size_t)capacity, sizeof(pair_t));
    if (grown == NULL) return false;
    physics.pairs = grown;
    physics.pair_capacity = capacity;
    for (i = 0; i < old_capacity; i++) {
        if (old[i].count > 0) physics.pairs[pair_slot(old[i].a, old[i].b, old[i].sensor)] = old[i];
    }
    free(old);
    return true;
}

/* The slot freed, the pairs after it moved back into the gap (so a search stops only at a
 * free slot). */
static void pair_free(int i)
{
    const uint32_t mask = (uint32_t)physics.pair_capacity - 1u;
    uint32_t hole = (uint32_t)i, j = (uint32_t)i;
    physics.pairs[hole].count = 0;
    physics.pair_count--;
    for (;;) {
        uint32_t home;
        j = (j + 1u) & mask;
        if (physics.pairs[j].count == 0) return;
        home = pair_hash(physics.pairs[j].a, physics.pairs[j].b, physics.pairs[j].sensor) & mask;
        /* j stays where it is when its home lies after the hole, up to j (cyclically) */
        if (hole <= j ? (hole < home && home <= j) : (hole < home || home <= j)) continue;
        physics.pairs[hole] = physics.pairs[j];
        physics.pairs[j].count = 0;
        hole = j;
    }
}

static int32_t layer_of(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->layer : 0;
}

static void raise_pair(bool sensor, bool begun, wgf_actor_t a, wgf_actor_t b)
{
    const wgf_world_event_t event = sensor ? (begun ? WGF_WORLD_EVENT_TRIGGER_ENTER : WGF_WORLD_EVENT_TRIGGER_EXIT)
                                           : (begun ? WGF_WORLD_EVENT_CONTACT_BEGIN : WGF_WORLD_EVENT_CONTACT_END);
    wgf_ecs_priv_raise(event, (int)a, (int)b, layer_of(b));
    wgf_ecs_priv_raise(event, (int)b, (int)a, layer_of(a));
}

/* Two shapes began (or ended) touching: their actors' pair counted, and raised as it begins
 * or ends. */
static void touch(bool sensor, wgf_actor_t a, wgf_actor_t b, bool begun)
{
    int i;
    if (a == 0 || b == 0 || a == b) return;
    if (!sensor && a > b) {
        const wgf_actor_t t = a;
        a = b;
        b = t;
    }
    if (begun && !pairs_room()) return;
    if (physics.pair_capacity == 0) return;
    i = pair_slot(a, b, sensor);
    if (begun) {
        if (physics.pairs[i].count++ == 0) {
            physics.pairs[i].a = a;
            physics.pairs[i].b = b;
            physics.pairs[i].sensor = sensor;
            physics.pair_count++;
            raise_pair(sensor, true, a, b);
        }
    } else if (physics.pairs[i].count > 0 && --physics.pairs[i].count == 0) {
        pair_free(i);
        raise_pair(sensor, false, a, b);
    }
}

/* Every pair of an actor ended, as its body goes: Box2D's own end events for it then name shapes
 * that no longer exist, which are passed over. */
static void untouch_all(wgf_actor_t actor)
{
    int i = 0;
    while (i < physics.pair_capacity) {
        const pair_t p = physics.pairs[i];
        if (p.count > 0 && (p.a == actor || p.b == actor)) {
            pair_free(i);
            raise_pair(p.sensor, false, p.a, p.b);
            continue; /* a pair moved into this slot */
        }
        i++;
    }
}

wgf_actor_t wgf_physics2d_priv_actor_of(b2ShapeId shape)
{
    return (wgf_actor_t)(uintptr_t)b2Body_GetUserData(b2Shape_GetBody(shape));
}

bool wgf_physics2d_priv_body(wgf_actor_t actor, b2BodyId *id)
{
    const body_t *b = body_of(actor);
    if (b == NULL || !made(b)) return false;
    *id = b->id;
    return true;
}

/* ---- creating the world's bodies ----------------------------------------------------------- */

static void unmake_body(wgf_actor_t actor, body_t *b)
{
    if (B2_IS_NON_NULL(b->id)) {
        untouch_all(actor);
        b2DestroyBody(b->id);
    }
    b->id = b2_nullBodyId;
    b->stopped = WGF_GFX_PRIV_STOP_NONE;
    b->touching_count = 0;
    b->grounded = false;
}

static b2Vec2 point_at(const body_t *b, int i)
{
    const float *points = points_of(b);
    b2Vec2 v;
    v.x = points[2 * i] + b->offset[0];
    v.y = points[2 * i + 1] + b->offset[1];
    return v;
}

static b2Vec2 vec(float x, float y)
{
    b2Vec2 v;
    v.x = x;
    v.y = y;
    return v;
}

/* The body's shape, created on its world body: false where its points don't make it (logged). */
static bool make_shape(const body_t *b, const b2ShapeDef *sd)
{
    const int n = b->points > 0 ? b->point_count / 2 : 0;
    const b2Vec2 center = vec(b->offset[0], b->offset[1]);
    switch (b->shape) {
        case WGF_BODY2D_SHAPE_CIRCLE: {
            b2Circle c;
            c.center = center;
            c.radius = b->size[0];
            b2CreateCircleShape(b->id, sd, &c);
            return true;
        }
        case WGF_BODY2D_SHAPE_CAPSULE: {
            const float half = b->size[1] * 0.5f - b->size[0];
            b2Capsule c;
            if (half <= 0.0f) { /* no longer than it is wide: a circle */
                b2Circle circle;
                circle.center = center;
                circle.radius = b->size[0];
                b2CreateCircleShape(b->id, sd, &circle);
                return true;
            }
            c.center1 = vec(center.x, center.y - half);
            c.center2 = vec(center.x, center.y + half);
            c.radius = b->size[0];
            b2CreateCapsuleShape(b->id, sd, &c);
            return true;
        }
        case WGF_BODY2D_SHAPE_POLYGON:
            if (n >= 3 && n <= WGF_BODY2D_POLYGON_MAX) {
                b2Vec2 points[WGF_BODY2D_POLYGON_MAX];
                b2Hull hull;
                b2Polygon polygon;
                int i;
                for (i = 0; i < n; i++) points[i] = point_at(b, i);
                hull = b2ComputeHull(points, n);
                if (hull.count == 0) {
                    wgf_log_warn("wgf_physics2d: a polygon's points don't make a convex hull (in a line, or too close "
                                 "together); a box in its place");
                    break;
                }
                polygon = b2MakePolygon(&hull, 0.0f);
                b2CreatePolygonShape(b->id, sd, &polygon);
                return true;
            }
            break;
        case WGF_BODY2D_SHAPE_SEGMENT:
            if (n >= 2) {
                b2Segment s;
                s.point1 = point_at(b, 0);
                s.point2 = point_at(b, 1);
                b2CreateSegmentShape(b->id, sd, &s);
                return true;
            }
            break;
        case WGF_BODY2D_SHAPE_CHAIN:
        case WGF_BODY2D_SHAPE_LOOP: {
            const bool loop = b->shape == WGF_BODY2D_SHAPE_LOOP;
            if (n >= (loop ? 3 : 2)) {
                b2Vec2 *points = (b2Vec2 *)malloc(sizeof(b2Vec2) * (size_t)n);
                b2ChainDef cd = b2DefaultChainDef();
                int i;
                if (points == NULL) return false;
                for (i = 0; i < n; i++) points[i] = point_at(b, i);
                cd.points = points;
                cd.pointCount = n;
                cd.isLoop = loop;
                /* an open chain's ghosts: each end carried on straight, so a body slides off it */
                cd.ghost1 = vec(2.0f * points[0].x - points[1].x, 2.0f * points[0].y - points[1].y);
                cd.ghost2 = vec(2.0f * points[n - 1].x - points[n - 2].x, 2.0f * points[n - 1].y - points[n - 2].y);
                cd.materials = &sd->material;
                cd.materialCount = 1;
                cd.filter = sd->filter;
                cd.enableSensorEvents = true;
                cd.userData = sd->userData;
                b2CreateChain(b->id, &cd);
                free(points);
                return true;
            }
            break;
        }
        default: break;
    }
    {
        const float w = b->shape == WGF_BODY2D_SHAPE_BOX ? b->size[0] : 1.0f;
        const float h = b->shape == WGF_BODY2D_SHAPE_BOX ? b->size[1] : 1.0f;
        const b2Polygon box = b2MakeOffsetBox(w * 0.5f, h * 0.5f, center, b2Rot_identity);
        b2CreatePolygonShape(b->id, sd, &box);
    }
    return true;
}

/* A character's capsule: its shape's, a circle as tall as it is wide, or one as wide and tall as
 * its box (a shape of points: a box of 1 by 1); its radius, and half its segment's length. */
static void character_size(const body_t *b, float *radius, float *half)
{
    float r = 0.5f, h = 1.0f;
    if (b->shape == WGF_BODY2D_SHAPE_CAPSULE) {
        r = b->size[0];
        h = b->size[1];
    } else if (b->shape == WGF_BODY2D_SHAPE_CIRCLE) {
        r = b->size[0];
        h = 2.0f * r;
    } else if (b->shape == WGF_BODY2D_SHAPE_BOX) {
        r = 0.5f * b->size[0];
        h = b->size[1];
    }
    if (r < 0.02f * units_per_meter()) r = 0.02f * units_per_meter(); /* Box2D's mover requires 0.01 m */
    *radius = r;
    *half = h * 0.5f - r > 0.0f ? h * 0.5f - r : 0.0f;
}

static void make_body(wgf_actor_t actor, body_t *b)
{
    const float upm = units_per_meter();
    const bool character = b->type == WGF_BODY2D_TYPE_CHARACTER;
    b2BodyDef bd = b2DefaultBodyDef();
    b2ShapeDef sd = b2DefaultShapeDef();
    const b2Transform t = transform_of(actor);
    unmake_body(actor, b);
    bd.type = b->type == WGF_BODY2D_TYPE_DYNAMIC ? b2_dynamicBody
              : b->type == WGF_BODY2D_TYPE_STATIC ? b2_staticBody
                                                  : b2_kinematicBody; /* a sensor or a character as a kinematic body */
    bd.position = t.p;
    bd.rotation = character ? b2Rot_identity : t.q; /* a character's capsule stays upright */
    bd.linearDamping = b->damping[0];
    bd.angularDamping = b->damping[1];
    bd.gravityScale = b->gravity_scale;
    bd.motionLocks.angularZ = b->fixed_rotation;
    bd.isBullet = b->bullet && b->type == WGF_BODY2D_TYPE_DYNAMIC;
    bd.userData = (void *)(uintptr_t)actor;
    if (b->moving_set) {
        bd.linearVelocity = vec(b->velocity[0], b->velocity[1]);
        bd.angularVelocity = b->spin;
    }
    b->id = b2CreateBody(physics.world, &bd);

    sd.density = 1.0f / (upm * upm); /* a kilogram a square meter */
    sd.material.friction = b->friction;
    sd.material.restitution = b->bounce;
    sd.material.rollingResistance = b->rolling;
    sd.filter.categoryBits = (uint64_t)(uint32_t)b->layer | ((uint64_t)(uint32_t)b->mask << 32) |
                             (character ? WGF_PHYSICS2D_PRIV_CHARACTER : 0u);
    sd.isSensor = b->type == WGF_BODY2D_TYPE_SENSOR;
    sd.filter.maskBits = sd.isSensor ? ~WGF_PHYSICS2D_PRIV_MOVER : UINT64_MAX; /* a mover passes a sensor */
    sd.enableCustomFiltering = true;
    sd.enableSensorEvents = true;
    sd.enableContactEvents = !sd.isSensor && !character;
    sd.userData = (void *)(uintptr_t)actor;
    if (character) { /* its capsule, as its mover's */
        body_t capsule = *b;
        float r, half;
        character_size(b, &r, &half);
        capsule.shape = WGF_BODY2D_SHAPE_CAPSULE;
        capsule.size[0] = r;
        capsule.size[1] = 2.0f * (half + r);
        make_shape(&capsule, &sd);
    } else {
        make_shape(b, &sd);
    }

    if (b->type == WGF_BODY2D_TYPE_DYNAMIC && b->mass > 0.0f) { /* its mass as set, its shape's inertia scaled */
        b2MassData m = b2Body_GetMassData(b->id);
        if (m.mass > 0.0f) {
            const float scale = b->mass / m.mass;
            m.mass = b->mass;
            m.rotationalInertia *= scale;
            b2Body_SetMassData(b->id, m);
        }
    }
    if (b->impulse_set && !character) b2Body_ApplyLinearImpulseToCenter(b->id, vec(b->impulse[0], b->impulse[1]), true);
    b->drive[0] = b->moving_set ? b->velocity[0] : 0.0f; /* created at rest, but for what was set */
    b->drive[1] = b->moving_set ? b->velocity[1] : 0.0f;
    b->drive_spin = b->moving_set ? b->spin : 0.0f;
    b->targeted = false;
    b->moving_set = b->impulse_set = false;
    b->impulse[0] = b->impulse[1] = 0.0f;
    b->dirty = false;
    note_place(b, actor);
}

/* libwgf's rule for two shapes (wgf_physics2d_priv.h): either one's mask has the other's layer. A
 * character's contacts are its mover's, so Box2D's are left out; a sensor still finds it. */
static bool either_mask(b2ShapeId a, b2ShapeId b, void *context)
{
    const uint64_t fa = b2Shape_GetFilter(a).categoryBits, fb = b2Shape_GetFilter(b).categoryBits;
    (void)context;
    if (((fa | fb) & WGF_PHYSICS2D_PRIV_CHARACTER) != 0 && !b2Shape_IsSensor(a) && !b2Shape_IsSensor(b)) return false;
    return (WGF_PHYSICS2D_PRIV_MASK(fa) & WGF_PHYSICS2D_PRIV_LAYER(fb)) != 0 ||
           (WGF_PHYSICS2D_PRIV_MASK(fb) & WGF_PHYSICS2D_PRIV_LAYER(fa)) != 0;
}

/* ---- the component, through the ecs's hooks ---------------------------------------------- */

static void body_add(wgf_actor_t actor)
{
    body_t b;
    wgf_ecs_priv_record_t *record = wgf_ecs_priv_record_make(actor);
    if (record == NULL) return;
    memset(&b, 0, sizeof(b));
    b.id = b2_nullBodyId;
    b.type = WGF_BODY2D_TYPE_DYNAMIC;
    b.shape = WGF_BODY2D_SHAPE_BOX;
    b.size[0] = b.size[1] = 1.0f;
    b.friction = 0.6f;
    b.gravity_scale = 1.0f;
    b.layer = 1;
    b.mask = 0x7FFF;
    b.step = 0.3f * units_per_meter();
    b.max_slope = 0.8726646f; /* 50 degrees */
    b.dirty = true;
    wgf_ecs_priv_store_set(record->id, physics.body_id, &b);
}

static void body_remove(wgf_actor_t actor)
{
    body_t *b = body_of(actor);
    if (b == NULL) return;
    unmake_body(actor, b);
    forget_points(b);
}

/* A scene file line's value as numbers, a comma-separated list of up to `most`: how many, -1 for
 * text that isn't one. */
static int numbers_of(const char *text, float *n, int most)
{
    int count = 0;
    for (;;) {
        char *end;
        double v;
        if (count == most) return -1;
        v = wgf_core_priv_parse_double(text, &end);
        if (end == text || !isfinite(v)) return -1;
        n[count++] = (float)v;
        if (*end == '\0') return count;
        if (*end != ',') return -1;
        text = end + 1;
    }
}

static const char *const type_words[] = {"static", "dynamic", "kinematic", "sensor", "character"};
static const char *const shape_words[] = {"box", "circle", "capsule", "polygon", "segment", "chain", "loop"};

static int word_of(const char *text, const char *const *words, int count)
{
    int i;
    for (i = 0; i < count; i++) {
        if (strcmp(text, words[i]) == 0) return i;
    }
    return -1;
}

/* The keys a body2d line accepts, with how many numbers each (0 a word; -1 a list of points;
 * -2 true or false). */
typedef struct line_key_t {
    const char *key;
    int count;
} line_key_t;

static const line_key_t body_keys[] = {
    {"type", 0},     {"shape", 0},  {"size", 2},          {"radius", 1},         {"height", 1},
    {"points", -1},  {"offset", 2}, {"mass", 1},          {"friction", 1},       {"bounce", 1},
    {"damping", 2},  {"collision_layer", 1},  {"collision_mask", 1},  {"gravity_scale", 1},  {"fixed_rotation", -2},
    {"bullet", -2},  {"velocity", 2}, {"spin", 1},           {"rolling_resistance", 1}, {"step_height", 1},
    {"max_slope", 1}};

/* A scene file's body2d line's setting. */
static void body_set(wgf_actor_t actor, const char *key, const char *text)
{
    body_t *b = body_of(actor);
    const int key_count = (int)(sizeof(body_keys) / sizeof(body_keys[0]));
    float n[8];
    int i, count = 0, w;
    if (b == NULL) return;
    for (i = 0; i < key_count && strcmp(body_keys[i].key, key) != 0; i++) {
    }
    if (i == key_count) {
        wgf_log_warn("wgf_physics2d: a body2d line doesn't have a key \"%s\"", key);
        return;
    }
    if (body_keys[i].count == -1) {
        float *points = (float *)malloc(sizeof(float) * 2 * WGF_BODY2D_POINTS_MAX);
        count = points != NULL ? numbers_of(text, points, 2 * WGF_BODY2D_POINTS_MAX) : -1;
        if (count < 0 || !wgf_body2d_set_points(actor, points, count)) {
            wgf_log_warn("wgf_physics2d: a body2d line's points are an even list of 4 to %d numbers (\"%s\")",
                         2 * WGF_BODY2D_POINTS_MAX, text);
        }
        free(points);
        return;
    }
    if (body_keys[i].count == -2) {
        if (strcmp(text, "true") != 0 && strcmp(text, "false") != 0) {
            wgf_log_warn("wgf_physics2d: a body2d line's %s is true or false (\"%s\")", key, text);
        } else if (strcmp(key, "fixed_rotation") == 0) {
            wgf_body2d_set_fixed_rotation(actor, text[0] == 't');
        } else {
            wgf_body2d_set_bullet(actor, text[0] == 't');
        }
        return;
    }
    if (body_keys[i].count > 0) {
        count = numbers_of(text, n, 8);
        if (count != body_keys[i].count) {
            wgf_log_warn("wgf_physics2d: a body2d line's %s accepts %d number(s) (\"%s\")", key, body_keys[i].count,
                         text);
            return;
        }
    }
    if (strcmp(key, "type") == 0) {
        if ((w = word_of(text, type_words, 5)) >= 0) {
            wgf_body2d_set_type(actor, (wgf_body2d_type_t)w);
        } else {
            wgf_log_warn("wgf_physics2d: a body's type is static, dynamic, kinematic, sensor, or character (\"%s\")",
                         text);
        }
    } else if (strcmp(key, "shape") == 0) {
        if ((w = word_of(text, shape_words, 7)) >= 0) {
            b->shape = w;
            b->shape_set = true;
            b->dirty = true;
        } else {
            wgf_log_warn("wgf_physics2d: a body's shape is box, circle, capsule, polygon, segment, chain, or loop "
                         "(\"%s\")", text);
        }
    } else if (strcmp(key, "size") == 0) {
        wgf_body2d_set_shape(actor, (wgf_body2d_shape_t)b->shape, n[0], n[1]);
    } else if (strcmp(key, "radius") == 0) {
        wgf_body2d_set_shape(actor, (wgf_body2d_shape_t)b->shape, n[0], b->size[1]);
    } else if (strcmp(key, "height") == 0) {
        wgf_body2d_set_shape(actor, (wgf_body2d_shape_t)b->shape, b->size[0], n[0]);
    } else if (strcmp(key, "offset") == 0) wgf_body2d_set_offset(actor, n[0], n[1]);
    else if (strcmp(key, "mass") == 0) wgf_body2d_set_mass(actor, n[0]);
    else if (strcmp(key, "friction") == 0) wgf_body2d_set_friction(actor, n[0]);
    else if (strcmp(key, "bounce") == 0) wgf_body2d_set_bounce(actor, n[0]);
    else if (strcmp(key, "damping") == 0) wgf_body2d_set_damping(actor, n[0], n[1]);
    else if (strcmp(key, "collision_layer") == 0) wgf_body2d_set_collision_layer(actor, (int)n[0]);
    else if (strcmp(key, "collision_mask") == 0) wgf_body2d_set_collision_mask(actor, (int)n[0]);
    else if (strcmp(key, "gravity_scale") == 0) wgf_body2d_set_gravity_scale(actor, n[0]);
    else if (strcmp(key, "velocity") == 0) wgf_body2d_set_velocity(actor, n[0], n[1]);
    else if (strcmp(key, "spin") == 0) wgf_body2d_set_spin(actor, n[0]);
    else if (strcmp(key, "rolling_resistance") == 0) wgf_body2d_set_rolling_resistance(actor, n[0]);
    else if (strcmp(key, "step_height") == 0) {
        if (!wgf_body2d_set_step_height(actor, n[0])) wgf_log_warn("wgf_physics2d: a step height is 0 or more");
    } else if (strcmp(key, "max_slope") == 0) {
        if (!wgf_body2d_set_max_slope(actor, n[0])) wgf_log_warn("wgf_physics2d: a max slope is 0 to 1.5708 radians");
    }
}

static void put(char *out, size_t size, const char *format, ...)
{
    va_list args;
    const size_t used = strlen(out);
    if (used >= size) return;
    va_start(args, format);
    wgf_core_priv_vformat(out + used, size - used, format, args);
    va_end(args);
}

static void body_describe(wgf_actor_t actor, char *out, size_t size)
{
    const body_t *b = body_of(actor);
    int i;
    if (b == NULL) return;
    put(out, size, " type=%s shape=%s", type_words[b->type], shape_words[b->shape]);
    if (b->shape == WGF_BODY2D_SHAPE_BOX) put(out, size, " size=%.9g,%.9g", b->size[0], b->size[1]);
    if (b->shape == WGF_BODY2D_SHAPE_CIRCLE || b->shape == WGF_BODY2D_SHAPE_CAPSULE)
        put(out, size, " radius=%.9g", b->size[0]);
    if (b->shape == WGF_BODY2D_SHAPE_CAPSULE) put(out, size, " height=%.9g", b->size[1]);
    if (b->point_count > 0) {
        put(out, size, " points=");
        for (i = 0; i < b->point_count; i++) put(out, size, i > 0 ? ",%.9g" : "%.9g", points_of(b)[i]);
    }
    if (b->offset[0] != 0.0f || b->offset[1] != 0.0f) put(out, size, " offset=%.9g,%.9g", b->offset[0], b->offset[1]);
    put(out, size, " mass=%.9g friction=%.9g bounce=%.9g damping=%.9g,%.9g collision_layer=%d collision_mask=%d",
        b->mass, b->friction, b->bounce, b->damping[0], b->damping[1], b->layer, b->mask);
    if (b->rolling != 0.0f) put(out, size, " rolling_resistance=%.9g", b->rolling);
    if (b->gravity_scale != 1.0f) put(out, size, " gravity_scale=%.9g", b->gravity_scale);
    if (b->fixed_rotation) put(out, size, " fixed_rotation=true");
    if (b->bullet) put(out, size, " bullet=true");
    if (b->type == WGF_BODY2D_TYPE_CHARACTER) put(out, size, " step_height=%.9g max_slope=%.9g", b->step, b->max_slope);
}

/* the component's hooks, its store id filled as physics starts */
static wgf_ecs_priv_part_component_t body_hooks = {0, body_add, body_remove, body_set, body_describe};

/* ---- the tick ---------------------------------------------------------------------------- */

/* Contacts and the sensors' overlaps, as the step left them: each pair counted (touch), a
 * shape since destroyed passed over (its pairs ended as it went), and a sensor's static or
 * sensor visitors left out, as a 3D sensor's are. */
static void take_events(void)
{
    const b2ContactEvents contacts = b2World_GetContactEvents(physics.world);
    const b2SensorEvents sensors = b2World_GetSensorEvents(physics.world);
    int i;
    for (i = 0; i < contacts.beginCount; i++) {
        const b2ContactBeginTouchEvent *e = &contacts.beginEvents[i];
        if (b2Shape_IsValid(e->shapeIdA) && b2Shape_IsValid(e->shapeIdB)) {
            touch(false, wgf_physics2d_priv_actor_of(e->shapeIdA), wgf_physics2d_priv_actor_of(e->shapeIdB), true);
        }
    }
    for (i = 0; i < contacts.endCount; i++) {
        const b2ContactEndTouchEvent *e = &contacts.endEvents[i];
        if (b2Shape_IsValid(e->shapeIdA) && b2Shape_IsValid(e->shapeIdB)) {
            touch(false, wgf_physics2d_priv_actor_of(e->shapeIdA), wgf_physics2d_priv_actor_of(e->shapeIdB), false);
        }
    }
    for (i = 0; i < sensors.beginCount; i++) {
        const b2SensorBeginTouchEvent *e = &sensors.beginEvents[i];
        if (b2Shape_IsValid(e->sensorShapeId) && b2Shape_IsValid(e->visitorShapeId) &&
            !b2Shape_IsSensor(e->visitorShapeId) &&
            b2Body_GetType(b2Shape_GetBody(e->visitorShapeId)) != b2_staticBody) {
            touch(true, wgf_physics2d_priv_actor_of(e->sensorShapeId), wgf_physics2d_priv_actor_of(e->visitorShapeId),
                  true);
        }
    }
    for (i = 0; i < sensors.endCount; i++) {
        const b2SensorEndTouchEvent *e = &sensors.endEvents[i];
        if (b2Shape_IsValid(e->sensorShapeId) && b2Shape_IsValid(e->visitorShapeId)) {
            touch(true, wgf_physics2d_priv_actor_of(e->sensorShapeId), wgf_physics2d_priv_actor_of(e->visitorShapeId),
                  false);
        }
    }
}

/* ---- characters --------------------------------------------------------------------------- */

/* A character is moved by Box2D's mover, as its sample's geometric mover is: the planes of what
 * its capsule touches solved for where it goes, then a cast there, a few times over. Its capsule
 * is shortened from below by its step height, and a probe below it, the capsule's lower circle
 * cast down, places it on the ground: so it climbs a step lower than that, and remains on the
 * floor going down one. Its own body is kinematic, placed where it goes, for sensors and queries
 * to find; it pushes dynamic bodies with impulses, as the sample does. */

#define MOVER_PLANES 8
#define MOVER_ITERATIONS 5

typedef struct mover_t {
    b2BodyId self;
    b2Vec2 origin;
    b2CollisionPlane planes[MOVER_PLANES];
    b2ShapeId shapes[MOVER_PLANES];
    b2Vec2 points[MOVER_PLANES]; /* on the shape, in the world */
    int count;
} mover_t;

static bool gather_plane(b2ShapeId shape, const b2PlaneResult *result, void *context)
{
    mover_t *m = (mover_t *)context;
    if (B2_ID_EQUALS(b2Shape_GetBody(shape), m->self) || m->count == MOVER_PLANES) return true;
    m->planes[m->count].plane = result->plane;
    m->planes[m->count].pushLimit = FLT_MAX;
    m->planes[m->count].push = 0.0f;
    m->planes[m->count].clipVelocity = true;
    m->shapes[m->count] = shape;
    m->points[m->count] = vec(m->origin.x + result->point.x, m->origin.y + result->point.y);
    m->count++;
    return true;
}

static void collide(mover_t *m, b2Vec2 position, const b2Capsule *capsule, b2QueryFilter filter)
{
    m->origin = position;
    m->count = 0;
    b2World_CollideMover(physics.world, position, capsule, filter, gather_plane, m);
}

/* The mover's capsule, relative to its body: shortened from below by its step, which it
 * returns. A step longer than the segment shrinks the capsule to a circle at its top, down to
 * half its radius, and the step to what that leaves. */
static float mover_capsule(const body_t *b, b2Capsule *c)
{
    const float least = 0.02f * units_per_meter();
    float r, half, step, smallest;
    character_size(b, &r, &half);
    smallest = 0.5f * r > least ? 0.5f * r : least;
    step = b->step < 2.0f * (half + r - smallest) ? b->step : 2.0f * (half + r - smallest);
    if (step < 0.0f) step = 0.0f;
    if (step <= 2.0f * half) {
        c->center1 = vec(b->offset[0], b->offset[1] - half);
        c->center2 = vec(b->offset[0], b->offset[1] + half - step);
        c->radius = r;
    } else { /* its top where the body's is */
        c->radius = half + r - 0.5f * step;
        c->center1 = vec(b->offset[0], b->offset[1] - half - r + c->radius);
        c->center2 = vec(c->center1.x, c->center1.y + 0.001f * units_per_meter());
    }
    return step;
}

typedef struct probe_t {
    b2BodyId self;
    b2ShapeId shape;
    b2Vec2 point, normal;
    float fraction;
    bool hit;
} probe_t;

static float probe_hit(b2ShapeId shape, b2Vec2 point, b2Vec2 normal, float fraction, void *context)
{
    probe_t *p = (probe_t *)context;
    if (B2_ID_EQUALS(b2Shape_GetBody(shape), p->self) || fraction <= 0.0f) return -1.0f; /* itself, or overlapped */
    p->shape = shape;
    p->point = point;
    p->normal = normal;
    p->fraction = fraction;
    p->hit = true;
    return fraction;
}

static float character_mass(const body_t *b)
{
    const float upm = units_per_meter();
    float r, half;
    if (b->mass > 0.0f) return b->mass;
    character_size(b, &r, &half);
    return (3.14159265f * r * r + 4.0f * r * half) / (upm * upm);
}

/* Each actor the character touches: its contacts begun and ended against what it touched. */
static bool pair_is(wgf_actor_t a, wgf_actor_t b)
{
    int i;
    if (physics.pair_capacity == 0) return false;
    if (a > b) {
        const wgf_actor_t t = a;
        a = b;
        b = t;
    }
    i = pair_slot(a, b, false);
    return physics.pairs[i].count > 0;
}

static void character_touches(wgf_actor_t actor, body_t *b, const wgf_actor_t *now, int count)
{
    int i, j;
    for (i = 0; i < b->touching_count; i++) {
        for (j = 0; j < count && now[j] != b->touching[i]; j++) {
        }
        if (j == count && pair_is(actor, b->touching[i])) touch(false, actor, b->touching[i], false);
    }
    for (i = 0; i < count; i++) {
        if (!pair_is(actor, now[i])) touch(false, actor, now[i], true);
    }
    memcpy(b->touching, now, sizeof(wgf_actor_t) * (size_t)count);
    b->touching_count = count;
}

/* The dynamic bodies it moves into pushed out of its way: each plane's normal constraint solved
 * with the character's mass infinite, so the impulse is all the body's (the sample's). */
static void push_bodies(const mover_t *m, b2Vec2 v)
{
    int i;
    for (i = 0; i < m->count; i++) {
        const b2BodyId body = b2Shape_GetBody(m->shapes[i]);
        const b2Vec2 n = vec(-m->planes[i].plane.normal.x, -m->planes[i].plane.normal.y); /* into the body */
        b2Vec2 center, r, vb;
        float mass, inertia, inv_mass, inv_inertia, rn, k, vn;
        if (b2Body_GetType(body) != b2_dynamicBody) continue;
        mass = b2Body_GetMass(body);
        inertia = b2Body_GetRotationalInertia(body);
        inv_mass = mass > 0.0f ? 1.0f / mass : 0.0f;
        inv_inertia = inertia > 0.0f && !b2Body_GetMotionLocks(body).angularZ ? 1.0f / inertia : 0.0f;
        center = b2Body_GetWorldCenter(body);
        r = vec(m->points[i].x - center.x, m->points[i].y - center.y);
        rn = r.x * n.y - r.y * n.x;
        k = inv_mass + inv_inertia * rn * rn;
        vb = b2Body_GetWorldPointVelocity(body, m->points[i]);
        vn = (vb.x - v.x) * n.x + (vb.y - v.y) * n.y;
        if (k > 0.0f && vn < 0.0f) {
            const float impulse = -vn / k;
            b2Body_ApplyLinearImpulse(body, vec(impulse * n.x, impulse * n.y), m->points[i], true);
        }
    }
}

/* A character's tick, before the world's step: placed where its actor was moved to, if it was;
 * moved by its velocity (falling while it isn't standing, carried by what it stands on); placed
 * on the ground it finds below; its up part 0 on the ground and stopped by a ceiling; the bodies
 * it moves into pushed, and its weight on what it stands on; its contacts taken; its body and
 * its actor set where it went, the actor's turn preserved. */
static void step_character(wgf_actor_t actor, body_t *b, float dt)
{
    const float upm = units_per_meter();
    const float margin = 0.02f * upm, tolerance = 0.01f * upm;
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
    const b2QueryFilter filter = {WGF_PHYSICS2D_PRIV_MOVER, (uint64_t)(uint32_t)b->mask};
    const float gravity = physics.gravity[1] * b->gravity_scale;
    const bool was_grounded = b->grounded;
    b2Capsule capsule, whole;
    b2Vec2 position, v, target;
    mover_t m;
    probe_t probe;
    wgf_actor_t now[TOUCHES];
    float step, r, half, reach, rest, p[2], angle;
    int i, count = 0;
    if (actor_ptr == NULL) return;
    if (!same_place(b, actor_ptr)) { /* the game moved it: there */
        b2Body_SetTransform(b->id, transform_of(actor).p, b2Rot_identity);
        b->grounded = false;
    }
    position = b2Body_GetPosition(b->id);
    step = mover_capsule(b, &capsule);
    m.self = b->id;

    /* its velocity: its own; falling unless it stands */
    if (b->grounded && b->velocity[1] > 0.0f) b->velocity[1] = 0.0f;
    if (!b->grounded) b->velocity[1] += gravity * dt;
    v = vec(b->velocity[0], b->velocity[1]);

    /* moved: planes solved, then cast, carried by the ground it stood on */
    target = vec(position.x + (v.x + (b->grounded ? b->ground_velocity[0] : 0.0f)) * dt,
                 position.y + (v.y + (b->grounded ? b->ground_velocity[1] : 0.0f)) * dt);
    for (i = 0; i < MOVER_ITERATIONS; i++) {
        b2PlaneSolverResult solved;
        float fraction;
        collide(&m, position, &capsule, filter);
        solved = b2SolvePlanes(vec(target.x - position.x, target.y - position.y), m.planes, m.count);
        fraction = b2World_CastMover(physics.world, position, &capsule, solved.delta, filter);
        position = vec(position.x + fraction * solved.delta.x, position.y + fraction * solved.delta.y);
        if (fraction * fraction * (solved.delta.x * solved.delta.x + solved.delta.y * solved.delta.y) <
            tolerance * tolerance) {
            break;
        }
    }

    /* the ground: the capsule's lower circle cast down from a little above it, far enough to find
       the ground at its feet, and further while it stood (to remain on the floor going down) */
    b->grounded = false;
    rest = step + margin;
    reach = rest + margin + (was_grounded ? (step > 0.1f * upm ? step : 0.1f * upm) : 0.0f);
    memset(&probe, 0, sizeof(probe));
    probe.self = b->id;
    if (v.y >= 0.0f) { /* rising, it doesn't land */
        const b2Vec2 lower = vec(capsule.center2.x, capsule.center2.y - margin);
        const b2ShapeProxy circle = b2MakeProxy(&lower, 1, capsule.radius);
        b2World_CastShape(physics.world, position, &circle, vec(0.0f, reach), filter, probe_hit, &probe);
    }
    if (probe.hit && -probe.normal.y < cosf(b->max_slope) - 1e-6f && -probe.normal.y > 0.25f) {
        /* a corner's normal is between its faces: the face under it, from a ray just inside it
           (not one the circle only grazes from the side, as beside a wall) */
        probe_t face;
        const b2Vec2 from = vec(probe.point.x - probe.normal.x * tolerance, probe.point.y - margin);
        memset(&face, 0, sizeof(face));
        face.self = b->id;
        b2World_CastRay(physics.world, from, vec(0.0f, 2.0f * margin), filter, probe_hit, &face);
        if (face.hit && B2_ID_EQUALS(face.shape, probe.shape)) probe.normal = face.normal;
    }
    if (probe.hit && -probe.normal.y >= cosf(b->max_slope) - 1e-6f) {
        const float move = probe.fraction * reach - rest; /* down, or up a step */
        const b2BodyId ground = b2Shape_GetBody(probe.shape);
        if (move > 0.0f) {
            position.y += move;
        } else if (move < 0.0f) {
            position.y += move * b2World_CastMover(physics.world, position, &capsule, vec(0.0f, move), filter);
        }
        b->grounded = true;
        b->ground[0] = probe.normal.x;
        b->ground[1] = probe.normal.y;
        b->velocity[1] = 0.0f;
        if (b2Body_GetType(ground) != b2_staticBody) {
            const b2Vec2 gv = b2Body_GetWorldPointVelocity(ground, probe.point);
            b->ground_velocity[0] = gv.x;
            b->ground_velocity[1] = gv.y;
        } else {
            b->ground_velocity[0] = b->ground_velocity[1] = 0.0f;
        }
        if (b2Body_GetType(ground) == b2_dynamicBody) { /* its weight on what it stands on */
            b2Body_ApplyForce(ground, vec(0.0f, character_mass(b) * gravity), probe.point, true);
        }
        now[count++] = wgf_physics2d_priv_actor_of(probe.shape);
    } else {
        b->ground[0] = b->ground[1] = 0.0f;
        if (probe.hit && probe.fraction * reach < rest) {
            /* its feet in a slope too steep to stand on: out along its normal, so it slides */
            const float out = (rest - probe.fraction * reach) * -probe.normal.y;
            const b2Vec2 delta = vec(probe.normal.x * out, probe.normal.y * out);
            const float fraction = b2World_CastMover(physics.world, position, &capsule, delta, filter);
            position = vec(position.x + fraction * delta.x, position.y + fraction * delta.y);
        }
    }

    /* what its whole capsule touches, a little wider: its contacts, the bodies it pushes, and a
       ceiling (or a slope) that stops its up part */
    character_size(b, &r, &half);
    whole.center1 = vec(b->offset[0], b->offset[1] - half);
    whole.center2 = vec(b->offset[0], b->offset[1] + half);
    whole.radius = r + margin;
    collide(&m, position, &whole, filter);
    push_bodies(&m, v);
    for (i = 0; i < m.count; i++) {
        const wgf_actor_t other = wgf_physics2d_priv_actor_of(m.shapes[i]);
        const b2Vec2 n = m.planes[i].plane.normal; /* toward the character */
        const float into = b->velocity[1] * n.y; /* its up part, its walk as set */
        int j;
        if (!b->grounded && into < 0.0f && n.y > 0.0f) b->velocity[1] -= into * n.y; /* a ceiling */
        for (j = 0; j < count && now[j] != other; j++) {
        }
        if (j == count && count < TOUCHES) now[count++] = other;
    }
    character_touches(actor, b, now, count);

    b2Body_SetTransform(b->id, position, b2Rot_identity);
    world_pose(actor, p, &angle);
    p[0] = position.x;
    p[1] = position.y;
    put_actor(actor, p, angle);
    note_place(b, actor);
}

/* The bodies joined to `body` woken, as it is about to go: Box2D wakes only those that touch it. */
static void wake_joined(b2BodyId body)
{
    b2JointId some[16];
    const int count = b2Body_GetJointCount(body);
    b2JointId *all = count <= 16 ? some : (b2JointId *)malloc(sizeof(b2JointId) * (size_t)count);
    int i, n;
    if (all == NULL) return;
    n = b2Body_GetJoints(body, all, count);
    for (i = 0; i < n; i++) {
        const b2BodyId a = b2Joint_GetBodyA(all[i]), b = b2Joint_GetBodyB(all[i]);
        b2Body_SetAwake(B2_ID_EQUALS(a, body) ? b : a, true);
    }
    if (all != some) free(all);
}

/* A body stopped with its actor, or running again. A disabled one is out of the world: it isn't
 * met, found, or stepped. A paused one stays where it is, solid: a dynamic body's mass is 0, which
 * nothing moves, so its contacts and joints stay. Its velocity is retained, with what is set or
 * pushed meanwhile, for when it runs again. A character's is its own already. */
static void hold(wgf_actor_t actor, body_t *b, wgf_gfx_priv_stop_t why)
{
    const bool dynamic = b->type == WGF_BODY2D_TYPE_DYNAMIC, moves = dynamic || driven(b);
    if (b->stopped == why) return;
    if (b->stopped == WGF_GFX_PRIV_STOP_NONE && moves && !b->dirty) {
        const b2Vec2 v = dynamic ? b2Body_GetLinearVelocity(b->id) : vec(b->drive[0], b->drive[1]);
        b->velocity[0] = v.x;
        b->velocity[1] = v.y;
        b->spin = dynamic ? b2Body_GetAngularVelocity(b->id) : b->drive_spin;
        b->moving_set = true;
    }
    if (b->stopped == WGF_GFX_PRIV_STOP_DISABLED) { /* back, where its actor is now */
        const b2Transform t = transform_of(actor);
        b2Body_SetTransform(b->id, t.p, b->type == WGF_BODY2D_TYPE_CHARACTER ? b2Rot_identity : t.q);
        b2Body_Enable(b->id);
        note_place(b, actor);
    } else if (b->stopped == WGF_GFX_PRIV_STOP_PAUSED && dynamic) {
        b2Body_SetMassData(b->id, b->mass_data);
    }
    b->stopped = why;
    if (why == WGF_GFX_PRIV_STOP_DISABLED) {
        if (b->type == WGF_BODY2D_TYPE_CHARACTER) {
            const wgf_actor_t none[1] = {0};
            character_touches(actor, b, none, 0);
        }
        b->grounded = false;
        wake_joined(b->id);
        b2Body_Disable(b->id); /* its contacts ended, and what rested on it woken */
        return;
    }
    if (!moves) return;
    if (why == WGF_GFX_PRIV_STOP_PAUSED) {
        if (dynamic) {
            b2MassData none;
            b->mass_data = b2Body_GetMassData(b->id);
            none = b->mass_data;
            none.mass = none.rotationalInertia = 0.0f;
            b2Body_SetMassData(b->id, none);
        }
        b2Body_SetLinearVelocity(b->id, b2Vec2_zero);
        b2Body_SetAngularVelocity(b->id, 0.0f);
        return;
    }
    if (b->dirty) return; /* created again, with them */
    b2Body_SetAwake(b->id, true);
    b2Body_SetLinearVelocity(b->id, vec(b->velocity[0], b->velocity[1]));
    b2Body_SetAngularVelocity(b->id, b->spin);
    if (b->impulse_set) b2Body_ApplyLinearImpulseToCenter(b->id, vec(b->impulse[0], b->impulse[1]), true);
    b->drive[0] = b->velocity[0];
    b->drive[1] = b->velocity[1];
    b->drive_spin = b->spin;
    b->moving_set = b->impulse_set = false;
    b->impulse[0] = b->impulse[1] = 0.0f;
}

static void tick(float dt)
{
    void *fields[2];
    wgf_ecs_priv_id_t entity;
    if (wgf_core_priv_is_suspended()) return; /* the game paused (wgf_loop_set_suspended): the world doesn't step */
    /* the world made to match: a body created again, one the application moved placed there, a
       kinematic one (or a sensor) moved where the game placed its actor, over the step */
    wgf_ecs_priv_store_walk(physics.bodies);
    while (wgf_ecs_priv_store_next(physics.bodies, fields, &entity)) {
        body_t *b = (body_t *)fields[0];
        const wgf_actor_t actor = ((const wgf_ecs_priv_ref_t *)fields[1])->actor;
        const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
        const wgf_gfx_priv_stop_t why = wgf_gfx_priv_actor_get_stop_in_tree(actor);
        if (actor_ptr == NULL) continue;
        if (why == WGF_GFX_PRIV_STOP_DISABLED) { /* created, or created again, once it is enabled */
            if (B2_IS_NON_NULL(b->id)) hold(actor, b, why);
            continue;
        }
        if (!made(b)) {
            make_body(actor, b);
            hold(actor, b, why);
            continue;
        }
        hold(actor, b, why);
        if (why == WGF_GFX_PRIV_STOP_PAUSED) { /* it stays, but for where the game places it */
            if (!same_place(b, actor_ptr)) {
                const b2Transform t = transform_of(actor);
                b2Body_SetTransform(b->id, t.p, b->type == WGF_BODY2D_TYPE_CHARACTER ? b2Rot_identity : t.q);
                note_place(b, actor);
            }
            continue;
        }
        if (b->type == WGF_BODY2D_TYPE_CHARACTER) continue; /* below, once every body is in place */
        if (driven(b)) { /* by its velocity, or to where the game placed its actor, over the tick */
            if (!same_place(b, actor_ptr)) {
                b->target = transform_of(actor);
                b2Body_SetTargetTransform(b->id, b->target, dt, true);
                note_place(b, actor);
                b->targeted = true;
            }
        } else if (!same_place(b, actor_ptr)) {
            const b2Transform t = transform_of(actor);
            b2Body_SetTransform(b->id, t.p, t.q);
            b2Body_SetAwake(b->id, true);
            note_place(b, actor);
        }
    }

    wgf_ecs_priv_store_walk(physics.bodies);
    while (wgf_ecs_priv_store_next(physics.bodies, fields, &entity)) {
        body_t *b = (body_t *)fields[0];
        if (b->type == WGF_BODY2D_TYPE_CHARACTER && running(b)) {
            step_character(((const wgf_ecs_priv_ref_t *)fields[1])->actor, b, dt);
        }
    }

    wgf_physics2d_priv_joints_before_step(); /* each created where it changed, its bodies now made */

    b2World_Step(physics.world, dt, SUBSTEPS);

    /* the actors set where the world placed them */
    wgf_ecs_priv_store_walk(physics.bodies);
    while (wgf_ecs_priv_store_next(physics.bodies, fields, &entity)) {
        body_t *b = (body_t *)fields[0];
        const wgf_actor_t actor = ((const wgf_ecs_priv_ref_t *)fields[1])->actor;
        b2Transform t;
        float p[2];
        if (!running(b)) continue;
        if (driven(b)) {
            const bool moved = b->targeted || b->drive[0] != 0.0f || b->drive[1] != 0.0f || b->drive_spin != 0.0f;
            if (b->targeted) { /* there, and the game's velocity again, for the ticks after */
                const b2Transform at = b2Body_GetTransform(b->id);
                if (at.p.x != b->target.p.x || at.p.y != b->target.p.y || at.q.c != b->target.q.c ||
                    at.q.s != b->target.q.s) {
                    b2Body_SetTransform(b->id, b->target.p, b->target.q);
                }
                b2Body_SetLinearVelocity(b->id, vec(b->drive[0], b->drive[1]));
                b2Body_SetAngularVelocity(b->id, b->drive_spin);
                b->targeted = false;
            }
            if (!moved) continue;
        } else if (b->type != WGF_BODY2D_TYPE_DYNAMIC || !b2Body_IsAwake(b->id)) {
            continue;
        }
        t = b2Body_GetTransform(b->id);
        p[0] = t.p.x;
        p[1] = t.p.y;
        put_actor(actor, p, b2Rot_GetAngle(t.q));
        note_place(b, actor);
    }
    take_events();
    wgf_physics2d_priv_joints_after_step(); /* the joints broken */
}

/* Physics stopped, after the ecs (whose store has gone): the world, and what physics2d allocated. */
static void stop(void)
{
    int i;
    if (!physics.started) return;
    for (i = 0; i < physics.point_set_capacity; i++) free(physics.point_sets[i]);
    free(physics.point_sets);
    wgf_physics2d_priv_joints_stop();
    wgf_ecs_priv_set_part_component(WGF_COMPONENT_BODY2D, NULL);
    wgf_ecs_priv_store_query_free(physics.bodies);
    b2DestroyWorld(physics.world);
    free(physics.pairs);
    memset(&physics, 0, sizeof(physics));
}

static wgf_core_priv_part_t part = {.name = "physics2d",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_PHYSICS2D,
                                    .timed = WGF_CORE_PRIV_TIMED_PHYSICS,
                                    .tick = tick,
                                    .stop = stop};

/* Physics started: the ecs's world, Box2D's (its units first), the component's hooks, the part. */
static bool start(void)
{
    wgf_ecs_priv_id_t terms[2];
    b2WorldDef wd;
    const float units = units_per_meter();
    if (physics.started) return true;
    if (!enabled) {
        static bool logged;
        if (!logged) wgf_log_error("wgf_physics2d: physics isn't enabled (wgf_app_enable_physics2d)");
        logged = true;
        return false;
    }
    if (!wgf_ecs_priv_start()) return false;
    b2SetLengthUnitsPerMeter(units);
    wd = b2DefaultWorldDef();
    if (!physics.gravity_set) {
        physics.gravity[0] = 0.0f;
        physics.gravity[1] = GRAVITY_METERS * units;
    }
    wd.gravity = vec(physics.gravity[0], physics.gravity[1]);
    physics.world = b2CreateWorld(&wd);
    if (!b2World_IsValid(physics.world)) {
        wgf_log_error("wgf_physics2d: couldn't start");
        return false;
    }
    b2World_SetCustomFilterCallback(physics.world, either_mask, NULL);
    physics.started = true;
    physics.body_id = wgf_ecs_priv_store_component(sizeof(body_t), _Alignof(body_t));
    terms[0] = physics.body_id;
    terms[1] = wgf_ecs_priv_ids()->ref;
    physics.bodies = wgf_ecs_priv_store_query(terms, 2);
    body_hooks.id = physics.body_id;
    wgf_ecs_priv_set_part_component(WGF_COMPONENT_BODY2D, &body_hooks);
    wgf_physics2d_priv_joints_start();
    wgf_core_priv_part_install(&part);
    return true;
}

bool wgf_physics2d_priv_start(void)
{
    return start();
}

void wgf_physics2d_priv_enable(void)
{
    enabled = true;
    wgf_ecs_priv_set_part_start(WGF_COMPONENT_BODY2D, start); /* a body's or a joint's add starts physics */
    wgf_ecs_priv_set_part_start(WGF_COMPONENT_JOINT2D, start);
}

b2WorldId wgf_physics2d_priv_world(void)
{
    return physics.world;
}

/* ---- the world's calls ------------------------------------------------------------------- */

bool wgf_physics2d_set_units_per_meter(float units)
{
    if (physics.started || !(units > 0.0f) || !isfinite(units)) return false;
    if (!enabled) return start(); /* refused, and reported */
    physics.units = units;
    return true;
}

float wgf_physics2d_get_units_per_meter(void)
{
    return units_per_meter();
}

bool wgf_physics2d_set_gravity(float x, float y)
{
    if (!isfinite(x) || !isfinite(y)) return false;
    if (!enabled) return start(); /* refused, and reported */
    physics.gravity[0] = x;
    physics.gravity[1] = y;
    physics.gravity_set = true;
    if (!start()) return false;
    b2World_SetGravity(physics.world, vec(x, y));
    return true;
}

wgf_vec2_t wgf_physics2d_get_gravity(void)
{
    if (physics.started || physics.gravity_set) return wgf_vec2_make(physics.gravity[0], physics.gravity[1]);
    return wgf_vec2_make(0.0f, GRAVITY_METERS * units_per_meter());
}

/* ---- the body's calls ---------------------------------------------------------------------- */

bool wgf_body2d_set_type(wgf_actor_t actor, wgf_body2d_type_t type)
{
    body_t *b;
    if ((int)type < WGF_BODY2D_TYPE_STATIC || type > WGF_BODY2D_TYPE_CHARACTER) return false;
    if ((b = changing(actor)) == NULL) return false;
    b->type = type;
    if (type == WGF_BODY2D_TYPE_CHARACTER && !b->shape_set) { /* a person's capsule, until its shape is set */
        b->shape = WGF_BODY2D_SHAPE_CAPSULE;
        b->size[0] = 0.3f * units_per_meter();
        b->size[1] = 1.8f * units_per_meter();
    }
    return true;
}

wgf_body2d_type_t wgf_body2d_get_type(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? (wgf_body2d_type_t)b->type : WGF_BODY2D_TYPE_STATIC;
}

/* The least size, a thousandth of a meter. */
static float least_size(float value)
{
    const float least = 0.001f * units_per_meter();
    return value > least ? value : least;
}

bool wgf_body2d_set_shape(wgf_actor_t actor, wgf_body2d_shape_t shape, float x, float y)
{
    body_t *b;
    if ((int)shape < WGF_BODY2D_SHAPE_BOX || shape > WGF_BODY2D_SHAPE_LOOP || !isfinite(x) || !isfinite(y)) {
        return false;
    }
    if ((b = changing(actor)) == NULL) return false;
    b->shape = shape;
    b->size[0] = least_size(x);
    b->size[1] = least_size(y);
    b->shape_set = true;
    return true;
}

wgf_body2d_shape_t wgf_body2d_get_shape(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? (wgf_body2d_shape_t)b->shape : WGF_BODY2D_SHAPE_BOX;
}

wgf_vec2_t wgf_body2d_get_size(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? wgf_vec2_make(b->size[0], b->size[1]) : wgf_vec2_make(0.0f, 0.0f);
}

bool wgf_body2d_set_points(wgf_actor_t actor, const float *points, int count)
{
    float *copy;
    int i;
    if (points == NULL || count < 4 || count % 2 != 0 || count > 2 * WGF_BODY2D_POINTS_MAX) return false;
    for (i = 0; i < count; i++) {
        if (!isfinite(points[i])) return false;
    }
    if (!start() || body_of(actor) == NULL) return false;
    copy = (float *)malloc(sizeof(float) * (size_t)count);
    if (copy == NULL) return false;
    memcpy(copy, points, sizeof(float) * (size_t)count);
    return keep_points(changing(actor), copy, count);
}

int wgf_body2d_get_points(wgf_actor_t actor, float *out, int count)
{
    const body_t *b = body_of(actor);
    if (b == NULL) return 0;
    if (out != NULL && count > 0 && b->point_count > 0) {
        memcpy(out, points_of(b), sizeof(float) * (size_t)(count < b->point_count ? count : b->point_count));
    }
    return b->point_count;
}

bool wgf_body2d_set_offset(wgf_actor_t actor, float x, float y)
{
    body_t *b;
    if (!isfinite(x) || !isfinite(y) || (b = changing(actor)) == NULL) return false;
    b->offset[0] = x;
    b->offset[1] = y;
    return true;
}

wgf_vec2_t wgf_body2d_get_offset(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? wgf_vec2_make(b->offset[0], b->offset[1]) : wgf_vec2_make(0.0f, 0.0f);
}

bool wgf_body2d_set_mass(wgf_actor_t actor, float kilograms)
{
    body_t *b;
    if (!(kilograms >= 0.0f) || !isfinite(kilograms) || (b = changing(actor)) == NULL) return false;
    b->mass = kilograms;
    return true;
}

float wgf_body2d_get_mass(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->mass : 0.0f;
}

/* A setting a created body accepts in place, its motion preserved; one not yet created accepts it
 * when it is. */
static body_t *tuning(wgf_actor_t actor)
{
    if (!start()) return NULL;
    return body_of(actor);
}

/* Each of the body's shapes given its friction, bounce, and rolling resistance (a chain created again). */
static void retune(body_t *b)
{
    b2ShapeId shapes[8];
    int n, i;
    if (!made(b)) return;
    b2Body_SetLinearDamping(b->id, b->damping[0]);
    b2Body_SetAngularDamping(b->id, b->damping[1]);
    b2Body_SetGravityScale(b->id, b->gravity_scale);
    if (b->shape == WGF_BODY2D_SHAPE_CHAIN || b->shape == WGF_BODY2D_SHAPE_LOOP) {
        b->dirty = true; /* a chain's material is its own: created again */
        return;
    }
    n = b2Body_GetShapes(b->id, shapes, 8);
    for (i = 0; i < n; i++) {
        b2SurfaceMaterial m = b2Shape_GetSurfaceMaterial(shapes[i]);
        m.friction = b->friction;
        m.restitution = b->bounce;
        m.rollingResistance = b->rolling;
        b2Shape_SetSurfaceMaterial(shapes[i], &m);
    }
}

static float at_least_0(float v)
{
    return v > 0.0f ? v : 0.0f;
}

bool wgf_body2d_set_friction(wgf_actor_t actor, float friction)
{
    body_t *b;
    if (!isfinite(friction) || (b = tuning(actor)) == NULL) return false;
    b->friction = at_least_0(friction);
    retune(b);
    return true;
}

float wgf_body2d_get_friction(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->friction : 0.0f;
}

bool wgf_body2d_set_bounce(wgf_actor_t actor, float bounce)
{
    body_t *b;
    if (!isfinite(bounce) || (b = tuning(actor)) == NULL) return false;
    b->bounce = bounce < 0.0f ? 0.0f : (bounce > 1.0f ? 1.0f : bounce);
    retune(b);
    return true;
}

float wgf_body2d_get_bounce(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->bounce : 0.0f;
}

bool wgf_body2d_set_rolling_resistance(wgf_actor_t actor, float resistance)
{
    body_t *b;
    if (!(resistance >= 0.0f) || !isfinite(resistance) || (b = tuning(actor)) == NULL) return false;
    b->rolling = resistance;
    retune(b);
    return true;
}

float wgf_body2d_get_rolling_resistance(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->rolling : 0.0f;
}

bool wgf_body2d_set_damping(wgf_actor_t actor, float linear, float angular)
{
    body_t *b;
    if (!isfinite(linear) || !isfinite(angular) || (b = tuning(actor)) == NULL) return false;
    b->damping[0] = at_least_0(linear);
    b->damping[1] = at_least_0(angular);
    retune(b);
    return true;
}

wgf_vec2_t wgf_body2d_get_damping(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? wgf_vec2_make(b->damping[0], b->damping[1]) : wgf_vec2_make(0.0f, 0.0f);
}

bool wgf_body2d_set_gravity_scale(wgf_actor_t actor, float scale)
{
    body_t *b;
    if (!isfinite(scale) || (b = tuning(actor)) == NULL) return false;
    b->gravity_scale = scale;
    retune(b);
    return true;
}

float wgf_body2d_get_gravity_scale(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->gravity_scale : 0.0f;
}

bool wgf_body2d_set_fixed_rotation(wgf_actor_t actor, bool fixed)
{
    body_t *b = changing(actor);
    if (b == NULL) return false;
    b->fixed_rotation = fixed;
    return true;
}

bool wgf_body2d_is_fixed_rotation(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL && b->fixed_rotation;
}

bool wgf_body2d_set_bullet(wgf_actor_t actor, bool bullet)
{
    body_t *b = changing(actor);
    if (b == NULL) return false;
    b->bullet = bullet;
    return true;
}

bool wgf_body2d_is_bullet(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL && b->bullet;
}

bool wgf_body2d_set_collision_layer(wgf_actor_t actor, int layer)
{
    body_t *b;
    if (layer < 1 || layer > 0x7FFF) return false;
    if ((b = changing(actor)) == NULL) return false;
    b->layer = layer;
    return true;
}

int wgf_body2d_get_collision_layer(wgf_actor_t actor)
{
    return layer_of(actor);
}

bool wgf_body2d_set_collision_mask(wgf_actor_t actor, int mask)
{
    body_t *b;
    if (mask < 0 || mask > 0x7FFF) return false;
    if ((b = changing(actor)) == NULL) return false;
    b->mask = mask;
    return true;
}

int wgf_body2d_get_collision_mask(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->mask : 0;
}

/* A velocity or spin: the world's body's while it runs, else retained for when it does. */
static bool set_moving(wgf_actor_t actor, const float *linear, const float *angular)
{
    body_t *b;
    if (!start() || (b = body_of(actor)) == NULL) return false;
    if (b->type == WGF_BODY2D_TYPE_CHARACTER) { /* its own, which its ticks move it by */
        if (linear != NULL) memcpy(b->velocity, linear, sizeof(b->velocity));
        return true;
    }
    if (b->type == WGF_BODY2D_TYPE_STATIC) return false; /* never moves */
    if (running(b)) {
        if (driven(b)) { /* its own, given back after a tick that moved it to its actor */
            if (linear != NULL) memcpy(b->drive, linear, sizeof(b->drive));
            if (angular != NULL) b->drive_spin = *angular;
            if (b->targeted) return true; /* Box2D's, until the step, the one reaching the actor */
        }
        if (linear != NULL) b2Body_SetLinearVelocity(b->id, vec(linear[0], linear[1]));
        if (angular != NULL) b2Body_SetAngularVelocity(b->id, *angular);
        return true;
    }
    if (!b->moving_set) { /* the other part as it is, 0 before it is created */
        b->velocity[0] = b->velocity[1] = b->spin = 0.0f;
    }
    if (linear != NULL) memcpy(b->velocity, linear, sizeof(b->velocity));
    if (angular != NULL) b->spin = *angular;
    b->moving_set = true;
    return true;
}

bool wgf_body2d_set_velocity(wgf_actor_t actor, float x, float y)
{
    const float v[2] = {x, y};
    if (!isfinite(x) || !isfinite(y)) return false;
    return set_moving(actor, v, NULL);
}

wgf_vec2_t wgf_body2d_get_velocity(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    if (b == NULL) return wgf_vec2_make(0.0f, 0.0f);
    if (b->type == WGF_BODY2D_TYPE_CHARACTER) return wgf_vec2_make(b->velocity[0], b->velocity[1]);
    if (running(b)) {
        const b2Vec2 v = b2Body_GetLinearVelocity(b->id);
        return wgf_vec2_make(v.x, v.y);
    }
    return b->moving_set ? wgf_vec2_make(b->velocity[0], b->velocity[1]) : wgf_vec2_make(0.0f, 0.0f);
}

bool wgf_body2d_set_spin(wgf_actor_t actor, float radians)
{
    if (!isfinite(radians)) return false;
    return set_moving(actor, NULL, &radians);
}

float wgf_body2d_get_spin(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    if (b == NULL || b->type == WGF_BODY2D_TYPE_CHARACTER) return 0.0f;
    if (running(b)) return b2Body_GetAngularVelocity(b->id);
    return b->moving_set ? b->spin : 0.0f;
}

bool wgf_body2d_add_impulse(wgf_actor_t actor, float x, float y)
{
    body_t *b;
    if (!isfinite(x) || !isfinite(y) || !start() || (b = body_of(actor)) == NULL) return false;
    if (b->type == WGF_BODY2D_TYPE_CHARACTER) { /* its velocity changed by it, for its mass */
        const float mass = character_mass(b);
        b->velocity[0] += x / mass;
        b->velocity[1] += y / mass;
        return true;
    }
    if (running(b)) {
        b2Body_ApplyLinearImpulseToCenter(b->id, vec(x, y), true);
        return true;
    }
    b->impulse[0] += x;
    b->impulse[1] += y;
    b->impulse_set = true;
    return true;
}

bool wgf_body2d_is_sleeping(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL && b->type == WGF_BODY2D_TYPE_DYNAMIC && running(b) && !b2Body_IsAwake(b->id);
}

bool wgf_body2d_is_grounded(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL && b->type == WGF_BODY2D_TYPE_CHARACTER && made(b) && b->grounded;
}

wgf_vec2_t wgf_body2d_get_ground_normal(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    if (!wgf_body2d_is_grounded(actor)) return wgf_vec2_make(0.0f, 0.0f);
    return wgf_vec2_make(b->ground[0], b->ground[1]);
}

bool wgf_body2d_set_step_height(wgf_actor_t actor, float height)
{
    body_t *b;
    if (!isfinite(height) || height < 0.0f || !start() || (b = body_of(actor)) == NULL) return false;
    b->step = height;
    return true;
}

float wgf_body2d_get_step_height(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->step : 0.0f;
}

bool wgf_body2d_set_max_slope(wgf_actor_t actor, float radians)
{
    body_t *b;
    if (!isfinite(radians) || radians < 0.0f || radians > 1.5707964f || !start() || (b = body_of(actor)) == NULL) {
        return false;
    }
    b->max_slope = radians;
    return true;
}

float wgf_body2d_get_max_slope(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->max_slope : 0.0f;
}

/* ---- the debug view ---------------------------------------------------------------------- */

/* Whether `actor` is on `layer`: the layer is its root. */
static bool on_layer(wgf_actor_t actor, wgf_actor_t layer)
{
    int depth;
    for (depth = 0; depth < 64; depth++) {
        const wgf_actor_t parent = wgf_actor_get_parent(actor);
        if (parent == 0) return actor == layer;
        actor = parent;
    }
    return false;
}

static void draw_line(wgf_actor_t layer, b2Transform t, b2Vec2 a, b2Vec2 b, wgf_color_t color)
{
    const b2Vec2 wa = b2TransformPoint(t, a), wb = b2TransformPoint(t, b);
    const wgf_vec2_t sa = wgf_layer2d_world_to_screen(layer, wa.x, wa.y);
    const wgf_vec2_t sb = wgf_layer2d_world_to_screen(layer, wb.x, wb.y);
    wgf_draw_line(sa.x, sa.y, sb.x, sb.y, 0.0f, color);
}

/* A circle of `radius` about `center`, in the body's space, as 24 lines. */
static void draw_round(wgf_actor_t layer, b2Transform t, b2Vec2 center, float radius, wgf_color_t color)
{
    int i;
    for (i = 0; i < 24; i++) {
        const wgf_vec2_t c0 = wgf_trig_cos_sin(6.2831853f * (float)i / 24.0f);
        const wgf_vec2_t c1 = wgf_trig_cos_sin(6.2831853f * (float)(i + 1) / 24.0f);
        draw_line(layer, t, vec(center.x + radius * c0.x, center.y + radius * c0.y),
                  vec(center.x + radius * c1.x, center.y + radius * c1.y), color);
    }
}

static void draw_shape(wgf_actor_t layer, b2Transform t, b2ShapeId shape, wgf_color_t c)
{
    int i;
    switch (b2Shape_GetType(shape)) {
        case b2_circleShape: {
            const b2Circle circle = b2Shape_GetCircle(shape);
            draw_round(layer, t, circle.center, circle.radius, c);
            draw_line(layer, t, circle.center, vec(circle.center.x + circle.radius, circle.center.y), c); /* its turn */
            break;
        }
        case b2_capsuleShape: {
            const b2Capsule cap = b2Shape_GetCapsule(shape);
            const b2Vec2 d = b2Normalize(b2Sub(cap.center2, cap.center1));
            const b2Vec2 side = vec(-d.y * cap.radius, d.x * cap.radius);
            draw_round(layer, t, cap.center1, cap.radius, c);
            draw_round(layer, t, cap.center2, cap.radius, c);
            draw_line(layer, t, b2Add(cap.center1, side), b2Add(cap.center2, side), c);
            draw_line(layer, t, b2Sub(cap.center1, side), b2Sub(cap.center2, side), c);
            break;
        }
        case b2_polygonShape: {
            const b2Polygon p = b2Shape_GetPolygon(shape);
            for (i = 0; i < p.count; i++) draw_line(layer, t, p.vertices[i], p.vertices[(i + 1) % p.count], c);
            break;
        }
        case b2_segmentShape: {
            const b2Segment s = b2Shape_GetSegment(shape);
            draw_line(layer, t, s.point1, s.point2, c);
            break;
        }
        case b2_chainSegmentShape: {
            const b2ChainSegment s = b2Shape_GetChainSegment(shape);
            draw_line(layer, t, s.segment.point1, s.segment.point2, c);
            break;
        }
        default: break;
    }
}

void wgf_physics2d_draw_bodies(wgf_actor_t layer, wgf_color_t color)
{
    void *fields[2];
    wgf_ecs_priv_id_t entity;
    b2ShapeId shapes[64];
    if (!physics.started || layer == 0) return;
    wgf_ecs_priv_store_walk(physics.bodies);
    while (wgf_ecs_priv_store_next(physics.bodies, fields, &entity)) {
        const body_t *b = (const body_t *)fields[0];
        const wgf_actor_t actor = ((const wgf_ecs_priv_ref_t *)fields[1])->actor;
        const wgf_color_t c =
            b->type == WGF_BODY2D_TYPE_SENSOR ? (color & 0xFFFFFF00u) | ((color & 0xFFu) / 2u) : color;
        b2ShapeId *all;
        b2Transform t;
        int n, i;
        if (!B2_IS_NON_NULL(b->id) || b->stopped == WGF_GFX_PRIV_STOP_DISABLED || !on_layer(actor, layer)) continue;
        t = b2Body_GetTransform(b->id);
        n = b2Body_GetShapeCount(b->id); /* a chain's segments may be many */
        all = n <= 64 ? shapes : (b2ShapeId *)malloc(sizeof(b2ShapeId) * (size_t)n);
        if (all == NULL) continue;
        n = b2Body_GetShapes(b->id, all, n);
        for (i = 0; i < n; i++) draw_shape(layer, t, all[i], c);
        if (all != shapes) free(all);
    }
}
