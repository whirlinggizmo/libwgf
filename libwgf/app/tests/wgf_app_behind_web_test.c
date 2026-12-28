#include <stdio.h>
#include <stdlib.h>

#include <emscripten/em_js.h>

#include "wgf_app.h"
#include "wgf_loop.h"

/* A page on a GPU that is behind (tools/run_in_browser.py): its fences are made to say that no
 * frame is finished, then that all are. No more than three frames are left unfinished meanwhile,
 * the frames go on once they are finished, and a GPU that never says so is waited for no more
 * than a second. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

/* From now on no fence has passed; for `ms`, or for good at 0. */
EM_JS(void, hold_fences, (int ms), {
    var real = GLctx.getSyncParameter;
    GLctx.getSyncParameter = function() { return GLctx.UNSIGNALED; };
    Module.heldAt = performance.now();
    if (ms) setTimeout(function() { GLctx.getSyncParameter = real; }, ms);
})
EM_JS(double, since_held, (void), { return performance.now() - Module.heldAt; })

typedef struct run_t {
    int frames;
    int held;   /* the frame that held the fences; 0 while none are */
    int holds;
} run_t;

/* The first frame after a wait: no more than three were drawn since the last one known to be
 * finished, which are the one that held the fences and at most two after it. */
static void on_frame(void *user)
{
    run_t *run = user;
    run->frames++;
    if (run->held > 0 && since_held() >= 200.0) {
        expect(run->frames - run->held <= 3, "a frame waits while three before it are unfinished");
        if (run->holds == 2) {
            expect(since_held() >= 900.0 && since_held() < 5000.0, "a GPU that never answers is waited for a second");
            wgf_app_quit();
            return;
        }
        expect(wgf_loop_get_frame_delta_time() > 0.09f, "and its delta is the longest a frame has");
        run->held = 0;
    }
    if (run->held == 0 && run->frames % 10 == 5) {
        run->held = run->frames;
        hold_fences(++run->holds == 1 ? 300 : 0);
    }
}

static void on_shutdown(void *user)
{
    (void)user;
    exit(failures == 0 ? 0 : 1);
}

int main(void)
{
    static run_t run;
    expect(wgf_app_run(NULL, NULL, on_frame, on_shutdown, &run), "runs");
    return 0;
}
