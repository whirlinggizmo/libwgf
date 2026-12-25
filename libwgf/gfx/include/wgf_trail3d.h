#ifndef WGF_TRAIL3D_H
#define WGF_TRAIL3D_H

#include <stdbool.h>

#include "wgf_actor.h"
#include "wgf_api.h"
#include "wgf_color.h"
#include "wgf_material.h"
#include "wgf_vec3.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A 3D trail: the ribbon a moving edge leaves behind it, such as a sword's as it is swung.
 *
 * The edge is the line between two points in the trail's own space, which move with its actor: a
 * blade's base and its tip. Give the trail a parent that moves, such as the joint of a character's
 * hand. While it emits, the ribbon stays in the layer where the edge passed, and each part of it
 * fades out over the trail's life.
 *
 * - The edge is read as its layer is drawn, so it is where the hand is drawn, animation and all.
 * - The ribbon curves between frames, so a fast swing doesn't have corners.
 * - It is unlit, and drawn from both sides. The models in front of it hide it, and it doesn't hide
 *   anything. It doesn't cast a shadow, and isn't culled.
 * - It is advanced once a frame, by the frame's time. It isn't advanced while it, or an actor above
 *   it, is disabled or paused.
 * - A frame its layer isn't drawn in, or it is hidden in, ends the ribbon there: the next part isn't
 *   joined to it.
 * - The ribbon goes with the trail as it is destroyed.
 *
 * Trails are actors (wgf_actor.h): place, parent, and destroy them with the actor calls. */

/* Creates a trail that doesn't emit yet: its edge is from (0, 0, 0) to (0, 1, 0), its life 0.2
 * seconds, and its color white, fading to a transparent white, drawn added (ADD).
 *
 * Trails are an optional part, enabled with wgf_app_enable_trails (wgf_app.h).
 *
 * Returns 0 if trails aren't enabled (logged once), or there isn't room for another actor. */
WGF_API wgf_actor_t wgf_trail3d_create(void);

/* Sets or gets the edge that leaves the ribbon: its two ends, in the trail's own space.
 *
 * The setter returns false, and doesn't change anything, if a number isn't finite. */
WGF_API bool wgf_trail3d_set_edge(wgf_actor_t trail, float start_x, float start_y, float start_z, float end_x,
                                  float end_y, float end_z);
WGF_API wgf_vec3_t wgf_trail3d_get_edge_start(wgf_actor_t trail);
WGF_API wgf_vec3_t wgf_trail3d_get_edge_end(wgf_actor_t trail);

/* Sets or gets whether the edge leaves a ribbon as it moves (default: off).
 *
 * Turned off, what it has left still fades out. Turned on again, it starts another ribbon, which
 * isn't joined to the last. */
WGF_API bool wgf_trail3d_set_emitting(wgf_actor_t trail, bool emitting);
WGF_API bool wgf_trail3d_is_emitting(wgf_actor_t trail);

/* Sets or gets the seconds each part of the ribbon lasts (default: 0.2).
 *
 * The setter returns false, and doesn't change anything, for a life that isn't above 0 and finite. */
WGF_API bool wgf_trail3d_set_life(wgf_actor_t trail, float seconds);
WGF_API float wgf_trail3d_get_life(wgf_actor_t trail);

/* Sets or gets the ribbon's color: `start` where the edge is now, blended to `end` where it is
 * about to go (default: white, to a transparent white). */
WGF_API bool wgf_trail3d_set_color(wgf_actor_t trail, wgf_color_t start, wgf_color_t end);
WGF_API wgf_color_t wgf_trail3d_get_start_color(wgf_actor_t trail);
WGF_API wgf_color_t wgf_trail3d_get_end_color(wgf_actor_t trail);

/* Sets or gets how the ribbon is drawn over what is behind it (default: ADD).
 *
 * - ADD glows: its color is added, by its alpha, after everything see-through.
 * - BLEND covers: it is drawn among the see-through models, sorted by where the trail is.
 *
 * The setter returns false, and doesn't change anything, for another mode. */
WGF_API bool wgf_trail3d_set_alpha_mode(wgf_actor_t trail, wgf_alpha_mode_t mode);
WGF_API wgf_alpha_mode_t wgf_trail3d_get_alpha_mode(wgf_actor_t trail);

/* Removes the ribbon at once, such as when what the trail is on is put somewhere else. The next part
 * isn't joined to it. */
WGF_API bool wgf_trail3d_clear(wgf_actor_t trail);

#ifdef __cplusplus
}
#endif

#endif /* WGF_TRAIL3D_H */
