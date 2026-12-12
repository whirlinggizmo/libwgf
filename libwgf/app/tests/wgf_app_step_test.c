#include <stdio.h>

#include "wgf_app.h"
#include "wgf_loop.h"

/* A headless run stepped by the application (wgf_app_start, _step, _stop): init at the start, one
 * frame a step, the refusals, the quit's step calling shutdown, and a stop ending the run at once. */

static int failures;
static int inits, frames, shutdowns;
static bool stepped_inside, stopped_inside, started_inside;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static void on_init(void *user)
{
    (void)user;
    inits++;
    stepped_inside = wgf_app_step();
    stopped_inside = wgf_app_stop();
}

static void on_frame(void *user)
{
    (void)user;
    frames++;
    if (wgf_app_step()) stepped_inside = true;
    if (wgf_app_stop()) stopped_inside = true;
    if (wgf_app_start(NULL, NULL, NULL, NULL, NULL)) started_inside = true;
    if (*(const int *)user > 0 && frames == *(const int *)user) wgf_app_quit();
}

static void on_shutdown(void *user)
{
    (void)user;
    shutdowns++;
}

int main(void)
{
    static int quit_at = 0;
    expect(!wgf_app_step(), "a step without a run is refused");
    expect(!wgf_app_stop(), "a stop without a run is refused");

    /* stepped until the application quits */
    quit_at = 5;
    expect(wgf_app_start(on_init, NULL, on_frame, on_shutdown, &quit_at), "a headless run starts");
    expect(wgf_app_is_running(), "and is running");
    expect(inits == 1 && frames == 0, "init ran at the start, and no frame yet");
    expect(!wgf_app_start(on_init, NULL, on_frame, on_shutdown, &quit_at), "a second start is refused");
    expect(!wgf_app_run(on_init, NULL, on_frame, on_shutdown, &quit_at), "a run beside it is refused");
    expect(wgf_app_step() && frames == 1, "a step runs one frame");
    expect(wgf_app_step() && frames == 2, "and the next another");
    expect(wgf_loop_get_frame_delta_time() > 0.0f, "a stepped frame has a delta");
    while (wgf_app_step()) {
    }
    expect(frames == 5 && shutdowns == 1, "the step after the quit called shutdown");
    expect(!wgf_app_is_running(), "and the run has ended");
    expect(!wgf_app_step(), "a step after the run's end is refused");
    expect(!stepped_inside && !stopped_inside && !started_inside,
           "the run's callbacks can't step, stop, or start it");

    /* stopped at once */
    inits = frames = shutdowns = 0;
    quit_at = 0;
    expect(wgf_app_start(on_init, NULL, on_frame, on_shutdown, &quit_at), "a second run starts");
    expect(wgf_app_step() && wgf_app_step() && frames == 2, "and steps");
    expect(wgf_app_stop() && shutdowns == 1 && !wgf_app_is_running(), "a stop calls shutdown and ends it");
    expect(!wgf_app_stop() && !wgf_app_step(), "and a stop or step after it is refused");

    if (failures == 0) printf("wgf_app_step_test: passed\n");
    return failures == 0 ? 0 : 1;
}
