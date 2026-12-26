#include <stdio.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_arcade2d.h"
#include "wgf_arcade3d.h"
#include "wgf_clip2d.h"
#include "wgf_body3d.h"
#include "wgf_component.h"
#include "wgf_emitter2d.h"
#include "wgf_emitter3d.h"
#include "wgf_environment.h"
#include "wgf_font.h"
#include "wgf_layer2d.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_log.h"
#include "wgf_mesh.h"
#include "wgf_physics2d.h"
#include "wgf_physics3d.h"
#include "wgf_resource.h"
#include "wgf_decal3d.h"
#include "wgf_trail3d.h"
#include "wgf_window.h"

/* The optional parts' enables (wgf_app.h): each part off until its call, so what asks for it is
 * refused; then enabled, each alone, and what was refused is done. */

static int failures, frames;
static wgf_actor_t layer, layer3d, sun, actor;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static void on_init(void *user)
{
    wgf_handle_t made;
    (void)user;
    layer = wgf_layer2d_create();
    layer3d = wgf_layer3d_create();
    sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    wgf_actor_set_parent(sun, layer3d);
    actor = wgf_actor_create();
    wgf_actor_set_parent(actor, layer);

    wgf_log_set_level(WGF_LOG_LEVEL_FATAL); /* the refusals log, on purpose */
    expect(!wgf_app_is_emitters_enabled() && wgf_emitter2d_create() == 0 && wgf_emitter3d_create() == 0,
           "an emitter before emitters are enabled: refused");
    expect(!wgf_app_is_clips_enabled() && wgf_clip2d_create() == 0, "a clip before clips are enabled: refused");
    expect(!wgf_app_is_decals_enabled() && wgf_decal3d_create(0) == 0, "a decal before decals are enabled: refused");
    expect(wgf_app_enable_decals() && wgf_app_is_decals_enabled(), "decals enabled");
    made = wgf_decal3d_create(0);
    expect(made != 0 && wgf_actor_get_kind(made) == WGF_ACTOR_KIND_DECAL3D, "a decal then");
    expect(!wgf_app_is_trails_enabled() && wgf_trail3d_create() == 0, "a trail before trails are enabled: refused");
    expect(!wgf_app_is_gltf_enabled() && wgf_mesh_create("models/none.glb") == 0,
           "a glTF file's mesh before glTF is enabled: refused");
    expect(!wgf_app_is_environments_enabled() && wgf_environment_create("none.hdr") == 0,
           "an environment before they are enabled: refused");
    expect(!wgf_app_is_shadows_enabled() && !wgf_light_set_shadow_casting(sun, true) &&
               !wgf_light_is_shadow_casting(sun) && wgf_light_set_shadow_casting(sun, false),
           "a light set to cast before shadows are enabled: refused, though not one set not to");
    expect(!wgf_app_is_arcade2d_enabled() && !wgf_actor_add_component(actor, WGF_COMPONENT_ARCADE2D) &&
               !wgf_arcade2d_set_size(actor, 1, 1),
           "a 2D arcade body before it is enabled: refused");
    expect(!wgf_app_is_arcade3d_enabled() && !wgf_actor_add_component(actor, WGF_COMPONENT_ARCADE3D) &&
               !wgf_arcade3d_set_size(actor, 1, 1, 1),
           "a 3D arcade body before it is enabled: refused");
    expect(!wgf_app_is_physics2d_enabled() && !wgf_physics2d_set_gravity(0, 10) &&
               !wgf_actor_add_component(actor, WGF_COMPONENT_BODY2D),
           "2D physics before it is enabled: refused");
    expect(!wgf_app_is_physics3d_enabled() && !wgf_physics3d_set_gravity(0, -10, 0) &&
               !wgf_actor_add_component(actor, WGF_COMPONENT_BODY3D),
           "3D physics before it is enabled: refused");
    expect(!wgf_app_is_vehicles_enabled() && !wgf_actor_add_component(actor, WGF_COMPONENT_VEHICLE),
           "a vehicle before vehicles are enabled: refused");
    expect(!wgf_app_is_bitmap_fonts_enabled() && !wgf_app_is_characters_enabled(), "nor the rest enabled");

    expect(wgf_app_enable_emitters() && wgf_app_is_emitters_enabled() && !wgf_app_is_gltf_enabled(),
           "emitters enabled, alone");
    made = wgf_emitter2d_create();
    expect(made != 0 && wgf_actor_get_kind(made) == WGF_ACTOR_KIND_EMITTER2D, "an emitter then");
    expect(wgf_app_enable_gltf() && wgf_app_is_gltf_enabled(), "glTF enabled");
    made = wgf_mesh_create("models/none.glb");
    expect(made != 0, "a glTF file's mesh then: created, whatever its file");
    wgf_resource_release(made);
    expect(wgf_app_enable_clips() && wgf_app_is_clips_enabled(), "clips enabled");
    made = wgf_clip2d_create();
    expect(made != 0 && wgf_actor_get_kind(made) == WGF_ACTOR_KIND_CLIP2D, "a clip then");
    expect(wgf_app_enable_trails() && wgf_app_is_trails_enabled(), "trails enabled");
    made = wgf_trail3d_create();
    expect(made != 0 && wgf_actor_get_kind(made) == WGF_ACTOR_KIND_TRAIL3D, "a trail then");
    expect(wgf_app_enable_environments() && wgf_app_is_environments_enabled(), "environments enabled");
    made = wgf_environment_create("none.hdr");
    expect(made != 0, "an environment then");
    wgf_resource_release(made);
    expect(wgf_app_enable_shadows() && wgf_app_is_shadows_enabled() && wgf_light_set_shadow_casting(sun, true) &&
               wgf_light_is_shadow_casting(sun),
           "shadows enabled: the light casts");
    expect(wgf_app_enable_arcade2d() && wgf_app_is_arcade2d_enabled() && !wgf_app_is_arcade3d_enabled() &&
               wgf_actor_add_component(actor, WGF_COMPONENT_ARCADE2D) && wgf_arcade2d_set_size(actor, 2, 3) &&
               wgf_arcade2d_get_size(actor).y == 3.0f,
           "the 2D arcade body enabled, alone");
    expect(wgf_app_enable_arcade3d() && wgf_app_is_arcade3d_enabled() &&
               wgf_actor_add_component(actor, WGF_COMPONENT_ARCADE3D) && wgf_arcade3d_set_size(actor, 1, 2, 3),
           "the 3D arcade body enabled");
    expect(wgf_app_enable_physics2d() && wgf_app_is_physics2d_enabled() &&
               wgf_actor_add_component(actor, WGF_COMPONENT_BODY2D) &&
               wgf_actor_has_component(actor, WGF_COMPONENT_BODY2D),
           "2D physics enabled: a body's add starts it");
    expect(wgf_app_enable_vehicles() && wgf_app_is_vehicles_enabled() && !wgf_app_is_physics3d_enabled() &&
               !wgf_actor_add_component(actor, WGF_COMPONENT_VEHICLE),
           "vehicles enabled without 3D physics: a vehicle still refused");
    expect(wgf_app_enable_physics3d() && wgf_app_is_physics3d_enabled() &&
               wgf_actor_add_component(actor, WGF_COMPONENT_BODY3D) &&
               wgf_actor_has_component(actor, WGF_COMPONENT_BODY3D),
           "3D physics enabled: a body's add starts it");
    expect(!wgf_body3d_set_type(actor, WGF_BODY3D_TYPE_CHARACTER),
           "a character before characters are enabled: refused");
    expect(wgf_app_enable_characters() && wgf_app_is_characters_enabled() &&
               wgf_body3d_set_type(actor, WGF_BODY3D_TYPE_CHARACTER),
           "characters enabled: the type set");
    expect(wgf_app_enable_bitmap_fonts() && wgf_app_is_bitmap_fonts_enabled(), "bitmap fonts enabled");
    wgf_log_set_level(WGF_LOG_LEVEL_INFO);
}

static void on_frame(void *user)
{
    (void)user;
    if (++frames >= 3) wgf_app_quit();
}

int main(void)
{
    wgf_window_set_size(64, 64);
    wgf_app_start(on_init, NULL, on_frame, NULL, NULL);
    while (wgf_app_step()) {
    }
    expect(frames >= 3, "it ran");
    if (failures == 0) printf("wgf_app_enable_test: passed\n");
    return failures == 0 ? 0 : 1;
}
