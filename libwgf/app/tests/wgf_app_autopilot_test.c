#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L /* setenv */
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_app.h"
#include "wgf_app_autopilot_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_gamepad.h"
#include "wgf_input.h"
#include "wgf_keyboard.h"
#include "wgf_log.h"
#include "wgf_loop.h"
#include "wgf_mouse.h"
#include "wgf_probe.h"
#include "wgf_rng.h"
#include "wgf_touch.h"

/* Autopilot runs, headless, stepped as an application runs (wgf_app_step): an autopilot's inputs
 * reach the application's ticks at their frames, its expectations pass and fail as the
 * probes report, its time is a display frame a frame, its seed is the random numbers',
 * its end quits; a dump queries each part for its state; and an autopilot that can't be read
 * doesn't run. */

static int failures;

/* A part with state to dump, as the ecs is: how often it was queried. */
static int dumps;
static const char *dump_part(void)
{
    dumps++;
    return "first line\nsecond line";
}
static wgf_core_priv_part_t dumping = {.name = "test", .layer = WGF_CORE_PRIV_PART_LAYER_ASSET,
                                       .order = WGF_CORE_PRIV_PART_ASSET, .dump = dump_part};

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

typedef struct run_t {
    int ticks;
    int frames;
    int seed;
    int deltas_exact; /* every frame's delta exactly a sixtieth */
    int presses;
    int typed; /* the last character typed */
    float first_random;
} run_t;

static bool log_an_error;

static void on_init(void *user)
{
    run_t *run = user;
    if (log_an_error) {
        wgf_log_warn("a door creaks");
        wgf_log_error("the lamp is out");
    }
    run->seed = wgf_rng_get_seed(WGF_RNG_GLOBAL);
    run->first_random = wgf_rng_next_float(WGF_RNG_GLOBAL);
    run->deltas_exact = 1;
}

static void on_tick(void *user)
{
    run_t *run = user;
    run->ticks++;
    if (wgf_keyboard_is_pressed(WGF_KEY_SPACE)) run->presses++;
    wgf_probe_set_value("ticks", run->ticks);
    wgf_probe_set_value("presses", run->presses);
    wgf_probe_set_value("space_down", wgf_keyboard_is_down(WGF_KEY_SPACE));
    wgf_probe_set_value("mouse_x", wgf_mouse_get_position().x);
    wgf_probe_set_value("mouse_left", wgf_mouse_is_down(WGF_MOUSE_BUTTON_LEFT));
    wgf_probe_set_value("pad_connected", wgf_gamepad_is_connected(1));
    wgf_probe_set_value("pad_south", wgf_gamepad_is_down(1, WGF_GAMEPAD_BUTTON_SOUTH));
    wgf_probe_set_value("pad_x", wgf_gamepad_get_stick(1, WGF_GAMEPAD_STICK_LEFT).x);
    wgf_probe_set_value("touches", wgf_touch_get_count());
    wgf_probe_set_value("touch_x", wgf_touch_get_count() > 0 ? wgf_touch_get_position(wgf_touch_get_id(0)).x : -1.0f);
}

static void on_frame(void *user)
{
    run_t *run = user;
    run->frames++;
    if (wgf_loop_get_frame_delta_time() != (float)(1.0 / 60.0)) run->deltas_exact = 0;
    if (wgf_input_get_chars()[0] != '\0') {
        run->typed = (unsigned char)wgf_input_get_chars()[0];
        wgf_probe_set_value("typed", run->typed);
    }
    wgf_probe_set_text("screen", run->frames < 5 ? "title" : "race \"one\" # 1");
}

static const char *autopilot_path = "wgf_app_autopilot_test.txt";
static void write_autopilot(const char *text)
{
    FILE *f = fopen(autopilot_path, "wb");
    if (f != NULL) {
        fputs(text, f);
        fclose(f);
    }
}

static void run_autopilot(const char *text, run_t *run)
{
    write_autopilot(text);
    memset(run, 0, sizeof(*run));
    wgf_app_start(on_init, on_tick, on_frame, NULL, run);
    while (wgf_app_step()) {
    }
}

static const char *passing =
    "wgf-autopilot 1\n"
    "# every kind of input, and checks after each\n"
    "seed 1234\n"
    "at 2 key tap space\n"
    "at 2 expect presses == 1\n"
    "at 2 expect space_down == 1     # down during frame 2's tick\n"
    "at 3 expect space_down == 0     # up at frame 3\n"
    "at 4 key down space\n"
    "at 6 key up space\n"
    "at 7 expect presses == 2\n"
    "at 8 mouse move 120 45\n"
    "at 8 mouse down left\n"
    "at 8 expect mouse_x == 120\n"
    "at 8 expect mouse_left == 1\n"
    "at 9 mouse up left\n"
    "at 9 expect mouse_left == 0\n"
    "at 10 text A\n"
    "at 10 expect typed == 65\n"
    "at 11 pad 1 connect\n"
    "at 12 pad 1 down south\n"
    "at 12 pad 1 axis left_x 1\n"
    "at 12 expect pad_connected == 1\n"
    "at 12 expect pad_south == 1\n"
    "at 12 expect pad_x > 0.9\n"
    "at 13 pad 1 up south\n"
    "at 13 expect pad_south == 0\n"
    "at 14 touch down 3 50 60\n"
    "at 14 expect touches == 1\n"
    "at 15 touch move 3 55 60\n"
    "at 15 expect touch_x == 55\n"
    "at 16 touch up 3 56 60\n"
    "at 17 expect touches == 0\n"
    "at 29 expect ticks == 30        # one tick a frame: 60 a second, a sixtieth a frame\n"
    "at 29 log thirty frames\n"
    "at 29 screenshot thirty\n"
    "at 29 end\n";

int main(void)
{
    run_t run;
    float seeded_first;
    expect(wgf_app_enable_autopilot() && wgf_app_is_autopilot_enabled(), "the runner enabled");
    wgf_app_priv_set_exit_on_autopilot_failure(false); /* several fail on purpose, in this process */

#if defined(_WIN32)
    _putenv_s("LIBWGF_AUTOPILOT", autopilot_path);
#else
    setenv("LIBWGF_AUTOPILOT", autopilot_path, 1);
#endif

    run_autopilot(passing, &run);
    expect(wgf_app_priv_autopilot_has_passed() && wgf_app_priv_autopilot_get_failures() == 0, "the autopilot passes");
    expect(!wgf_app_priv_autopilot_stop(30), "a passing autopilot isn't a failed run");
    expect(run.frames == 30, "it ended after its end's frame");
    expect(run.ticks == 30, "a tick a frame");
    expect(run.deltas_exact, "every frame lasted a sixtieth of a second");
    expect(run.seed == 1234, "the autopilot's seed, set before init");
    seeded_first = run.first_random;
    expect(run.presses == 2, "a tap and a hold, each pressed once");

    run_autopilot(passing, &run);
    expect(run.first_random == seeded_first, "the same seed, the same numbers");

    run_autopilot("wgf-autopilot 1\n"
               "at 3 expect presses == 1\n" /* a key wasn't pressed */
               "at 3 expect never_set > 0\n"
               "at 4 expect ticks == 5\n"
               "at 5 end\n",
               &run);
    expect(!wgf_app_priv_autopilot_has_passed() && wgf_app_priv_autopilot_get_failures() == 2,
           "a wrong value and a probe never set fail, the right one doesn't");
    expect(run.frames == 6, "a failing autopilot still runs to its end");
    expect(wgf_app_priv_autopilot_stop(6), "a failing autopilot is a failed run (natively, status 1)");

    /* a wait: the autopilot's clock held at its frame until the probe holds, the
       application's frames going on, every later line its distance from the wait */
    run_autopilot("wgf-autopilot 1\n"
               "at 2 wait ticks >= 10\n" /* frame 2 has had 3 ticks: the application's frame 9 has had 10 */
               "at 2 expect ticks == 10\n"
               "at 3 expect ticks == 11\n"
               "at 4 end\n",
               &run);
    expect(wgf_app_priv_autopilot_has_passed() && wgf_app_priv_autopilot_get_failures() == 0,
           "a wait holds until its probe does, and what follows it at its frame runs then");
    expect(run.frames == 12, "the application's frames went on through the wait, the end its distance after");
    run_autopilot("wgf-autopilot 1\n"
               "at 2 wait ticks >= 10 within 90 # its own longest\n"
               "at 2 expect ticks == 10\n"
               "at 4 end\n",
               &run);
    expect(wgf_app_priv_autopilot_has_passed() && run.frames == 12, "a wait with its own longest, read and held");

    wgf_core_priv_part_install(&dumping);
    run_autopilot("wgf-autopilot 1\nat 2 dump\nat 3 dump\nat 4 end\n", &run);
    expect(wgf_app_priv_autopilot_has_passed() && dumps == 2, "each dump queries the part for its state");

    /* text probes: equal or not, quoted with escapes, a # inside the quotes not a comment;
       a wait for text; and a text expectation failing */
    run_autopilot("wgf-autopilot 1\n"
               "at 2 expect screen == \"title\"   # a comment after the text\n"
               "at 2 expect screen != \"race\"\n"
               "at 3 wait screen == \"race \\\"one\\\" # 1\"\n"
               "at 3 expect ticks == 5\n"
               "at 4 end\n",
               &run);
    expect(wgf_app_priv_autopilot_has_passed() && wgf_app_priv_autopilot_get_failures() == 0,
           "text compared, quoted with escapes, waited for");
    run_autopilot("wgf-autopilot 1\nat 2 expect screen == \"race\"\nat 2 expect nothing == \"\"\nat 3 end\n", &run);
    expect(!wgf_app_priv_autopilot_has_passed() && wgf_app_priv_autopilot_get_failures() == 2,
           "other text, and a probe never set, fail");

    /* the numbers an autopilot reads: decimals with a point and an exponent, either sign */
    run_autopilot("wgf-autopilot 1\n"
               "at 3 expect ticks == 4e0\n"
               "at 3 expect ticks == +4.000\n"
               "at 3 expect ticks > .35e1\n"
               "at 3 expect ticks < 450E-2\n"
               "at 3 expect ticks > -1.5\n"
               "at 4 end\n",
               &run);
    expect(wgf_app_priv_autopilot_has_passed() && wgf_app_priv_autopilot_get_failures() == 0,
           "numbers with points, exponents, and signs read as they say");

    run_autopilot("wgf-autopilot 1\nat 2 key tap nosuchkey\nat 4 end\n", &run);
    expect(run.frames == 0, "an autopilot that can't be read ends the application before its first frame");

    /* what the parser refuses, each alone */
    {
        static const char *const bad[] = {
            "",                                       /* no header */
            "wgf-autopilot 2\n",                         /* another version */
            "wgf-autopilot 1\nat -1 end\n",              /* a frame before 0 */
            "wgf-autopilot 1\nat x end\n",               /* not a number */
            "wgf-autopilot 1\nat 1\n",                   /* no command */
            "wgf-autopilot 1\nat 1 jump\n",              /* no such command */
            "wgf-autopilot 1\nat 1 key press a\n",       /* no such verb */
            "wgf-autopilot 1\nat 1 mouse click thumb\n", /* no such button */
            "wgf-autopilot 1\nat 1 pad 4 connect\n",     /* pads are 0 to 3 */
            "wgf-autopilot 1\nat 1 pad 0 axis left_x 2\n",
            "wgf-autopilot 1\nat 1 expect score ~ 3\n",  /* no such operator */
            "wgf-autopilot 1\nat 1 expect score == nan\n",
            "wgf-autopilot 1\nat 1 expect score == 1e\n",   /* an exponent with no digits */
            "wgf-autopilot 1\nat 1 expect score == .\n",    /* a point with no digits */
            "wgf-autopilot 1\nat 1 expect score == 0x10\n", /* hex: an autopilot's numbers are decimal */
            "wgf-autopilot 1\nat 1 expect score == 1e999\n", /* not finite */
            "wgf-autopilot 1\nat 1 expect score == 2,5\n",
            "wgf-autopilot 1\nat 1 end\nat 2 end\n",     /* two ends */
            "wgf-autopilot 1\nat 1 end extra\n",         /* more than the command accepts */
            "wgf-autopilot 1\nat 1 key tap a\nseed 3\n", /* a seed after the commands */
            "wgf-autopilot 1\nallow error\n",             /* which */
            "wgf-autopilot 1\nallow warning x\n",         /* only an error fails a run */
            "wgf-autopilot 1\nat 1 key tap a\nallow error x\n", /* after the commands */
            "wgf-autopilot 1\nwait 3\n",                 /* not a line the format has */
            "wgf-autopilot 1\nat 1 wait score ~ 3\n",    /* no such operator */
            "wgf-autopilot 1\nat 1 wait score == 1 2\n", /* more than the command accepts */
            "wgf-autopilot 1\nat 1 wait score == 1 within\n",    /* within no time */
            "wgf-autopilot 1\nat 1 wait score == 1 within 0\n",  /* within 0 seconds */
            "wgf-autopilot 1\nat 1 expect score == 1 within 5\n", /* an expect doesn't have a longest */
            "wgf-autopilot 1\nat 1 text\n",              /* nothing to type */
            "wgf-autopilot 1\nat 1 log \x01\n",          /* a control character */
            "wgf-autopilot 1\nat 1 expect screen < \"a\"\n",     /* text compared with < */
            "wgf-autopilot 1\nat 1 expect screen == \"open\n",     /* not closed */
            "wgf-autopilot 1\nat 1 expect screen == \"a\" b\n",   /* more after it */
        };
        size_t i;
        for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
            if (wgf_app_priv_autopilot_start_text(bad[i])) printf("FAIL: accepted bad autopilot %u\n", (unsigned)i);
            expect(!wgf_app_priv_autopilot_is_running(), "a bad autopilot doesn't run");
            expect(wgf_app_priv_autopilot_stop(0), "a bad autopilot is a failed run");
        }
        expect(wgf_app_priv_autopilot_start_text("wgf-autopilot 1 # the header\n\n  # nothing else\n"),
               "comments, blank lines, and no commands are an autopilot");
        wgf_app_priv_autopilot_stop(0);
    }
    { /* an error logged fails the run, whatever its expectations; one it allows doesn't, nor does a warning */
        static const struct {
            const char *text;
            bool passes;
        } runs[] = {{"wgf-autopilot 1\nat 3 expect ticks >= 1\nat 3 end\n", false},
                    {"wgf-autopilot 1\nallow error the lamp\nat 3 end\n", true},
                    {"wgf-autopilot 1\nallow error lamp is out\nallow error door\nat 3 end\n", true},
                    {"wgf-autopilot 1\nallow error the door\nat 3 end\n", false}};
        size_t i;
        for (i = 0; i < sizeof(runs) / sizeof(runs[0]); i++) {
            log_an_error = true;
            run_autopilot(runs[i].text, &run);
            expect(wgf_app_priv_autopilot_has_passed() == runs[i].passes, runs[i].text);
        }
        log_an_error = false;
        run_autopilot("wgf-autopilot 1\nat 3 end\n", &run);
        expect(wgf_app_priv_autopilot_has_passed(), "without an error, a run after one that failed passes");
    }
    remove(autopilot_path);
    return failures == 0 ? 0 : 1;
}
