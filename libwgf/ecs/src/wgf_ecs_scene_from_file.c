#include "wgf_scene.h"

#include <stdlib.h>
#include <string.h>

#include "wgf_actor.h"
#include "wgf_ecs_priv.h"
#include "wgf_ecs_scene_file_priv.h"
#include "wgf_layer2d.h"
#include "wgf_layer3d.h"
#include "wgf_log.h"
#include "wgf_resource.h"
#include "wgf_scene_file.h"
#include "wgf_core_resource_priv.h"
#include "wgf_ecs_create_priv.h"

/* Scenes made from files (wgf_scene.h, wgf_scene_create_from_file): each scene with its file,
 * built once the file is READY (at once, or on a later frame, a change to it waiting), and the
 * file released as the scene is destroyed. A file of its own: it passes the scene file its side,
 * which creates layers, and the scenes its own, so an application that instantiates scene files
 * without it doesn't link scenes or layers through them. */

typedef struct made_t {
    wgf_actor_t scene;
    wgf_scene_file_t file;
    bool built;
} made_t;

static made_t *made;
static int made_count, made_capacity;

/* ---- the scene file's side ------------------------------------------------------------ */

static wgf_actor_t create_layer(bool three)
{
    return three ? wgf_layer3d_create() : wgf_layer2d_create();
}

static void apply(wgf_actor_t actor, const char *key, bool truth, wgf_actor_t ref)
{
    if (strcmp(key, "camera") == 0) wgf_layer2d_set_camera(actor, ref);
    else if (strcmp(key, "opaque") == 0) wgf_scene_set_opaque(actor, truth);
    else if (strcmp(key, "pausing") == 0) wgf_scene_set_pausing(actor, truth);
    else if (strcmp(key, "wait_loads") == 0) wgf_scene_set_wait_loads(actor, truth);
}

static const wgf_ecs_priv_scene_file_scene_t side = {create_layer, apply, wgf_scene_add_layer,
                                                     wgf_ecs_priv_scene_of_layer, wgf_ecs_priv_scene_order};

/* ---- the scenes' side ----------------------------------------------------------------- */

/* A scene whose file has loaded built, or left without layers where its file FAILED (its bad
 * lines logged as it loaded) or doesn't describe a scene. */
static void build(made_t *m)
{
    const wgf_resource_status_t status = wgf_resource_get_status(m->file);
    if (status == WGF_RESOURCE_STATUS_PENDING) return;
    m->built = true;
    if (status == WGF_RESOURCE_STATUS_READY) {
        wgf_ecs_priv_scene_file_build(m->file, m->scene);
    } else {
        wgf_log_error("wgf_scene_create_from_file: %s didn't load: its scene doesn't have layers",
                      wgf_resource_get_path(m->file));
    }
    wgf_ecs_priv_scene_set_building(m->scene, false);
}

static void update(void)
{
    int i = 0;
    while (i < made_count) {
        if (!wgf_handle_is_alive(made[i].scene)) { /* its scene destroyed: its file let go of */
            wgf_core_priv_resource_release(made[i].file);
            made[i] = made[--made_count];
            continue;
        }
        if (!made[i].built) build(&made[i]);
        i++;
    }
}

static void stop(void)
{
    free(made);
    made = NULL;
    made_count = made_capacity = 0;
}

static const wgf_ecs_priv_scene_from_file_t from_file = {update, stop};

/* ---- the calls ------------------------------------------------------------------------ */

wgf_actor_t wgf_scene_create_from_file(const char *path)
{
    wgf_scene_file_t file;
    wgf_actor_t scene;
    if (path == NULL || path[0] == '\0') return 0;
    if (made_count == made_capacity) {
        const int capacity = made_capacity > 0 ? made_capacity * 2 : 8;
        made_t *grown = (made_t *)realloc(made, sizeof(made_t) * (size_t)capacity);
        if (grown == NULL) {
            wgf_log_error("wgf_scene_create_from_file: out of memory");
            return 0;
        }
        made = grown;
        made_capacity = capacity;
    }
    file = wgf_ecs_priv_scene_file_create(path);
    if (file == 0) return 0;
    scene = wgf_scene_create();
    if (scene == 0) {
        wgf_core_priv_resource_release(file);
        return 0;
    }
    wgf_ecs_priv_scene_file_set_scene(&side);
    wgf_ecs_priv_scene_set_from_file(&from_file);
    wgf_ecs_priv_scene_set_building(scene, true);
    made[made_count].scene = scene;
    made[made_count].file = file;
    made[made_count].built = false;
    build(&made[made_count++]); /* at once, where its file has already loaded */
    return scene;
}

wgf_scene_file_t wgf_scene_get_file(wgf_actor_t scene)
{
    int i;
    for (i = 0; i < made_count; i++) {
        if (made[i].scene == scene && wgf_handle_is_alive(scene)) return made[i].file;
    }
    return 0;
}
