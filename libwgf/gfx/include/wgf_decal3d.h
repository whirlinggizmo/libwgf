#ifndef WGF_DECAL3D_H
#define WGF_DECAL3D_H

#include <stdbool.h>

#include "wgf_actor.h"
#include "wgf_api.h"
#include "wgf_color.h"
#include "wgf_texture.h"
#include "wgf_vec3.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A 3D decal: a picture laid on the surfaces inside a box, such as blood and scorch marks on a floor, a
 * spell's marker, or a crack in a wall.
 *
 * The box is around its actor. The picture is seen from above it, along its y axis, and laid down onto what is
 * in the box: its top toward -z, its right toward +x, as on a plane mesh. So a decal placed on a floor, without
 * a turn, lies on it. To lay one on a wall, turn it so that its y axis points out of the wall.
 *
 * - It is laid on the models of its layer that are lit (PBR), each a decal's mask lights on
 *   (wgf_decal3d_set_decal_mask), and by the layer's mode (wgf_layer3d_set_decal_mode): at FULL, characters
 *   too, moving or not. Unlit models, sprites, and particles don't have any.
 * - It changes the surface before it is lit, so the lights and shadows fall on both alike, and the bumps of a
 *   stone floor still show through blood.
 * - It fades near the top and the bottom of its box, and on what is steep to it: a decal on a floor doesn't
 *   climb the wall beside it.
 * - Where decals overlap, the one later in the layer's tree is on top.
 * - A model shows 8 at most, the last that reach it (wgf_model_set_max_decals). So a floor in pieces shows more
 *   than one that is a single mesh.
 * - It doesn't hide anything, cast a shadow, or stop a ray. Only what it is on costs more to draw.
 *
 * Decals are actors (wgf_actor.h): place, parent, and destroy them with the actor calls. A decal under a joint
 * of a character moves with it. */

/* Creates a decal 1 by 1 by 1 of `texture`, whose alpha is how much it covers. Its mask is every layer, its tint
 * white, and it has neither bumps, a roughness, nor a light of its own. A decal of texture 0 is plain, its tint's
 * color. Until its texture is READY it isn't drawn.
 *
 * Decals are an optional part, enabled with wgf_app_enable_decals (wgf_app.h).
 *
 * Returns 0 if decals aren't enabled (logged once), or there isn't room for another actor. */
WGF_API wgf_actor_t wgf_decal3d_create(wgf_texture_t texture);

/* Sets or gets the picture. It is drawn at 1024 by 1024 at most, whatever its size, and a layer can show 64
 * different pictures at once, normal maps counted (past them a decal isn't drawn, logged once). A texture view
 * can't be one. set_texture returns false for a handle that isn't a texture, and accepts 0. */
WGF_API bool wgf_decal3d_set_texture(wgf_actor_t decal, wgf_texture_t texture);
WGF_API wgf_texture_t wgf_decal3d_get_texture(wgf_actor_t decal);

/* Sets or gets the box's size: `width` along x, `height` along y, and `depth` along z (default: 1 each). The
 * height is how far above and below its actor it reaches: enough for the ground's rises, and less than a room.
 * The setter returns false, and doesn't change anything, unless each is above 0 and finite. */
WGF_API bool wgf_decal3d_set_size(wgf_actor_t decal, float width, float height, float depth);
WGF_API wgf_vec3_t wgf_decal3d_get_size(wgf_actor_t decal);

/* Sets or gets the color the picture is multiplied by (default: white). Its alpha is how much the decal covers:
 * to fade one out, take it to 0. */
WGF_API bool wgf_decal3d_set_tint(wgf_actor_t decal, wgf_color_t color);
WGF_API wgf_color_t wgf_decal3d_get_tint(wgf_actor_t decal);

/* Sets or gets a normal map for the decal (default: 0, none), as glTF's: its bumps are added to the surface's
 * own, as far as the picture covers. Until it is READY the decal is drawn without. */
WGF_API bool wgf_decal3d_set_normal_texture(wgf_actor_t decal, wgf_texture_t texture);
WGF_API wgf_texture_t wgf_decal3d_get_normal_texture(wgf_actor_t decal);

/* Sets or gets how rough the surface is where the decal covers it, 0..1: 0.1 is wet, 0.9 is dry (default: -1,
 * as rough as the surface is). It is clamped to 1, and any number below 0 is -1. set_roughness returns false for
 * a number that isn't one. */
WGF_API bool wgf_decal3d_set_roughness(wgf_actor_t decal, float roughness);
WGF_API float wgf_decal3d_get_roughness(wgf_actor_t decal);

/* Sets or gets the light the decal gives off (default: none, an intensity of 0): the picture's color times
 * `color` times `intensity`, whatever light falls on it, such as a spell's marker in the dark. Past 1 it is
 * brighter than white, and glows where the layer has bloom (wgf_layer3d_set_bloom). It doesn't light anything
 * else. The intensity is clamped to 0 or more; the color's alpha is ignored. */
WGF_API bool wgf_decal3d_set_emissive(wgf_actor_t decal, wgf_color_t color, float intensity);
WGF_API wgf_color_t wgf_decal3d_get_emissive_color(wgf_actor_t decal);
WGF_API float wgf_decal3d_get_emissive_intensity(wgf_actor_t decal);

/* Sets or gets which models the decal is laid on, as bits: their decal layers (default: -1, all of them). It is
 * laid on a model where its mask has a bit of the model's (wgf_model_set_decal_layer), as a light lights one
 * (wgf_light_set_light_mask). To keep a floor's blood off the characters who walk over it, put them on layer 2,
 * and give the blood `~2`. */
WGF_API bool wgf_decal3d_set_decal_mask(wgf_actor_t decal, int mask);
WGF_API int wgf_decal3d_get_decal_mask(wgf_actor_t decal);

#ifdef __cplusplus
}
#endif

#endif
