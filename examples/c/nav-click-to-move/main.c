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
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_mouse.h"
#include "wgf_navmesh.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_window.h"

/* Click to move around walls: a navmesh (wgf_navmesh.h) built from a level's models, and a hero, a
 * capsule on the 3D arcade body, walking the path's corners one after another. The level is a room
 * of walls with gaps, a block too high to climb, and a stair up to a landing. On its own the hero
 * walks to one place after another across the room; a click on the floor sends it there instead.
 * The path's corners are marked, and the text shows how many it has.
 *
 *   click  walk there
 *   ESC    quit */

#define SPEED 4.0f
#define CORNERS 32

static struct {
    wgf_actor_t camera, layer, level, hero;
    wgf_actor_t markers[CORNERS];
    wgf_navmesh_t nav;
    float path[3 * CORNERS];
    int corners, next, place;
    bool clicked;
} g;

/* The places the hero walks to on its own: x, y, z. */
static const float places[][3] = {{-8, 0, -8}, {8, 0, 8}, {-8, 1, 7}, {8, 0, -8}, {0, 0, 0}};

static wgf_material_t material(float r, float gr, float b)
{
    const wgf_material_t m = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_vec4(m, "base_color", r, gr, b, 1.0f);
    wgf_material_set_float(m, "roughness", 0.85f);
    return m;
}

/* A box of w, h, d with its centre at x, y, z under the level. */
static void block(float w, float h, float d, float x, float y, float z, wgf_material_t m)
{
    const wgf_mesh_t mesh = wgf_mesh_create_cube(w, h, d);
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_resource_release(mesh);
    wgf_model_set_material(model, -1, m);
    wgf_actor_set_position(model, x, y, z);
    wgf_actor_set_parent(model, g.level);
}

/* A path from where the hero stands to x, y, z, its corners marked. */
static void walk_to(float x, float y, float z)
{
    const wgf_vec3_t at = wgf_actor_get_position(g.hero);
    int i;
    g.corners = wgf_navmesh_find_path(g.nav, at.x, at.y - 0.9f, at.z, x, y, z, g.path, 3 * CORNERS);
    g.next = 1;
    for (i = 0; i < CORNERS; i++) {
        wgf_actor_set_visible(g.markers[i], i < g.corners);
        if (i < g.corners) {
            wgf_actor_set_position(g.markers[i], g.path[3 * i], g.path[3 * i + 1] + 0.05f, g.path[3 * i + 2]);
        }
    }
}

static void init(void *user)
{
    wgf_actor_t sun, body;
    wgf_material_t stone, accent, mark;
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

    stone = material(0.35f, 0.36f, 0.4f);
    accent = material(0.55f, 0.45f, 0.3f);
    mark = material(1.0f, 0.8f, 0.2f);
    g.level = wgf_actor_create();
    wgf_actor_set_parent(g.level, g.layer);
    block(22, 1, 22, 0, -0.5f, 0, stone);          /* the floor: its top at 0 */
    block(14, 2, 0.5f, -4, 1, -3, stone);          /* walls with gaps at their ends */
    block(14, 2, 0.5f, 4, 1, 3, stone);
    block(0.5f, 2, 6, 3, 1, -7, stone);
    block(3, 1.5f, 3, -6, 0.75f, -7, accent);      /* a block too high to climb */
    block(4, 1, 4, -8, 0.5f, 7, accent);           /* a landing, 1 up, x from -10 to -6 */
    for (i = 0; i < 4; i++) {                      /* a stair of 0.25 steps down from it along +x */
        const float h = 1.0f - 0.25f * (float)i;
        block(1, h, 2, -5.5f + (float)i, h / 2, 7, accent);
    }
    block(22, 2, 0.5f, 0, 1, 10.75f, stone);       /* the room's walls */
    block(22, 2, 0.5f, 0, 1, -10.75f, stone);
    block(0.5f, 2, 22, 10.75f, 1, 0, stone);
    block(0.5f, 2, 22, -10.75f, 1, 0, stone);
    wgf_actor_add_component(g.level, WGF_COMPONENT_COLLIDER);
    wgf_collider_set_mesh(g.level);

    g.nav = wgf_navmesh_create();
    wgf_navmesh_set_agent(g.nav, 0.35f, 1.8f, 0.4f, 45);
    wgf_navmesh_add_actor(g.nav, g.level);

    g.hero = wgf_actor_create();
    wgf_actor_set_parent(g.hero, g.layer);
    wgf_actor_set_position(g.hero, 0, 1.0f, 0);
    wgf_actor_add_component(g.hero, WGF_COMPONENT_ARCADE3D);
    wgf_arcade3d_set_capsule(g.hero, 0.35f, 1.8f);
    wgf_arcade3d_set_step_height(g.hero, 0.4f);
    wgf_arcade3d_set_gravity(g.hero, 20.0f);
    mesh = wgf_mesh_create_capsule(0.35f, 1.8f, 8, 16);
    body = wgf_model_create(mesh);
    wgf_resource_release(mesh);
    wgf_model_set_material(body, -1, material(0.3f, 0.6f, 0.9f));
    wgf_actor_set_parent(body, g.hero);

    mesh = wgf_mesh_create_cube(0.3f, 0.1f, 0.3f);
    for (i = 0; i < CORNERS; i++) {
        g.markers[i] = wgf_model_create(mesh);
        wgf_model_set_material(g.markers[i], -1, mark);
        wgf_actor_set_visible(g.markers[i], false);
        wgf_actor_set_parent(g.markers[i], g.layer);
    }
    wgf_resource_release(mesh);
}

static void tick(void *user)
{
    const wgf_vec3_t at = wgf_actor_get_position(g.hero);
    float x = 0.0f, z = 0.0f;
    (void)user;
    if (wgf_mouse_is_pressed(WGF_MOUSE_BUTTON_LEFT)) { /* the floor's place under the cursor */
        const wgf_vec2_t m = wgf_mouse_get_position();
        const wgf_vec3_t o = wgf_camera3d_screen_to_origin(g.camera, m.x, m.y);
        const wgf_vec3_t d = wgf_camera3d_screen_to_direction(g.camera, m.x, m.y);
        float hit[7];
        wgf_actor_t met;
        if (wgf_collider_cast_ray(g.layer, o.x, o.y, o.z, d.x, d.y, d.z, 100, -1, &met, 1, hit, 7) == 1) {
            g.clicked = true;
            walk_to(hit[0], hit[1], hit[2]);
        }
    }
    if (g.corners == 0 && !g.clicked && wgf_resource_get_status(g.nav) == WGF_RESOURCE_STATUS_READY) {
        const float *p = places[g.place];
        g.place = (g.place + 1) % (int)(sizeof(places) / sizeof(places[0]));
        walk_to(p[0], p[1], p[2]);
    }
    if (g.next < g.corners) { /* toward the next corner, then the one after */
        x = g.path[3 * g.next] - at.x;
        z = g.path[3 * g.next + 2] - at.z;
        if (x * x + z * z < 0.04f) {
            g.next++;
            if (g.next == g.corners) g.corners = 0;
        }
    }
    {
        const float length = sqrtf(x * x + z * z);
        if (length > 0.0f) x *= fminf(SPEED, length * 10.0f) / length, z *= fminf(SPEED, length * 10.0f) / length;
    }
    wgf_arcade3d_set_velocity(g.hero, x, wgf_arcade3d_get_velocity(g.hero).y, z);
}

static void frame(void *user)
{
    const wgf_vec3_t at = wgf_actor_get_position(g.hero);
    char line[160];
    (void)user;
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) wgf_app_quit();
    wgf_actor_set_position(g.camera, at.x, at.y + 14.0f, at.z + 10.0f);
    wgf_actor_look_at(g.camera, at.x, at.y, at.z, 0, 1, 0);
    wgf_layer3d_draw(g.layer);
    snprintf(line, sizeof(line), "libwgf navmesh: %s, a path of %d corners",
             wgf_resource_get_status(g.nav) == WGF_RESOURCE_STATUS_READY ? "built" : "building", g.corners);
    wgf_draw_text(0, line, 12, 36, 20, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0, wgf_app_can_quit() ? "click: walk there   ESC: quit" : "click: walk there", 12, 64, 16,
                  WGF_COLOR_LIGHTGRAY);
}

int main(void)
{
    wgf_window_set_title("libwgf click to move");
    wgf_window_set_size(1000, 600);
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_window_set_resizable(true);
    wgf_debug_set_fps_visible(true);
    wgf_app_enable_arcade3d();
    wgf_app_enable_shadows();
    wgf_app_run(init, tick, frame, NULL, NULL);
    return 0;
}
