#ifndef WGF_BLEND_SPACE_H
#define WGF_BLEND_SPACE_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_handle.h"
#include "wgf_vec2.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A blend space: animations placed at points of a plane, blended by a position on it. A resource
 * handle of kind "gfx.blend_space". */
typedef wgf_handle_t wgf_blend_space_t;

/* Blend spaces: a model's animations blended by where a position is among them, as Godot's 2D
 * blend space. A character's runs forward, back, left, and right are placed around its idle, and
 * blended by the way it moves relative to the way it faces.
 *
 * A model plays one on its base, under its layers (wgf_model_play_blend_space), and sets the
 * position (wgf_model_set_blend_position):
 *
 *     wgf_blend_space_t running = wgf_blend_space_create();
 *     wgf_blend_space_add(running, "Idle", 0, 0);
 *     wgf_blend_space_add(running, "Run", 0, 1);
 *     wgf_blend_space_add(running, "Run_Back", 0, -1);
 *     wgf_blend_space_add(running, "Run_Left", -1, 0);
 *     wgf_blend_space_add(running, "Run_Right", 1, 0);
 *     wgf_model_play_blend_space(hero, running, 0.2f);
 *     wgf_model_set_blend_position(hero, right * speed, ahead * speed);
 *
 * - It names its animations, not a file's numbers, so one space serves every model whose file
 *   has clips of those names, and a horde shares it.
 * - Its points are joined into triangles (Delaunay's). A position is blended from the three
 *   animations at the corners of the triangle it is in, each weighted by how near the position
 *   is to it. A position outside the points is moved to the nearest place on their outline.
 * - Points that all lie on one line blend the two either side of the position. A single point
 *   plays its animation alone.
 * - Its animations play in step: each at the same fraction of its own length, so two runs'
 *   footfalls stay together. The blend's length is their lengths averaged by their weights. A
 *   point's offset (wgf_blend_space_set_offset) moves its animation ahead of the others, for clips
 *   that don't start on the same foot.
 * - An animation may be placed at several points. A model's file without an animation it
 *   names leaves that point out.
 *
 * A blend space is a resource (wgf_resource.h), READY as it is created, and released with
 * wgf_resource_release. A model playing one retains a reference to it. */

/* Creates a blend space without any point. Returns 0 when there isn't room for another. */
WGF_API_CREATE wgf_blend_space_t wgf_blend_space_create(void);

/* Places `animation`, a clip's name, at the point (`x`, `y`). Adding changes what each model
 * playing the space blends, from its next frame.
 *
 * Returns false if:
 * - `space` isn't a blend space.
 * - `animation` is NULL or "", or longer than 63 bytes.
 * - `x` or `y` isn't finite.
 * - The space has 32 points already. */
WGF_API bool wgf_blend_space_add(wgf_blend_space_t space, const char *animation, float x, float y);

/* Returns how many points the space has; 0 for a handle that isn't a blend space. */
WGF_API int wgf_blend_space_get_count(wgf_blend_space_t space);

/* Returns the `index`th point's animation, a clip's name, and its place, in the order they were
 * added; "" and (0, 0) outside them. */
WGF_API const char *wgf_blend_space_get_animation(wgf_blend_space_t space, int index);
WGF_API wgf_vec2_t wgf_blend_space_get_point(wgf_blend_space_t space, int index);

/* Sets how far the `index`th point's animation is ahead of the blend: `fraction` of its own
 * length, at the blend's 0, so clips that don't start on the same foot step together (a run
 * starting on the right foot is set 0.5 ahead of one starting on the left). It is wrapped into
 * [0, 1), and is 0 as a point is added. The events passed are the heaviest clip's at its own
 * place, so they wrap with it, also in a blend that doesn't loop. Setting it changes what each
 * model playing the space poses, from its next frame.
 *
 * Returns false if:
 * - `space` isn't a blend space.
 * - `index` isn't one of its points.
 * - `fraction` isn't finite. */
WGF_API bool wgf_blend_space_set_offset(wgf_blend_space_t space, int index, float fraction);

/* Returns the `index`th point's offset, in [0, 1); 0 outside them. */
WGF_API float wgf_blend_space_get_offset(wgf_blend_space_t space, int index);

#ifdef __cplusplus
}
#endif

#endif
