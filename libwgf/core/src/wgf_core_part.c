#include "wgf_core_part_priv.h"

#include <stddef.h>

/* The optional parts' list (wgf_core_part_priv.h), in order. The main thread's alone:
 * parts install, update, and stop there. */

static wgf_core_priv_part_t *parts;
static bool framed; /* libwgf's frame runs the parts' updates: its app started core */

/* The frame's work timed by part (wgf_core_timing.c), once it is asked for: NULL until then, so an
 * application that never asks doesn't link it. */
static const wgf_core_priv_timing_hooks_t *timing;

void wgf_core_priv_timing_set_hooks(const wgf_core_priv_timing_hooks_t *hooks)
{
    timing = hooks;
}

bool wgf_core_priv_timing_is_started(void)
{
    return timing != NULL;
}

void wgf_core_priv_timing_begin(void)
{
    if (timing != NULL) timing->begin();
}

void wgf_core_priv_timing_end(wgf_core_priv_timed_t timed)
{
    if (timing != NULL) timing->end(timed);
}

void wgf_core_priv_timing_end_frame(void)
{
    if (timing != NULL) timing->end_frame();
}

/* A part's update or tick, counted in what it is timed in while parts are timed. */
static void run(const wgf_core_priv_part_t *part, void (*step)(float), float dt)
{
    if (part->timed != WGF_CORE_PRIV_TIMED_NONE) wgf_core_priv_timing_begin();
    step(dt);
    if (part->timed != WGF_CORE_PRIV_TIMED_NONE) wgf_core_priv_timing_end(part->timed);
}

void wgf_core_priv_part_install(wgf_core_priv_part_t *part)
{
    wgf_core_priv_part_t **at = &parts;
    if (part->installed) return;
    while (*at != NULL && (*at)->order <= part->order) at = &(*at)->next;
    part->next = *at;
    part->installed = true;
    *at = part;
}

void wgf_core_priv_part_update(float dt)
{
    const wgf_core_priv_part_t *part;
    for (part = parts; part != NULL; part = part->next) {
        if (part->update != NULL) run(part, part->update, dt);
    }
}

void wgf_core_priv_part_update_orders(wgf_core_priv_part_order_t first, wgf_core_priv_part_order_t last, float dt)
{
    const wgf_core_priv_part_t *part;
    for (part = parts; part != NULL; part = part->next) {
        if (part->order >= first && part->order <= last && part->update != NULL) part->update(dt);
    }
}

void wgf_core_priv_part_set_framed(void)
{
    framed = true;
}

bool wgf_core_priv_part_is_framed(void)
{
    return framed;
}

static float fraction;
static bool suspended;

void wgf_core_priv_set_suspended(bool to)
{
    suspended = to;
}

bool wgf_core_priv_is_suspended(void)
{
    return suspended;
}

void wgf_core_priv_part_set_fraction(float tick_fraction)
{
    fraction = tick_fraction;
}

float wgf_core_priv_part_get_fraction(void)
{
    return fraction;
}

void wgf_core_priv_part_begin_frame(void)
{
    const wgf_core_priv_part_t *part;
    for (part = parts; part != NULL; part = part->next) {
        if (part->begin_frame != NULL) part->begin_frame();
    }
}

void wgf_core_priv_part_tick_begin(void)
{
    const wgf_core_priv_part_t *part;
    for (part = parts; part != NULL; part = part->next) {
        if (part->tick_begin != NULL) part->tick_begin();
    }
}

void wgf_core_priv_part_tick(float dt)
{
    const wgf_core_priv_part_t *part;
    for (part = parts; part != NULL; part = part->next) {
        if (part->tick != NULL) run(part, part->tick, dt);
    }
}

void wgf_core_priv_part_stop(wgf_core_priv_part_layer_t layer)
{
    wgf_core_priv_part_t **at;
    const wgf_core_priv_part_t *part;
    for (part = parts; part != NULL; part = part->next) {
        if (part->layer == layer && part->stop != NULL) part->stop();
    }
    if (layer == WGF_CORE_PRIV_PART_LAYER_ASSET) { /* the last layer stopped: core's shutdown */
        framed = false;
        timing = NULL;
    }
    at = &parts;
    while (*at != NULL) {
        wgf_core_priv_part_t *next = (*at)->next;
        if ((*at)->layer == layer) {
            (*at)->installed = false;
            (*at)->next = NULL;
            *at = next;
        } else {
            at = &(*at)->next;
        }
    }
}

const wgf_core_priv_part_t *wgf_core_priv_part_list(void)
{
    return parts;
}
