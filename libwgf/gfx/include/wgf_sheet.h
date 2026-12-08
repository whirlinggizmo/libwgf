#ifndef WGF_SHEET_H
#define WGF_SHEET_H

#include <stdbool.h>

#include "wgf_actor.h"
#include "wgf_api.h"
#include "wgf_handle.h"
#include "wgf_texture.h"
#include "wgf_vec4.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A sprite sheet, or an atlas: a texture cut into named frames, with clips. A resource handle of
 * kind "gfx.sheet". */
typedef wgf_handle_t wgf_sheet_t;

/* Sprite sheets and 2D animation: a texture cut into frames, and clips a sprite plays by name.
 *
 * A clip is a run of the sheet's frames, each shown for a while, in a direction. A sprite
 * (wgf_sprite.h) playing a clip has its region set to the frame showing as the frames go by.
 *
 * A sheet is a resource (wgf_resource.h). It is created in one of two ways:
 * - a grid cut from a texture, READY at once;
 * - an atlas from a texture packer, read from its file.
 *
 * A sheet retains a reference to its texture. A sprite playing a sheet doesn't retain a reference
 * to it, so releasing a sheet's last reference stops the sprites playing it.
 *
 * An atlas is TexturePacker's JSON (a hash or an array of frames) or Aseprite's JSON. Its
 * image is the file its meta.image names, beside it. This is read from it:
 * - Each frame's region and name.
 * - Trimmed frames, drawn in place within their whole picture. The sprite's size and pivot
 *   are the whole picture's.
 * - Each frame's duration: Aseprite's, in milliseconds, or 0.1 seconds for a frame without
 *   one.
 * - Clips from its tags (Aseprite's frameTags: forward, reverse, and ping-pong).
 * - A clip for each run of frames named alike but for a number, in their numbers' order. For
 *   example, "run_01.png" and "run_02.png" form the clip "run".
 *
 * A frame packed turned (TexturePacker's rotation) isn't read (logged). Pack without
 * rotation.
 *
 * An atlas loads again in place (wgf_asset_reload) when its file is saved:
 * - The sheet has the new file's frames and clips, and its image.
 * - A clip added in code (wgf_sheet_add_clip) is retained, also over the file's clip of that
 *   name. An event set on a file's clip is retained on the clip of that name, by place.
 * - A sprite playing a clip goes on in the clip of that name, from the same place. It stops
 *   if the sheet no longer has the clip.
 * - A sprite showing a frame without playing retains the region it had.
 * A grid is cut again when its texture loads again at another size. */

/* Creates a sheet over `texture`, cut into a grid of cells `frame_width` by `frame_height`
 * texels.
 *
 * - Cells run left to right, then down.
 * - The grid starts `margin` texels in from the texture's edges, with `spacing` texels
 *   between cells.
 * - The sheet has `count` frames. With 0, it has every cell that fits.
 * - The cells are cut once the texture is READY.
 *
 * Returns 0 for a `texture` that isn't a texture, a frame size not above 0, or a `count`,
 * `margin`, or `spacing` below 0. */
WGF_API_CREATE wgf_sheet_t wgf_sheet_create_grid(wgf_texture_t texture, int frame_width, int frame_height, int count,
                                          int margin, int spacing);
/* Creates a sheet from the atlas at `path`, with its image. It loads as a resource does: it
 * is PENDING at once, and READY or FAILED in a later update. Returns 0 only if there isn't
 * room for another sheet. */
WGF_API_CREATE wgf_sheet_t wgf_sheet_create(const char *path);
/* Releases one reference to the sheet (as wgf_resource_release does). Releasing a grid's only
 * reference frees it. */
WGF_API void wgf_sheet_destroy(wgf_sheet_t sheet);
WGF_API wgf_texture_t wgf_sheet_get_texture(wgf_sheet_t sheet);
/* Returns how many frames the sheet has, and one frame's region of the texture (x, y, width,
 * and height in texels). There aren't any while the texture isn't READY. Returns 0 for a handle
 * that isn't a sheet, or an `index` outside it. */
WGF_API int wgf_sheet_get_frame_count(wgf_sheet_t sheet);
WGF_API wgf_vec4_t wgf_sheet_get_frame(wgf_sheet_t sheet, int index);
/* Returns a frame's name, and the index of the frame named `name`.
 *
 * - get_frame_name returns "" for a grid's frame, or an `index` outside the sheet.
 * - find_frame returns -1 if there isn't a frame with that name. */
WGF_API const char *wgf_sheet_get_frame_name(wgf_sheet_t sheet, int index);
WGF_API int wgf_sheet_find_frame(wgf_sheet_t sheet, const char *name);

/* How a clip runs through its frames. */
typedef enum wgf_sheet_direction_t {
    WGF_SHEET_DIRECTION_FORWARD = 0,
    WGF_SHEET_DIRECTION_BACKWARD = 1,
    WGF_SHEET_DIRECTION_PING_PONG = 2, /* forward, then back, showing the end frames once */
    WGF_SHEET_DIRECTION_PING_PONG_BACKWARD = 3 /* back, then forward (Aseprite's pingpong_reverse) */
} wgf_sheet_direction_t;

/* Adds a clip named `name`, replacing any clip of that name.
 *
 * - `frames` lists the sheet's frames by index, `count` of them.
 * - Each frame shows for `seconds`. With 0, each frame shows for its own duration, as an
 *   atlas specifies it.
 * - The clip runs in `direction`.
 *
 * A sheet has at most 64 clips. add_clip returns false for:
 * - a `name` that is empty or over 63 bytes;
 * - no frames;
 * - `seconds` below 0, or not finite;
 * - a `direction` that isn't a direction;
 * - a new name when the sheet already has 64 clips.
 *
 * The other calls return how many clips the sheet has, one clip's name ("" for none), and the
 * index of the clip named `name` (-1 for none). */
WGF_API bool wgf_sheet_add_clip(wgf_sheet_t sheet, const char *name, const int *frames, int count, float seconds,
                                wgf_sheet_direction_t direction);
WGF_API int wgf_sheet_get_clip_count(wgf_sheet_t sheet);
WGF_API const char *wgf_sheet_get_clip_name(wgf_sheet_t sheet, int index);
WGF_API int wgf_sheet_find_clip(wgf_sheet_t sheet, const char *name);

/* Sets or gets an event on a clip's frame: a footstep's sound, or an attack's hit frame.
 *
 * `event` (above 0) is raised each time the clip comes to its `place`th frame. Places count
 * from 0, the first frame, by place in the clip as it was added. An `event` of 0 removes the
 * event. The sprite playing the clip reads the events (wgf_sprite_pop_clip_events).
 *
 * The setter returns false for a clip the sheet doesn't have, a `place` outside the clip, or
 * an `event` below 0. */
WGF_API bool wgf_sheet_set_clip_event(wgf_sheet_t sheet, const char *clip, int place, int event);
WGF_API int wgf_sheet_get_clip_event(wgf_sheet_t sheet, const char *clip, int place);

#ifdef __cplusplus
}
#endif

#endif /* WGF_SHEET_H */
