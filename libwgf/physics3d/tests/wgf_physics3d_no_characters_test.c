#include <stdio.h>

#include "wgf_actor.h"
#include "wgf_body3d.h"
#include "wgf_component.h"
#include "wgf_core_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "wgf_log.h"
#include "wgf_physics3d.h"
#include "wgf_layer3d.h"

/* An application that never names characters or vehicles (wgf_physics3d_enable_characters, _vehicles):
 * their files aren't linked, so the character type and a vehicle component are refused, reported,
 * while every other body still is one. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

int main(void)
{
    wgf_actor_t layer, walker;
    wgf_core_priv_init();
    wgf_log_set_level(WGF_LOG_LEVEL_FATAL); /* the refusal logs, on purpose */
    expect(wgf_gfx_priv_start(), "gfx");
    layer = wgf_layer3d_create();
    expect(wgf_physics3d_set_gravity(0, -9.81f, 0), "physics started");
    walker = wgf_actor_create();
    wgf_actor_set_parent(walker, layer);
    expect(wgf_actor_add_component(walker, WGF_COMPONENT_BODY3D), "a body");
    expect(!wgf_physics3d_is_characters_enabled(), "characters not linked");
    expect(!wgf_body3d_set_type(walker, WGF_BODY3D_TYPE_CHARACTER) &&
               wgf_body3d_get_type(walker) != WGF_BODY3D_TYPE_CHARACTER,
           "the character type refused");
    expect(wgf_body3d_set_type(walker, WGF_BODY3D_TYPE_KINEMATIC), "another type still taken");
    expect(!wgf_physics3d_is_vehicles_enabled() && !wgf_actor_add_component(walker, WGF_COMPONENT_VEHICLE) &&
               !wgf_actor_has_component(walker, WGF_COMPONENT_VEHICLE),
           "vehicles not linked either: a vehicle component refused");
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_gfx_priv_stop();
    wgf_core_priv_shutdown();
    if (failures == 0) printf("wgf_physics3d_no_characters_test: passed\n");
    return failures == 0 ? 0 : 1;
}
