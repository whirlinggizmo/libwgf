#ifndef WGF_NAV_AGENT_H
#define WGF_NAV_AGENT_H

#include <stdbool.h>

#include "wgf_actor.h"
#include "wgf_api.h"
#include "wgf_navmesh.h"
#include "wgf_vec3.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Agents: actors that find their way on a navmesh (wgf_navmesh.h) to a place, or after another
 * actor, around its walls and around each other. An agent steers its actor's 3D arcade body
 * (wgf_arcade3d.h), which still does the moving: walls, steps, and gravity are the body's.
 *
 *     wgf_nav_agent_add(hero, nav);
 *     wgf_nav_agent_set_steered(hero, false);
 *     wgf_nav_agent_add(monster, nav);
 *     wgf_nav_agent_set_speed(monster, 3.5f);
 *     wgf_nav_agent_set_reach(monster, 1.5f);
 *     wgf_nav_agent_set_target_actor(monster, hero);
 *
 * What an agent does:
 * - Each tick, after the application's tick callback and before the arcade bodies move, it sets
 *   the x and z of its body's velocity, never the y. An agent on an actor without an arcade body
 *   doesn't move it, though the others still avoid it.
 * - It stops once it has arrived: within its reach of its target. It has arrived until its target
 *   is a tenth of its reach, and a tenth of its radius, farther than that. Behind a target actor
 *   that walks away it doesn't stop: it keeps pace with it, arrived.
 * - It comes up to its speed, and slows from it, over about an eighth of a second.
 * - Without a target it stands where it is. One standing is still pushed apart from an agent it
 *   overlaps, no faster than its speed, so one whose speed is 0 is never moved.
 *
 * Its size and its floor:
 * - Every agent on a navmesh is the size of the navmesh's agent (wgf_navmesh_set_agent): two are
 *   kept apart by twice its radius, whatever their bodies' shapes are. A crowd of larger ones uses
 *   a navmesh of its own, and agents on different navmeshes don't avoid each other.
 * - It stands at the bottom of its arcade body's shape, or at its actor's position without one, and
 *   so does a target actor. The floor is the navmesh nearest that, within the agent's height above
 *   or below it.
 * - One that isn't near the navmesh isn't steered (its x and z velocity are 0) and isn't avoided,
 *   until it is near it again. So is every agent of a navmesh that isn't built yet.
 *
 * Its path:
 * - It is found in the tick its target is set. A long one is found over several ticks, the
 *   searches of all the agents sharing a limit a tick, and the agent sets out toward it meanwhile.
 * - A target actor that moves carries the path's end with it each tick. The path is found again
 *   once the target has moved a quarter of the way there from where the path was found to, so a
 *   far agent does so seldom, and agents at different distances do so in different ticks.
 * - One held up in a crowd, at a stair or a doorway, takes another way where that is shorter for it
 *   (wgf_navmesh_set_crowding).
 * - A target that can't be reached is walked to as near as the navmesh allows, and isn't arrived at.
 *
 * Agents that follow the same actor surround it:
 * - Each is given a place of its own around it, at its reach, and those that don't have room there
 *   wait in rings behind, on the target's own floor while there is room on it, rather than on a
 *   stair or another floor. An agent within the reach, steered or not, leaves room for the others
 *   beside it, wherever it stands, but not behind it.
 * - It retains its place until the target walks off, by twice its radius, or another stands there.
 *   Where room opens nearer the target, one of those waiting takes it, the one with the shortest walk
 *   to it. Those who see the target are given places before those who don't.
 * - One that the others don't let to its place stands where it is, and tries again after 2 seconds,
 *   then 4, up to 16; or sooner, once nobody stands between it and the target.
 *
 * A paused or disabled actor's agent leaves the crowd: it isn't steered or avoided until its actor
 * runs again, and it retains its target. The same ticks steer the same way in the same build.
 *
 * Agents may be added and removed at any time, in a tick callback too. An agent is removed with its
 * actor. Its navmesh is retained until then, so it can be released once its agents are added.
 *
 * Defaults:
 * - a speed of 3.5
 * - a reach of 0.5
 * - no target
 * - steered
 *
 * Every call but wgf_nav_agent_add returns false (or 0) for an actor without an agent. */

/* Adds an agent on `nav` to `actor`. Where it has one already, moves it to `nav`, its speed,
 * reach, and target retained.
 *
 * Returns false if:
 * - `actor` isn't an actor, or `nav` isn't a navmesh.
 * - There are 8192 agents already. */
WGF_API bool wgf_nav_agent_add(wgf_actor_t actor, wgf_navmesh_t nav);

/* Removes the agent of `actor`. Its body retains the velocity it has. */
WGF_API bool wgf_nav_agent_remove(wgf_actor_t actor);

/* Sets or gets the speed it walks at, in units a second (default: 3.5). The setter also returns
 * false for a speed below 0, or one that isn't finite. */
WGF_API bool wgf_nav_agent_set_speed(wgf_actor_t actor, float speed);
WGF_API float wgf_nav_agent_get_speed(wgf_actor_t actor);

/* Sets or gets how near its target it has arrived, in units (default: 0.5), measured in a straight
 * line across the ground, from its actor to the target, whose floor is within the agent's height of
 * its own: one on a floor above its target hasn't arrived.
 *
 * Agents don't walk into each other, so a reach under two and a half times the radius of the
 * navmesh's agent is counted as that much for a target actor with an agent of its own. Any reach
 * under a tenth of the radius is counted as that.
 *
 * The setter also returns false for a distance below 0, or one that isn't finite. */
WGF_API bool wgf_nav_agent_set_reach(wgf_actor_t actor, float distance);
WGF_API float wgf_nav_agent_get_reach(wgf_actor_t actor);

/* Sets where it walks to: the place (`x`, `y`, `z`) in the world, moved to the nearest place on
 * the navmesh (one farther from it than 32 times its agent's radius isn't walked to), or `target`,
 * followed as it moves. Either replaces the target it had. A target
 * actor that is destroyed is cleared.
 *
 * set_target also returns false for numbers that aren't finite. set_target_actor also returns
 * false if `target` isn't an actor, or is `actor` itself. */
WGF_API bool wgf_nav_agent_set_target(wgf_actor_t actor, float x, float y, float z);
WGF_API bool wgf_nav_agent_set_target_actor(wgf_actor_t actor, wgf_actor_t target);

/* Returns the place set_target set, or 0, 0, 0 without one; and the actor it follows, or 0 where it
 * doesn't follow one. */
WGF_API wgf_vec3_t wgf_nav_agent_get_target(wgf_actor_t actor);
WGF_API wgf_actor_t wgf_nav_agent_get_target_actor(wgf_actor_t actor);

/* Clears its target: it stops and stands. */
WGF_API bool wgf_nav_agent_clear_target(wgf_actor_t actor);

/* Returns whether it has arrived: it was within its reach of its target at the last tick. False
 * without a target, and until the first tick after one is set. */
WGF_API bool wgf_nav_agent_has_arrived(wgf_actor_t actor);

/* Sets or gets whether it steers its body (default: true). While it doesn't, the body's velocity
 * is the application's (a player's, a lunge's, a knockback's), and the others still go around it.
 * It still finds the way to its target, which get_velocity returns. */
WGF_API bool wgf_nav_agent_set_steered(wgf_actor_t actor, bool steered);
WGF_API bool wgf_nav_agent_is_steered(wgf_actor_t actor);

/* Returns the velocity it steered at the last tick, in units a second, as it set its body's x and
 * z, in the actor's parent's space; y is 0. While it isn't steered, this is the velocity it would
 * have set toward its target, or 0 without one. */
WGF_API wgf_vec3_t wgf_nav_agent_get_velocity(wgf_actor_t actor);

#ifdef __cplusplus
}
#endif

#endif
