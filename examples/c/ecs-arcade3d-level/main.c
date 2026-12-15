#include <math.h>
#include <stdbool.h>
#include <stdio.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_arcade3d.h"
#include "wgf_camera3d.h"
#include "wgf_collider.h"
#include "wgf_color.h"
#include "wgf_component.h"
#include "wgf_debug.h"
#include "wgf_draw.h"
#include "wgf_keyboard.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_loop.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_window.h"

/* A capsule walking a level without a physics world: a 3D arcade body with a capsule
 * (wgf_arcade3d_set_capsule) on a mesh collider (wgf_collider_set_mesh), the level's models made in
 * code under one actor whose collider is their triangles. The hero, 0.35 by 1.8 with a step height
 * of 0.4, walks a loop on its own: up a stair of 0.25 steps, along the landing, down a 25 degree
 * ramp, and around a block too high to step onto, sliding along the walls. WASD walks it instead
 * (toward the camera's view), SPACE jumps. The text shows whether it is grounded, and the ground's
 * slope.
 *
 *   WASD   walk
 *   SPACE  jump
 *   ESC    quit */

#define SPEED 4.0f

static struct {
    wgf_actor_t camera, layer, level, hero;
    wgf_material_t stone, accent;
    int waypoint;
    bool steered;
} g;

/* The loop the hero walks on its own: x, z of each place it heads for. */
static const float loop[][2] = {{-6, 4}, {-6, -2}, {-1, -2.5f}, {3, -6}, {8, -6}, {8, 6}, {0, 6}};

/* A box of `size` placed with its centre at x, y, z under the level. */
static void block(float w, float h, float d, float x, float y, float z, wgf_material_t material)
{
    const wgf_mesh_t mesh = wgf_mesh_create_cube(w, h, d);
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_resource_release(mesh);
    wgf_model_set_material(model, -1, material);
    wgf_actor_set_position(model, x, y, z);
    wgf_actor_set_parent(model, g.level);
}

static wgf_material_t material(float r, float gr, float b)
{
    const wgf_material_t m = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_vec4(m, "base_color", r, gr, b, 1.0f);
    wgf_material_set_float(m, "roughness", 0.85f);
    return m;
}

static void init(void *user)
{
    wgf_actor_t sun, body;
    wgf_mesh_t mesh;
    int i;
    (void)user;
    wgf_render_set_clear_color(wgf_color_make(24, 26, 34, 255));
    g.camera = wgf_camera3d_create();
    g.layer = wgf_layer3d_create();
    wgf_layer3d_set_camera(g.layer, g.camera);
    wgf_layer3d_set_ambient(g.layer, WGF_COLOR_WHITE, 0.4f);
    sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    wgf_actor_look_at(sun, -0.4f, -1.0f, -0.5f, 0, 1, 0);
    wgf_light_set_intensity(sun, 2.5f);
    wgf_light_set_shadow_casting(sun, true);
    wgf_actor_set_parent(sun, g.layer);

    g.stone = material(0.35f, 0.36f, 0.4f);
    g.accent = material(0.55f, 0.45f, 0.3f);
    g.level = wgf_actor_create();
    wgf_actor_set_parent(g.level, g.layer);
    block(20, 1, 20, 0, -0.5f, 0, g.stone);                /* the floor: its top at 0 */
    for (i = 0; i < 4; i++) {                               /* a stair of 0.25 steps up to a landing */
        block(3, 0.25f * (float)(i + 1), 1, -6, 0.125f * (float)(i + 1), 2.5f - (float)i, g.accent);
    }
    block(3, 1, 4, -6, 0.5f, -2, g.accent);                 /* the landing, 1 up */
    {   /* down a 25 degree ramp from the landing's side, along +x, two triangles with both faces */
        const float run = 1.0f / tanf(0.436332f);
        const float p[12] = {-4.5f, 1, -4, -4.5f, 1, -1, -4.5f + run, 0, -1, -4.5f + run, 0, -4};
        const int ix[12] = {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2};
        mesh = wgf_mesh_create_triangles(p, 12, NULL, 0, NULL, 0, ix, 12);
        body = wgf_model_create(mesh);
        wgf_resource_release(mesh);
        wgf_model_set_material(body, -1, g.accent);
        wgf_actor_set_parent(body, g.level);
    }
    block(2, 1.2f, 2, 6, 0.6f, -3, g.stone);               /* a block too high to step onto */
    block(20, 2, 0.5f, 0, 1, 9.75f, g.stone);              /* walls */
    block(0.5f, 2, 20, 9.75f, 1, 0, g.stone);
    wgf_actor_add_component(g.level, WGF_COMPONENT_COLLIDER);
    wgf_collider_set_mesh(g.level); /* the triangles of every model under it */

    g.hero = wgf_actor_create();
    wgf_actor_set_parent(g.hero, g.layer);
    wgf_actor_set_position(g.hero, 0, 1.0f, 6);
    wgf_actor_add_component(g.hero, WGF_COMPONENT_ARCADE3D);
    wgf_arcade3d_set_capsule(g.hero, 0.35f, 1.8f);
    wgf_arcade3d_set_step_height(g.hero, 0.4f);
    wgf_arcade3d_set_gravity(g.hero, 20.0f);
    mesh = wgf_mesh_create_capsule(0.35f, 1.8f, 8, 16);
    body = wgf_model_create(mesh);
    wgf_resource_release(mesh);
    wgf_model_set_material(body, -1, material(0.3f, 0.6f, 0.9f));
    wgf_actor_set_parent(body, g.hero);
}

static void tick(void *user)
{
    const wgf_vec3_t at = wgf_actor_get_position(g.hero);
    float x = 0.0f, z = 0.0f, length;
    (void)user;
    if (wgf_keyboard_is_down(WGF_KEY_W)) z -= 1.0f;
    if (wgf_keyboard_is_down(WGF_KEY_S)) z += 1.0f;
    if (wgf_keyboard_is_down(WGF_KEY_A)) x -= 1.0f;
    if (wgf_keyboard_is_down(WGF_KEY_D)) x += 1.0f;
    g.steered = g.steered || x != 0.0f || z != 0.0f;
    if (!g.steered) { /* on its own: toward the loop's next place */
        x = loop[g.waypoint][0] - at.x;
        z = loop[g.waypoint][1] - at.z;
        if (x * x + z * z < 0.25f) g.waypoint = (g.waypoint + 1) % (int)(sizeof(loop) / sizeof(loop[0]));
    }
    length = sqrtf(x * x + z * z);
    if (length > 0.0f) x *= SPEED / length, z *= SPEED / length;
    wgf_arcade3d_set_velocity(g.hero, x, wgf_arcade3d_get_velocity(g.hero).y, z);
    if (wgf_keyboard_is_pressed(WGF_KEY_SPACE) && wgf_arcade3d_is_grounded(g.hero)) {
        wgf_arcade3d_set_velocity(g.hero, x, 7.0f, z);
    }
}

static void frame(void *user)
{
    const wgf_vec3_t at = wgf_actor_get_position(g.hero), ground = wgf_arcade3d_get_ground_normal(g.hero);
    char line[160];
    (void)user;
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
    wgf_actor_set_position(g.camera, at.x, at.y + 11.0f, at.z + 9.0f);
    wgf_actor_look_at(g.camera, at.x, at.y, at.z, 0, 1, 0);
    wgf_layer3d_draw(g.layer);
    snprintf(line, sizeof(line), "libwgf arcade3d capsule: %s, the ground %.0f degrees from level, %.2f up",
             wgf_arcade3d_is_grounded(g.hero) ? "grounded" : "in the air",
             ground.y > 0.0f ? (double)(acosf(fminf(ground.y, 1.0f)) * 57.29578f) : 0.0,
             (double)(at.y - 0.9f));
    wgf_draw_text(0, line, 12, 36, 20, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0, wgf_app_can_quit() ? "WASD: walk   SPACE: jump   ESC: quit" : "WASD: walk   SPACE: jump", 12, 64,
                  16, WGF_COLOR_LIGHTGRAY);
}

int main(void)
{
    wgf_window_set_title("libwgf arcade3d level");
    wgf_window_set_size(1000, 600);
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_window_set_resizable(true);
    wgf_debug_set_fps_visible(true);
    wgf_app_enable_arcade3d();
    wgf_app_enable_shadows();
    wgf_app_run(init, tick, frame, NULL, NULL);
    return 0;
}
