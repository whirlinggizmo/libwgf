#include <stdio.h>
#include <string.h>

#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_priv.h"
#include "wgf_fs.h"
#include "wgf_layer2d.h"
#include "wgf_layer3d.h"
#include "wgf_log.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_resource.h"
#include "wgf_scene.h"
#include "wgf_scene_file.h"
#include "wgf_sprite.h"
#include "wgf_stage.h"
#include "wgf_texture.h"
#include "wgf_time.h"

/* Resources owned by an actor, headless: a level's scene set as the owner, never a release, and
 * its texture freed as the scene is destroyed; one another scene's sprite uses surviving until
 * that sprite goes; a release by hand not released again; a path created twice two references;
 * what libwgf creates for itself (a mesh's material, a scene file's sprite's texture) never the
 * owner's; the stage setting the scene on top as the owner at each change; and the refusals. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static bool alive(wgf_handle_t resource)
{
    return wgf_handle_is_alive(resource);
}

static void frame(void)
{
    wgf_core_priv_update();
    wgf_core_priv_part_update(1.0f / 60.0f);
}

static void write_file(const char *path, const char *text)
{
    const wgf_fs_task_t task = wgf_fs_write_text(path, text);
    int i;
    for (i = 0; i < 1000 && wgf_fs_task_get_status(task) == WGF_FS_TASK_STATUS_PENDING; i++) wgf_core_priv_update();
    wgf_fs_task_destroy(task);
}

int main(void)
{
    wgf_actor_t level, other, other_layer, user, model, layer3d;
    wgf_texture_t own, shared, early, twice_a, twice_b, mine;
    wgf_mesh_t cube;
    wgf_material_t cube_material;
    wgf_scene_file_t file;

    wgf_core_priv_init();
    wgf_log_set_level(WGF_LOG_LEVEL_ERROR);
    expect(wgf_gfx_priv_start(), "gfx");

    /* without an owner: the caller's, as before */
    expect(wgf_resource_get_owner() == 0, "no owner to start");
    mine = wgf_texture_create_blank(4, 4);
    expect(alive(mine) && wgf_resource_release(mine) && !alive(mine), "without an owner: created, released, freed");

    other = wgf_scene_create();
    other_layer = wgf_layer2d_create();
    wgf_scene_add_layer(other, other_layer);
    layer3d = wgf_layer3d_create();
    level = wgf_scene_create();
    expect(wgf_resource_set_owner(level) && wgf_resource_get_owner() == level, "a level's scene the owner");

    own = wgf_texture_create_blank(4, 4);    /* the level's alone */
    shared = wgf_texture_create_blank(4, 4); /* another scene's sprite uses it too */
    early = wgf_texture_create_blank(4, 4);  /* released by hand */
    twice_a = wgf_texture_create("owner/none.png");
    twice_b = wgf_texture_create("owner/none.png");
    cube = wgf_mesh_create_cube(1, 1, 1); /* its material is libwgf's own create */
    cube_material = wgf_mesh_get_material(cube, 0);
    user = wgf_sprite_create(shared);
    wgf_actor_set_parent(user, other_layer);
    model = wgf_model_create(cube);
    wgf_actor_set_parent(model, layer3d);
    expect(twice_a != 0 && twice_a == twice_b, "the same path twice: one resource");
    expect(wgf_resource_release(early) && !alive(early), "released by hand: freed at once");
    expect(wgf_resource_release(twice_a) && alive(twice_b), "one of two references released by hand: still there");

    /* a scene file's actors: its sprite's texture is the sprite's, not the owner's */
    write_file("owner/one.scene", "wgf-scene 2\nactor crate\n  sprite texture=\"owner/crate.png\"\nend\n");
    file = wgf_scene_file_create("owner/one.scene");
    {
        const double start = wgf_time_get_seconds();
        while (wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - start < 30.0)
            frame();
    }
    expect(wgf_scene_file_instantiate(file, other_layer) == 1, "a scene file instantiated under the owner");

    expect(wgf_resource_set_owner(0) && wgf_resource_get_owner() == 0, "no owner again");
    wgf_actor_destroy(level, WGF_ACTOR_DESTROY_CHILDREN);
    frame();
    expect(!alive(own), "the level destroyed: its texture freed, without a release");
    expect(alive(shared), "one another scene's sprite uses: still there");
    expect(!alive(twice_b), "the path's other reference released with the level");
    expect(!alive(file), "its scene file released with it");
    expect(alive(wgf_sprite_get_texture(wgf_layer2d_find(other_layer, "crate"))),
           "the scene file's sprite's texture: the sprite's, still there");
    expect(alive(cube) && alive(cube_material), "a mesh a model uses, and the mesh's own material: still there");
    wgf_actor_destroy(user, WGF_ACTOR_DESTROY_CHILDREN);
    expect(!alive(shared), "its last user gone: freed, released once by each");
    wgf_actor_destroy(model, WGF_ACTOR_DESTROY_CHILDREN);
    expect(!alive(cube) && !alive(cube_material), "the model gone: its mesh and the mesh's material freed");

    /* an owner destroyed while set: none; a dead handle refused */
    level = wgf_scene_create();
    wgf_resource_set_owner(level);
    wgf_actor_destroy(level, WGF_ACTOR_DESTROY_CHILDREN);
    expect(wgf_resource_get_owner() == 0 && !wgf_resource_set_owner(level), "destroyed: no owner; a dead one refused");
    mine = wgf_texture_create_blank(4, 4);
    expect(alive(mine) && wgf_resource_release(mine) && !alive(mine), "then the caller's again");

    /* the stage: the scene on top the owner at each change */
    level = wgf_scene_create();
    expect(wgf_stage_push_scene(other) && wgf_resource_get_owner() == other, "pushed: the owner");
    expect(wgf_stage_push_scene(level) && wgf_resource_get_owner() == level, "another pushed: it is");
    own = wgf_texture_create_blank(4, 4);
    expect(wgf_stage_pop_scene() && wgf_resource_get_owner() == other, "popped: the one under it again");
    expect(alive(own), "a popped scene is retained, with what it owns");
    wgf_actor_destroy(level, WGF_ACTOR_DESTROY_CHILDREN);
    expect(!alive(own), "destroyed: freed");

    {
        const wgf_fs_task_t remove = wgf_fs_rmdir("owner");
        int i;
        for (i = 0; i < 1000 && wgf_fs_task_get_status(remove) == WGF_FS_TASK_STATUS_PENDING; i++)
            wgf_core_priv_update();
        wgf_fs_task_destroy(remove);
    }
    wgf_gfx_priv_stop();
    wgf_core_priv_shutdown();
    return failures == 0 ? 0 : 1;
}
