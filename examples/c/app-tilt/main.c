#include <stdio.h>

#include "wgf_app.h"
#include "wgf_color.h"
#include "wgf_draw.h"
#include "wgf_keyboard.h"
#include "wgf_loop.h"
#include "wgf_mouse.h"
#include "wgf_presentation.h"
#include "wgf_render.h"
#include "wgf_tilt.h"
#include "wgf_window.h"

/* The device's tilt rolling a ball: tilt the phone or tablet and the ball rolls that way, its
 * speed the tilt's. The tilt's status and readings are written above. A tap (or a click, or
 * Space) measures level again from how the device is held next. On a page where permission is
 * required, it is requested at the first tap. Escape quits where quitting means anything.
 *
 * Without a sensor (a desktop) the status reads UNAVAILABLE and the ball stays put. */

#define WIDTH 800.0f
#define HEIGHT 600.0f
#define RADIUS 24.0f
#define SPEED 600.0f /* a full tilt's pixels a second */

static float ball_x = WIDTH / 2.0f, ball_y = HEIGHT / 2.0f;

static const char *status_name(wgf_tilt_status_t status)
{
    switch (status) {
        case WGF_TILT_STATUS_OFF: return "off";
        case WGF_TILT_STATUS_WAITING_FOR_TAP: return "waiting for a tap";
        case WGF_TILT_STATUS_STARTING: return "starting";
        case WGF_TILT_STATUS_ON: return "on";
        case WGF_TILT_STATUS_REFUSED: return "refused";
        case WGF_TILT_STATUS_UNAVAILABLE: return "unavailable";
        case WGF_TILT_STATUS_NEEDS_HTTPS: return "needs https";
    }
    return "?";
}

static float clamp(float value, float low, float high)
{
    return value < low ? low : value > high ? high : value;
}

static void init(void *user)
{
    (void)user;
    wgf_render_set_clear_color(wgf_color_make(16, 20, 28, 255));
    wgf_tilt_request(true);
}

static void frame(void *user)
{
    const float dt = wgf_loop_get_frame_delta_time();
    char line[128];
    (void)user;
    if (wgf_mouse_is_pressed(WGF_MOUSE_BUTTON_LEFT) || wgf_keyboard_is_pressed(WGF_KEY_SPACE)) {
        wgf_tilt_calibrate();
    }
    ball_x = clamp(ball_x + SPEED * wgf_tilt_get_x() * dt, RADIUS, WIDTH - RADIUS);
    ball_y = clamp(ball_y + SPEED * wgf_tilt_get_y() * dt, RADIUS, HEIGHT - RADIUS);

    wgf_draw_rectangle_lines(4.0f, 4.0f, WIDTH - 8.0f, HEIGHT - 8.0f, 2.0f, WGF_COLOR_GRAY);
    wgf_draw_circle_lines(WIDTH / 2.0f, HEIGHT / 2.0f, RADIUS + 6.0f, 1.0f, WGF_COLOR_DARKGRAY);
    wgf_draw_circle(ball_x, ball_y, RADIUS, wgf_tilt_is_ready() ? WGF_COLOR_SKYBLUE : WGF_COLOR_GRAY);
    wgf_draw_text(0, "libwgf tilt", 20.0f, 20.0f, 24.0f, WGF_COLOR_WHITE);
    snprintf(line, sizeof(line), "status %s%s   x %+.2f  y %+.2f", status_name(wgf_tilt_get_status()),
             wgf_tilt_is_calibrating() ? " (measuring level)" : "", (double)wgf_tilt_get_x(),
             (double)wgf_tilt_get_y());
    wgf_draw_text(0, line, 20.0f, 52.0f, 16.0f, WGF_COLOR_LIGHTGRAY);
    wgf_draw_text(0, "tap to measure level again", 20.0f, 74.0f, 16.0f, WGF_COLOR_GRAY);
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
}

int main(void)
{
    wgf_window_set_title("libwgf tilt");
    wgf_window_set_size(800, 600);
    wgf_presentation_set(WGF_PRESENTATION_MODE_FIT, 800, 600);
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
