#ifndef WGF_GFX_ANIMATION_EVENTS_PRIV_H
#define WGF_GFX_ANIMATION_EVENTS_PRIV_H

#include <stdbool.h>

#include "mesh/wgf_gfx_mesh_record_priv.h"

/* The names of the events a model's or a sprite's clips passed and that aren't popped yet, oldest first; past the
 * most, the newest are dropped. Each is valid as long as the application runs. */
#define WGF_GFX_PRIV_EVENTS 32
typedef struct wgf_gfx_priv_events_t {
    const char *names[WGF_GFX_PRIV_EVENTS];
    int count;
} wgf_gfx_priv_events_t;

/* The events a clip passed moving from `from` to `to` seconds (not wrapped: past its length when it
 * looped), its length `duration`: each loop's again. `first`: play just started, so an event at its
 * start is passed too. */
void wgf_gfx_priv_events_pass(wgf_gfx_priv_events_t *events, const wgf_gfx_priv_mesh_record_t *clips, int animation,
                              float from, float to, float duration, bool loop, bool first);
/* An event passed, queued by its name; past the most, or out of memory, dropped. */
void wgf_gfx_priv_events_queue(wgf_gfx_priv_events_t *events, const char *name);
/* Whether an event, or a clip that has one, may be named `name`: 1 to 63 bytes. */
bool wgf_gfx_priv_events_nameable(const char *name);
/* The oldest removed, and returned; "" for none. */
const char *wgf_gfx_priv_events_pop(wgf_gfx_priv_events_t *events);

#endif
