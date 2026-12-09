#include "wgf_light.h"
#include "wgf_scene_file.h"

#include "wgf_ecs_scene_file_priv.h"

/* A scene file's shadows: a light's `shadows` key, applied by wgf_light_set_shadow_casting, which
 * installs the shadows (their maps, their pass, their shaders).
 *
 * A file of its own, linked by wgf_scene_file_enable_shadows alone, which passes the scene file its
 * one function: an application that loads scene files, or creates a 3D layer, without calling it
 * doesn't link the shadows through a scene file's line. */

static void set(wgf_actor_t light, bool casting)
{
    wgf_light_set_shadow_casting(light, casting);
}

bool wgf_scene_file_enable_shadows(void)
{
    wgf_ecs_priv_scene_file_set_shadows(set);
    return true;
}
