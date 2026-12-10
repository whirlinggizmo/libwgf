#include "wgf_joint2d.h"

#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "wgf_component.h"
#include "wgf_core_format_priv.h"
#include "wgf_ecs_priv.h"
#include "wgf_log.h"
#include "wgf_physics2d_priv.h"
#include "wgf_layer2d.h"
#include "wgf_world.h"

/* physics2d's joints (wgf_joint2d.h): the joint component, the ecs's through its hooks for a
 * part's components, its data the store's. Before each step, each joint whose settings changed,
 * or whose Box2D joint went with a body created again, is created from the bodies as they are, if
 * both are; after it, the joints pulled past their break force are destroyed and raised. A
 * joint without a target is held to a static body of physics2d's own at the world's origin. */

#define TARGET_NAME_MAX 64

typedef struct joint_t {
    b2JointId id; /* Box2D's; b2_nullJointId until created */
    int type;
    wgf_actor_t target;
    char target_name[TARGET_NAME_MAX]; /* a scene file's target=, found on the actor's layer as it is created */
    float anchor[2], target_anchor[2], axis[2], length, limits[2], motor[2], spring[2], break_force;
    bool limited, collide, broken;
    bool dirty; /* created again at the next tick */
} joint_t;

static struct {
    bool started;
    wgf_ecs_priv_id_t joint_id;
    wgf_ecs_priv_query_t *joints;
    b2BodyId world_body; /* what a joint without a target is held to */
} joints;

static joint_t *joint_of(wgf_actor_t actor)
{
    if (!joints.started) return NULL;
    return (joint_t *)wgf_ecs_priv_get(actor, joints.joint_id);
}

/* A setter's joint: physics started, the actor's joint, its settings to be created again. */
static joint_t *changing(wgf_actor_t actor)
{
    joint_t *j;
    if (!wgf_physics2d_priv_start()) return NULL;
    j = joint_of(actor);
    if (j != NULL) j->dirty = true;
    return j;
}

static bool made(const joint_t *j)
{
    return B2_IS_NON_NULL(j->id) && b2Joint_IsValid(j->id);
}

static void unmake(joint_t *j)
{
    if (made(j)) b2DestroyJoint(j->id);
    j->id = b2_nullJointId;
}

static b2Vec2 vec(float x, float y)
{
    b2Vec2 v;
    v.x = x;
    v.y = y;
    return v;
}

/* The axis as used: as set, or its type's. */
static b2Vec2 axis_of(const joint_t *j)
{
    const float length = sqrtf(j->axis[0] * j->axis[0] + j->axis[1] * j->axis[1]);
    if (length > 0.0f) return vec(j->axis[0] / length, j->axis[1] / length);
    return j->type == WGF_JOINT2D_TYPE_WHEEL ? vec(0.0f, 1.0f) : vec(1.0f, 0.0f);
}

/* ---- creating the world's joints ----------------------------------------------------------- */

/* The target's body: its own, or the world's without one; false where it doesn't have one yet. */
static bool target_body(wgf_actor_t actor, joint_t *j, b2BodyId *id)
{
    if (j->target_name[0] != '\0') { /* a scene file's, found on the actor's layer */
        wgf_actor_t root = actor, found;
        int depth;
        for (depth = 0; depth < 64 && wgf_actor_get_parent(root) != 0; depth++) root = wgf_actor_get_parent(root);
        found = wgf_layer2d_find_actor(root, j->target_name);
        if (found == 0) return false;
        j->target = found;
        j->target_name[0] = '\0';
    }
    if (j->target == 0) {
        *id = joints.world_body;
        return true;
    }
    return wgf_physics2d_priv_body(j->target, id);
}

/* The joint created between its bodies as they are, both now made: false where one isn't. */
static bool make(wgf_actor_t actor, joint_t *j)
{
    b2BodyId a, b;
    b2Transform ta, tb;
    b2JointDef base;
    b2Vec2 world_anchor;
    b2Rot frame;
    unmake(j);
    if (!wgf_physics2d_priv_body(actor, &b) || !target_body(actor, j, &a)) return false;
    ta = b2Body_GetTransform(a);
    tb = b2Body_GetTransform(b);
    world_anchor = b2TransformPoint(tb, vec(j->anchor[0], j->anchor[1]));
    frame = j->type == WGF_JOINT2D_TYPE_PRISMATIC || j->type == WGF_JOINT2D_TYPE_WHEEL
                ? b2MakeRotFromUnitVector(axis_of(j))
                : b2Rot_identity;
    base = b2DefaultRevoluteJointDef().base; /* Box2D's defaults (every type's the same), the joint's own over them */
    base.bodyIdA = a;
    base.bodyIdB = b;
    /* the frames meeting where the anchor is now, each turned so they coincide: the joint's
       angle and travel 0 as it is created */
    base.localFrameA.p = j->type == WGF_JOINT2D_TYPE_DISTANCE ? vec(j->target_anchor[0], j->target_anchor[1])
                                                               : b2InvTransformPoint(ta, world_anchor);
    base.localFrameA.q = frame;
    base.localFrameB.p = vec(j->anchor[0], j->anchor[1]);
    base.localFrameB.q = b2InvMulRot(tb.q, b2MulRot(ta.q, frame));
    base.forceThreshold = j->break_force > 0.0f ? j->break_force : FLT_MAX;
    base.collideConnected = j->collide;
    base.userData = (void *)(uintptr_t)actor;
    switch (j->type) {
        case WGF_JOINT2D_TYPE_DISTANCE: {
            b2DistanceJointDef d = b2DefaultDistanceJointDef();
            d.base = base;
            d.length = j->length > 0.0f
                           ? j->length
                           : b2Distance(world_anchor, b2TransformPoint(ta, base.localFrameA.p));
            d.enableSpring = j->spring[0] > 0.0f;
            d.hertz = j->spring[0];
            d.dampingRatio = j->spring[1];
            d.enableLimit = j->limited;
            d.minLength = j->limits[0];
            d.maxLength = j->limits[1];
            d.enableMotor = j->motor[1] > 0.0f;
            d.motorSpeed = j->motor[0];
            d.maxMotorForce = j->motor[1];
            j->id = b2CreateDistanceJoint(wgf_physics2d_priv_world(), &d);
            break;
        }
        case WGF_JOINT2D_TYPE_PRISMATIC: {
            b2PrismaticJointDef d = b2DefaultPrismaticJointDef();
            d.base = base;
            d.enableSpring = j->spring[0] > 0.0f;
            d.hertz = j->spring[0];
            d.dampingRatio = j->spring[1];
            d.enableLimit = j->limited;
            d.lowerTranslation = j->limits[0];
            d.upperTranslation = j->limits[1];
            d.enableMotor = j->motor[1] > 0.0f;
            d.motorSpeed = j->motor[0];
            d.maxMotorForce = j->motor[1];
            j->id = b2CreatePrismaticJoint(wgf_physics2d_priv_world(), &d);
            break;
        }
        case WGF_JOINT2D_TYPE_WHEEL: {
            b2WheelJointDef d = b2DefaultWheelJointDef();
            d.base = base;
            d.enableSpring = j->spring[0] > 0.0f;
            d.hertz = j->spring[0];
            d.dampingRatio = j->spring[1];
            d.enableLimit = j->limited;
            d.lowerTranslation = j->limits[0];
            d.upperTranslation = j->limits[1];
            d.enableMotor = j->motor[1] > 0.0f;
            d.motorSpeed = j->motor[0];
            d.maxMotorTorque = j->motor[1];
            j->id = b2CreateWheelJoint(wgf_physics2d_priv_world(), &d);
            break;
        }
        case WGF_JOINT2D_TYPE_WELD: {
            b2WeldJointDef d = b2DefaultWeldJointDef();
            d.base = base;
            d.linearHertz = d.angularHertz = j->spring[0];
            d.linearDampingRatio = d.angularDampingRatio = j->spring[1];
            j->id = b2CreateWeldJoint(wgf_physics2d_priv_world(), &d);
            break;
        }
        default: {
            b2RevoluteJointDef d = b2DefaultRevoluteJointDef();
            d.base = base;
            d.enableSpring = j->spring[0] > 0.0f;
            d.hertz = j->spring[0];
            d.dampingRatio = j->spring[1];
            d.enableLimit = j->limited;
            d.lowerAngle = j->limits[0];
            d.upperAngle = j->limits[1];
            d.enableMotor = j->motor[1] > 0.0f;
            d.motorSpeed = j->motor[0];
            d.maxMotorTorque = j->motor[1];
            j->id = b2CreateRevoluteJoint(wgf_physics2d_priv_world(), &d);
            break;
        }
    }
    j->dirty = false;
    j->broken = false;
    return B2_IS_NON_NULL(j->id);
}

/* The motor as set, in place on a created joint. */
static void drive(joint_t *j)
{
    const bool on = j->motor[1] > 0.0f;
    if (!made(j)) return;
    switch (j->type) {
        case WGF_JOINT2D_TYPE_DISTANCE:
            b2DistanceJoint_EnableMotor(j->id, on);
            b2DistanceJoint_SetTargetMotorSpeed(j->id, j->motor[0]);
            b2DistanceJoint_SetMaxMotorForce(j->id, j->motor[1]);
            break;
        case WGF_JOINT2D_TYPE_PRISMATIC:
            b2PrismaticJoint_EnableMotor(j->id, on);
            b2PrismaticJoint_SetTargetMotorSpeed(j->id, j->motor[0]);
            b2PrismaticJoint_SetMaxMotorForce(j->id, j->motor[1]);
            break;
        case WGF_JOINT2D_TYPE_WHEEL:
            b2WheelJoint_EnableMotor(j->id, on);
            b2WheelJoint_SetTargetMotorSpeed(j->id, j->motor[0]);
            b2WheelJoint_SetMaxMotorTorque(j->id, j->motor[1]);
            break;
        case WGF_JOINT2D_TYPE_REVOLUTE:
            b2RevoluteJoint_EnableMotor(j->id, on);
            b2RevoluteJoint_SetTargetMotorSpeed(j->id, j->motor[0]);
            b2RevoluteJoint_SetMaxMotorTorque(j->id, j->motor[1]);
            break;
        default: return;
    }
    b2Joint_WakeBodies(j->id);
}

void wgf_physics2d_priv_joints_before_step(void)
{
    void *fields[2];
    wgf_ecs_priv_id_t entity;
    if (!joints.started) return;
    wgf_ecs_priv_store_walk(joints.joints);
    while (wgf_ecs_priv_store_next(joints.joints, fields, &entity)) {
        joint_t *j = (joint_t *)fields[0];
        const wgf_actor_t actor = ((const wgf_ecs_priv_ref_t *)fields[1])->actor;
        if (j->broken && !j->dirty) continue;
        /* changed, or its Box2D joint went with a body created again (or not yet made) */
        if (j->dirty || !made(j)) make(actor, j);
    }
}

void wgf_physics2d_priv_joints_after_step(void)
{
    const b2JointEvents events = b2World_GetJointEvents(wgf_physics2d_priv_world());
    int i;
    for (i = 0; i < events.count; i++) {
        const b2JointId id = events.jointEvents[i].jointId;
        const wgf_actor_t actor = (wgf_actor_t)(uintptr_t)events.jointEvents[i].userData;
        joint_t *j = joint_of(actor);
        if (j == NULL || !made(j) || !B2_ID_EQUALS(j->id, id) || j->break_force <= 0.0f) continue;
        unmake(j);
        j->broken = true;
        wgf_ecs_priv_raise(WGF_WORLD_EVENT_JOINT_BREAK, (int)actor, (int)j->target, 0);
    }
}

/* ---- the component, through the ecs's hooks ---------------------------------------------- */

static void joint_add(wgf_actor_t actor)
{
    joint_t j;
    wgf_ecs_priv_record_t *record = wgf_ecs_priv_record_make(actor);
    if (record == NULL) return;
    memset(&j, 0, sizeof(j));
    j.id = b2_nullJointId;
    j.type = WGF_JOINT2D_TYPE_REVOLUTE;
    j.dirty = true;
    wgf_ecs_priv_store_set(record->id, joints.joint_id, &j);
}

static void joint_remove(wgf_actor_t actor)
{
    joint_t *j = joint_of(actor);
    if (j != NULL) unmake(j);
}

static const char *const type_words[] = {"revolute", "distance", "prismatic", "wheel", "weld"};

/* A scene file line's numbers, a comma-separated list of exactly `want`: false for text that isn't. */
static bool numbers_of(const char *text, float *n, int want)
{
    int count = 0;
    for (;;) {
        char *end;
        const double v = wgf_core_priv_parse_double(text, &end);
        if (end == text || !isfinite(v) || count == want) return false;
        n[count++] = (float)v;
        if (*end == '\0') return count == want;
        if (*end != ',') return false;
        text = end + 1;
    }
}

/* A scene file's joint2d line's setting. */
static void joint_set(wgf_actor_t actor, const char *key, const char *text)
{
    static const struct {
        const char *key;
        int count; /* numbers; 0 a word; -1 true or false */
    } keys[] = {{"type", 0},         {"target", 0},   {"anchor", 2},          {"target_anchor", 2},
                {"axis", 2},         {"length", 1},   {"limits", 2},          {"limited", -1},
                {"motor", 2},        {"spring", 2},   {"collide_connected", -1}, {"break_force", 1}};
    joint_t *j = joint_of(actor);
    float n[2];
    int i;
    if (j == NULL) return;
    for (i = 0; i < (int)(sizeof(keys) / sizeof(keys[0])) && strcmp(keys[i].key, key) != 0; i++) {
    }
    if (i == (int)(sizeof(keys) / sizeof(keys[0]))) {
        wgf_log_warn("wgf_physics2d: a joint2d line doesn't have a key \"%s\"", key);
        return;
    }
    if (keys[i].count > 0 && !numbers_of(text, n, keys[i].count)) {
        wgf_log_warn("wgf_physics2d: a joint2d line's %s accepts %d number(s) (\"%s\")", key, keys[i].count, text);
        return;
    }
    if (keys[i].count < 0 && strcmp(text, "true") != 0 && strcmp(text, "false") != 0) {
        wgf_log_warn("wgf_physics2d: a joint2d line's %s is true or false (\"%s\")", key, text);
        return;
    }
    if (strcmp(key, "type") == 0) {
        int w;
        for (w = 0; w < 5 && strcmp(text, type_words[w]) != 0; w++) {
        }
        if (w < 5) wgf_joint2d_set_type(actor, (wgf_joint2d_type_t)w);
        else wgf_log_warn("wgf_physics2d: a joint's type is revolute, distance, prismatic, wheel, or weld (\"%s\")",
                          text);
    } else if (strcmp(key, "target") == 0) {
        if (strlen(text) >= TARGET_NAME_MAX) {
            wgf_log_warn("wgf_physics2d: a joint's target is a name of up to %d bytes (\"%s\")", TARGET_NAME_MAX - 1,
                         text);
            return;
        }
        memcpy(j->target_name, text, strlen(text) + 1);
        j->dirty = true;
    } else if (strcmp(key, "anchor") == 0) wgf_joint2d_set_anchor(actor, n[0], n[1]);
    else if (strcmp(key, "target_anchor") == 0) wgf_joint2d_set_target_anchor(actor, n[0], n[1]);
    else if (strcmp(key, "axis") == 0) wgf_joint2d_set_axis(actor, n[0], n[1]);
    else if (strcmp(key, "length") == 0) wgf_joint2d_set_length(actor, n[0]);
    else if (strcmp(key, "limits") == 0) wgf_joint2d_set_limits(actor, n[0], n[1]);
    else if (strcmp(key, "limited") == 0) wgf_joint2d_set_limited(actor, text[0] == 't');
    else if (strcmp(key, "motor") == 0) wgf_joint2d_set_motor(actor, n[0], n[1]);
    else if (strcmp(key, "spring") == 0) wgf_joint2d_set_spring(actor, n[0], n[1]);
    else if (strcmp(key, "collide_connected") == 0) wgf_joint2d_set_collide_connected(actor, text[0] == 't');
    else wgf_joint2d_set_break_force(actor, n[0]);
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

static void joint_describe(wgf_actor_t actor, char *out, size_t size)
{
    const joint_t *j = joint_of(actor);
    const char *name;
    if (j == NULL) return;
    put(out, size, " type=%s", type_words[j->type]);
    name = j->target_name[0] != '\0' ? j->target_name : j->target != 0 ? wgf_actor_get_name(j->target) : "";
    if (name != NULL && name[0] != '\0') put(out, size, " target=%s", name);
    put(out, size, " anchor=%.9g,%.9g", j->anchor[0], j->anchor[1]);
    if (j->target_anchor[0] != 0.0f || j->target_anchor[1] != 0.0f)
        put(out, size, " target_anchor=%.9g,%.9g", j->target_anchor[0], j->target_anchor[1]);
    if (j->axis[0] != 0.0f || j->axis[1] != 0.0f) put(out, size, " axis=%.9g,%.9g", j->axis[0], j->axis[1]);
    if (j->length != 0.0f) put(out, size, " length=%.9g", j->length);
    if (j->limits[0] != 0.0f || j->limits[1] != 0.0f) put(out, size, " limits=%.9g,%.9g", j->limits[0], j->limits[1]);
    if (j->limited) put(out, size, " limited=true");
    if (j->motor[1] != 0.0f) put(out, size, " motor=%.9g,%.9g", j->motor[0], j->motor[1]);
    if (j->spring[0] != 0.0f || j->spring[1] != 0.0f) put(out, size, " spring=%.9g,%.9g", j->spring[0], j->spring[1]);
    if (j->collide) put(out, size, " collide_connected=true");
    if (j->break_force != 0.0f) put(out, size, " break_force=%.9g", j->break_force);
}

/* the component's hooks, its store id filled as physics starts */
static wgf_ecs_priv_part_component_t joint_hooks = {0, joint_add, joint_remove, joint_set, joint_describe};

void wgf_physics2d_priv_joints_start(void)
{
    wgf_ecs_priv_id_t terms[2];
    b2BodyDef bd = b2DefaultBodyDef();
    joints.started = true;
    joints.joint_id = wgf_ecs_priv_store_component(sizeof(joint_t), _Alignof(joint_t));
    terms[0] = joints.joint_id;
    terms[1] = wgf_ecs_priv_ids()->ref;
    joints.joints = wgf_ecs_priv_store_query(terms, 2);
    joint_hooks.id = joints.joint_id;
    wgf_ecs_priv_set_part_component(WGF_COMPONENT_JOINT2D, &joint_hooks);
    bd.type = b2_staticBody;
    joints.world_body = b2CreateBody(wgf_physics2d_priv_world(), &bd);
}

void wgf_physics2d_priv_joints_stop(void)
{
    if (!joints.started) return;
    wgf_ecs_priv_set_part_component(WGF_COMPONENT_JOINT2D, NULL);
    wgf_ecs_priv_store_query_free(joints.joints);
    memset(&joints, 0, sizeof(joints));
}

/* ---- the calls ---------------------------------------------------------------------------- */

static bool finite2(float a, float b)
{
    return isfinite(a) && isfinite(b);
}

bool wgf_joint2d_set_type(wgf_actor_t actor, wgf_joint2d_type_t type)
{
    joint_t *j;
    if ((int)type < WGF_JOINT2D_TYPE_REVOLUTE || type > WGF_JOINT2D_TYPE_WELD) return false;
    if ((j = changing(actor)) == NULL) return false;
    j->type = type;
    return true;
}

wgf_joint2d_type_t wgf_joint2d_get_type(wgf_actor_t actor)
{
    const joint_t *j = joint_of(actor);
    return j != NULL ? (wgf_joint2d_type_t)j->type : WGF_JOINT2D_TYPE_REVOLUTE;
}

bool wgf_joint2d_set_target(wgf_actor_t actor, wgf_actor_t target)
{
    joint_t *j;
    if (target == actor || (target != 0 && wgf_actor_get_kind(target) == WGF_ACTOR_KIND_NONE)) return false;
    if ((j = changing(actor)) == NULL) return false;
    j->target = target;
    j->target_name[0] = '\0';
    return true;
}

wgf_actor_t wgf_joint2d_get_target(wgf_actor_t actor)
{
    const joint_t *j = joint_of(actor);
    return j != NULL ? j->target : 0;
}

/* A pair of numbers set on a changing joint. */
static bool set_pair(wgf_actor_t actor, size_t offset, float x, float y)
{
    joint_t *j;
    float *pair;
    if (!finite2(x, y) || (j = changing(actor)) == NULL) return false;
    pair = (float *)((char *)j + offset);
    pair[0] = x;
    pair[1] = y;
    return true;
}

static wgf_vec2_t get_pair(wgf_actor_t actor, size_t offset)
{
    const joint_t *j = joint_of(actor);
    const float *pair;
    if (j == NULL) return wgf_vec2_make(0.0f, 0.0f);
    pair = (const float *)((const char *)j + offset);
    return wgf_vec2_make(pair[0], pair[1]);
}

bool wgf_joint2d_set_anchor(wgf_actor_t actor, float x, float y)
{
    return set_pair(actor, offsetof(joint_t, anchor), x, y);
}

wgf_vec2_t wgf_joint2d_get_anchor(wgf_actor_t actor)
{
    return get_pair(actor, offsetof(joint_t, anchor));
}

bool wgf_joint2d_set_target_anchor(wgf_actor_t actor, float x, float y)
{
    return set_pair(actor, offsetof(joint_t, target_anchor), x, y);
}

wgf_vec2_t wgf_joint2d_get_target_anchor(wgf_actor_t actor)
{
    return get_pair(actor, offsetof(joint_t, target_anchor));
}

bool wgf_joint2d_set_axis(wgf_actor_t actor, float x, float y)
{
    return set_pair(actor, offsetof(joint_t, axis), x, y);
}

wgf_vec2_t wgf_joint2d_get_axis(wgf_actor_t actor)
{
    const joint_t *j = joint_of(actor);
    b2Vec2 a;
    if (j == NULL) return wgf_vec2_make(0.0f, 0.0f);
    a = axis_of(j);
    return wgf_vec2_make(a.x, a.y);
}

bool wgf_joint2d_set_length(wgf_actor_t actor, float length)
{
    joint_t *j;
    if (!(length >= 0.0f) || !isfinite(length) || (j = changing(actor)) == NULL) return false;
    j->length = length;
    return true;
}

float wgf_joint2d_get_length(wgf_actor_t actor)
{
    const joint_t *j = joint_of(actor);
    return j != NULL ? j->length : 0.0f;
}

bool wgf_joint2d_set_limits(wgf_actor_t actor, float lower, float upper)
{
    joint_t *j;
    if (!finite2(lower, upper) || lower > upper || (j = changing(actor)) == NULL) return false;
    j->limits[0] = lower;
    j->limits[1] = upper;
    j->limited = true;
    return true;
}

wgf_vec2_t wgf_joint2d_get_limits(wgf_actor_t actor)
{
    return get_pair(actor, offsetof(joint_t, limits));
}

bool wgf_joint2d_set_limited(wgf_actor_t actor, bool limited)
{
    joint_t *j = changing(actor);
    if (j == NULL) return false;
    j->limited = limited;
    return true;
}

bool wgf_joint2d_is_limited(wgf_actor_t actor)
{
    const joint_t *j = joint_of(actor);
    return j != NULL && j->limited;
}

bool wgf_joint2d_set_motor(wgf_actor_t actor, float speed, float most)
{
    joint_t *j;
    if (!finite2(speed, most) || most < 0.0f || !wgf_physics2d_priv_start() || (j = joint_of(actor)) == NULL) {
        return false;
    }
    j->motor[0] = speed;
    j->motor[1] = most;
    drive(j); /* at once, the joint not created again */
    return true;
}

wgf_vec2_t wgf_joint2d_get_motor(wgf_actor_t actor)
{
    return get_pair(actor, offsetof(joint_t, motor));
}

bool wgf_joint2d_set_spring(wgf_actor_t actor, float hertz, float damping_ratio)
{
    if (hertz < 0.0f || damping_ratio < 0.0f) return false;
    return set_pair(actor, offsetof(joint_t, spring), hertz, damping_ratio);
}

wgf_vec2_t wgf_joint2d_get_spring(wgf_actor_t actor)
{
    return get_pair(actor, offsetof(joint_t, spring));
}

bool wgf_joint2d_set_collide_connected(wgf_actor_t actor, bool collide)
{
    joint_t *j = changing(actor);
    if (j == NULL) return false;
    j->collide = collide;
    return true;
}

bool wgf_joint2d_is_collide_connected(wgf_actor_t actor)
{
    const joint_t *j = joint_of(actor);
    return j != NULL && j->collide;
}

bool wgf_joint2d_set_break_force(wgf_actor_t actor, float force)
{
    joint_t *j;
    if (!(force >= 0.0f) || !isfinite(force) || (j = changing(actor)) == NULL) return false;
    j->break_force = force;
    return true;
}

float wgf_joint2d_get_break_force(wgf_actor_t actor)
{
    const joint_t *j = joint_of(actor);
    return j != NULL ? j->break_force : 0.0f;
}

bool wgf_joint2d_is_broken(wgf_actor_t actor)
{
    const joint_t *j = joint_of(actor);
    return j != NULL && j->broken;
}

float wgf_joint2d_get_angle(wgf_actor_t actor)
{
    const joint_t *j = joint_of(actor);
    if (j == NULL || !made(j) || j->type != WGF_JOINT2D_TYPE_REVOLUTE) return 0.0f;
    return b2RevoluteJoint_GetCurrentAngle(j->id);
}

float wgf_joint2d_get_translation(wgf_actor_t actor)
{
    const joint_t *j = joint_of(actor);
    if (j == NULL || !made(j)) return 0.0f;
    if (j->type == WGF_JOINT2D_TYPE_DISTANCE) return b2DistanceJoint_GetCurrentLength(j->id);
    if (j->type == WGF_JOINT2D_TYPE_PRISMATIC || j->type == WGF_JOINT2D_TYPE_WHEEL) {
        /* the actor's frame from the target's, along the target's axis */
        const b2Transform ta = b2Body_GetTransform(b2Joint_GetBodyA(j->id));
        const b2Transform tb = b2Body_GetTransform(b2Joint_GetBodyB(j->id));
        const b2Transform fa = b2Joint_GetLocalFrameA(j->id), fb = b2Joint_GetLocalFrameB(j->id);
        const b2Vec2 pa = b2TransformPoint(ta, fa.p), pb = b2TransformPoint(tb, fb.p);
        const b2Vec2 axis = b2RotateVector(b2MulRot(ta.q, fa.q), vec(1.0f, 0.0f));
        return b2Dot(b2Sub(pb, pa), axis);
    }
    return 0.0f;
}
