#ifndef WGF_ECS_SCENE_FILE_PRIV_H
#define WGF_ECS_SCENE_FILE_PRIV_H

#include <stdbool.h>
#include <stddef.h>

#include "wgf_actor.h"
#include "wgf_ecs_priv.h"
#include "wgf_scene_file.h"

/* A scene file's text parsed (wgf_ecs_scene_file.c): NULL, each bad line logged naming
 * `path`, when it breaks the format (wgf_scene_file.h); freed with _free. Any thread. */
typedef struct wgf_ecs_priv_scene_file_data_t wgf_ecs_priv_scene_file_data_t;
wgf_ecs_priv_scene_file_data_t *wgf_ecs_priv_scene_file_parse(const char *text, size_t size, const char *path);
void wgf_ecs_priv_scene_file_data_free(wgf_ecs_priv_scene_file_data_t *data);

/* ---- the parsed file, and what the scene file's reload reaches -------------------------------
 * The scene file (wgf_ecs_scene_file.c) parses and creates; loading a scene file again in place
 * (wgf_ecs_scene_file_reload.c, linked only by wgf_scene_file_enable_reload) compares a file's blocks
 * with what they were and changes what the scene file made, through these. */

#define WGF_ECS_PRIV_SCENE_FILE_PATH_MAX 256
#define WGF_ECS_PRIV_SCENE_FILE_DEPTH_MAX 32 /* actors inside actors */

/* What a line kind is: a transform, an actor's kind, a component, a behavior, or the scene's
 * own settings (its block the scene's). */
enum {
    WGF_ECS_PRIV_SCENE_FILE_ROLE_TRANSFORM,
    WGF_ECS_PRIV_SCENE_FILE_ROLE_KIND,
    WGF_ECS_PRIV_SCENE_FILE_ROLE_COMPONENT,
    WGF_ECS_PRIV_SCENE_FILE_ROLE_BEHAVIOR,
    WGF_ECS_PRIV_SCENE_FILE_ROLE_SCENE
};

typedef struct wgf_ecs_priv_scene_file_setting_t {
    char key[WGF_ECS_PRIV_NAME_MAX];
    char *value; /* its text, unquoted; malloc'd */
} wgf_ecs_priv_scene_file_setting_t;

typedef struct wgf_ecs_priv_scene_file_line_t {
    int kind; /* into the table of line kinds */
    int number;
    wgf_ecs_priv_scene_file_setting_t *settings;
    int count;
} wgf_ecs_priv_scene_file_line_t;

/* a block: a prefab's actor or a scene file's, its parent named by its path */
typedef struct wgf_ecs_priv_scene_file_thing_t {
    char name[WGF_ECS_PRIV_NAME_MAX];        /* its path's last part */
    char path[WGF_ECS_PRIV_SCENE_FILE_PATH_MAX];  /* "ship/flame": its parent's path, then its name */
    bool prefab;
    bool implied; /* not written: a glTF file's node between a block and one written above it */
    int parent; /* its parent's block, into things; -1 at the top */
    int from;   /* the prefab it starts as, into things; -1 none */
    int kind;   /* its kind line's kind (or its scene line's); -1 none: a plain actor, or its prefab's kind */
    int number; /* its first line's */
    wgf_ecs_priv_scene_file_line_t *lines;
    int count, capacity;
} wgf_ecs_priv_scene_file_thing_t;

struct wgf_ecs_priv_scene_file_data_t {
    wgf_ecs_priv_scene_file_thing_t *things;
    int count, capacity;
    int actors, prefabs; /* at the top */
    int layers;          /* its top actors that are layers */
    int scene;           /* the scene's own block, into things; -1 none */
};
/* Whether the file describes a whole scene: it has a layer, or the scene's block. */
#define WGF_ECS_PRIV_SCENE_FILE_WHOLE(data) ((data)->layers > 0 || (data)->scene >= 0)

/* A line kind's role (WGF_ECS_PRIV_SCENE_FILE_ROLE_*) and what it is (an actor's kind, a
 * component); -1 for one that isn't. */
int wgf_ecs_priv_scene_file_role(int kind);
int wgf_ecs_priv_scene_file_what(int kind);
/* The block at `path` (a prefab's or an actor's), into the data's things; -1 none. */
int wgf_ecs_priv_scene_file_find_path(const wgf_ecs_priv_scene_file_data_t *data, const char *path, bool prefab);
/* A block's kind line's kind, its own or its prefab's; -1 none. */
int wgf_ecs_priv_scene_file_kind_of(const wgf_ecs_priv_scene_file_data_t *data, int thing);
/* What a block's actor is created as: its kind, and a light's type with it. Two blocks of
 * different values are different actors, one made again in the other's place. */
int wgf_ecs_priv_scene_file_made_as(const wgf_ecs_priv_scene_file_data_t *data, int thing);
/* One setting of a line of `kind` applied to `actor` (a behavior's parameter to `behavior`),
 * and a voice line's sound, as creating an actor applies them. */
void wgf_ecs_priv_scene_file_apply(wgf_actor_t actor, int kind, const wgf_ecs_priv_scene_file_setting_t *setting,
                              int behavior);
void wgf_ecs_priv_scene_file_apply_sound(wgf_actor_t actor, const wgf_ecs_priv_scene_file_line_t *line);
/* Block `thing`'s actor created under `parent` with its children, as instantiate creates it. A
 * layer's block is created a root and added to `parent`, its scene; the scene's own block is
 * applied to `parent`, the scene, which is returned. */
wgf_actor_t wgf_ecs_priv_scene_file_make(const wgf_ecs_priv_scene_file_data_t *data, int thing, wgf_actor_t parent,
                                    int depth);
/* What an actor a scene file made is under: its parent, or, a layer, its scene. 0 none. */
wgf_actor_t wgf_ecs_priv_scene_file_owner(wgf_actor_t actor);
/* What is done to block `thing`'s actor once everything its file makes is made: a layer's camera
 * found. */
void wgf_ecs_priv_scene_file_settle(const wgf_ecs_priv_scene_file_data_t *data, int thing, wgf_actor_t actor);
/* A scene's layers that its file made, `layers` in file order, placed in that order among the
 * places they hold now. */
void wgf_ecs_priv_scene_file_order(wgf_actor_t scene, const wgf_actor_t *layers, int count);
/* The scene a READY scene file describes built on `scene`: its own block applied to it, and its
 * layers created in file order and added to it. False for a file that isn't READY or doesn't
 * describe a scene (logged). */
bool wgf_ecs_priv_scene_file_build(wgf_scene_file_t scene_file, wgf_actor_t scene);
/* The scenes' side (wgf_ecs_scene_from_file.c), passed to the scene file by
 * wgf_scene_create_from_file, so an application that instantiates scene files without it doesn't
 * link scenes or layers through them: a layer created, 2D or 3D (`three`); a 2D layer's or the
 * scene's own setting applied (`ref` the actor a reference refers to); a layer added to a scene
 * (false when it isn't one, or is full); the scene a layer belongs to; and a scene's layers
 * placed in an order (wgf_ecs_priv_scene_file_order). */
typedef struct wgf_ecs_priv_scene_file_scene_t {
    wgf_actor_t (*create_layer)(bool three);
    void (*apply)(wgf_actor_t actor, const char *key, bool truth, wgf_actor_t ref);
    bool (*add_layer)(wgf_actor_t scene, wgf_actor_t layer);
    wgf_actor_t (*owner_of)(wgf_actor_t layer);
    void (*order)(wgf_actor_t scene, const wgf_actor_t *layers, int count);
} wgf_ecs_priv_scene_file_scene_t;
void wgf_ecs_priv_scene_file_set_scene(const wgf_ecs_priv_scene_file_scene_t *side);
/* The references in the behaviors of `actor` and everything under it found. */
void wgf_ecs_priv_scene_file_resolve(wgf_actor_t actor);
/* The scene file whose blocks are being made, set: the one before. */
wgf_scene_file_t wgf_ecs_priv_scene_file_set_making(wgf_scene_file_t scene_file);
/* Scene file reload's side (wgf_ecs_scene_file_reload.c), passed to the scene file by
 * wgf_scene_file_enable_reload: until then scene files don't load again, it doesn't retain anything, and
 * it isn't linked. `again`: a scene's file loaded again, what it made changed to the
 * new file. `remember`: an actor made from block `thing` of `scene` (a glTF file's node:
 * `node`). `remember_parent`: a parent an instantiate of `scene` placed its top actors under.
 * `forget`: a scene file let go of. `shutdown`: the records freed. */
typedef struct wgf_ecs_priv_scene_file_reload_t {
    void (*again)(wgf_scene_file_t scene_file, const wgf_ecs_priv_scene_file_data_t *was,
                  const wgf_ecs_priv_scene_file_data_t *now);
    void (*remember)(wgf_scene_file_t scene_file, int thing, wgf_actor_t actor, bool node);
    void (*remember_parent)(wgf_scene_file_t scene_file, wgf_actor_t parent);
    void (*forget)(wgf_scene_file_t scene_file);
    void (*shutdown)(void);
} wgf_ecs_priv_scene_file_reload_t;
void wgf_ecs_priv_scene_file_set_reload(const wgf_ecs_priv_scene_file_reload_t *reload);
/* The arcade sides (wgf_ecs_scene_file_arcade2d.c, _arcade3d.c), each passed to the scene file by its
 * call, wgf_scene_file_enable_arcade2d or _arcade3d (`three`): one setting of an arcade2d line, or of
 * an arcade3d line or a collider's box (`component` the collider), its numbers in `n`. Until
 * then a scene file with one is refused, and it isn't linked. */
typedef void (*wgf_ecs_priv_scene_file_arcade_t)(wgf_actor_t actor, wgf_component_t component, const char *key,
                                            const double *n);
void wgf_ecs_priv_scene_file_set_arcade(bool three, wgf_ecs_priv_scene_file_arcade_t set);
/* The shadows' side (wgf_ecs_scene_file_shadows.c), passed to the scene file by wgf_scene_file_enable_shadows:
 * a light's `shadows` key applied. Until then the key is skipped, and the shadows aren't linked. */
typedef void (*wgf_ecs_priv_scene_file_shadows_t)(wgf_actor_t light, bool casting);
void wgf_ecs_priv_scene_file_set_shadows(wgf_ecs_priv_scene_file_shadows_t set);
/* `scene`'s file loaded again: its prefabs' handles and what waits for a glTF file following
 * their blocks by their paths. */
void wgf_ecs_priv_scene_file_follow(wgf_scene_file_t scene_file, const wgf_ecs_priv_scene_file_data_t *was,
                               const wgf_ecs_priv_scene_file_data_t *now);

#endif
