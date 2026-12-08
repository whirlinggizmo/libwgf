#include <string.h>

#include "wgf_arcade3d.h"
#include "wgf_collider.h"
#include "wgf_component.h"
#include "wgf_scene_file.h"

#include "wgf_ecs_scene_file_priv.h"

/* A scene file's 3D arcade bodies and box colliders: its arcade3d lines and a collider's box, applied
 * by their calls, which install the body's system and box colliders' meetings.
 *
 * A file of its own, linked by wgf_scene_file_enable_arcade3d alone, which passes the scene file its
 * one function: an application that loads scene files without calling it doesn't link either. */

static void set(wgf_actor_t actor, wgf_component_t component, const char *key, const double *n)
{
    const float x = (float)n[0], y = (float)n[1], z = (float)n[2];
    if (component == WGF_COMPONENT_COLLIDER) wgf_collider_set_box(actor, x, y, z);
    else if (strcmp(key, "size") == 0) wgf_arcade3d_set_size(actor, x, y, z);
    else if (strcmp(key, "velocity") == 0) wgf_arcade3d_set_velocity(actor, x, y, z);
    else if (strcmp(key, "gravity") == 0) wgf_arcade3d_set_gravity(actor, x);
    else if (strcmp(key, "max_fall") == 0) wgf_arcade3d_set_max_fall_speed(actor, x);
    else wgf_arcade3d_set_solid_mask(actor, (int)n[0]);
}

bool wgf_scene_file_enable_arcade3d(void)
{
    wgf_ecs_priv_scene_file_set_arcade(true, set);
    return true;
}
