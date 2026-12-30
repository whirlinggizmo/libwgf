#include <math.h>
#include <stdio.h>
#include <string.h>

#include "layer/wgf_gfx_model_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_asset.h"
#include "wgf_behavior.h"
#include "wgf_camera2d.h"
#include "wgf_clip2d.h"
#include "wgf_camera3d.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_gfx_enable_priv.h"
#include "wgf_environment.h"
#include "wgf_fs.h"
#include "wgf_layer2d.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_log.h"
#include "wgf_model.h"
#include "wgf_resource.h"
#include "wgf_scene.h"
#include "wgf_scene_file.h"
#include "wgf_stage.h"
#include "wgf_time.h"
#include "wgf_world.h"

/* Scenes made from files, headless: a file with the scene's own block, a 3D layer with its
 * camera and a light, and a 2D layer with its camera made a scene by one call and pushed, the
 * change waiting for the file; every key of the new kinds read back; the dump's lines; cameras
 * and lights in a file without layers, spawned under a layer made in code; the file saved
 * and loaded again in place (a setting, a layer new, a layer gone, their order, a camera new);
 * the scene destroyed, its layers and its file with it; and the refusals. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static int near(float a, float b)
{
    return fabsf(a - b) < 1e-3f;
}

static void write_file(const char *path, const char *text)
{
    const wgf_fs_task_t task = wgf_fs_write_text(path, text);
    int i;
    for (i = 0; i < 1000 && wgf_fs_task_get_status(task) == WGF_FS_TASK_STATUS_PENDING; i++) wgf_core_priv_update();
    wgf_fs_task_destroy(task);
}

/* A frame: the loads moved on, then the parts (the scenes' among them). */
static void frame(void)
{
    wgf_core_priv_update();
    wgf_core_priv_part_update(1.0f / 60.0f);
    wgf_core_priv_part_tick_begin();
    wgf_core_priv_part_tick(1.0f / 60.0f);
}

static void wait_for(wgf_handle_t resource)
{
    const double start = wgf_time_get_seconds();
    while (wgf_resource_get_status(resource) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - start < 30.0) {
        frame();
    }
    frame();
}

/* A file that the parser refuses: FAILED. */
static void refused(const char *text, const char *what)
{
    wgf_scene_file_t file;
    write_file("from_file/bad.scene", text);
    file = wgf_scene_file_create("from_file/bad.scene");
    wait_for(file);
    expect(wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_FAILED, what);
    wgf_resource_release(file);
    frame();
}

static const char pause_text[] =
    "wgf-scene 2\n"
    "actor pause\n"
    "  scene opaque=false pausing=false wait_loads=true\n"
    "  behavior name=Menu title=paused\n"
    "end\n"
    "actor world\n"
    "  layer3d camera=@eye ambient=#102030 ambient_intensity=0.5 tonemap=aces exposure=1 culling=false\n"
    "  layer3d environment=\"from_file/sky.hdr\" environment_intensity=2 environment_rotation=0.5\n"
    "  layer3d background=\"from_file/sky.hdr\" background_blur=0.25\n"
    "end\n"
    "actor world/eye\n"
    "  camera3d fov=1 clip=0.5,200 orthographic=true ortho_height=4\n"
    "  transform position=0,2,5\n"
    "  behavior name=Orbit\n"
    "end\n"
    "actor world/lamp\n"
    "  light type=spot color=#ff8000 intensity=2 range=10 cone=0.25,0.5 specular=0.25 priority=-2 shadows=true"
    " shadow_distance=20"
    " shadow_map_size=1024 shadow_strength=0.5 shadow_filter=hard shadow_color=#000080 shadow_bias=2,3\n"
    "  behavior name=Flicker\n"
    "end\n"
    "actor hud\n"
    "  layer2d camera=@cam\n"
    "end\n"
    "actor hud/cam\n"
    "  camera2d zoom=2\n"
    "  behavior name=Shake\n"
    "end\n"
    "actor hud/label\n"
    "  text string=\"paused\"\n"
    "end\n"
    "actor hud/panel\n"
    "  clip2d size=120,40\n"
    "  behavior name=Shake\n"
    "end\n";

/* saved again: the scene opaque, the lamp a point light, a layer new between the two, the hud's
 * camera another, new, and the world's eye gone */
static const char pause_again[] =
    "wgf-scene 2\n"
    "actor pause\n"
    "  scene opaque=true pausing=false\n"
    "  behavior name=Menu title=paused\n"
    "end\n"
    "actor world\n"
    "  layer3d ambient=#102030 ambient_intensity=0.75\n"
    "end\n"
    "actor world/lamp\n"
    "  light type=point intensity=3\n"
    "end\n"
    "actor middle\n"
    "  layer2d\n"
    "end\n"
    "actor hud\n"
    "  layer2d camera=@wide\n"
    "end\n"
    "actor hud/wide\n"
    "  camera2d zoom=0.5\n"
    "end\n"
    "actor hud/label\n"
    "  text string=\"paused\"\n"
    "end\n";

static const char content_text[] =
    "wgf-scene 2\n"
    "actor sun\n"
    "  light type=directional intensity=3 shadows=true\n"
    "end\n"
    "actor bulb\n"
    "  light type=point range=6 visible=false\n"
    "end\n"
    "actor plain\n"
    "  light\n"
    "end\n"
    "actor view\n"
    "  camera3d fov=0.8\n"
    "end\n";

int main(void)
{
    wgf_actor_t scene, world, hud, eye, lamp, cam, second, base, layer;
    wgf_scene_file_t file, content;
    int i;

    wgf_core_priv_init();
    wgf_gfx_priv_enable_environments();
    wgf_gfx_priv_enable_clips();
    wgf_log_set_level(WGF_LOG_LEVEL_ERROR);
    expect(wgf_gfx_priv_start(), "gfx");
    wgf_scene_file_enable_reload();
    write_file("from_file/pause.scene", pause_text);
    write_file("from_file/content.scene", content_text);

    { /* a prefab whose file isn't there, on a 3D layer without glTF: a cube that is drawn */
        const wgf_actor_t deep = wgf_layer3d_create();
        wgf_scene_file_t lost;
        wgf_actor_t cube;
        write_file("from_file/lost.scene", "wgf-scene 2\nactor lamp\n  from \"from_file/none.scene\" lamp\nend\n");
        lost = wgf_scene_file_create("from_file/lost.scene");
        wait_for(lost);
        expect(!wgf_gfx_priv_model_has_file() && wgf_scene_file_spawn(lost, deep) == 1, "without glTF, spawned");
        cube = wgf_actor_find(deep, "lamp");
        expect(wgf_resource_get_status(wgf_model_get_mesh(cube)) == WGF_RESOURCE_STATUS_READY &&
                   wgf_model_get_tint(cube) == WGF_COLOR_MAGENTA,
               "a missing prefab's placeholder: a magenta cube");
        wgf_actor_destroy(deep, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_resource_release(lost);
    }
    { /* before shadows are enabled: a light's shadows=true skipped, the light made with its other keys */
        const wgf_scene_file_t early = wgf_scene_file_create("from_file/content.scene");
        const wgf_actor_t early_layer = wgf_layer3d_create();
        wait_for(early);
        expect(wgf_scene_file_spawn(early, early_layer) == 4,
               "made without the shadows");
        expect(wgf_light_get_type(wgf_layer3d_find_actor(early_layer, "sun")) == WGF_LIGHT_TYPE_DIRECTIONAL &&
                   near(wgf_light_get_intensity(wgf_layer3d_find_actor(early_layer, "sun")), 3) &&
                   !wgf_light_is_shadow_casting(wgf_layer3d_find_actor(early_layer, "sun")),
               "shadows not enabled: the light lights, and doesn't cast");
        wgf_actor_destroy(early_layer, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_resource_release(early);
    }
    wgf_gfx_priv_enable_shadows();

    base = wgf_scene_create();
    expect(wgf_stage_push_scene(base), "a scene built in code, on the stage");
    expect(wgf_scene_get_file(base) == 0 && wgf_scene_get_file(0) == 0, "not from a file: no file");
    expect(wgf_scene_create_from_file(NULL) == 0 && wgf_scene_create_from_file("") == 0, "no path: refused");

    /* one call, and pushed at once: the change waits for the file */
    scene = wgf_scene_create_from_file("from_file/pause.scene");
    file = wgf_scene_get_file(scene);
    expect(scene != 0 && file != 0 && wgf_scene_get_layer_count(scene) == 0, "made at once, its file loading");
    expect(wgf_stage_push_scene(scene) && wgf_stage_is_changing() && wgf_stage_get_top_scene() == base,
           "pushed: the change waits for its file");
    wait_for(file);
    for (i = 0; i < 4; i++) frame();
    expect(wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_READY && !wgf_stage_is_changing() &&
               wgf_stage_get_top_scene() == scene,
           "its file READY: built, and the change made");
    expect(wgf_scene_get_layer_count(scene) == 2, "its layers, two");
    world = wgf_scene_get_layer(scene, 0);
    hud = wgf_scene_get_layer(scene, 1);
    expect(wgf_actor_get_kind(world) == WGF_ACTOR_KIND_LAYER3D && wgf_actor_get_kind(hud) == WGF_ACTOR_KIND_LAYER2D &&
               strcmp(wgf_actor_get_name(world), "world") == 0 && wgf_actor_get_parent(world) == 0,
           "in file order, each a root, named for its block");
    expect(!wgf_scene_is_opaque(scene) && !wgf_scene_is_pausing(scene) && wgf_scene_is_wait_loads(scene) &&
               strcmp(wgf_actor_get_name(scene), "pause") == 0,
           "the scene's own settings and name");
    expect(wgf_actor_get_behavior_count(scene) == 1 &&
               strcmp(wgf_behavior_get_param(scene, wgf_actor_find_behavior(scene, "Menu"), "title"), "paused") == 0,
           "its block's behavior on it");
    expect(wgf_actor_is_enabled(world) && wgf_actor_is_enabled(base) && !wgf_actor_is_paused(base),
           "on top, not pausing: the one under it runs on");

    eye = wgf_layer3d_find_actor(world, "eye");
    lamp = wgf_layer3d_find_actor(world, "lamp");
    cam = wgf_layer2d_find_actor(hud, "cam");
    expect(eye != 0 && wgf_actor_get_kind(eye) == WGF_ACTOR_KIND_CAMERA3D && wgf_layer3d_get_camera(world) == eye,
           "the 3D layer's camera, a block under it");
    expect(near(wgf_camera3d_get_fov(eye), 1) && near(wgf_camera3d_get_clip(eye).x, 0.5f) &&
               near(wgf_camera3d_get_clip(eye).y, 200) && wgf_camera3d_is_orthographic(eye) &&
               near(wgf_camera3d_get_ortho_height(eye), 4) && near(wgf_actor_get_position(eye).z, 5),
           "a 3D camera's keys");
    expect(wgf_layer3d_get_ambient_color(world) == 0x102030FFu &&
               near(wgf_layer3d_get_ambient_intensity(world), 0.5f) &&
               wgf_layer3d_get_tonemap(world) == WGF_LAYER3D_TONEMAP_ACES && near(wgf_layer3d_get_exposure(world), 1) &&
               !wgf_layer3d_is_culling(world),
           "a 3D layer's keys");
    {
        /* the environment part linked, as an application that creates one links it: a file that
           doesn't load is still the layer's, FAILED */
        const wgf_environment_t sky = wgf_environment_create("from_file/sky.hdr");
        expect(sky != 0 && wgf_layer3d_get_environment(world) == sky && wgf_layer3d_get_background(world) == sky &&
                   near(wgf_layer3d_get_environment_intensity(world), 2) &&
                   near(wgf_layer3d_get_environment_rotation(world), 0.5f) &&
                   near(wgf_layer3d_get_background_blur(world), 0.25f),
               "a 3D layer's environment and background, with their settings");
        wgf_resource_release(sky);
    }
    expect(wgf_actor_get_kind(lamp) == WGF_ACTOR_KIND_LIGHT && wgf_light_get_type(lamp) == WGF_LIGHT_TYPE_SPOT &&
               wgf_light_get_color(lamp) == 0xFF8000FFu && near(wgf_light_get_intensity(lamp), 2) &&
               near(wgf_light_get_range(lamp), 10) && near(wgf_light_get_spot_cone(lamp).x, 0.25f) &&
               near(wgf_light_get_spot_cone(lamp).y, 0.5f) && near(wgf_light_get_specular(lamp), 0.25f) &&
               wgf_light_get_priority(lamp) == -2,
           "a light's keys");
    expect(wgf_light_is_shadow_casting(lamp) && near(wgf_light_get_shadow_distance(lamp), 20) &&
               wgf_light_get_shadow_map_size(lamp) == 1024 && near(wgf_light_get_shadow_strength(lamp), 0.5f) &&
               wgf_light_get_shadow_filter(lamp) == WGF_LIGHT_SHADOW_FILTER_HARD &&
               wgf_light_get_shadow_color(lamp) == 0x000080FFu && near(wgf_light_get_shadow_bias(lamp).x, 2) &&
               near(wgf_light_get_shadow_bias(lamp).y, 3),
           "its shadow's keys");
    expect(cam != 0 && wgf_layer2d_get_camera(hud) == cam && near(wgf_camera2d_get_zoom(cam), 2),
           "the 2D layer's camera, and its zoom");
    expect(wgf_actor_get_kind(wgf_layer2d_find_actor(hud, "panel")) == WGF_ACTOR_KIND_CLIP2D &&
               near(wgf_clip2d_get_size(wgf_layer2d_find_actor(hud, "panel")).x, 120) &&
               near(wgf_clip2d_get_size(wgf_layer2d_find_actor(hud, "panel")).y, 40),
           "a clip, and its size");
    {
        const char *dumped = wgf_world_dump();
        expect(strstr(dumped, "camera3d fov=1 clip=0.5,200 orthographic=true ortho_height=4") != NULL &&
                   strstr(dumped, "camera2d zoom=2") != NULL && strstr(dumped, "clip2d size=120,40") != NULL &&
                   strstr(dumped, "light type=spot color=#FF8000FF intensity=2 range=10 cone=0.25,0.5 specular=0.25 "
                                  "priority=-2 shadows=true "
                                  "shadow_distance=20 shadow_map_size=1024 shadow_strength=0.5 shadow_filter=hard "
                                  "shadow_color=#000080FF shadow_bias=2,3") != NULL,
               "cameras, a clip, and a light dumped as written");
    }

    /* a second scene of the same file: its own layers */
    second = wgf_scene_create_from_file("from_file/pause.scene");
    expect(second != 0 && second != scene && wgf_scene_get_file(second) == file &&
               wgf_scene_get_layer_count(second) == 2 && wgf_scene_get_layer(second, 0) != world,
           "the same path again: another scene of the one file, built at once");

    /* cameras and lights in a file without layers, under a layer made in code */
    content = wgf_scene_file_create("from_file/content.scene");
    wait_for(content);
    layer = wgf_layer3d_create();
    expect(wgf_scene_file_spawn(content, layer) == 4, "a file without layers spawned, as before");
    expect(wgf_light_get_type(wgf_layer3d_find_actor(layer, "sun")) == WGF_LIGHT_TYPE_DIRECTIONAL &&
               wgf_light_is_shadow_casting(wgf_layer3d_find_actor(layer, "sun")) &&
               wgf_light_get_type(wgf_layer3d_find_actor(layer, "bulb")) == WGF_LIGHT_TYPE_POINT &&
               !wgf_actor_is_visible(wgf_layer3d_find_actor(layer, "bulb")) &&
               wgf_actor_get_kind(wgf_layer3d_find_actor(layer, "plain")) == WGF_ACTOR_KIND_LIGHT &&
               wgf_light_get_type(wgf_layer3d_find_actor(layer, "plain")) == WGF_LIGHT_TYPE_DIRECTIONAL,
           "lights of each type, one hidden; directional without a type");
    expect(near(wgf_camera3d_get_fov(wgf_layer3d_find_actor(layer, "view")), 0.8f), "a camera there");
    expect(wgf_scene_file_spawn(file, layer) == 0, "a file that describes a scene: not spawned");
    {
        const wgf_actor_t empty = wgf_scene_create_from_file("from_file/content.scene");
        expect(empty != 0 && wgf_scene_get_layer_count(empty) == 0, "a file without layers: a scene without any");
        wgf_actor_destroy(empty, WGF_ACTOR_DESTROY_CHILDREN);
    }

    /* saved, and loaded again in place */
    write_file("from_file/pause.scene", pause_again);
    expect(wgf_asset_reload("from_file/pause.scene") == 1, "the file loads again");
    {
        const double start = wgf_time_get_seconds();
        while (wgf_core_priv_resource_is_reloading(file) && wgf_time_get_seconds() - start < 30.0) frame();
        frame();
    }
    expect(wgf_scene_is_opaque(scene) && wgf_scene_is_opaque(second), "the scene's setting changed, on each");
    expect(wgf_scene_get_layer_count(scene) == 3 && wgf_scene_get_layer(scene, 0) == world &&
               strcmp(wgf_actor_get_name(wgf_scene_get_layer(scene, 1)), "middle") == 0 &&
               wgf_scene_get_layer(scene, 2) == hud && wgf_scene_get_layer_count(second) == 3 &&
               strcmp(wgf_actor_get_name(wgf_scene_get_layer(second, 1)), "middle") == 0,
           "a layer new to the file, in the file's order, on each");
    expect(!wgf_handle_is_alive(eye) && wgf_layer3d_get_camera(world) == 0 &&
               near(wgf_layer3d_get_ambient_intensity(world), 0.75f),
           "a camera gone, the layer left without one; a layer's setting changed");
    expect(!wgf_handle_is_alive(lamp) &&
           wgf_light_get_type(wgf_layer3d_find_actor(world, "lamp")) == WGF_LIGHT_TYPE_POINT &&
               near(wgf_light_get_intensity(wgf_layer3d_find_actor(world, "lamp")), 3),
           "a light of another type made again");
    expect(!wgf_handle_is_alive(cam) && wgf_layer2d_get_camera(hud) == wgf_layer2d_find_actor(hud, "wide") &&
               near(wgf_camera2d_get_zoom(wgf_layer2d_get_camera(hud)), 0.5f),
           "a camera new to the file, its layer's");

    /* destroyed: its layers and its file's reference with it */
    {
        const wgf_actor_t other = wgf_scene_get_layer(second, 0);
        wgf_actor_destroy(second, WGF_ACTOR_DESTROY_CHILDREN);
        frame();
        expect(!wgf_handle_is_alive(other) && wgf_handle_is_alive(world) && wgf_scene_get_file(second) == 0 &&
                   wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_READY,
               "a scene destroyed: its layers with it, the other scene's left");
        wgf_actor_destroy(scene, WGF_ACTOR_DESTROY_CHILDREN);
        frame();
        expect(!wgf_handle_is_alive(world) && !wgf_handle_is_alive(hud) &&
                   wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_NONE,
               "the last: its file let go of");
    }

    /* the refusals */
    refused("wgf-scene 2\nprefab p\n  layer2d\nend\n", "a layer in a prefab: refused");
    refused("wgf-scene 2\nactor a\n  layer2d\nend\nactor a/b\n  layer2d\nend\n", "a layer inside another: refused");
    refused("wgf-scene 2\nactor s\n  scene\nend\nactor s/b\nend\n", "an actor under the scene's block: refused");
    refused("wgf-scene 2\nactor s\n  scene\nend\nactor t\n  scene\nend\n", "a second scene line's block: refused");
    refused("wgf-scene 2\nactor a\n  layer2d\nend\nactor b\n  sprite\nend\n",
            "a top actor that isn't a layer, in a file with one: refused");
    refused("wgf-scene 2\nactor a\n  layer2d\n  scene\nend\n", "a layer and a scene line in one block: refused");
    refused("wgf-scene 2\nactor a\n  layer2d camera=cam\nend\n", "a camera that isn't a reference: refused");
    refused("wgf-scene 2\nactor a\n  light type=sun\nend\n", "a light type that isn't one: refused");
    refused("wgf-scene 2\nactor a\n  layer3d tonemap=filmic\nend\n", "a tone mapping that isn't one: refused");

    wgf_resource_release(content);
    {
        const wgf_fs_task_t remove = wgf_fs_rmdir("from_file");
        for (i = 0; i < 1000 && wgf_fs_task_get_status(remove) == WGF_FS_TASK_STATUS_PENDING; i++)
            wgf_core_priv_update();
        wgf_fs_task_destroy(remove);
    }
    wgf_gfx_priv_stop();
    wgf_core_priv_shutdown();
    return failures == 0 ? 0 : 1;
}
