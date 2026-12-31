#ifndef WGF_EMITTER3D_H
#define WGF_EMITTER3D_H

#include <stdbool.h>

#include "wgf_actor.h"
#include "wgf_api.h"
#include "wgf_color.h"
#include "wgf_material.h"
#include "wgf_texture.h"
#include "wgf_vec2.h"
#include "wgf_vec3.h"
#include "wgf_vec4.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A 3D particle emitter: an actor that owns many particles, on a 3D layer.
 *
 * Particles are in the layer's units, and each is a quad facing its camera. For 2D emitters, see
 * wgf_emitter2d.h.
 *
 * Each particle is decided when it is born, within the ranges set here: where it starts, how fast
 * it moves, how long it lives, how big it is, and how it spins. The GPU then works out where it
 * is from its age, so thousands of particles cost about what spawning them does.
 *
 * Particles draw the texture times their color. They are unlit until they are given the layer's light
 * (set_lit). Without a texture, they are white squares.
 *
 * Every emitter is advanced once a frame, by the frame's time, before the frame is drawn. It
 * isn't advanced while it, or an actor above it, is disabled.
 *
 * The emitter's position is its actor's:
 * - Particles stay where they were born when the emitter moves, leaving trails. Local space
 *   (below) moves them with it instead.
 * - A move spreads the next frame's steady spawns along the way.
 * - The move is the velocity particles can inherit.
 * - Particles' velocity is turned as the actor is, so a car's dust leaves its back however it
 *   faces.
 *
 * A hidden emitter still spawns, but doesn't draw anything. On its layer, particles draw by their
 * alpha mode:
 * - OPAQUE and MASK particles are drawn with the opaque models, writing depth.
 * - BLEND particles are drawn among the see-through models. The emitter is sorted back to front
 *   by where it is.
 * - ADD particles are drawn after those.
 *
 * An emitter's own particles are unsorted. They don't cast a shadow, and aren't culled.
 *
 * An emitter's random numbers are its own, seeded from the global generator (WGF_RNG_GLOBAL) as it
 * is created. So an autopilot run's particles are the same every time.
 *
 * An emitter retains a reference to its texture. Emitters are actors (wgf_actor.h): place, parent,
 * and destroy them with the actor calls. */

/* Creates an emitter that doesn't emit yet: its rate is 0. Its particles are white 1-unit squares
 * that live a second, drawn added (ADD).
 *
 * Emitters are an optional part, enabled with wgf_app_enable_emitters (wgf_app.h).
 *
 * Returns 0 if emitters aren't enabled (logged once), or there isn't room for another actor. */
WGF_API wgf_actor_t wgf_emitter3d_create(void);

/* Sets or gets the texture each particle shows (0: a white square). A texture still loading doesn't
 * show anything until it is READY. The setter returns false if `texture` isn't a texture. */
WGF_API bool wgf_emitter3d_set_texture(wgf_actor_t emitter, wgf_texture_t texture);
WGF_API wgf_texture_t wgf_emitter3d_get_texture(wgf_actor_t emitter);

/* Sets or gets the region of the texture each particle shows, such as an atlas cell, in texture
 * pixels (default: the whole texture). A width or height of 0 or less goes back to the whole
 * texture. */
WGF_API bool wgf_emitter3d_set_source_rect(wgf_actor_t emitter, float x, float y, float width, float height);
WGF_API wgf_vec4_t wgf_emitter3d_get_source_rect(wgf_actor_t emitter);

/* Sets or gets a flipbook: the source split into `columns` by `rows` frames, left to right, then
 * top to bottom (default: one frame).
 *
 * - The first `count` frames are used. With 0 or less, all of them are.
 * - With `per_second` 0, each particle plays the frames once over its life: puffs.
 * - With `per_second` above 0, each particle loops them at that rate, from a random frame:
 *   flames.
 *
 * Returns false for less than 1 by 1, more than 4096 frames, a `count` past them, or a negative
 * rate. */
WGF_API bool wgf_emitter3d_set_frames(wgf_actor_t emitter, int columns, int rows, int count, float per_second);
WGF_API int wgf_emitter3d_get_frame_columns(wgf_actor_t emitter);
WGF_API int wgf_emitter3d_get_frame_rows(wgf_actor_t emitter);
WGF_API int wgf_emitter3d_get_frame_count(wgf_actor_t emitter);
WGF_API float wgf_emitter3d_get_frame_rate(wgf_actor_t emitter);

/* Makes the actor's next move not count as a move, as for a teleport. Particles don't spawn along
 * the way, and don't inherit any of it. */
WGF_API bool wgf_emitter3d_skip_trail(wgf_actor_t emitter);

/* Sets or gets how the emitter emits particles, how many can be alive, and how long they live.
 *
 * - set_rate sets a steady rate, in particles a second (default: 0, for bursts only). It returns
 *   false below 0.
 * - burst emits `count` particles at once, where the actor is. It returns false below 0.
 * - burst_at emits them around (x, y, z) instead, with the emitter's settings, the place in
 *   the space its particles live in, as Godot's emit_particle and Unity's Emit accept it:
 *   - by default, a place in the layer (where an actor at the layer's top level would be at
 *     that position). So one emitter produces every kill's sparks, each where it happened,
 *     without being moved.
 *   - with set_local_space, a place in the emitter's own space: moved, turned and scaled
 *     with it, so (0, 0, 0) is where burst emits.
 *   It returns false below 0, or for a place that isn't finite.
 * - set_emitting(false) stops the steady rate. The particles alive finish their lives.
 * - set_max sets how many particles can be alive at once (default: 1024). New particles replace
 *   the oldest. A new max empties the emitter.
 * - set_max returns false for a `count` below 1 or above 65536. It refuses rather than clamps,
 *   since fewer particles than requested is a different effect.
 * - set_life sets each particle's life, in seconds, between `min_seconds` and `max_seconds`
 *   (default: 1). It returns false for a min of 0 or less, or a max below the min. get_life
 *   returns the min as x and the max as y. */
WGF_API bool wgf_emitter3d_set_rate(wgf_actor_t emitter, float per_second);
WGF_API float wgf_emitter3d_get_rate(wgf_actor_t emitter);
WGF_API bool wgf_emitter3d_burst(wgf_actor_t emitter, int count);
WGF_API bool wgf_emitter3d_burst_at(wgf_actor_t emitter, int count, float x, float y, float z);
WGF_API bool wgf_emitter3d_set_emitting(wgf_actor_t emitter, bool emitting);
WGF_API bool wgf_emitter3d_is_emitting(wgf_actor_t emitter);
WGF_API bool wgf_emitter3d_set_max(wgf_actor_t emitter, int count);
WGF_API int wgf_emitter3d_get_max(wgf_actor_t emitter);
WGF_API bool wgf_emitter3d_set_life(wgf_actor_t emitter, float min_seconds, float max_seconds);
WGF_API wgf_vec2_t wgf_emitter3d_get_life(wgf_actor_t emitter);

/* Starts over as if the steady rate had been running for `seconds`: smoke already rising when it
 * appears.
 *
 * The particles alive are removed. The particles the rate would have emitted over that time, and
 * that would still be alive now, are created where the actor is. Returns false below 0. */
WGF_API bool wgf_emitter3d_prewarm(wgf_actor_t emitter, float seconds);

/* Sets or gets where particles are born, and how they move.
 *
 * - set_spawn_box: particles are born anywhere in a box around the position, given by its half
 *   sizes (default: a point).
 * - set_spawn_ellipsoid: particles are born evenly within an ellipsoid, given by its three radii: a
 *   sphere if they are equal. A radius of 0 flattens it into an ellipse. One below 0 is refused.
 * - The box and the ellipsoid each replace the other, and each turns as its actor does.
 * - set_velocity: particles move along (x, y, z), at its length's speed (default: still). The
 *   direction is in the emitter's own frame, so it turns as its actor does.
 * - Each particle's direction is spread evenly within a cone of `spread` radians about it (PI:
 *   every way). Its speed is faster or slower by up to `speed_variance` (0..1) of it.
 * - set_normal_velocity: each particle also moves at `speed` along the spawn shape's normal where it
 *   is born, faster or slower by up to `variance` (0..1) of it (default: 0). It is added to
 *   set_velocity's, so that alone it is an explosion, and with a shell and a flat ellipsoid a ring
 *   that widens in its plane. A speed below 0 moves them inward.
 * - Inside the shape, the normal is that of the same shape made small enough to have the particle on
 *   its surface: straight from the middle in a sphere, toward a face in a box. At a point, it is any
 *   way.
 * - set_gravity: an acceleration, in layer units a second squared, along the layer's axes
 *   (default: none). */
WGF_API bool wgf_emitter3d_set_spawn_box(wgf_actor_t emitter, float half_x, float half_y, float half_z);
WGF_API wgf_vec3_t wgf_emitter3d_get_spawn_box(wgf_actor_t emitter);
WGF_API bool wgf_emitter3d_set_spawn_ellipsoid(wgf_actor_t emitter, float radius_x, float radius_y, float radius_z);
WGF_API wgf_vec3_t wgf_emitter3d_get_spawn_ellipsoid(wgf_actor_t emitter); /* all 0: the box */
WGF_API bool wgf_emitter3d_set_velocity(wgf_actor_t emitter, float x, float y, float z, float spread,
                                        float speed_variance);
WGF_API wgf_vec3_t wgf_emitter3d_get_velocity(wgf_actor_t emitter);
WGF_API float wgf_emitter3d_get_spread(wgf_actor_t emitter);
WGF_API float wgf_emitter3d_get_speed_variance(wgf_actor_t emitter);
WGF_API bool wgf_emitter3d_set_normal_velocity(wgf_actor_t emitter, float speed, float variance);
WGF_API wgf_vec2_t wgf_emitter3d_get_normal_velocity(wgf_actor_t emitter); /* x the speed, y the variance */
WGF_API bool wgf_emitter3d_set_gravity(wgf_actor_t emitter, float x, float y, float z);
WGF_API wgf_vec3_t wgf_emitter3d_get_gravity(wgf_actor_t emitter);

/* Sets or gets whether particles are born on the spawn shape's surface, rather than inside it
 * (default: off).
 * - With an ellipsoid, they are born evenly over its surface. One with a radius of 0 is an ellipse,
 *   and its shell is that ellipse's outline.
 * - With a box, they are born on its faces, with a face picked by its area.
 * - A box with a half size of 0 is a rectangle, and its shell is that rectangle's outline. */
WGF_API bool wgf_emitter3d_set_spawn_shell(wgf_actor_t emitter, bool on);
WGF_API bool wgf_emitter3d_is_spawn_shell(wgf_actor_t emitter);

/* Sets or gets how particles move after birth (each defaults to 0).
 *
 * - Drag slows particles in proportion to their speed, per second. At 1, a particle loses about
 *   63% of its speed in a second, less gravity's pull. set_drag returns false below 0.
 * - Inherit velocity adds that fraction of the emitter's own velocity, its actor's movement, at
 *   birth. At 1, particles are carried along with it.
 * - Stretch draws each particle along its motion, for sparks and streaks. Its texture's top
 *   points along its velocity across the screen. It is as long as the distance it moves in
 *   `seconds`, plus its size, trailing behind. Stretched particles don't spin. set_stretch
 *   returns false below 0. */
WGF_API bool wgf_emitter3d_set_drag(wgf_actor_t emitter, float per_second);
WGF_API float wgf_emitter3d_get_drag(wgf_actor_t emitter);
WGF_API bool wgf_emitter3d_set_inherit_velocity(wgf_actor_t emitter, float fraction);
WGF_API float wgf_emitter3d_get_inherit_velocity(wgf_actor_t emitter);
WGF_API bool wgf_emitter3d_set_stretch(wgf_actor_t emitter, float seconds);
WGF_API float wgf_emitter3d_get_stretch(wgf_actor_t emitter);

/* Sets or gets whether each particle's top turns along its motion across the screen, like an
 * arrow or a thrown spark (default: off).
 *
 * Its spin, clockwise as the camera sees it, is added to that angle rather than to a random one.
 * A particle standing still keeps its top up the screen. A stretched particle is already aligned. */
WGF_API bool wgf_emitter3d_set_aligned_to_motion(wgf_actor_t emitter, bool on);
WGF_API bool wgf_emitter3d_is_aligned_to_motion(wgf_actor_t emitter);

/* Sets or gets wander: each particle strays off its path on a smooth course of its own, like
 * fireflies or dust motes.
 *
 * - `distance` is how far it strays: up to about that many layer units (default: 0, none).
 * - `per_second` is about how many times a second its course turns (default: 1).
 *
 * The course starts on the particle's path. Its motion, for alignment and stretch, includes the
 * stray. The getter returns `distance` as x and `per_second` as y. Returns false if either is
 * below 0. */
WGF_API bool wgf_emitter3d_set_wander(wgf_actor_t emitter, float distance, float per_second);
WGF_API wgf_vec2_t wgf_emitter3d_get_wander(wgf_actor_t emitter);

/* Sets or gets orbit: each particle circles a line through where the emitter was at its birth
 * (default: none).
 *
 * The line runs along the emitter's velocity (set_velocity's direction) at the particle's
 * birth, or up if it doesn't have one, turned as its actor was then.
 *
 * Each particle's speed is picked between `min` and `max`, in radians a second, positive
 * counterclockwise seen from where that line points. Its whole path turns, its own motion
 * included, so a particle thrown outward spirals. The getter returns the min as x and the max
 * as y. */
WGF_API bool wgf_emitter3d_set_orbit(wgf_actor_t emitter, float min, float max);
WGF_API wgf_vec2_t wgf_emitter3d_get_orbit(wgf_actor_t emitter);

/* Sets or gets pulse: each particle's alpha beats `per_second` times a second, on a phase of its
 * own, for twinkling.
 *
 * At each beat's low, the alpha falls by `depth` of itself (0..1, clamped). Defaults: a rate of 0
 * (none), and a depth of 1 (to clear). The getter returns the rate as x and the depth as y.
 * Returns false for a rate below 0. */
WGF_API bool wgf_emitter3d_set_pulse(wgf_actor_t emitter, float per_second, float depth);
WGF_API wgf_vec2_t wgf_emitter3d_get_pulse(wgf_actor_t emitter);

/* Sets or gets whether particles move with the emitter, like an aura around a moving character
 * (default: off).
 *
 * - Each particle is moved as far as its actor has moved since the particle's birth. Only the
 *   actor's place counts, not its turn.
 * - An orbit circles where the emitter is now.
 * - Inherited velocity then doesn't do anything.
 *
 * When off, each particle keeps to its own path as the emitter moves. */
WGF_API bool wgf_emitter3d_set_local_space(wgf_actor_t emitter, bool on);
WGF_API bool wgf_emitter3d_is_local_space(wgf_actor_t emitter);

/* Sets or gets curves over a particle's life: its size and its color.
 *
 * - Size is in layer units. Each particle's size is scaled by up to `variance` (0..1).
 * - Color is a tint, alpha included, so a curve can fade particles out.
 * - set_size and set_color create two keys, at 0 (birth) and 1 (death).
 * - For more keys, clear the keys and add up to 8, each at `t` (0..1 of a life).
 *
 * Between two keys, the value moves in a line. Before the first key and after the last, it holds.
 * Keys at the same time make a step. An emitter without size keys, or without color keys, doesn't draw anything.
 * Defaults: size 1 to 1, and white to white.
 *
 * The calls return false for a negative size, a `t` outside 0..1, or a ninth key. The getters
 * read the keys back by index, in time order (0 past the last). */
WGF_API bool wgf_emitter3d_set_size(wgf_actor_t emitter, float start, float end, float variance);
WGF_API float wgf_emitter3d_get_size_variance(wgf_actor_t emitter);
WGF_API bool wgf_emitter3d_add_size_key(wgf_actor_t emitter, float t, float size);
WGF_API bool wgf_emitter3d_clear_size_keys(wgf_actor_t emitter);
WGF_API int wgf_emitter3d_get_size_key_count(wgf_actor_t emitter);
WGF_API float wgf_emitter3d_get_size_key_time(wgf_actor_t emitter, int index);
WGF_API float wgf_emitter3d_get_size_key_value(wgf_actor_t emitter, int index);
WGF_API bool wgf_emitter3d_set_color(wgf_actor_t emitter, wgf_color_t start, wgf_color_t end);
WGF_API bool wgf_emitter3d_add_color_key(wgf_actor_t emitter, float t, wgf_color_t color);
WGF_API bool wgf_emitter3d_clear_color_keys(wgf_actor_t emitter);
WGF_API int wgf_emitter3d_get_color_key_count(wgf_actor_t emitter);
WGF_API float wgf_emitter3d_get_color_key_time(wgf_actor_t emitter, int index);
WGF_API wgf_color_t wgf_emitter3d_get_color_key_value(wgf_actor_t emitter, int index);

/* Sets or gets a palette of up to 8 colors (default: empty, no tint).
 *
 * Each particle picks one color at birth, and it tints the particle's color over its life:
 * confetti from one emitter. add_palette_color returns false for a ninth color.
 *
 * With set_palette_blend(true), each particle receives a random point along the palette
 * instead, blended between neighboring colors: a gradient to start from, as Godot's
 * color_initial_ramp and Unity's random start color are. A palette of two is a random color
 * between the two. Its colors are evenly spaced along it; a color added twice occupies more
 * of it. */
WGF_API bool wgf_emitter3d_add_palette_color(wgf_actor_t emitter, wgf_color_t color);
WGF_API bool wgf_emitter3d_clear_palette(wgf_actor_t emitter);
WGF_API int wgf_emitter3d_get_palette_count(wgf_actor_t emitter);
WGF_API wgf_color_t wgf_emitter3d_get_palette_color(wgf_actor_t emitter, int index); /* 0 past the last */
WGF_API bool wgf_emitter3d_set_palette_blend(wgf_actor_t emitter, bool blend);
WGF_API bool wgf_emitter3d_is_palette_blend(wgf_actor_t emitter);

/* Sets or gets the color particles are born with from now on (default: white).
 *
 * It tints a particle for its life, with its palette's color and over its life's colors,
 * and a particle retains the one it was born with. So a burst of its own color is this set,
 * then the burst: each kill's sparks the color of what was killed, from one emitter. */
WGF_API bool wgf_emitter3d_set_birth_color(wgf_actor_t emitter, wgf_color_t color);
WGF_API wgf_color_t wgf_emitter3d_get_birth_color(wgf_actor_t emitter);

/* Sets or gets spin, in radians a second, between `min` and `max`, from a random angle (default:
 * none). Positive is clockwise as the camera sees it. The getter returns the min as x and the max
 * as y. */
WGF_API bool wgf_emitter3d_set_spin(wgf_actor_t emitter, float min, float max);
WGF_API wgf_vec2_t wgf_emitter3d_get_spin(wgf_actor_t emitter);

/* Sets or gets how particles use alpha, one of wgf_material.h's modes (default: ADD, for glows,
 * sparks, and fire), and the cutoff MASK cuts out below (default: 0.5, clamped to 0..1).
 *
 * The setter returns false if `mode` isn't an alpha mode. */
WGF_API bool wgf_emitter3d_set_alpha_mode(wgf_actor_t emitter, wgf_alpha_mode_t mode, float cutoff);
WGF_API wgf_alpha_mode_t wgf_emitter3d_get_alpha_mode(wgf_actor_t emitter);
WGF_API float wgf_emitter3d_get_alpha_cutoff(wgf_actor_t emitter);

/* Sets or gets how much of the layer's light the particles have: from 0, none (the default), which draws
 * their own colors, to 1, all of it. Lit, smoke has the color of the torch beside it, and is dark in the dark.
 *
 * - Each particle is lit as one, at its center, by the layer's lights and its ambient light, its
 *   environment's included. The lights don't cost its pixels anything.
 * - A light reaches it from every side alike, and lights it half as much as a surface that faces the light. The
 *   ambient light counts whole.
 * - The layer's exposure applies to the light. However bright that is, a particle is never brighter than its own
 *   color, so its tone mapping doesn't have anything to do.
 * - Shadows don't fall on it.
 * - The emitter's particles are lit by the 16 lights that reach them most, by priority (wgf_light.h). So
 *   give each part of a large place an emitter of its own, not one that throws dust all over it.
 * - Between 0 and 1, it is a mix of the two: smoke with a glow of its own.
 *
 * Use BLEND for smoke and dust: with ADD, a dark particle isn't there. Dust in the floor's own color can't be
 * seen on that floor, as it is lit alike: make it about twice as bright. `amount` is clamped to 0..1. The
 * setter returns false if it isn't a number. */
WGF_API bool wgf_emitter3d_set_lit(wgf_actor_t emitter, float amount);
WGF_API float wgf_emitter3d_get_lit(wgf_actor_t emitter);

/* Sets or gets the light layers the emitter's particles are on, as bits (default: 1): a light lights them where
 * its mask has one of them, as a model's (wgf_model_set_light_layer). At 0, no light does. Any number is
 * accepted. */
WGF_API bool wgf_emitter3d_set_light_layer(wgf_actor_t emitter, int layers);
WGF_API int wgf_emitter3d_get_light_layer(wgf_actor_t emitter);

/* Sets or gets where the emitter's random numbers start (default: drawn from the global generator as
 * it is created). The same seed and settings yield the same particles. The getter returns the seed as
 * last set. */
WGF_API bool wgf_emitter3d_set_seed(wgf_actor_t emitter, int seed);
WGF_API int wgf_emitter3d_get_seed(wgf_actor_t emitter);

/* Sets or gets whether the emitter ends itself, as a one-shot effect such as an explosion's burst
 * does (default: off).
 *
 * The emitter's actor is destroyed, with the actors under it, once both are true:
 * - it doesn't have anything left to emit: it isn't emitting, or its rate is 0;
 * - the last particle it emitted has died.
 *
 * That happens in the update before a frame. An emitter that hasn't emitted a particle yet waits
 * for its first. */
WGF_API bool wgf_emitter3d_set_ending(wgf_actor_t emitter, bool ending);
WGF_API bool wgf_emitter3d_is_ending(wgf_actor_t emitter);

/* Sets or gets whether the emitter's particles outlive it, as a car's dust outlives the car
 * (default: off).
 *
 * If the emitter is destroyed while it has particles alive on a layer, directly or with an actor
 * above it, they finish their lives where they are. The emitter goes on as an actor of its own at
 * the layer's top, not emitting. It is created in the update before the next frame, and ends (as
 * above) with its last particle. */
WGF_API bool wgf_emitter3d_set_lingering(wgf_actor_t emitter, bool lingering);
WGF_API bool wgf_emitter3d_is_lingering(wgf_actor_t emitter);

/* Returns how many particles are alive now. clear removes them all, and the emitter continues
 * emitting as it was. */
WGF_API int wgf_emitter3d_get_count(wgf_actor_t emitter);
WGF_API bool wgf_emitter3d_clear(wgf_actor_t emitter);

#ifdef __cplusplus
}
#endif

#endif
