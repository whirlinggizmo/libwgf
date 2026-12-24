#ifndef WGF_ECS_PRIV_H
#define WGF_ECS_PRIV_H

#include "wgf_collider.h"
#include "wgf_core_handle_priv.h" /* WGF_CORE_PRIV_CALLER */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "wgf_ecs_store_priv.h"
#include "wgf_component.h"
#include "wgf_world.h"

/* The ecs's own code: the store (wgf_ecs_store_priv.h), the records of the actors with
 * components or behaviors, the systems, and the events (wgf_ecs.c); an actor's components and behaviors
 * added and let go of (wgf_ecs_actor.c); the components' calls (wgf_ecs_components.c,
 * wgf_ecs_behavior.c); scene files (wgf_ecs_scene_file.c) and the dump (wgf_ecs_dump.c).
 *
 * One kind of object, the actor (docs/HISTORY.md, "One kind of object, the actor"): an actor
 * with a component or a behavior has a record here, its handle in the actor's own record
 * (wgf_gfx_priv_actor_t's `components`). The systems' data -- motion, bounds, lifetime, a
 * collider -- is the store's components, plain data the queries walk; the transform is the
 * actor's, simulated (wgf_gfx_priv_actor_set_simulated); what isn't plain data -- the voice,
 * the behaviors' names and parameters -- is in the record, with its entity in the store. */

#define WGF_ECS_PRIV_NAME_MAX 64

/* The store's components, plain data. */
typedef struct wgf_ecs_priv_ref_t {
    wgf_actor_t actor; /* the actor the store's entity is the components of, for a query's rows */
} wgf_ecs_priv_ref_t;

typedef struct wgf_ecs_priv_motion_t {
    float velocity[3], spin[3];
    float damping, max_speed;
} wgf_ecs_priv_motion_t;

typedef struct wgf_ecs_priv_bounds_t {
    float rect[4];
    int mode; /* wgf_bounds_mode_t */
    float margin;
    bool visible; /* the rectangle is the presentation's visible area, each tick */
} wgf_ecs_priv_bounds_t;

typedef struct wgf_ecs_priv_lifetime_t {
    float seconds;
} wgf_ecs_priv_lifetime_t;

typedef struct wgf_ecs_priv_collider_t {
    int32_t shape;   /* wgf_collider_shape_t */
    float radius;    /* a circle's */
    float width, height; /* a rectangle's or a box's */
    float depth;         /* a box's */
    float offset_x, offset_y;
    int32_t point_count; /* a polygon's points, or a segment's 2 */
    float points[WGF_COLLIDER_POLYGON_MAX * 2];
    int32_t layer, mask;
    bool enabled; /* off: it doesn't meet anything, its settings retained */
} wgf_ecs_priv_collider_t;

typedef struct wgf_ecs_priv_arcade2d_t {
    float width, height;
    float vx, vy, gravity, max_fall; /* max_fall 0: no limit */
    int32_t solid_mask;
    float air_time;
    bool grounded, left, right, above; /* what it touched at its last tick */
    wgf_actor_t ground;                /* the collider it stood on at its last tick, or 0: it carries it */
} wgf_ecs_priv_arcade2d_t;

#define WGF_ECS_PRIV_STILL 23 /* the numbers a capsule's tick begins from (wgf_ecs_arcade3d.c) */
typedef struct wgf_ecs_priv_arcade3d_t {
    float width, height, depth;
    float vx, vy, vz, gravity, max_fall; /* max_fall 0: no limit */
    int32_t solid_mask;
    float air_time;
    int8_t blocked[3];  /* what it touched at its last tick, along x, y, z: -1, 0, or 1 */
    wgf_actor_t ground; /* the box collider it stood on at its last tick, or 0: it carries it */
    int8_t shape;       /* wgf_arcade3d_shape_t */
    float radius;       /* a capsule's; its height is `height` */
    float step_height, max_slope;
    float ground_normal[3]; /* a capsule's ground at its last tick, or 0, 0, 0 */
    /* what a capsule's last tick began from, where it ended as it began: standing, it does so again */
    bool still;
    uint32_t still_from[WGF_ECS_PRIV_STILL];
} wgf_ecs_priv_arcade3d_t;

/* The store's ids of the components, made as it starts. */
typedef struct wgf_ecs_priv_ids_t {
    wgf_ecs_priv_id_t ref, motion, bounds, lifetime, collider, arcade2d, arcade3d;
    wgf_ecs_priv_id_t voice; /* a tag: the voice itself is in the record */
} wgf_ecs_priv_ids_t;

#define WGF_ECS_PRIV_PARAMS_MAX 32
#define WGF_ECS_PRIV_VALUE_MAX 256

/* A parameter, its key and value malloc'd, so a behavior costs what its parameters do
 * (the actor benchmark's: inline, 32 slots were 10 KB an actor). */
typedef struct wgf_ecs_priv_param_t {
    char *key;
    char *value;
    wgf_actor_t actor; /* a value "@...": the actor it refers to,
            found when set or when its scene file's actors were made */
} wgf_ecs_priv_param_t;

typedef struct wgf_ecs_priv_behavior_t {
    int id; /* the actor's for it: from 1, never given again on the actor */
    char name[WGF_ECS_PRIV_NAME_MAX];
    wgf_ecs_priv_param_t *params; /* malloc'd, in the order first set */
    int param_count, param_capacity;
} wgf_ecs_priv_behavior_t;

/* A behavior let go of, its parameters with it. */
void wgf_ecs_priv_behavior_free(wgf_ecs_priv_behavior_t *behavior);

/* The record of an actor with components or behaviors, by its own handle (the actor's
 * `components`). */
typedef struct wgf_ecs_priv_record_t {
    wgf_ecs_priv_id_t id; /* its entity in the store */
    uint64_t order; /* made the order-th: "oldest first" */
    wgf_actor_t actor;
    wgf_voice_t voice; /* 0: no voice component */
    wgf_ecs_priv_behavior_t **behaviors; /* each malloc'd, in the order added */
    int behavior_count, behavior_capacity;
    int next_behavior; /* the id the next one added receives */
} wgf_ecs_priv_record_t;

/* The world, made with the first record, and the component ids; NULL before. */
bool wgf_ecs_priv_started(void);
const wgf_ecs_priv_ids_t *wgf_ecs_priv_ids(void);

/* The ecs part installed, and the world made: false when it couldn't be (logged). */
bool wgf_ecs_priv_start(void);

/* `actor`'s record, made the first time (the actor then simulated); NULL for a handle that
 * isn't an actor, or no room. And the record of an actor, or NULL when it doesn't have one: records
 * move when one is made, so don't keep the pointer across a make. */
wgf_ecs_priv_record_t *wgf_ecs_priv_record_make(wgf_actor_t actor);
wgf_ecs_priv_record_t *wgf_ecs_priv_record_of_at(wgf_actor_t actor, const char *caller);
#define wgf_ecs_priv_record_of(actor) wgf_ecs_priv_record_of_at((actor), WGF_CORE_PRIV_CALLER)

/* A record let go of as its actor goes (the actor's hook): DESTROYED raised for each
 * behavior, its collider's pairs dropped, its voice destroyed, its entity in the store deleted. */
void wgf_ecs_priv_record_free(wgf_actor_t actor);

/* A component of an actor, for writing; NULL when it hasn't that one. */
void *wgf_ecs_priv_get_at(wgf_actor_t actor, wgf_ecs_priv_id_t component, const char *caller);
#define wgf_ecs_priv_get(actor, component) wgf_ecs_priv_get_at((actor), (component), WGF_CORE_PRIV_CALLER)

/* Every actor with a record, oldest first, into a malloc'd array the caller frees (NULL
 * with none, or out of memory); how many in *count. */
wgf_actor_t *wgf_ecs_priv_actors(int *count);

/* The tag an actor with a behavior named `name` carries in the store, so finding them is
 * the tag's set rather than a look at every record; made the first time when `make`, else
 * 0 for a name an actor hasn't had. */
wgf_ecs_priv_id_t wgf_ecs_priv_behavior_tag(const char *name, bool make);

/* Every reference ("@name", "@path") in the parameters of `actor`'s behaviors found again,
 * as a scene file's actors are all made: one not found warned. */
void wgf_ecs_priv_behaviors_resolve(wgf_actor_t actor);
/* The actor a reference refers to from `actor`, its text after the '@' (wgf_behavior.h); 0 none. */
wgf_actor_t wgf_ecs_priv_resolve_reference(wgf_actor_t actor, const char *reference);

/* Scenes made from files (wgf_ecs_scene_from_file.c), passed to the scenes (wgf_ecs_scene.c) by
 * wgf_scene_create_from_file: `update`, called each frame before a change is moved on, builds the
 * scenes whose files have loaded; `stop` frees its records. And what it reaches of the scenes: a
 * scene marked as building (a change to it waits) and as owning its layers (destroyed with it);
 * the scene a layer belongs to (0 none); and a scene's `layers`, all its own, placed in that
 * order among the places they hold now. */
typedef struct wgf_ecs_priv_scene_from_file_t {
    void (*update)(void);
    void (*stop)(void);
} wgf_ecs_priv_scene_from_file_t;
void wgf_ecs_priv_scene_set_from_file(const wgf_ecs_priv_scene_from_file_t *from_file);
void wgf_ecs_priv_scene_set_building(wgf_actor_t scene, bool building);
wgf_actor_t wgf_ecs_priv_scene_of_layer(wgf_actor_t layer);
void wgf_ecs_priv_scene_order(wgf_actor_t scene, const wgf_actor_t *layers, int count);

/* A component an optional part maintains (physics3d's body and vehicle, physics2d's body and joint), its data a store
 * component of the part's own: the ecs reaches it through these, set by the part as it
 * starts (NULL as it stops), so an application that doesn't enable the part doesn't link any of it. */
typedef struct wgf_ecs_priv_part_component_t {
    wgf_ecs_priv_id_t id;                 /* its store component: what has and the finds read */
    void (*add)(wgf_actor_t actor);       /* its data made, with its defaults */
    void (*remove)(wgf_actor_t actor);    /* the part's own let go of; the ecs removes the data after */
    /* a scene file line's setting, its value's text: the part reads it, and warns of what it can't */
    void (*set)(wgf_actor_t actor, const char *key, const char *value);
    void (*describe)(wgf_actor_t actor, char *out, size_t size); /* its dump line's " key=value"s */
} wgf_ecs_priv_part_component_t;
void wgf_ecs_priv_set_part_component(wgf_component_t component, const wgf_ecs_priv_part_component_t *part);
/* What starts a part's component's part (physics), set as the part is enabled (wgf_app_enable_physics3d,
 * _physics2d, _vehicles) and kept as the ecs stops: an add of the component before the part has
 * started calls it. NULL until enabled: the add is refused. */
void wgf_ecs_priv_set_part_start(wgf_component_t component, bool (*start)(void));
/* Whether a component is a part's (a body, a vehicle, a 2D body or joint), and its scene file line's word. */
bool wgf_ecs_priv_is_part_component(wgf_component_t component);
const char *wgf_ecs_priv_part_component_name(wgf_component_t component);
const wgf_ecs_priv_part_component_t *wgf_ecs_priv_get_part_component(wgf_component_t component);

/* An event raised: queued for the application to take (wgf_world_pop_events). */
void wgf_ecs_priv_raise(wgf_world_event_t event, int a, int b, int c);

/* An actor's collider pairs dropped as it goes, or as its collider does, not raising anything. */
void wgf_ecs_priv_forget_pairs(wgf_actor_t actor);

/* The scene files' stop, which the ecs's stop calls where it frees what scene files made:
 * set by wgf_ecs_scene_file.c as its first scene file is created (and as its reload is
 * enabled), so the ecs doesn't name the scene file. */
void wgf_ecs_priv_set_scene_file_stop(void (*stop_scene_files)(void));

/* The last dump freed, with the ecs's stop. */
void wgf_ecs_priv_dump_shutdown(void);

/* Text for a scene file line's value: quoted, its " and \ escaped, into `out`. */
void wgf_ecs_priv_quote(const char *text, char *out, size_t out_size);

/* A collider's bounds in its parent's space, left, top, right, bottom (as the sweep finds
 * them); false out of memory. */
struct wgf_gfx_priv_actor_t;
bool wgf_ecs_priv_collider_bounds(const wgf_ecs_priv_collider_t *c, const struct wgf_gfx_priv_actor_t *actor_ptr,
                                  float out[4]);

/* A box collider's bounds in its parent's space, its least corner then its greatest; false for
 * another shape. */
bool wgf_ecs_priv_collider_box(const wgf_ecs_priv_collider_t *c, const struct wgf_gfx_priv_actor_t *actor_ptr,
                               float out[6]);

/* A collider's shape as it is now, in its parent's space, for a query (wgf_ecs_query.c):
 * - SPHERE: a circle, its center (with its z) and radius.
 * - RECT: a rectangle not turned, of the plane: lo and hi in x and y.
 * - POINTS: of the plane, `count` points in `points` (a polygon's, a segment's 2, a turned
 *   rectangle's 4).
 * - BOX: a 3D box, lo and hi. */
enum { WGF_ECS_PRIV_SHAPE_SPHERE, WGF_ECS_PRIV_SHAPE_RECT, WGF_ECS_PRIV_SHAPE_POINTS, WGF_ECS_PRIV_SHAPE_BOX };
typedef struct wgf_ecs_priv_shape_t {
    int kind;
    float x, y, z, r;
    float lo[3], hi[3];
    int count;
    float points[WGF_COLLIDER_POLYGON_MAX * 2];
} wgf_ecs_priv_shape_t;
bool wgf_ecs_priv_collider_shape(const wgf_ecs_priv_collider_t *c, const struct wgf_gfx_priv_actor_t *actor_ptr,
                                 wgf_ecs_priv_shape_t *out);
/* The colliders' query: each row a collider and its ref. */
wgf_ecs_priv_query_t *wgf_ecs_priv_colliders(void);

/* What frees mesh colliders' triangles as the ecs stops (wgf_ecs_trimesh.c), set by the first mesh
 * collider. */
void wgf_ecs_priv_set_trimesh_stop(void (*stop)(void));

/* The arcade bodies' systems (wgf_ecs_arcade2d.c, wgf_ecs_arcade3d.c), each reached through its
 * hook, which its enable installs (wgf_app_enable_arcade2d, _arcade3d), so an application that
 * doesn't enable it doesn't link it: each tick, after motion, `step` moves and slides each body by
 * `dt` seconds against the solid colliders of `colliders` and its parent's grid, the 2D bodies
 * first; as the ecs stops, `stop` lets go of the grids. */
typedef void (*wgf_ecs_priv_bodies_step_t)(float dt, wgf_ecs_priv_query_t *bodies, wgf_ecs_priv_query_t *colliders);
void wgf_ecs_priv_set_arcade2d(wgf_ecs_priv_bodies_step_t step, void (*stop)(void));
void wgf_ecs_priv_set_arcade3d(wgf_ecs_priv_bodies_step_t step, void (*stop)(void));

/* An arcade body enabled, the 3D one for `three`: what applies one setting of a scene file's
 * arcade2d line, or of an arcade3d line or a collider's box (`component` the collider), its numbers
 * in `n`, set by the enable. NULL until then: the body's calls, its component's add, and its scene
 * file lines are refused, each with one error. wgf_ecs_priv_arcade_enabled is that test for a call,
 * `call` its name: false, logged once, until enabled. */
typedef void (*wgf_ecs_priv_arcade_set_t)(wgf_actor_t actor, wgf_component_t component, const char *key,
                                          const double *n);
void wgf_ecs_priv_set_arcade(bool three, wgf_ecs_priv_arcade_set_t set);
wgf_ecs_priv_arcade_set_t wgf_ecs_priv_get_arcade(bool three);
bool wgf_ecs_priv_arcade_enabled(bool three, const char *call);

/* Box colliders meeting spheres and boxes in the trigger pass, installed by
 * wgf_collider_set_box, so an application that doesn't make a box doesn't link it. */
void wgf_ecs_priv_enable_boxes(void);

#endif
