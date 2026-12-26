#ifndef WGF_GFX_ANIMATION_PRIV_H
#define WGF_GFX_ANIMATION_PRIV_H

#include <stdbool.h>

#include "mesh/wgf_gfx_mesh_record_priv.h"
#include "wgf_actor.h"
#include "wgf_quat.h"
#include "wgf_vec3.h"

/* What the animation player (wgf_gfx_animation.c) shares with root motion (wgf_gfx_root_motion.c). */

/* A node posed: its place, turn, and scale in its parent's space. */
typedef struct wgf_gfx_priv_trs_t {
    wgf_vec3_t position;
    wgf_quat_t rotation;
    wgf_vec3_t scale;
} wgf_gfx_priv_trs_t;

/* A channel's value at `t` into `out`: three numbers, or a rotation's four. `hint`: the key the last
 * was found at, -1 at first. */
void wgf_gfx_priv_animation_sample(const wgf_gfx_priv_mesh_channel_t *c, float t, float out[4], int *hint);

/* Hold the root of a tree of `record`'s nodes, posed by `clip` of the file `clips` in `out`, in place:
 * `moved`, the nodes the clips move, and `map`, the clips' file's nodes to the tree's (NULL: the same). */
typedef void (*wgf_gfx_priv_hold_root_t)(const wgf_gfx_priv_mesh_record_t *record, const unsigned char *moved,
                                         const int *map, wgf_gfx_priv_mesh_record_t *clips,
                                         const wgf_gfx_priv_mesh_animation_t *clip, wgf_gfx_priv_trs_t *out);

/* wgf_model_set_root_motion_held, with what holds it. */
bool wgf_gfx_priv_animation_hold_root(wgf_actor_t model, bool held, wgf_gfx_priv_hold_root_t hold);

#endif /* WGF_GFX_ANIMATION_PRIV_H */
