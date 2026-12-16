#include <math.h>
#include <stdio.h>

#include "wgf_actor.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_priv.h"
#include "wgf_layer3d.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_navmesh.h"
#include "wgf_platform_priv.h"
#include "wgf_resource.h"
#include "render/wgf_gfx_render_priv.h"

/* A navmesh built from a small level of models made in code: a floor 20 by 20, its top at 0; a wall
 * 3 high across it at z = 0 from x = -10 to 6, leaving a gap 4 wide at its end; a low step (0.3);
 * a stair's step (0.375, as the kit's stairs are under a level scaled 0.75); and a high block (1.5)
 * without a way up. A path from one side of the wall to the other goes around its end; a path onto
 * the block ends beside it; a path onto the low step climbs it. An agent of radius 0.35 and step
 * height 0.4 climbs the stair's step, though 0.4 isn't a whole number of its cells. An agent too
 * wide for the gap is stopped at the wall, built again as its agent is set. The settings, their
 * refusals, the statuses, and an actor destroyed. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static void piece(wgf_actor_t level, float w, float h, float d, float x, float y, float z)
{
    const wgf_mesh_t mesh = wgf_mesh_create_cube(w, h, d);
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_resource_release(mesh);
    wgf_actor_set_position(model, x, y, z);
    wgf_actor_set_parent(model, level);
}

/* The path's length along its corners. */
static float length_of(const float *p, int corners)
{
    float total = 0.0f;
    int i;
    for (i = 1; i < corners; i++) {
        const float dx = p[3 * i] - p[3 * i - 3], dy = p[3 * i + 1] - p[3 * i - 2], dz = p[3 * i + 2] - p[3 * i - 1];
        total += sqrtf(dx * dx + dy * dy + dz * dz);
    }
    return total;
}

int main(void)
{
    wgf_actor_t layer, level;
    wgf_navmesh_t nav;
    float p[3 * 32];
    int corners, i;
    float widest = -100.0f;

    wgf_core_priv_init();
    wgf_platform_priv_set_size(320, 240);
    expect(wgf_gfx_priv_start(), "gfx starts");
    layer = wgf_layer3d_create();
    level = wgf_actor_create();
    wgf_actor_set_parent(level, layer);
    /* the floor, 1.03 thick: the level's bottom is the floor's, and the floor's top is 17.66 cells of
     * the agent of radius 0.35 above it, so the stair's step's top, 6.43 cells higher, is counted
     * 7 cells higher, each top rounded up to a whole cell */
    piece(level, 20, 1.03f, 20, 0, -0.515f, 0);
    piece(level, 16, 3, 1, -2, 1.5f, 0);   /* the wall, x from -10 to 6 */
    piece(level, 2, 0.3f, 2, -6, 0.15f, 6); /* the low step */
    piece(level, 3, 1.5f, 3, 5, 0.75f, -6); /* the high block */
    piece(level, 3, 0.375f, 3, 3, 0.1875f, 6); /* the stair's step */

    nav = wgf_navmesh_create();
    expect(nav != 0 && wgf_resource_get_status(nav) == WGF_RESOURCE_STATUS_READY, "a navmesh, READY without an actor");
    expect(wgf_navmesh_find_path(nav, -5, 0, -5, -5, 0, 5, p, 3 * 32) == 0, "no path before it is built");
    expect(wgf_navmesh_get_agent(nav).x == 0.4f && wgf_navmesh_get_agent(nav).y == 1.8f &&
               wgf_navmesh_get_agent(nav).z == 0.4f && wgf_navmesh_get_agent(nav).w == 45.0f,
           "the default agent");
    expect(wgf_navmesh_add_actor(nav, level), "an actor added");
    expect(wgf_navmesh_add_actor(nav, level), "an actor added again");
    expect(wgf_resource_get_status(nav) == WGF_RESOURCE_STATUS_PENDING, "PENDING until the frame builds it");
    wgf_core_priv_part_update(1.0f / 60.0f);
    expect(wgf_resource_get_status(nav) == WGF_RESOURCE_STATUS_READY, "READY once built");

    /* around the wall's end */
    corners = wgf_navmesh_find_path(nav, -5, 0, -5, -5, 0, 5, p, 3 * 32);
    for (i = 0; i < corners; i++) widest = fmaxf(widest, p[3 * i]);
    expect(corners >= 3, "the path around the wall turns");
    expect(widest > 6.0f && widest < 10.0f, "it turns past the wall's end, in the gap");
    expect(corners > 0 && fabsf(p[0] + 5) < 0.5f && fabsf(p[2] + 5) < 0.5f, "it starts at the start");
    expect(corners > 0 && fabsf(p[3 * corners - 3] + 5) < 0.5f && fabsf(p[3 * corners - 1] - 5) < 0.5f,
           "it ends at the end");
    expect(length_of(p, corners) > 22.0f, "it is longer than the straight way through the wall");

    /* onto the low step, and toward the high block */
    corners = wgf_navmesh_find_path(nav, -6, 0, 2, -6, 0.3f, 6, p, 3 * 32);
    expect(corners >= 2 && fabsf(p[3 * corners - 2] - 0.3f) < 0.2f, "a path onto the low step climbs it");
    corners = wgf_navmesh_find_path(nav, 0, 0, -6, 5, 1.5f, -6, p, 3 * 32);
    expect(corners >= 2 && p[3 * corners - 2] < 0.3f &&
               !(p[3 * corners - 3] > 3.5f && p[3 * corners - 3] < 6.5f && p[3 * corners - 1] > -7.5f &&
                 p[3 * corners - 1] < -4.5f),
           "a path onto the high block ends beside it, on the floor");

    /* the stair's step, for an agent whose step height is 6.86 of its cells */
    expect(wgf_navmesh_set_agent(nav, 0.35f, 1.8f, 0.4f, 45), "an agent of radius 0.35");
    wgf_core_priv_part_update(1.0f / 60.0f);
    corners = wgf_navmesh_find_path(nav, 3, 0, 2, 3, 0.375f, 6, p, 3 * 32);
    expect(corners >= 2 && fabsf(p[3 * corners - 2] - 0.375f) < 0.2f && fabsf(p[3 * corners - 1] - 6) < 0.5f,
           "a path onto the stair's step climbs it");

    /* an agent too wide for the gap: built again, stopped at the wall */
    expect(wgf_navmesh_set_agent(nav, 2.5f, 1.8f, 0.4f, 45), "a wide agent");
    wgf_core_priv_part_update(1.0f / 60.0f);
    corners = wgf_navmesh_find_path(nav, -5, 0, -5, -5, 0, 5, p, 3 * 32);
    expect(corners >= 1 && p[3 * corners - 1] < 0.0f, "a wide agent's path stops on its side of the wall");

    /* the refusals */
    expect(!wgf_navmesh_set_agent(nav, 0, 1.8f, 0.4f, 45), "a radius of 0 refused");
    expect(!wgf_navmesh_set_agent(nav, 0.4f, NAN, 0.4f, 45), "a height not finite refused");
    expect(!wgf_navmesh_set_agent(nav, 0.4f, 1.8f, -1, 45), "a step height below 0 refused");
    expect(!wgf_navmesh_set_agent(nav, 0.4f, 1.8f, 0.4f, 91), "a max slope past 90 refused");
    expect(!wgf_navmesh_set_agent(level, 0.4f, 1.8f, 0.4f, 45), "an actor isn't a navmesh");
    expect(wgf_navmesh_get_agent(level).x == 0.0f, "an actor's agent is 0");
    expect(!wgf_navmesh_add_actor(nav, 0), "0 isn't an actor");
    expect(wgf_navmesh_find_path(nav, -5, 0, -5, -5, 0, 5, NULL, 3) == 0, "no array refused");
    expect(wgf_navmesh_find_path(nav, -5, 0, -5, -5, 0, 5, p, 2) == 0, "room for less than a corner refused");
    expect(wgf_navmesh_find_path(nav, -5, 40, -5, -5, 0, 5, p, 3 * 32) == 0, "a start far above it refused");

    /* its actor destroyed: empty, READY, no path */
    wgf_actor_destroy(level, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_core_priv_part_update(1.0f / 60.0f);
    expect(wgf_resource_get_status(nav) == WGF_RESOURCE_STATUS_READY, "READY with its actor gone");
    expect(wgf_navmesh_find_path(nav, -5, 0, -5, -5, 0, 5, p, 3 * 32) == 0, "no path with its actor gone");

    expect(wgf_resource_release(nav), "released");
    wgf_core_priv_shutdown();
    if (failures == 0) printf("wgf_navmesh_test: all passed\n");
    return failures == 0 ? 0 : 1;
}
