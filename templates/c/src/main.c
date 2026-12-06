#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_color.h"
#include "wgf_component.h"
#include "wgf_draw.h"
#include "wgf_keyboard.h"
#include "wgf_log.h"
#include "wgf_motion.h"
#include "wgf_mouse.h"
#include "wgf_presentation.h"
#include "wgf_probe.h"
#include "wgf_render.h"
#include "wgf_shape2d.h"
#include "wgf_stage2d.h"
#include "wgf_window.h"

/* @NAME@, an application on libwgf in C: a ship that the ecs turns, its turn reversed by Space, a
 * click, or a tap (a finger is the mouse, by default). */

static int frames, flips;
static wgf_actor_t world, ship;

static void init(void *user)
{
    static const float outline[8] = {18.0f, 0.0f, -12.0f, -10.0f, -6.0f, 0.0f, -12.0f, 10.0f};
    (void)user;
    wgf_asset_set_host("assets"); /* the application's files, beside it everywhere */
    wgf_render_set_clear_color(wgf_color_make(12, 14, 22, 255));
    world = wgf_stage2d_create();
    /* an actor: a shape, which the ecs moves (its motion's spin); the application only sets its intent */
    ship = wgf_shape2d_create();
    wgf_shape2d_set_polygon(ship, outline, 8);
    wgf_shape2d_set_outline(ship, 2.0f);
    wgf_shape2d_set_color(ship, WGF_COLOR_SKYBLUE);
    wgf_actor_set_parent(ship, world);
    wgf_actor_set_name(ship, "ship");
    wgf_actor_set_position(ship, 400.0f, 300.0f, 0.0f);
    wgf_actor_add_component(ship, WGF_COMPONENT_MOTION);
    wgf_motion_set_spin(ship, 0.0f, 0.0f, 1.2f);
}

static void frame(void *user)
{
    (void)user;
    frames++;
    if (wgf_keyboard_is_pressed(WGF_KEY_SPACE) || wgf_mouse_is_pressed(WGF_MOUSE_BUTTON_LEFT)) {
        flips++;
        wgf_motion_set_spin(ship, 0.0f, 0.0f, -wgf_motion_get_spin(ship).z);
    }
    wgf_probe_set_value("frames", frames); /* probes: what an autopilot expects on */
    wgf_probe_set_value("flips", flips);
    if (frames % 60 == 0) wgf_log_info("hello, frame %d", frames);
    wgf_stage2d_draw(world);
    wgf_draw_text(0, "@NAME@", 12.0f, 12.0f, 20.0f, WGF_COLOR_WHITE);
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
}

int main(void)
{
    wgf_window_set_title("@NAME@");
    wgf_presentation_set(WGF_PRESENTATION_MODE_FIT, 800, 600); /* the design, fitted to the window or the page */
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
