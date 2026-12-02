#include <math.h>
#include <stdio.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_body2d.h"
#include "wgf_camera2d.h"
#include "wgf_color.h"
#include "wgf_component.h"
#include "wgf_joint2d.h"
#include "wgf_keyboard.h"
#include "wgf_loop.h"
#include "wgf_physics2d.h"
#include "wgf_render.h"
#include "wgf_shape2d.h"
#include "wgf_stage2d.h"
#include "wgf_text.h"
#include "wgf_window.h"
#include "wgf_world.h"

/* physics2d: a platformer on Box2D. The hero is a character body: it runs, jumps, climbs a
 * ramp, and rides a lift up to a ledge. It pushes a pile of crates, tips a seesaw (a plank on
 * a revolute joint), and knocks a lantern hanging on a distance joint. Coins are sensors,
 * taken as the hero touches them. Left and right (or A and D) run, and Space jumps (a moment
 * after leaving a ledge too). Without a key down, the hero runs back and forth by itself and
 * jumps now and then. B shows the bodies (the debug view). Escape quits where quitting means
 * anything. */

#define WIDTH 800
#define HEIGHT 448
#define FLOOR 192.0f /* the floor's top */
#define RUN 200.0f
#define JUMP 470.0f
#define COYOTE 0.1f
#define LIFT_LOW 180.0f
#define LIFT_HIGH 40.0f
#define LIFT_SPEED 60.0f

/* Each body's layer. Everything solid is on layer 1, the default; a coin meets only the hero. */
#define HERO 2
#define COIN 4

static wgf_actor_t stage, hero, lift, lantern, rope, label;
static int coins_left, coins_taken, facing = 1, lift_direction = -1;
static float air_time, since_jump, since_check, checked_x, lift_y = LIFT_LOW;
static bool played, show_bodies; /* played: a key pressed, so no longer running by itself */

/* A shape drawn, with a body of the same size. */
static wgf_actor_t box(float x, float y, float w, float h, wgf_body2d_type_t type, wgf_color_t color)
{
    const wgf_actor_t actor = wgf_shape2d_create();
    wgf_shape2d_set_rectangle(actor, w, h);
    wgf_shape2d_set_color(actor, color);
    wgf_actor_set_position(actor, x, y, 0);
    wgf_actor_set_parent(actor, stage);
    wgf_actor_add_component(actor, WGF_COMPONENT_BODY2D);
    wgf_body2d_set_shape(actor, WGF_BODY2D_SHAPE_BOX, w, h);
    wgf_body2d_set_type(actor, type);
    return actor;
}

static wgf_actor_t polygon(const float *points, int count, wgf_color_t color)
{
    const wgf_actor_t actor = wgf_shape2d_create();
    wgf_shape2d_set_polygon(actor, points, count);
    wgf_shape2d_set_color(actor, color);
    wgf_actor_set_parent(actor, stage);
    wgf_actor_add_component(actor, WGF_COMPONENT_BODY2D);
    wgf_body2d_set_points(actor, points, count);
    wgf_body2d_set_shape(actor, WGF_BODY2D_SHAPE_POLYGON, 0, 0);
    return actor;
}

/* A coin: a circle drawn, and a sensor of the same size, which meets only the hero. */
static void coin(float x, float y)
{
    const wgf_actor_t actor = wgf_shape2d_create();
    wgf_shape2d_set_circle(actor, 8);
    wgf_shape2d_set_color(actor, WGF_COLOR_GOLD);
    wgf_actor_set_position(actor, x, y, 0);
    wgf_actor_set_parent(actor, stage);
    wgf_actor_add_component(actor, WGF_COMPONENT_BODY2D);
    wgf_body2d_set_shape(actor, WGF_BODY2D_SHAPE_CIRCLE, 8, 0);
    wgf_body2d_set_type(actor, WGF_BODY2D_TYPE_SENSOR);
    wgf_body2d_set_layer(actor, COIN);
    wgf_body2d_set_mask(actor, HERO);
    coins_left++;
}

static void init(void *user)
{
    static const float ramp[] = {140, FLOOR, 260, FLOOR, 260, FLOOR - 60};
    static const float fulcrum[] = {60, FLOOR - 18, 74, FLOOR, 46, FLOOR};
    const wgf_color_t wall = wgf_color_make(70, 80, 110, 255);
    const wgf_color_t wood = wgf_color_make(170, 120, 70, 255);
    wgf_actor_t camera, plank;
    int i;
    (void)user;
    wgf_render_set_clear_color(wgf_color_make(16, 18, 30, 255));
    wgf_physics2d_set_units_per_meter(32); /* a crate of 28 pixels is near a meter to Box2D */
    wgf_physics2d_set_gravity(0, 900);
    stage = wgf_stage2d_create();
    camera = wgf_camera2d_create();
    wgf_stage2d_set_camera(stage, camera);

    /* The room: a floor, walls, and a ceiling; a ramp up to a ledge; a platform the lift
     * reaches. Static, the default. */
    box(0, FLOOR + 16, WIDTH, 32, WGF_BODY2D_TYPE_STATIC, wall);
    box(-WIDTH / 2 + 16, 0, 32, HEIGHT, WGF_BODY2D_TYPE_STATIC, wall);
    box(WIDTH / 2 - 16, 0, 32, HEIGHT, WGF_BODY2D_TYPE_STATIC, wall);
    box(0, -HEIGHT / 2 + 16, WIDTH, 32, WGF_BODY2D_TYPE_STATIC, wall);
    polygon(ramp, 6, wall);
    box(314, FLOOR - 30, 108, 60, WGF_BODY2D_TYPE_STATIC, wall);
    box(-200, 30, 120, 12, WGF_BODY2D_TYPE_STATIC, WGF_COLOR_SKYBLUE);

    /* The lift: kinematic, moved by the game each tick, carrying the hero. */
    lift = box(-320, LIFT_LOW, 64, 12, WGF_BODY2D_TYPE_KINEMATIC, WGF_COLOR_SKYBLUE);

    /* A pile of crates, dynamic. */
    for (i = 0; i < 6; i++) {
        const int row = i < 3 ? 0 : i < 5 ? 1 : 2;
        const int column = i < 3 ? i : i < 5 ? i - 3 : 0;
        box(-150.0f + 29.0f * (float)column + 14.5f * (float)row, FLOOR - 14 - 28.5f * (float)row, 28, 28,
            WGF_BODY2D_TYPE_DYNAMIC, wood);
    }

    /* A seesaw: a plank on a revolute joint to the world, at its center, over a fulcrum. */
    polygon(fulcrum, 6, wall);
    plank = box(60, FLOOR - 23, 150, 10, WGF_BODY2D_TYPE_DYNAMIC, wood);
    wgf_actor_add_component(plank, WGF_COMPONENT_JOINT2D);
    wgf_joint2d_set_type(plank, WGF_JOINT2D_TYPE_REVOLUTE);

    /* A lantern on a distance joint to the ceiling: a rope, drawn as a line each frame. */
    lantern = wgf_shape2d_create();
    wgf_shape2d_set_circle(lantern, 12);
    wgf_shape2d_set_color(lantern, WGF_COLOR_ORANGE);
    wgf_actor_set_position(lantern, 200, -60, 0);
    wgf_actor_set_parent(lantern, stage);
    wgf_actor_add_component(lantern, WGF_COMPONENT_BODY2D);
    wgf_body2d_set_shape(lantern, WGF_BODY2D_SHAPE_CIRCLE, 12, 0);
    wgf_body2d_set_type(lantern, WGF_BODY2D_TYPE_DYNAMIC);
    wgf_actor_add_component(lantern, WGF_COMPONENT_JOINT2D);
    wgf_joint2d_set_type(lantern, WGF_JOINT2D_TYPE_DISTANCE);
    wgf_joint2d_set_target_anchor(lantern, 200, -HEIGHT / 2 + 32);
    rope = wgf_shape2d_create();
    wgf_shape2d_set_color(rope, wgf_color_make(200, 200, 200, 255));
    wgf_shape2d_set_outline(rope, 2);
    wgf_actor_set_parent(rope, stage);

    coin(-200, 6);
    coin(314, 104);
    coin(60, 110);
    coin(-121, 80);
    coin(200, 30);

    /* The hero: a character, a capsule 20 wide and 40 tall, drawn as a rounded rectangle. */
    hero = wgf_shape2d_create();
    wgf_shape2d_set_rectangle(hero, 20, 40);
    wgf_shape2d_set_corner_radius(hero, 10);
    wgf_shape2d_set_color(hero, WGF_COLOR_LIME);
    wgf_actor_set_position(hero, -240, FLOOR - 20, 0);
    wgf_actor_set_parent(hero, stage);
    wgf_actor_add_component(hero, WGF_COMPONENT_BODY2D);
    wgf_body2d_set_shape(hero, WGF_BODY2D_SHAPE_CAPSULE, 10, 40);
    wgf_body2d_set_type(hero, WGF_BODY2D_TYPE_CHARACTER);
    wgf_body2d_set_layer(hero, HERO);
    checked_x = -240;

    label = wgf_text_create(0);
    wgf_text_set_font_size(label, 18);
    wgf_text_set_color(label, WGF_COLOR_WHITE);
    wgf_actor_set_position(label, -WIDTH / 2 + 44, -HEIGHT / 2 + 44, 0);
    wgf_actor_set_parent(label, stage);
}

/* The game, each tick: the hero's input, the lift, and the coins. */
static void tick(void *user)
{
    const float dt = wgf_loop_get_tick_delta_time();
    const bool left = wgf_keyboard_is_down(WGF_KEY_LEFT) || wgf_keyboard_is_down(WGF_KEY_A);
    const bool right = wgf_keyboard_is_down(WGF_KEY_RIGHT) || wgf_keyboard_is_down(WGF_KEY_D);
    bool jump = wgf_keyboard_is_pressed(WGF_KEY_SPACE);
    const float x = wgf_actor_get_position(hero).x;
    int events[4 * 32], n, i;
    (void)user;

    air_time = wgf_body2d_is_grounded(hero) ? 0 : air_time + dt;
    since_jump += dt;
    since_check += dt;
    played = played || left || right || jump;
    if (!played) { /* by itself: turned back where it stopped moving, a jump every second and a half */
        if (since_check >= 0.25f) {
            if (fabsf(x - checked_x) < RUN * since_check * 0.25f) facing = -facing;
            checked_x = x;
            since_check = 0;
        }
        jump = since_jump > 1.5f;
    }
    wgf_body2d_set_velocity(hero, played ? (right ? RUN : 0) - (left ? RUN : 0) : RUN * (float)facing,
                            wgf_body2d_get_velocity(hero).y);
    if (jump && air_time < COYOTE) { /* standing, or just off a ledge */
        wgf_body2d_set_velocity(hero, wgf_body2d_get_velocity(hero).x, -JUMP);
        air_time = COYOTE;
        since_jump = 0;
    }

    /* The lift: a kinematic body follows its actor, moved over the tick, turning back at either end. */
    lift_y += LIFT_SPEED * (float)lift_direction * dt;
    if (lift_y <= LIFT_HIGH || lift_y >= LIFT_LOW) {
        lift_y = lift_y <= LIFT_HIGH ? LIFT_HIGH : LIFT_LOW;
        lift_direction = -lift_direction;
    }
    wgf_actor_set_position(lift, -320, lift_y, 0);

    n = wgf_world_pop_events(events, 4 * 32);
    for (i = 0; i < n; i += 4) { /* a coin touched (the other's layer, COIN): taken */
        if (events[i] == WGF_WORLD_EVENT_TRIGGER_ENTER && (wgf_actor_t)events[i + 1] == hero &&
            events[i + 3] == COIN) {
            wgf_actor_destroy((wgf_actor_t)events[i + 2], WGF_ACTOR_DESTROY_CHILDREN);
            coins_taken++;
            coins_left--;
        }
    }
}

static void frame(void *user)
{
    const wgf_vec3_t at = wgf_actor_get_drawn_position(lantern);
    char text[80];
    (void)user;
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
    if (wgf_keyboard_is_pressed(WGF_KEY_B)) show_bodies = !show_bodies;
    wgf_shape2d_set_line(rope, 200, -HEIGHT / 2 + 32, at.x, at.y);
    snprintf(text, sizeof(text), "libwgf: physics2d-platformer   coins %d of %d%s", coins_taken,
             coins_taken + coins_left, wgf_body2d_is_grounded(hero) ? "" : "   (in the air)");
    wgf_text_set_string(label, text);
    wgf_stage2d_draw(stage);
    if (show_bodies) wgf_physics2d_draw_bodies(stage, WGF_COLOR_RED);
}

int main(void)
{
    wgf_window_set_title("libwgf: physics2d-platformer");
    wgf_window_set_size(WIDTH, HEIGHT);
    wgf_app_run(init, tick, frame, NULL, NULL);
    return 0;
}
