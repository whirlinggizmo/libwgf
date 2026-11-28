#ifndef WGF_LOOP_H
#define WGF_LOOP_H

#include "wgf_app.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The frame loop's timing.
 *
 * Frames run as fast as the display shows them. Ticks run at a fixed rate, on the
 * runtime's tick clock, which is fed the frames' time. */

/* Returns the seconds since the previous frame, at most 0.1.
 *
 * - A frame after a stall counts as 0.1 seconds.
 * - The first frame counts as one display frame.
 * - It is real time: the time scale doesn't change it. */
WGF_API float wgf_loop_get_frame_delta(void);

/* Sets or gets the tick rate, in ticks a second (default: 60). 0 or less turns ticks off.
 * A new rate takes effect at the next frame, and time not yet ticked is dropped. */
WGF_API void wgf_loop_set_tick_rate(int hz);
WGF_API int wgf_loop_get_tick_rate(void);

/* Returns the seconds one tick steps the simulation: 1 / the tick rate. Returns 0 with
 * ticks off. */
WGF_API float wgf_loop_get_tick_delta(void);

/* Returns how far the loop is into the next tick, from 0 up to 1.
 *
 * Use it to draw ticked state smoothly: lerp(previous tick's value, latest, fraction). It
 * holds still while the time scale is 0. Returns 0 with ticks off. */
WGF_API float wgf_loop_get_tick_fraction(void);

/* Sets or gets how fast ticks run against real time (default: 1). A scale below 0 is
 * clamped to 0.
 *
 * - 1 is normal speed.
 * - 0.5 is slow motion.
 * - 0 stops ticks, while frames still draw and read input. It stops nothing that moves on
 *   frames (animations, particles, voices): to pause a game, wgf_loop_set_paused. */
WGF_API void wgf_loop_set_time_scale(float scale);
WGF_API float wgf_loop_get_time_scale(void);

/* Sets or gets whether the game is paused (default: no). This is the one call that pauses a
 * game: the world holds while frames still run.
 *
 * - The program's tick isn't called. Frames run and draw, and the frame callback is called,
 *   so a pause menu works. Code there that moves the game checks wgf_loop_is_held.
 * - Actors hold, as wgf_actor_set_paused holds them: their behaviors, systems, and tweens, and
 *   what moves by itself (a model's animation, an emitter's particles, a sprite's clip, a
 *   tile's animation). An actor set always running (wgf_actor_set_always_running), and
 *   everything under it, runs on: a pause menu's own stage.
 * - A tween of a value, not of an actor, waits. Physics doesn't step.
 * - Voices hold where they are, and one played while paused waits to start; a voice set
 *   always running (wgf_voice_set_always_running) plays: a pause menu's music and clicks.
 *   Each still reads PLAYING.
 * - Ticks still count, so the always running actors' behaviors and tweens tick.
 *
 * The game is held the same way, with this left as it is, while it is turned against its
 * orientation (wgf_presentation_set_orientation) and, with wgf_loop_set_pause_unfocused,
 * while the window isn't focused. wgf_loop_is_held says whether it is held now, for any of
 * these.
 *
 * Narrower calls stop less: wgf_loop_set_time_scale slows or stops ticks alone (slow
 * motion), wgf_actor_set_paused holds one tree (a level under a dialog, as wgf_screen.h's
 * screens do), and wgf_audio_set_paused silences every voice. */
WGF_API void wgf_loop_set_paused(bool paused);
WGF_API bool wgf_loop_is_paused(void);

/* Returns whether the world is held this frame (wgf_loop_set_paused): the game paused, turned
 * against its orientation, or unfocused with wgf_loop_set_pause_unfocused. Before the run,
 * whether the game is paused. */
WGF_API bool wgf_loop_is_held(void);

/* Sets or gets whether the game is held, as paused (wgf_loop_set_paused), while the window,
 * or the page, isn't focused (default: off). The game pauses when the player looks away,
 * and frames still draw. A run that an autopilot flies or records isn't held. */
WGF_API void wgf_loop_set_pause_unfocused(bool pause);
WGF_API bool wgf_loop_is_pause_unfocused(void);

/* Sets or gets the most frames a second, to save power or heat. 0 or less is the
 * display's rate (default: 0).
 *
 * With vsync on, a cap can only lower the rate. On the web, a frame the browser offers too
 * early is skipped. */
WGF_API void wgf_loop_set_target_fps(int fps);
WGF_API int wgf_loop_get_target_fps(void);

/* Returns the frames per second, from a moving average of the frame deltas. It counts the
 * frames that ran, not the display's refreshes. Returns 0 before the first frame. */
WGF_API float wgf_loop_get_fps(void);

/* Returns the last frame's own cost, in seconds: the real time the runtime spent on it.
 *
 * The cost runs from the frame's start to its drawing's end. It covers the ticks, the
 * optional parts, the frame callback, and gfx's end. What the GPU and the browser do after
 * that isn't in it.
 *
 * It is real time under an autopilot too, though the autopilot sets the frames' time. So a
 * flown run's cost is measured as it would be played. Returns 0 before the first frame. */
WGF_API float wgf_loop_get_frame_cost(void);

#ifdef __cplusplus
}
#endif

#endif
