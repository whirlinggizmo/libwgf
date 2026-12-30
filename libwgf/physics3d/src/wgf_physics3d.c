#include "mesh/wgf_gfx_soup_priv.h"
#include "wgf_physics3d.h"
#include "wgf_body3d.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "mesh/wgf_gfx_mesh_priv.h"
#include "wgf_component.h"
#include "wgf_core_part_priv.h"
#include "wgf_draw.h"
#include "wgf_ecs_priv.h"
#include "wgf_log.h"
#include "wgf_mat4.h"
#include "wgf_model.h"
#include "wgf_physics3d_jolt_priv.h"
#include "wgf_physics3d_enable_priv.h"
#include "wgf_physics3d_priv.h"
#include "wgf_quat.h"
#include "wgf_resource.h"
#include "wgf_math_draw_trig_priv.h"
#include "wgf_core_format_priv.h"

/* physics3d (wgf_physics3d.h): the body and vehicle components, the ecs's through its hooks
 * for a part's components (wgf_ecs_priv.h), their data the store's; each tick, after the
 * ecs's systems, the world made to match them (a body or vehicle whose settings changed created
 * again, one the application moved placed where it is), stepped, and the actors set where it placed
 * them; then the sensors' overlaps raised as the ecs's triggers. A part (wgf_core_part_priv.h):
 * installed by the first call that starts physics once it is enabled (wgf_app_enable_physics3d), so
 * an application that doesn't enable it doesn't link any of it, Jolt included. */

#define GRAVITY_DEFAULT -9.81f

typedef struct body_t {
    uint32_t id; /* Jolt's; WGF_PHYSICS3D_PRIV_NO_BODY until created */
    int type, shape;
    float size[3], offset[3], mass_offset[3], mass, friction, bounce, damping[2];
    int layer, mask;
    wgf_actor_t model; /* what a convex or mesh shape is read from; 0 its actor */
    char *model_named; /* a scene file's reference to it (malloc'd), found as the body is created; NULL none */
    bool dirty; /* created again at the next tick */
    float velocity[3], spin[3], impulse[3];
    bool moving_set, impulse_set; /* a velocity or a push waiting for the body to be created, or to run again */
    wgf_gfx_priv_stop_t stopped; /* what its body was last stopped for (hold) */
    /* a kinematic body's or a sensor's velocity and spin, as the game set them, which it moves by;
       whether its tick moved it to where its actor was placed instead (Jolt's velocity then the one
       reaching there, the game's given back after the step); and where that was, which a move
       faster than Jolt's fastest finishes with a jump */
    float drive[3], drive_spin[3];
    bool targeted;
    float target[3], target_rotation[4];
    wgf_vec3_t placed;            /* its actor's position and rotation as physics last left them */
    wgf_quat_t placed_rotation;
    float *edges; /* a convex or mesh body's triangles, for the debug view: 9 floats each, malloc'd */
    int triangles;
    int character;         /* a character's: Jolt's index + 1; 0 none */
    float step, max_slope; /* a character's: the steps it climbs, the steepest ground it walks */
    bool grounded;         /* a character's, as its last tick left it */
    float ground[3];
} body_t;

static struct {
    bool started;
    float gravity[3];
    wgf_ecs_priv_id_t body_id;
    wgf_ecs_priv_query_t *bodies;
    float dt; /* the last tick's, for a kinematic body's moves */
} physics;

/* What is enabled (wgf_app_enable_physics3d, _characters, _vehicles): physics itself, and the
 * characters' and vehicles' hooks, NULL until theirs. Stored apart from `physics`, which a stop
 * clears, since an enable outlives a world. */
static bool enabled;
static const wgf_physics3d_priv_characters_t *characters;
static const wgf_physics3d_priv_vehicles_t *vehicles;

static bool start(void);

void wgf_physics3d_priv_enable(void)
{
    enabled = true;
    wgf_ecs_priv_set_part_start(WGF_COMPONENT_BODY3D, start); /* a body's add starts physics */
}

void wgf_physics3d_priv_set_vehicles(const wgf_physics3d_priv_vehicles_t *set)
{
    const bool fresh = vehicles == NULL;
    vehicles = set;
    wgf_ecs_priv_set_part_start(WGF_COMPONENT_VEHICLE, start); /* a vehicle's add starts physics */
    if (fresh && set != NULL && physics.started) set->start();  /* enabled after physics started */
}

void wgf_physics3d_priv_set_characters(const wgf_physics3d_priv_characters_t *set)
{
    characters = set;
}

/* ---- the components' data ------------------------------------------------------------- */

static body_t *body_of(wgf_actor_t actor)
{
    if (!physics.started) return NULL;
    return (body_t *)wgf_ecs_priv_get(actor, physics.body_id);
}

/* A setter's body: physics started, the actor's body, its settings to be created again. */
static body_t *changing(wgf_actor_t actor)
{
    body_t *b;
    if (!start()) return NULL;
    b = body_of(actor);
    if (b != NULL) b->dirty = true;
    return b;
}

/* ---- where an actor is ---------------------------------------------------------------- */

/* The actor's place in its tree's root's space, the simulation's (not where it is drawn). */
static void world_pose(wgf_actor_t actor, float position[3], float rotation[4])
{
    const wgf_mat4_t world = wgf_gfx_priv_actor_get_simulated_world(actor);
    const wgf_vec3_t p = wgf_mat4_get_translation(world);
    const wgf_quat_t q = wgf_mat4_get_rotation(world);
    position[0] = p.x;
    position[1] = p.y;
    position[2] = p.z;
    rotation[0] = q.x;
    rotation[1] = q.y;
    rotation[2] = q.z;
    rotation[3] = q.w;
}

/* The actor placed at a pose in its root's space, as its own transform under its parent. */
static void put_actor(wgf_actor_t actor, const float position[3], const float rotation[4])
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
    wgf_vec3_t p = wgf_vec3_make(position[0], position[1], position[2]);
    wgf_quat_t q = wgf_quat_make(rotation[0], rotation[1], rotation[2], rotation[3]);
    if (actor_ptr == NULL) return;
    if (actor_ptr->parent != 0) {
        const wgf_mat4_t parent = wgf_gfx_priv_actor_get_simulated_world(actor_ptr->parent);
        const wgf_mat4_t local = wgf_mat4_mul(wgf_mat4_invert(parent), wgf_mat4_from_trs(p, q, wgf_vec3_make(1, 1, 1)));
        p = wgf_mat4_get_translation(local);
        q = wgf_mat4_get_rotation(local);
    }
    actor_ptr->position = p;
    actor_ptr->rotation = wgf_quat_normalize(q);
    wgf_gfx_priv_actor_transform_changed(actor);
}

/* A kinematic body or a sensor: moved by its velocity, or by its actor (a Jolt kinematic body). */
static bool driven(const body_t *b)
{
    return b->type == WGF_BODY3D_TYPE_KINEMATIC || b->type == WGF_BODY3D_TYPE_SENSOR;
}

/* Its body created, and neither paused nor disabled: its velocity is the world's body's. */
static bool running(const body_t *b)
{
    return b->id != WGF_PHYSICS3D_PRIV_NO_BODY && !b->dirty && b->stopped == WGF_GFX_PRIV_STOP_NONE;
}

static bool same_place(const body_t *b, const wgf_gfx_priv_actor_t *actor_ptr)
{
    return b->placed.x == actor_ptr->position.x && b->placed.y == actor_ptr->position.y &&
           b->placed.z == actor_ptr->position.z && b->placed_rotation.x == actor_ptr->rotation.x &&
           b->placed_rotation.y == actor_ptr->rotation.y && b->placed_rotation.z == actor_ptr->rotation.z &&
           b->placed_rotation.w == actor_ptr->rotation.w;
}

static void note_place(body_t *b, wgf_actor_t actor)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
    if (actor_ptr == NULL) return;
    b->placed = actor_ptr->position;
    b->placed_rotation = actor_ptr->rotation;
}

/* ---- a shape from models -------------------------------------------------------------- */

/* ---- creating the world's parts --------------------------------------------------------- */

static void forget_edges(body_t *b)
{
    free(b->edges);
    b->edges = NULL;
    b->triangles = 0;
}

static void unmake_body(wgf_actor_t actor, body_t *b)
{
    if (vehicles != NULL) vehicles->body_unmade(actor); /* its vehicle is created again on the new body */
    if (b->id != WGF_PHYSICS3D_PRIV_NO_BODY) wgf_physics3d_priv_jolt_body_destroy(b->id);
    b->id = WGF_PHYSICS3D_PRIV_NO_BODY;
    b->stopped = WGF_GFX_PRIV_STOP_NONE;
    if (b->character > 0 && characters != NULL) characters->destroy(b->character - 1);
    b->character = 0;
    b->grounded = false;
    forget_edges(b);
}

/* The models `b`'s shape is read from gathered into `soup`, in its body's space: its `model`'s, else its actor's.
 * A scene file's reference is found now, once what its file makes is made; where it isn't found while a file under
 * the actor is still loading, that is waited for. */
static void gather_shape(wgf_actor_t actor, body_t *b, wgf_mat4_t into, wgf_gfx_priv_soup_t *soup)
{
    if (b->model_named != NULL) {
        b->model = wgf_ecs_priv_resolve_reference(actor, b->model_named);
        if (b->model == 0) {
            wgf_gfx_priv_soup_gather(actor, into, soup);
            if (soup->pending) return;
            wgf_log_warn("wgf_physics3d: a body3d line's model=@%s doesn't refer to an actor: its own models are its "
                         "shape", b->model_named);
        }
        free(b->model_named);
        b->model_named = NULL;
        if (b->model == 0) return;
    }
    wgf_gfx_priv_soup_gather(b->model != 0 && wgf_handle_is_alive(b->model) ? b->model : actor, into, soup);
}

static void make_body(wgf_actor_t actor, body_t *b)
{
    wgf_physics3d_priv_body_desc_t d;
    wgf_gfx_priv_soup_t soup;
    memset(&d, 0, sizeof(d));
    memset(&soup, 0, sizeof(soup));
    unmake_body(actor, b);
    d.motion = b->type == WGF_BODY3D_TYPE_DYNAMIC ? WGF_PHYSICS3D_PRIV_DYNAMIC
               : b->type == WGF_BODY3D_TYPE_KINEMATIC || b->type == WGF_BODY3D_TYPE_CHARACTER
                   ? WGF_PHYSICS3D_PRIV_KINEMATIC
                   : WGF_PHYSICS3D_PRIV_STATIC;
    d.sensor = b->type == WGF_BODY3D_TYPE_SENSOR;
    d.shape = (wgf_physics3d_priv_shape_t)b->shape;
    switch (b->shape) {
        case WGF_BODY3D_SHAPE_BOX:
            d.size[0] = b->size[0] * 0.5f;
            d.size[1] = b->size[1] * 0.5f;
            d.size[2] = b->size[2] * 0.5f;
            break;
        case WGF_BODY3D_SHAPE_SPHERE: d.size[0] = b->size[0]; break;
        case WGF_BODY3D_SHAPE_CAPSULE:
            d.size[0] = b->size[0];
            d.size[1] = b->size[1] * 0.5f - b->size[0]; /* the cylinder between its ends */
            if (d.size[1] < 0.01f) d.size[1] = 0.01f;
            break;
        default: {
            /* the triangles in the body's space: its place and turn, which the body accepts,
               but not its scale, which they retain (a kit's piece scaled up is its size) */
            const wgf_mat4_t world = wgf_gfx_priv_actor_get_simulated_world(actor);
            const wgf_mat4_t inverse = wgf_mat4_invert(wgf_mat4_from_trs(
                wgf_mat4_get_translation(world), wgf_mat4_get_rotation(world), wgf_vec3_make(1, 1, 1)));
            gather_shape(actor, b, inverse, &soup);
            if (soup.pending) { /* created at a tick after its models' files have loaded */
                free(soup.points);
                free(soup.indices);
                b->dirty = true;
                return;
            }
            d.points = soup.points;
            d.point_count = soup.point_count;
            d.indices = soup.indices;
            d.index_count = soup.index_count;
            if (b->shape == WGF_BODY3D_SHAPE_MESH && (d.motion != WGF_PHYSICS3D_PRIV_STATIC || d.sensor)) {
                d.shape = WGF_PHYSICS3D_PRIV_CONVEX; /* a mesh moves as its hull */
            }
            break;
        }
    }
    world_pose(actor, d.position, d.rotation);
    memcpy(d.offset, b->offset, sizeof(d.offset));
    memcpy(d.mass_offset, b->mass_offset, sizeof(d.mass_offset));
    d.mass = b->mass;
    d.friction = b->friction;
    d.restitution = b->bounce;
    d.linear_damping = b->damping[0];
    d.angular_damping = b->damping[1];
    d.layer = (uint32_t)b->layer;
    d.mask = (uint32_t)b->mask;
    d.user = (uint64_t)actor;
    if (b->type == WGF_BODY3D_TYPE_CHARACTER) {
        b->character = characters != NULL ? characters->create(&d, b->max_slope) + 1 : 0;
        b->dirty = false;
        if (b->character == 0) wgf_log_warn("wgf_physics3d: a character couldn't be created "
                                            "(more than 256, or no shape)");
        free(soup.points);
        free(soup.indices);
        note_place(b, actor);
        return;
    }
    b->id = wgf_physics3d_priv_jolt_body_create(&d);
    b->dirty = false;
    if (b->id == WGF_PHYSICS3D_PRIV_NO_BODY) {
        wgf_log_warn("wgf_physics3d: a body couldn't be created (a convex or mesh shape with no model ready under it, "
                     "or too many bodies); it is created again when its settings change");
    } else {
        if (b->moving_set) wgf_physics3d_priv_jolt_body_set_velocity(b->id, b->velocity, b->spin);
        if (b->impulse_set) wgf_physics3d_priv_jolt_body_add_impulse(b->id, b->impulse);
        if (soup.index_count >= 3) { /* retained for the debug view */
            b->edges = (float *)malloc(sizeof(float) * 9 * (size_t)(soup.index_count / 3));
            if (b->edges != NULL) {
                int t, k;
                for (t = 0; t + 2 < soup.index_count; t += 3) {
                    for (k = 0; k < 3; k++) {
                        const uint32_t i = soup.indices[t + k];
                        memcpy(&b->edges[9 * b->triangles + 3 * k], &soup.points[3 * i], sizeof(float) * 3);
                    }
                    b->triangles++;
                }
            }
        }
    }
    memcpy(b->drive, b->moving_set ? b->velocity : (const float[3]){0, 0, 0}, sizeof(b->drive));
    memcpy(b->drive_spin, b->moving_set ? b->spin : (const float[3]){0, 0, 0}, sizeof(b->drive_spin));
    b->targeted = false;
    b->moving_set = b->impulse_set = false;
    memset(b->impulse, 0, sizeof(b->impulse));
    free(soup.points);
    free(soup.indices);
    note_place(b, actor);
}

/* ---- the components, through the ecs's hooks ------------------------------------------- */

static void body_add(wgf_actor_t actor)
{
    body_t b;
    wgf_ecs_priv_record_t *record = wgf_ecs_priv_record_make(actor);
    if (record == NULL) return;
    memset(&b, 0, sizeof(b));
    b.id = WGF_PHYSICS3D_PRIV_NO_BODY;
    b.type = WGF_BODY3D_TYPE_DYNAMIC;
    b.shape = WGF_BODY3D_SHAPE_BOX;
    b.size[0] = b.size[1] = b.size[2] = 1.0f;
    b.friction = 0.5f;
    b.damping[0] = b.damping[1] = 0.05f;
    b.layer = 1;
    b.mask = 0x7FFF;
    b.step = 0.3f;
    b.max_slope = 0.8726646f; /* 50 degrees, Jolt's */
    b.dirty = true;
    wgf_ecs_priv_store_set(record->id, physics.body_id, &b);
}

static void body_remove(wgf_actor_t actor)
{
    body_t *b = body_of(actor);
    if (b == NULL) return;
    unmake_body(actor, b);
    free(b->model_named);
    b->model_named = NULL;
}

/* A scene file line's value as numbers, a comma-separated list of up to `most`: how many, -1
 * for text that isn't one. */
static int numbers_of(const char *text, double *n, int most)
{
    int count = 0;
    for (;;) {
        char *end;
        if (count == most) return -1;
        n[count++] = wgf_core_priv_parse_double(text, &end);
        if (end == text || !isfinite(n[count - 1])) return -1;
        if (*end == '\0') return count;
        if (*end != ',') return -1;
        text = end + 1;
    }
}

static const char *const types[] = {"static", "dynamic", "kinematic", "sensor", "character"};
static const char *const shapes[] = {"box", "sphere", "capsule", "convex", "mesh"};
static int word_of(const char *text, const char *const *words, int count)
{
    int i;
    for (i = 0; i < count; i++) {
        if (strcmp(text, words[i]) == 0) return i;
    }
    return -1;
}

/* What a scene file's line specified, as the keys it can have (the words' keys first). */
typedef wgf_physics3d_priv_line_key_t line_key_t; /* wgf_physics3d_priv.h's, the vehicles' lines' too */

static const line_key_t body_keys[] = {{"type", 0},
                                       {"shape", 0},
                                       {"model", 0},
                                       {"size", 3},
                                       {"radius", 1},
                                       {"height", 1},
                                       {"mass", 1},
                                       {"friction", 1},
                                       {"bounce", 1},
                                       {"damping", 2},
                                       {"collision_layer", 1},
                                       {"collision_mask", 1},
                                       {"velocity", 3},
                                       {"spin", 3},
                                       {"offset", 3},
                                       {"mass_offset", 3}};
/* `value`'s numbers as `key` accepts them, into n: how many; -1, warned, for a key the line
 * hasn't or a value it can't accept. */
static int read_value(const char *line, const line_key_t *keys, int key_count, const char *key, const char *value,
                      double *n)
{
    int i, count;
    for (i = 0; i < key_count && strcmp(keys[i].key, key) != 0; i++) {
    }
    if (i == key_count) {
        wgf_log_warn("wgf_physics3d: a %s line doesn't have a key \"%s\"", line, key);
        return -1;
    }
    if (keys[i].count == 0) return 0;
    count = numbers_of(value, n, 8);
    if (count < 1 || (keys[i].count > 0 && count != keys[i].count)) {
        wgf_log_warn("wgf_physics3d: a %s line's %s accepts %d number(s) (\"%s\")", line, key,
                     keys[i].count > 0 ? keys[i].count : 8, value);
        return -1;
    }
    return count;
}

/* A scene file's body line's setting. */
static void body_set(wgf_actor_t actor, const char *key, const char *text)
{
    body_t *b = body_of(actor);
    double n[8];
    const int count = read_value("body3d", body_keys, (int)(sizeof(body_keys) / sizeof(body_keys[0])), key, text, n);
    const float x = count > 0 ? (float)n[0] : 0.0f;
    int w;
    if (b == NULL || count < 0) return;
    if (strcmp(key, "type") == 0) {
        if ((w = word_of(text, types, 5)) >= 0) wgf_body3d_set_type(actor, (wgf_body3d_type_t)w);
        else wgf_log_warn("wgf_physics3d: a body's type is static, dynamic, kinematic, sensor, or character (\"%s\")",
                          text);
    } else if (strcmp(key, "shape") == 0) {
        if ((w = word_of(text, shapes, 5)) >= 0) {
            b->shape = w;
            b->dirty = true;
        } else {
            wgf_log_warn("wgf_physics3d: a body's shape is box, sphere, capsule, convex, or mesh (\"%s\")", text);
        }
    } else if (strcmp(key, "model") == 0) {
        free(b->model_named);
        b->model_named = NULL;
        b->model = 0;
        b->dirty = true;
        if (text[0] == '@') {
            b->model_named = (char *)malloc(strlen(text));
            if (b->model_named != NULL) strcpy(b->model_named, text + 1);
        } else if (text[0] != '\0') {
            wgf_log_warn("wgf_physics3d: a body's model is a reference to an actor, @./name for one under it (\"%s\")",
                         text);
        }
    } else if (strcmp(key, "size") == 0 && count == 3) {
        b->size[0] = (float)n[0];
        b->size[1] = (float)n[1];
        b->size[2] = (float)n[2];
        b->dirty = true;
    } else if (strcmp(key, "radius") == 0) {
        b->size[0] = x;
        b->dirty = true;
    } else if (strcmp(key, "height") == 0) {
        b->size[1] = x;
        b->dirty = true;
    } else if (strcmp(key, "mass") == 0) wgf_body3d_set_mass(actor, x);
    else if (strcmp(key, "friction") == 0) wgf_body3d_set_friction(actor, x);
    else if (strcmp(key, "bounce") == 0) wgf_body3d_set_bounce(actor, x);
    else if (strcmp(key, "damping") == 0 && count == 2) wgf_body3d_set_damping(actor, x, (float)n[1]);
    else if (strcmp(key, "collision_layer") == 0) wgf_body3d_set_collision_layer(actor, (int)x);
    else if (strcmp(key, "collision_mask") == 0) wgf_body3d_set_collision_mask(actor, (int)x);
    else if (strcmp(key, "velocity") == 0 && count == 3) wgf_body3d_set_velocity(actor, x, (float)n[1], (float)n[2]);
    else if (strcmp(key, "spin") == 0 && count == 3) wgf_body3d_set_spin(actor, x, (float)n[1], (float)n[2]);
    else if (strcmp(key, "offset") == 0) wgf_body3d_set_offset(actor, x, (float)n[1], (float)n[2]);
    else if (strcmp(key, "mass_offset") == 0) wgf_body3d_set_mass_offset(actor, x, (float)n[1], (float)n[2]);
}

static void put(char *out, size_t size, const char *format, ...)
{
    va_list args;
    const size_t used = strlen(out);
    if (used >= size) return;
    va_start(args, format);
    wgf_core_priv_vformat(out + used, size - used, format, args);
    va_end(args);
}

/* ` model="@./a/b"` for a body whose shape is read from an actor under it; nothing for any other. */
static void put_model(wgf_actor_t actor, const body_t *b, char *out, size_t size)
{
    wgf_actor_t up[64];
    int depth = 0;
    if (b->model == 0 || b->model == actor || !wgf_handle_is_alive(b->model)) return;
    for (up[0] = b->model; up[depth] != actor; depth++) {
        if (up[depth] == 0 || depth == 63) return;
        up[depth + 1] = wgf_actor_get_parent(up[depth]);
    }
    put(out, size, " model=\"@.");
    while (depth-- > 0) put(out, size, "/%s", wgf_actor_get_name(up[depth]));
    put(out, size, "\"");
}

static void body_describe(wgf_actor_t actor, char *out, size_t size)
{
    const body_t *b = body_of(actor);
    if (b == NULL) return;
    put(out, size, " type=%s shape=%s", types[b->type], shapes[b->shape]);
    put_model(actor, b, out, size);
    if (b->shape == WGF_BODY3D_SHAPE_BOX) put(out, size, " size=%.9g,%.9g,%.9g", b->size[0], b->size[1], b->size[2]);
    if (b->shape == WGF_BODY3D_SHAPE_SPHERE || b->shape == WGF_BODY3D_SHAPE_CAPSULE)
        put(out, size, " radius=%.9g", b->size[0]);
    if (b->shape == WGF_BODY3D_SHAPE_CAPSULE) put(out, size, " height=%.9g", b->size[1]);
    put(out, size, " mass=%.9g friction=%.9g bounce=%.9g damping=%.9g,%.9g collision_layer=%d collision_mask=%d",
        b->mass, b->friction, b->bounce, b->damping[0], b->damping[1], b->layer, b->mask);
    if (b->offset[0] != 0.0f || b->offset[1] != 0.0f || b->offset[2] != 0.0f) {
        put(out, size, " offset=%.9g,%.9g,%.9g", b->offset[0], b->offset[1], b->offset[2]);
    }
    if (b->mass_offset[0] != 0.0f || b->mass_offset[1] != 0.0f || b->mass_offset[2] != 0.0f) {
        put(out, size, " mass_offset=%.9g,%.9g,%.9g", b->mass_offset[0], b->mass_offset[1], b->mass_offset[2]);
    }
}

/* the components' hooks, their store ids filled as physics starts */
static wgf_ecs_priv_part_component_t body_hooks = {0, body_add, body_remove, body_set, body_describe};
/* ---- the tick ---------------------------------------------------------------------------- */

static int32_t layer_of(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->layer : 0;
}

/* Whether `a` is `b` or above it. */
static bool at_or_above(wgf_actor_t a, wgf_actor_t b)
{
    int depth;
    for (depth = 0; b != 0 && depth < 64; depth++) {
        if (a == b) return true;
        b = wgf_actor_get_parent(b);
    }
    return false;
}

/* A glTF file's tree created, or created again (the file loaded again: wgf_asset_reload): each
 * convex or mesh body over it -- on its root, above it, or under it -- created again at the next
 * tick, from the triangles the tree has now. */
static void tree_built(wgf_actor_t root)
{
    void *fields[2];
    wgf_ecs_priv_id_t entity;
    if (!physics.started) return;
    wgf_ecs_priv_store_walk(physics.bodies);
    while (wgf_ecs_priv_store_next(physics.bodies, fields, &entity)) {
        body_t *b = (body_t *)fields[0];
        const wgf_actor_t own = ((const wgf_ecs_priv_ref_t *)fields[1])->actor;
        const wgf_actor_t actor = b->model != 0 && wgf_handle_is_alive(b->model) ? b->model : own;
        if ((b->shape == WGF_BODY3D_SHAPE_CONVEX || b->shape == WGF_BODY3D_SHAPE_MESH) &&
            (at_or_above(actor, root) || at_or_above(root, actor))) {
            b->dirty = true;
        }
    }
}

/* A character's step, before the world's: placed where its actor was moved to, if it was;
 * moved by its velocity (falling while unsupported, the up part taken from where it went:
 * stopped on a ceiling, 0 on the ground); its actor set where it went, its turn preserved. */
static void step_character(wgf_actor_t actor, body_t *b, float dt)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
    float p[3], q[4], v[3], out[3];
    const int c = b->character - 1;
    if (actor_ptr == NULL || c < 0 || characters == NULL) return;
    if (!same_place(b, actor_ptr)) {
        world_pose(actor, p, q);
        characters->set_pose(c, p, q);
    }
    memcpy(v, b->velocity, sizeof(v));
    if (b->grounded && v[1] < 0.0f) v[1] = 0.0f;
    if (!b->grounded) v[1] += physics.gravity[1] * dt;
    characters->update(c, v, b->step, dt, p, out);
    b->velocity[1] = out[1];
    b->grounded = characters->ground(c, b->ground);
    if (b->grounded && b->velocity[1] < 0.0f) b->velocity[1] = 0.0f;
    world_pose(actor, v, q);
    put_actor(actor, p, q);
    note_place(b, actor);
}

/* A body stopped with its actor, or running again, as physics2d's: a disabled one is out of the
 * world; a paused one stays where it is, solid, a dynamic body as good as infinitely heavy, so its
 * contacts stay. Its velocity is retained, with what is set or pushed meanwhile, for when it runs
 * again. A character's is its own already. */
static void hold(wgf_actor_t actor, body_t *b, wgf_gfx_priv_stop_t why)
{
    const bool dynamic = b->type == WGF_BODY3D_TYPE_DYNAMIC, moves = dynamic || driven(b);
    const float still[3] = {0, 0, 0};
    float p[3], q[4];
    if (b->stopped == why) return;
    if (b->type == WGF_BODY3D_TYPE_CHARACTER) {
        if (b->character > 0 && characters != NULL) {
            if (b->stopped == WGF_GFX_PRIV_STOP_DISABLED) {
                world_pose(actor, p, q);
                characters->set_pose(b->character - 1, p, q);
                characters->set_in_world(b->character - 1, true);
                note_place(b, actor);
            }
            if (why == WGF_GFX_PRIV_STOP_DISABLED) characters->set_in_world(b->character - 1, false);
        }
        if (why == WGF_GFX_PRIV_STOP_DISABLED) b->grounded = false;
        b->stopped = why;
        return;
    }
    if (b->stopped == WGF_GFX_PRIV_STOP_NONE && moves && !b->dirty) {
        if (dynamic) {
            wgf_physics3d_priv_jolt_body_get_velocity(b->id, b->velocity, b->spin);
        } else {
            memcpy(b->velocity, b->drive, sizeof(b->velocity));
            memcpy(b->spin, b->drive_spin, sizeof(b->spin));
        }
        b->moving_set = true;
    }
    if (b->stopped == WGF_GFX_PRIV_STOP_DISABLED) { /* back, where its actor is now */
        world_pose(actor, p, q);
        wgf_physics3d_priv_jolt_body_set_pose(b->id, p, q);
        wgf_physics3d_priv_jolt_body_set_in_world(b->id, true);
        note_place(b, actor);
    } else if (b->stopped == WGF_GFX_PRIV_STOP_PAUSED && dynamic) {
        wgf_physics3d_priv_jolt_body_set_frozen(b->id, false);
    }
    b->stopped = why;
    if (why == WGF_GFX_PRIV_STOP_DISABLED) {
        wgf_physics3d_priv_jolt_body_set_in_world(b->id, false);
        return;
    }
    if (!moves) return;
    if (why == WGF_GFX_PRIV_STOP_PAUSED) {
        wgf_physics3d_priv_jolt_body_set_velocity(b->id, still, still);
        if (dynamic) wgf_physics3d_priv_jolt_body_set_frozen(b->id, true);
        return;
    }
    if (b->dirty) return; /* created again, with them */
    wgf_physics3d_priv_jolt_body_set_velocity(b->id, b->velocity, b->spin);
    if (b->impulse_set) wgf_physics3d_priv_jolt_body_add_impulse(b->id, b->impulse);
    memcpy(b->drive, b->velocity, sizeof(b->drive));
    memcpy(b->drive_spin, b->spin, sizeof(b->drive_spin));
    b->moving_set = b->impulse_set = false;
    memset(b->impulse, 0, sizeof(b->impulse));
}

static void tick(float dt)
{
    void *fields[2];
    wgf_ecs_priv_id_t entity;
    wgf_physics3d_priv_overlap_t overlaps[64];
    int n, i;
    if (wgf_core_priv_is_suspended()) return; /* the game paused (wgf_loop_set_suspended): the world doesn't step */
    physics.dt = dt;
    /* the world made to match: a body created again, one the application moved placed there, a
       kinematic one (or a sensor) moved where the game placed its actor, over the step */
    wgf_ecs_priv_store_walk(physics.bodies);
    while (wgf_ecs_priv_store_next(physics.bodies, fields, &entity)) {
        body_t *b = (body_t *)fields[0];
        const wgf_actor_t actor = ((const wgf_ecs_priv_ref_t *)fields[1])->actor;
        const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
        const wgf_gfx_priv_stop_t why = wgf_gfx_priv_actor_get_stop_in_tree(actor);
        if (actor_ptr == NULL) continue;
        if (why == WGF_GFX_PRIV_STOP_DISABLED) { /* created, or created again, once it is enabled */
            if (b->id != WGF_PHYSICS3D_PRIV_NO_BODY || b->character > 0) hold(actor, b, why);
            continue;
        }
        if (b->dirty || (b->id == WGF_PHYSICS3D_PRIV_NO_BODY && b->character == 0)) {
            if (b->dirty) make_body(actor, b);
            if (b->id != WGF_PHYSICS3D_PRIV_NO_BODY || b->character > 0) hold(actor, b, why);
            continue;
        }
        hold(actor, b, why);
        if (why == WGF_GFX_PRIV_STOP_PAUSED) { /* it stays, but for where the game places it */
            if (!same_place(b, actor_ptr)) {
                float p[3], q[4];
                world_pose(actor, p, q);
                if (b->character > 0) characters->set_pose(b->character - 1, p, q);
                else wgf_physics3d_priv_jolt_body_set_pose(b->id, p, q);
                note_place(b, actor);
            }
            continue;
        }
        if (b->type == WGF_BODY3D_TYPE_CHARACTER) {
            step_character(actor, b, dt);
            continue;
        }
        if (driven(b)) { /* by its velocity, or to where the game placed its actor, over the tick */
            if (!same_place(b, actor_ptr)) {
                world_pose(actor, b->target, b->target_rotation);
                wgf_physics3d_priv_jolt_body_move(b->id, b->target, b->target_rotation, dt);
                note_place(b, actor);
                b->targeted = true;
            }
        } else if (!same_place(b, actor_ptr)) {
            float p[3], q[4];
            world_pose(actor, p, q);
            wgf_physics3d_priv_jolt_body_set_pose(b->id, p, q);
            note_place(b, actor);
        }
    }
    if (vehicles != NULL) vehicles->before_step(); /* each created where it changed, and its driver's input given */

    wgf_physics3d_priv_jolt_step(dt);

    /* the actors set where the world placed them */
    wgf_ecs_priv_store_walk(physics.bodies);
    while (wgf_ecs_priv_store_next(physics.bodies, fields, &entity)) {
        body_t *b = (body_t *)fields[0];
        const wgf_actor_t actor = ((const wgf_ecs_priv_ref_t *)fields[1])->actor;
        float p[3], q[4];
        if (!running(b)) continue;
        if (driven(b)) {
            const bool moved = b->targeted || b->drive[0] != 0.0f || b->drive[1] != 0.0f || b->drive[2] != 0.0f ||
                               b->drive_spin[0] != 0.0f || b->drive_spin[1] != 0.0f || b->drive_spin[2] != 0.0f;
            if (b->targeted) { /* there, and the game's velocity again, for the ticks after */
                wgf_physics3d_priv_jolt_body_get_pose(b->id, p, q);
                if (memcmp(p, b->target, sizeof(p)) != 0 || memcmp(q, b->target_rotation, sizeof(q)) != 0) {
                    wgf_physics3d_priv_jolt_body_set_pose(b->id, b->target, b->target_rotation);
                }
                wgf_physics3d_priv_jolt_body_set_velocity(b->id, b->drive, b->drive_spin);
                b->targeted = false;
            }
            if (!moved) continue;
        } else if (b->type != WGF_BODY3D_TYPE_DYNAMIC) {
            continue;
        }
        wgf_physics3d_priv_jolt_body_get_pose(b->id, p, q);
        put_actor(actor, p, q);
        note_place(b, actor);
    }
    if (vehicles != NULL) vehicles->after_step(); /* their wheels set where the world turned them */

    /* the sensors' overlaps, reported to both as the ecs's triggers */
    while ((n = wgf_physics3d_priv_jolt_take_overlaps(overlaps, 64)) > 0) {
        for (i = 0; i < n; i++) {
            const wgf_actor_t sensor = (wgf_actor_t)overlaps[i].sensor, other = (wgf_actor_t)overlaps[i].other;
            const wgf_world_event_t event = overlaps[i].contact
                ? (overlaps[i].entered ? WGF_WORLD_EVENT_CONTACT_BEGIN : WGF_WORLD_EVENT_CONTACT_END)
                : (overlaps[i].entered ? WGF_WORLD_EVENT_TRIGGER_ENTER : WGF_WORLD_EVENT_TRIGGER_EXIT);
            wgf_ecs_priv_raise(event, (int)sensor, (int)other, layer_of(other));
            wgf_ecs_priv_raise(event, (int)other, (int)sensor, layer_of(sensor));
        }
    }
}

static void stop(void)
{
    if (!physics.started) return;
    wgf_ecs_priv_set_part_component(WGF_COMPONENT_BODY3D, NULL);
    wgf_ecs_priv_store_query_free(physics.bodies);
    if (vehicles != NULL) vehicles->stop();
    wgf_physics3d_priv_jolt_stop();
    memset(&physics, 0, sizeof(physics));
}

static wgf_core_priv_part_t part = {.name = "physics3d",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_PHYSICS3D,
                                    .timed = WGF_CORE_PRIV_TIMED_PHYSICS,
                                    .tick = tick,
                                    .stop = stop};

/* Physics started: the ecs's world, Jolt's, the components' hooks, the part. */
static bool start(void)
{
    wgf_ecs_priv_id_t terms[2];
    if (physics.started) return true;
    if (!enabled) {
        static bool logged;
        if (!logged) wgf_log_error("wgf_physics3d: physics isn't enabled (wgf_app_enable_physics3d)");
        logged = true;
        return false;
    }
    if (!wgf_ecs_priv_start()) return false;
    if (!wgf_physics3d_priv_jolt_start(0.0f, GRAVITY_DEFAULT, 0.0f)) {
        wgf_log_error("wgf_physics3d: couldn't start");
        return false;
    }
    physics.started = true;
    physics.gravity[1] = GRAVITY_DEFAULT;
    physics.body_id = wgf_ecs_priv_store_component(sizeof(body_t), _Alignof(body_t));
    terms[0] = physics.body_id;
    terms[1] = wgf_ecs_priv_ids()->ref;
    physics.bodies = wgf_ecs_priv_store_query(terms, 2);
    body_hooks.id = physics.body_id;
    wgf_ecs_priv_set_part_component(WGF_COMPONENT_BODY3D, &body_hooks);
    if (vehicles != NULL) vehicles->start(); /* its component, if vehicles are enabled */
    wgf_core_priv_part_install(&part);
    wgf_gfx_priv_add_model_built_hook(tree_built); /* room for it: the ecs's and physics' are all */
    return true;
}

/* ---- the calls ---------------------------------------------------------------------------- */

bool wgf_physics3d_set_gravity(float x, float y, float z)
{
    if (!start()) return false;
    physics.gravity[0] = x;
    physics.gravity[1] = y;
    physics.gravity[2] = z;
    wgf_physics3d_priv_jolt_set_gravity(x, y, z);
    return true;
}

wgf_vec3_t wgf_physics3d_get_gravity(void)
{
    return physics.started ? wgf_vec3_make(physics.gravity[0], physics.gravity[1], physics.gravity[2])
                           : wgf_vec3_make(0.0f, GRAVITY_DEFAULT, 0.0f);
}

bool wgf_body3d_set_type(wgf_actor_t actor, wgf_body3d_type_t type)
{
    body_t *b;
    if ((int)type < WGF_BODY3D_TYPE_STATIC || type > WGF_BODY3D_TYPE_CHARACTER) return false;
    if (type == WGF_BODY3D_TYPE_CHARACTER && characters == NULL) {
        wgf_log_error("wgf_body3d_set_type: characters aren't enabled (wgf_app_enable_characters)");
        return false;
    }
    if ((b = changing(actor)) == NULL) return false;
    b->type = type;
    return true;
}

wgf_body3d_type_t wgf_body3d_get_type(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? (wgf_body3d_type_t)b->type : WGF_BODY3D_TYPE_STATIC;
}

static float at_least(float value, float least)
{
    return value > least ? value : least;
}

bool wgf_body3d_set_shape(wgf_actor_t actor, wgf_body3d_shape_t shape, float x, float y, float z)
{
    body_t *b;
    if ((int)shape < WGF_BODY3D_SHAPE_BOX || shape > WGF_BODY3D_SHAPE_MESH) return false;
    if ((b = changing(actor)) == NULL) return false;
    b->shape = shape;
    b->size[0] = at_least(x, 0.01f);
    b->size[1] = at_least(y, 0.01f);
    b->size[2] = at_least(z, 0.01f);
    return true;
}

wgf_body3d_shape_t wgf_body3d_get_shape(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? (wgf_body3d_shape_t)b->shape : WGF_BODY3D_SHAPE_BOX;
}

bool wgf_body3d_set_model(wgf_actor_t actor, wgf_actor_t model)
{
    body_t *b;
    if (model != 0 && wgf_actor_get_kind(model) == WGF_ACTOR_KIND_NONE) return false;
    if ((b = changing(actor)) == NULL) return false;
    free(b->model_named);
    b->model_named = NULL;
    b->model = model;
    return true;
}

wgf_actor_t wgf_body3d_get_model(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    if (b != NULL && b->model_named != NULL) return wgf_ecs_priv_resolve_reference(actor, b->model_named);
    return b != NULL && wgf_handle_is_alive(b->model) ? b->model : 0;
}

wgf_vec3_t wgf_body3d_get_size(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? wgf_vec3_make(b->size[0], b->size[1], b->size[2]) : wgf_vec3_make(0.0f, 0.0f, 0.0f);
}

bool wgf_body3d_set_mass(wgf_actor_t actor, float kilograms)
{
    body_t *b = changing(actor);
    if (b == NULL) return false;
    b->mass = at_least(kilograms, 0.0f);
    return true;
}

float wgf_body3d_get_mass(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->mass : 0.0f;
}

/* A setting a created body accepts in place, its motion preserved; one not yet created accepts it when it is. */
static body_t *tuning(wgf_actor_t actor)
{
    if (!start()) return NULL;
    return body_of(actor);
}

static void retune(body_t *b)
{
    if (b->id != WGF_PHYSICS3D_PRIV_NO_BODY && !b->dirty) {
        wgf_physics3d_priv_jolt_body_set_material(b->id, b->friction, b->bounce, b->damping[0], b->damping[1]);
    }
}

bool wgf_body3d_set_friction(wgf_actor_t actor, float friction)
{
    body_t *b = tuning(actor);
    if (b == NULL) return false;
    b->friction = at_least(friction, 0.0f);
    retune(b);
    return true;
}

float wgf_body3d_get_friction(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->friction : 0.0f;
}

bool wgf_body3d_set_bounce(wgf_actor_t actor, float bounce)
{
    body_t *b = tuning(actor);
    if (b == NULL) return false;
    b->bounce = bounce < 0.0f ? 0.0f : (bounce > 1.0f ? 1.0f : bounce);
    retune(b);
    return true;
}

float wgf_body3d_get_bounce(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->bounce : 0.0f;
}

static float unit(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

bool wgf_body3d_set_damping(wgf_actor_t actor, float linear, float angular)
{
    body_t *b = tuning(actor);
    if (b == NULL) return false;
    b->damping[0] = unit(linear);
    b->damping[1] = unit(angular);
    retune(b);
    return true;
}

bool wgf_body3d_set_offset(wgf_actor_t actor, float x, float y, float z)
{
    body_t *b = changing(actor);
    if (b == NULL) return false;
    b->offset[0] = x;
    b->offset[1] = y;
    b->offset[2] = z;
    return true;
}

wgf_vec3_t wgf_body3d_get_offset(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? wgf_vec3_make(b->offset[0], b->offset[1], b->offset[2]) : wgf_vec3_make(0.0f, 0.0f, 0.0f);
}

bool wgf_body3d_set_mass_offset(wgf_actor_t actor, float x, float y, float z)
{
    body_t *b = changing(actor);
    if (b == NULL) return false;
    b->mass_offset[0] = x;
    b->mass_offset[1] = y;
    b->mass_offset[2] = z;
    return true;
}

wgf_vec3_t wgf_body3d_get_mass_offset(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? wgf_vec3_make(b->mass_offset[0], b->mass_offset[1], b->mass_offset[2])
                     : wgf_vec3_make(0.0f, 0.0f, 0.0f);
}

wgf_vec2_t wgf_body3d_get_damping(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? wgf_vec2_make(b->damping[0], b->damping[1]) : wgf_vec2_make(0.0f, 0.0f);
}

bool wgf_body3d_set_collision_layer(wgf_actor_t actor, int layer)
{
    body_t *b;
    if (layer < 1 || layer > 0x7FFF) return false;
    if ((b = changing(actor)) == NULL) return false;
    b->layer = layer;
    return true;
}

int wgf_body3d_get_collision_layer(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->layer : 0;
}

bool wgf_body3d_set_collision_mask(wgf_actor_t actor, int mask)
{
    body_t *b;
    if (mask < 0 || mask > 0x7FFF) return false;
    if ((b = changing(actor)) == NULL) return false;
    b->mask = mask;
    return true;
}

int wgf_body3d_get_collision_mask(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->mask : 0;
}

/* A velocity or spin: the world's body's while it runs, else retained for when it does. */
static bool set_moving(wgf_actor_t actor, const float *linear, const float *angular)
{
    body_t *b;
    if (!start() || (b = body_of(actor)) == NULL) return false;
    if (b->type == WGF_BODY3D_TYPE_CHARACTER) { /* its own, which its steps move it by */
        if (linear != NULL) memcpy(b->velocity, linear, sizeof(b->velocity));
        return true;
    }
    if (b->type == WGF_BODY3D_TYPE_STATIC) return false; /* never moves */
    if (running(b)) {
        float l[3], a[3];
        if (driven(b)) { /* its own, given back after a tick that moved it to its actor */
            if (linear != NULL) memcpy(b->drive, linear, sizeof(b->drive));
            if (angular != NULL) memcpy(b->drive_spin, angular, sizeof(b->drive_spin));
        }
        wgf_physics3d_priv_jolt_body_get_velocity(b->id, l, a);
        wgf_physics3d_priv_jolt_body_set_velocity(b->id, linear != NULL ? linear : l, angular != NULL ? angular : a);
        return true;
    }
    if (linear != NULL) memcpy(b->velocity, linear, sizeof(b->velocity));
    if (angular != NULL) memcpy(b->spin, angular, sizeof(b->spin));
    b->moving_set = true;
    return true;
}

bool wgf_body3d_set_velocity(wgf_actor_t actor, float x, float y, float z)
{
    const float v[3] = {x, y, z};
    return set_moving(actor, v, NULL);
}

bool wgf_body3d_set_spin(wgf_actor_t actor, float x, float y, float z)
{
    const float v[3] = {x, y, z};
    return set_moving(actor, NULL, v);
}

static wgf_vec3_t moving_of(wgf_actor_t actor, bool angular)
{
    const body_t *b = body_of(actor);
    float l[3] = {0, 0, 0}, a[3] = {0, 0, 0};
    if (b == NULL) return wgf_vec3_make(0.0f, 0.0f, 0.0f);
    if (b->type == WGF_BODY3D_TYPE_CHARACTER) {
        return angular ? wgf_vec3_make(0.0f, 0.0f, 0.0f)
                       : wgf_vec3_make(b->velocity[0], b->velocity[1], b->velocity[2]);
    }
    if (running(b)) {
        wgf_physics3d_priv_jolt_body_get_velocity(b->id, l, a);
    } else if (b->moving_set) {
        memcpy(l, b->velocity, sizeof(l));
        memcpy(a, b->spin, sizeof(a));
    }
    return angular ? wgf_vec3_make(a[0], a[1], a[2]) : wgf_vec3_make(l[0], l[1], l[2]);
}

wgf_vec3_t wgf_body3d_get_velocity(wgf_actor_t actor)
{
    return moving_of(actor, false);
}

wgf_vec3_t wgf_body3d_get_spin(wgf_actor_t actor)
{
    return moving_of(actor, true);
}

bool wgf_body3d_is_sleeping(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL && b->type == WGF_BODY3D_TYPE_DYNAMIC && running(b) &&
           wgf_physics3d_priv_jolt_body_is_sleeping(b->id);
}

bool wgf_body3d_add_impulse(wgf_actor_t actor, float x, float y, float z)
{
    body_t *b;
    if (!start() || (b = body_of(actor)) == NULL) return false;
    if (running(b)) {
        const float impulse[3] = {x, y, z};
        wgf_physics3d_priv_jolt_body_add_impulse(b->id, impulse);
        return true;
    }
    b->impulse[0] += x;
    b->impulse[1] += y;
    b->impulse[2] += z;
    b->impulse_set = true;
    return true;
}

/* ---- what the vehicles obtain (wgf_physics3d_priv.h) ---------------------------------------- */

bool wgf_physics3d_priv_start(void)
{
    return start();
}

bool wgf_physics3d_priv_is_started(void)
{
    return physics.started;
}

bool wgf_physics3d_priv_body_info(wgf_actor_t actor, uint32_t *id, bool *dirty, int *type)
{
    const body_t *b = body_of(actor);
    if (b == NULL) return false;
    *id = b->id;
    *dirty = b->dirty;
    *type = b->type;
    return true;
}

int wgf_physics3d_priv_read_value(const char *line, const wgf_physics3d_priv_line_key_t *keys, int key_count,
                                  const char *key, const char *value, double *n)
{
    return read_value(line, keys, key_count, key, value, n);
}

/* ---- the debug view ---------------------------------------------------------------------- */

static void line(wgf_mat4_t m, float ax, float ay, float az, float bx, float by, float bz, wgf_color_t color)
{
    const wgf_vec3_t a = wgf_mat4_transform_point(m, wgf_vec3_make(ax, ay, az));
    const wgf_vec3_t b = wgf_mat4_transform_point(m, wgf_vec3_make(bx, by, bz));
    wgf_draw_line_3d(a.x, a.y, a.z, b.x, b.y, b.z, color);
}

/* A circle of `radius` about the axis `axis` (0 x, 1 y, 2 z), centered `offset` along y. */
static void ring(wgf_mat4_t m, float radius, int axis, float offset, wgf_color_t color)
{
    int i;
    for (i = 0; i < 24; i++) {
        const float a0 = 6.2831853f * (float)i / 24.0f, a1 = 6.2831853f * (float)(i + 1) / 24.0f;
        const float c0 = radius * draw_cos(a0), s0 = radius * draw_sin(a0), c1 = radius * draw_cos(a1),
                    s1 = radius * draw_sin(a1);
        if (axis == 0) line(m, 0, c0 + offset, s0, 0, c1 + offset, s1, color);
        else if (axis == 1) line(m, c0, offset, s0, c1, offset, s1, color);
        else line(m, c0, s0 + offset, 0, c1, s1 + offset, 0, color);
    }
}

void wgf_physics3d_draw_bodies(wgf_color_t color)
{
    void *fields[2];
    wgf_ecs_priv_id_t entity;
    int i;
    if (!physics.started) return;
    wgf_ecs_priv_store_walk(physics.bodies);
    while (wgf_ecs_priv_store_next(physics.bodies, fields, &entity)) {
        const body_t *b = (const body_t *)fields[0];
        const wgf_actor_t actor = ((const wgf_ecs_priv_ref_t *)fields[1])->actor;
        float p[3], q[4];
        wgf_mat4_t m;
        const wgf_color_t c =
            b->type == WGF_BODY3D_TYPE_SENSOR ? (color & 0xFFFFFF00u) | ((color & 0xFFu) / 2u) : color;
        if (b->id == WGF_PHYSICS3D_PRIV_NO_BODY || b->stopped == WGF_GFX_PRIV_STOP_DISABLED) continue;
        wgf_physics3d_priv_jolt_body_get_pose(b->id, p, q);
        (void)actor;
        m = wgf_mat4_mul(wgf_mat4_from_trs(wgf_vec3_make(p[0], p[1], p[2]), wgf_quat_make(q[0], q[1], q[2], q[3]),
                                           wgf_vec3_make(1, 1, 1)),
                         wgf_mat4_from_trs(wgf_vec3_make(b->offset[0], b->offset[1], b->offset[2]), wgf_quat_identity(),
                                           wgf_vec3_make(1, 1, 1))); /* its shape where the offset places it */
        if (b->shape == WGF_BODY3D_SHAPE_BOX) {
            const float x = b->size[0] * 0.5f, y = b->size[1] * 0.5f, z = b->size[2] * 0.5f;
            for (i = 0; i < 4; i++) {
                const float sx = i & 1 ? x : -x, sz = i & 2 ? z : -z;
                line(m, sx, -y, sz, sx, y, sz, c); /* the uprights, then the top and bottom */
                line(m, -x, i & 1 ? y : -y, i & 2 ? z : -z, x, i & 1 ? y : -y, i & 2 ? z : -z, c);
                line(m, i & 1 ? x : -x, i & 2 ? y : -y, -z, i & 1 ? x : -x, i & 2 ? y : -y, z, c);
            }
        } else if (b->shape == WGF_BODY3D_SHAPE_SPHERE) {
            for (i = 0; i < 3; i++) ring(m, b->size[0], i, 0.0f, c);
        } else if (b->shape == WGF_BODY3D_SHAPE_CAPSULE) {
            const float r = b->size[0], half = at_least(b->size[1] * 0.5f - r, 0.0f);
            ring(m, r, 1, half, c);
            ring(m, r, 1, -half, c);
            ring(m, r, 0, 0.0f, c); /* its outline across, ends and sides */
            ring(m, r, 2, 0.0f, c);
            line(m, r, -half, 0, r, half, 0, c);
            line(m, -r, -half, 0, -r, half, 0, c);
            line(m, 0, -half, r, 0, half, r, c);
            line(m, 0, -half, -r, 0, half, -r, c);
        } else {
            for (i = 0; i < b->triangles; i++) {
                const float *t = &b->edges[9 * i];
                line(m, t[0], t[1], t[2], t[3], t[4], t[5], c);
                line(m, t[3], t[4], t[5], t[6], t[7], t[8], c);
                line(m, t[6], t[7], t[8], t[0], t[1], t[2], c);
            }
        }
    }
    if (vehicles != NULL) vehicles->draw(color, ring); /* each wheel a ring about its axle */
}

/* ------------------------------------------------------------------ queries ---- */

#define QUERY_HITS 256

/* Hits into the caller's arrays: each hit's actor, and its point, normal, and distance (7
 * floats). How many. */
static int put_hits(const wgf_physics3d_priv_hit_t *hits, int n, wgf_actor_t *actors, int count, float *out,
                    int out_count)
{
    int i;
    if (n > count) n = count;
    for (i = 0; i < n; i++) {
        actors[i] = (wgf_actor_t)hits[i].user;
        if (out != NULL && (i + 1) * 7 <= out_count) {
            float *h = &out[i * 7];
            h[0] = hits[i].point[0], h[1] = hits[i].point[1], h[2] = hits[i].point[2];
            h[3] = hits[i].normal[0], h[4] = hits[i].normal[1], h[5] = hits[i].normal[2];
            h[6] = hits[i].distance;
        }
    }
    return n;
}

int wgf_physics3d_cast_ray(float x, float y, float z, float dx, float dy, float dz, float distance, int mask,
                         wgf_actor_t *actors, int count, float *hits, int hits_count)
{
    static wgf_physics3d_priv_hit_t found[QUERY_HITS];
    const float origin[3] = {x, y, z}, direction[3] = {dx, dy, dz};
    int n;
    if (actors == NULL || count <= 0 || !start()) return 0;
    n = wgf_physics3d_priv_jolt_cast_ray(origin, direction, distance, (uint32_t)mask, found,
                                         count < QUERY_HITS ? count : QUERY_HITS);
    return put_hits(found, n, actors, count, hits, hits_count);
}

int wgf_physics3d_cast_sphere(float x, float y, float z, float radius, float dx, float dy, float dz, float distance,
                            int mask, wgf_actor_t *actors, int count, float *hits, int hits_count)
{
    static wgf_physics3d_priv_hit_t found[QUERY_HITS];
    const float origin[3] = {x, y, z}, direction[3] = {dx, dy, dz}, size[3] = {radius, radius, radius};
    int n;
    if (actors == NULL || count <= 0 || !(radius > 0.0f) || !start()) return 0;
    n = wgf_physics3d_priv_jolt_cast_shape(WGF_PHYSICS3D_PRIV_SPHERE, size, origin, direction, distance, (uint32_t)mask,
                                           found, count < QUERY_HITS ? count : QUERY_HITS);
    return put_hits(found, n, actors, count, hits, hits_count);
}

static int put_actors(const uint64_t *found, int n, wgf_actor_t *actors)
{
    int i;
    for (i = 0; i < n; i++) actors[i] = (wgf_actor_t)found[i];
    return n;
}

int wgf_physics3d_overlap_sphere(float x, float y, float z, float radius, int mask, wgf_actor_t *actors, int count)
{
    static uint64_t found[QUERY_HITS];
    const float center[3] = {x, y, z}, size[3] = {radius, radius, radius};
    if (actors == NULL || count <= 0 || !(radius > 0.0f) || !start()) return 0;
    return put_actors(found,
                      wgf_physics3d_priv_jolt_overlap(WGF_PHYSICS3D_PRIV_SPHERE, size, center, (uint32_t)mask, found,
                                                      count < QUERY_HITS ? count : QUERY_HITS),
                      actors);
}

int wgf_physics3d_overlap_box(float x, float y, float z, float width, float height, float depth, int mask,
                            wgf_actor_t *actors, int count)
{
    static uint64_t found[QUERY_HITS];
    const float center[3] = {x, y, z}, size[3] = {width * 0.5f, height * 0.5f, depth * 0.5f};
    if (actors == NULL || count <= 0 || !(width > 0.0f && height > 0.0f && depth > 0.0f) || !start()) return 0;
    return put_actors(found,
                      wgf_physics3d_priv_jolt_overlap(WGF_PHYSICS3D_PRIV_BOX, size, center, (uint32_t)mask, found,
                                                      count < QUERY_HITS ? count : QUERY_HITS),
                      actors);
}

/* ---------------------------------------------------------------- characters ---- */

bool wgf_body3d_is_grounded(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL && b->type == WGF_BODY3D_TYPE_CHARACTER && b->grounded;
}

wgf_vec3_t wgf_body3d_get_ground_normal(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    if (b == NULL || b->type != WGF_BODY3D_TYPE_CHARACTER || !b->grounded) return wgf_vec3_make(0.0f, 0.0f, 0.0f);
    return wgf_vec3_make(b->ground[0], b->ground[1], b->ground[2]);
}

bool wgf_body3d_set_step_height(wgf_actor_t actor, float height)
{
    body_t *b;
    if (!isfinite(height) || height < 0.0f || !start() || (b = body_of(actor)) == NULL) return false;
    b->step = height;
    return true;
}

float wgf_body3d_get_step_height(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->step : 0.0f;
}

bool wgf_body3d_set_max_slope(wgf_actor_t actor, float radians)
{
    body_t *b;
    if (!isfinite(radians) || radians < 0.0f || radians > 1.5707964f) return false;
    if ((b = changing(actor)) == NULL) return false;
    b->max_slope = radians;
    return true;
}

float wgf_body3d_get_max_slope(wgf_actor_t actor)
{
    const body_t *b = body_of(actor);
    return b != NULL ? b->max_slope : 0.0f;
}
