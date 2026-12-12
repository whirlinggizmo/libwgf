#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L /* setenv */
#endif
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#include "wgf_app.h"
#include "wgf_app_autopilot_priv.h"
#include "wgf_presentation.h"
#include "wgf_probe.h"
#include "wgf_render.h"
#include "wgf_window.h"

/* A phone turned, headless, by an autopilot's rotate: a game made for landscape
 * (wgf_presentation_set_orientation) turned to portrait is held the wrong way and suspended, its
 * ticks stopped and the turn screen drawn over its frames, and turned back runs on; the window's turns seen once
 * each (wgf_window_is_orientation_changed); a portrait design used while the window is
 * taller (wgf_presentation_set_portrait); the autopilot's window.orientation and
 * window.orientation_correct probes; and a desktop's window, which an autopilot didn't turn, never held wrong
 * however tall it is. */

static int failures;
static int ticks, frames, changes;
static int desktop_turned; /* frames the desktop's tall window read held the wrong way */
static bool on_desktop;    /* the first run: a tall window, no autopilot */
static double triangles_turned, triangles_upright; /* the frame before's, as each frame read them */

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
    expect(wgf_presentation_set(WGF_PRESENTATION_MODE_FIT, 800, 600), "fit, 800 by 600");
    expect(wgf_presentation_set_portrait(600, 800) && wgf_presentation_get_portrait().x == 600.0f &&
               wgf_presentation_get_portrait().y == 800.0f,
           "a portrait design");
    expect(!wgf_presentation_set_portrait(-1, 800) && !wgf_presentation_set_portrait(0, 800) &&
               wgf_presentation_get_portrait().x == 600.0f,
           "a size below 0, or one side 0, refused");
    expect(!wgf_presentation_set_orientation((wgf_window_orientation_t)9), "no such orientation, refused");
    expect(wgf_presentation_set_orientation(WGF_WINDOW_ORIENTATION_LANDSCAPE) &&
               wgf_presentation_get_orientation() == WGF_WINDOW_ORIENTATION_LANDSCAPE,
           "made for landscape");
}

static void on_tick(void *user)
{
    (void)user;
    ticks++;
    wgf_probe_set_value("ticks", ticks);
}

static void on_frame(void *user)
{
    (void)user;
    frames++;
    if (on_desktop) {
        if (!wgf_presentation_is_orientation_correct()) desktop_turned++;
        if (frames == 6) wgf_app_quit();
        return;
    }
    if (frames > 1 && wgf_window_is_orientation_changed()) changes++; /* the first run's tall window left behind */
    wgf_probe_set_value("changes", changes);
    wgf_probe_set_value("design_width", wgf_presentation_get_width());
    wgf_probe_set_value("correct", wgf_presentation_is_orientation_correct());
    if (frames == 8) triangles_turned = wgf_render_get_triangle_count(); /* frame 6's: turned */
    if (frames == 15) triangles_upright = wgf_render_get_triangle_count();
}

static const char *autopilot_path = "wgf_app_turn_test.txt";

int main(void)
{
    FILE *f;
    /* a desktop's window, taller than wide: made for landscape, never held wrong */
    on_desktop = true;
    wgf_window_set_size(600, 800);
    wgf_app_start(on_init, on_tick, on_frame, NULL, NULL);
    while (wgf_app_step()) {
    }
    expect(desktop_turned == 0 && ticks >= 4, "a tall desktop window is never held wrong: its ticks run");
    on_desktop = false;
    ticks = frames = changes = 0;

    expect(wgf_app_enable_autopilot(), "the runner enabled");
    f = fopen(autopilot_path, "wb");
    if (f != NULL) {
        fputs("wgf-autopilot 1\n"
              "at 2 expect window.orientation == \"landscape\"\n"
              "at 2 expect window.orientation_correct == 1\n"
              "at 2 expect design_width == 800\n"
              "at 3 rotate                       # the phone turned upright\n"
              "at 5 expect window.orientation == \"portrait\"\n"
              "at 5 expect window.orientation_correct == 0\n"
              "at 5 expect correct == 0\n"
              "at 5 expect design_width == 600   # the portrait design\n"
              "at 5 expect changes == 1\n"
              "at 9 expect ticks <= 5            # suspended while held wrong\n"
              "at 10 rotate                      # and back\n"
              "at 12 expect window.orientation_correct == 1\n"
              "at 12 expect design_width == 800\n"
              "at 16 expect ticks >= 8           # running again\n"
              "at 16 expect changes == 2\n"
              "at 16 end\n",
              f);
        fclose(f);
    }
#if defined(_WIN32)
    _putenv_s("LIBWGF_AUTOPILOT", autopilot_path);
#else
    setenv("LIBWGF_AUTOPILOT", autopilot_path, 1);
#endif
    wgf_window_set_size(800, 600);
    wgf_app_start(on_init, on_tick, on_frame, NULL, NULL);
    while (wgf_app_step()) {
    }
    expect(wgf_app_priv_autopilot_has_passed() && wgf_app_priv_autopilot_get_failures() == 0, "the autopilot passes");
    /* the veil (2), the phone's four sides (2 each), and its speaker (2): 12 */
    expect(triangles_turned - triangles_upright >= 12.0,
           "the turn screen drawn whole over a turned frame (a veil, a phone, its speaker), and not over one upright");
    remove(autopilot_path);
    return failures == 0 ? 0 : 1;
}
