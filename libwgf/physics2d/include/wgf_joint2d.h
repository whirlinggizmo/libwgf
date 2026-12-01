#ifndef WGF_JOINT2D_H
#define WGF_JOINT2D_H

#include <stdbool.h>

#include "wgf_actor.h"
#include "wgf_api.h"
#include "wgf_vec2.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A joint (WGF_COMPONENT_JOINT2D, wgf_component.h): an actor's body (wgf_body2d.h) held to its
 * target's body, or to the world, on Box2D.
 *
 * The joint is on the actor that moves on it: a door on its frame, a wheel on its car, a lift
 * on its shaft. Its target is what it is held to. Use a joint on each link of a chain or a
 * bridge, each targeting the one before it. An actor has one joint, so a plank held at both
 * ends has a joint, and the next plank's joint holds its other end.
 *
 * - The anchor is a point on the actor, in its own space (default: its center). The target is
 *   held there too: where the anchor is in the world as the joint is created.
 * - Angles and translations are measured from where the two were as the joint was created.
 * - A joint is created once both bodies are, at a tick. A setting changed creates it again at
 *   the next tick, from the bodies as they are then; the bodies' motion is preserved. The motor
 *   takes effect at once.
 * - A body created again (wgf_body2d.h) creates its joints again.
 * - Without a target (0, the default), the actor is held to the world at its anchor.
 * - A target that is destroyed, or doesn't have a body, leaves the joint waiting, without
 *   holding anything, until it has one.
 *
 * Defaults: revolute, no target, the anchor at the actor's center, no limits, no motor, no
 * spring, the two bodies not colliding with each other, and unbreakable.
 *
 * Every call returns false (or 0) for an actor without a joint. */
typedef enum wgf_joint2d_type_t {
    WGF_JOINT2D_TYPE_REVOLUTE = 0,  /* turns about its anchor, such as a door, a pendulum, or a wheel without springs */
    WGF_JOINT2D_TYPE_DISTANCE = 1,  /* its anchor held at a length from its target's, such as a rope or a spring */
    WGF_JOINT2D_TYPE_PRISMATIC = 2, /* slides along its axis without turning, such as a lift or a piston */
    WGF_JOINT2D_TYPE_WHEEL = 3,     /* turns freely and slides along its axis on its spring: a car's wheel */
    WGF_JOINT2D_TYPE_WELD = 4       /* fixed to its target, stiff or, with a spring, soft */
} wgf_joint2d_type_t;

WGF_API bool wgf_joint2d_set_type(wgf_actor_t actor, wgf_joint2d_type_t type);
WGF_API wgf_joint2d_type_t wgf_joint2d_get_type(wgf_actor_t actor);

/* Sets or gets the actor the joint holds this one to (default: 0, the world). The setter
 * also returns false for the actor itself, or a handle that isn't an actor. */
WGF_API bool wgf_joint2d_set_target(wgf_actor_t actor, wgf_actor_t target);
WGF_API wgf_actor_t wgf_joint2d_get_target(wgf_actor_t actor);

/* Sets or gets the anchor, in the actor's own space (default: 0, 0). */
WGF_API bool wgf_joint2d_set_anchor(wgf_actor_t actor, float x, float y);
WGF_API wgf_vec2_t wgf_joint2d_get_anchor(wgf_actor_t actor);

/* Sets or gets a distance joint's other end, in the target's space, or the world's without one
 * (default: 0, 0). The other types hold the target at the actor's anchor. */
WGF_API bool wgf_joint2d_set_target_anchor(wgf_actor_t actor, float x, float y);
WGF_API wgf_vec2_t wgf_joint2d_get_target_anchor(wgf_actor_t actor);

/* Sets or gets a prismatic or wheel joint's axis: the way it slides, in the target's space, or
 * the world's without one (default: 0, 0, which is its type's: across, 1, 0, for a prismatic
 * joint, and down, 0, 1, for a wheel). It may be any length: it is normalized. get_axis returns
 * the axis used. */
WGF_API bool wgf_joint2d_set_axis(wgf_actor_t actor, float x, float y);
WGF_API wgf_vec2_t wgf_joint2d_get_axis(wgf_actor_t actor);

/* Sets or gets a distance joint's length (default: 0, which is the anchors' distance as the
 * joint is created). The setter also returns false for a negative length. get_length returns
 * the length as set. */
WGF_API bool wgf_joint2d_set_length(wgf_actor_t actor, float length);
WGF_API float wgf_joint2d_get_length(wgf_actor_t actor);

/* Sets or gets the joint's limits, and whether they hold (default: 0, 0, and off).
 *
 * - Revolute: the angles it turns between, in radians, each within a half turn either way.
 * - Prismatic and wheel: the translations along its axis it slides between, in units.
 * - Distance: the shortest and longest it stretches to, with a spring.
 * - Weld: none.
 *
 * set_limits turns them on. The setter also returns false for a lower above the upper, or a
 * number that isn't finite. get_limits returns (lower, upper). */
WGF_API bool wgf_joint2d_set_limits(wgf_actor_t actor, float lower, float upper);
WGF_API wgf_vec2_t wgf_joint2d_get_limits(wgf_actor_t actor);
WGF_API bool wgf_joint2d_set_limited(wgf_actor_t actor, bool limited);
WGF_API bool wgf_joint2d_is_limited(wgf_actor_t actor);

/* Sets or gets the joint's motor: the speed it drives toward, and the most force or torque it
 * uses to (default: 0, 0, without a motor).
 *
 * - Revolute and wheel: radians a second, positive turning as wgf_actor_set_rotation's z does
 *   (a wheel on the ground rolls right with a positive speed), and a torque.
 * - Prismatic and distance: units a second along its axis or its length, and a force.
 * - Weld: none.
 *
 * A most of 0 turns the motor off. It takes effect at once, so a game can drive it each tick.
 * The setter also returns false for a negative most, or a number that isn't finite.
 * get_motor returns (speed, most). */
WGF_API bool wgf_joint2d_set_motor(wgf_actor_t actor, float speed, float most);
WGF_API wgf_vec2_t wgf_joint2d_get_motor(wgf_actor_t actor);

/* Sets or gets the joint's spring: how stiff it is, in cycles a second, and its damping ratio,
 * 0 none and 1 just enough not to swing (default: 0, 0, without a spring).
 *
 * - Revolute and prismatic: it pulls toward where the joint was created.
 * - Distance: the length is a spring's, between its limits.
 * - Wheel: its suspension. A car's is about 4 to 6 cycles a second, with a ratio of 0.7.
 * - Weld: 0 is stiff, and more is softer.
 *
 * A stiffness of 0 is without a spring. The setter also returns false for a negative number,
 * or one that isn't finite. get_spring returns (stiffness, damping ratio). */
WGF_API bool wgf_joint2d_set_spring(wgf_actor_t actor, float hertz, float damping_ratio);
WGF_API wgf_vec2_t wgf_joint2d_get_spring(wgf_actor_t actor);

/* Sets or gets whether the actor's body and its target's collide with each other (default:
 * false). */
WGF_API bool wgf_joint2d_set_collide_connected(wgf_actor_t actor, bool collide);
WGF_API bool wgf_joint2d_is_collide_connected(wgf_actor_t actor);

/* Sets or gets the force that breaks the joint, in kilogram units a second squared (default:
 * 0, which never breaks).
 *
 * A joint pulled harder than that breaks at the end of the tick: it stops holding, and a
 * JOINT_BREAK event is raised (wgf_world.h), to the actor, with its target. A behavior hears it
 * as onJointBreak. A broken joint stays broken until one of its settings changes, which creates
 * it again. The setter also returns false for a negative force, or one that isn't finite. */
WGF_API bool wgf_joint2d_set_break_force(wgf_actor_t actor, float force);
WGF_API float wgf_joint2d_get_break_force(wgf_actor_t actor);
WGF_API bool wgf_joint2d_is_broken(wgf_actor_t actor);

/* Returns where the joint is now, as of its last tick, measured from where it was created:
 *
 * - get_angle: a revolute joint's turn, in radians.
 * - get_translation: a prismatic or wheel joint's travel along its axis, or a distance joint's
 *   length, in units.
 *
 * Each returns 0 for a joint not yet created, broken, or of another type. */
WGF_API float wgf_joint2d_get_angle(wgf_actor_t actor);
WGF_API float wgf_joint2d_get_translation(wgf_actor_t actor);

#ifdef __cplusplus
}
#endif

#endif
