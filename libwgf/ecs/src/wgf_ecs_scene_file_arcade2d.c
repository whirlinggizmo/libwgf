#include <string.h>

#include "wgf_arcade2d.h"
#include "wgf_component.h"
#include "wgf_scene_file.h"

#include "wgf_ecs_scene_file_priv.h"

/* A scene file's 2D arcade bodies: its arcade2d lines, applied by the body's calls, which install its
 * system.
 *
 * A file of its own, linked by wgf_scene_file_enable_arcade2d alone, which passes the scene file its
 * one function: an application that loads scene files without calling it doesn't link the body. */

static void set(wgf_actor_t actor, wgf_component_t component, const char *key, const double *n)
{
    const float x = (float)n[0], y = (float)n[1];
    (void)component;
    if (strcmp(key, "size") == 0) wgf_arcade2d_set_size(actor, x, y);
    else if (strcmp(key, "velocity") == 0) wgf_arcade2d_set_velocity(actor, x, y);
    else if (strcmp(key, "gravity") == 0) wgf_arcade2d_set_gravity(actor, x);
    else if (strcmp(key, "max_fall") == 0) wgf_arcade2d_set_max_fall_speed(actor, x);
    else wgf_arcade2d_set_solid_mask(actor, (int)n[0]);
}

bool wgf_scene_file_enable_arcade2d(void)
{
    wgf_ecs_priv_scene_file_set_arcade(false, set);
    return true;
}
