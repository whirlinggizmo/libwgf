#ifndef WGF_MODEL_H
#define WGF_MODEL_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_color.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_actor.h"
#include "wgf_blend_space.h"
#include "wgf_play_state.h"
#include "wgf_vec2.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A model: an actor that shows a mesh on a layer (wgf_layer3d.h), lit by the layer's lights.
 *
 * - Each of the mesh's material slots is drawn with the mesh's material, or with one of the
 *   model's own (wgf_material.h).
 * - The model retains a reference to its mesh and to its own materials.
 * - Place it with the actor calls.
 * - On a 2D layer it doesn't draw anything. */

/* Creates a model of `mesh`. A `mesh` of 0 means none yet.
 *
 * The model is tinted white, so it draws as its materials are.
 *
 * Returns 0 if `mesh` isn't a mesh, or if there isn't room for another actor. */
WGF_API wgf_actor_t wgf_model_create(wgf_mesh_t mesh);

/* Sets or gets the model's mesh. 0 means none, and the model isn't drawn.
 *
 * A glTF file's mesh (wgf_mesh_create) makes the model the file's root. Once the mesh is
 * READY, the file's node tree becomes the model's children. The mesh is then the model's for
 * good.
 *
 * To determine that a model has loaded, test its mesh's status (wgf_resource_get_status of
 * wgf_model_get_mesh). The moment it reads READY, the model's children are created and its
 * animations are there, so you don't need to test their counts.
 *
 * When the file is loaded again (wgf_asset_reload), the tree is created again in place:
 * - A node's actor is retained, found by its name under its parent's actor, and moved.
 * - Its mesh retains the same handle, with the new triangles.
 * - A node the file no longer has is gone, with its actor and every actor under it.
 * - A new node is created.
 * - The file's lights are created again.
 * - An animation playing goes on at its time, in the clip of the same name, whatever its
 *   number in the file is now. It stops if the file no longer has a clip of that name
 *   (logged). A layer does the same, and stops too if the file no longer has its bone.
 * - The same when the file a model reads its clips from (wgf_model_set_animations) loads
 *   again: the model goes on in the clips of their names.
 *
 * set_mesh returns false if:
 * - `mesh` isn't a mesh.
 * - `mesh` is a file's mesh, and the model has children.
 * - The model is a file's root or one of its nodes, whose meshes are the file's. */
WGF_API bool wgf_model_set_mesh(wgf_actor_t model, wgf_mesh_t mesh);
WGF_API wgf_mesh_t wgf_model_get_mesh(wgf_actor_t model);

/* Sets or gets a color the model's materials are multiplied by (default: white).
 *
 * Alpha below 255 makes the model see-through, blended back to front.
 *
 * A glTF file's root doesn't draw anything itself, and stands for its file. Its tint multiplies its
 * nodes' own, so one call tints the whole file: an enemy in red, or a hit's flash. */
WGF_API bool wgf_model_set_tint(wgf_actor_t model, wgf_color_t color);
WGF_API wgf_color_t wgf_model_get_tint(wgf_actor_t model);

/* Sets or gets a color the model's materials are multiplied by where their tint_mask_texture says
 * (wgf_material.h; default: white): a skin's shade, a dye, a team's color.
 *
 * - The mask is the material's, and the color each model's own, so models that differ only by it
 *   still share one draw. A material without a mask doesn't show it.
 * - It is apart from the tint, which covers the whole model: a dyed one can be tinted blue as it
 *   freezes, flashed white by its instance value, and is as it was after.
 * - Its alpha doesn't do anything: the tint's makes a model see-through.
 * - Set on a glTF file's root, it multiplies its nodes' own, as the tint does. */
WGF_API bool wgf_model_set_mask_tint(wgf_actor_t model, wgf_color_t color);
WGF_API wgf_color_t wgf_model_get_mask_tint(wgf_actor_t model);

/* Sets or gets the model's instance value: one number of its own that its shader reads
 * (default: 0). It is for what one model of many shows alone, such as a struck enemy's flash.
 *
 * - The built-in shading flashes the model toward white by it: 0 is as it is, 1 is white. A
 *   hit's flash sets 1, and 0 again a tenth of a second later.
 * - A custom shader (wgf.glsl) reads it as wgf_instance_value and does as it likes: a flash, a
 *   dissolve's amount, a glow.
 * - It goes with the model's placement, as its tint does, so models that differ only by it
 *   still share one draw. A tint can't flash white, as it multiplies; a material's values are
 *   every model's that uses it.
 * - A glTF file's root's value is added to each of its nodes' own, so one call flashes the
 *   whole file.
 *
 * Returns false for a handle that isn't a model, or a value that isn't finite. */
WGF_API bool wgf_model_set_instance_value(wgf_actor_t model, float value);
WGF_API float wgf_model_get_instance_value(wgf_actor_t model);

/* Sets or gets the material a slot is drawn with, in place of the mesh's.
 *
 * - `slot` is 0..31. A `slot` of -1 sets every slot.
 * - A `material` of 0 goes back to the mesh's.
 * - The model retains its own reference. Its materials stay when the mesh changes.
 *
 * set_material returns false for a slot out of range, or a handle that isn't a material.
 *
 * get_material returns the material the slot draws with: the model's own or the mesh's. The
 * handle is borrowed. It returns 0 for neither. */
WGF_API bool wgf_model_set_material(wgf_actor_t model, int slot, wgf_material_t material);
WGF_API wgf_material_t wgf_model_get_material(wgf_actor_t model, int slot);

/* Sets or gets whether the model casts and receives shadows, when a light on its layer casts
 * them (see wgf_light_set_shadow_casting).
 *
 * - Casting (default: on): the model is drawn into the light's depth map, so it shadows what
 *   is behind it. Turn it off for a glow or a sky.
 * - Receiving (default: on): shadows darken the model.
 *
 * Set on a glTF file's root, a setting applies to the whole file's tree: a node casts only
 * where both its root and its own model cast, and receives only where both receive. So
 * receiving turned off on a character's root turns it off for every part of it, and a node's
 * own setting still turns one part off alone. A hidden model doesn't cast anything, and its
 * see-through parts never cast. */
WGF_API bool wgf_model_set_shadow_casting(wgf_actor_t model, bool casting);
WGF_API bool wgf_model_is_shadow_casting(wgf_actor_t model);
WGF_API bool wgf_model_set_shadow_receiving(wgf_actor_t model, bool receiving);
WGF_API bool wgf_model_is_shadow_receiving(wgf_actor_t model);

/* Sets or gets how many lights can shadow the model at once, 0..8 (default: 4).
 *
 * A model is lit by the 8 lights that reach it most, or fewer (set_max_lights). Of those that cast shadows, the
 * strongest `count` shadow it; the others light it without a shadow. More is closer to the truth and
 * costs more on every pixel of the model. Pieces of one floor given different counts, or fewer than
 * cast on them, may show a line where they meet. On a layer lit per pixel (wgf_layer3d_set_lighting) the count is
 * of the lights that shadow each pixel.
 *
 * Set on a glTF file's root, it is that of each of its nodes that doesn't have its own. It is clamped
 * to 0..8. get_max_shadows returns 0 for a handle that isn't a model. */
WGF_API bool wgf_model_set_max_shadows(wgf_actor_t model, int count);
WGF_API int wgf_model_get_max_shadows(wgf_actor_t model);

/* Sets or gets how many lights light the model at once, 0..16 (default: 8): those that reach it most, by their
 * priority and then their strength there (wgf_light.h).
 *
 * Each costs time on every pixel of the model, so give a hall's many small things 2 or 3: each has the ones
 * that matter where it lies, and nothing goes black. On a model that moves, a small count may show as one light
 * takes another's place. The ambient light isn't counted. On a layer lit per pixel (wgf_layer3d_set_lighting) the
 * count is of each pixel's lights: those that reach its cell of the view most. More than 8 has an effect there alone,
 * and costs more on the pixels that so many reach; a layer lit per model, and a custom shader on either, uses 8 at
 * most.
 *
 * Set on a glTF file's root, it is that of each of its nodes that doesn't have its own. It is clamped
 * to 0..16. get_max_lights returns 0 for a handle that isn't a model. */
WGF_API bool wgf_model_set_max_lights(wgf_actor_t model, int count);
WGF_API int wgf_model_get_max_lights(wgf_actor_t model);

/* Sets or gets the light layers the model is on, as bits (default: 1). A light lights the model where its mask
 * has one of them (wgf_light_set_light_mask), and every light does until it is given one: so put the tops of
 * the walls on layer 2, and have a hero's lamp leave 2 out. At 0, no light does.
 *
 * Set on a glTF file's root, it is that of each of its nodes that doesn't have its own. Any number is
 * accepted. get_light_layer returns 0 for a handle that isn't a model. */
WGF_API bool wgf_model_set_light_layer(wgf_actor_t model, int layers);
WGF_API int wgf_model_get_light_layer(wgf_actor_t model);

/* Sets or gets the decal layers the model is on, as bits (default: 1). A decal is laid on the model where its
 * mask has one of them (wgf_decal3d_set_decal_mask), and every decal is until it is given one. At 0, none is.
 *
 * Set on a glTF file's root, it is that of each of its nodes that doesn't have its own. Any number is accepted.
 * get_decal_layer returns 0 for a handle that isn't a model. */
WGF_API bool wgf_model_set_decal_layer(wgf_actor_t model, int layers);
WGF_API int wgf_model_get_decal_layer(wgf_actor_t model);

/* Sets or gets how many decals each part of the model shows at once, 0..8 (default: 8): the last that reach it,
 * which are on top. Each costs time on every pixel of the part, so fewer is for a weaker GPU.
 *
 * Set on a glTF file's root, it is that of each of its nodes that doesn't have its own. It is clamped to 0..8.
 * get_max_decals returns 0 for a handle that isn't a model. */
WGF_API bool wgf_model_set_max_decals(wgf_actor_t model, int count);
WGF_API int wgf_model_get_max_decals(wgf_actor_t model);

/* When a model's outline shows (wgf_model_set_outline). */
typedef enum wgf_outline_t {
    WGF_OUTLINE_NONE = 0,    /* never */
    WGF_OUTLINE_HIDDEN = 1,  /* the parts of the model behind something: a hero behind a wall */
    WGF_OUTLINE_VISIBLE = 2, /* the parts in plain view: what is selected, or under the pointer */
    WGF_OUTLINE_BOTH = 3
} wgf_outline_t;

/* Sets or gets an outline around the model, in a color of its own, over what hides it (default:
 * WGF_OUTLINE_NONE).
 *
 * - The line is drawn outside the model, against its edge, and never over it. Where a wall hides half of
 *   a model, HIDDEN's line follows the hidden half and ends at the wall's edge.
 * - What hides it is what is opaque on its layer. Its own body doesn't, nor does another outlined model
 *   in front of it, and models that overlap have one line around them all
 *   (wgf_model_set_outline_priority says otherwise). Where a shader leaves a hole
 *   in a wall, what is seen through it isn't hidden.
 * - A part hidden by little, a foot sunk in a floor, isn't: by less than a twentieth of the model's size.
 * - It is drawn after the layer's opaque models, under its see-through ones. A see-through model has one too.
 * - It is the model's mesh that is outlined, as its joints pose it: a custom shader that moves its vertices
 *   doesn't move its outline.
 * - The model is drawn twice more, without lights, and a third time with a fill: its vertices are what that
 *   costs.
 *
 * Set on a glTF file's root, the outline is the whole file's: the settings below too. A node given any of
 * them has its own, which begin as its root's.
 *
 * set_outline returns false for a value that isn't a wgf_outline_t. For an actor that isn't a model, each setter
 * here returns false, and each getter 0. */
WGF_API bool wgf_model_set_outline(wgf_actor_t model, wgf_outline_t outline);
WGF_API wgf_outline_t wgf_model_get_outline(wgf_actor_t model);

/* Sets or gets the outline's color (default: white). Its alpha is how strong it is: 0 is no line. */
WGF_API bool wgf_model_set_outline_color(wgf_actor_t model, wgf_color_t color);
WGF_API wgf_color_t wgf_model_get_outline_color(wgf_actor_t model);

/* Sets or gets the outline's width, in the screen's pixels (default: 2), the same at any distance. A screen
 * with a DPI scale has that many more in the line. 0 is no line.
 *
 * set_outline_width returns false for a width below 0, or one that isn't finite. */
WGF_API bool wgf_model_set_outline_width(wgf_actor_t model, float width);
WGF_API float wgf_model_get_outline_width(wgf_actor_t model);

/* Sets or gets a color drawn over the model inside its outline, where the outline shows (default:
 * transparent, nothing drawn). Its alpha is how much of the model it covers. With a width of 0 it is a flat
 * silhouette without a line. */
WGF_API bool wgf_model_set_outline_fill_color(wgf_actor_t model, wgf_color_t color);
WGF_API wgf_color_t wgf_model_get_outline_fill_color(wgf_actor_t model);

/* Sets or gets the outline's priority, any whole number (default: 0): which outlined models it shows through.
 *
 * - An outlined model of a lower priority hides it as a wall does, so it is outlined through that model.
 *   One of the same priority or a higher one doesn't hide it, and its line isn't drawn over that model.
 * - So with a hero at 1 and a horde at 0, both WGF_OUTLINE_HIDDEN, the hero shows through walls and
 *   through the horde, and the horde through walls alone, one line around those that overlap. */
WGF_API bool wgf_model_set_outline_priority(wgf_actor_t model, int priority);
WGF_API int wgf_model_get_outline_priority(wgf_actor_t model);

/* Sets or gets the mesh the model casts in place of its own (default: 0, its own): its shadow mesh.
 *
 * A character casts into each view of each light that reaches it, so its triangles are drawn many times
 * over, and a shadow doesn't show them. A lighter mesh of it casts nearly the same shadow for less.
 *
 * - Models with the same shadow mesh are drawn into a light's view as one, each in its own pose, whatever
 *   each of them shows. So a horde whose characters are dressed each in a way of their own casts most
 *   cheaply with one shadow mesh for all of them.
 * - Set it on a glTF file's root, for its whole tree. The shadow mesh's skinned parts are posed by the
 *   model's joints, which must be its own too: the same names, in the same order, bound in the same place.
 *   Two versions of one character exported with one skeleton are so, and so are two meshes merged with the
 *   same `skeleton` (wgf_mesh_create_merged).
 * - A part without a skin is placed by the model's node of the same name, or, where there isn't one, where
 *   its own file has it.
 * - It should be about the model's own size: a model whose own parts are out of a light's reach, or whose
 *   shadow can't be in view, doesn't cast.
 * - While it is loading, and where the joints aren't the same (logged once it is known), the model casts
 *   its own meshes. A BLOB (wgf_model_set_shadow_shape) is cast in place of either. Its see-through parts
 *   don't cast anything, and its cut-out ones cast what they show.
 *
 * The model retains the mesh. set_shadow_mesh returns false, and doesn't change anything, for a handle that
 * isn't a model or a mesh, for a node of a file's tree, and for a loaded mesh whose joints aren't the
 * model's (logged). */
WGF_API bool wgf_model_set_shadow_mesh(wgf_actor_t model, wgf_mesh_t mesh);
WGF_API wgf_mesh_t wgf_model_get_shadow_mesh(wgf_actor_t model);

/* What a model casts into a light's shadow map. */
typedef enum wgf_shadow_shape_t {
    WGF_SHADOW_SHAPE_MESH = 0, /* its meshes, posed, or its shadow mesh: its own silhouette */
    WGF_SHADOW_SHAPE_BLOB = 1  /* a soft, round shadow on the ground under it: a crowd's, cheap */
} wgf_shadow_shape_t;

/* Sets or gets what the model casts (default: MESH).
 *
 * A BLOB is a flat, round shadow with a soft edge at the model's feet (its origin's height),
 * drawn into the shadow map in place of its meshes; the model still receives shadows as it is
 * set to. It doesn't change as the model is animated. A blob costs a few dozen vertices where a
 * character's meshes cost thousands, so a crowd's shadows cost little more than none. Set on a
 * glTF file's root, the shape applies to its whole tree, which casts one blob. Casting turned off
 * (wgf_model_set_shadow_casting) casts nothing, a blob neither.
 *
 * set_shadow_shape returns false for a handle that isn't a model, or a shape that isn't a
 * wgf_shadow_shape_t (logged). */
WGF_API bool wgf_model_set_shadow_shape(wgf_actor_t model, wgf_shadow_shape_t shape);
WGF_API wgf_shadow_shape_t wgf_model_get_shadow_shape(wgf_actor_t model);

/* Sets or gets how far a model's BLOB reaches from its middle, in the model's own units, so it is
 * scaled as the model is (default: 0, from the model's size at rest, before any animation).
 *
 * Its edge fades out over the outer part of the radius. Set on a glTF file's root, as the shape is.
 *
 * set_shadow_blob_radius returns false for a handle that isn't a model, or a radius that is
 * negative or not finite. */
WGF_API bool wgf_model_set_shadow_blob_radius(wgf_actor_t model, float radius);
WGF_API float wgf_model_get_shadow_blob_radius(wgf_actor_t model);

/* Sets or gets how much of the light a model's BLOB blocks at its middle, 0..1 (default: 0.6).
 *
 * It is clamped to 0..1, and multiplied by the light's own (wgf_light_set_shadow_strength). Where
 * blobs overlap, the strongest is what shows: they don't add up. A shadow map has no part shadows,
 * so a blob is a fine grain in it, which the light's filter blends: close up it shows a little at
 * WGF_LIGHT_SHADOW_FILTER_SOFT, and plainly at HARD. Set on a glTF file's root, as the shape is.
 *
 * set_shadow_blob_strength returns false for a handle that isn't a model, or a strength that isn't
 * finite. */
WGF_API bool wgf_model_set_shadow_blob_strength(wgf_actor_t model, float strength);
WGF_API float wgf_model_get_shadow_blob_strength(wgf_actor_t model);

/* Plays a glTF file's animations on its root: a model of wgf_mesh_create's mesh.
 *
 * An animation moves the actors of the file's tree. Each joint of a skin is one of those
 * actors, and an actor placed under a joint moves with it. That poses the skinned parts its skins
 * place, on the GPU, with up to 4 joints a vertex.
 *
 * A clip's translation, rotation, and scale channels play as the file has them: linear (a
 * rotation takes the shorter arc), step, or cubic spline.
 *
 * What plays has one state, a wgf_play_state.h state. Its transitions are those of play,
 * pause, resume, and stop, as a voice's are. libwgf advances it once a frame, by the frame's
 * time, before the frame callback, and poses the model then. So the frame reads this frame's
 * pose.
 *
 *   count, name, find, duration  the file's animations: how many there are (0 until it is
 *                    READY), one's name ("" for none), the first one so named (-1 for
 *                    none), and its length in seconds (its last key's time; 0 for none)
 *   play             plays `animation` from its start (from its end with a negative time
 *                    scale), PLAYING, from any state: again and again with `loop`, once
 *                    without. It is posed at once. A `fade` > 0 crossfades into it over
 *                    that many seconds, from what shows now: the clip that was playing,
 *                    still moving, and looping or not as it did, or the pose held (a
 *                    crossfade's middle, or a clip not moving). Each node's place, turn,
 *                    and scale are blended. A `fade` of 0 or less cuts to it. A node that
 *                    another animation of the file moves, and this one doesn't, is at the
 *                    file's rest pose. Played
 *                    before the file is READY, it plays once the file is there. If the file
 *                    hasn't that animation, it is dropped then (warned). Returns false for
 *                    a model that isn't a file's root, a negative animation, a fade that
 *                    isn't a number, a file that FAILED, or an animation the READY file
 *                    hasn't
 *   get_animation    the animation played (or stopped at, or paused in); -1 for none
 *   weight           how much of the pose is the played animation's: 0 as its crossfade
 *                    begins, to 1 when it is through. 1 without a crossfade, 0 without
 *                    an animation
 *   pause, resume    pause works only from PLAYING, and resume only from PAUSED. The
 *                    animation is held where it was, its crossfade too
 *   stop             goes to STOPPED from any state, at time 0, showing the clip's first
 *                    pose. Its crossfade is dropped
 *   state            COMPLETE when an animation that isn't looping has run to the end it
 *                    runs toward, and is held there. Also COMPLETE when its file FAILED
 *                    while it played
 *   time_scale       how fast its time runs: 1 is normal (the default). Negative plays
 *                    backwards. 0 holds, still PLAYING. Returns false for a time scale
 *                    that isn't finite
 *   loop             wraps at the end (the default), or holds the last pose and becomes
 *                    COMPLETE. Each play states it; set_loop changes it for what plays now
 *   time             where it is, in seconds from its start. set_time poses it there at
 *                    once, wrapped when looping and clamped to [0, duration] when not. It
 *                    leaves the state as it is. Returns false for a time that isn't finite
 *
 * Each call returns false (or 0, -1, or "") for a model that isn't a file's root.
 *
 * Because the frame moves an animation on, an animation is for what is seen. For what a game
 * decides by (a hit frame, a replay), drive it by hand: set its time scale to 0, and call set_time from
 * the game's fixed tick.
 *
 * A custom material (wgf_material_create_custom) on a skinned part draws it posed too. Its
 * vertex hook runs before the joints pose it. */
WGF_API int wgf_model_get_animation_count(wgf_actor_t model);
WGF_API const char *wgf_model_get_animation_name(wgf_actor_t model, int animation);
WGF_API int wgf_model_find_animation(wgf_actor_t model, const char *name);
WGF_API float wgf_model_get_animation_duration(wgf_actor_t model, int animation);
WGF_API bool wgf_model_play_animation(wgf_actor_t model, int animation, float fade, bool loop);
WGF_API int wgf_model_get_animation(wgf_actor_t model);
WGF_API float wgf_model_get_animation_weight(wgf_actor_t model);
WGF_API bool wgf_model_pause_animation(wgf_actor_t model);
WGF_API bool wgf_model_resume_animation(wgf_actor_t model);
WGF_API bool wgf_model_stop_animation(wgf_actor_t model);
WGF_API wgf_play_state_t wgf_model_get_animation_state(wgf_actor_t model);
WGF_API bool wgf_model_set_animation_time_scale(wgf_actor_t model, float time_scale);
WGF_API float wgf_model_get_animation_time_scale(wgf_actor_t model);
WGF_API bool wgf_model_set_animation_loop(wgf_actor_t model, bool loop);
WGF_API bool wgf_model_is_animation_loop(wgf_actor_t model);
WGF_API bool wgf_model_set_animation_time(wgf_actor_t model, float seconds);
WGF_API float wgf_model_get_animation_time(wgf_actor_t model);

/* Plays animation layers over the animation playing: WGF_MODEL_LAYERS of them, `index` 0 up.
 *
 * Each layer is blended over what is under it, in order: the clip below, then layer 0, then
 * 1, and so on. For example, an attack from the waist up while the legs run on, and a flinch
 * of the head over both.
 *
 * - play_layer_animation plays `animation` on layer `index`. It moves the file's node named
 *   `bone` and every node under it. That is a mask: "Spine" for the upper body.
 * - The layer is blended by its weight, which comes in over `fade` seconds (0 or less: at
 *   once).
 * - Played on a layer that is already playing, it is crossfaded into over `fade` from what the
 *   layer shows: its last clip, still moving at the layer's time scale, or the pose held amid
 *   another crossfade. The layer's weight stays up through it, so one swing runs into the next
 *   without the clip below showing between. A `fade` of 0 or less cuts to it.
 * - With `loop`, it loops. Without, it plays once and is COMPLETE as it reaches its end, still at
 *   its whole weight. From the next frame it fades out over the same `fade`, and is gone. A clip
 *   played on the layer as it is seen COMPLETE is crossfaded into from all of it.
 * - A fade runs on the frame's time, whatever the layer's time scale is.
 * - Its time runs at its own time scale while the animation below plays, not the model's: an
 *   attack sped up while the legs keep their stride. It always runs forward.
 * - stop_layer_animation fades it out over `fade`.
 * - The getters return its animation (-1 for none), its state, and its weight now (0 to 1).
 *
 * set_layer_time_scale sets how fast layer `index`'s time runs: 1 is normal (the default), and
 * 0 holds it, still PLAYING. A layer retains it from one clip played on it to the next. Its
 * events are passed at the clip's own times: a hit 0.6 seconds into the clip is passed 0.4
 * seconds after it starts at 1.5. It returns false for an `index` outside the layers, a model
 * that isn't a file's root, or a time scale that is negative or isn't finite. The getter returns
 * 1 for a layer never set, and 0 for an `index` outside the layers.
 *
 * set_layer_time poses layer `index` at `seconds` from its clip's start, at once: wrapped when
 * it loops, and clamped to its clip's length when it doesn't. It doesn't pass the events
 * between, as set_animation_time doesn't, so a game can drive a hit by hand from its tick (time
 * scale 0). It returns false for an `index` outside the layers, a layer that isn't playing a
 * clip, or a time that isn't finite. The getter returns where the layer is, in seconds; 0 for
 * one without a clip.
 *
 * play_layer_animation returns false if:
 * - `index` is outside the layers.
 * - The model isn't a file's root.
 * - Its file isn't READY, or doesn't have an animation playing yet.
 * - The file hasn't `animation`, or hasn't `bone`.
 * - `fade` isn't finite. */
#define WGF_MODEL_LAYERS 4
WGF_API bool wgf_model_play_layer_animation(wgf_actor_t model, int index, int animation, const char *bone, float fade,
                                            bool loop);
WGF_API bool wgf_model_stop_layer_animation(wgf_actor_t model, int index, float fade);
WGF_API int wgf_model_get_layer_animation(wgf_actor_t model, int index);
WGF_API wgf_play_state_t wgf_model_get_layer_state(wgf_actor_t model, int index);
WGF_API float wgf_model_get_layer_weight(wgf_actor_t model, int index);
WGF_API bool wgf_model_set_layer_time_scale(wgf_actor_t model, int index, float time_scale);
WGF_API float wgf_model_get_layer_time_scale(wgf_actor_t model, int index);
WGF_API bool wgf_model_set_layer_time(wgf_actor_t model, int index, float seconds);
WGF_API float wgf_model_get_layer_time(wgf_actor_t model, int index);

/* Sets `model` playing as `from` plays now.
 *
 * It copies the animation, time, time scale, loop, and state, and the layers (each layer's bone
 * found again by name). A crossfade running in `from` ends at its clip.
 *
 * Use it for a part of a character put on while the others play, so it doesn't start its clip
 * again. For example, a part model swapped in, with each part assigned the same clips
 * (wgf_model_set_animations).
 *
 * Returns false if `model` isn't a file's root, if `from` doesn't have an animation, or if `model`
 * hasn't `from`'s clips. */
WGF_API bool wgf_model_sync_animation(wgf_actor_t model, wgf_actor_t from);

/* Returns a socket: the first node named `name` under a file's root, at any depth.
 *
 * A file's joints are actors, so `name` can be a bone such as "Hand.R" or "Head". A sword
 * parented to the hand (wgf_actor_set_parent) follows it through every clip.
 *
 * Returns 0 if there isn't a node named `name`, or if `model` isn't a file's root. */
WGF_API wgf_actor_t wgf_model_find_node(wgf_actor_t model, const char *name);

/* Sets or gets where the model's animations come from: another glTF file, `clips`.
 *
 * `clips` is a file of animations alone, with its skeleton named as this file's is. For
 * example, Wardens' Animations.glb for each of a character's part models. Each clip's
 * channels move this file's nodes of the same names.
 *
 * - A `clips` of 0 goes back to the model's own animations.
 * - What was playing stops.
 * - Each part of a character assigned the same clips, and played the same way, moves as one.
 *
 * set_animations returns false if `model` isn't a file's root, or if `clips` isn't a mesh. */
WGF_API bool wgf_model_set_animations(wgf_actor_t model, wgf_mesh_t clips);
WGF_API wgf_mesh_t wgf_model_get_animations(wgf_actor_t model);

/* Sets or gets whether the model's animations play with their root held in place (default: no).
 *
 * Held, the root (wgf_mesh_set_root_node, of the file the clips come from) stays where each clip
 * has it at its start, across the ground and about up. Its height and its tilt still play. It
 * applies to every clip the model plays: its base, a blend space's, and its layers'. Use it with
 * wgf_mesh_get_root_motion, by which the game moves the actor itself, so one file serves both.
 *
 * set returns false for a model that isn't a file's root. */
WGF_API bool wgf_model_set_root_motion_held(wgf_actor_t model, bool held);
WGF_API bool wgf_model_is_root_motion_held(wgf_actor_t model);

/* Plays a blend space on the model's base (wgf_blend_space.h): its clips blended by a position,
 * under the model's layers, as play_animation plays one clip.
 *
 * - The blend fades in over `fade` seconds from the pose that shows now. Playing a clip
 *   (play_animation) fades back from it the same way.
 * - The model retains a reference to the space until it plays something else.
 * - set_blend_position places the blend: each frame, as the character turns or speeds up. It
 *   starts at (0, 0).
 * - Its clips play in step, the blend moving through its length (its clips' lengths averaged by
 *   their weights) at the model's time scale. It loops, whatever was played before it, until
 *   set_animation_loop changes it. Pause, resume, stop, and state work as they do for a clip.
 *   The time (set_animation_time, get_animation_time) is the blend's, in seconds of that
 *   length.
 * - get_animation returns the clip weighed most now.
 * - sync_animation copies the space, its position, and its phase, so a modular character's parts
 *   blend as one.
 *
 * play_blend_space returns false if the model isn't a file's root, if its file FAILED, if `space`
 * isn't a blend space, or if `fade` isn't finite. */
WGF_API bool wgf_model_play_blend_space(wgf_actor_t model, wgf_blend_space_t space, float fade);
WGF_API wgf_blend_space_t wgf_model_get_blend_space(wgf_actor_t model);
WGF_API bool wgf_model_set_blend_position(wgf_actor_t model, float x, float y);
WGF_API wgf_vec2_t wgf_model_get_blend_position(wgf_actor_t model);

/* Pops an event the model's clips passed as they played, by its name: one its file has, or one
 * added in code (wgf_mesh_add_animation_event).
 *
 * - Each call returns the oldest not popped yet, and removes it. Call it until it returns "",
 *   each frame. A model keeps 32 at most: past it, the newest are dropped.
 * - The base clip's events and each layer's are passed, in the order they were reached. A layer
 *   fading out doesn't pass its events.
 * - In a blend space, the events of the clip weighed most alone are passed, so two runs blended
 *   don't both pass a footstep.
 * - An event at a clip's start is passed as it starts to play, and each loop's events again.
 *   Setting the time (set_animation_time) doesn't pass the events it skips.
 *
 * Returns "" when none is left, or for a model that isn't a file's root. The name is valid as long as
 * the application runs. */
WGF_API const char *wgf_model_pop_animation_event(wgf_actor_t model);

/* Returns the box around every model at and under `actor`: its least and greatest corner.
 *
 * Each mesh's box is placed as the model is now, in the tree's root's space. Use it to place
 * a glTF file's tree on the ground, or to frame it in a camera.
 *
 * Returns 0, 0, 0 for both if there isn't a model there with a READY mesh. */
WGF_API wgf_vec3_t wgf_model_get_bounds_min(wgf_actor_t actor);
WGF_API wgf_vec3_t wgf_model_get_bounds_max(wgf_actor_t actor);

/* Tests where a ray meets this model, as it is drawn now.
 *
 * - For a model, it tests its triangles. Its box is tested first. A skinned model is tested in
 *   its pose this frame.
 * - For a glTF file's root, it tests its file's visible nodes.
 * - It tests the model whether it is pickable or not (wgf_actor_set_pickable). To find a model
 *   among others, see wgf_layer3d_pick.
 *
 * The ray is its origin and its direction, in its layer's space. The direction need not be a
 * unit vector. The hit goes into `hit` as wgf_layer3d_pick_ray's does, all 0 after a miss.
 *
 * Returns false for a miss, a handle that isn't a model, a mesh that isn't READY, or a
 * direction of 0 or not finite. */
WGF_API bool wgf_model_pick_ray(wgf_actor_t model, float ox, float oy, float oz, float dx, float dy, float dz,
                                float *hit, int hit_count);

#ifdef __cplusplus
}
#endif

#endif
