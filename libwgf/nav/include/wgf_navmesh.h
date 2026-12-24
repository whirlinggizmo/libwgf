#ifndef WGF_NAVMESH_H
#define WGF_NAVMESH_H

#include <stdbool.h>

#include "wgf_actor.h"
#include "wgf_api.h"
#include "wgf_handle.h"
#include "wgf_vec4.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A navmesh: where an agent of one size may walk in a level. A resource handle of kind
 * "nav.navmesh". */
typedef wgf_handle_t wgf_navmesh_t;

/* Navmeshes: the floors, ramps, and stairs of a level that an agent may walk, and paths found
 * on them, as a click-to-move hero or a monster chasing it requires. A navmesh is built from the
 * triangles of a level's models, and a path is found from one place to another around its walls:
 *
 *     wgf_navmesh_t nav = wgf_navmesh_create();
 *     wgf_navmesh_set_agent(nav, 0.4f, 1.8f, 0.4f, 45);
 *     wgf_navmesh_add_actor(nav, level);
 *     ...
 *     float corners[3 * 32];
 *     int count = wgf_navmesh_find_path(nav, from.x, from.y, from.z, to.x, to.y, to.z, corners, 3 * 32);
 *
 * - The agent is a cylinder: its radius keeps it that far from walls, its height keeps it out
 *   from under what is lower, and it climbs steps up to its step height and slopes up to its
 *   max slope, in degrees. The level is measured in cells a sixth of its radius high, so a step
 *   up to one cell higher than its step height may be climbed too.
 * - It is built from every model at and under each actor added, wherever they are in the world,
 *   as a mesh collider is (wgf_collider.h). It is built as their models load, and built again when
 *   one of them is added, removed, or loaded again. Moving one after it is built doesn't build it
 *   again: a level's walls stay put.
 * - A path's corners are where it turns: walking straight from each to the next follows it. They
 *   are places on the navmesh, in the world's coordinates.
 *
 * It is built during a frame, on the main thread, the frame after its models are in: a room takes a few
 * milliseconds.
 *
 * A navmesh is a resource (wgf_resource.h), released with wgf_resource_release. Its status is
 * READY while it doesn't have an actor and once it is built, PENDING while an actor's models are
 * loading, and FAILED where the build fails (logged). An application that never adds an actor
 * doesn't link what builds one. */

/* Creates a navmesh without any actor, for an agent of radius 0.4, height 1.8, step height 0.4,
 * and max slope 45 degrees. Returns 0 when there isn't room for another. */
WGF_API_CREATE wgf_navmesh_t wgf_navmesh_create(void);

/* Sets the agent the navmesh is for: its `radius`, its `height`, the `step_height` it climbs, and
 * the `max_slope` it walks up, in degrees. A navmesh already built is built again.
 *
 * Returns false if:
 * - `nav` isn't a navmesh.
 * - `radius`, `height`, or `step_height` isn't finite, or `radius` or `height` isn't above 0, or
 *   `step_height` is below 0.
 * - `max_slope` isn't from 0 up to 90. */
WGF_API bool wgf_navmesh_set_agent(wgf_navmesh_t nav, float radius, float height, float step_height,
                                   float max_slope);

/* Returns the agent the navmesh is for: radius, height, step height, and max slope in x, y, z,
 * and w; (0, 0, 0, 0) for a handle that isn't a navmesh. */
WGF_API wgf_vec4_t wgf_navmesh_get_agent(wgf_navmesh_t nav);

/* Sets or gets how much longer a way counts for each agent held up on it (wgf_nav_agent.h), in units
 * (default: 1, about the room an agent in a queue takes; 0 for off), so that a crowd at one stair or
 * doorway spreads over the others that lead where it is going.
 *
 * - An agent is held up once it has gone at under a quarter of its speed for half a second, while
 *   its target isn't in plain sight: a straight walk away, on its own floor. One that waits for
 *   room around its target isn't.
 * - It counts on the narrowest gap in the way just ahead of it, once, and once more for each second
 *   it has been held up, up to 30: a queue that moves is shorter than one that doesn't.
 * - Each second, it looks for another way to its target, and takes one that is a third shorter than
 *   its own, counted so. It then stays with that way until its target is in sight.
 * - A path found for an agent whose target is set counts the crowd too. wgf_navmesh_find_path
 *   doesn't: its path is the shortest.
 *
 * The setter returns false if `nav` isn't a navmesh, or `distance` is below 0 or isn't finite. The
 * getter returns 0 for a handle that isn't a navmesh. */
WGF_API bool wgf_navmesh_set_crowding(wgf_navmesh_t nav, float distance);
WGF_API float wgf_navmesh_get_crowding(wgf_navmesh_t nav);

/* Adds the models at and under `actor` to what the navmesh is built from. The navmesh is PENDING
 * until their models are loaded, then built. An actor destroyed is left out at the next build.
 *
 * Returns false if:
 * - `nav` isn't a navmesh, or `actor` isn't an actor.
 * - The navmesh has 16 actors already. Adding one it has does nothing, and returns true. */
WGF_API bool wgf_navmesh_add_actor(wgf_navmesh_t nav, wgf_actor_t actor);

/* Finds a path from (`from_x`, `from_y`, `from_z`) to (`to_x`, `to_y`, `to_z`), and writes its
 * corners into `points`, three floats each, as many as fit in `count` floats. The first corner is
 * the start, moved onto the navmesh, and the last is the end.
 *
 * Each end is moved to the nearest place on the navmesh within the agent's height above or below
 * it, and twice its radius across. An end that can't be reached (beyond a wall without a way
 * around, or off the navmesh) ends the path at the place nearest it that can be.
 *
 * Returns how many corners were written. Returns 0 if:
 * - `nav` isn't a navmesh, or isn't built.
 * - The start isn't near the navmesh.
 * - `points` is NULL, or `count` is below 3. */
WGF_API int wgf_navmesh_find_path(wgf_navmesh_t nav, float from_x, float from_y, float from_z, float to_x,
                                  float to_y, float to_z, float *points, int count);

#ifdef __cplusplus
}
#endif

#endif
