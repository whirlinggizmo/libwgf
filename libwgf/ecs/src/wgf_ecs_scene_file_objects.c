/* A placed Tiled map's objects spawned as a scene file's prefabs by their class
 * (wgf_scene_file_spawn_objects). Through the map's public calls (wgf_tilemap.h,
 * wgf_tilemap_layer.h); in a file of its own, so an application that doesn't spawn a map's
 * objects doesn't link a map through the scene file, and one that only makes a grid from a
 * map's layer (wgf_ecs_tilemap.c) doesn't link the scene file. */
#include "wgf_scene_file.h"

#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "wgf_behavior.h"
#include "wgf_log.h"
#include "wgf_resource.h"
#include "wgf_tilemap.h"
#include "wgf_tilemap_layer.h"

/* The object's properties set on each behavior of `actor`'s, as text. */
static void set_params(wgf_tilemap_t map, int layer, int object, wgf_actor_t actor)
{
    const int behaviors = wgf_actor_get_behavior_count(actor);
    const int properties = wgf_tilemap_get_property_count(map, layer, object);
    int b, p;
    for (b = 0; b < behaviors; b++) {
        const int id = wgf_actor_get_behavior(actor, b);
        for (p = 0; p < properties; p++) {
            const char *name = wgf_tilemap_get_property_name(map, layer, object, p);
            if (!wgf_behavior_set_param(actor, id, name, wgf_tilemap_get_property(map, layer, object, name))) {
                wgf_log_warn("wgf_scene_file_spawn_objects: object %d's property %s isn't a parameter its behavior %s "
                             "can accept (a key of 1 to 63 bytes, text under 256, 32 at most)",
                             wgf_tilemap_get_object_id(map, layer, object), name,
                             wgf_actor_get_behavior_name(actor, id));
            }
        }
    }
}

int wgf_scene_file_spawn_objects(wgf_scene_file_t scene_file, wgf_actor_t layer)
{
    const wgf_tilemap_t map = wgf_tilemap_layer_get_map(layer);
    const int index = wgf_tilemap_layer_get_layer_index(layer);
    int object, spawned = 0;
    if (map == 0 || wgf_tilemap_get_layer_kind(map, index) != WGF_TILEMAP_LAYER_KIND_OBJECTS ||
        wgf_resource_get_status(scene_file) != WGF_RESOURCE_STATUS_READY) {
        return 0;
    }
    for (object = 0; object < wgf_tilemap_get_object_count(map, index); object++) {
        const char *class_name = wgf_tilemap_get_object_class(map, index, object);
        wgf_prefab_t prefab;
        wgf_actor_t actor, drawn;
        wgf_vec2_t middle;
        if (class_name[0] == '\0' || !wgf_scene_file_has_prefab(scene_file, class_name)) continue;
        prefab = wgf_scene_file_find_prefab(scene_file, class_name);
        middle = wgf_tilemap_get_object_middle(map, index, object);
        actor = wgf_prefab_spawn_at(prefab, layer, middle.x, middle.y, 0.0f,
                                    wgf_tilemap_get_object_rotation(map, index, object));
        if (actor == 0) continue;
        drawn = wgf_tilemap_layer_get_object_actor(layer, object);
        if (drawn != 0) wgf_actor_destroy(drawn, WGF_ACTOR_DESTROY_CHILDREN); /* the prefab in its place */
        if (wgf_tilemap_get_object_name(map, index, object)[0] != '\0') {
            wgf_actor_set_name(actor, wgf_tilemap_get_object_name(map, index, object));
        }
        if (!wgf_tilemap_is_object_visible(map, index, object)) wgf_actor_set_visible(actor, false);
        set_params(map, index, object, actor);
        spawned++;
    }
    return spawned;
}
