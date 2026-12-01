#ifndef WGF_PHYSICS2D_PRIV_H
#define WGF_PHYSICS2D_PRIV_H

#include <stdbool.h>
#include <stdint.h>

#include "box2d/box2d.h"
#include "wgf_actor.h"

/* What physics2d's files share: the world, started by the first call that requires it
 * (wgf_physics2d.c), and the layer and mask a shape carries in its Box2D filter.
 *
 * libwgf's rule for two bodies is either one's mask having the other's layer, where Box2D's
 * own requires it of both. So a shape's filter carries its layer in the low 16 bits of its
 * category and its mask in bits 32 to 47, its Box2D mask every bit, and a custom filter applies
 * libwgf's rule. A query's filter has the mask asked for, which meets a shape's layer alone. */

bool wgf_physics2d_priv_start(void);
b2WorldId wgf_physics2d_priv_world(void);

#define WGF_PHYSICS2D_PRIV_LAYER(category) ((int)((category) & 0xFFFFu))
#define WGF_PHYSICS2D_PRIV_MASK(category) ((int)(((category) >> 32) & 0xFFFFu))
/* A character's shape has this bit in its category, so the custom filter leaves its contacts to
 * its mover. A mover's queries have the other in theirs, which a sensor's Box2D mask doesn't
 * have, so a mover passes through sensors. */
#define WGF_PHYSICS2D_PRIV_CHARACTER (1ull << 62)
#define WGF_PHYSICS2D_PRIV_MOVER (1ull << 63)

/* The actor a shape's body is on. */
wgf_actor_t wgf_physics2d_priv_actor_of(b2ShapeId shape);

/* An actor's body as the world has it: false where it doesn't have one, or it isn't created
 * yet (or waits to be created again). */
bool wgf_physics2d_priv_body(wgf_actor_t actor, b2BodyId *id);
/* A body's place as its actor's: its root's space. */
b2Transform wgf_physics2d_priv_transform(wgf_actor_t actor);

/* Joints (wgf_physics2d_joint.c), called by physics2d: their component made as physics starts
 * and released as it stops (after the ecs, whose store has gone); before each step each created
 * where it changed or its bodies were created again; after it the breaks taken. */
void wgf_physics2d_priv_joints_start(void);
void wgf_physics2d_priv_joints_stop(void);
void wgf_physics2d_priv_joints_before_step(void);
void wgf_physics2d_priv_joints_after_step(void);

#endif
