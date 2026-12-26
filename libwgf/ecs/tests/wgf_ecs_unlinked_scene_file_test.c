#include <stdio.h>
#include <string.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_component.h"
#include "wgf_layer2d.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_motion.h"
#include "wgf_window.h"
#include "wgf_world.h"

/* Actors with a component, moved by the ecs, a 3D layer with a light that doesn't cast, and the
 * world dumped, without a scene file, and every optional part asked whether it is enabled: on the
 * web its link map (tools/check_link_map.py, wgf_ecs_unlinked_scene_file_check) doesn't contain
 * the scene file's reader, its reload, its objects from a Tiled map, or scenes made from files,
 * which the ecs reaches only through the stop the first scene file sets; or any optional part
 * (the shadows, clips, emitters, glTF, environments, bitmap fonts, the arcade bodies, physics), which
 * its enable alone links (wgf_app.h), not its query. */

static int ticks, enabled;

static void init(void *user)
{
    const wgf_actor_t layer = wgf_layer2d_create(), ship = wgf_actor_create();
    (void)user;
    wgf_actor_set_parent(ship, layer);
    wgf_actor_add_component(ship, WGF_COMPONENT_MOTION);
    wgf_motion_set_velocity(ship, 600, 0, 0);
    wgf_actor_set_parent(wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL), wgf_layer3d_create());
    enabled = wgf_app_is_arcade2d_enabled() + wgf_app_is_arcade3d_enabled() + wgf_app_is_bitmap_fonts_enabled() +
              wgf_app_is_characters_enabled() + wgf_app_is_clips_enabled() + wgf_app_is_emitters_enabled() +
              wgf_app_is_environments_enabled() + wgf_app_is_gltf_enabled() + wgf_app_is_physics2d_enabled() +
              wgf_app_is_physics3d_enabled() + wgf_app_is_shadows_enabled() + wgf_app_is_trails_enabled() +
              wgf_app_is_decals_enabled() +
              wgf_app_is_vehicles_enabled();
}

static void tick(void *user)
{
    (void)user;
    if (++ticks == 10) {
        printf("wgf_ecs_unlinked_scene_file_test: %d bytes dumped\n", (int)strlen(wgf_world_dump()));
        wgf_app_quit();
    }
}

int main(void)
{
    wgf_window_set_size(320, 240);
    wgf_app_start(init, tick, NULL, NULL, NULL);
    while (wgf_app_step()) {
    }
    return ticks >= 10 && enabled == 0 ? 0 : 1;
}
