#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "layer/wgf_gfx_model_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "wgf_behavior.h"
#include "wgf_bounds.h"
#include "wgf_layer2d.h"
#include "wgf_arcade2d.h"
#include "wgf_collider.h"
#include "wgf_color.h"
#include "wgf_core_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_ecs_enable_priv.h"
#include "wgf_gfx_enable_priv.h"
#include "wgf_world.h"
#include "wgf_component.h"
#include "wgf_fs.h"
#include "wgf_lifetime.h"
#include "wgf_log.h"
#include "wgf_motion.h"
#include "wgf_actor.h"
#include "wgf_asset.h"
#include "wgf_emitter3d.h"
#include "wgf_resource.h"
#include "wgf_scene_file.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_layer3d.h"
#include "wgf_shape2d.h"
#include "wgf_sprite.h"
#include "wgf_text.h"
#include "wgf_time.h"
#include "wgf_decal3d.h"
#include "wgf_trail3d.h"

/* Scene files, headless: a file of actor trees loaded as a resource, READY with its top actors
 * and prefabs; spawned, each actor of its kind as the file specifies, with its components,
 * its behaviors (several, each's CREATED raised), and the actors inside it; a prefab
 * spawned, and one starting `from` another, its tree with it; each refusal FAILED; the
 * same path the same scene file; and the dump loaded again creating the same actors. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static char *copy_of(const char *text)
{
    char *copy = (char *)malloc(strlen(text) + 1);
    if (copy != NULL) memcpy(copy, text, strlen(text) + 1);
    return copy;
}

static bool near(float a, float b) { return fabsf(a - b) < 1e-4f; }

static void write_file(const char *path, const char *text)
{
    const wgf_fs_task_t task = wgf_fs_write_text(path, text);
    int i;
    for (i = 0; i < 1000 && wgf_fs_task_get_status(task) == WGF_FS_TASK_STATUS_PENDING; i++) wgf_core_priv_update();
    wgf_fs_task_destroy(task);
}

/* The scene file at `path`, with `text` written there first, updated until it isn't pending. */
static wgf_scene_file_t load(const char *path, const char *text)
{
    wgf_scene_file_t scene_file;
    double start;
    write_file(path, text);
    scene_file = wgf_scene_file_create(path);
    start = wgf_time_get_seconds();
    while (wgf_resource_get_status(scene_file) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - start < 30.0)
        wgf_core_priv_update();
    return scene_file;
}

/* A level, then saved changed: the ship's color, velocity, and behavior's speed changed and its
 * flame gone, a shield new under it; the rock gone; the sign a sprite now; a moon new at the
 * top; the bullet's lifetime longer; the dust prefab gone. */
static const char *level_before = "wgf-scene 2\n"
                                  "actor ship\n"
                                  "  shape2d circle=10 color=#FF0000\n"
                                  "  transform position=10,10,0\n"
                                  "  motion velocity=1,0,0\n"
                                  "  behavior name=Ship speed=3 lives=2\n"
                                  "end\n"
                                  "actor ship/flame\n"
                                  "  shape2d circle=2\n"
                                  "end\n"
                                  "actor rock\n"
                                  "  shape2d circle=5\n"
                                  "end\n"
                                  "actor sign\n"
                                  "  shape2d circle=1\n"
                                  "end\n"
                                  "prefab bullet\n"
                                  "  shape2d circle=1\n"
                                  "  lifetime seconds=4\n"
                                  "end\n"
                                  "prefab dust\n"
                                  "  shape2d circle=1\n"
                                  "end\n";

static const char *level_after = "wgf-scene 2\n"
                                 "actor ship\n"
                                 "  shape2d circle=10 color=#00FF00\n"
                                 "  transform position=10,10,0\n"
                                 "  motion velocity=5,0,0\n"
                                 "  behavior name=Ship speed=7 lives=2\n"
                                 "end\n"
                                 "actor ship/shield\n"
                                 "  shape2d circle=12\n"
                                 "end\n"
                                 "actor sign\n"
                                 "  sprite size=4,4\n"
                                 "end\n"
                                 "actor moon\n"
                                 "  shape2d circle=30\n"
                                 "end\n"
                                 "prefab bullet\n"
                                 "  shape2d circle=1\n"
                                 "  lifetime seconds=9\n"
                                 "end\n";

/* Update until `scene` has loaded again (wgf_asset_reload). */
static void settle_reload(wgf_scene_file_t scene_file)
{
    const double start = wgf_time_get_seconds();
    while (wgf_core_priv_resource_is_reloading(scene_file) && wgf_time_get_seconds() - start < 30.0)
        wgf_core_priv_update();
}

/* A scene file loaded again in place, under the game's own changes: what the file changed changed,
 * what the game changed retained, blocks gone removed and new ones created, a prefab's handle and its
 * spawned copy following it; and a file with a bad line preserving the scene file as it was. */
static void test_reload(void)
{
    const wgf_actor_t world = wgf_layer2d_create();
    wgf_scene_file_t level = load("scenes/level.scene", level_before);
    wgf_prefab_t bullet, dust;
    wgf_actor_t ship, flame, rock, sign, shot;
    expect(wgf_scene_file_spawn(level, world) == 3, "the level made");
    ship = wgf_actor_find(world, "ship");
    flame = wgf_actor_find(world, "ship/flame");
    rock = wgf_actor_find(world, "rock");
    sign = wgf_actor_find(world, "sign");
    bullet = wgf_scene_file_find_prefab(level, "bullet");
    dust = wgf_scene_file_find_prefab(level, "dust");
    shot = wgf_prefab_spawn(bullet, world);
    expect(ship && flame && rock && sign && bullet && dust && shot, "its actors, prefabs, and a bullet");
    wgf_actor_set_position(ship, 50, 60, 0); /* the game's */

    write_file("scenes/level.scene", level_after);
    expect(wgf_asset_reload("scenes/level.scene") == 1, "the level loads again");
    settle_reload(level);
    expect(wgf_handle_is_alive(ship) && wgf_shape2d_get_color(ship) == 0x00FF00FFu &&
               near(wgf_motion_get_velocity(ship).x, 5),
           "the ship retained, its color and velocity the new file's");
    expect(near(wgf_actor_get_position(ship).x, 50) && near(wgf_actor_get_position(ship).y, 60),
           "where the game moved it retained: the file's position didn't change");
    expect(strcmp(wgf_behavior_get_param(ship, wgf_actor_find_behavior(ship, "Ship"), "speed"), "7") == 0 &&
               wgf_actor_get_behavior_count(ship) == 1,
           "its behavior's parameter the new file's, the behavior not added twice");
    expect(!wgf_handle_is_alive(flame) && wgf_actor_find(world, "ship/shield") != 0,
           "its flame gone, a shield new under it");
    expect(!wgf_handle_is_alive(rock), "the rock gone");
    expect(!wgf_handle_is_alive(sign) && wgf_actor_get_kind(wgf_actor_find(world, "sign")) == WGF_ACTOR_KIND_SPRITE,
           "the sign a sprite now: made again");
    expect(wgf_actor_find(world, "moon") != 0, "a moon new at the top, under where the level was made");
    expect(wgf_handle_is_alive(shot) && near(wgf_lifetime_get_seconds(shot), 9),
           "the bullet already spawned: its lifetime the new file's");
    expect(wgf_scene_file_find_prefab(level, "bullet") == bullet && wgf_prefab_spawn(bullet, world) != 0,
           "the bullet's handle retained, and it spawns");
    expect(wgf_prefab_spawn(dust, world) == 0 && !wgf_scene_file_has_prefab(level, "dust"), "the dust prefab gone");

    wgf_log_set_level(WGF_LOG_LEVEL_ERROR); /* its bad line, logged on purpose */
    write_file("scenes/level.scene", "wgf-scene 2\nactor ship\n  shape2d wings=2\nend\n");
    expect(wgf_asset_reload("scenes/level.scene") == 1, "a file with a bad line, loading again");
    settle_reload(level);
    wgf_log_set_level(WGF_LOG_LEVEL_INFO);
    expect(wgf_resource_get_status(level) == WGF_RESOURCE_STATUS_READY && wgf_handle_is_alive(ship) &&
               wgf_actor_find(world, "moon") != 0,
           "what it had is retained");
    wgf_actor_destroy(world, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_resource_release(level);
}

/* Prefabs of another file (`from "file" name`): two copies of one, a prefab it starts as and a third file's under
 * it, changed by the file that places them; what isn't there a placeholder; and either file saved. */
static void test_other_files(void)
{
    static const char *const torch = "wgf-scene 2\n"
                                     "prefab flame\n  shape2d circle=2\n  lifetime seconds=30\nend\n"
                                     "prefab unused\nend\n"
                                     "prefab torch\n  shape2d circle=10 color=#FF0000\nend\n"
                                     "prefab torch/flame\n  from flame\n  transform position=0,5,0\nend\n"
                                     "prefab torch/spark\n  from \"scenes/kit/spark.scene\" spark\nend\n";
    static const char *const crypt = "wgf-scene 2\n"
                                     "prefab flame\n  sprite size=3,3\nend\n"
                                     "actor left\n  from \"scenes/kit/torch.scene\" torch\n"
                                     "  transform position=1,2,0\nend\n"
                                     "actor right\n  from \"scenes/kit/torch.scene\" torch\n"
                                     "  shape2d color=#0000FF\nend\n"
                                     "actor right/sign\nend\n"
                                     "actor own\n  from flame\nend\n"
                                     "actor lost\n  from \"scenes/kit/lost.scene\" lamp\n"
                                     "  transform position=7,8,0\nend\n"
                                     "actor odd\n  from \"scenes/kit/torch.scene\" lamp\nend\n";
    const wgf_actor_t world = wgf_layer2d_create(), deep = wgf_layer3d_create();
    wgf_actor_t left, right, lost;
    wgf_scene_file_t level;
    wgf_fs_task_destroy(wgf_fs_remove("scenes/kit/lost.scene")); /* a run's before this one */
    write_file("scenes/kit/spark.scene", "wgf-scene 2\nprefab spark\n  lifetime seconds=40\nend\n");
    write_file("scenes/kit/torch.scene", torch);
    level = load("scenes/crypt.scene", crypt);
    expect(wgf_resource_get_status(level) == WGF_RESOURCE_STATUS_READY && wgf_scene_file_spawn(level, world) == 5,
           "a file placing another's prefabs, some of which aren't there");
    expect(wgf_scene_file_get_prefab_count(level) == 1 &&
               strcmp(wgf_scene_file_get_prefab_name(level, 0), "flame") == 0 &&
               strcmp(wgf_scene_file_get_prefab_name(level, 1), "") == 0 &&
               !wgf_scene_file_has_prefab(level, "torch"),
           "the others' prefabs aren't its own");
    left = wgf_actor_find(world, "left");
    right = wgf_actor_find(world, "right");
    lost = wgf_actor_find(world, "lost");
    expect(wgf_shape2d_get_color(left) == 0xFF0000FFu && wgf_shape2d_get_color(right) == 0x0000FFFFu &&
               near(wgf_actor_get_position(left).y, 2),
           "two copies, each with what the file changed of it");
    expect(near(wgf_lifetime_get_seconds(wgf_actor_find(left, "flame")), 30) &&
               near(wgf_actor_get_position(wgf_actor_find(right, "flame")).y, 5) &&
               near(wgf_lifetime_get_seconds(wgf_actor_find(right, "spark")), 40) &&
               wgf_actor_find(right, "sign") != 0 && wgf_actor_find(left, "sign") == 0,
           "what is under it: a prefab of its file, a third file's, and an actor added to one copy");
    expect(wgf_actor_get_kind(wgf_actor_find(world, "own")) == WGF_ACTOR_KIND_SPRITE,
           "a prefab of the same name in each file: each its own");
    expect(wgf_actor_get_kind(lost) == WGF_ACTOR_KIND_SPRITE && wgf_sprite_get_texture(lost) != 0 &&
               near(wgf_sprite_get_size(lost).x, 32) && near(wgf_actor_get_position(lost).x, 7) &&
               wgf_actor_get_kind(wgf_actor_find(world, "odd")) == WGF_ACTOR_KIND_SPRITE,
           "a file that isn't there, or without that prefab: a placeholder, where the prefab would be");
    expect(wgf_scene_file_spawn(level, deep) == 5 &&
               wgf_actor_get_kind(wgf_actor_find(deep, "lost")) == WGF_ACTOR_KIND_MODEL,
           "on a 3D layer, a model");
    {
        wgf_mesh_t cube = 0;
        wgf_material_t checker = 0;
        const wgf_actor_t cube_model = wgf_actor_find(deep, "lost");
        expect(wgf_gfx_priv_model_placeholder(&cube, &checker) && wgf_model_get_mesh(cube_model) == cube &&
                   wgf_model_get_material(cube_model, 0) == checker &&
                   wgf_resource_get_status(cube) == WGF_RESOURCE_STATUS_READY,
               "which is a failed model's cube and checker, drawn as any cube is");
    }

    write_file("scenes/kit/torch.scene",
               "wgf-scene 2\nprefab torch\n  shape2d circle=10 color=#00FF00\nend\n"
               "prefab torch/spark\n  from \"scenes/kit/spark.scene\" spark\nend\n");
    expect(wgf_asset_can_reload("scenes/kit/torch.scene") && wgf_asset_reload("scenes/kit/torch.scene") == 1,
           "the prefab's file saved: what places it loads again");
    settle_reload(level);
    expect(wgf_shape2d_get_color(left) == 0x00FF00FFu && wgf_shape2d_get_color(right) == 0x0000FFFFu &&
               wgf_actor_find(left, "flame") == 0 && wgf_actor_find(right, "sign") != 0,
           "its copies changed in place, but for what a copy has its own of");
    write_file("scenes/kit/spark.scene", "wgf-scene 2\nprefab spark\n  lifetime seconds=50\nend\n");
    expect(wgf_asset_reload("scenes/kit/spark.scene") == 1, "and a file that one names");
    settle_reload(level);
    expect(near(wgf_lifetime_get_seconds(wgf_actor_find(left, "spark")), 50), "through both");
    write_file("scenes/kit/lost.scene", "wgf-scene 2\nprefab lamp\n  shape2d circle=4\nend\n");
    expect(wgf_asset_reload("scenes/crypt.scene") == 1, "the missing file written, and the level loaded again");
    settle_reload(level);
    lost = wgf_actor_find(world, "lost");
    expect(wgf_actor_get_kind(lost) == WGF_ACTOR_KIND_SHAPE2D && near(wgf_actor_get_position(lost).x, 7),
           "the placeholder is the prefab now");

    write_file("scenes/kit/loop_b.scene", "wgf-scene 2\nprefab b\n  from \"scenes/kit/loop_a.scene\" a\nend\n");
    expect(wgf_resource_get_status(load("scenes/kit/loop_c.scene",
                                       "wgf-scene 2\nprefab c\n  from \"./scenes/kit/loop_c.scene\" c\nend\n")) ==
               WGF_RESOURCE_STATUS_FAILED,
           "a file that starts as its own prefab: refused");
    level = load("scenes/kit/loop_a.scene",
                 "wgf-scene 2\nprefab a\n  from \"scenes/kit/loop_b.scene\" b\nend\nactor top\n  from a\nend\n");
    expect(wgf_scene_file_spawn(level, world) == 1 &&
               wgf_actor_get_kind(wgf_actor_find(world, "top")) == WGF_ACTOR_KIND_SPRITE,
           "two files that start as each other's: the one that comes back is refused, a placeholder in its place");
    wgf_actor_destroy(world, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(deep, WGF_ACTOR_DESTROY_CHILDREN);
}

/* What a scene file's lister names, each followed by a line's end. */
static char listed[512];

static void collect(const char *uri, const char *fallback_uri, bool required, void *context)
{
    (void)fallback_uri;
    (void)context;
    snprintf(listed + strlen(listed), sizeof(listed) - strlen(listed), "%s%s\n", required ? "!" : "", uri);
}

static bool refused(const char *name, const char *text)
{
    char path[64];
    wgf_scene_file_t scene_file;
    bool failed;
    snprintf(path, sizeof(path), "scenes/bad_%s.scene", name);
    scene_file = load(path, text);
    failed = wgf_resource_get_status(scene_file) == WGF_RESOURCE_STATUS_FAILED &&
            wgf_scene_file_spawn(scene_file, 0) == 0;
    wgf_resource_release(scene_file);
    return failed;
}

static const char *field_scene =
    "wgf-scene 2\n"
    "# the field\n"
    "collider_layers ship=1 rock=2\n"
    "collider_layers bullet=4\n"
    "prefab rock\n"
    "  shape2d polygon=0,0,10,0,10,10 outline=2 color=#80FF00\n"
    "  motion velocity=0,-20,0 spin=0,0,1\n"
    "  bounds rect=0,0,800,600 mode=wrap margin=30\n"
    "  collider radius=24 collision_layer=rock collision_mask=ship|bullet\n"
    "  behavior name=Rock size=3 label=\"big \\\"one\\\"\"\n"
    "  behavior name=Spinner mask=visor\n"
    "end\n"
    "prefab rock/dust\n"
    "  emitter2d rate=5\n"
    "end\n"
    "prefab small_rock\n"
    "  from rock\n"
    "  collider radius=8\n"
    "  behavior size=1\n"
    "end\n"
    "actor ship\n"
    "  shape2d circle=10\n"
    "  transform position=400,300,0 rotation=0,0,1.5\n"
    "  motion damping=0.5 max_speed=300\n"
    "  bounds mode=clamp\n"
    "end\n"
    "actor ship/label\n"
    "  text string=\"P1\" size=12 color=#FFFFFF align=center,middle outline_width=2 outline_color=#FF0000FF "
    "shadow_offset=1,3\n"
    "  transform position=0,-20,0\n"
    "end\n"
    "actor\n"
    "  from rock\n"
    "  transform position=100,100,0\n"
    "  lifetime seconds=4\n"
    "end\n";

/* Colliders of every shape, a scene file of their own. */
static const char *shapes_scene = "wgf-scene 2\n"
                                  "actor crate\n"
                                  "  collider rectangle=16,8 offset=0,-4 collision_layer=4\n"
                                  "end\n"
                                  "actor ramp\n"
                                  "  collider polygon=0,0,32,0,32,-16\n"
                                  "end\n"
                                  "actor wall\n"
                                  "  collider segment=0,0,0,64\n"
                                  "end\n"
                                  "actor hero\n"
                                  "  arcade2d size=12,20 gravity=900 max_fall=600 solid_mask=3\n"
                                  "end\n"
                                  "actor block\n"
                                  "  collider box=4,2,6\n"
                                  "end\n"
                                  "actor walker\n"
                                  "  arcade3d size=1,2,0.5 velocity=0,0,3 gravity=20 max_fall=30 solid_mask=5\n"
                                  "end\n";

int main(void)
{
    wgf_actor_t layer, ship, rock, small;
    wgf_scene_file_t field;

    wgf_core_priv_init();
    wgf_gfx_priv_enable_emitters();
    wgf_gfx_priv_enable_trails();
    wgf_gfx_priv_enable_decals();
    wgf_gfx_priv_enable_gltf();
    wgf_scene_file_enable_reload(); /* what wgf serve does, to load its files again, scene files too */
    wgf_log_set_level(WGF_LOG_LEVEL_ERROR); /* the refusals below log, on purpose */
    expect(wgf_gfx_priv_start(), "gfx");
    layer = wgf_layer2d_create();

    /* loaded */
    field = load("scenes/field.scene", field_scene);
    expect(wgf_resource_get_status(field) == WGF_RESOURCE_STATUS_READY, "READY");
    expect(wgf_scene_file_get_actor_count(field) == 2 && wgf_scene_file_get_prefab_count(field) == 2,
           "two top actors, two prefabs");
    expect(strcmp(wgf_scene_file_get_prefab_name(field, 0), "rock") == 0 &&
               strcmp(wgf_scene_file_get_prefab_name(field, 1), "small_rock") == 0 &&
               strcmp(wgf_scene_file_get_prefab_name(field, 2), "") == 0,
           "the prefabs in file order");
    expect(wgf_scene_file_has_prefab(field, "rock") && !wgf_scene_file_has_prefab(field, "ship"),
           "has a prefab, not an actor");
    expect(wgf_scene_file_create("scenes/field.scene") == field, "the same path: the same scene");
    expect(wgf_asset_can_reload("scenes/field.scene"), "a scene file loads again in place");
    wgf_resource_release(field);

    /* spawned */
    wgf_world_pop_events(NULL, 0);
    expect(wgf_scene_file_spawn(field, 12345) == 0, "a parent that isn't an actor is refused");
    expect(wgf_scene_file_spawn(field, layer) == 2 && wgf_actor_get_count() == 2, "both made");
    ship = wgf_actor_find(layer, "ship");
    expect(ship != 0 && wgf_actor_get_parent(ship) == layer && wgf_actor_get_kind(ship) == WGF_ACTOR_KIND_SHAPE2D,
           "the ship, a shape, under the layer");
    expect(near(wgf_actor_get_position(ship).x, 400) && near(wgf_actor_get_rotation(ship).z, 1.5f), "its transform");
    expect(wgf_motion_get_damping(ship) == 0.5f && wgf_motion_get_max_speed(ship) == 300, "its motion");
    expect(wgf_bounds_get_mode(ship) == WGF_BOUNDS_MODE_CLAMP && wgf_bounds_get_rect(ship).z == 800,
           "its bounds: given, and the defaults for what wasn't");
    {
        const wgf_actor_t text = wgf_actor_find(ship, "label");
        expect(wgf_actor_get_parent(text) == ship && wgf_actor_get_kind(text) == WGF_ACTOR_KIND_TEXT &&
                   strcmp(wgf_text_get_string(text), "P1") == 0 && wgf_text_get_outline_width(text) == 2 &&
                   wgf_text_get_shadow_offset(text).y == 3 && near(wgf_actor_get_position(text).y, -20),
               "its text, an actor inside it");
    }
    {
        wgf_actor_t rocks[4];
        expect(wgf_actor_find_with_behavior("Rock", rocks, 4) == 1 && wgf_actor_count_with_behavior("Rock") == 1,
               "one rock");
        rock = rocks[0];
    }
    expect(near(wgf_motion_get_velocity(rock).y, -20) && wgf_bounds_get_margin(rock) == 30 &&
               wgf_collider_get_radius(rock) == 24 && wgf_collider_get_collision_layer(rock) == 2 &&
               wgf_collider_get_collision_mask(rock) == 5 && wgf_lifetime_get_seconds(rock) == 4,
           "the rock: from its prefab, and its own lines");
    expect(wgf_actor_get_behavior_count(rock) == 2 &&
               wgf_behavior_get_param_number(rock, wgf_actor_find_behavior(rock, "Rock"), "size") == 3 &&
               strcmp(wgf_behavior_get_param(rock, wgf_actor_find_behavior(rock, "Rock"), "label"), "big \"one\"") == 0,
           "its two behaviors, a quoted parameter unescaped");
    expect(wgf_actor_get_kind(rock) == WGF_ACTOR_KIND_SHAPE2D &&
               wgf_shape2d_get_point_count(rock) == 3 && wgf_shape2d_get_outline(rock) == 2 &&
               wgf_color_get_green(wgf_shape2d_get_color(rock)) == 0xFF,
           "its shape: the kind of its prefab");
    expect(wgf_actor_get_kind(wgf_actor_find(rock, "dust")) == WGF_ACTOR_KIND_EMITTER2D,
           "the prefab's actor inside it");
    {
        int out[4 * 8];
        expect(wgf_world_pop_events(out, 4 * 8) == 8 && out[0] == WGF_WORLD_EVENT_CREATED &&
                   (wgf_actor_t)out[1] == rock &&
                   out[6] == 2,
               "CREATED raised for each behavior");
    }

    /* spawned */
    small = wgf_prefab_spawn(wgf_scene_file_find_prefab(field, "small_rock"), layer);
    expect(small != 0 && wgf_collider_get_radius(small) == 8 && wgf_collider_get_collision_layer(small) == 2 &&
               wgf_behavior_get_param_number(small, wgf_actor_find_behavior(small, "Spinner"), "size") == 1 &&
               wgf_behavior_get_param_number(small, wgf_actor_find_behavior(small, "Rock"), "size") == 3 &&
               wgf_actor_find(small, "dust") != 0,
           "a prefab from another: its lines over the other's, `behavior` without a name the last one's, its tree");
    expect(wgf_scene_file_find_prefab(field, "nothing") == 0 && wgf_scene_file_find_prefab(12345, "rock") == 0 &&
               wgf_prefab_spawn(0, layer) == 0 && wgf_prefab_spawn(12345, layer) == 0,
           "a prefab it hasn't, or a scene file that isn't one, is refused");
    expect(wgf_actor_count_with_behavior("Rock") == 2, "two rocks");
    {
        const wgf_prefab_t rock_prefab = wgf_scene_file_find_prefab(field, "rock");
        const wgf_actor_t placed = wgf_prefab_spawn_at(rock_prefab, layer, 30, 40, 0, 1.25f);
        expect(near(wgf_actor_get_position(placed).x, 30) && near(wgf_actor_get_position(placed).y, 40) &&
                   near(wgf_actor_get_rotation(placed).z, 1.25f) && wgf_actor_count_with_behavior("Rock") == 3,
               "spawned at a place, turned about z on a 2D layer");
        expect(wgf_prefab_spawn_at(0, layer, 0, 0, 0, 0) == 0 &&
                   wgf_prefab_spawn_at(rock_prefab, 12345, 0, 0, 0, 0) == 0,
               "and refused as a spawn is");
        expect(rock_prefab != 0 && wgf_scene_file_find_prefab(field, "rock") == rock_prefab &&
                   strcmp(wgf_handle_get_kind_name(rock_prefab), "ecs.prefab") == 0,
               "a prefab is a handle of its own, the same each time it is found");
        wgf_actor_destroy(placed, WGF_ACTOR_DESTROY_CHILDREN);
    }

    /* the dump, loaded again: the same actors */
    {
        char dumped[16384];
        wgf_scene_file_t again;
        snprintf(dumped, sizeof(dumped), "%s", wgf_world_dump());
        expect(strncmp(dumped, "wgf-scene 2\n", 12) == 0, "the dump is a scene");
        wgf_world_clear();
        again = load("scenes/dumped.scene", dumped);
        expect(wgf_resource_get_status(again) == WGF_RESOURCE_STATUS_READY, "it loads");
        expect(wgf_scene_file_spawn(again, layer) == 3, "the three made again");
        expect(strcmp(wgf_world_dump(), dumped) == 0, "dumped again: the same text");
        ship = wgf_actor_find(layer, "ship");
        expect(near(wgf_actor_get_position(ship).x, 400) && wgf_actor_count_with_behavior("Rock") == 2 &&
                   wgf_actor_get_kind(wgf_actor_find(ship, "label")) == WGF_ACTOR_KIND_TEXT,
               "the same actors");
        wgf_resource_release(again);
    }
    {
        const wgf_prefab_t rock_prefab = wgf_scene_file_find_prefab(field, "rock");
        wgf_resource_release(field);
        expect(rock_prefab != 0 && wgf_prefab_spawn(rock_prefab, layer) == 0,
               "a released scene file's prefabs go with it: their handles stale");
    }

    /* colliders of every shape and a 2D body, read, dumped, and loaded again the same */
    {
        wgf_scene_file_t shapes, again;
        char dumped[4096];
        wgf_world_clear();
        shapes = load("scenes/shapes.scene", shapes_scene);
        { /* before the arcade bodies are enabled: the arcade lines and the box skipped, the rest made */
            const wgf_scene_file_t early = load("scenes/early.scene", "wgf-scene 2\n"
                                                                 "actor early_hero\n"
                                                                 "  arcade2d size=12,20\n"
                                                                 "end\n"
                                                                 "actor early_walker\n"
                                                                 "  arcade3d size=1,2,0.5\n"
                                                                 "end\n"
                                                                 "actor early_block\n"
                                                                 "  collider box=4,2,6 collision_layer=4\n"
                                                                 "end\n"
                                                                 "actor early_level\n"
                                                                 "  collider mesh=true\n"
                                                                 "end\n");
            const wgf_actor_t block = (wgf_scene_file_spawn(early, layer), wgf_actor_find(layer, "early_block"));
            expect(block != 0, "made without the arcade");
            expect(!wgf_actor_has_component(wgf_actor_find(layer, "early_hero"), WGF_COMPONENT_ARCADE2D) &&
                       !wgf_actor_has_component(wgf_actor_find(layer, "early_walker"), WGF_COMPONENT_ARCADE3D),
                   "an arcade line not enabled: no body");
            expect(wgf_actor_has_component(block, WGF_COMPONENT_COLLIDER) &&
                       wgf_collider_get_shape(block) != WGF_COLLIDER_SHAPE_BOX &&
                           wgf_collider_get_collision_layer(block) == 4,
                   "a box not enabled: the collider without it, its other keys as written");
            expect(wgf_collider_get_shape(wgf_actor_find(layer, "early_level")) != WGF_COLLIDER_SHAPE_MESH,
                   "a mesh collider not enabled: the collider without it");
            wgf_resource_release(early);
            wgf_world_clear();
        }
        wgf_ecs_priv_enable_arcade2d();
        wgf_ecs_priv_enable_arcade3d(); /* boxes and meshes too */
        {
            const wgf_scene_file_t level = load("scenes/level.scene", "wgf-scene 2\n"
                                                                 "actor level\n"
                                                                 "  collider mesh=true\n"
                                                                 "end\n");
            expect(wgf_scene_file_spawn(level, layer) == 1 &&
                       wgf_collider_get_shape(wgf_actor_find(layer, "level")) == WGF_COLLIDER_SHAPE_MESH,
                   "a mesh collider, enabled");
            wgf_resource_release(level);
            wgf_world_clear();
        }
        expect(wgf_scene_file_spawn(shapes, layer) == 6, "four shaped colliders and two bodies");
        {
            const wgf_actor_t hero = wgf_actor_find(layer, "hero");
            expect(near(wgf_arcade2d_get_size(hero).y, 20) && near(wgf_arcade2d_get_gravity(hero), 900) &&
                       near(wgf_arcade2d_get_max_fall_speed(hero), 600) && wgf_arcade2d_get_solid_mask(hero) == 3,
                   "a 2D body");
        }
        {
            const wgf_actor_t block = wgf_actor_find(layer, "block"), walker = wgf_actor_find(layer, "walker");
            expect(wgf_collider_get_shape(block) == WGF_COLLIDER_SHAPE_BOX && near(wgf_collider_get_box(block).z, 6) &&
                       wgf_actor_has_component(walker, WGF_COMPONENT_ARCADE3D),
                   "a box collider; a 3D body");
        }
        {
            const wgf_actor_t crate = wgf_actor_find(layer, "crate"), ramp = wgf_actor_find(layer, "ramp"),
                              wall = wgf_actor_find(layer, "wall");
            float points[8];
            expect(wgf_collider_get_shape(crate) == WGF_COLLIDER_SHAPE_RECTANGLE &&
                       near(wgf_collider_get_size(crate).y, 8) &&
                       near(wgf_collider_get_offset(crate).y, -4) && wgf_collider_get_collision_layer(crate) == 4,
                   "a rectangle collider, offset");
            expect(wgf_collider_get_shape(ramp) == WGF_COLLIDER_SHAPE_POLYGON &&
                       wgf_collider_get_points(ramp, points, 8) == 6 &&
                       near(points[5], -16),
                   "a polygon collider");
            expect(wgf_collider_get_shape(wall) == WGF_COLLIDER_SHAPE_SEGMENT &&
                       wgf_collider_get_points(wall, points, 8) == 4 &&
                       near(points[3], 64),
                   "a segment collider");
        }
        snprintf(dumped, sizeof(dumped), "%s", wgf_world_dump());
        expect(strstr(dumped, "collider rectangle=16,8 offset=0,-4 collision_layer=4") != NULL &&
                   strstr(dumped, "collider polygon=0,0,32,0,32,-16") != NULL &&
                   strstr(dumped, "collider segment=0,0,0,64") != NULL &&
                   strstr(dumped, "collider box=4,2,6") != NULL &&
                   strstr(dumped, "arcade3d size=1,2,0.5 velocity=0,0,3 gravity=20 max_fall=30 solid_mask=5") != NULL,
               "dumped as written");
        wgf_world_clear();
        again = load("scenes/shapes_dumped.scene", dumped);
        expect(wgf_scene_file_spawn(again, layer) == 6 && strcmp(wgf_world_dump(), dumped) == 0,
               "loaded again: dumped the same");
        wgf_resource_release(again);
        wgf_resource_release(shapes);
    }

    /* references: by a name on the layer, a path from one, from the actor and its parent,
       found once as the scene file's actors are all made (a later one too), and again when spawned */
    {
        wgf_scene_file_t track;
        wgf_actor_t car, gate, wheel, smoke, spawned;
        int b;
        wgf_world_clear();
        track = load("scenes/track.scene", "wgf-scene 2\n"
                                           "prefab marker\n"
                                           "  behavior name=Marker car=@car self=@. up=@..\n"
                                           "end\n"
                                           "actor car\n"
                                           "  behavior name=Car gate=@start_gate smoke=@./wheel_rl/smoke\n"
                                           "  behavior wheel=@car/wheel_rl missing=@nobody plain=text\n"
                                           "end\n"
                                           "actor car/wheel_rl\n"
                                           "  behavior name=Wheel car=@.. gate=@../../start_gate past=@../../../x\n"
                                           "end\n"
                                           "actor car/wheel_rl/smoke\n"
                                           "end\n"
                                           "actor start_gate\n"
                                           "end\n");
        expect(wgf_scene_file_spawn(track, layer) == 2, "two top actors");
        car = wgf_layer2d_find_actor(layer, "car");
        gate = wgf_layer2d_find_actor(layer, "start_gate");
        wheel = wgf_actor_find(car, "wheel_rl");
        smoke = wgf_actor_find(car, "wheel_rl/smoke");
        b = wgf_actor_find_behavior(car, "Car");
        expect(gate != 0 && wgf_behavior_get_param_actor(car, b, "gate") == gate,
               "a name on the layer, made after the actor referring to it");
        expect(wgf_behavior_get_param_actor(car, b, "smoke") == smoke &&
                   wgf_behavior_get_param_actor(car, b, "wheel") == wheel,
               "a path from the actor, and one from a name");
        expect(wgf_behavior_get_param_actor(car, b, "missing") == 0 &&
                   wgf_behavior_get_param_actor(car, b, "plain") == 0 &&
                   wgf_behavior_get_param_actor(car, b, "absent") == 0 &&
                   strcmp(wgf_behavior_get_param(car, b, "gate"), "@start_gate") == 0,
               "none found, not a reference, or no such parameter: 0; the text retained");
        b = wgf_actor_find_behavior(wheel, "Wheel");
        expect(wgf_behavior_get_param_actor(wheel, b, "car") == car &&
                   wgf_behavior_get_param_actor(wheel, b, "gate") == gate &&
                   wgf_behavior_get_param_actor(wheel, b, "past") == 0,
               "the parent, a path up and down again, and up past the layer: none");
        spawned = wgf_prefab_spawn(wgf_scene_file_find_prefab(track, "marker"), smoke);
        b = wgf_actor_find_behavior(spawned, "Marker");
        expect(wgf_behavior_get_param_actor(spawned, b, "car") == car &&
                   wgf_behavior_get_param_actor(spawned, b, "self") == spawned &&
                   wgf_behavior_get_param_actor(spawned, b, "up") == smoke,
               "spawned: found from where it is");
        expect(wgf_behavior_set_param(spawned, b, "car", "@start_gate") &&
                   wgf_behavior_get_param_actor(spawned, b, "car") == gate &&
                   wgf_behavior_set_param(spawned, b, "car", "gate") &&
                   wgf_behavior_get_param_actor(spawned, b, "car") == 0,
               "set: found as it is set, and no longer a reference");
        wgf_actor_destroy(gate, WGF_ACTOR_DESTROY_CHILDREN);
        expect(wgf_behavior_get_param_actor(car, wgf_actor_find_behavior(car, "Car"), "gate") == 0,
               "an actor since destroyed: 0");
        expect(strstr(wgf_world_dump(), "gate=\"@start_gate\"") != NULL, "dumped as written");
        wgf_world_clear();
        wgf_resource_release(track);
    }

    /* models: a generated mesh by its create call's parameters, shared, and its tint, once
       a layer is made; the dump writes them the same */
    {
        wgf_scene_file_t garage;
        wgf_actor_t car, world3d, cone;
        wgf_mesh_t cube;
        wgf_world_clear();
        world3d = wgf_layer3d_create();
        garage = load("scenes/garage.scene", "wgf-scene 2\n"
                                             "prefab cone\n"
                                             "  transform rotation=0.5,0,0 scale=2,2,2\n"
                                             "end\n"
                                             "actor car\n"
                                             "  model roughness=0.25 cube=2,1,4 tint=#FF0000FF\n"
                                             "  model metallic=0.5 cast_shadows=false\n"
                                             "  motion\n"
                                             "end\n"
                                             "actor wall\n"
                                             "  model cube=1,1,1 visible=false\n"
                                             "  motion\n"
                                             "end\n"
                                             "actor panel\n"
                                             "  shape2d rectangle=40,20 corner=6 pickable=false\n"
                                             "  motion\n"
                                             "end\n"
                                             "actor coin\n"
                                             "  sprite size=8,8 pick_alpha=0.5\n"
                                             "  motion\n"
                                             "end\n");
        expect(wgf_scene_file_spawn(garage, layer) == 4, "the models made, and the 2D");
        {
            const wgf_actor_t panel = wgf_actor_find(layer, "panel"), coin = wgf_actor_find(layer, "coin");
            expect(!wgf_actor_is_pickable(panel) && near(wgf_shape2d_get_corner_radius(panel), 6) &&
                       near(wgf_sprite_get_pick_alpha(coin), 0.5f) && wgf_actor_is_pickable(coin),
                   "pickable=false, a corner radius, and a sprite's pick alpha");
            expect(strstr(wgf_world_dump(), "outline=0 corner=6 color=#FFFFFFFF pivot=0.5,0.5 pickable=false\n") !=
                           NULL &&
                       strstr(wgf_world_dump(), " pick_alpha=0.5\n") != NULL,
                   "dumped as written");
        }
        cone = wgf_prefab_spawn_at(wgf_scene_file_find_prefab(garage, "cone"), world3d, 1, 2, 3, 0.25f);
        expect(near(wgf_actor_get_position(cone).z, 3) && near(wgf_actor_get_rotation(cone).y, 0.25f) &&
                   near(wgf_actor_get_rotation(cone).x, 0.5f) && near(wgf_actor_get_scale(cone).x, 2),
               "on a 3D layer, turned about y, its other angle and its scale the prefab's");
        car = wgf_actor_find(layer, "car");
        cube = wgf_mesh_create_cube(2, 1, 4);
        expect(wgf_actor_get_kind(car) == WGF_ACTOR_KIND_MODEL && wgf_model_get_mesh(car) == cube &&
                   wgf_model_get_tint(car) == 0xFF0000FFu,
               "a model: its generated mesh (the same, shared) and its tint");
        wgf_resource_release(cube); /* the reference the comparison obtained */
        expect(wgf_model_get_material(car, 0) != wgf_mesh_get_material(cube, 0) &&
                   near(wgf_material_get_float(wgf_model_get_material(car, 0), "roughness"), 0.25f) &&
                   near(wgf_material_get_float(wgf_model_get_material(car, 0), "metallic"), 0.5f) &&
                   near(wgf_material_get_float(wgf_mesh_get_material(cube, 0), "roughness"), 0.5f),
               "roughness= and metallic=, before its shape or after: a material of its own, the mesh's as it was");
        expect(!wgf_model_is_shadow_casting(car) && wgf_model_is_shadow_receiving(car),
               "its shadows: cast_shadows=false, receiving as a model does");
        expect(strstr(wgf_world_dump(), "model cube=2,1,4 tint=#FF0000FF roughness=0.25 metallic=0.5 "
                                        "cast_shadows=false receive_shadows=true\n") != NULL,
               "dumped as it was written");
        expect(!wgf_actor_is_visible(wgf_actor_find(layer, "wall")) && wgf_actor_is_visible(car),
               "visible=false: the actor's own output off (a body's model, say), and only its");
        expect(strstr(wgf_world_dump(), "model cube=1,1,1 tint=#FFFFFFFF cast_shadows=true receive_shadows=true "
                                        "visible=false\n") != NULL,
               "dumped hidden");
        { /* a decal's keys, and dumped as written */
            wgf_scene_file_t gore = load("scenes/gore.scene",
                                         "wgf-scene 2\n"
                                         "actor stain\n"
                                         "  decal3d texture=\"textures/none.png\" size=2,0.5,3 tint=#800000C0 "
                                         "roughness=0.25 emissive=#0080FF emissive_intensity=2 decal_mask=-3\n"
                                         "  motion\n"
                                         "end\n");
            wgf_actor_t stain;
            expect(wgf_scene_file_spawn(gore, layer) == 1, "a decal made");
            stain = wgf_actor_find(layer, "stain");
            expect(wgf_actor_get_kind(stain) == WGF_ACTOR_KIND_DECAL3D && wgf_decal3d_get_texture(stain) != 0 &&
                       wgf_decal3d_get_size(stain).z == 3.0f && wgf_decal3d_get_tint(stain) == 0x800000C0u &&
                       wgf_decal3d_get_roughness(stain) == 0.25f &&
                       wgf_decal3d_get_emissive_color(stain) == 0x0080FFFFu &&
                       wgf_decal3d_get_emissive_intensity(stain) == 2.0f && wgf_decal3d_get_decal_mask(stain) == -3,
                   "its keys");
            expect(strstr(wgf_world_dump(), "decal3d texture=\"textures/none.png\" size=2,0.5,3 tint=#800000C0 "
                                            "roughness=0.25 emissive=#0080FFFF emissive_intensity=2 decal_mask=-3\n") !=
                       NULL,
                   "and dumped");
            wgf_actor_destroy(stain, WGF_ACTOR_DESTROY_CHILDREN);
            wgf_resource_release(gore);
        }
        { /* a trail's keys, and dumped as written */
            wgf_scene_file_t sword = load("scenes/sword.scene", "wgf-scene 2\n"
                                                           "actor blade\n"
                                                           "  trail3d edge_start=0,0.25,0 edge_end=0,1.5,0.5 "
                                                           "emitting=true life=0.5 color=#7090C0,#00407000 "
                                                           "alpha=blend visible=false\n"
                                                           "  motion\n"
                                                           "end\n");
            wgf_actor_t blade;
            expect(wgf_scene_file_spawn(sword, layer) == 1, "a trail made");
            blade = wgf_actor_find(layer, "blade");
            expect(wgf_actor_get_kind(blade) == WGF_ACTOR_KIND_TRAIL3D && wgf_trail3d_is_emitting(blade) &&
                       wgf_trail3d_get_edge_start(blade).y == 0.25f && wgf_trail3d_get_edge_end(blade).z == 0.5f &&
                       wgf_trail3d_get_life(blade) == 0.5f && wgf_trail3d_get_start_color(blade) == 0x7090C0FFu &&
                       wgf_trail3d_get_end_color(blade) == 0x00407000u &&
                       wgf_trail3d_get_alpha_mode(blade) == WGF_ALPHA_MODE_BLEND,
                   "its keys");
            expect(strstr(wgf_world_dump(), "trail3d edge_start=0,0.25,0 edge_end=0,1.5,0.5 emitting=true life=0.5 "
                                            "color=#7090C0FF,#00407000 alpha=blend visible=false\n") != NULL,
                   "and dumped");
            wgf_actor_destroy(blade, WGF_ACTOR_DESTROY_CHILDREN);
            wgf_resource_release(sword);
        }
        { /* an emitter's keys, 3D, and dumped as written */
            wgf_scene_file_t fire = load("scenes/fire.scene", "wgf-scene 2\n"
                                                         "actor smoke\n"
                                                         "  emitter3d rate=10 max=32 velocity=0,1,0,0.5 size=1,2 "
                                                         "alpha=blend ending=true palette=#FF0000,#00FF00 "
                                                         "size_keys=0:0.5,0.2:2,1:3 "
                                                         "color_keys=0:#E0E0E000,0.1:#E0E0E080,1:#60606000 "
                                                         "spawn_shell=true aligned=true wander=0.5,2 orbit=1,3 "
                                                         "pulse=4,2 local_space=true lit=0.75 light_layer=6 "
                                                         "spawn_ellipsoid=0.4,0,0.4 normal_velocity=14\n"
                                                         "  motion\n"
                                                         "end\n");
            wgf_actor_t smoke;
            expect(wgf_scene_file_spawn(fire, layer) == 1, "an emitter made");
            smoke = wgf_actor_find(layer, "smoke");
            expect(wgf_actor_get_kind(smoke) == WGF_ACTOR_KIND_EMITTER3D && wgf_emitter3d_get_rate(smoke) == 10 &&
                       wgf_emitter3d_get_max(smoke) == 32 && near(wgf_emitter3d_get_spread(smoke), 0.5f) &&
                       wgf_emitter3d_get_alpha_mode(smoke) == WGF_ALPHA_MODE_BLEND && wgf_emitter3d_is_ending(smoke) &&
                       wgf_emitter3d_get_palette_count(smoke) == 2 &&
                       wgf_emitter3d_get_palette_color(smoke, 1) == 0x00FF00FFu,
                   "its keys");
            expect(wgf_emitter3d_get_size_key_count(smoke) == 3 &&
                       near(wgf_emitter3d_get_size_key_time(smoke, 1), 0.2f) &&
                       wgf_emitter3d_get_size_key_value(smoke, 2) == 3.0f &&
                       wgf_emitter3d_get_color_key_count(smoke) == 3 &&
                       wgf_emitter3d_get_color_key_value(smoke, 1) == 0xE0E0E080u,
                   "its curves' keys, in place of size= and color='s two");
            expect(wgf_emitter3d_is_spawn_shell(smoke) && wgf_emitter3d_is_aligned_to_motion(smoke) &&
                       wgf_emitter3d_get_wander(smoke).x == 0.5f &&
                       wgf_emitter3d_get_wander(smoke).y == 2.0f &&
                       wgf_emitter3d_get_orbit(smoke).x == 1.0f && wgf_emitter3d_get_orbit(smoke).y == 3.0f &&
                       wgf_emitter3d_get_pulse(smoke).x == 4.0f && wgf_emitter3d_get_pulse(smoke).y == 1.0f &&
                       wgf_emitter3d_is_local_space(smoke),
                   "its shell, alignment, wander, orbit, pulse (its depth held to 1), and local space");
            expect(wgf_emitter3d_get_lit(smoke) == 0.75f && wgf_emitter3d_get_light_layer(smoke) == 6 &&
                       strstr(wgf_world_dump(), " lingering=false lit=0.75 light_layer=6\n") != NULL,
                   "its light and its light layers, dumped too");
            expect(near(wgf_emitter3d_get_spawn_ellipsoid(smoke).x, 0.4f) &&
                       wgf_emitter3d_get_spawn_ellipsoid(smoke).y == 0.0f &&
                       wgf_emitter3d_get_normal_velocity(smoke).x == 14.0f &&
                       wgf_emitter3d_get_normal_velocity(smoke).y == 0.0f &&
                       strstr(wgf_world_dump(), " spawn_ellipsoid=0.400000006,0,0.400000006 ") != NULL &&
                       strstr(wgf_world_dump(), " normal_velocity=14,0 ") != NULL,
                   "its ellipsoid and normal velocity, dumped too");
            wgf_emitter3d_set_spawn_box(smoke, 1, 2, 3);
            expect(strstr(wgf_world_dump(), " spawn_box=1,2,3 velocity=") != NULL,
                   "a box dumped alone: an ellipsoid after it would replace it");
            expect(strstr(wgf_world_dump(), "spawn_shell=true drag=0 inherit=0 stretch=0 aligned=true wander=0.5,2 "
                                            "orbit=1,3 pulse=4,1 local_space=true") != NULL,
                   "and dumped");
            expect(strstr(wgf_world_dump(), "size=0.5,3,0 size_keys=0:0.5,0.200000003:2,1:3 color=#E0E0E000,#60606000 "
                                            "color_keys=0:#E0E0E000,0.100000001:#E0E0E080,1:#60606000") != NULL,
                   "its curves dumped with their keys");
            expect(strstr(wgf_world_dump(), "emitter3d frames=1,1,1,0 rate=10 emitting=true max=32") != NULL &&
                       strstr(wgf_world_dump(), "velocity=0,1,0,0.5,0") != NULL &&
                       strstr(wgf_world_dump(), "palette=#FF0000FF,#00FF00FF spin=0,0 alpha=blend") != NULL,
                   "dumped as it was written");
            wgf_actor_destroy(smoke, WGF_ACTOR_DESTROY_CHILDREN);
            wgf_resource_release(fire);
        }
        { /* a sign: a sprite and text in 3D, their alpha mode and facings, dumped as written */
            wgf_scene_file_t signs = load("scenes/signs.scene", "wgf-scene 2\n"
                                                           "actor board\n"
                                                           "  sprite alpha=mask cutoff=0.25 facing=camera-y\n"
                                                           "  motion\n"
                                                           "end\n"
                                                           "actor banner\n"
                                                           "  text string=\"GO\" facing=free\n"
                                                           "  motion\n"
                                                           "end\n");
            wgf_actor_t board, banner;
            expect(wgf_scene_file_spawn(signs, layer) == 2, "a sprite and a text made");
            board = wgf_actor_find(layer, "board");
            banner = wgf_actor_find(layer, "banner");
            expect(wgf_sprite_get_alpha_mode(board) == WGF_ALPHA_MODE_MASK &&
                       near(wgf_sprite_get_alpha_cutoff(board), 0.25f) &&
                       wgf_sprite_get_facing(board) == WGF_SPRITE_FACING_CAMERA_FIXED_Y &&
                       wgf_text_get_facing(banner) == WGF_SPRITE_FACING_FREE,
                   "a sprite's alpha mode, cutoff, and facing; a text's facing");
            expect(strstr(wgf_world_dump(), "alpha=mask cutoff=0.25 facing=camera-y\n") != NULL &&
                       strstr(wgf_world_dump(), "align=left,top facing=free\n") != NULL,
                   "dumped as written");
            expect(refused("facing", "wgf-scene 2\nactor\n  sprite facing=sideways\nend\n"), "a facing that isn't one");
            expect(refused("keys", "wgf-scene 2\nactor\n  emitter3d size_keys=0:1,1.5:2\nend\n") &&
                       refused("keys2", "wgf-scene 2\nactor\n  emitter3d color_keys=0:1\nend\n") &&
                       refused("keys3", "wgf-scene 2\nactor\n  emitter3d size_keys=0:-1\nend\n"),
                   "a curve's key at a time outside 0..1, a color that isn't one, or a negative size");
            wgf_actor_destroy(board, WGF_ACTOR_DESTROY_CHILDREN);
            wgf_actor_destroy(banner, WGF_ACTOR_DESTROY_CHILDREN);
            wgf_resource_release(signs);
        }
        wgf_world_clear();
        wgf_resource_release(garage);
    }

    /* a model of a glTF file: its path, its tree made under it once loaded, and dumped as the
       one line that creates it again (in an application with glTF: one that calls wgf_mesh_create) */
    {
        wgf_scene_file_t showroom;
        wgf_actor_t car;
        wgf_mesh_t file;
        double start;
        write_file("models/tri.gltf",
                   "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
                   "\"nodes\":[{\"name\":\"body\",\"mesh\":0}],"
                   "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}],"
                   "\"buffers\":[{\"uri\":\"data:application/octet-stream;base64,"
                   "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA\",\"byteLength\":36}],"
                   "\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],"
                   "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","
                   "\"min\":[0,0,0],\"max\":[1,1,0]}]}");
        wgf_layer3d_create();
        showroom = load("scenes/showroom.scene", "wgf-scene 2\n"
                                                 "actor car\n"
                                                 "  model path=models/tri.gltf\n"
                                                 "  motion\n"
                                                 "end\n");
        expect(wgf_scene_file_spawn(showroom, layer) == 1, "a model of a file made");
        car = wgf_actor_find(layer, "car");
        file = wgf_model_get_mesh(car);
        start = wgf_time_get_seconds();
        while (wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - start < 30.0)
            wgf_core_priv_update();
        expect(wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_READY && wgf_actor_find(car, "body") != 0,
               "its file loaded, its node under it");
        expect(wgf_mesh_create("models/tri.gltf") == file && wgf_resource_release(file),
               "the file's mesh, by its path");
        expect(strstr(wgf_world_dump(), "model path=\"models/tri.gltf\"") != NULL &&
                   strstr(wgf_world_dump(), "car/body") == NULL,
               "dumped as its path, its file's nodes left to it");
        wgf_world_clear();
        wgf_resource_release(showroom);
    }

    /* blocks under a glTF file's model: one naming a node of the file is that node, its lines
       applied once the file has loaded (and its references found then); one that doesn't name one is a
       new actor under it; a dump writes the file's root and only what was added to its nodes,
       and loads again as the same tree; a file that fails doesn't create any of them */
    {
        static const char *const track_scene = "wgf-scene 2\n"
                                               "actor track\n"
                                               "  model path=models/track.gltf\n"
                                               "end\n"
                                               "actor track/road\n"
                                               "  model roughness=0.75 cast_shadows=false visible=false\n"
                                               "  motion damping=0.5\n"
                                               "  behavior name=Surface grip=1 next=@../gates/gate_0/gate\n"
                                               "end\n"
                                               "actor track/gates/gate_0/gate\n"
                                               "  lifetime seconds=100\n"
                                               "  behavior name=Gate road=@../../../road\n"
                                               "end\n"
                                               "actor track/sign\n"
                                               "  transform position=1,2,3\n"
                                               "  motion damping=0.25\n"
                                               "end\n"
                                               "actor track/nowhere/lamp\n"
                                               "end\n"
                                               "prefab kit\n"
                                               "  model path=models/track.gltf\n"
                                               "end\n"
                                               "prefab kit/road\n"
                                               "  lifetime seconds=50\n"
                                               "end\n";
        wgf_scene_file_t circuit, again, broken;
        wgf_actor_t track, road, gate_0, gate, sign, kit;
        wgf_mesh_t file;
        char *dump;
        double start;
        write_file("models/track.gltf",
                   "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0,1]}],"
                   "\"nodes\":[{\"name\":\"road\",\"mesh\":0},{\"name\":\"gates\",\"children\":[2]},"
                   "{\"name\":\"gate_0\",\"translation\":[5,0,0]}],"
                   "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}],"
                   "\"buffers\":[{\"uri\":\"data:application/octet-stream;base64,"
                   "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA\",\"byteLength\":36}],"
                   "\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],"
                   "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","
                   "\"min\":[0,0,0],\"max\":[1,1,0]}]}");
        circuit = load("scenes/circuit.scene", track_scene);
        expect(wgf_scene_file_spawn(circuit, layer) == 1, "a file's model made, its blocks waiting");
        track = wgf_actor_find(layer, "track");
        kit = wgf_prefab_spawn(wgf_scene_file_find_prefab(circuit, "kit"), layer);
        file = wgf_model_get_mesh(track);
        expect(wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_PENDING && wgf_actor_get_child_count(track) == 0,
               "nothing under it while its file loads");
        wgf_resource_release(circuit); /* what waits for the file retains it */
        start = wgf_time_get_seconds();
        while (wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - start < 30.0)
            wgf_core_priv_update();
        road = wgf_actor_find(track, "road");
        gate_0 = wgf_actor_find(track, "gates/gate_0");
        gate = wgf_actor_find(track, "gates/gate_0/gate");
        sign = wgf_actor_find(track, "sign");
        expect(road != 0 && wgf_actor_get_kind(road) == WGF_ACTOR_KIND_MODEL && wgf_model_get_mesh(road) != 0 &&
                   wgf_actor_has_component(road, WGF_COMPONENT_MOTION) && near(wgf_motion_get_damping(road), 0.5f),
               "the file's node, its kind and mesh the file's, the block's lines on it");
        expect(wgf_model_get_material(road, 0) != wgf_mesh_get_material(wgf_model_get_mesh(road), 0) &&
                   near(wgf_material_get_float(wgf_model_get_material(road, 0), "roughness"), 0.75f),
               "a node's roughness=: a copy of its file's material, with that number");
        expect(gate_0 != 0 && near(wgf_actor_get_position(gate_0).x, 5) && gate != 0 &&
                   wgf_actor_get_parent(gate) == gate_0 && wgf_actor_has_component(gate, WGF_COMPONENT_LIFETIME),
               "a node left where the file placed it, without a block of its own or its parent's (the file's "
               "nodes in between are blocks), and a new actor created under it");
        expect(wgf_actor_find(track, "nowhere") == 0 && wgf_actor_find(track, "nowhere/lamp") == 0,
               "a block missing in between that isn't a node of the file: what is under it isn't created");
        expect(sign != 0 && wgf_actor_get_parent(sign) == track && near(wgf_actor_get_position(sign).y, 2),
               "a block not naming a node: a new actor under the root");
        expect(wgf_behavior_get_param_actor(road, wgf_actor_find_behavior(road, "Surface"), "next") == gate &&
                   wgf_behavior_get_param_actor(gate, wgf_actor_find_behavior(gate, "Gate"), "road") == road,
               "references into and out of the file's tree found once it is made");
        expect(wgf_actor_has_component(wgf_actor_find(kit, "road"), WGF_COMPONENT_LIFETIME),
               "a prefab's the same");
        wgf_actor_destroy(kit, WGF_ACTOR_DESTROY_CHILDREN);
        circuit = load("scenes/circuit.scene", track_scene); /* let go of with the last wait */
        kit = wgf_prefab_spawn(wgf_scene_file_find_prefab(circuit, "kit"), layer);
        expect(wgf_actor_has_component(wgf_actor_find(kit, "road"), WGF_COMPONENT_LIFETIME),
               "its file READY, a spawn's blocks are made at once");
        wgf_actor_destroy(kit, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_resource_release(circuit);
        dump = copy_of(wgf_world_dump());
        if (getenv("WGF_TEST_SHOW")) printf("%s", dump);
        expect(dump != NULL && strstr(dump, "actor \"track\"\n    model path=\"models/track.gltf\"") != NULL &&
                   strstr(dump, "actor \"track/road\"\n    model roughness=0.75 metallic=1 cast_shadows=false "
                                "receive_shadows=true visible=false\n    transform") != NULL &&
                   strstr(dump, "actor \"track/gates\"\n    transform") != NULL &&
                   strstr(dump, "actor \"track/gates/gate_0/gate\"\n") != NULL &&
                   strstr(dump, "actor \"road\"") == NULL,
               "dumped as the file's root, its nodes as what was added to them, no kind of their own");
        expect(dump != NULL && strstr(dump, "actor \"track/sign\"") != NULL && strstr(dump, "actor \"sign\"") == NULL,
               "a new actor under the root dumped once, under it");
        wgf_actor_destroy(track, WGF_ACTOR_DESTROY_CHILDREN); /* a plain root: the world's clear leaves it */
        wgf_world_clear();
        again = load("scenes/circuit_again.scene", dump);
        free(dump);
        expect(wgf_scene_file_spawn(again, layer) == 1, "the dump loaded again");
        track = wgf_actor_find(layer, "track");
        file = wgf_model_get_mesh(track);
        start = wgf_time_get_seconds();
        while (wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - start < 30.0)
            wgf_core_priv_update();
        road = wgf_actor_find(track, "road");
        gate = wgf_actor_find(track, "gates/gate_0/gate");
        expect(road != 0 && wgf_actor_has_component(road, WGF_COMPONENT_MOTION) && gate != 0 &&
                   !wgf_model_is_shadow_casting(road) && wgf_model_is_shadow_receiving(road) &&
                   !wgf_actor_is_visible(road) && wgf_actor_is_visible(track) &&
                   wgf_actor_get_parent(gate) == wgf_actor_find(track, "gates/gate_0") &&
                   wgf_behavior_get_param_actor(road, wgf_actor_find_behavior(road, "Surface"), "next") == gate &&
                   wgf_actor_get_child_count(track) == 3,
               "the same tree");
        {   /* the file READY: a block under it made at once */
            const wgf_actor_t twin = wgf_prefab_spawn(wgf_scene_file_find_prefab(again, "kit"), layer);
            expect(twin == 0, "a dump doesn't have prefabs");
        }
        wgf_actor_destroy(track, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_world_clear();
        wgf_resource_release(again);

        broken = load("scenes/broken.scene", "wgf-scene 2\n"
                                             "actor wreck\n"
                                             "  model path=models/missing.gltf\n"
                                             "end\n"
                                             "actor wreck/road\n"
                                             "  motion\n"
                                             "end\n");
        expect(wgf_scene_file_spawn(broken, layer) == 1, "a model of a missing file made");
        track = wgf_actor_find(layer, "wreck");
        file = wgf_model_get_mesh(track);
        start = wgf_time_get_seconds();
        while (wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - start < 30.0)
            wgf_core_priv_update();
        expect(wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_FAILED && wgf_actor_get_child_count(track) == 0,
               "its file failed: nothing under it made (warned)");
        wgf_actor_destroy(track, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_resource_release(broken);
    }

    /* refusals */
    expect(refused("header", "wgf-scene 3\n"), "a version it doesn't know");
    expect(refused("old", "wgf-scene 1\nentity\nend\n"), "version 1's entities: refused, saying why");
    expect(refused("structured", "wgf-scene 2\nactor\n  behavior name=Car wheels[0].radius=0.3\nend\n") &&
               refused("dotted", "wgf-scene 2\nactor\n  behavior name=Car engine.torque=420\nend\n"),
           "a key reserved for structured values");
    expect(refused("kinds", "wgf-scene 2\nactor\n  shape2d circle=2\n  sprite\nend\n"), "an actor of two kinds");
    expect(refused("prefabkind", "wgf-scene 2\nprefab p\n  text\nend\nactor\n  from p\n  sprite\nend\n"),
           "a kind other than its prefab's");
    expect(refused("inner", "wgf-scene 2\nactor\n  prefab p\n  end\nend\n"), "a block inside another");
    expect(refused("orphan", "wgf-scene 2\nactor a/b\nend\n"), "a part whose parent's path isn't a block above");
    {
        /* what a scene file names, for the asset part: its lines' files, from the root, none required */
        static const char *const names = "wgf-scene 2\n"
                                         "actor a\n"
                                         "  sprite texture=\"textures/rock.png\"\n"
                                         "  voice sound=sounds/hit.wav\n"
                                         "  behavior name=Loader path=levels/two.scene\n"
                                         "end\n"
                                         "actor c\n"
                                         "  text string=\"fonts/not.ttf\" font=fonts/ui.ttf\n"
                                         "end\n"
                                         "actor b\n"
                                         "  model path=models/track.gltf\n"
                                         "  voice sound=music/theme.ogg streamed=true\n"
                                         "end\n";
        const wgf_core_priv_load_lister_fn list = wgf_core_priv_load_lister("scenes/level.SCENE");
        expect(list != NULL && wgf_core_priv_load_lister_is_rooted("scenes/level.scene"),
               "a scene file has a lister, its names from the root");
        listed[0] = '\0';
        if (list != NULL) list((const unsigned char *)names, (int)strlen(names), collect, NULL);
        expect(strcmp(listed, "textures/rock.png\nsounds/hit.wav\nfonts/ui.ttf\nmodels/track.gltf\n") == 0,
               "its textures, fonts, sounds, and models; not a text's string, a behavior's parameter, or a "
               "streamed sound");
        listed[0] = '\0';
        if (list != NULL) list((const unsigned char *)"wgf-scene 2\nactor\n  wings\nend\n", 30, collect, NULL);
        expect(listed[0] == '\0', "a file that doesn't parse doesn't name any, quietly");
    }
    expect(refused("no_layer", "wgf-scene 2\ncollider_layers rock=2\nactor\n  collider collision_layer=rok\nend\n") &&
               refused("late_layer",
                       "wgf-scene 2\nactor\n  collider collision_layer=rock\nend\ncollider_layers rock=2\n") &&
               refused("twice", "wgf-scene 2\ncollider_layers rock=2 rock=4\n") &&
               refused("digits", "wgf-scene 2\ncollider_layers 2rock=2\n") &&
               refused("inside", "wgf-scene 2\nactor\n  collider_layers rock=2\nend\n") &&
               refused("bar", "wgf-scene 2\ncollider_layers rock=2\nactor\n  collider collision_mask=rock|\nend\n"),
           "a collider layer the file doesn't name, or names below its use, twice, by a number, or inside a block");
    expect(refused("gap", "wgf-scene 2\nactor a\nend\nactor a/b/c\nend\n"),
           "nor a part with a block missing in between, away from a glTF file's model");
    expect(refused("paths", "wgf-scene 2\nactor a\nend\nactor a\nend\n"), "two blocks at one path");
    expect(refused("empty", ""), "no header");
    expect(refused("line", "wgf-scene 2\nwobble\n"), "an unknown line");
    expect(refused("component", "wgf-scene 2\nactor\n  physics mass=1\nend\n"), "an unknown component");
    expect(refused("key", "wgf-scene 2\nactor\n  motion speed=1\nend\n"), "an unknown key");
    expect(refused("shape", "wgf-scene 2\nactor\n  motion velocity=1,2\nend\n"), "a value of the wrong shape");
    expect(refused("number", "wgf-scene 2\nactor\n  lifetime seconds=soon\nend\n"), "a word for a number");
    expect(refused("mode", "wgf-scene 2\nactor\n  bounds mode=spin\nend\n"), "a mode that isn't one");
    expect(refused("color", "wgf-scene 2\nactor\n  shape2d color=#12\nend\n"), "a color that isn't one");
    expect(refused("quote", "wgf-scene 2\nactor\n  text string=\"open\nend\n"), "a quote left open");
    expect(refused("nested", "wgf-scene 2\nactor\nactor\nend\n"), "an actor left open before another");
    expect(refused("open", "wgf-scene 2\nactor\n  motion\n"), "one left without its end");
    expect(refused("stray", "wgf-scene 2\nend\n"), "an end of nothing");
    expect(refused("twice", "wgf-scene 2\nprefab a\nend\nprefab a\nend\n"), "a prefab twice");
    expect(refused("from", "wgf-scene 2\nactor\n  from nowhere\nend\n"), "from a prefab it hasn't");
    expect(refused("late", "wgf-scene 2\nprefab a\nend\nactor\n  motion\n  from a\nend\n"), "from, not first");
    expect(refused("outside", "wgf-scene 2\nmotion velocity=1,0,0\n"), "a component outside an actor");
    {
        static char long_line[5000];
        memcpy(long_line, "wgf-scene 2\n# ", 14);
        memset(long_line + 14, 'x', sizeof(long_line) - 16);
        long_line[sizeof(long_line) - 2] = '\n';
        expect(refused("long", long_line), "a line of more than 4096 bytes");
    }
    {
        const wgf_scene_file_t missing = wgf_scene_file_create("scenes/none.scene");
        double start = wgf_time_get_seconds();
        while (wgf_resource_get_status(missing) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - start < 30.0)
            wgf_core_priv_update();
        expect(wgf_resource_get_status(missing) == WGF_RESOURCE_STATUS_FAILED, "a missing file: FAILED");
        wgf_resource_release(missing);
    }
    expect(refused("comment",
                   "wgf-scene 2 # a comment\nactor # here too\n  motion velocity=1,0,0 # and here\nend\n") == false,
           "comments anywhere: not refused");

    wgf_world_clear();
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
    test_reload();
    test_other_files();
    wgf_gfx_priv_stop();
    wgf_core_priv_shutdown();
    return failures == 0 ? 0 : 1;
}
