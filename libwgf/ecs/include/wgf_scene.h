#ifndef WGF_SCENE_H
#define WGF_SCENE_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_asset.h"
#include "wgf_component.h"
#include "wgf_scene_file.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A scene: one part of a game that is shown and run as a whole, such as a title, play, a pause
 * menu, or game over. The stage (wgf_stage.h) holds a stack of them and changes between them.
 *
 * A scene is an actor, and your game's behaviors for it go on it. Its layers, 2D and 3D
 * (wgf_layer2d.h, wgf_layer3d.h), are added to it in the order they draw. Layers are always
 * roots: they belong to the scene without being its children. Every other actor of the scene
 * hangs under its layers.
 *
 * A scene is built in code, by these calls, or made from a scene file that describes it
 * (wgf_scene_create_from_file): its layers, their cameras and lights, their actors, and its own
 * settings. A scene file without layers is content for a scene built in code, instantiated under
 * its layers (wgf_scene_file.h).
 *
 * Where a scene is on the stage's stack decides whether it runs and is drawn (wgf_stage.h):
 * - A scene off the stack is switched off and paused, with its layers (wgf_actor_set_enabled:
 *   not drawn, and nothing under them moving). It is retained for your game to push again or
 *   destroy.
 * - A scene under one that pauses (the default) is paused, with its layers
 *   (wgf_actor_set_paused: drawn, but stopped). One under a scene that doesn't pause runs on.
 * - A scene under an opaque one (the default) isn't drawn.
 *
 * A scene hears the stage's changes as world events (wgf_world.h): SCENE_ENTER as it comes to the
 * top, SCENE_EXIT as it leaves it. A binding's behaviors on a scene hear them. */

/* Creates a scene: an actor at the top of its own tree, off the stack and switched off.
 * Returns 0 when there isn't room for another actor. */
WGF_API wgf_actor_t wgf_scene_create(void);

/* Creates the scene that the scene file at `path` describes, and starts loading the file.
 *
 * The file describes a scene when it has a layer (a top actor with a `layer2d` or `layer3d` line)
 * or a `scene` line (see "Scene files" of
 * https://github.com/whirlinggizmo/libwgf/blob/main/docs/BUILDING.md).
 *
 * The scene is returned at once, off the stack, and can be pushed at once. It is built when its
 * file is READY, which is now for a file already loaded, and otherwise on a later frame:
 * - Its `scene` line's settings are applied to it, and that block's behaviors are added to it.
 * - Its layers are created in file order, with everything under them, and added to it.
 * - Each layer's `camera=` is found among that layer's actors.
 *
 * A change to the scene (wgf_stage.h) waits until it is built, as it waits for the scene's
 * assets. SCENE_ENTER is raised after that.
 *
 * The scene owns what its file made:
 * - Destroying the scene destroys its layers, with their actors, and releases the file.
 * - The same path twice makes two scenes of one file.
 *
 * A file that fails to load, or doesn't describe a scene, leaves the scene without layers, with
 * an error logged. With scene file reload enabled (wgf_scene_file_enable_reload), a saved file
 * changes the scene in place: its settings, and its layers as its actors.
 *
 * Returns 0 for a `path` that is NULL or empty, or when there isn't room for another scene file
 * or actor. */
WGF_API wgf_actor_t wgf_scene_create_from_file(const char *path);

/* Returns the scene file a scene was made from, to find its prefabs (wgf_scene_file_find_prefab)
 * or read its status (wgf_resource_get_status). The scene holds the reference: don't release it.
 * Returns 0 for a scene built in code, or an actor that isn't a scene. */
WGF_API wgf_scene_file_t wgf_scene_get_file(wgf_actor_t scene);

/* Adds, removes, or lists a scene's layers, drawn in the order added (at most 8).
 *
 * - add_layer returns false for an actor that isn't a scene, one that isn't a layer, or a
 *   layer the scene already has.
 * - remove_layer returns false for a layer the scene doesn't have.
 *
 * A layer that is destroyed leaves its scene. */
WGF_API bool wgf_scene_add_layer(wgf_actor_t scene, wgf_actor_t layer);
WGF_API bool wgf_scene_remove_layer(wgf_actor_t scene, wgf_actor_t layer);
WGF_API int wgf_scene_get_layer_count(wgf_actor_t scene);
WGF_API wgf_actor_t wgf_scene_get_layer(wgf_actor_t scene, int index);

/* Sets or gets whether a scene is opaque, and whether it is pausing.
 *
 * - opaque: a scene under it isn't drawn (default: on). Turn it off for a pause menu over the
 *   game.
 * - pausing: the scenes under it are paused (default: on). Turn it off for a HUD over play.
 *
 * Returns false for an actor that isn't a scene. */
WGF_API bool wgf_scene_set_opaque(wgf_actor_t scene, bool opaque);
WGF_API bool wgf_scene_is_opaque(wgf_actor_t scene);
WGF_API bool wgf_scene_set_pausing(wgf_actor_t scene, bool pausing);
WGF_API bool wgf_scene_is_pausing(wgf_actor_t scene);

/* Sets or gets what `scene` waits for before the stage changes to it: an asset task (a group of
 * its files, made local), or 0 for none. Returns false for an actor that isn't a scene, or a
 * handle that isn't a task. */
WGF_API bool wgf_scene_set_assets(wgf_actor_t scene, wgf_asset_task_t task);
WGF_API wgf_asset_task_t wgf_scene_get_assets(wgf_actor_t scene);

/* Sets or gets whether a change to `scene` also waits for every load pending in your game
 * (default: off): the textures and meshes created as it was built. Returns false for an actor
 * that isn't a scene. */
WGF_API bool wgf_scene_set_wait_loads(wgf_actor_t scene, bool wait);
WGF_API bool wgf_scene_is_wait_loads(wgf_actor_t scene);

#ifdef __cplusplus
}
#endif

#endif /* WGF_SCENE_H */
