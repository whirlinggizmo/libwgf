#ifndef WGF_LIGHT_H
#define WGF_LIGHT_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_color.h"
#include "wgf_actor.h"
#include "wgf_vec2.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A light: an actor that lights the layer it is on (wgf_layer3d.h).
 *
 * Place and aim it with the actor calls (wgf_actor_look_at). A light shines down its -z.
 *
 * - Lighting isn't implicit. A layer without lights or ambient light is black.
 * - Each model is lit by the up to 8 lights that reach it most, by their brightness and their
 *   falloff at its box. Point and spot lights whose range doesn't reach a model are skipped
 *   for it.
 * - A light shines while it is enabled (with every actor above it) and visible (wgf_actor.h).
 *   Hiding it turns it off, and leaves its children as they are, such as a lamp's bulb model
 *   under it.
 * - Parameters follow glTF's KHR_lights_punctual, and shading follows glTF's materials
 *   (wgf_material.h). So lights from glTF tools look the same here.
 * - Light colors are sRGB. Lighting happens in linear space.
 * - A white directional light of intensity pi (about 3) fully lights a white, rough,
 *   non-metal surface facing it.
 * - Point and spot lights fall off with the inverse square of distance. They fade smoothly to
 *   nothing at their range (0: no limit).
 * - Setters store values even where they don't apply to the light's type, such as a range on
 *   a directional light.
 * - Any light can cast shadows (below), turned on for each light.
 * - A model is lit by the 8 lights that reach it most, of the up to 256 of its layer that reach the
 *   camera's view. So give a point or spot light a range: one without a range reaches everything.
 *   A light that must not lose its place has a priority (wgf_light_set_priority). */
typedef enum wgf_light_type_t {
    WGF_LIGHT_TYPE_DIRECTIONAL = 0, /* direction only, infinitely far: the sun, the moon */
    WGF_LIGHT_TYPE_POINT = 1,       /* from a point, every way: a lamp, a torch */
    WGF_LIGHT_TYPE_SPOT = 2         /* from a point, in a cone down its -z: a flashlight */
} wgf_light_type_t;

/* Creates a white light of intensity 1, without a range limit, and a spot cone of pi/6 to pi/4.
 *
 * Returns 0 if `type` isn't a light type, or if there isn't room for another actor. */
WGF_API wgf_actor_t wgf_light_create(wgf_light_type_t type);
WGF_API wgf_light_type_t wgf_light_get_type(wgf_actor_t light);

/* Sets or gets the light's color (default: white). Alpha is ignored. */
WGF_API bool wgf_light_set_color(wgf_actor_t light, wgf_color_t color);
WGF_API wgf_color_t wgf_light_get_color(wgf_actor_t light);

/* Sets or gets how strong the light is: its color times this (default: 1).
 *
 * It is clamped to 0 or more. */
WGF_API bool wgf_light_set_intensity(wgf_actor_t light, float intensity);
WGF_API float wgf_light_get_intensity(wgf_actor_t light);

/* Sets or gets how much of the light's highlight shows on shiny surfaces, 0..1 (default: 1, all of it).
 *
 * The highlight is the light's reflection (specular); the rest of its light is unchanged. At 0 the
 * light costs less on every pixel it reaches: a hall of 100 lights took an integrated GPU a sixth less
 * time a frame with every light at 0, and a twelfth less with its torches alone at 1. A share between
 * them costs a little more than 1 does. So for many small lights, such as candles, use 0. A metal shows
 * nothing of a light but its highlight, so it is black under lights at 0.
 *
 * A model is drawn by one shader where every light that reaches it has all of its highlight, by another where
 * none has any, and by a third for a mix. So in a page, a light whose share is of another kind than those
 * already on a surface, such as an explosion's at 0 among lights at 1, has shaders built as it appears, one for
 * each kind of material it reaches. Give it the others' share, or build them ahead
 * (wgf_layer3d_prepare_shaders).
 *
 * It is clamped to 0..1. set_specular returns false for a number that isn't one. */
WGF_API bool wgf_light_set_specular(wgf_actor_t light, float amount);
WGF_API float wgf_light_get_specular(wgf_actor_t light);

/* Sets or gets the light's priority, any whole number (default: 0): which lights are taken first where
 * there are more than there is room for.
 *
 * - Lights of a higher priority are taken before those of a lower, whatever their strengths; among equal
 *   ones, as without it. That is so for the 8 that light a model, those that shadow it
 *   (wgf_model_set_max_shadows), the 16 that cast in a layer, and the 256 in view.
 * - So a player's own lamp at 1 lights what it reaches, however many torches are nearer.
 * - It doesn't extend a light's reach: a model outside its range isn't lit by it.
 * - Each light raised is one fewer place for the rest: a model that 8 raised lights reach isn't lit by a
 *   brighter one beside it. Raise few.
 *
 * set_priority returns false for an actor that isn't a light, and get_priority 0. */
WGF_API bool wgf_light_set_priority(wgf_actor_t light, int priority);
WGF_API int wgf_light_get_priority(wgf_actor_t light);

/* Sets or gets which models the light lights, as bits: the light layers it lights (default: -1, all of
 * them). It lights a model where its mask has a bit of the model's light layers
 * (wgf_model_set_light_layer).
 *
 * - The bits are as a collider's (wgf_collider_set_collision_layer and _mask), but one way: the light has a
 *   mask, and a model doesn't. To leave a layer out, clear its bit: `~2` lights all but layer 2.
 * - A model left out still casts the light's shadows on what it does light: a wall that a hero's lamp doesn't
 *   light still blocks it.
 * - A light doesn't count for a model it leaves out: it takes none of the places for the model's lights, or for
 *   those that shadow it, whatever its priority.
 * - The layer's ambient light and environment aren't lights, and light every model.
 *
 * Any number is accepted. set_light_mask returns false for an actor that isn't a light, and get_light_mask 0. */
WGF_API bool wgf_light_set_light_mask(wgf_actor_t light, int mask);
WGF_API int wgf_light_get_light_mask(wgf_actor_t light);

/* Sets or gets whether a light volume's bake has the light (wgf_light_volume.h; default: not).
 *
 * What is in the volume is lit by its cells once it is baked, and not by the light itself, so any number of still
 * lights, a hall's torches, costs what one does. Until the bake, and without a volume, it doesn't change anything. */
WGF_API bool wgf_light_set_baked(wgf_actor_t light, bool baked);
WGF_API bool wgf_light_is_baked(wgf_actor_t light);

/* Sets or gets how far a point or spot light reaches, in units (default: 0, unlimited).
 *
 * The light fades to nothing at its range. A range below 0 is clamped to 0. */
WGF_API bool wgf_light_set_range(wgf_actor_t light, float range);
WGF_API float wgf_light_get_range(wgf_actor_t light);

/* Sets or gets a spot light's cone, in radians from its direction.
 *
 * - Inside `inner`, the light is full.
 * - Past `outer`, there isn't any.
 * - Between them, it fades smoothly.
 *
 * These are glTF's innerConeAngle and outerConeAngle. `outer` is clamped to 0..pi/2, and
 * `inner` to 0..outer. The getter returns `inner` as x and `outer` as y. */
WGF_API bool wgf_light_set_spot_cone(wgf_actor_t light, float inner, float outer);
WGF_API wgf_vec2_t wgf_light_get_spot_cone(wgf_actor_t light);

/* Sets or gets whether the light casts shadows (default: off).
 *
 * A casting light draws what it can see into a depth map once a frame. Surfaces behind another
 * surface are then darkened. Shadows are off by default because a map costs a pass and its
 * memory.
 *
 * - Models cast and receive shadows (wgf_model_set_shadow_casting and
 *   wgf_model_set_shadow_receiving; both on by default). Their see-through parts don't cast
 *   anything.
 * - A point light casts every way from it, into six views that share its map. Each view a model is in
 *   draws the model once more, so its map costs more than a spot's. The model it hangs in, such as a
 *   lantern's, shadows it too, unless that model's casting is turned off.
 * - Up to 16 lights cast at once: those of the highest priority (wgf_light_set_priority), and among
 *   equals the first ones a layer's draw finds in its tree. Past that, a light lights the layer without
 *   shadowing it. Of them, a model is shadowed by the 4 that reach it
 *   most, or as many as it is set to (wgf_model_set_max_shadows).
 * - Each casting light has a map of its own, all of one size: 16 lights at 2048 take 256 MB of the
 *   GPU's memory.
 * - Shadows fall on the frame's first layer drawn with a casting light. A layer drawn after it
 *   (a HUD's) is lit without shadows.
 * - A model out of the camera's view still casts when its shadow reaches the view.
 * - In a page, the first light that casts on a surface, or the first of another type (a sun's among lamps), has
 *   shaders built as it appears: build them ahead with wgf_layer3d_prepare_shaders.
 *
 * Shadows are an optional part, enabled with wgf_app_enable_shadows (wgf_app.h). Until then,
 * turning casting on is refused (returns false, logged once). */
WGF_API bool wgf_light_set_shadow_casting(wgf_actor_t light, bool casting);
WGF_API bool wgf_light_is_shadow_casting(wgf_actor_t light);

/* Sets or gets how far the light's shadows reach, in units (default: 50).
 *
 * - A directional light covers that much of what the camera sees. It uses one map, fitted
 *   around the view and snapped to its texels (no cascades). So a shorter distance yields a
 *   sharper shadow.
 * - A spot light covers its cone out to this distance or its range, whichever is nearer.
 * - A point light covers every way from it, as far as a spot light does.
 *
 * set_shadow_distance returns false, and doesn't change anything, for a distance of 0 or less. */
WGF_API bool wgf_light_set_shadow_distance(wgf_actor_t light, float distance);
WGF_API float wgf_light_get_shadow_distance(wgf_actor_t light);

/* Sets or gets the size of the light's shadow map, in pixels each way (default: 2048).
 *
 * The size is clamped to 256..4096 and rounded down to a power of two. Bigger is sharper and
 * slower. The casting lights share one map, so they all receive the largest size any of them
 * requested. A point light's six views divide its map, each a third of the size across.
 * get_shadow_map_size returns the size the GPU allocates.
 *
 * set_shadow_map_size returns false for a size below 1. */
WGF_API bool wgf_light_set_shadow_map_size(wgf_actor_t light, int size);
WGF_API int wgf_light_get_shadow_map_size(wgf_actor_t light);

/* Sets or gets how much of the light a shadow blocks, 0..1 (default: 1, all of it).
 *
 * It is clamped to 0..1. */
WGF_API bool wgf_light_set_shadow_strength(wgf_actor_t light, float strength);
WGF_API float wgf_light_get_shadow_strength(wgf_actor_t light);

/* How a light's shadow edges are filtered: how many samples of its map a pixel takes. Each
 * sample is already blended across the map's four nearest texels by the GPU. */
typedef enum wgf_light_shadow_filter_t {
    WGF_LIGHT_SHADOW_FILTER_HARD = 0,  /* 1 sample: a sharp, stepped edge; the cheapest */
    WGF_LIGHT_SHADOW_FILTER_SOFT = 1,  /* 4 samples, a 2 x 2 grid: a soft edge, close to SOFTER's */
    WGF_LIGHT_SHADOW_FILTER_SOFTER = 2 /* 9 samples, a 3 x 3 grid: the softest edge, and the dearest */
} wgf_light_shadow_filter_t;

/* Sets or gets how the light's shadow edges are filtered (default: WGF_LIGHT_SHADOW_FILTER_SOFT).
 *
 * A blob's shadow (wgf_model_set_shadow_shape) is a scatter of the map's texels, which SOFT and SOFTER
 * blend into a soft edge; HARD shows it as a pattern.
 *
 * The samples are what a shadow costs each pixel it falls on beyond its math. On a phone's GPU,
 * 50 shadowed characters took about 2 ms a frame more at SOFTER than SOFT, and 3 ms less at
 * HARD. Each casting light keeps its own, so a sun can be soft and a small spot hard.
 *
 * A point light's shadows are always 4 samples, apart by none of it, half a texel, or a whole one.
 *
 * set_shadow_filter returns false, and doesn't change anything, for a value not in
 * wgf_light_shadow_filter_t. */
WGF_API bool wgf_light_set_shadow_filter(wgf_actor_t light, wgf_light_shadow_filter_t filter);
WGF_API wgf_light_shadow_filter_t wgf_light_get_shadow_filter(wgf_actor_t light);

/* Sets or gets a color mixed into what a shadow leaves behind (default: black, nothing added).
 *
 * It is scaled by how deep the shadow is. Use it to stylize shadows, as blue or warm ones. */
WGF_API bool wgf_light_set_shadow_color(wgf_actor_t light, wgf_color_t color);
WGF_API wgf_color_t wgf_light_get_shadow_color(wgf_actor_t light);

/* Sets or gets the depth offsets that keep a surface from shadowing itself, in shadow-map
 * texels (default: 1 and 4).
 *
 * - `constant` always applies.
 * - `slope` is scaled by how steeply the surface faces away from the light.
 *
 * Too little bias and lit surfaces stripe ("shadow acne"). Too much, and a shadow creeps away
 * from its caster.
 *
 * get_shadow_bias returns `constant` as x and `slope` as y. set_shadow_bias returns false, and
 * doesn't change anything, if either is negative. */
WGF_API bool wgf_light_set_shadow_bias(wgf_actor_t light, float constant, float slope);
WGF_API wgf_vec2_t wgf_light_get_shadow_bias(wgf_actor_t light);

#ifdef __cplusplus
}
#endif

#endif
