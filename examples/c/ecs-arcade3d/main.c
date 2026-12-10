#include <math.h>
#include <stdio.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_arcade3d.h"
#include "wgf_camera3d.h"
#include "wgf_collider.h"
#include "wgf_color.h"
#include "wgf_component.h"
#include "wgf_draw.h"
#include "wgf_keyboard.h"
#include "wgf_light.h"
#include "wgf_loop.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_motion.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_layer3d.h"
#include "wgf_window.h"

/* 3D collision without a physics world: a hero (the 3D arcade body) running and jumping over a
 * heightmap's ground (its grid of cells) inside a rim, against a wall (a box collider), and onto a platform a
 * motion carries back and forth (a box collider carrying it). Coins are spheres it takes when
 * they are within its reach (wgf_collider_overlap_sphere), and a sight line ahead of it ends
 * where a ray meets a box (wgf_collider_cast_ray). Arrows or WASD run, Space jumps (a moment
 * after leaving a ledge too); with no key down it runs by itself, turning where it is stopped,
 * and jumps now and then. Escape quits where quitting means anything. */

#define SIDE 16 /* the ground: 16 by 16 cells, a meter each */
#define RUN 4.0f
#define JUMP 9.0f
#define GRAVITY 25.0f
#define COYOTE 0.1f
#define COINS 6
#define COIN_LAYER 2
#define FERRY_SPEED 1.5f

static struct {
    wgf_actor_t layer, camera, hero, ferry;
    int heights[SIDE * SIDE];
    float facing_x, facing_z, since_jump, since_turn;
    int coins_left;
    bool played; /* a key pressed: no longer running by itself */
} g;

/* A cube model under the layer, `w` by `h` by `d` about `x`, `y`, `z`. */
static wgf_actor_t block(float w, float h, float d, float x, float y, float z, wgf_color_t color)
{
    const wgf_mesh_t mesh = wgf_mesh_create_cube(w, h, d);
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_resource_release(mesh);
    wgf_model_set_tint(model, color);
    wgf_actor_set_position(model, x, y, z);
    wgf_actor_set_parent(model, g.layer);
    return model;
}

/* A box collider on an actor, as big as its block. */
static void solid(wgf_actor_t actor, float w, float h, float d)
{
    wgf_actor_add_component(actor, WGF_COMPONENT_COLLIDER);
    wgf_collider_set_box(actor, w, h, d);
}

static void init(void *user)
{
    const wgf_mesh_t ball = wgf_mesh_create_sphere(0.25f, 8, 12);
    wgf_actor_t sun;
    int r, c, i;
    (void)user;
    wgf_render_set_clear_color(wgf_color_make(150, 180, 210, 255));
    g.layer = wgf_layer3d_create();
    g.camera = wgf_camera3d_create();
    wgf_layer3d_set_camera(g.layer, g.camera);
    wgf_layer3d_set_ambient(g.layer, wgf_color_make(150, 170, 200, 255), 0.45f);
    sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    wgf_actor_look_at(sun, -0.4f, -1.0f, -0.3f, 0, 1, 0);
    wgf_light_set_intensity(sun, 1.1f);
    wgf_actor_set_parent(sun, g.layer);

    for (r = 0; r < SIDE; r++) { /* the ground: a meter high, a terrace two, a tower and a rim three */
        for (c = 0; c < SIDE; c++) {
            const bool terrace = c >= 9 && c < 14 && r >= 2 && r < 7, tower = c >= 11 && c < 13 && r >= 3 && r < 5;
            const bool rim = r == 0 || c == 0 || r == SIDE - 1 || c == SIDE - 1;
            const int h = tower || rim ? 3 : terrace ? 2 : 1;
            const int shade = 70 + h * 25 + ((r + c) % 2) * 10;
            g.heights[r * SIDE + c] = h;
            block(1, (float)h, 1, (float)c - SIDE / 2 + 0.5f, (float)h / 2, (float)r - SIDE / 2 + 0.5f,
                  wgf_color_make(shade - 20, shade + 20, shade - 30, 255));
        }
    }
    wgf_arcade3d_set_grid_from_heights(g.layer, g.heights, SIDE * SIDE, SIDE, 1, -SIDE / 2, 0, -SIDE / 2);

    solid(block(0.5f, 2, 6, -2, 2, -3, wgf_color_make(150, 110, 90, 255)), 0.5f, 2, 6); /* a wall */
    g.ferry = block(2.5f, 0.4f, 2.5f, -5, 2.0f, 4, wgf_color_make(60, 200, 90, 255)); /* the moving platform */
    solid(g.ferry, 2.5f, 0.4f, 2.5f);
    wgf_actor_add_component(g.ferry, WGF_COMPONENT_MOTION);
    wgf_motion_set_velocity(g.ferry, FERRY_SPEED, 0, 0);

    for (i = 0; i < COINS; i++) { /* coins: spheres, on their own layer, found by the hero's reach */
        static const float at[COINS][3] = {{-6, 1.6f, -6}, {4, 2.6f, -4}, {6, 3.6f, -4}, {-5, 2.8f, 4},
                                           {2, 1.6f, 6},   {3, 1.6f, 0}};
        const wgf_actor_t coin = wgf_model_create(ball);
        wgf_model_set_tint(coin, WGF_COLOR_GOLD);
        wgf_actor_set_position(coin, at[i][0], at[i][1], at[i][2]);
        wgf_actor_set_parent(coin, g.layer);
        wgf_actor_add_component(coin, WGF_COMPONENT_COLLIDER);
        wgf_collider_set_radius(coin, 0.25f);
        wgf_collider_set_collision_layer(coin, COIN_LAYER);
        g.coins_left++;
    }
    wgf_resource_release(ball);

    g.hero = block(0.6f, 1.2f, 0.6f, 0, 3, 0, WGF_COLOR_ORANGE);
    wgf_actor_add_component(g.hero, WGF_COMPONENT_ARCADE3D);
    wgf_arcade3d_set_size(g.hero, 0.6f, 1.2f, 0.6f);
    wgf_arcade3d_set_gravity(g.hero, GRAVITY);
    wgf_arcade3d_set_max_fall_speed(g.hero, 30);
    wgf_arcade3d_set_solid_mask(g.hero, 1); /* the wall and the platform; the coins on layer 2 aren't solid */
    g.facing_x = 1;
}

static void tick(void *user)
{
    const float dt = wgf_loop_get_tick_delta_time();
    const bool left = wgf_keyboard_is_down(WGF_KEY_LEFT) || wgf_keyboard_is_down(WGF_KEY_A);
    const bool right = wgf_keyboard_is_down(WGF_KEY_RIGHT) || wgf_keyboard_is_down(WGF_KEY_D);
    const bool up = wgf_keyboard_is_down(WGF_KEY_UP) || wgf_keyboard_is_down(WGF_KEY_W);
    const bool down = wgf_keyboard_is_down(WGF_KEY_DOWN) || wgf_keyboard_is_down(WGF_KEY_S);
    bool jump = wgf_keyboard_is_pressed(WGF_KEY_SPACE);
    float vx, vz;
    (void)user;
    { /* the platform turns at its ends */
        const float x = wgf_actor_get_position(g.ferry).x;
        if (x >= 3) wgf_motion_set_velocity(g.ferry, -FERRY_SPEED, 0, 0);
        if (x <= -5) wgf_motion_set_velocity(g.ferry, FERRY_SPEED, 0, 0);
    }
    g.since_jump += dt;
    g.since_turn += dt;
    g.played = g.played || left || right || up || down || jump;
    if (g.played) {
        vx = (right ? RUN : 0) - (left ? RUN : 0);
        vz = (down ? RUN : 0) - (up ? RUN : 0);
    } else { /* by itself: a quarter turn where it is stopped, or every few seconds; a jump now and then */
        const wgf_vec3_t blocked = wgf_arcade3d_get_blocked(g.hero);
        if (blocked.x != 0 || blocked.z != 0 || g.since_turn > 3.0f) {
            const float x = g.facing_x;
            g.facing_x = -g.facing_z, g.facing_z = x;
            g.since_turn = 0;
        }
        vx = RUN * g.facing_x, vz = RUN * g.facing_z;
        jump = g.since_jump > 1.2f;
    }
    if (vx != 0 || vz != 0) {
        const float length = sqrtf(vx * vx + vz * vz);
        g.facing_x = vx / length, g.facing_z = vz / length;
        if (g.played) vx = RUN * g.facing_x, vz = RUN * g.facing_z;
    }
    wgf_arcade3d_set_velocity(g.hero, vx, wgf_arcade3d_get_velocity(g.hero).y, vz);
    if (jump && wgf_arcade3d_get_air_time(g.hero) < COYOTE) { /* grounded, or just off a ledge */
        wgf_arcade3d_set_velocity(g.hero, vx, JUMP, vz);
        g.since_jump = 0;
    }
    if (wgf_actor_get_position(g.hero).y < -10) wgf_actor_set_position(g.hero, 0, 4, 0); /* off the world */
    { /* the coins within its reach: taken */
        const wgf_vec3_t at = wgf_actor_get_position(g.hero);
        wgf_actor_t near[COINS];
        const int n = wgf_collider_overlap_sphere(g.layer, at.x, at.y, at.z, 0.6f, COIN_LAYER, near, COINS);
        int i;
        for (i = 0; i < n; i++) wgf_actor_destroy(near[i], WGF_ACTOR_DESTROY_CHILDREN);
        g.coins_left -= n;
    }
}

static void frame(void *user)
{
    const wgf_vec3_t at = wgf_actor_get_drawn_position(g.hero);
    char text[96];
    (void)user;
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
    wgf_actor_set_position(g.camera, at.x - 5, at.y + 6, at.z + 9);
    wgf_actor_look_at(g.camera, at.x, at.y, at.z, 0, 1, 0);
    wgf_layer3d_draw(g.layer);
    if (wgf_draw_begin_3d(g.camera)) { /* its sight: 6 meters ahead, or to the box a ray meets */
        wgf_actor_t met;
        float hit[7];
        float reach = 6;
        const int seen = wgf_collider_cast_ray(g.layer, at.x, at.y, at.z, g.facing_x, 0, g.facing_z, reach, 1, &met, 1,
                                               hit, 7);
        if (seen > 0) {
            reach = hit[6];
            wgf_draw_sphere(hit[0], hit[1], hit[2], 0.08f, WGF_COLOR_RED);
        }
        wgf_draw_line_3d(at.x, at.y, at.z, at.x + g.facing_x * reach, at.y, at.z + g.facing_z * reach, WGF_COLOR_RED);
        wgf_draw_end_3d();
    }
    snprintf(text, sizeof(text), "libwgf: ecs-arcade3d   coins %d of %d%s", COINS - g.coins_left, COINS,
             wgf_arcade3d_is_grounded(g.hero) ? "" : "   (in the air)");
    wgf_draw_text(0, text, 12, 12, 20, WGF_COLOR_WHITE);
}

int main(void)
{
    wgf_window_set_title("libwgf: ecs-arcade3d");
    wgf_window_set_size(900, 600);
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_app_enable_arcade3d();
    wgf_app_run(init, tick, frame, NULL, NULL);
    return 0;
}
