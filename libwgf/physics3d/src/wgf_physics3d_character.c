#include "wgf_physics3d.h"

#include "wgf_physics3d_enable_priv.h"
#include "wgf_physics3d_jolt_priv.h"
#include "wgf_physics3d_priv.h"

/* Characters enabled (wgf_app_enable_characters): the hooks physics3d reaches Jolt's
 * CharacterVirtual through, set by the enable, the one reference to this file. */

static const wgf_physics3d_priv_characters_t characters = {
    wgf_physics3d_priv_jolt_character_create, wgf_physics3d_priv_jolt_character_destroy,
    wgf_physics3d_priv_jolt_character_update, wgf_physics3d_priv_jolt_character_set_pose,
    wgf_physics3d_priv_jolt_character_ground, wgf_physics3d_priv_jolt_character_set_in_world};

void wgf_physics3d_priv_enable_characters(void)
{
    wgf_physics3d_priv_set_characters(&characters);
}
