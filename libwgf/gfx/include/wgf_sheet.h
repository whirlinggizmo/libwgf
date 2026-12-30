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
 * A sheet is a resource (wgf_resource.h), released with wgf_resource_release. It is created in
 * one of two ways:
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
 *   name. An event added to a file's clip is retained on the clip of that name, at
 *   the same clip frame, unless the clip no longer has that many frames.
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

/* Adds a clip named `name`, replacing any clip of that name and its events. A sprite
 * playing that clip goes on in the new one, from the same place, or its start if it is shorter.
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

/* Adds an event to one frame of a clip, or removes its events: a footstep, the moment an attack
 * hits. Each time a sprite playing the clip comes to that frame, it passes the event's name
 * (wgf_sprite_pop_clip_event).
 *
 * - `clip_frame` is a frame's place in the clip, from 0 (wgf_sprite_get_clip_frame), not its
 *   index in the sheet. So another clip showing the same picture doesn't have the event.
 * - `event_name` is 63 bytes at most. A frame may have several events, passed in the order they
 *   were added, and a clip the same event on several frames. One added again to the same frame is
 *   the one already there.
 * - The events are the sheet's, so each sprite playing the clip passes them. A facing's clip
 *   ("run_left") is a clip of its own, with its own events.
 * - An atlas doesn't have its clips until it is READY.
 *
 * remove_clip_event removes the one named `event_name` from the frame, and returns true if there
 * wasn't one. remove_clip_events removes each of the clip's events.
 *
 * All three return false for a clip the sheet doesn't have. add_clip_event and remove_clip_event
 * return false too for a `clip_frame` outside the clip, or an `event_name` that is NULL, empty, or
 * longer than 63 bytes. */
WGF_API bool wgf_sheet_add_clip_event(wgf_sheet_t sheet, const char *clip_name, int clip_frame, const char *event_name);
WGF_API bool wgf_sheet_remove_clip_event(wgf_sheet_t sheet, const char *clip_name, int clip_frame,
                                         const char *event_name);
WGF_API bool wgf_sheet_remove_clip_events(wgf_sheet_t sheet, const char *clip_name);

#ifdef __cplusplus
}
#endif

#endif /* WGF_SHEET_H */
