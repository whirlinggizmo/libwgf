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

/* The actor a shape's body is on. */
wgf_actor_t wgf_physics2d_priv_actor_of(b2ShapeId shape);

#endif
