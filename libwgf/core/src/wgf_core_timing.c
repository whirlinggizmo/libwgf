#include <stdbool.h>
#include <string.h>

#include "wgf_core_part_priv.h"
#include "wgf_core_time_priv.h"

/* The frame's work timed by part (wgf_core_part_priv.h): linked by what asks for the figures alone,
 * and reached through the hooks set as it does. */

#define DEEPEST 16 /* spans within one another: past it, one isn't counted apart */

static struct {
    bool on;                                 /* on from the frame after it is started */
    double frame[WGF_CORE_PRIV_TIMED_COUNT]; /* this frame's, so far */
    double last[WGF_CORE_PRIV_TIMED_COUNT];  /* the last frame's */
    double counted;                          /* the time counted in every part since timing began */
    /* the spans begun and not ended: when each began, and the time counted by then */
    struct {
        double started, counted;
    } spans[DEEPEST];
    int depth;
} timing;

static void begin(void)
{
    if (timing.on && timing.depth < DEEPEST) {
        timing.spans[timing.depth].started = wgf_core_priv_time_monotonic();
        timing.spans[timing.depth].counted = timing.counted;
    }
    timing.depth++;
}

static void end(wgf_core_priv_timed_t timed)
{
    double elapsed;
    if (timing.depth == 0) return; /* begun before timing was started */
    if (--timing.depth >= DEEPEST || !timing.on) return;
    if (timed <= WGF_CORE_PRIV_TIMED_NONE || timed >= WGF_CORE_PRIV_TIMED_COUNT) return;
    elapsed = wgf_core_priv_time_monotonic() - timing.spans[timing.depth].started;
    /* the spans within it counted in their own parts: what is left is its own */
    timing.frame[timed] += elapsed - (timing.counted - timing.spans[timing.depth].counted);
    timing.counted = timing.spans[timing.depth].counted + elapsed;
}

static void end_frame(void)
{
    memcpy(timing.last, timing.frame, sizeof(timing.last));
    memset(timing.frame, 0, sizeof(timing.frame));
    timing.on = true;
    timing.depth = 0;
}

static const wgf_core_priv_timing_hooks_t hooks = {begin, end, end_frame};

void wgf_core_priv_timing_start(void)
{
    if (wgf_core_priv_timing_is_started()) return;
    memset(&timing, 0, sizeof(timing)); /* core was shut down since, or it is the first query */
    wgf_core_priv_timing_set_hooks(&hooks);
}

double wgf_core_priv_timing_get(wgf_core_priv_timed_t timed)
{
    return timed > WGF_CORE_PRIV_TIMED_NONE && timed < WGF_CORE_PRIV_TIMED_COUNT ? timing.last[timed] : 0.0;
}
