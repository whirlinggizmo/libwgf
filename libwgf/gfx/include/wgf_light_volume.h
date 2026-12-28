#ifndef WGF_LIGHT_VOLUME_H
#define WGF_LIGHT_VOLUME_H

#include <stdbool.h>

#include "wgf_actor.h"
#include "wgf_api.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A light volume: a box of a 3D layer whose still lights are baked, so that many of them cost what one does. The
 * torches of a dungeon, the lamps of a street.
 *
 * Its box is divided into cells. A bake adds up the light that arrives in each from the lights set to be baked
 * (wgf_light_set_baked), and which way it comes. What is in the box is then lit by the cell it is in, and not by
 * those lights, whatever their number:
 *
 *     volume = wgf_light_volume_create(40, 4, 32, 0.5f);
 *     wgf_actor_set_position(volume, 0, 2, 0);
 *     wgf_actor_set_parent(volume, layer);
 *     wgf_light_set_baked(torch, true);
 *     ...
 *     wgf_light_volume_bake(volume);    the level's files loaded, and everything in its place
 *
 * - It lights models, characters among them, with PBR materials, and custom shaders that call wgf_lit (wgf.glsl).
 *   A baked light doesn't take one of a model's 8 places. What is lit in another way, particles and sprites, and
 *   what is outside the box, is lit by the light itself, as before.
 * - Walls stop the light: the models that cast shadows (wgf_model_set_shadow_casting) stop it, as they stand at the
 *   bake, but skinned ones and see-through parts. Such shadows are soft, about a cell across.
 * - The light is as it was at the bake. A baked light that is moved, dimmed, hidden, or destroyed later still
 *   lights the box as before, until the next bake; so does one no longer set to be baked. Leave a light that moves
 *   or flickers live.
 * - A thing that baked lights of different colors reach from different sides has their mix on every side, not each
 *   color on its own. A floor or a wall still has the color of what is near each part of it.
 * - A baked light has no highlight, and doesn't cast a shadow of a character. A metal is lit as if it were rough.
 * - A light that is close to a surface, such as a candle on the floor, lights a softer pool than it does live: use
 *   smaller cells, or leave it live.
 * - The box is along the world's axes, around the actor: a turn or a scale doesn't change it. A model is lit by the
 *   volume its middle is in, or else the first that it reaches. Up to 8 volumes light a layer.
 *
 * A volume is an actor (wgf_actor.h): place, parent, and destroy it with the actor calls. Without it, destroyed or
 * hidden, its lights light what was in it by themselves again. It takes 16 bytes a cell on the GPU, and as many beside
 * it, so 40 by 4 by 32 meters in half-meter cells take 640 KB of each. */

/* Creates a light volume `width` by `height` by `depth` (x, y, z), in cells of `cell` at most, each in units of the
 * layer. It doesn't light anything until it is baked.
 *
 * Half a meter is a good cell for rooms: a wall thinner than a cell lets some light through. Halving the cell takes 8
 * times the memory and the time to bake.
 *
 * Returns 0 for a size or a cell that isn't above 0 and finite, for more than 256 cells along a side (each logged),
 * or if there isn't room for another actor. */
WGF_API wgf_actor_t wgf_light_volume_create(float width, float height, float depth, float cell);

/* Bakes the volume: the lights of its layer set to be baked that shine now, each as it is now, stopped by the models as
 * they stand. Called again, it is baked anew.
 *
 * - It is done when it returns, which takes a while: a second or so for a hall of 90 lights and 40,000 cells. So call
 *   it behind a loading screen, once the files are loaded (wgf_resource_get_pending_count).
 * - Bake before wgf_layer3d_prepare_shaders, which builds the shaders for what is in a baked volume.
 * - A light whose mask leaves layers out (wgf_light_set_light_mask) isn't baked, but stays live.
 * - Without any light to bake, the volume doesn't light anything, as before its first bake.
 *
 * Returns false, and doesn't change anything, for an actor that isn't a light volume; and, logged, if it isn't on a 3D
 * layer, if a model that would stop light is still loading, or if the GPU can't draw with it. */
WGF_API bool wgf_light_volume_bake(wgf_actor_t volume);

#ifdef __cplusplus
}
#endif

#endif
