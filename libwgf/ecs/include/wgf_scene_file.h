#ifndef WGF_SCENE_FILE_H
#define WGF_SCENE_FILE_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_handle.h"
#include "wgf_actor.h"
#include "wgf_resource.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A scene file: a text file of actor trees and prefabs, loaded as a resource.
 *
 * The trees contain actors with their kinds, components, and behaviors. A scene file loads like any
 * resource (wgf_resource.h): on create it is PENDING, then READY, or FAILED with each bad line
 * logged.
 *
 * - Instantiating a scene file creates its trees.
 * - A prefab is a tree stored in the file to create at run time, as often as you want, such as a
 *   rock or a bullet.
 *
 * A scene file can also describe a whole scene (wgf_scene.h): its layers (a top actor with a
 * `layer2d` or `layer3d` line), their cameras and lights, and the scene's own settings (a top
 * actor with a `scene` line). wgf_scene_create_from_file makes that scene. Such a file isn't
 * instantiated, because a layer is never placed under a parent; its prefabs are spawned as any
 * file's are (wgf_scene_get_file).
 *
 * The file is text, a line per fact, so a scene file diffs and merges. wgf_world_dump writes the
 * simulated actors in the same format.
 *
 * The format, `wgf-scene 2`:
 * - Flat `actor` and `prefab` blocks, each naming its parent by path (`prefab ship/flame`).
 * - In each block, a kind line, component lines, and behavior lines.
 * - A behavior's parameters may refer to other actors by name or path (`target=@start_gate`,
 *   see wgf_behavior_get_param_actor).
 *
 * A block under a glTF file's model (`model path=`) that names one of the file's nodes is
 * that node. Its lines are applied to the node, and the blocks under it are created, once the
 * file has loaded. A block that doesn't name a node is a new actor there, also created then. The
 * scene file is retained until then, and the references in that tree are found then.
 *
 * A scene file loads again in place (wgf_asset_reload) when its file is saved, where scene file reload
 * is enabled (wgf_scene_file_enable_reload) before the scene file's actors are created. Its blocks are
 * matched to the new file's by their paths, and what the scene file created follows:
 * - An actor whose block the new file has retains its handle, and only what the file changed is
 *   changed on it: a setting of a new value, a component or a behavior added or removed, a
 *   behavior's parameter. What the game did to it (moved it, set its velocity) stays, but
 *   where the file changed that same setting. A setting the new file drops is left as it is.
 * - An actor whose block is gone is destroyed, with its children. A glTF file's node is left.
 * - An actor whose block's kind changed (a shape changed to a sprite) is created again, a new
 *   handle.
 * - A block new to the file is created under each actor of its parent's block, and a new top
 *   block under each parent the scene file was instantiated under.
 * - A prefab's handle follows its prefab by its name. One the file no longer has is released,
 *   and spawning it returns 0. The prefab's spawned copies change as the scene file's actors do.
 * - A file that doesn't load preserves the scene file as it was, with its bad lines logged.
 *
 * Every refusal FAILS the scene file, logging the line with its number. The refusals are:
 * - an unknown line, kind, component, or key
 * - a value of the wrong shape
 * - a path without a parent above it
 * - a block inside another
 * - a layer, or the `scene` line's block, in a prefab or inside another actor; a second `scene`
 *   block; an actor under the `scene` block; in a file that describes a scene, a top actor that
 *   isn't a layer
 * - a file at version 1, `wgf-scene 1`, whose blocks were entities */
typedef wgf_handle_t wgf_scene_file_t;

/* One of a scene file's prefabs, found once by its name (wgf_scene_file_find_prefab) and stored. You spawn
 * it as often as you want, without a lookup. It is valid while its scene file is. */
typedef wgf_handle_t wgf_prefab_t;

/* Enables loading scene files again in place, or reports whether it is enabled.
 *
 * - It enables reload for every other kind too (wgf_asset_enable_reload), which scene file reload
 *   requires: an application that reloads only its other assets calls that alone.
 * - The wgf tool's own builds call it; a game's export doesn't, and doesn't carry any of
 *   scene file reload's code where the linker drops what isn't called (the web).
 * - Call it before the scene files' actors are created: what a scene file creates is recorded from then on.
 * - Without it, a scene's file saved isn't loaded again in place: the application loads it again
 *   itself, or starts over.
 *
 * Returns true. */
WGF_API bool wgf_scene_file_enable_reload(void);
WGF_API bool wgf_scene_file_is_reload_enabled(void);

/* Enables a scene file's arcade bodies, or reports whether they are enabled. wgf_scene_file_enable_arcade2d
 * enables its `arcade2d` lines (wgf_arcade2d.h). wgf_scene_file_enable_arcade3d enables its `arcade3d`
 * lines (wgf_arcade3d.h) and a collider's `box` (wgf_collider.h), the 3D body's solids.
 *
 * - Call it before the scene files' actors are created.
 * - Without it, each of those lines and every collider's box is skipped, with one error logged:
 *   the actor doesn't receive the body, and a collider keeps the shape it had.
 * - An application that loads scene files without calling one doesn't carry that arcade body's system,
 *   or box colliders' meetings, where the linker drops what isn't called (the web).
 * - Each stays enabled until the application exits.
 *
 * Returns true. */
WGF_API bool wgf_scene_file_enable_arcade2d(void);
WGF_API bool wgf_scene_file_is_arcade2d_enabled(void);
WGF_API bool wgf_scene_file_enable_arcade3d(void);
WGF_API bool wgf_scene_file_is_arcade3d_enabled(void);

/* Enables a scene file's shadows, or reports whether they are enabled: a light's `shadows=true`
 * (wgf_light_set_shadow_casting).
 *
 * - Call it before the scene files' actors are created.
 * - Without it, a light's `shadows` key is skipped, with one error logged for `shadows=true`: the
 *   light is created and lights, and doesn't cast shadows. Its other shadow keys
 *   (`shadow_distance`, `shadow_strength`, and the rest) are applied either way.
 * - An application that creates a 3D layer without calling it, or wgf_light_set_shadow_casting,
 *   doesn't carry the shadows (their maps, their pass, their shaders), where the linker drops
 *   what isn't called (the web).
 * - It stays enabled until the application exits.
 *
 * Returns true. */
WGF_API bool wgf_scene_file_enable_shadows(void);
WGF_API bool wgf_scene_file_is_shadows_enabled(void);

/* Creates the scene file at `path`, and starts loading it. The same path again returns the same
 * scene file, with one more reference. Returns 0 only when there isn't room for another scene. */
WGF_API_CREATE wgf_scene_file_t wgf_scene_file_create(const char *path);

/* Makes the scene file's top actors' trees, in file order, under `parent` (0 for none).
 *
 * Each actor is created as the file specifies, and each behavior's CREATED is raised. Returns the
 * number of top actors created. Returns 0 for a scene file that isn't READY, a `parent` that isn't
 * an actor (0 is allowed), or a file that describes a whole scene (logged: wgf_scene_create_from_file
 * makes it). */
WGF_API int wgf_scene_file_instantiate(wgf_scene_file_t scene_file, wgf_actor_t parent);

/* Returns the prefab `name` of a READY scene file, to spawn. It returns the same handle on each call.
 *
 * Returns 0 for a scene file that isn't READY, or a prefab it doesn't have. A released scene file's
 * prefabs are released with it, and their handles go stale. */
WGF_API wgf_prefab_t wgf_scene_file_find_prefab(wgf_scene_file_t scene_file, const char *name);

/* Returns what the file contains, once the scene file is READY.
 *
 * - get_actor_count returns the number of top actors in the file: those without a parent
 *   there, whatever they are. It is not how many actors are simulated now
 *   (wgf_actor_get_count).
 * - get_prefab_count returns the number of prefabs.
 * - get_prefab_name returns each prefab's name in file order, or "" past the end.
 *
 * They return 0 and "" until the scene file is READY. */
WGF_API int wgf_scene_file_get_actor_count(wgf_scene_file_t scene_file);
WGF_API int wgf_scene_file_get_prefab_count(wgf_scene_file_t scene_file);
WGF_API const char *wgf_scene_file_get_prefab_name(wgf_scene_file_t scene_file, int index);
WGF_API bool wgf_scene_file_has_prefab(wgf_scene_file_t scene_file, const char *name);

/* Makes one tree of the prefab under `parent` (0 for none), and returns its top actor.
 *
 * Each actor is created as the file specifies, each behavior's CREATED is raised, and the tree's
 * references are found. Returns 0 for a prefab that isn't one (or whose scene file is gone), or a
 * `parent` that isn't an actor. */
WGF_API wgf_actor_t wgf_prefab_spawn(wgf_prefab_t prefab, wgf_actor_t parent);

/* Makes one tree of the prefab, as wgf_prefab_spawn does, with its top actor placed and turned.
 *
 * - The top actor is placed at `x`, `y`, `z` in `parent`'s space.
 * - It is turned `angle` radians about its layer's up axis: y on a 3D layer, z otherwise.
 * - Its other angles and its scale are the prefab's.
 *
 * The actor is then snapped, so it is drawn there from its first frame. Whatever it bursts as
 * it is created (an emitter's `burst=`) starts there too. */
WGF_API wgf_actor_t wgf_prefab_spawn_at(wgf_prefab_t prefab, wgf_actor_t parent, float x, float y, float z,
                                        float angle);

/* Makes actors from a placed Tiled map's object layer (wgf_tilemap_layer.h).
 *
 * For each object whose class (wgf_tilemap_get_object_class) names one of the scene file's
 * prefabs, that prefab is spawned under the layer (see wgf_prefab_spawn_at):
 * - It is placed at the object's middle (wgf_tilemap_get_object_middle). That is a point
 *   object's point, a polygon's or polyline's place, or a tile object's tile as drawn.
 * - It replaces a tile object's sprite, which is destroyed.
 * - It is turned as the object is.
 * - It is named for the object, when the object has a name.
 * - It is hidden when Tiled hides the object.
 * - Each of the object's custom properties is set, as text, as a parameter of each behavior
 *   on its top actor (wgf_tilemap_get_property). A value starting with '@' is a reference
 *   (wgf_behavior.h). This happens before the binding receives their CREATED.
 *
 * Objects without a class, or a class the scene file doesn't have a prefab of, are left for your
 * game to read.
 *
 * Returns the number spawned. Returns 0 for a scene file that isn't READY, or an actor that isn't
 * a placed object layer. */
WGF_API int wgf_scene_file_spawn_objects(wgf_scene_file_t scene_file, wgf_actor_t layer);

#ifdef __cplusplus
}
#endif

#endif
