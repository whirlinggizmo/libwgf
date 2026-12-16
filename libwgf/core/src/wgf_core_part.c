#include "wgf_core_part_priv.h"

#include <stddef.h>
#include <string.h>

#include "wgf_core_time_priv.h"

/* The optional parts' list (wgf_core_part_priv.h), in order. The main thread's alone:
 * parts install, update, and stop there. */

static wgf_core_priv_part_t *parts;
static bool framed; /* libwgf's frame runs the parts' updates: its app started core */

static struct {
    bool wanted; /* started: on from the next frame, so that every frame timed is timed whole */
    bool on;
    double frame[WGF_CORE_PRIV_TIMED_COUNT]; /* this frame's, so far */
    double last[WGF_CORE_PRIV_TIMED_COUNT];  /* the last frame's */
    double counted;                          /* the time counted in every part since timing began */
} timing;

void wgf_core_priv_timing_start(void)
{
    timing.wanted = true;
}

wgf_core_priv_timing_span_t wgf_core_priv_timing_begin(void)
{
    wgf_core_priv_timing_span_t span = {false, 0.0, 0.0};
    if (timing.on) {
        span.on = true;
        span.started = wgf_core_priv_time_monotonic();
        span.counted = timing.counted;
    }
    return span;
}

void wgf_core_priv_timing_end(wgf_core_priv_timing_span_t span, wgf_core_priv_timed_t timed)
{
    double elapsed;
    if (!span.on || !timing.on || timed <= WGF_CORE_PRIV_TIMED_NONE || timed >= WGF_CORE_PRIV_TIMED_COUNT) return;
    elapsed = wgf_core_priv_time_monotonic() - span.started;
    /* the spans within it counted in their own parts: what is left is its own */
    timing.frame[timed] += elapsed - (timing.counted - span.counted);
    timing.counted = span.counted + elapsed;
}

void wgf_core_priv_timing_end_frame(void)
{
    int i;
    for (i = 0; i < WGF_CORE_PRIV_TIMED_COUNT; i++) {
        timing.last[i] = timing.frame[i];
        timing.frame[i] = 0.0;
    }
    timing.on = timing.wanted;
}

double wgf_core_priv_timing_get(wgf_core_priv_timed_t timed)
{
    return timed > WGF_CORE_PRIV_TIMED_NONE && timed < WGF_CORE_PRIV_TIMED_COUNT ? timing.last[timed] : 0.0;
}

/* A part's update or tick, counted in what it is timed in while parts are timed. */
static void run(const wgf_core_priv_part_t *part, void (*step)(float), float dt)
{
    wgf_core_priv_timing_span_t span;
    if (!timing.on || part->timed == WGF_CORE_PRIV_TIMED_NONE) {
        step(dt);
        return;
    }
    span = wgf_core_priv_timing_begin();
    step(dt);
    wgf_core_priv_timing_end(span, part->timed);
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
        memset(&timing, 0, sizeof(timing));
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
