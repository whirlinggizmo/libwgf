#ifndef WGF_TIME_H
#define WGF_TIME_H

#include "wgf.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Time: the seconds since the runtime started, on a clock that never goes back.
 *
 * A game's steps are the tick's and the frame's, whose times are the loop's (wgf_loop.h). */

/* Returns the seconds since the runtime started.
 *
 * The clock is monotonic: it never goes back, and changes to the wall clock don't move it.
 * Returns 0 if core isn't running. */
WGF_API double wgf_time_get_seconds(void);

#ifdef __cplusplus
}
#endif

#endif
