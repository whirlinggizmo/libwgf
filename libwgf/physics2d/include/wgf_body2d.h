#ifndef WGF_BODY2D_H
#define WGF_BODY2D_H

#include <stdbool.h>

#include "wgf_actor.h"
#include "wgf_api.h"
#include "wgf_vec2.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A body (WGF_COMPONENT_BODY2D, wgf_component.h): an actor in the 2D physics world
 * (wgf_physics2d.h), as a rigid shape, or a character (see wgf_body2d_is_grounded).
 *
 * Defaults:
 * - dynamic
 * - a box of 1 by 1 unit
 * - a mass from its size (1 kilogram a square meter)
 * - friction 0.6, no bounce, no rolling resistance, and no damping
 * - gravity at its full strength, turning freely, not a bullet
 * - layer 1, and a mask of every layer
 *
 * Friction, bounce, rolling resistance, damping, and the gravity scale take effect at once, and the body's motion
 * is preserved. Its other settings take effect at the next tick, when the world's body is
 * created again from them, at rest. Set them together, before the first tick, as a scene file does.
 *
 * The actor's transform is the body's: its position's x and y, and its rotation about z.
 * - Each tick, the actor is set to where the world moved a dynamic body, or a kinematic body or a
 *   sensor moving by its velocity.
 * - A transform your game sets places the body there. A static or dynamic body jumps there. A
 *   kinematic body, or a sensor, is moved there over the tick, pushing the bodies it meets, and
 *   then moves by its velocity again. A move too fast for the world ends with a jump.
 * - A parent's move doesn't move the body. Its place is its own in the layer.
 *
 * A shape's size isn't scaled with its actor. The body's place is in its 2D layer's space, and
 * the actor may be anywhere in the layer's tree.
 *
 * An actor stopped, or one above it (wgf_actor.h), stops its body from the next tick:
 * - Paused, the body stays where it is, and stays solid: others rest on it and are stopped by it,
 *   and nothing moves it but your game placing its actor. Its contacts and overlaps go on.
 * - Disabled, the body is out of the world: it doesn't meet anything, and a query doesn't find it.
 *   Its contacts and overlaps end, and begin again as it is enabled, where its actor is by then.
 * Either way it retains its velocity and spin, which can be set meanwhile, and goes on with them
 * after, with any impulse added meanwhile.
 *
 * The calls return false (or 0) for an actor without a body. */
typedef enum wgf_body2d_type_t {
    WGF_BODY2D_TYPE_STATIC = 0,    /* never moves, such as the ground or a wall */
    WGF_BODY2D_TYPE_DYNAMIC = 1,   /* moved by the world: falling, pushed, rolling */
    WGF_BODY2D_TYPE_KINEMATIC = 2, /* moved by your game, pushing dynamic bodies aside, such as a lift */
    WGF_BODY2D_TYPE_SENSOR = 3,    /* doesn't meet a body, but reports overlaps, such as a goal (see below) */
    WGF_BODY2D_TYPE_CHARACTER = 4  /* moved by its velocity, sliding and climbing, such as a player (see below) */
} wgf_body2d_type_t;

typedef enum wgf_body2d_shape_t {
    WGF_BODY2D_SHAPE_BOX = 0,     /* x, y: its width and height */
    WGF_BODY2D_SHAPE_CIRCLE = 1,  /* x: its radius */
    WGF_BODY2D_SHAPE_CAPSULE = 2, /* x: its radius; y: its height end to end, along its y axis */
    WGF_BODY2D_SHAPE_POLYGON = 3, /* its points (wgf_body2d_set_points): their convex hull */
    WGF_BODY2D_SHAPE_SEGMENT = 4, /* its first two points: a line, solid from both sides */
    WGF_BODY2D_SHAPE_CHAIN = 5,   /* its points: a line through them, solid from one side (see below) */
    WGF_BODY2D_SHAPE_LOOP = 6     /* its points: a closed line through them, solid from outside (see below) */
} wgf_body2d_shape_t;

/* The most points a polygon has. A chain or a loop has up to WGF_BODY2D_POINTS_MAX. */
#define WGF_BODY2D_POLYGON_MAX 8
#define WGF_BODY2D_POINTS_MAX 1024

WGF_API bool wgf_body2d_set_type(wgf_actor_t actor, wgf_body2d_type_t type);
WGF_API wgf_body2d_type_t wgf_body2d_get_type(wgf_actor_t actor);

/* Sets or gets the body's shape (default: a box of 1 by 1).
 *
 * - `x` and `y` mean what the shape specifies (see wgf_body2d_shape_t). Each is at least 0.001
 *   of a meter. A shape of points ignores them.
 * - A box, a circle, or a capsule is centered on the actor, moved by its offset.
 * - A polygon, a segment, a chain, or a loop is its points, in the actor's space, moved by its
 *   offset. Until its points are set, it is a box of 1 by 1.
 *
 * get_size returns `x` and `y` as set. */
WGF_API bool wgf_body2d_set_shape(wgf_actor_t actor, wgf_body2d_shape_t shape, float x, float y);
WGF_API wgf_body2d_shape_t wgf_body2d_get_shape(wgf_actor_t actor);
WGF_API wgf_vec2_t wgf_body2d_get_size(wgf_actor_t actor);

/* Sets or gets the points of a polygon, a segment, a chain, or a loop.
 *
 * `points` contains x and y in turn: `count` floats. A polygon accepts 3 to
 * WGF_BODY2D_POLYGON_MAX points, and is their convex hull. A segment accepts 2. A chain or a
 * loop accepts 2 (a loop, 3) to WGF_BODY2D_POINTS_MAX.
 *
 * A chain is one-sided, for ground and terrain: listed left to right, its top is solid, and a
 * body passes up through it from below. A loop is solid from outside, its points listed
 * clockwise as the layer shows them (y down). Neither has mass, so each is for a static or
 * kinematic body.
 *
 * The setter also returns false for an odd `count`, too few or too many points, or a number
 * that isn't finite. It doesn't change the shape: set that with set_shape. get_points fills
 * `out` with x and y in turn, as many as fit in `count` floats, and returns how many floats
 * there are. */
WGF_API bool wgf_body2d_set_points(wgf_actor_t actor, const float *points, int count);
WGF_API int wgf_body2d_get_points(wgf_actor_t actor, float *out, int count);

/* Sets or gets the shape's offset from its actor, in the actor's space (default: 0, 0). */
WGF_API bool wgf_body2d_set_offset(wgf_actor_t actor, float x, float y);
WGF_API wgf_vec2_t wgf_body2d_get_offset(wgf_actor_t actor);

/* Sets or gets a dynamic body's mass, in kilograms (default: 0). 0 takes the mass from its
 * shape, at 1 kilogram a square meter. The setter also returns false for a negative mass. */
WGF_API bool wgf_body2d_set_mass(wgf_actor_t actor, float kilograms);
WGF_API float wgf_body2d_get_mass(wgf_actor_t actor);

/* Sets or gets friction and bounce. Each is taken for a pair of bodies together.
 *
 * - friction: 0 is ice and 1 is rubber (default: 0.6). It is clamped to 0 or more.
 * - bounce: 0 is none and 1 is all of it (default: 0). It is clamped to 0 to 1. */
WGF_API bool wgf_body2d_set_friction(wgf_actor_t actor, float friction);
WGF_API float wgf_body2d_get_friction(wgf_actor_t actor);
WGF_API bool wgf_body2d_set_bounce(wgf_actor_t actor, float bounce);
WGF_API float wgf_body2d_get_bounce(wgf_actor_t actor);

/* Sets or gets rolling resistance: how much a circle or a capsule rolling on another shape is
 * slowed, 0 none (default: 0). Without it a ball rolls on as long as it isn't stopped, and a box
 * balanced on a ball rocks without settling, which keeps a pile awake; a little, such as 0.1,
 * brings them to rest. Taken for a pair, as friction is. It takes effect at once. The setter also
 * returns false for a negative number, or one that isn't finite. */
WGF_API bool wgf_body2d_set_rolling_resistance(wgf_actor_t actor, float resistance);
WGF_API float wgf_body2d_get_rolling_resistance(wgf_actor_t actor);

/* Sets or gets damping: how fast the body slows (linear) and stops turning (angular), each 0
 * or more (default: 0). About 0.1 is air, and 1 or more is water. get_damping returns
 * (linear, angular). */
WGF_API bool wgf_body2d_set_damping(wgf_actor_t actor, float linear, float angular);
WGF_API wgf_vec2_t wgf_body2d_get_damping(wgf_actor_t actor);

/* Sets or gets how much of the world's gravity pulls the body (default: 1). 0 floats, and -1
 * rises. */
WGF_API bool wgf_body2d_set_gravity_scale(wgf_actor_t actor, float scale);
WGF_API float wgf_body2d_get_gravity_scale(wgf_actor_t actor);

/* Sets or gets whether the body never turns (default: false), such as a character's box that
 * stays upright. */
WGF_API bool wgf_body2d_set_fixed_rotation(wgf_actor_t actor, bool fixed);
WGF_API bool wgf_body2d_is_fixed_rotation(wgf_actor_t actor);

/* Sets or gets whether a dynamic body is a bullet (default: false): a fast body checked
 * against moving bodies along its path, so it doesn't pass through them between ticks. Every
 * body is already checked against static ones. Use it sparingly, as for a pinball. */
WGF_API bool wgf_body2d_set_bullet(wgf_actor_t actor, bool bullet);
WGF_API bool wgf_body2d_is_bullet(wgf_actor_t actor);

/* Sets or gets the body's layer and mask: what it meets (defaults: layer 1, mask every layer).
 *
 * Two bodies meet when either one's mask has a bit of the other's layer, as two colliders do
 * (wgf_collider.h). Meeting means they collide, or a sensor reports the other.
 *
 * - Each is 15 bits (1 to 0x7FFF).
 * - Put the mask on the body that cares: a bullet whose mask has the enemies' layer meets
 *   them, whatever their masks are.
 * - To make two bodies pass through each other, leave each one's layer out of the other's
 *   mask. That goes for a moving body and a static one too.
 * - Two static bodies never meet. */
WGF_API bool wgf_body2d_set_collision_layer(wgf_actor_t actor, int layer);
WGF_API int wgf_body2d_get_collision_layer(wgf_actor_t actor);
WGF_API bool wgf_body2d_set_collision_mask(wgf_actor_t actor, int mask);
WGF_API int wgf_body2d_get_collision_mask(wgf_actor_t actor);

/* Sets or gets the body's velocity and spin, in its layer's space, or gives it a push.
 *
 * - The velocity is in units a second.
 * - The spin is in radians a second, positive turning as wgf_actor_set_rotation's z does.
 * - add_impulse pushes it through its center, in kilogram units a second.
 *
 * A kinematic body or a sensor moves by its velocity and spin as you set them, whatever is in its
 * way: it pushes dynamic bodies aside, and passes through static and kinematic ones. Set it to 0
 * to stop it. A static body never moves: the setters return false for one.
 *
 * A body not yet created in the world (before its first tick) reads 0, and receives them when it
 * is created. */
WGF_API bool wgf_body2d_set_velocity(wgf_actor_t actor, float x, float y);
WGF_API wgf_vec2_t wgf_body2d_get_velocity(wgf_actor_t actor);
WGF_API bool wgf_body2d_set_spin(wgf_actor_t actor, float radians);
WGF_API float wgf_body2d_get_spin(wgf_actor_t actor);
WGF_API bool wgf_body2d_add_impulse(wgf_actor_t actor, float x, float y);

/* Returns whether a dynamic body is asleep: the world stopped simulating it because it has
 * been still for about half a second. A touch, a push, or a new position or velocity wakes it.
 *
 * Use it to determine whether things have settled, in place of testing each velocity. Returns false
 * for a body not yet created in the world, and for a static, kinematic, or character body, or a
 * sensor. */
WGF_API bool wgf_body2d_is_sleeping(wgf_actor_t actor);

/* Returns whether a character is standing on ground.
 *
 * A character is moved by its velocity each tick, by Box2D's mover. Use it for a player, or an
 * enemy that walks.
 * - It slides along walls and slopes.
 * - It climbs steps up to its step height, and remains on the floor going down them.
 * - It stands on ground no steeper than its max slope, and is carried by ground that moves, such
 *   as a lift.
 * - It pushes dynamic bodies, and its weight presses on one it stands on.
 *
 * Its velocity is its own. What you set stays, as for a walk. Its y part falls under the world's
 * gravity (by its gravity scale) whenever it isn't standing, and is 0 on the ground and when it
 * meets a ceiling. A jump sets it upward (negative y) once. add_impulse changes it by its mass.
 *
 * Its shape is a capsule, upright whatever its actor's turn: its shape's, a circle as tall as it is
 * wide, or one as wide and tall as its box (a shape of points is a box of 1 by 1). A body whose
 * shape isn't set becomes a person's capsule as it becomes a character: 0.6 of a meter wide and
 * 1.8 tall. Its center is
 * at the actor, moved by its offset. A transform your game sets places it there.
 *
 * It meets the bodies whose layer is in its mask, and passes through sensors. Its contacts are
 * reported as any body's, with static bodies too. Rays, sensors, and queries find it as a body of
 * its shape. */
WGF_API bool wgf_body2d_is_grounded(wgf_actor_t actor);
/* Returns the normal of the ground a character stands on, pointing up from it (negative y).
 * Returns 0, 0 when it isn't standing, or isn't a character. */
WGF_API wgf_vec2_t wgf_body2d_get_ground_normal(wgf_actor_t actor);
/* Sets or gets the height of the steps a character climbs, in units (default: 0.3 of a meter).
 * It is at most what leaves its capsule half its radius above it. It takes effect at once. The
 * setter also returns false for a negative height, or one that isn't finite. */
WGF_API bool wgf_body2d_set_step_height(wgf_actor_t actor, float height);
WGF_API float wgf_body2d_get_step_height(wgf_actor_t actor);
/* Sets or gets the steepest ground a character stands on, in radians from level (default: 50
 * degrees). Steeper ground is a wall it slides down. It takes effect at once. The setter also
 * returns false for a slope outside 0 to a right angle. */
WGF_API bool wgf_body2d_set_max_slope(wgf_actor_t actor, float radians);
WGF_API float wgf_body2d_get_max_slope(wgf_actor_t actor);

/* Contacts and sensors raise world events (wgf_world.h), as 3D bodies' do (wgf_body3d.h).
 *
 * A contact is reported for two solid bodies that begin to touch, one of them dynamic or a
 * character. A kinematic body touches dynamic bodies and characters, but not static or kinematic
 * ones.
 * - CONTACT_BEGIN is reported to each, with the other's layer.
 * - CONTACT_END is reported when they stop touching, or one is destroyed or created again.
 * - A behavior hears it as onContactBegin.
 *
 * A sensor reports overlaps, as a collider does (wgf_collider.h).
 * - TRIGGER_ENTER is reported when a dynamic, kinematic, or character body it may meet begins
 *   to overlap it.
 * - TRIGGER_EXIT is reported when it stops overlapping, or one is destroyed or created again.
 * - Each is reported to both, with the other's layer.
 * - A behavior hears it as onTriggerEnter. */

#ifdef __cplusplus
}
#endif

#endif
