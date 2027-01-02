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

/* How a layer's decals are drawn (wgf_decal3d.h, wgf_layer3d_set_decal_mode). */
typedef enum wgf_decal_mode_t {
    WGF_DECAL_MODE_NONE = 0,   /* they aren't */
    WGF_DECAL_MODE_SIMPLE = 1, /* a piece of the surface cut out and drawn over it: for a weaker GPU */
    WGF_DECAL_MODE_FULL = 2    /* a part of the surface's own lighting (the default) */
} wgf_decal_mode_t;

/* What may change on a layer, for wgf_layer3d_prepare_shaders: combined with |. */
typedef enum wgf_layer3d_change_flag_t {
    WGF_LAYER3D_CHANGE_NONE = 0,       /* nothing: what it requires as it is */
    WGF_LAYER3D_CHANGE_HIGHLIGHTS = 1, /* lights of another share of their highlight (wgf_light_set_specular) */
    WGF_LAYER3D_CHANGE_SHADOWS = 2,    /* a first light that casts, of any type, or the last of them gone */
    WGF_LAYER3D_CHANGE_DECALS = 4,     /* a first decal on a model (wgf_decal3d.h, at FULL) */
    WGF_LAYER3D_CHANGE_FOG = 8         /* the first of its fogs enabled, or the last disabled */
} wgf_layer3d_change_flag_t;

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

/* Builds ahead the shaders the layer's models require, so that none is built as something first appears, which
 * in a page can stop a frame for tens of milliseconds, and on a phone for longer.
 *
 * - They are those of every model in the layer: out of view, hidden, and disabled ones too. A model whose mesh
 *   is PENDING isn't counted yet, so call it once the files are loaded.
 * - They are what could be required, wherever things stand and move, so more than one view requires. Set the
 *   limits a model has first, as fewer are built for it: without decals (wgf_model_set_max_decals at 0, or on
 *   other layers than the decals), or without shadows (wgf_model_set_max_shadows at 0, or not receiving them).
 * - `flags` states what may change later, WGF_LAYER3D_CHANGE_* flags combined, and the shaders for that are
 *   built too. Each multiplies them, by up to 3 for the highlights, 4 for the shadows, and 2 each for the decals
 *   and the fog: so name what the game does, not all of them.
 * - Shadows and decals are prepared only where they are enabled (wgf_app.h).
 * - They are built over the next frames, within the load budget (wgf_resource_set_load_budget), and
 *   wgf_render_get_waiting_count returns how many are left.
 *
 * Returns how many are to be built that weren't: 0 where all are there, for a handle that isn't a 3D layer, and
 * before gfx runs. */
WGF_API int wgf_layer3d_prepare_shaders(wgf_actor_t layer, unsigned int flags);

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

/* How a layer's models are lit: wgf_layer3d_set_lighting. */
typedef enum wgf_layer3d_lighting_t {
    WGF_LAYER3D_LIGHTING_PER_MODEL = 0, /* each model by the lights that reach it most */
    WGF_LAYER3D_LIGHTING_PER_PIXEL = 1, /* each pixel by the lights that reach it most */
} wgf_layer3d_lighting_t;

/* Sets or gets how the layer's models are lit (default: WGF_LAYER3D_LIGHTING_PER_MODEL).
 *
 * WGF_LAYER3D_LIGHTING_PER_MODEL: a model is lit by the 8 lights that reach it most. Where more than 8 reach a floor
 * made in pieces, a light may end in a straight line at a piece's border.
 *
 * WGF_LAYER3D_LIGHTING_PER_PIXEL: the view is divided into small cells, and each pixel is lit by the 8 lights that
 * reach its cell most, so a light doesn't end at a model's border, and many models can share a draw whatever lights
 * reach them. Where more than 8 overlap, the weakest may end at a cell's border, a fainter line;
 * wgf_model_set_max_lights allows up to 16, with which it is fainter still. It costs some CPU time a frame, in
 * proportion to the lights in view and to what they reach. Whether a pixel costs the GPU more or less depends on the
 * GPU and the scene, so time it where it is to run. A model's own limits (wgf_model_set_max_lights,
 * wgf_model_set_max_shadows) are then its pixels'. Emitters, trails, and shapes are lit as they are per model.
 *
 * set_lighting returns false if `lighting` isn't a wgf_layer3d_lighting_t. */
WGF_API bool wgf_layer3d_set_lighting(wgf_actor_t layer, wgf_layer3d_lighting_t lighting);
WGF_API wgf_layer3d_lighting_t wgf_layer3d_get_lighting(wgf_actor_t layer);

/* Sets or gets how the layer's decals are drawn (default: WGF_DECAL_MODE_FULL), a game's quality to choose.
 *
 * At FULL a decal is lit as the surface is, with its own roughness and bumps: blood can be wet. Each pixel of a
 * model that decals reach costs more, whether it is under one or not.
 *
 * At SIMPLE a decal darkens and colors what is drawn under it, and adds its own light. It has the surface's light
 * and shadows, and costs little. Its roughness and normal map aren't used, skinned models don't show any, and a
 * model isn't limited to 8. One that moves each frame, or is on something that does, costs CPU time in proportion
 * to the triangles under it.
 *
 * set_decal_mode returns false if `mode` isn't a wgf_decal_mode_t. */
WGF_API bool wgf_layer3d_set_decal_mode(wgf_actor_t layer, wgf_decal_mode_t mode);
WGF_API wgf_decal_mode_t wgf_layer3d_get_decal_mode(wgf_actor_t layer);

/* Sets or gets the layer's bloom: how strong the glow around its bright parts is (default: 0, none), such as
 * flames, sparks, and the highlights on metal.
 *
 * - Light past the threshold (wgf_layer3d_set_bloom_threshold) is spread around it, times `strength`, and
 *   added to the picture, which is otherwise as it is without. 0.5 is a rim on what is very bright; 1 to 2
 *   is a haze around a torch.
 * - What glows is lit brighter than white, before the tone mapping: by a strong light, an exposure, or a
 *   material whose "emissive" is past 1. So do ADD particles, sprites, and trails where their colors add up past
 *   white. White text, a white marker, and a see-through model's own highlights don't.
 * - A lamp glows in its light's color, though it is shown nearly white. Without tone mapping it glows as it is
 *   shown, cut at white.
 * - It is the layer's alone: 2D, the UI, and other layers don't glow.
 * - A layer with bloom or grading (below) is drawn into an image of its own first, which costs the GPU time by
 *   its pixels, whatever is on the layer: a smaller 3D scale (wgf_render_set_3d_scale) lowers it, and most
 *   of it is multisampling's (WGF_WINDOW_FLAG_MSAA), paid for twice: once, where the layer alone has it
 *   (wgf_render_set_3d_msaa_samples).
 * - It is for a view on the screen. A layer drawn into a render target of the application's is drawn without
 *   any of these, and so is one on a GPU without such images (logged once).
 *
 * Clamped to 0 or more. set_bloom returns false for a number that isn't finite, as the rest here. */
WGF_API bool wgf_layer3d_set_bloom(wgf_actor_t layer, float strength);
WGF_API float wgf_layer3d_get_bloom(wgf_actor_t layer);

/* Sets or gets how bright light is to glow (default: 1, white after the layer's exposure). Light past it glows by
 * how far past it is; at 0, all of it does. Clamped to 0 or more. */
WGF_API bool wgf_layer3d_set_bloom_threshold(wgf_actor_t layer, float brightness);
WGF_API float wgf_layer3d_get_bloom_threshold(wgf_actor_t layer);

/* Sets or gets how far the glow spreads, 0..1 (default: 0.5): at 0 it is a thin rim, at 1 a wide haze. It is a
 * share of the view, so it looks the same at any resolution. Clamped to 0..1. */
WGF_API bool wgf_layer3d_set_bloom_radius(wgf_actor_t layer, float radius);
WGF_API float wgf_layer3d_get_bloom_radius(wgf_actor_t layer);

/* Sets or gets the layer's contrast (default: 1, as it is): above 1, what is dark is darker and what is bright
 * brighter, middle gray as it was; at 0 all of it is equally bright. It changes how bright a color is, not its
 * hue. Clamped to 0 or more. As bloom, it is drawn by an image of the layer's own (wgf_layer3d_set_bloom), and
 * so are the two below. They change the finished picture of the layer, its glow with it. */
WGF_API bool wgf_layer3d_set_contrast(wgf_actor_t layer, float contrast);
WGF_API float wgf_layer3d_get_contrast(wgf_actor_t layer);

/* Sets or gets how colorful the layer is (default: 1, as it is): 0 is black and white, 2 vivid. Clamped to 0 or
 * more. */
WGF_API bool wgf_layer3d_set_saturation(wgf_actor_t layer, float saturation);
WGF_API float wgf_layer3d_get_saturation(wgf_actor_t layer);

/* Sets or gets a color the layer's light is multiplied by, as a tinted glass before the camera (default: white,
 * as it is): a pale blue for the night, an orange for a fire. Its alpha is ignored. */
WGF_API bool wgf_layer3d_set_color_filter(wgf_actor_t layer, wgf_color_t color);
WGF_API wgf_color_t wgf_layer3d_get_color_filter(wgf_actor_t layer);

/* Sets or gets the layer's linear fog: none up to `start` from the camera, thickening evenly to `end`, from where
 * all that is seen is its color (default: light gray, from 10 to 100). It hides the edge of a world: what is
 * farther than `end` can come and go unseen.
 *
 * Setting a fog doesn't enable it: that is wgf_layer3d_set_linear_fog_enabled's, below. There are three kinds,
 * this one, the exponential, and the floor's, each with its own settings, and any of them can be enabled at once.
 *
 * What is true of each:
 * - It fades what is on the layer: models, sprites, particles, trails, decals, and text, whose letters are faded
 *   together, by where the text is. What adds light (ADD) fades to nothing. Shapes (wgf_shape3d.h) and outlines
 *   aren't faded, nor is anything in 2D.
 * - A custom shader (wgf_shader.h) is faded as the rest, and doesn't state anything for it.
 * - What is behind the layer isn't faded, a clear color or an environment (wgf_layer3d_set_background): choose the
 *   fog's color to match it. What is fogged whole is shown in exactly that color, whatever the layer's tone
 *   mapping and exposure.
 * - It doesn't have light in it: a lamp doesn't light the fog around it. For that, add a few large, soft, lit
 *   particles (wgf_emitter3d_set_lit).
 * - A layer without fog enabled doesn't spend anything on it. The first frame with some requires other shaders,
 *   which in a page can take a moment: enable it before wgf_layer3d_prepare_shaders, or name
 *   WGF_LAYER3D_CHANGE_FOG there. Changing a fog's settings doesn't require any.
 *
 * Returns false for a handle that isn't a 3D layer, a number that isn't finite, a start below 0, and an end that
 * isn't past the start. */
WGF_API bool wgf_layer3d_set_linear_fog(wgf_actor_t layer, wgf_color_t color, float start, float end);
WGF_API wgf_color_t wgf_layer3d_get_linear_fog_color(wgf_actor_t layer);
WGF_API float wgf_layer3d_get_linear_fog_start(wgf_actor_t layer);
WGF_API float wgf_layer3d_get_linear_fog_end(wgf_actor_t layer);

/* Enables or disables the layer's linear fog (default: disabled), its settings as they are. */
WGF_API bool wgf_layer3d_set_linear_fog_enabled(wgf_actor_t layer, bool enabled);
WGF_API bool wgf_layer3d_is_linear_fog_enabled(wgf_actor_t layer);

/* Sets or gets the layer's exponential fog, a haze (default: light gray, 0.02): each unit of distance hides the
 * same share of what the one before it left, so it thickens at once and never hides all. At 0.02 half is hidden 35
 * units away, at 0.1 7; a density of 0 is none. It is clamped to 0 or more. See wgf_layer3d_set_linear_fog for
 * what is true of every kind. */
WGF_API bool wgf_layer3d_set_exponential_fog(wgf_actor_t layer, wgf_color_t color, float density);
WGF_API wgf_color_t wgf_layer3d_get_exponential_fog_color(wgf_actor_t layer);
WGF_API float wgf_layer3d_get_exponential_fog_density(wgf_actor_t layer);

/* Enables or disables the layer's exponential fog (default: disabled), its settings as they are. */
WGF_API bool wgf_layer3d_set_exponential_fog_enabled(wgf_actor_t layer, bool enabled);
WGF_API bool wgf_layer3d_is_exponential_fog_enabled(wgf_actor_t layer);

/* Sets or gets the layer's floor fog, a mist (default: light gray, 0.1, at 0, over 2 units): as thick as the
 * exponential fog of `density` at `height` and below, and thinner above it, a third of it left each `falloff`
 * units up (0: it ends at `height`, a flat top).
 *
 * - What counts is how much of it lies between the camera and what is seen. So from above, a floor is hazy while
 *   the head of who stands on it is clear, and a long look across it is hazier than a short one down.
 * - It is one height for the whole layer. For mist in one pit alone, use particles.
 *
 * The density and the falloff are clamped to 0 or more. See wgf_layer3d_set_linear_fog for what is true of every
 * kind. */
WGF_API bool wgf_layer3d_set_floor_fog(wgf_actor_t layer, wgf_color_t color, float density, float height,
                                       float falloff);
WGF_API wgf_color_t wgf_layer3d_get_floor_fog_color(wgf_actor_t layer);
WGF_API float wgf_layer3d_get_floor_fog_density(wgf_actor_t layer);
WGF_API float wgf_layer3d_get_floor_fog_height(wgf_actor_t layer);
WGF_API float wgf_layer3d_get_floor_fog_falloff(wgf_actor_t layer);

/* Enables or disables the layer's floor fog (default: disabled), its settings as they are. */
WGF_API bool wgf_layer3d_set_floor_fog_enabled(wgf_actor_t layer, bool enabled);
WGF_API bool wgf_layer3d_is_floor_fog_enabled(wgf_actor_t layer);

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
