#include <stdio.h>
#include <stdlib.h>

#include <emscripten/em_js.h>

#include "wgf_app.h"

/* A page's GPU made to finish each frame a set time after it (tools/run_in_browser.py), on a clock
 * of the test's own, which goes on by a set step at each frame the browser offers. Frames aren't
 * limited while the GPU keeps up, nor while it is a little behind; far behind, three are left
 * unfinished at most, until it has kept up for a second; and one that never answers is waited for
 * no more than a second. */

typedef struct phase_t {
    const char *what;
    int step, lag;               /* ms between the frames offered, and until one is finished */
    int least, most;             /* frames drawn, of its 200 offered */
    int least_late, most_late;   /* fences made in its last 50 */
} phase_t;

static const phase_t phases[] = {
    {"keeping up: each frame drawn, without a fence", 16, 20, 199, 200, 0, 0},
    {"a little behind: each frame drawn, a fence now and then", 30, 150, 199, 200, 1, 10},
    {"far behind: three unfinished at most", 30, 400, 40, 70, 5, 50},
    {"keeping up again: the limit over within two seconds, and no fence", 16, 20, 100, 200, 0, 0},
    {"far behind again: limited again", 30, 400, 40, 70, 5, 50},
    {"never finished: a frame a second", 30, 1000000, 4, 12, 0, 50},
};
enum { PHASES = sizeof(phases) / sizeof(phases[0]) };

static int failures;

EM_JS(void, take_clock, (void), {
    var real = requestAnimationFrame;
    var t = Module.test = { now: performance.now(), step: 16, lag: 20, offered: 0, drawn: 0, made: 0, late: 0 };
    performance.now = function() { return t.now; };
    globalThis.requestAnimationFrame = function(f) {
        return real(function() {
            t.now += t.step;
            t.offered++;
            f(t.now);
        });
    };
    var make = GLctx.fenceSync;
    GLctx.fenceSync = function(condition, flags) {
        var sync = make.call(GLctx, condition, flags);
        sync.madeAt = t.now;
        t.made++;
        if (t.offered > 150) t.late++;
        return sync;
    };
    GLctx.getSyncParameter = function(sync) {
        return t.now - sync.madeAt >= t.lag ? GLctx.SIGNALED : GLctx.UNSIGNALED;
    };
})
EM_JS(void, set_phase, (int step, int lag), {
    Object.assign(Module.test, { step: step, lag: lag, offered: 0, drawn: 0, made: 0, late: 0 });
})
EM_JS(int, count_drawn, (void), { return ++Module.test.drawn; })
EM_JS(int, get_offered, (void), { return Module.test.offered; })
EM_JS(int, get_late, (void), { return Module.test.late; })

static void on_frame(void *user)
{
    int *phase = user;
    int drawn;
    if (*phase < 0) {
        take_clock();
        *phase = 0;
        set_phase(phases[0].step, phases[0].lag);
        return;
    }
    drawn = count_drawn();
    if (get_offered() < 200) return;
    {
        const phase_t *now = &phases[*phase];
        const int late = get_late();
        const int offered = get_offered();
        if (drawn < now->least || drawn > now->most + offered - 200 || late < now->least_late ||
            late > now->most_late) {
            printf("FAIL: %s: %d of %d drawn, %d fences in the last 50\n", now->what, drawn, offered, late);
            failures++;
        }
    }
    if (++*phase == PHASES) {
        wgf_app_quit();
        return;
    }
    set_phase(phases[*phase].step, phases[*phase].lag);
}

static void on_shutdown(void *user)
{
    (void)user;
    exit(failures == 0 ? 0 : 1);
}

int main(void)
{
    static int phase = -1;
    if (!wgf_app_run(NULL, NULL, on_frame, on_shutdown, &phase)) return 1;
    return 0;
}
