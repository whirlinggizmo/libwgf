#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_handle.h"
#include "wgf_log.h"
#include "wgf_render.h"
#include "wgf_ui.h"
#include "wgf_ui_target_priv.h"

/* A render target's own UI, as Godot's SubViewport is: a surface retained for each target given
 * one, while the target lives, as many as there are (a gone target's slot taken by the next);
 * the screen's kept aside while one is begun. */

typedef struct kept_t {
    wgf_texture_t texture;
    void *surface;
} kept_t;

static kept_t *kept;
static int kept_count, kept_capacity;
static void *screen; /* the screen's surface while a target's UI is begun */
static int current = -1;
static struct {
    bool given;
    float x, y;
} pointer; /* for the next target's UI begun */

static void stop_targets(void)
{
    int i;
    for (i = 0; i < kept_count; i++) {
        wgf_ui_priv_free_surface(kept[i].surface);
        free(kept[i].surface);
    }
    free(kept);
    free(screen);
    kept = NULL;
    kept_count = kept_capacity = 0;
    screen = NULL;
    current = -1;
    pointer.given = false;
}

static void end_target(void)
{
    if (current >= 0) wgf_ui_priv_leave(kept[current].surface, screen);
    current = -1;
    wgf_render_end_target();
}

/* The slot of `target`'s surface: its own, else a gone target's (its surface let go of,
 * zeroed for this one), else a new one; -1 out of memory. */
static int slot_of(wgf_texture_t target)
{
    int i;
    void *surface;
    for (i = 0; i < kept_count; i++) {
        if (kept[i].texture == target) return i;
    }
    for (i = 0; i < kept_count; i++) {
        if (!wgf_handle_is_alive(kept[i].texture)) {
            wgf_ui_priv_free_surface(kept[i].surface);
            kept[i].texture = target;
            return i;
        }
    }
    if (kept_count == kept_capacity) {
        const int capacity = kept_capacity > 0 ? kept_capacity * 2 : 4;
        kept_t *grown = (kept_t *)realloc(kept, (size_t)capacity * sizeof(kept_t));
        if (grown == NULL) return -1;
        kept = grown;
        kept_capacity = capacity;
    }
    surface = calloc(1, wgf_ui_priv_surface_size());
    if (surface == NULL) return -1;
    kept[kept_count].texture = target;
    kept[kept_count].surface = surface;
    return kept_count++;
}

bool wgf_ui_set_pointer(float x, float y)
{
    if (!isfinite(x) || !isfinite(y)) return false;
    pointer.given = true;
    pointer.x = x;
    pointer.y = y;
    return true;
}

bool wgf_ui_begin_target(wgf_texture_t target)
{
    const bool pointed = pointer.given;
    int slot;
    pointer.given = false; /* this UI's alone */
    if (!wgf_ui_priv_can_begin("wgf_ui_begin_target")) return false;
    if (screen == NULL) {
        screen = calloc(1, wgf_ui_priv_surface_size());
        if (screen == NULL) {
            wgf_log_error("wgf_ui_begin_target: out of memory");
            return false;
        }
        wgf_ui_priv_set_targets_stop(stop_targets);
    }
    if (!wgf_render_begin_target(target)) return false; /* logged: not a target, inside one */
    slot = slot_of(target);
    if (slot < 0) {
        wgf_log_error("wgf_ui_begin_target: out of memory");
        wgf_render_end_target();
        return false;
    }
    current = slot;
    if (!wgf_ui_priv_enter(kept[slot].surface, screen, target, pointed, pointer.x, pointer.y, end_target)) {
        current = -1;
        wgf_render_end_target();
        return false;
    }
    return true;
}
