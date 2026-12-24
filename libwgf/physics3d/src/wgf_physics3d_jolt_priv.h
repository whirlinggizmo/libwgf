#ifndef WGF_PHYSICS3D_JOLT_PRIV_H
#define WGF_PHYSICS3D_JOLT_PRIV_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* physics3d's way into Jolt (wgf_physics3d_jolt.cpp): the calls physics3d makes, and no
 * more, in C, so C++ stays in that one file and a header outside it doesn't name Jolt (SPEC.md).
 * A body is Jolt's body id; 0xFFFFFFFF none. One world, stepped on the calling thread
 * (one thread on the web, the same everywhere for determinism), with Jolt's cross-platform
 * determinism on: the same steps produce the same bits on every target. */

#define WGF_PHYSICS3D_PRIV_NO_BODY 0xFFFFFFFFu

typedef enum wgf_physics3d_priv_motion_t {
    WGF_PHYSICS3D_PRIV_STATIC = 0,
    WGF_PHYSICS3D_PRIV_DYNAMIC = 1,
    WGF_PHYSICS3D_PRIV_KINEMATIC = 2
} wgf_physics3d_priv_motion_t;

typedef enum wgf_physics3d_priv_shape_t {
    WGF_PHYSICS3D_PRIV_BOX = 0,     /* half extents in size[0..2] */
    WGF_PHYSICS3D_PRIV_SPHERE = 1,  /* radius in size[0] */
    WGF_PHYSICS3D_PRIV_CAPSULE = 2, /* radius in size[0], the cylinder's half height in size[1] */
    WGF_PHYSICS3D_PRIV_CONVEX = 3,  /* the hull of points */
    WGF_PHYSICS3D_PRIV_MESH = 4     /* triangles: points and indices (a static's) */
} wgf_physics3d_priv_shape_t;

typedef struct wgf_physics3d_priv_body_desc_t {
    wgf_physics3d_priv_motion_t motion;
    bool sensor;
    wgf_physics3d_priv_shape_t shape;
    float size[3];
    const float *points; /* x, y, z each, point_count of them, in the body's space */
    int point_count;
    const uint32_t *indices; /* three a triangle */
    int index_count;
    float position[3];
    float rotation[4]; /* x, y, z, w */
    float offset[3];      /* the shape's center from the body's origin */
    float mass_offset[3]; /* its center of mass from the shape's own */
    float mass;        /* kg; 0 for the shape's own from a density of 1000 */
    float friction, restitution, linear_damping, angular_damping;
    uint32_t layer, mask; /* 15 bits each: a pair meets when either one's layer is in the other's mask */
    uint64_t user;        /* the actor */
} wgf_physics3d_priv_body_desc_t;

/* The world, with its gravity; false when it couldn't be created (logged). Started once. */
bool wgf_physics3d_priv_jolt_start(float gx, float gy, float gz);
void wgf_physics3d_priv_jolt_stop(void);
void wgf_physics3d_priv_jolt_set_gravity(float gx, float gy, float gz);

uint32_t wgf_physics3d_priv_jolt_body_create(const wgf_physics3d_priv_body_desc_t *desc);
void wgf_physics3d_priv_jolt_body_destroy(uint32_t body);

/* Taken out of the world, its overlaps and contacts ended and what rested on it woken, or put back;
 * out of it, it retains all but its velocity. And a dynamic body frozen where it is, solid: as good as
 * infinitely heavy, without gravity; or as it was again, and awake. */
void wgf_physics3d_priv_jolt_body_set_in_world(uint32_t body, bool in_world);
void wgf_physics3d_priv_jolt_body_set_frozen(uint32_t body, bool frozen);

/* Where it is, and turned (x, y, z, w); set teleports it (waking it), move takes a
 * kinematic one there over the next step. */
void wgf_physics3d_priv_jolt_body_get_pose(uint32_t body, float position[3], float rotation[4]);
void wgf_physics3d_priv_jolt_body_set_pose(uint32_t body, const float position[3], const float rotation[4]);
void wgf_physics3d_priv_jolt_body_move(uint32_t body, const float position[3], const float rotation[4], float dt);
void wgf_physics3d_priv_jolt_body_get_velocity(uint32_t body, float linear[3], float angular[3]);
void wgf_physics3d_priv_jolt_body_set_velocity(uint32_t body, const float linear[3], const float angular[3]);
void wgf_physics3d_priv_jolt_body_add_impulse(uint32_t body, const float impulse[3]);
/* Whether it is asleep: in the world, and not simulated. */
bool wgf_physics3d_priv_jolt_body_is_sleeping(uint32_t body);
/* Its friction, bounce, and damping changed in place, its motion preserved. */
void wgf_physics3d_priv_jolt_body_set_material(uint32_t body, float friction, float restitution, float linear_damping,
                                              float angular_damping);
bool wgf_physics3d_priv_jolt_body_is_active(uint32_t body);

/* One step of `dt`, then the sensors' overlaps as they changed in it: each a sensor and the
 * body it began (entered) or stopped (left) overlapping, counted per pair of bodies so a
 * many-part shape enters once; taken by the caller after the step. */
void wgf_physics3d_priv_jolt_step(float dt);
typedef struct wgf_physics3d_priv_overlap_t {
    bool entered;
    bool contact;           /* two solid bodies touching (one moving), not a sensor's overlap */
    uint64_t sensor, other; /* their users (a contact's two, in either order) */
} wgf_physics3d_priv_overlap_t;
int wgf_physics3d_priv_jolt_take_overlaps(wgf_physics3d_priv_overlap_t *out, int count);

/* Queries of the world as it is, meeting bodies whose layer is in `mask` and no sensor: a
 * ray and a shape (a sphere of radius size[0], or a box of half extents `size`) swept from
 * `origin` along `direction` for `distance`, their hits nearest first, a body once; and the
 * bodies overlapping a shape at `center`, by their users. How many, up to `count`. */
typedef struct wgf_physics3d_priv_hit_t {
    uint64_t user;
    float point[3], normal[3], distance;
} wgf_physics3d_priv_hit_t;
int wgf_physics3d_priv_jolt_cast_ray(const float origin[3], const float direction[3], float distance, uint32_t mask,
                                     wgf_physics3d_priv_hit_t *out, int count);
int wgf_physics3d_priv_jolt_cast_shape(int shape, const float size[3], const float origin[3], const float direction[3],
                                       float distance, uint32_t mask, wgf_physics3d_priv_hit_t *out, int count);
int wgf_physics3d_priv_jolt_overlap(int shape, const float size[3], const float center[3], uint32_t mask, uint64_t *out,
                                    int count);

/* A character (Jolt's CharacterVirtual): a shape moved by the application, sliding along what
 * it meets, with a body of its shape in the world so rays, sensors, and queries find it.
 * An index from 0, or -1. update moves it by `velocity` over dt, climbing steps up to
 * `step` and kept on the floor going down them, and returns where it went and its velocity
 * after; ground is whether it stands on ground it can walk on, and that ground's normal. */
int wgf_physics3d_priv_jolt_character_create(const wgf_physics3d_priv_body_desc_t *desc, float max_slope);
void wgf_physics3d_priv_jolt_character_destroy(int character);
void wgf_physics3d_priv_jolt_character_update(int character, const float velocity[3], float step, float dt,
                                              float position[3], float out_velocity[3]);
void wgf_physics3d_priv_jolt_character_set_pose(int character, const float position[3], const float rotation[4]);
bool wgf_physics3d_priv_jolt_character_ground(int character, float normal[3]);
void wgf_physics3d_priv_jolt_character_set_in_world(int character, bool in_world); /* its body */

/* A wheeled vehicle on a dynamic body: wheels at points in its space (+y up, +z forward),
 * the first pair steering, driven by axle per `drive` (0 front, 1 rear, 2 both). */
typedef struct wgf_physics3d_priv_vehicle_desc_t {
    int wheel_count;     /* up to 8, in left/right pairs, front first */
    float wheels[8][3];  /* each wheel's attachment, in the body's space */
    float radius, width;
    float suspension, frequency, damping; /* travel (m), spring (Hz), damping ratio */
    float max_steer;                      /* radians */
    float grip;                           /* tire friction, 1 normal */
    float anti_roll;                      /* each axle's anti-roll bar, N/m; 0 none */
    float engine_torque, max_rpm;
    float gears[8];
    int gear_count;
    int drive;
} wgf_physics3d_priv_vehicle_desc_t;

/* A vehicle: an index from 0, or -1. */
int wgf_physics3d_priv_jolt_vehicle_create(uint32_t body, const wgf_physics3d_priv_vehicle_desc_t *desc);
void wgf_physics3d_priv_jolt_vehicle_destroy(int vehicle);
/* Stopped with its body, its wheels and engine as they are, or running again. */
void wgf_physics3d_priv_jolt_vehicle_set_running(int vehicle, bool running);
void wgf_physics3d_priv_jolt_vehicle_set_input(int vehicle, float forward, float right, float brake, float hand_brake);
float wgf_physics3d_priv_jolt_vehicle_get_rpm(int vehicle);
int wgf_physics3d_priv_jolt_vehicle_get_gear(int vehicle);
void wgf_physics3d_priv_jolt_vehicle_set_anti_roll(int vehicle, float stiffness);
/* A wheel: how hard its tire works, as a share of its grip's peak (below 1 gripping, 1 at
 * its limit, above it sliding; the larger of along and across), and its transform in the
 * body's space (position, and rotation x, y, z, w: steered and spun). */
float wgf_physics3d_priv_jolt_vehicle_get_slip(int vehicle, int wheel);
void wgf_physics3d_priv_jolt_vehicle_get_wheel(int vehicle, int wheel, float position[3], float rotation[4]);
/* Its wheels, engine, and gearbox to rest. */
void wgf_physics3d_priv_jolt_vehicle_reset(int vehicle);

#ifdef __cplusplus
}
#endif

#endif
