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
#include "wgf_nav_agent.h"
#include "wgf_navmesh.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_window.h"

/* A crowd that chases: agents on a navmesh (wgf_nav_agent.h), each a capsule on the 3D arcade body.
 * The monsters find their way around the room's walls and each other after the hero, and surround
 * it; those that have arrived are orange. The hero is an agent too: on its own it walks to one place
 * after another and rests at each, and a click on the floor sends it there instead. Space knocks back the monsters
 * near it: for a moment they aren't steered, and their velocity is the example's.
 *
 *   click  walk there
 *   SPACE  knock back
 *   ESC    quit */

#define MONSTERS 40
#define RADIUS 0.35f
#define HEIGHT 1.8f

static struct {
    wgf_actor_t camera, layer, level, hero;
    wgf_actor_t monsters[MONSTERS], bodies[MONSTERS];
    float knocked[MONSTERS]; /* the seconds each isn't steered for */
    wgf_navmesh_t nav;
    int place, arrived;
    float rested; /* the seconds the hero has stood at its place */
    bool clicked;
} g;

/* The places the hero walks to on its own: x, y, z. */
static const float places[][3] = {{0, 0.3f, 0}, {6, 0, 7}, {-7, 0, 6}, {7, 0, -6}};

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

/* A capsule standing at x, z, with an agent; its model in `model`. */
static wgf_actor_t walker(float x, float z, float speed, wgf_mesh_t mesh, wgf_material_t m, wgf_actor_t *model)
{
    const wgf_actor_t actor = wgf_actor_create();
    wgf_actor_set_parent(actor, g.layer);
    wgf_actor_set_position(actor, x, HEIGHT / 2, z);
    wgf_actor_add_component(actor, WGF_COMPONENT_ARCADE3D);
    wgf_arcade3d_set_capsule(actor, RADIUS, HEIGHT);
    wgf_arcade3d_set_step_height(actor, 0.4f);
    wgf_arcade3d_set_gravity(actor, 20.0f);
    wgf_nav_agent_add(actor, g.nav);
    wgf_nav_agent_set_speed(actor, speed);
    *model = wgf_model_create(mesh);
    wgf_model_set_material(*model, -1, m);
    wgf_actor_set_parent(*model, actor);
    return actor;
}

static void init(void *user)
{
    wgf_actor_t sun, body;
    wgf_material_t stone, accent, skin;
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
    g.level = wgf_actor_create();
    wgf_actor_set_parent(g.level, g.layer);
    block(22, 1, 22, 0, -0.5f, 0, stone);          /* the floor: its top at 0 */
    block(14, 2, 0.5f, -4, 1, -3, stone);          /* walls with gaps at their ends */
    block(14, 2, 0.5f, 4, 1, 3, stone);
    block(1.5f, 2, 1.5f, -3, 1, 7, accent);        /* pillars, and a step across the middle */
    block(1.5f, 2, 1.5f, 5, 1, -7, accent);
    block(4, 0.3f, 6, 0, 0.15f, 0, accent);
    block(22, 2, 0.5f, 0, 1, 10.75f, stone);       /* the room's walls */
    block(22, 2, 0.5f, 0, 1, -10.75f, stone);
    block(0.5f, 2, 22, 10.75f, 1, 0, stone);
    block(0.5f, 2, 22, -10.75f, 1, 0, stone);
    wgf_actor_add_component(g.level, WGF_COMPONENT_COLLIDER);
    wgf_collider_set_mesh(g.level);

    g.nav = wgf_navmesh_create();
    wgf_navmesh_set_agent(g.nav, RADIUS, HEIGHT, 0.4f, 45);
    wgf_navmesh_add_actor(g.nav, g.level);

    mesh = wgf_mesh_create_capsule(RADIUS, HEIGHT, 8, 16);
    g.hero = walker(0, 0, 4.0f, mesh, material(0.3f, 0.6f, 0.9f), &body);
    skin = material(0.8f, 0.8f, 0.8f);
    for (i = 0; i < MONSTERS; i++) {
        g.monsters[i] = walker(-9.0f + (float)(i % 10), -9.5f + 1.2f * (float)(i / 10), 3.0f, mesh, skin,
                               &g.bodies[i]);
        wgf_nav_agent_set_reach(g.monsters[i], 1.4f);
        wgf_nav_agent_set_target_actor(g.monsters[i], g.hero);
    }
    wgf_resource_release(mesh);
}

/* The monsters within 3 of the hero thrown away from it, not steered for a moment. */
static void knock_back(void)
{
    const wgf_vec3_t at = wgf_actor_get_position(g.hero);
    int i;
    for (i = 0; i < MONSTERS; i++) {
        const wgf_vec3_t p = wgf_actor_get_position(g.monsters[i]);
        const float x = p.x - at.x, z = p.z - at.z, away = sqrtf(x * x + z * z);
        if (away > 3.0f || away <= 0.0f) continue;
        g.knocked[i] = 0.4f;
        wgf_nav_agent_set_steered(g.monsters[i], false);
        wgf_arcade3d_set_velocity(g.monsters[i], x / away * 9.0f, 4.0f, z / away * 9.0f);
    }
}

static void tick(void *user)
{
    const float dt = 1.0f / 60.0f;
    int i;
    (void)user;
    if (wgf_mouse_is_pressed(WGF_MOUSE_BUTTON_LEFT)) { /* the floor's place under the cursor */
        const wgf_vec2_t m = wgf_mouse_get_position();
        const wgf_vec3_t o = wgf_camera3d_screen_to_origin(g.camera, m.x, m.y);
        const wgf_vec3_t d = wgf_camera3d_screen_to_direction(g.camera, m.x, m.y);
        float hit[7];
        wgf_actor_t met;
        if (wgf_collider_cast_ray(g.layer, o.x, o.y, o.z, d.x, d.y, d.z, 100, -1, &met, 1, hit, 7) == 1) {
            g.clicked = true;
            wgf_nav_agent_set_target(g.hero, hit[0], hit[1], hit[2]);
        }
    }
    g.rested = wgf_nav_agent_has_arrived(g.hero) ? g.rested + dt : 0.0f;
    if (!g.clicked && (g.place == 0 || g.rested > 8.0f)) {
        const float *p = places[g.place % (int)(sizeof(places) / sizeof(places[0]))];
        g.place++;
        wgf_nav_agent_set_target(g.hero, p[0], p[1], p[2]);
    }
    if (wgf_keyboard_is_pressed(WGF_KEY_SPACE)) knock_back();
    g.arrived = 0;
    for (i = 0; i < MONSTERS; i++) {
        const bool there = wgf_nav_agent_has_arrived(g.monsters[i]);
        if (g.knocked[i] > 0.0f && (g.knocked[i] -= dt) <= 0.0f) wgf_nav_agent_set_steered(g.monsters[i], true);
        wgf_model_set_tint(g.bodies[i], there ? wgf_color_make(255, 150, 40, 255) : wgf_color_make(200, 50, 50, 255));
        g.arrived += there ? 1 : 0;
    }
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
    snprintf(line, sizeof(line), "libwgf agents: %d monsters, %d at the hero", MONSTERS, g.arrived);
    wgf_draw_text(0, line, 12, 36, 20, WGF_COLOR_RAYWHITE);
    wgf_draw_text(0, wgf_app_can_quit() ? "click: walk there   SPACE: knock back   ESC: quit"
                                        : "click: walk there   SPACE: knock back",
                  12, 64, 16, WGF_COLOR_LIGHTGRAY);
}

int main(void)
{
    wgf_window_set_title("libwgf crowd");
    wgf_window_set_size(1000, 600);
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA);
    wgf_window_set_resizable(true);
    wgf_debug_set_fps_visible(true);
    wgf_app_enable_arcade3d();
    wgf_app_enable_shadows();
    wgf_app_run(init, tick, frame, NULL, NULL);
    return 0;
}
