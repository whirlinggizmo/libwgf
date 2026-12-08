#include <stdio.h>
#include <string.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_collider.h"
#include "wgf_component.h"
#include "wgf_motion.h"
#include "wgf_resource.h"
#include "wgf_scene_file.h"
#include "wgf_layer2d.h"
#include "wgf_window.h"
#include "wgf_world.h"

/* Actors with components, colliders of the plane meeting as triggers, a scene file asked for, and the
 * world dumped: on the web its link map (tools/check_link_map.py, wgf_ecs_unlinked_check) doesn't
 * contain the arcade bodies' systems, which the ecs reaches only through the hooks their calls
 * install, box colliders' meetings, which wgf_collider_set_box installs, the colliders' query, a
 * file of its own, or the scene file's arcade sides, which wgf_scene_file_enable_arcade2d and _arcade3d alone link. */

static int ticks;

static void init(void *user)
{
    const wgf_actor_t layer = wgf_layer2d_create(), ship = wgf_actor_create(), rock = wgf_actor_create();
    (void)user;
    wgf_actor_set_parent(ship, layer);
    wgf_actor_set_parent(rock, layer);
    wgf_actor_add_component(ship, WGF_COMPONENT_COLLIDER);
    wgf_collider_set_radius(ship, 10);
    wgf_actor_add_component(rock, WGF_COMPONENT_COLLIDER);
    wgf_collider_set_rectangle(rock, 20, 20);
    wgf_actor_set_position(rock, 100, 0, 0);
    wgf_actor_add_component(ship, WGF_COMPONENT_MOTION);
    wgf_motion_set_velocity(ship, 600, 0, 0);
    wgf_resource_release(wgf_scene_file_create("none.scene")); /* the scene file linked: it reaches none of them */
}

static void tick(void *user)
{
    (void)user;
    if (++ticks == 10) {
        printf("wgf_ecs_unlinked_test: %d events, %d bytes dumped\n", wgf_world_get_event_count(),
               (int)strlen(wgf_world_dump()));
        wgf_app_quit();
    }
}

int main(void)
{
    wgf_window_set_size(320, 240);
    wgf_app_run(init, tick, NULL, NULL, NULL);
    return ticks >= 10 ? 0 : 1;
}
