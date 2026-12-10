#include <math.h>
#include <stddef.h>
#include <string.h>

#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_behavior.h"
#include "wgf_layer2d.h"
#include "wgf_color.h"
#include "wgf_draw.h"
#include "wgf_world.h"
#include "wgf_component.h"
#include "wgf_keyboard.h"
#include "wgf_log.h"
#include "wgf_loop.h"
#include "wgf_motion.h"
#include "wgf_actor.h"
#include "wgf_rng.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_scene_file.h"
#include "wgf_shape2d.h"
#include "wgf_window.h"

/* A scene file (examples/assets/scenes/field.scene) loaded and spawned: rocks that
 * drift and wrap, and a ship held inside the screen, every one moved by the ecs's
 * systems at the tick rate and drawn between ticks. Sparks, a prefab in the same file,
 * are spawned from the ship and die of age or at the edge; a spark that meets a rock
 * turns it red, as a trigger, read from the polled events. Escape quits where quitting
 * means anything. */

static wgf_actor_t world, ship;
static wgf_scene_file_t scene_file;
static wgf_prefab_t spark_prefab;
static bool made;
static float spawn_clock;

static void init(void *user)
{
    (void)user;
    wgf_asset_set_host("../assets"); /* the examples' files, one level above every application */
    wgf_render_set_clear_color(wgf_color_make(12, 14, 22, 255));
    wgf_rng_set_seed(WGF_RNG_GLOBAL, 7);
    world = wgf_layer2d_create();
    scene_file = wgf_scene_file_create("scenes/field.scene");
}

/* What the systems raised since the last frame: a spark meeting a rock colors the rock. */
static void read_events(void)
{
    int events[4 * 64], n, i;
    while ((n = wgf_world_pop_events(events, 4 * 64)) > 0) {
        for (i = 0; i < n; i += 4) {
            const wgf_actor_t actor = (wgf_actor_t)events[i + 1];
            if (events[i] == WGF_WORLD_EVENT_TRIGGER_ENTER && wgf_actor_find_behavior(actor, "Rock") != 0) {
                wgf_shape2d_set_color(actor, wgf_color_make(255, 90, 80, 255)); /* a rock is a shape */
            }
        }
    }
}

static void frame(void *user)
{
    const float dt = wgf_loop_get_frame_delta_time();
    const wgf_resource_status_t status = wgf_resource_get_status(scene_file);
    (void)user;
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
    if (status == WGF_RESOURCE_STATUS_READY && !made) {
        made = true;
        wgf_scene_file_spawn(scene_file, world);
        ship = wgf_layer2d_find_actor(world, "ship"); /* found once, its handle retained */
        spark_prefab = wgf_scene_file_find_prefab(scene_file, "spark"); /* and the prefab it sparks */
    } else if (status == WGF_RESOURCE_STATUS_FAILED && !made) {
        made = true;
        wgf_log_message(WGF_LOG_LEVEL_ERROR, "ecs-scene-file: scenes/field.scene failed to load (see above)");
    }
    if (made && status == WGF_RESOURCE_STATUS_READY) {
        spawn_clock += dt;
        while (ship != 0 && spawn_clock > 0.05f) {
            const wgf_vec3_t at = wgf_actor_get_position(ship);
            const float angle = wgf_rng_next_range(WGF_RNG_GLOBAL, 0.0f, 6.2831853f);
            const float speed = wgf_rng_next_range(WGF_RNG_GLOBAL, 80, 220);
            /* drawn here at once */
            const wgf_actor_t spark = wgf_prefab_spawn_at(spark_prefab, world, at.x, at.y, 0, 0);
            spawn_clock -= 0.05f;
            wgf_motion_set_velocity(spark, cosf(angle) * speed, sinf(angle) * speed, 0);
        }
        read_events();
    }
    wgf_layer2d_draw(world);
    wgf_draw_text(0, "libwgf: ecs-scene-file", 12, 12, 20, WGF_COLOR_WHITE);
}

int main(void)
{
    wgf_window_set_title("ecs-scene-file");
    wgf_window_set_size(800, 450);
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
