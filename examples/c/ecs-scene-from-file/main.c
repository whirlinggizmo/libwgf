#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_color.h"
#include "wgf_keyboard.h"
#include "wgf_loop.h"
#include "wgf_render.h"
#include "wgf_scene.h"
#include "wgf_stage.h"
#include "wgf_window.h"

/* Scenes from their files: a title (scenes/title.scene: a 3D layer with its camera, a light,
 * and a model turning, under a 2D layer of text) and a pause menu (scenes/pause.scene: not
 * opaque, so the title shows through it, paused), each made by one call and pushed, without
 * any code that builds them. P pauses and resumes; with no key it does so by itself every
 * second and a half. Escape quits where quitting means anything. */

#define W 640
#define H 360

static wgf_actor_t title, pause_menu;
static float since;

static void init(void *user)
{
    (void)user;
    wgf_asset_set_host("../assets"); /* the examples' files, one level above every application */
    wgf_render_set_clear_color(wgf_color_make(20, 24, 36, 255));
    title = wgf_scene_create_from_file("scenes/title.scene");
    pause_menu = wgf_scene_create_from_file("scenes/pause.scene");
    wgf_stage_push_scene(title); /* the change waits for its file */
}

static void frame(void *user)
{
    (void)user;
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
    since += wgf_loop_get_frame_delta_time();
    if ((wgf_keyboard_is_pressed(WGF_KEY_P) || since > 1.5f) && !wgf_stage_is_changing()) {
        if (wgf_stage_get_top_scene() == title) wgf_stage_push_scene(pause_menu);
        else if (wgf_stage_get_top_scene() == pause_menu) wgf_stage_pop_scene();
        since = 0;
    }
    wgf_stage_draw();
}

int main(void)
{
    wgf_window_set_title("libwgf: ecs-scene-from-file");
    wgf_window_set_size(W, H);
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
