#ifndef WGF_UI_TARGET_PRIV_H
#define WGF_UI_TARGET_PRIV_H

#include <stdbool.h>
#include <stddef.h>

#include "wgf_texture.h"

/* A render target's own UI (wgf_ui_target.c), and what of wgf_ui.c it requires: a surface is
 * what a UI retains from frame to frame (its layout, focus, popups, scroll), the screen's or a
 * target's, swapped in while the target's UI is begun. Only wgf_ui_begin_target reaches
 * these, so an application that never calls it doesn't link any of its file. */

/* A surface's bytes, to allocate one (zeroed: one never begun). */
size_t wgf_ui_priv_surface_size(void);

/* Whether a UI may begin now (none begun, in a frame, the UI started); logged as `who` if not. */
bool wgf_ui_priv_can_begin(const char *who);

/* Begins the UI of `surface`, the target `target`'s, the screen's surface stored at `screen`:
 * answering the pointer at (x, y) in its pixels if `pointed`, else none, and no keys or pads.
 * wgf_ui_end calls `end` once it has laid out and drawn, which leaves it
 * (wgf_ui_priv_leave). False (logged) when it can't begin, the screen's UI as it was. */
bool wgf_ui_priv_enter(void *surface, void *screen, wgf_texture_t target, bool pointed, float x, float y,
                       void (*end)(void));

/* The target's UI left: stored back into `surface`, the screen's restored from `screen`. */
void wgf_ui_priv_leave(void *surface, const void *screen);

/* What a surface contains released (its layout's memory), and it zeroed. */
void wgf_ui_priv_free_surface(void *surface);

/* What releases the targets' surfaces as the UI stops. */
void wgf_ui_priv_set_targets_stop(void (*release)(void));

#endif
