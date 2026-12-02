#include <stdio.h>
#include <string.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_arcade2d.h"
#include "wgf_collider.h"
#include "wgf_component.h"
#include "wgf_motion.h"
#include "wgf_stage2d.h"
#include "wgf_window.h"
#include "wgf_world.h"

/* Actors with components, the 2D arcade body among them, a box collider, and the world dumped:
 * on the web its link map (tools/check_link_map.py, wgf_ecs_unlinked_check) doesn't contain the
 * 3D arcade body's system, which the ecs reaches only through the hook its calls install, or the
 * colliders' query, a file of its own. */

static int ticks;

static void init(void *user)
{
    const wgf_actor_t stage = wgf_stage2d_create(), hero = wgf_actor_create(), floor = wgf_actor_create();
    (void)user;
    wgf_actor_set_parent(hero, stage);
    wgf_actor_set_parent(floor, stage);
    wgf_actor_add_component(floor, WGF_COMPONENT_COLLIDER);
    wgf_collider_set_box(floor, 100, 10, 100);
    wgf_actor_set_position(floor, 0, 50, 0);
    wgf_actor_add_component(hero, WGF_COMPONENT_ARCADE2D);
    wgf_arcade2d_set_size(hero, 10, 10);
    wgf_arcade2d_set_gravity(hero, 100);
    wgf_actor_add_component(floor, WGF_COMPONENT_MOTION);
    wgf_motion_set_velocity(floor, 1, 0, 0);
}

static void tick(void *user)
{
    (void)user;
    if (++ticks == 10) {
        printf("wgf_ecs_unlinked_test: %d bytes dumped\n", (int)strlen(wgf_world_dump()));
        wgf_app_quit();
    }
}

int main(void)
{
    wgf_window_set_size(320, 240);
    wgf_app_run(init, tick, NULL, NULL, NULL);
    return ticks >= 10 ? 0 : 1;
}
