#ifndef WGF_LAYER3D_H
#define WGF_LAYER3D_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_color.h"
#include "wgf_actor.h"
#include "wgf_environment.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A 3D layer: the root of a 3D tree, seen through a 3D camera (wgf_camera3d.h).
 *
 * It is lit by its lights (wgf_light.h) and its ambient light.
 *
 * It draws when requested, in order with the frame's other draws. For example: a backdrop 2D
 * layer, then this layer, then a HUD 2D layer over it. It draws into the presentation's
 * visible area (wgf_presentation.h), under the clip.
 *
 * A 3D layer is an actor (wgf_actor.h). Its own transform moves every actor in it. It is
 * always a root, and wgf_actor_destroy ends it. Space is right-handed, with y up.
 *
 * Lighting isn't implicit. A new layer doesn't have lights or ambient light, so its lit
 * models are black until it has some. Lighting happens in linear space, and is tone mapped
 * to the screen. */

/* How a layer's lit colors map to the screen.
 *
 * Lighting can exceed what a screen shows. Tone mapping rolls off highlights instead of
 * clipping them. */
typedef enum wgf_layer3d_tonemap_t {
    WGF_LAYER3D_TONEMAP_NONE = 0,    /* clips */
    WGF_LAYER3D_TONEMAP_NEUTRAL = 1, /* Khronos PBR Neutral: preserves colors until highlights roll off (the default) */
    WGF_LAYER3D_TONEMAP_ACES = 2     /* filmic: more contrast, and highlights shift toward white */
} wgf_layer3d_tonemap_t;

/* Creates a 3D layer, without a camera or ambient light, and with NEUTRAL tone mapping
 * at an exposure of 0.
 *
 * Returns 0 if there isn't room for another actor. */
WGF_API wgf_actor_t wgf_layer3d_create(void);

/* Draws the layer into this frame, through its camera.
 *
 * It draws, in order:
 * - Its opaque models.
 * - Its 3D shapes (wgf_shape3d.h).
 * - Its see-through models, back to front. A model is see-through if it has a BLEND material,
 *   or a tint with alpha below 255.
 *
 * All are depth tested against each other, and against the frame's 3D drawn before them. Each
 * model is lit by the up to 8 lights that reach it most.
 *
 * Outside a frame, or without a camera, it doesn't do anything. */
WGF_API void wgf_layer3d_draw(wgf_actor_t layer);

/* Draws the layer as wgf_layer3d_draw does, but through `camera` in place of its own.
 *
 * The layer's own camera is left as it is. Use it for a second view of the same layer, such as
 * a mirror or a minimap drawn into a render target (wgf_render_begin_target).
 *
 * The frame's shadows are fit around one view: the first drawn on the screen, or else the
 * first drawn. The layer's other views are shaded with those shadows where they reach.
 *
 * Doesn't do anything if `camera` isn't a 3D camera, or outside a frame. */
WGF_API void wgf_layer3d_draw_with(wgf_actor_t layer, wgf_actor_t camera);

/* Sets or gets the camera the layer is seen through (default: 0, none, so the layer isn't drawn).
 *
 * It can be a 3D camera anywhere, on this layer or not. A camera that is destroyed leaves the
 * layer without one.
 *
 * set_camera returns false if `camera` isn't a 3D camera. */
WGF_API bool wgf_layer3d_set_camera(wgf_actor_t layer, wgf_actor_t camera);
WGF_API wgf_actor_t wgf_layer3d_get_camera(wgf_actor_t layer);

/* Returns the actor on this layer named `name`, as wgf_layer2d_find_actor does.
 *
 * It looks the name up in an index, never by walking the tree.
 *
 * Returns 0 if there isn't an actor with that name, if `layer` isn't a 3D layer, or if the name
 * is shared (warned). */
WGF_API wgf_actor_t wgf_layer3d_find_actor(wgf_actor_t layer, const char *name);

/* Returns the nearest actor on this layer that a ray meets.
 *
 * - pick casts the ray from the screen's point (x, y), in logical pixels (where the pointer
 *   is, wgf_mouse.h), through the layer's camera. It constructs the ray as
 *   wgf_camera3d_screen_to_origin and wgf_camera3d_screen_to_direction do.
 * - pick_ray casts any ray, from its origin along its direction. The direction need not be a
 *   unit vector.
 *
 * What can be hit:
 * - A model, by its triangles as it is drawn now. Its box is tested first. A skinned model is
 *   tested in its pose this frame, without a box test first.
 * - A glTF file's node, which is reported as its file's root (the model wgf_model_create
 *   created).
 * - A 3D shape's cube or sphere.
 *
 * An actor that isn't enabled isn't hit, and neither is any actor under it. An actor that
 * isn't visible, or isn't pickable (wgf_actor_set_pickable), allows the ray through. Its
 * children can still be hit. A MASK or BLEND part is hit wherever it is drawn at all,
 * including its see-through texels.
 *
 * The hit goes into `hit`, your array, as many values as fit in `hit_count`. Pass NULL and 0
 * for none. The layout is wgf_collide3d.h's ray hit:
 * - 0, 1, 2: the surface's normal there, a unit vector facing the ray.
 * - 3: zero.
 * - 4, 5, 6: the point, in the layer's space.
 * - 7: how far along the ray, in lengths of its direction. For a point on the screen, it is in
 *   units from the camera's near plane.
 *
 * All values are 0 after a miss.
 *
 * Returns the actor hit. Returns 0 if:
 * - The ray doesn't hit anything.
 * - `layer` isn't a 3D layer.
 * - The layer doesn't have a camera (pick only).
 * - The direction is 0, or not finite (pick_ray only).
 *
 * It works outside a frame, with the layer as it is placed now. */
WGF_API wgf_actor_t wgf_layer3d_pick(wgf_actor_t layer, float x, float y, float *hit, int hit_count);
WGF_API wgf_actor_t wgf_layer3d_pick_ray(wgf_actor_t layer, float ox, float oy, float oz, float dx, float dy, float dz,
                                         float *hit, int hit_count);

/* Sets or gets the ambient light: light that reaches everything evenly, from no direction
 * (default: none, an intensity of 0).
 *
 * It is `color` times `intensity`. The intensity is clamped to 0 or more. Alpha is ignored. */
WGF_API bool wgf_layer3d_set_ambient(wgf_actor_t layer, wgf_color_t color, float intensity);
WGF_API wgf_color_t wgf_layer3d_get_ambient_color(wgf_actor_t layer);
WGF_API float wgf_layer3d_get_ambient_intensity(wgf_actor_t layer);

/* Sets or gets the layer's tone mapping, and its exposure in stops (EV) (default: NEUTRAL,
 * 0).
 *
 * An exposure of +1 doubles the brightness.
 *
 * set_tonemap returns false if `tonemap` isn't a tone mapping. */
WGF_API bool wgf_layer3d_set_tonemap(wgf_actor_t layer, wgf_layer3d_tonemap_t tonemap, float exposure);
WGF_API wgf_layer3d_tonemap_t wgf_layer3d_get_tonemap(wgf_actor_t layer);
WGF_API float wgf_layer3d_get_exposure(wgf_actor_t layer);

/* Sets or gets an environment (wgf_environment.h) that lights the layer's PBR models (default:
 * none).
 *
 * It lights them as well as the layer's lights and ambient light. It provides soft light from all
 * around, and reflections that are sharp or blurred by each surface's roughness, darkened by
 * its occlusion.
 *
 * - `intensity` scales it. 1 is as the image is. It is clamped to 0 or more.
 * - `rotation` turns it about +y, in radians.
 * - An `environment` of 0 removes it.
 *
 * The layer retains a reference of its own. An environment that isn't READY doesn't light
 * anything until it is.
 *
 * set_environment returns false if `environment` isn't an environment. */
WGF_API bool wgf_layer3d_set_environment(wgf_actor_t layer, wgf_environment_t environment, float intensity,
                                         float rotation);
WGF_API wgf_environment_t wgf_layer3d_get_environment(wgf_actor_t layer);
WGF_API float wgf_layer3d_get_environment_intensity(wgf_actor_t layer);
WGF_API float wgf_layer3d_get_environment_rotation(wgf_actor_t layer);

/* Sets or gets an environment drawn behind everything the layer draws, as a sky (default:
 * none).
 *
 * It is drawn before the layer's models, where the frame's 3D drawn before it isn't
 * nearer. It is tone mapped as the layer is.
 *
 * - If it is the same environment as the layer's, it uses the layer's environment intensity
 *   and rotation. Otherwise it is drawn at intensity 1, unturned.
 * - `blur` runs from 0, sharp, to 1, fully blurred (clamped).
 * - An `environment` of 0 removes it.
 *
 * The layer retains a reference of its own. An environment that isn't READY doesn't draw anything
 * until it is.
 *
 * set_background returns false if `environment` isn't an environment. */
WGF_API bool wgf_layer3d_set_background(wgf_actor_t layer, wgf_environment_t environment, float blur);
WGF_API wgf_environment_t wgf_layer3d_get_background(wgf_actor_t layer);
WGF_API float wgf_layer3d_get_background_blur(wgf_actor_t layer);

/* Sets or gets whether the layer skips models the camera can't see (default: on).
 *
 * Before a model is drawn, the box around it, as it is placed now, is tested against the
 * camera's view. The box is grown a little against rounding. The test is far cheaper than
 * drawing the model.
 *
 * Turn it off to draw every model, for example when checking whether a model's bounds are
 * right. */
WGF_API bool wgf_layer3d_set_culling(wgf_actor_t layer, bool culling);
WGF_API bool wgf_layer3d_is_culling(wgf_actor_t layer);

/* Sets or gets whether the depth buffer is cleared before the layer draws (default: off).
 *
 * Its models then draw over the 3D drawn before it in the frame, whatever their distance: a
 * held weapon on a layer of its own, with its own camera and lights, over the world, so the
 * barrel doesn't sink into a wall the camera walks up to. It is wgf_render_clear_depth's
 * clear, at the start of each of the layer's draws (wgf_layer3d_draw and _draw_with), under
 * the clip.
 *
 * At a 3D scale (wgf_render_set_3d_scale), each view is drawn into a target of its own
 * already, so layers don't hide each other's models then either way. */
WGF_API bool wgf_layer3d_set_depth_cleared(wgf_actor_t layer, bool cleared);
WGF_API bool wgf_layer3d_is_depth_cleared(wgf_actor_t layer);

#ifdef __cplusplus
}
#endif

#endif
