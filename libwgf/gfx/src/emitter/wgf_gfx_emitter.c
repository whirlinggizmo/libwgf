#include "emitter/wgf_gfx_emitter_priv.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "layer/wgf_gfx_fog_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "texture/wgf_gfx_texture_priv.h"
#include "wgf_core_load_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_light.h"
#include "wgf_log.h"
#include "wgf_rng.h"

/* the shader's sources and reflection for the build's backend; a headless build's dummy
   backend accepts the GL one, which it only checks the layout of */
#if defined(SOKOL_DUMMY_BACKEND) && !defined(SOKOL_GLCORE)
#define SOKOL_GLCORE
#endif
#include "shaders/wgf_gfx_particle.glsl.h"
#include "wgf_math_draw_trig_priv.h"
#include "wgf_gfx_enable_priv.h"

/* Particle emitters, libwgt's (wgrender's wgr_emitter.c, its docs/PLAN-sprites.md, steps 4
 * and 5): stateless particles simulated on the GPU. A particle is written once, at birth,
 * and vs_particle works out where it is, how big, what color, and how turned from its age;
 * the CPU only spawns, and drops the dead from the front of each emitter's ring. Each
 * emitter draws with one instanced draw of its live window, copied into the frame's
 * particle buffer: on a 2D layer, a command among the frame's immediate mode
 * (wgf_gfx_render_commands.c); on a 3D layer, an item of its draw (wgf_gfx_layer3d.c).
 *
 * libwgf's own: an emitter's velocity is turned by its actor's world rotation (milestone
 * 1's 2D emitter's, a ship's exhaust leaving its back); its default seed is drawn from
 * the global generator, so an autopilot run's particles are its seed's; with no texture it draws
 * white squares; and an emitter can end its actor once it doesn't have anything left to show, and
 * allow its particles to finish when it is destroyed (FRICTION.md: Asteroids' explosions). The
 * part is installed by the first emitter, so an application with none doesn't link any of it. */

#define DEFAULT_MAX 1024
#define REBASE_SECONDS 4096.0f /* the shader's time is a float: keep it small */
#define PARTICLES_INITIAL 1024
#define DRAWS_INITIAL 16
#define EMITTERS_INITIAL 16
#define TAU 6.28318530718f
#define LIGHTS 16 /* a lit emitter's (the shader's arrays) */
#define BOUNDS_LOOKED_AT 256 /* of its particles, for the box its lights are picked by */

/* One emitter's draw this frame. */
typedef struct particle_draw_t {
    int pipeline;
    uint32_t view, sampler;
    int first, count; /* its particles in the frame's buffer */
    particle_params_t params;
    particle_light_t light; /* zeros: unlit */
} particle_draw_t;

enum {
    PIPELINE_3D_OPAQUE, /* opaque and masked: depth written */
    PIPELINE_3D_BLEND,  /* blended and added: depth tested, not written */
    PIPELINE_3D_ADD,
    PIPELINE_2D_OPAQUE, /* 2D: no depth */
    PIPELINE_2D_BLEND,
    PIPELINE_2D_ADD,
    PIPELINE_COUNT
};

/* A lingering emitter's particles, its actor destroyed: made an actor of its own again at
 * the next update, under the layer it was on, where it was. */
typedef struct lingering_t {
    wgf_gfx_priv_emitter_t *emitter;
    wgf_actor_t root;
} lingering_t;

static struct {
    bool ready;
    sg_shader shader;
    sg_pipeline pipelines[PIPELINE_COUNT];
    sg_buffer quad;
    sg_buffer buffer;
    int buffer_capacity;
    sg_image white_image; /* what an emitter with no texture draws */
    sg_view white_view;
    sg_sampler white_sampler;
    wgf_gfx_priv_particle_t *particles; /* the frame's, for all emitters */
    int particle_count, particle_capacity;
    particle_draw_t *draws;
    int draw_count, draw_capacity;
    int last_draw_count; /* the last ended frame's */
    wgf_actor_t *emitters; /* every emitter actor, to update */
    wgf_actor_t *roots;    /* the layer each was under at the last update (0: none) */
    int emitter_count, emitter_capacity;
    lingering_t *lingering;
    int lingering_count, lingering_capacity;
} px;

static bool reserve(void **items, int *capacity, int wanted, size_t item_size, int initial)
{
    int grown = *capacity > 0 ? *capacity : initial;
    void *moved;
    if (wanted <= *capacity) return true;
    while (grown < wanted) grown *= 2;
    moved = realloc(*items, item_size * (size_t)grown);
    if (moved == NULL) {
        wgf_log_error("wgf_gfx_emitter: out of memory");
        return false;
    }
    *items = moved;
    *capacity = grown;
    return true;
}

/* -------------------------------------------------------------- random ---- */

static float random01(wgf_gfx_priv_emitter_t *e)
{
    uint32_t x = e->rng; /* xorshift32 */
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    e->rng = x;
    return (float)(x >> 8) / 16777216.0f;
}

static float random_between(wgf_gfx_priv_emitter_t *e, float a, float b)
{
    return a + (b - a) * random01(e);
}

static float signed_random(wgf_gfx_priv_emitter_t *e)
{
    return random01(e) * 2.0f - 1.0f;
}

/* A number 0..1 from the generator's state, without moving it on (a particle's pulse
 * phase): the particles of a seed set before pulses were added stay as they were. */
static float hashed01(const wgf_gfx_priv_emitter_t *e)
{
    uint32_t x = e->rng ^ 0x9E3779B9u; /* lowbias32 */
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return (float)(x >> 8) / 16777216.0f;
}

/* ------------------------------------------------------------ spawning ---- */

/* A velocity for a new particle: the emitter's, turned within its spread and scaled
 * within its speed variance, then turned as its actor is. */
static wgf_vec3_t birth_velocity(wgf_gfx_priv_emitter_t *e)
{
    const wgf_vec3_t v = e->velocity;
    const float length = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    float speed;
    wgf_vec3_t dir;

    if (length <= 0.0f) return wgf_vec3_make(0, 0, 0);
    speed = length * fmaxf(0.0f, 1.0f + e->speed_variance * signed_random(e));
    if (e->two_d) { /* turned up to `spread` either way */
        const float angle = draw_atan2(v.y, v.x) + e->spread * signed_random(e);
        const wgf_vec2_t turn = draw_cos_sin(angle);
        dir = wgf_vec3_make(turn.x, turn.y, 0.0f);
    } else {
        dir = wgf_vec3_make(v.x / length, v.y / length, v.z / length);
        if (e->spread > 0.0f) { /* uniformly within a cone around the direction */
            const float cos_theta = 1.0f - random01(e) * (1.0f - draw_cos(fminf(e->spread, 3.14159265f)));
            const float sin_theta = sqrtf(fmaxf(0.0f, 1.0f - cos_theta * cos_theta));
            const float phi = TAU * random01(e);
            const wgf_vec3_t helper = fabsf(dir.y) < 0.99f ? wgf_vec3_make(0, 1, 0) : wgf_vec3_make(1, 0, 0);
            const wgf_vec3_t u = wgf_vec3_normalize(wgf_vec3_cross(helper, dir));
            const wgf_vec3_t w = wgf_vec3_cross(dir, u);
            const wgf_vec2_t around = draw_cos_sin(phi);
            dir = wgf_vec3_make(dir.x * cos_theta + (u.x * around.x + w.x * around.y) * sin_theta,
                                dir.y * cos_theta + (u.y * around.x + w.y * around.y) * sin_theta,
                                dir.z * cos_theta + (u.z * around.x + w.z * around.y) * sin_theta);
        }
    }
    return wgf_vec3_scale(wgf_mat4_transform_direction(e->turn, dir), speed);
}

/* Where in the spawn shape, from its middle, turned as its actor is: evenly within the ellipsoid (ellipse), or
 * within the box; with a shell, evenly on its surface (outline). Only the sizes above 0 are the shape's own
 * dimensions: with one at 0 it is flat, and with two a line, whose ends are its shell. `velocity` gains the
 * speed along the normal there: the surface's, or that of the same shape through the point; any way at a point. */
static wgf_vec3_t spawn_offset(wgf_gfx_priv_emitter_t *e, wgf_vec3_t *velocity)
{
    const bool ellipsoid = e->ellipsoid.x > 0.0f || e->ellipsoid.y > 0.0f || e->ellipsoid.z > 0.0f;
    const wgf_vec3_t of = ellipsoid ? e->ellipsoid : e->box;
    const float size[3] = {of.x, of.y, of.z};
    float at[3], normal[3] = {0.0f, 0.0f, 0.0f}, across[3]; /* across: 1 over a size, as a face's area goes by */
    float most = 0.0f, total = 0.0f;
    int axes[3] = {0, 1, 2}, count = 0, k, i;
    for (k = 0; k < 3; k++) {
        if (!(size[k] > 0.0f)) continue;
        across[count] = 1.0f / size[k];
        most = fmaxf(most, across[count]);
        total += across[count];
        axes[count++] = k;
    }
    if (ellipsoid || (count == 0 && e->normal_speed != 0.0f)) {
        const int n = count > 0 ? count : e->two_d ? 2 : 3;
        float out = 1.0f, square;
        int tries = 0;
        do {
            const wgf_vec2_t around = draw_cos_sin(TAU * random01(e));
            const float z = n == 3 ? signed_random(e) : 0.0f, ring = sqrtf(fmaxf(0.0f, 1.0f - z * z));
            const float way[3] = {n == 1 ? copysignf(1.0f, around.x) : around.x * ring, around.y * ring, z};
            at[0] = at[1] = at[2] = square = 0.0f;
            for (i = 0; i < n; i++) {
                k = axes[i];
                at[k] = way[i] * size[k];
                normal[k] = count > 0 ? way[i] * across[i] : way[i];
                square += normal[k] * normal[k];
            }
            /* a sphere's points stretched into an ellipsoid's are closest where it is stretched least: as many
               are drawn again there, so that they are even over its surface (a sphere's are) */
        } while (e->shell && n > 1 && total < most * (float)n && ++tries < 16 && random01(e) * most > sqrtf(square));
        if (!e->shell) out = n == 3 ? cbrtf(random01(e)) : n == 2 ? sqrtf(random01(e)) : random01(e);
        for (k = 0; k < 3; k++) at[k] *= out;
    } else {
        int face = 0;
        for (k = 0; k < 3; k++) at[k] = size[k] * signed_random(e);
        if (e->shell && count > 0) { /* on a face picked by its area, either side (helix-raylib's) */
            float pick = random01(e) * total;
            for (i = 0; i < count - 1 && pick >= across[i]; i++) pick -= across[i];
            at[axes[i]] = (random01(e) < 0.5f ? -1.0f : 1.0f) * size[axes[i]];
        }
        for (i = 1; i < count; i++) { /* the face it is on, or nearest to, by the sizes */
            if (fabsf(at[axes[i]]) * across[i] > fabsf(at[axes[face]]) * across[face]) face = i;
        }
        normal[axes[face]] = copysignf(1.0f, at[axes[face]]);
    }
    if (e->normal_speed != 0.0f) { /* drawn only for one, so a seed's particles without it stay as they were */
        const wgf_vec3_t way = wgf_vec3_normalize(wgf_vec3_make(normal[0], normal[1], normal[2]));
        const float speed = e->normal_speed * (1.0f + e->normal_variance * signed_random(e));
        *velocity = wgf_vec3_add(*velocity, wgf_vec3_scale(wgf_mat4_transform_direction(e->turn, way), speed));
    }
    return wgf_mat4_transform_direction(e->turn, wgf_vec3_make(at[0], at[1], at[2]));
}

/* The axis a new particle orbits: the emitter's velocity's direction, turned as its actor
 * is (up, turned, when it doesn't have one); on a 2D layer, +z, so clockwise on screen. */
static wgf_vec3_t orbit_axis(const wgf_gfx_priv_emitter_t *e)
{
    const wgf_vec3_t v = e->velocity;
    const float length = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    const wgf_vec3_t along = length > 0.0f ? wgf_vec3_scale(v, 1.0f / length) : wgf_vec3_make(0, 1, 0);
    if (e->two_d) return wgf_vec3_make(0.0f, 0.0f, 1.0f);
    return wgf_vec3_normalize(wgf_mat4_transform_direction(e->turn, along));
}

/* `a` times `b`, a channel at a time, as the shader multiplies colors. */
static wgf_color_t times(wgf_color_t a, wgf_color_t b)
{
    return wgf_color_make((uint8_t)((wgf_color_get_red(a) * wgf_color_get_red(b) + 127) / 255),
                          (uint8_t)((wgf_color_get_green(a) * wgf_color_get_green(b) + 127) / 255),
                          (uint8_t)((wgf_color_get_blue(a) * wgf_color_get_blue(b) + 127) / 255),
                          (uint8_t)((wgf_color_get_alpha(a) * wgf_color_get_alpha(b) + 127) / 255));
}

static uint8_t between(int a, int b, float f)
{
    return (uint8_t)((float)a + ((float)b - (float)a) * f + 0.5f);
}

/* A particle's color at birth: the birth color, times its palette's, picked by `random`
 * (0..1): one of the colors, or with blending a point along them, each blended into the
 * next, evenly spaced. */
static wgf_color_t birth_tint(const wgf_gfx_priv_emitter_t *e, float random)
{
    wgf_color_t pick;
    if (e->palette_count == 0) return e->birth_color;
    if (e->palette_blend && e->palette_count > 1) {
        const float along = random * (float)(e->palette_count - 1);
        const int i = (int)along < e->palette_count - 1 ? (int)along : e->palette_count - 2;
        const float f = along - (float)i;
        const wgf_color_t a = e->palette[i], b = e->palette[i + 1];
        pick = wgf_color_make(between(wgf_color_get_red(a), wgf_color_get_red(b), f),
                              between(wgf_color_get_green(a), wgf_color_get_green(b), f),
                              between(wgf_color_get_blue(a), wgf_color_get_blue(b), f),
                              between(wgf_color_get_alpha(a), wgf_color_get_alpha(b), f));
    } else {
        const int i = (int)(random * (float)e->palette_count);
        pick = e->palette[i < e->palette_count - 1 ? i : e->palette_count - 1];
    }
    return times(e->birth_color, pick);
}

/* A new particle, born at `when` on the emitter's clock around `at` (replacing the oldest
 * when the ring is full). */
static void spawn(wgf_gfx_priv_emitter_t *e, float when, wgf_vec3_t at)
{
    wgf_vec3_t v = birth_velocity(e);
    const wgf_vec3_t offset = spawn_offset(e, &v);
    /* in local space, particles move with the emitter: its motion isn't thrown in too */
    const wgf_vec3_t moving = wgf_vec3_scale(e->movement_velocity, e->local ? 0.0f : e->inherit);
    wgf_gfx_priv_particle_t *p = &e->ring[e->next];
    wgf_vec3_t axis;

    p->born[0] = at.x + offset.x;
    p->born[1] = at.y + offset.y;
    p->born[2] = e->two_d ? 0.0f : at.z + offset.z;
    p->born[3] = when;
    p->motion[0] = v.x + moving.x;
    p->motion[1] = v.y + moving.y;
    p->motion[2] = e->two_d ? 0.0f : v.z + moving.z;
    p->motion[3] = random_between(e, e->life_min, e->life_max);
    p->shape[0] = fmaxf(0.0f, 1.0f + e->size_variance * signed_random(e));
    p->shape[1] = random_between(e, e->spin_min, e->spin_max);
    p->shape[2] = TAU * random01(e);
    p->shape[3] = random01(e);
    {
        const wgf_color_t tint = birth_tint(e, p->shape[3]);
        p->tint[0] = (uint8_t)wgf_color_get_red(tint);
        p->tint[1] = (uint8_t)wgf_color_get_green(tint);
        p->tint[2] = (uint8_t)wgf_color_get_blue(tint);
        p->tint[3] = (uint8_t)wgf_color_get_alpha(tint);
    }
    /* a drawn orbit only for a range, so a seed's particles without one stay as they were */
    p->origin[0] = at.x;
    p->origin[1] = at.y;
    p->origin[2] = e->two_d ? 0.0f : at.z;
    p->origin[3] = e->orbit_min == e->orbit_max ? e->orbit_min : random_between(e, e->orbit_min, e->orbit_max);
    axis = orbit_axis(e);
    p->axis[0] = axis.x;
    p->axis[1] = axis.y;
    p->axis[2] = axis.z;
    p->axis[3] = hashed01(e);
    e->next = (e->next + 1) % e->max;
    if (e->live < e->max) e->live++;
    e->emitted = true;
}

static int oldest(const wgf_gfx_priv_emitter_t *e)
{
    return (e->next - e->live + e->max) % e->max;
}

/* Drop particles from the old end of the window once they can't be alive. */
static void retire(wgf_gfx_priv_emitter_t *e)
{
    while (e->live > 0) {
        const wgf_gfx_priv_particle_t *p = &e->ring[oldest(e)];
        if (e->time - p->born[3] < p->motion[3]) break;
        e->live--;
    }
}

/* A move is spread over the next update (steady spawns along the way, velocity to
 * inherit); a skipped trail, or the first position, isn't a move. wgrender's move_to. */
static void move_to(wgf_gfx_priv_emitter_t *e, wgf_vec3_t position)
{
    e->position = position;
    if (e->skip_trail || !e->placed) {
        e->previous = position;
        e->movement_velocity = wgf_vec3_make(0, 0, 0);
    }
    e->skip_trail = false;
    e->placed = true;
}

static void update_emitter(wgf_gfx_priv_emitter_t *e, float dt)
{
    const wgf_vec3_t from = e->previous;
    const wgf_vec3_t moved = wgf_vec3_sub(e->position, from);
    int due, k;

    e->time += dt;
    if (e->time > REBASE_SECONDS) { /* keep the clock small for the shader's floats */
        int i, at;
        for (i = 0, at = oldest(e); i < e->live; i++, at = (at + 1) % e->max) e->ring[at].born[3] -= REBASE_SECONDS;
        e->time -= REBASE_SECONDS;
    }
    retire(e);
    /* the move was made after the last update, in a frame of that update's length (the game
       moves things by the frame's time): how fast it went is over that, not this */
    e->previous = e->position;
    if (e->last_dt > 0.0f) e->movement_velocity = wgf_vec3_scale(moved, 1.0f / e->last_dt);
    e->last_dt = dt;
    if (!e->emitting || e->rate <= 0.0f || dt <= 0.0f) {
        e->owed = 0.0f;
        return;
    }
    e->owed += e->rate * dt;
    due = (int)e->owed;
    e->owed -= (float)due;
    if (due > e->max) due = e->max;
    /* spread over the frame, in time and along the way the emitter moved, so a steady
       stream doesn't come in clumps */
    for (k = 0; k < due; k++) {
        const float along = (float)(k + 1) / (float)due;
        spawn(e, e->time - dt * (1.0f - along), wgf_vec3_add(from, wgf_vec3_scale(moved, along)));
    }
}

/* The top of `actor`'s tree: its layer, when it is on one. */
static wgf_actor_t root_of(wgf_actor_t actor)
{
    wgf_actor_t parent;
    while ((parent = wgf_actor_get_parent(actor)) != 0) actor = parent;
    return actor;
}

wgf_gfx_priv_emitter_t *wgf_gfx_priv_emitter_place(wgf_actor_t actor)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
    wgf_gfx_priv_emitter_t *e;
    wgf_mat4_t world;
    wgf_vec3_t position, scale;
    int c;
    if (actor_ptr == NULL) return NULL;
    e = actor_ptr->as.emitter;
    world = wgf_gfx_priv_actor_get_world_matrix(actor);
    position = wgf_mat4_get_translation(world);
    if (e->two_d) position.z = 0.0f;
    /* its turn alone: the world matrix's columns made unit length, no translation */
    scale = wgf_mat4_get_scale(world);
    for (c = 0; c < 3; c++) {
        const float s = c == 0 ? scale.x : c == 1 ? scale.y : scale.z;
        int r;
        for (r = 0; r < 3; r++) world.m[c * 4 + r] = s != 0.0f ? world.m[c * 4 + r] / s : (c == r ? 1.0f : 0.0f);
    }
    world.m[12] = world.m[13] = world.m[14] = 0.0f;
    e->turn = world;
    move_to(e, position);
    return e;
}

/* An emitter that ends its actor: nothing left to emit, and its last particle gone. */
static bool finished(const wgf_gfx_priv_emitter_t *e)
{
    return e->ending && e->emitted && (!e->emitting || e->rate <= 0.0f) && wgf_gfx_priv_emitter_count_alive(e) == 0;
}

static void adopt_lingering(void);

static void update(float dt)
{
    wgf_actor_t done[16];
    int i, done_count = 0;
    adopt_lingering();
    for (i = 0; i < px.emitter_count; i++) {
        const wgf_actor_t actor = px.emitters[i];
        wgf_gfx_priv_emitter_t *e;
        if (wgf_gfx_priv_actor_of(actor) == NULL || wgf_gfx_priv_actor_is_stopped_in_tree(actor)) {
            continue; /* disabled or paused: its particles hold where they are, on its clock */
        }
        e = wgf_gfx_priv_emitter_place(actor);
        px.roots[i] = root_of(actor);
        update_emitter(e, dt);
        if (finished(e) && done_count < 16) done[done_count++] = actor; /* the rest next frame */
    }
    for (i = 0; i < done_count; i++) wgf_actor_destroy(done[i], WGF_ACTOR_DESTROY_CHILDREN);
}

/* ------------------------------------------------------- the actor's life ---- */

static void emitter_free(wgf_gfx_priv_emitter_t *e)
{
    if (e == NULL) return;
    if (e->texture != 0) wgf_core_priv_resource_release(e->texture);
    free(e->ring);
    free(e);
}

/* An emitter actor let go of: its emitter freed, or, lingering with particles alive on a
 * layer, retained for the next update to provide an actor of its own. */
static void free_actor(wgf_actor_t actor, wgf_gfx_priv_actor_t *actor_ptr)
{
    wgf_gfx_priv_emitter_t *e = actor_ptr->as.emitter;
    wgf_actor_t root = 0;
    int i;
    for (i = 0; i < px.emitter_count; i++) {
        if (px.emitters[i] == actor) {
            root = px.roots[i];
            px.emitter_count--;
            px.emitters[i] = px.emitters[px.emitter_count];
            px.roots[i] = px.roots[px.emitter_count];
            break;
        }
    }
    actor_ptr->as.emitter = NULL;
    if (e != NULL && e->lingering && root != 0 && root != actor && wgf_gfx_priv_emitter_count_alive(e) > 0 &&
        reserve((void **)&px.lingering, &px.lingering_capacity, px.lingering_count + 1, sizeof(lingering_t), 4)) {
        px.lingering[px.lingering_count].emitter = e;
        px.lingering[px.lingering_count].root = root;
        px.lingering_count++;
        return;
    }
    emitter_free(e);
}

static void draw_2d(wgf_actor_t actor, const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *placed,
                    const wgf_mat4_t *view);
static void install(void);

/* Room for one more emitter on the update's list. */
static bool listed(wgf_actor_t actor)
{
    if (!reserve((void **)&px.emitters, &px.emitter_capacity, px.emitter_count + 1, sizeof(wgf_actor_t),
                 EMITTERS_INITIAL)) {
        return false;
    }
    px.roots = (wgf_actor_t *)realloc(px.roots, sizeof(wgf_actor_t) * (size_t)px.emitter_capacity);
    if (px.roots == NULL) {
        wgf_log_error("wgf_gfx_emitter: out of memory");
        return false;
    }
    px.emitters[px.emitter_count] = actor;
    px.roots[px.emitter_count] = 0;
    px.emitter_count++;
    return true;
}

static void ensure_gpu(void);

/* Set by the enable. A flag of its own, not the scene file's hooks' pointer: a create that read
 * the pointer would link the scene file's half into an application that doesn't load one. */
static bool enabled;

wgf_actor_t wgf_gfx_priv_emitter_create(bool two_d)
{
    static bool logged;
    wgf_actor_t actor;
    wgf_gfx_priv_actor_t *actor_ptr;
    wgf_gfx_priv_emitter_t *e;
    if (!enabled) {
        if (!logged) {
            wgf_log_error("wgf_emitter%s_create: emitters aren't enabled (wgf_app_enable_emitters)",
                          two_d ? "2d" : "3d");
        }
        logged = true;
        return 0;
    }
    e = (wgf_gfx_priv_emitter_t *)calloc(1, sizeof(*e));
    if (e != NULL) e->ring = (wgf_gfx_priv_particle_t *)calloc(DEFAULT_MAX, sizeof(wgf_gfx_priv_particle_t));
    if (e == NULL || e->ring == NULL) {
        if (e != NULL) free(e);
        wgf_log_error("wgf_gfx_emitter: out of memory");
        return 0;
    }
    install();
    /* the shader and pipelines created now, where an emitter is created (behind a loading screen,
       as a game's are), not at its first particles: compiling them there cost the racer a
       frame of about 25 ms mid-race (its FRICTION, part 7's R4) */
    if (wgf_gfx_priv_render_is_running()) ensure_gpu();
    actor = wgf_gfx_priv_actor_create(two_d ? WGF_ACTOR_KIND_EMITTER2D : WGF_ACTOR_KIND_EMITTER3D);
    actor_ptr = wgf_gfx_priv_actor_of(actor);
    if (actor_ptr == NULL || !listed(actor)) {
        if (actor_ptr != NULL) wgf_actor_destroy(actor, WGF_ACTOR_DESTROY_CHILDREN);
        emitter_free(e);
        return 0;
    }
    /* libwgt's defaults */
    e->two_d = two_d;
    e->emitting = true;
    e->max = DEFAULT_MAX;
    e->life_min = e->life_max = 1.0f;
    e->size_times[1] = 1.0f;
    e->size_values[0] = e->size_values[1] = two_d ? 8.0f : 1.0f;
    e->size_keys = 2;
    e->color_times[1] = 1.0f;
    e->color_values[0] = e->color_values[1] = 0xFFFFFFFFu;
    e->color_keys = 2;
    e->birth_color = 0xFFFFFFFFu;
    e->light_layer = 1;
    e->columns = e->rows = e->frames = 1;
    e->alpha_mode = WGF_ALPHA_MODE_ADD;
    e->alpha_cutoff = 0.5f;
    e->wander_rate = 1.0f;
    e->pulse_depth = 1.0f;
    e->turn = wgf_mat4_identity();
    wgf_gfx_priv_emitter_set_seed(e, (uint32_t)(wgf_rng_next_float(WGF_RNG_GLOBAL) * 4294967040.0f) | 1u);
    wgf_gfx_priv_actor_of(actor)->as.emitter = e;
    return actor;
}

/* The lingering emitters given actors of their own, each under the layer it was on, where
 * it was, ending once its particles are done. */
static void adopt_lingering(void)
{
    int i;
    for (i = 0; i < px.lingering_count; i++) {
        wgf_gfx_priv_emitter_t *e = px.lingering[i].emitter;
        const wgf_actor_t actor = wgf_gfx_priv_actor_of(px.lingering[i].root) != NULL
                                      ? wgf_gfx_priv_actor_create(e->two_d ? WGF_ACTOR_KIND_EMITTER2D
                                                                           : WGF_ACTOR_KIND_EMITTER3D)
                                      : 0;
        wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
        if (actor_ptr == NULL || !listed(actor)) { /* its layer gone, or no room: its particles go */
            if (actor_ptr != NULL) wgf_actor_destroy(actor, WGF_ACTOR_DESTROY_CHILDREN);
            emitter_free(e);
            continue;
        }
        actor_ptr->as.emitter = e;
        e->emitting = false;
        e->ending = true;
        e->lingering = false;
        wgf_actor_set_position(actor, e->position.x, e->position.y, e->position.z);
        wgf_actor_set_parent(actor, px.lingering[i].root);
        e->skip_trail = true; /* its new actor's place is where it was: no move */
    }
    px.lingering_count = 0;
}

wgf_gfx_priv_emitter_t *wgf_gfx_priv_emitter_of_at(wgf_actor_t actor, bool two_d, const char *caller)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(actor, caller);
    if (actor_ptr == NULL ||
        actor_ptr->type != (two_d ? WGF_ACTOR_KIND_EMITTER2D : WGF_ACTOR_KIND_EMITTER3D)) {
        return NULL;
    }
    return actor_ptr->as.emitter;
}

/* ------------------------------------------------------------ settings ---- */

static bool is_texture(wgf_texture_t texture)
{
    return texture == 0 || wgf_resource_get_status(texture) != WGF_RESOURCE_STATUS_NONE;
}

bool wgf_gfx_priv_emitter_set_texture(wgf_gfx_priv_emitter_t *e, wgf_texture_t texture)
{
    if (!is_texture(texture)) return false;
    if (texture != 0) wgf_gfx_priv_texture_retain(texture); /* before the release, in case it is the same */
    if (e->texture != 0) wgf_core_priv_resource_release(e->texture);
    e->texture = texture;
    return true;
}

bool wgf_gfx_priv_emitter_set_max(wgf_gfx_priv_emitter_t *e, int count)
{
    wgf_gfx_priv_particle_t *ring;
    if (count < 1 || count > WGF_GFX_PRIV_EMITTER_MAX_PARTICLES) {
        wgf_log_warn("wgf_gfx_emitter: set_max %d: 1 to %d particles", count, WGF_GFX_PRIV_EMITTER_MAX_PARTICLES);
        return false;
    }
    ring = (wgf_gfx_priv_particle_t *)calloc((size_t)count, sizeof(wgf_gfx_priv_particle_t));
    if (ring == NULL) return false;
    free(e->ring);
    e->ring = ring;
    e->max = count;
    e->next = 0;
    e->live = 0; /* the particles alive are gone */
    return true;
}

bool wgf_gfx_priv_emitter_set_life(wgf_gfx_priv_emitter_t *e, float min_seconds, float max_seconds)
{
    if (!(min_seconds > 0.0f) || max_seconds < min_seconds) {
        wgf_log_warn("wgf_gfx_emitter: set_life %g .. %g: min has to be more than 0 and max at least min",
                     (double)min_seconds, (double)max_seconds);
        return false;
    }
    e->life_min = min_seconds;
    e->life_max = max_seconds;
    return true;
}

bool wgf_gfx_priv_emitter_set_alpha_mode(wgf_gfx_priv_emitter_t *e, wgf_alpha_mode_t mode, float cutoff)
{
    if ((int)mode < WGF_ALPHA_MODE_OPAQUE || mode > WGF_ALPHA_MODE_ADD) {
        wgf_log_warn("wgf_gfx_emitter: set_alpha_mode %d is not a wgf_alpha_mode_t", (int)mode);
        return false;
    }
    e->alpha_mode = mode;
    e->alpha_cutoff = fminf(fmaxf(cutoff, 0.0f), 1.0f);
    return true;
}

/* A key into a curve, in order of time (after any at the same time: a step). */
static bool insert_key(float *times, int *count, float t, int *at)
{
    int i;
    if (*count >= WGF_GFX_PRIV_EMITTER_MAX_KEYS || !(t >= 0.0f && t <= 1.0f)) {
        wgf_log_warn("wgf_gfx_emitter: a key at %g: t is 0 .. 1, and a curve holds %d keys", (double)t,
                     WGF_GFX_PRIV_EMITTER_MAX_KEYS);
        return false;
    }
    for (i = *count; i > 0 && times[i - 1] > t; i--) times[i] = times[i - 1];
    times[i] = t;
    (*count)++;
    *at = i;
    return true;
}

bool wgf_gfx_priv_emitter_add_size_key(wgf_gfx_priv_emitter_t *e, float t, float size)
{
    int at;
    const int n = e->size_keys;
    if (!(size >= 0.0f)) {
        wgf_log_warn("wgf_gfx_emitter: add_size_key %g: a size can't be negative", (double)size);
        return false;
    }
    if (!insert_key(e->size_times, &e->size_keys, t, &at)) return false;
    memmove(&e->size_values[at + 1], &e->size_values[at], sizeof(float) * (size_t)(n - at));
    e->size_values[at] = size;
    return true;
}

bool wgf_gfx_priv_emitter_add_color_key(wgf_gfx_priv_emitter_t *e, float t, wgf_color_t color)
{
    int at;
    const int n = e->color_keys;
    if (!insert_key(e->color_times, &e->color_keys, t, &at)) return false;
    memmove(&e->color_values[at + 1], &e->color_values[at], sizeof(wgf_color_t) * (size_t)(n - at));
    e->color_values[at] = color;
    return true;
}

bool wgf_gfx_priv_emitter_set_size(wgf_gfx_priv_emitter_t *e, float start, float end, float variance)
{
    if (!(start >= 0.0f) || !(end >= 0.0f)) {
        wgf_log_warn("wgf_gfx_emitter: set_size %g .. %g: a size can't be negative", (double)start, (double)end);
        return false;
    }
    e->size_keys = 0;
    wgf_gfx_priv_emitter_add_size_key(e, 0.0f, start);
    wgf_gfx_priv_emitter_add_size_key(e, 1.0f, end);
    e->size_variance = fminf(fmaxf(variance, 0.0f), 1.0f);
    return true;
}

void wgf_gfx_priv_emitter_set_color(wgf_gfx_priv_emitter_t *e, wgf_color_t start, wgf_color_t end)
{
    e->color_keys = 0;
    wgf_gfx_priv_emitter_add_color_key(e, 0.0f, start);
    wgf_gfx_priv_emitter_add_color_key(e, 1.0f, end);
}

bool wgf_gfx_priv_emitter_add_palette_color(wgf_gfx_priv_emitter_t *e, wgf_color_t color)
{
    if (e->palette_count >= WGF_GFX_PRIV_EMITTER_MAX_PALETTE) {
        wgf_log_warn("wgf_gfx_emitter: add_palette_color: a palette holds %d colors", WGF_GFX_PRIV_EMITTER_MAX_PALETTE);
        return false;
    }
    e->palette[e->palette_count++] = color;
    return true;
}

bool wgf_gfx_priv_emitter_set_frames(wgf_gfx_priv_emitter_t *e, int columns, int rows, int count, float per_second)
{
    if (columns < 1 || rows < 1 || columns * rows > 4096 || count > columns * rows || !(per_second >= 0.0f)) {
        wgf_log_warn("wgf_gfx_emitter: set_frames %d x %d, %d at %g a second: at least 1 x 1 and at most 4096 frames, "
                     "the count within them, the rate not negative",
                     columns, rows, count, (double)per_second);
        return false;
    }
    e->columns = columns;
    e->rows = rows;
    e->frames = count > 0 ? count : columns * rows;
    e->frames_per_second = per_second;
    return true;
}

/* Start over as if the steady rate had been running for `seconds`: particles born over
 * that time (as many as can still be alive, and fit), where the emitter is now. */
bool wgf_gfx_priv_emitter_prewarm(wgf_gfx_priv_emitter_t *e, float seconds)
{
    float window;
    int count, k;
    if (!(seconds >= 0.0f)) {
        wgf_log_warn("wgf_gfx_emitter: prewarm %g: seconds can't be negative", (double)seconds);
        return false;
    }
    e->live = 0;
    e->next = 0;
    if (!e->emitting || e->rate <= 0.0f) return true;
    window = fminf(seconds, e->life_max);
    count = (int)(e->rate * window);
    if (count > e->max) count = e->max; /* the newest */
    for (k = 0; k < count; k++) spawn(e, e->time - (float)(count - 1 - k) / e->rate, e->position);
    retire(e);
    return true;
}

bool wgf_gfx_priv_emitter_burst_at(wgf_gfx_priv_emitter_t *e, int count, wgf_vec3_t at)
{
    int i;
    if (count < 0) {
        wgf_log_warn("wgf_gfx_emitter: burst %d: a count can't be negative", count);
        return false;
    }
    if (!isfinite(at.x) || !isfinite(at.y) || !isfinite(at.z)) {
        wgf_log_warn("wgf_gfx_emitter: burst at (%g, %g, %g): a place must be finite", (double)at.x, (double)at.y,
                     (double)at.z);
        return false;
    }
    if (e->two_d) at.z = 0.0f;
    if (count > e->max) count = e->max;
    for (i = 0; i < count; i++) spawn(e, e->time, at);
    return true;
}

bool wgf_gfx_priv_emitter_burst_place(wgf_actor_t actor, int count, wgf_vec3_t at)
{
    wgf_gfx_priv_emitter_t *e = wgf_gfx_priv_emitter_place(actor);
    if (e == NULL) return false;
    /* a local emitter's place is in its own space, as Godot's emit_particle and Unity's Emit
       accept it: moved, turned, and scaled by the actor, then born there in the layer */
    if (e->local && isfinite(at.x) && isfinite(at.y) && isfinite(at.z)) {
        at = wgf_mat4_transform_point(wgf_gfx_priv_actor_get_world_matrix(actor), at);
    }
    return wgf_gfx_priv_emitter_burst_at(e, count, at);
}

bool wgf_gfx_priv_emitter_burst(wgf_gfx_priv_emitter_t *e, int count)
{
    return wgf_gfx_priv_emitter_burst_at(e, count, e->position);
}

void wgf_gfx_priv_emitter_set_seed(wgf_gfx_priv_emitter_t *e, uint32_t seed)
{
    e->seed = seed;
    e->rng = seed != 0 ? seed : 1u;
}

int wgf_gfx_priv_emitter_count_alive(const wgf_gfx_priv_emitter_t *e)
{
    int alive = 0, i, at;
    for (i = 0, at = oldest(e); i < e->live; i++, at = (at + 1) % e->max) {
        const float age = e->time - e->ring[at].born[3];
        alive += age >= 0.0f && age < e->ring[at].motion[3] ? 1 : 0;
    }
    return alive;
}

void wgf_gfx_priv_emitter_clear(wgf_gfx_priv_emitter_t *e)
{
    e->live = 0;
    e->next = 0;
    e->owed = 0.0f;
}

bool wgf_gfx_priv_emitter_particle(wgf_actor_t actor, int index, float born[4], float motion[4], float shape[4])
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
    const wgf_gfx_priv_emitter_t *e;
    const wgf_gfx_priv_particle_t *p;
    if (actor_ptr == NULL ||
        (actor_ptr->type != WGF_ACTOR_KIND_EMITTER2D && actor_ptr->type != WGF_ACTOR_KIND_EMITTER3D)) {
        return false;
    }
    e = actor_ptr->as.emitter;
    if (e == NULL || index < 0 || index >= e->live) return false;
    p = &e->ring[(oldest(e) + index) % e->max];
    memcpy(born, p->born, sizeof(p->born));
    memcpy(motion, p->motion, sizeof(p->motion));
    memcpy(shape, p->shape, sizeof(p->shape));
    return true;
}

wgf_color_t wgf_gfx_priv_emitter_particle_tint(wgf_actor_t actor, int index)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
    const wgf_gfx_priv_emitter_t *e;
    const wgf_gfx_priv_particle_t *p;
    if (actor_ptr == NULL ||
        (actor_ptr->type != WGF_ACTOR_KIND_EMITTER2D && actor_ptr->type != WGF_ACTOR_KIND_EMITTER3D)) {
        return 0;
    }
    e = actor_ptr->as.emitter;
    if (e == NULL || index < 0 || index >= e->live) return 0;
    p = &e->ring[(oldest(e) + index) % e->max];
    return wgf_color_make(p->tint[0], p->tint[1], p->tint[2], p->tint[3]);
}

/* The size curve at `t`, as vs_particle's size_at. */
static float size_at(const wgf_gfx_priv_emitter_t *e, float t)
{
    float value = e->size_values[0], prev_t = e->size_times[0];
    int i;
    for (i = 1; i < e->size_keys; i++) {
        float key_t, key_v;
        if (t <= prev_t) break;
        key_t = e->size_times[i];
        key_v = e->size_values[i];
        value = t >= key_t ? key_v : value + (key_v - value) * ((t - prev_t) / fmaxf(key_t - prev_t, 0.000001f));
        prev_t = key_t;
    }
    return value;
}

static wgf_vec3_t turned_about(wgf_vec3_t v, wgf_vec3_t k, float c, float s)
{
    return wgf_vec3_add(wgf_vec3_add(wgf_vec3_scale(v, c), wgf_vec3_scale(wgf_vec3_cross(k, v), s)),
                        wgf_vec3_scale(k, wgf_vec3_dot(k, v) * (1.0f - c)));
}

static float fraction(float x)
{
    return x - floorf(x);
}

/* vs_particle's working, step for step (wgf_gfx_particle.glsl): a change to one is made to
 * the other. */
bool wgf_gfx_priv_emitter_particle_now(wgf_actor_t actor, int index, wgf_vec3_t axis_x, wgf_vec3_t axis_y,
                                       float out[6])
{
    float born[4], motion[4], shape[4];
    const wgf_gfx_priv_emitter_t *e;
    const wgf_gfx_priv_particle_t *p;
    wgf_vec3_t pos, vel, up = axis_y;
    float age, t, size, along_shift = 0.0f, speed, sx, sy, pulse = 1.0f;
    if (!wgf_gfx_priv_emitter_particle(actor, index, born, motion, shape)) return false;
    e = wgf_gfx_priv_actor_of(actor)->as.emitter;
    p = &e->ring[(oldest(e) + index) % e->max];
    age = e->time - born[3];
    t = age / motion[3];
    if (age < 0.0f || t >= 1.0f) return false;
    {
        const wgf_vec3_t b = wgf_vec3_make(born[0], born[1], born[2]);
        const wgf_vec3_t m = wgf_vec3_make(motion[0], motion[1], motion[2]);
        if (e->drag > 0.0001f) {
            const wgf_vec3_t terminal = wgf_vec3_scale(e->gravity, 1.0f / e->drag);
            const float decay = expf(-e->drag * age);
            pos = wgf_vec3_add(wgf_vec3_add(b, wgf_vec3_scale(terminal, age)),
                               wgf_vec3_scale(wgf_vec3_sub(m, terminal), (1.0f - decay) / e->drag));
            vel = wgf_vec3_add(terminal, wgf_vec3_scale(wgf_vec3_sub(m, terminal), decay));
        } else {
            pos = wgf_vec3_add(wgf_vec3_add(b, wgf_vec3_scale(m, age)), wgf_vec3_scale(e->gravity, 0.5f * age * age));
            vel = wgf_vec3_add(m, wgf_vec3_scale(e->gravity, age));
        }
    }
    if (p->origin[3] != 0.0f) {
        const wgf_vec3_t o = wgf_vec3_make(p->origin[0], p->origin[1], p->origin[2]);
        const wgf_vec3_t k = wgf_vec3_make(p->axis[0], p->axis[1], p->axis[2]);
        const wgf_vec2_t turn = draw_cos_sin(p->origin[3] * age);
        const float c = turn.x, s = turn.y;
        const wgf_vec3_t turned = turned_about(wgf_vec3_sub(pos, o), k, c, s);
        vel = wgf_vec3_add(turned_about(vel, k, c, s), wgf_vec3_scale(wgf_vec3_cross(k, turned), p->origin[3]));
        pos = wgf_vec3_add(o, turned);
    }
    if (e->local) {
        pos = wgf_vec3_add(pos, wgf_vec3_sub(e->position, wgf_vec3_make(p->origin[0], p->origin[1], p->origin[2])));
    }
    if (e->wander > 0.0f) {
        static const float a[3] = {1.0f, 7.31f, 13.7f}, b[3] = {3.17f, 5.93f, 11.1f};
        const float course = TAU * e->wander_rate * age;
        float drift[3], drifting[3];
        int i;
        for (i = 0; i < 3; i++) {
            const float first = fraction(shape[3] * a[i]) * TAU, second = fraction(shape[3] * b[i]) * TAU;
            const float flat = i == 2 && e->two_d ? 0.0f : 1.0f;
            drift[i] = e->wander * flat *
                       (0.6f * draw_sin(course + first) + 0.4f * draw_sin(2.3f * course + second) -
                        0.6f * draw_sin(first) - 0.4f * draw_sin(second));
            drifting[i] = e->wander * flat * TAU * e->wander_rate *
                          (0.6f * draw_cos(course + first) + 0.92f * draw_cos(2.3f * course + second));
        }
        pos = wgf_vec3_add(pos, wgf_vec3_make(drift[0], drift[1], drift[2]));
        vel = wgf_vec3_add(vel, wgf_vec3_make(drifting[0], drifting[1], drifting[2]));
    }
    size = size_at(e, t) * shape[0];
    sx = wgf_vec3_dot(vel, axis_x);
    sy = wgf_vec3_dot(vel, axis_y);
    speed = sqrtf(sx * sx + sy * sy);
    if (e->stretch > 0.0f && speed > 0.00001f) {
        up = wgf_vec3_add(wgf_vec3_scale(axis_x, sx / speed), wgf_vec3_scale(axis_y, sy / speed));
        along_shift = speed * e->stretch * 0.5f;
    } else {
        float angle = shape[1] * age, c, s;
        wgf_vec3_t base_x = axis_x, base_y = axis_y;
        if (e->aligned) {
            if (speed > 0.00001f) {
                base_y = wgf_vec3_add(wgf_vec3_scale(axis_x, sx / speed), wgf_vec3_scale(axis_y, sy / speed));
                base_x = wgf_vec3_sub(wgf_vec3_scale(axis_x, sy / speed), wgf_vec3_scale(axis_y, sx / speed));
            }
        } else {
            angle += shape[2];
        }
        {
            const wgf_vec2_t turn = draw_cos_sin(angle);
            c = turn.x;
            s = turn.y;
        }
        up = wgf_vec3_add(wgf_vec3_scale(base_x, s), wgf_vec3_scale(base_y, c));
    }
    pos = wgf_vec3_sub(pos, wgf_vec3_scale(up, along_shift));
    if (e->pulse_rate > 0.0f) {
        pulse = 1.0f - e->pulse_depth * (0.5f + 0.5f * draw_sin(TAU * fraction(e->pulse_rate * age + p->axis[3])));
    }
    out[0] = pos.x;
    out[1] = pos.y;
    out[2] = pos.z;
    out[3] = size;
    out[4] = draw_atan2(wgf_vec3_dot(up, axis_x), wgf_vec3_dot(up, axis_y));
    out[5] = pulse;
    return true;
}

/* ------------------------------------------------------------- drawing ---- */

static sg_backend shader_backend(void)
{
    const sg_backend backend = sg_query_backend();
    return backend == SG_BACKEND_DUMMY ? SG_BACKEND_GLCORE : backend;
}

/* The shader, pipelines, quad, and white texture, created with the first emitter (or, created
 * before gfx runs, its first draw) rather than at startup: an application without particles
 * doesn't compile them, as wgrender's. */
static void ensure_gpu(void)
{
    static const float corners[12] = {-0.5f, 0.5f, 0.5f, 0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, -0.5f, -0.5f, -0.5f};
    static const uint8_t white[4] = {255, 255, 255, 255};
    sg_pipeline_desc desc;
    sg_blend_state blend, add;
    sg_buffer_desc quad;
    sg_image_desc image;
    sg_view_desc view;
    sg_sampler_desc sampler;

    if (px.ready) return;
    memset(&desc, 0, sizeof(desc));
    desc.layout.buffers[1].step_func = SG_VERTEXSTEP_PER_INSTANCE;
    desc.layout.attrs[ATTR_particle_corner].format = SG_VERTEXFORMAT_FLOAT2;
    desc.layout.attrs[ATTR_particle_born].format = SG_VERTEXFORMAT_FLOAT4;
    desc.layout.attrs[ATTR_particle_born].buffer_index = 1;
    desc.layout.attrs[ATTR_particle_motion].format = SG_VERTEXFORMAT_FLOAT4;
    desc.layout.attrs[ATTR_particle_motion].buffer_index = 1;
    desc.layout.attrs[ATTR_particle_shape].format = SG_VERTEXFORMAT_FLOAT4;
    desc.layout.attrs[ATTR_particle_shape].buffer_index = 1;
    desc.layout.attrs[ATTR_particle_origin].format = SG_VERTEXFORMAT_FLOAT4;
    desc.layout.attrs[ATTR_particle_origin].buffer_index = 1;
    desc.layout.attrs[ATTR_particle_axis].format = SG_VERTEXFORMAT_FLOAT4;
    desc.layout.attrs[ATTR_particle_axis].buffer_index = 1;
    desc.layout.attrs[ATTR_particle_tint].format = SG_VERTEXFORMAT_UBYTE4N; /* 0..255 read as 0..1 */
    desc.layout.attrs[ATTR_particle_tint].buffer_index = 1;
    desc.label = "wgf-particles";
    memset(&blend, 0, sizeof(blend));
    blend.enabled = true;
    blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
    blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
    blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    add = blend;
    add.dst_factor_rgb = SG_BLENDFACTOR_ONE;
    add.dst_factor_alpha = SG_BLENDFACTOR_ONE;

    px.shader = sg_make_shader(particle_shader_desc(shader_backend()));
    desc.shader = px.shader;
    desc.depth.compare = SG_COMPAREFUNC_LESS_EQUAL;
    desc.depth.write_enabled = true;
    px.pipelines[PIPELINE_3D_OPAQUE] = sg_make_pipeline(&desc);
    desc.depth.write_enabled = false;
    desc.colors[0].blend = blend;
    px.pipelines[PIPELINE_3D_BLEND] = sg_make_pipeline(&desc);
    desc.colors[0].blend = add;
    px.pipelines[PIPELINE_3D_ADD] = sg_make_pipeline(&desc);
    desc.depth.compare = SG_COMPAREFUNC_ALWAYS;
    memset(&desc.colors[0].blend, 0, sizeof(desc.colors[0].blend));
    px.pipelines[PIPELINE_2D_OPAQUE] = sg_make_pipeline(&desc);
    desc.colors[0].blend = blend;
    px.pipelines[PIPELINE_2D_BLEND] = sg_make_pipeline(&desc);
    desc.colors[0].blend = add;
    px.pipelines[PIPELINE_2D_ADD] = sg_make_pipeline(&desc);
    memset(&quad, 0, sizeof(quad));
    quad.data.ptr = corners;
    quad.data.size = sizeof(corners);
    quad.label = "wgf-particle-quad";
    px.quad = sg_make_buffer(&quad);
    memset(&image, 0, sizeof(image));
    image.width = image.height = 1;
    image.pixel_format = SG_PIXELFORMAT_RGBA8;
    image.data.ptr = white;
    image.data.size = sizeof(white);
    px.white_image = sg_make_image(&image);
    memset(&view, 0, sizeof(view));
    view.texture.image = px.white_image;
    px.white_view = sg_make_view(&view);
    memset(&sampler, 0, sizeof(sampler));
    px.white_sampler = sg_make_sampler(&sampler);
    px.ready = true;
}

static void set4(float out[4], float a, float b, float c, float d)
{
    out[0] = a, out[1] = b, out[2] = c, out[3] = d;
}

/* A color as the shader expects it: sRGB values 0..1, like immediate mode's. */
static void color4(float out[4], wgf_color_t color)
{
    set4(out, (float)wgf_color_get_red(color) / 255.0f, (float)wgf_color_get_green(color) / 255.0f,
         (float)wgf_color_get_blue(color) / 255.0f, (float)wgf_color_get_alpha(color) / 255.0f);
}

/* A box around where an emitter's particles are, near enough to pick lights by: some of a great many, and what
 * wandering and an orbit can add. False when none is alive. */
static bool particle_bounds(const wgf_gfx_priv_emitter_t *e, wgf_vec3_t *lo, wgf_vec3_t *hi)
{
    const int step = e->live / BOUNDS_LOOKED_AT + 1, from = oldest(e);
    bool any = false;
    int i;
    for (i = 0; i < e->live; i += step) {
        const wgf_gfx_priv_particle_t *p = &e->ring[(from + i) % e->max];
        const float age = e->time - p->born[3];
        const wgf_vec3_t origin = wgf_vec3_make(p->origin[0], p->origin[1], p->origin[2]);
        const wgf_vec3_t motion = wgf_vec3_make(p->motion[0], p->motion[1], p->motion[2]);
        wgf_vec3_t at = wgf_vec3_make(p->born[0], p->born[1], p->born[2]);
        float reach = 2.0f * e->wander;
        if (age < 0.0f || age >= p->motion[3]) continue;
        if (e->drag > 0.0001f) {
            const wgf_vec3_t terminal = wgf_vec3_scale(e->gravity, 1.0f / e->drag);
            at = wgf_vec3_add(at, wgf_vec3_add(wgf_vec3_scale(terminal, age),
                                               wgf_vec3_scale(wgf_vec3_sub(motion, terminal),
                                                              (1.0f - expf(-e->drag * age)) / e->drag)));
        } else {
            at = wgf_vec3_add(at, wgf_vec3_add(wgf_vec3_scale(motion, age),
                                               wgf_vec3_scale(e->gravity, 0.5f * age * age)));
        }
        if (p->origin[3] != 0.0f) { /* somewhere around where the emitter was */
            reach += wgf_vec3_length(wgf_vec3_sub(at, origin));
            at = origin;
        }
        if (e->local) at = wgf_vec3_add(at, wgf_vec3_sub(e->position, origin));
        if (!any) *lo = *hi = at;
        lo->x = fminf(lo->x, at.x - reach), hi->x = fmaxf(hi->x, at.x + reach);
        lo->y = fminf(lo->y, at.y - reach), hi->y = fmaxf(hi->y, at.y + reach);
        lo->z = fminf(lo->z, at.z - reach), hi->z = fmaxf(hi->z, at.z + reach);
        any = true;
    }
    return any;
}

/* What a lit emitter's particles are lit by, as the shader has it. */
static void light_particles(const wgf_gfx_priv_emitter_t *e, const wgf_gfx_priv_layer3d_light_here_t *here,
                            particle_light_t *out)
{
    wgf_vec3_t lo, hi;
    const float shine = here->exposure / TAU; /* over pi, as a surface's, and half of it */
    int picked[LIGHTS], count = 0, i;
    if (particle_bounds(e, &lo, &hi)) {
        count = here->select(here->lights, here->count, e->light_layer, 0, lo, hi, picked, LIGHTS);
    }
    set4(out->lit, e->lit, (float)count, 0, 0);
    set4(out->ambient, here->ambient[0] * here->exposure, here->ambient[1] * here->exposure,
         here->ambient[2] * here->exposure, 0);
    for (i = 0; i < count; i++) {
        const wgf_gfx_priv_layer3d_light_t *l = &here->lights[picked[i]];
        set4(out->light_place[i], l->position.x, l->position.y, l->position.z,
             l->type == WGF_LIGHT_TYPE_DIRECTIONAL ? -1.0f
             : l->type == WGF_LIGHT_TYPE_SPOT      ? -2.0f - l->range
                                                   : l->range);
        set4(out->light_color[i], l->radiance.x * shine, l->radiance.y * shine, l->radiance.z * shine, l->cos_inner);
        if (l->type != WGF_LIGHT_TYPE_SPOT) continue; /* the last of the block: left at 0, it isn't sent */
        set4(out->light_way[i], l->direction.x, l->direction.y, l->direction.z, l->cos_outer);
    }
}

int wgf_gfx_priv_emitter_record(wgf_actor_t actor, const float view_proj[16], wgf_vec3_t axis_x, wgf_vec3_t axis_y,
                                const wgf_gfx_priv_layer3d_light_here_t *light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
    const wgf_gfx_priv_emitter_t *e;
    particle_draw_t *d;
    sg_view view;
    sg_sampler sampler;
    int tw = 1, th = 1, first, at, left, i;
    bool placeholder = false;

    if (actor_ptr == NULL ||
        (actor_ptr->type != WGF_ACTOR_KIND_EMITTER2D && actor_ptr->type != WGF_ACTOR_KIND_EMITTER3D)) {
        return -1;
    }
    e = actor_ptr->as.emitter;
    if (e == NULL || e->live == 0 || e->size_keys == 0 || e->color_keys == 0) return -1;
    ensure_gpu();
    if (e->texture != 0) {
        if (!wgf_gfx_priv_texture_get_binding(e->texture, &view, &sampler, &tw, &th, &placeholder) || tw <= 0 ||
            th <= 0) {
            return -1; /* still loading */
        }
    } else {
        view = px.white_view;
        sampler = px.white_sampler;
    }
    if (!reserve((void **)&px.particles, &px.particle_capacity, px.particle_count + e->live,
                 sizeof(wgf_gfx_priv_particle_t), PARTICLES_INITIAL) ||
        !reserve((void **)&px.draws, &px.draw_capacity, px.draw_count + 1, sizeof(particle_draw_t), DRAWS_INITIAL)) {
        return -1;
    }
    d = &px.draws[px.draw_count];
    memset(d, 0, sizeof(*d));
    d->view = view.id;
    d->sampler = sampler.id;
    d->first = px.particle_count;
    d->count = e->live;
    memcpy(d->params.view_proj, view_proj, sizeof(d->params.view_proj));
    set4(d->params.axis_x, axis_x.x, axis_x.y, axis_x.z, 0);
    set4(d->params.axis_y, axis_y.x, axis_y.y, axis_y.z, 0);
    set4(d->params.gravity_now, e->gravity.x, e->gravity.y, e->gravity.z, e->time);
    set4(d->params.dynamics, e->drag, e->stretch, e->aligned ? 1.0f : 0.0f, e->two_d ? 1.0f : 0.0f);
    set4(d->params.wander_pulse, e->wander, e->wander_rate, e->pulse_rate, e->pulse_depth);
    set4(d->params.emitter_now, e->position.x, e->position.y, e->position.z, e->local ? 1.0f : 0.0f);
    set4(d->params.frames, (float)e->columns, (float)e->rows, (float)e->frames, e->frames_per_second);
    set4(d->params.counts, (float)e->size_keys, (float)e->color_keys,
         e->alpha_mode == WGF_ALPHA_MODE_MASK     ? fmaxf(e->alpha_cutoff, 1e-6f)
         : e->alpha_mode == WGF_ALPHA_MODE_OPAQUE ? -1.0f
                                                  : 0.0f,
         0.0f);
    for (i = 0; i < WGF_GFX_PRIV_EMITTER_MAX_KEYS; i++) { /* the curves, 4 keys to a vec4 */
        d->params.size_times[i / 4][i % 4] = e->size_times[i];
        d->params.size_values[i / 4][i % 4] = e->size_values[i];
        d->params.color_times[i / 4][i % 4] = e->color_times[i];
        color4(d->params.color_values[i], e->color_values[i]);
    }
    if (e->texture != 0 && e->source[2] > 0.0f && e->source[3] > 0.0f && !placeholder) {
        set4(d->params.source, e->source[0] / (float)tw, e->source[1] / (float)th,
             (e->source[0] + e->source[2]) / (float)tw, (e->source[1] + e->source[3]) / (float)th);
    } else {
        set4(d->params.source, 0, 0, 1, 1);
    }
    if (e->lit > 0.0f && light != NULL) light_particles(e, light, &d->light);
    d->pipeline = (e->two_d ? PIPELINE_2D_OPAQUE : PIPELINE_3D_OPAQUE) +
                  (e->alpha_mode == WGF_ALPHA_MODE_ADD ? 2 : e->alpha_mode == WGF_ALPHA_MODE_BLEND ? 1 : 0);

    /* the particles that may be alive, oldest first */
    first = px.particle_count;
    at = oldest(e);
    for (left = e->live; left > 0;) {
        const int run = at + left <= e->max ? left : e->max - at;
        memcpy(&px.particles[first], &e->ring[at], sizeof(wgf_gfx_priv_particle_t) * (size_t)run);
        first += run;
        left -= run;
        at = 0;
    }
    px.particle_count = first;
    return px.draw_count++;
}

/* The part's flush, before the frame's pass: the frame's particles up to the GPU, once. */
static void flush(void)
{
    sg_write_buffer_desc write;
    if (!px.ready || px.particle_count == 0) return;
    if (px.particle_count > px.buffer_capacity) {
        sg_buffer_desc desc;
        int capacity = px.buffer_capacity > 0 ? px.buffer_capacity : PARTICLES_INITIAL;
        while (capacity < px.particle_count) capacity *= 2;
        if (px.buffer.id != SG_INVALID_ID) sg_destroy_buffer(px.buffer);
        memset(&desc, 0, sizeof(desc));
        desc.size = sizeof(wgf_gfx_priv_particle_t) * (size_t)capacity;
        desc.usage.vertex_buffer = true;
        desc.usage.write_transient = true;
        desc.label = "wgf-particles";
        px.buffer = sg_make_buffer(&desc);
        px.buffer_capacity = capacity;
    }
    memset(&write, 0, sizeof(write));
    write.src.data.ptr = px.particles;
    write.src.data.size = sizeof(wgf_gfx_priv_particle_t) * (size_t)px.particle_count;
    write.dst.buffer = px.buffer;
    sg_write_buffer_transient(&write);
}

void wgf_gfx_priv_emitter_draw(int index)
{
    const particle_draw_t *d;
    sg_bindings bind;
    if (!px.ready || index < 0 || index >= px.draw_count || px.buffer.id == SG_INVALID_ID) return;
    d = &px.draws[index];
    wgf_gfx_priv_fog_apply_pipeline(px.pipelines[d->pipeline], particle_shader_desc,
                                    d->pipeline == PIPELINE_3D_ADD ? WGF_GFX_PRIV_FOG_TO_NOTHING
                                                                   : WGF_GFX_PRIV_FOG_TO_COLOR);
    memset(&bind, 0, sizeof(bind));
    bind.vertex_buffers[0] = px.quad;
    bind.vertex_buffers[1] = px.buffer;
    bind.vertex_buffer_offsets[1] = (int)(sizeof(wgf_gfx_priv_particle_t) * (size_t)d->first);
    bind.views[VIEW_particle_tex].id = d->view;
    bind.samplers[SMP_particle_smp].id = d->sampler;
    sg_apply_bindings(&bind);
    sg_apply_uniforms(UB_particle_params, &SG_RANGE(d->params));
    sg_apply_uniforms(UB_particle_light, &SG_RANGE(d->light));
    sg_draw(0, 6, d->count);
}

int wgf_gfx_priv_emitter_get_draw_count(void)
{
    return px.last_draw_count;
}

static void end_frame(void)
{
    px.last_draw_count = px.draw_count;
    px.particle_count = 0;
    px.draw_count = 0;
}

static void stop(void)
{
    int i;
    if (px.ready) { /* sokol_gfx is still up: gfx stops its parts first */
        if (px.buffer.id != SG_INVALID_ID) sg_destroy_buffer(px.buffer);
        sg_destroy_buffer(px.quad);
        for (i = 0; i < PIPELINE_COUNT; i++) sg_destroy_pipeline(px.pipelines[i]);
        sg_destroy_shader(px.shader);
        sg_destroy_view(px.white_view);
        sg_destroy_image(px.white_image);
        sg_destroy_sampler(px.white_sampler);
    }
    for (i = 0; i < px.lingering_count; i++) emitter_free(px.lingering[i].emitter);
    wgf_gfx_priv_set_self_drawn(WGF_ACTOR_KIND_EMITTER3D, NULL);
    free(px.particles);
    free(px.draws);
    free(px.emitters); /* the emitters themselves go with the actors */
    free(px.roots);
    free(px.lingering);
    memset(&px, 0, sizeof(px));
}

/* ------------------------------------------------------------- the part ---- */

/* On a 2D layer: the particles in the layer's units, through its view and the frame's 2D
 * projection, a command among the frame's immediate mode. The quads' right and up are the
 * screen's, read back into the layer's units. */
static void draw_2d(wgf_actor_t actor, const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *placed,
                    const wgf_mat4_t *view)
{
    const wgf_mat4_t view_proj = wgf_mat4_mul(wgf_gfx_priv_render_projection_2d(), *view);
    const wgf_mat4_t back = wgf_mat4_invert(*view);
    const wgf_vec3_t axis_x = wgf_vec3_normalize(wgf_mat4_transform_direction(back, wgf_vec3_make(1, 0, 0)));
    const wgf_vec3_t axis_y = wgf_vec3_normalize(wgf_mat4_transform_direction(back, wgf_vec3_make(0, -1, 0)));
    int index;
    (void)actor_ptr;
    (void)placed;
    index = wgf_gfx_priv_emitter_record(actor, view_proj.m, axis_x, axis_y, NULL);
    if (index >= 0) wgf_gfx_priv_render_add_command(wgf_gfx_priv_emitter_draw, index);
}

/* On a 3D layer, through its hook: the particles recorded, and their alpha mode, which
 * specifies where among the layer's parts they are drawn. */
static int record_3d(wgf_actor_t actor, const wgf_mat4_t *world, const float view_proj[16], wgf_vec3_t axis_x,
                     wgf_vec3_t axis_y, const wgf_gfx_priv_layer3d_light_here_t *light, int *mode)
{
    const wgf_gfx_priv_emitter_t *e = wgf_gfx_priv_emitter_of_at(actor, false, NULL);
    (void)world; /* its particles are where they were born */
    if (e == NULL) return -1;
    *mode = (int)e->alpha_mode;
    return wgf_gfx_priv_emitter_record(actor, view_proj, axis_x, axis_y, light);
}

static const wgf_gfx_priv_self_drawn_t self_drawn = {record_3d, wgf_gfx_priv_emitter_draw};

static wgf_core_priv_part_t part = {.name = "particles",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_PARTICLES,
                                    .update = update,
                                    .flush = flush,
                                    .end_frame = end_frame,
                                    .stop = stop};
static const wgf_gfx_priv_actor_kind_t kind_2d = {free_actor, draw_2d, NULL, NULL, NULL, NULL, NULL};
/* a 3D layer draws its own */
static const wgf_gfx_priv_actor_kind_t kind_3d = {free_actor, NULL, NULL, NULL, NULL, NULL, NULL};

/* The first emitter: particles join the frame, and freeing and drawing actors. */
static void install(void)
{
    wgf_core_priv_part_install(&part);
    wgf_gfx_priv_set_self_drawn(WGF_ACTOR_KIND_EMITTER3D, &self_drawn);
    wgf_gfx_priv_actor_set_kind(WGF_ACTOR_KIND_EMITTER2D, &kind_2d);
    wgf_gfx_priv_actor_set_kind(WGF_ACTOR_KIND_EMITTER3D, &kind_3d);
}

/* Emitters enabled (wgf_app_enable_emitters): a scene file's emitter lines reach them through these
 * hooks (the scene file's half is wgf_gfx_emitter_scene_file.c, pulled with it), and a create is
 * refused until they are set. */
extern const wgf_gfx_priv_emitter_scene_file_t wgf_gfx_priv_emitter_scene_file_hooks;

void wgf_gfx_priv_enable_emitters(void)
{
    enabled = true;
    wgf_gfx_priv_set_emitter_scene_file(&wgf_gfx_priv_emitter_scene_file_hooks);
}
