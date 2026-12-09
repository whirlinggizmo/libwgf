#ifndef WGF_LOOP_H
#define WGF_LOOP_H

#include "wgf_app.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The frame loop's timing, and the game suspended, which is how a game pauses
 * (wgf_loop_set_suspended).
 *
 * Frames run as fast as the display shows them. Ticks run at a fixed rate, on the
 * runtime's tick clock, which is fed the frames' time. */

/* Returns the seconds since the previous frame, at most 0.1.
 *
 * - A frame after a stall counts as 0.1 seconds.
 * - The first frame counts as one display frame.
 * - It is real time: the time scale doesn't change it. */
WGF_API float wgf_loop_get_frame_delta_time(void);

/* Sets or gets the tick rate, in ticks a second (default: 60). 0 or less turns ticks off.
 * A new rate takes effect at the next frame, and time not yet ticked is dropped. */
WGF_API void wgf_loop_set_tick_rate(int hz);
WGF_API int wgf_loop_get_tick_rate(void);

/* Returns the seconds one tick steps the simulation: 1 / the tick rate. Returns 0 with
 * ticks off. */
WGF_API float wgf_loop_get_tick_delta_time(void);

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
 * - 0 stops ticks, while frames still draw and read input. It doesn't stop anything that moves on
 *   frames (animations, particles, voices): to pause a game, suspend it
 *   (wgf_loop_set_suspended). */
WGF_API void wgf_loop_set_time_scale(float scale);
WGF_API float wgf_loop_get_time_scale(void);

/* Sets or gets whether the game is suspended (default: no). This is how a game pauses: the
 * whole game stops while frames still run. A thing is paused (wgf_actor_set_paused,
 * wgf_voice_pause); the game is suspended.
 *
 * - The application's tick isn't called. Frames run and draw, and the frame callback is called,
 *   so a pause menu works. Code there that moves the game moves it by wgf_loop_get_delta_time,
 *   which is 0 while suspended.
 * - Actors stop, as if paused: their behaviors, systems, and tweens, and what moves by itself
 *   (a model's animation, an emitter's particles, a sprite's clip, a tile's animation).
 * - A number's tween waits. Physics doesn't step.
 * - Voices hold where they are, and one played while suspended waits to start. Each still
 *   reads PLAYING.
 * - What is set not suspendable runs on: an actor and everything under it
 *   (wgf_actor_set_suspendable: a pause menu's layer), a number's tween (its fade), a voice
 *   (its music), and a sound's plays (its clicks). Ticks still count for them: their
 *   components' systems, tweens, and behaviors tick.
 *
 * libwgf suspends the game the same way by itself, leaving this as it is, while a phone is
 * held against the game's orientation (wgf_presentation_is_orientation_correct) and, with
 * wgf_loop_set_suspend_unfocused, while the window isn't focused (wgf_window_is_focused).
 *
 * Suspending doesn't build up a backlog: each thing's own clock stops (an animation's time, a
 * voice's position, an emitter's), and the ticks that pass are spent, not run later, so the
 * game picks up where it stopped.
 *
 * Narrower calls stop less: wgf_loop_set_time_scale slows or stops ticks alone (slow
 * motion), wgf_actor_set_paused stops one tree (a level under a dialog, as the stage
 * does a scene under its top one: wgf_stage.h), and wgf_audio_set_paused silences every voice. */
WGF_API void wgf_loop_set_suspended(bool suspended);
WGF_API bool wgf_loop_is_suspended(void);

/* Returns whether the game is suspended now, for any reason: by wgf_loop_set_suspended, by a
 * phone held against the game's orientation, or by the window unfocused with
 * wgf_loop_set_suspend_unfocused. wgf_loop_is_suspended returns only what the application set.
 * Before the run, what it set. */
WGF_API bool wgf_loop_is_suspended_now(void);

/* Sets or gets whether the tick callback (wgf_app_run) is called while the game is suspended
 * (default: no). For a binding's runtime: its behaviors on actors that aren't suspendable tick
 * while the game is suspended, and the runtime skips the game's own tick while
 * wgf_loop_is_suspended_now is true. The JS binding's runtime sets it as a behavior is first
 * registered. An application that sets it runs its tick while suspended, and checks itself. */
WGF_API void wgf_loop_set_tick_while_suspended(bool tick);
WGF_API bool wgf_loop_is_tick_while_suspended(void);

/* Returns the seconds the game has run: real time, times the time scale, while the game isn't
 * suspended (wgf_loop_set_suspended, or by libwgf). It starts at 0 with the run, and stands
 * still while suspended. */
WGF_API double wgf_loop_get_time(void);

/* Returns this frame's share of wgf_loop_get_time: the frame's real time times the time scale,
 * and 0 while the game is suspended. Code in the frame callback that moves the game moves it
 * by this, so it stops with the rest. A pause menu, the UI, and a debug camera move by
 * wgf_loop_get_frame_delta_time, which is real time. */
WGF_API float wgf_loop_get_delta_time(void);

/* Sets or gets whether libwgf suspends the game, as wgf_loop_set_suspended does, while the
 * window, or the page, isn't focused (default: off). The game stops when the player looks
 * away, and frames still draw. A run that an autopilot flies or records isn't suspended. */
WGF_API void wgf_loop_set_suspend_unfocused(bool suspend);
WGF_API bool wgf_loop_is_suspend_unfocused(void);

/* Sets or gets the most frames a second, to save power or heat. 0 or less is the
 * display's rate (default: 0).
 *
 * With vsync on, a cap can only lower the rate. On the web, a frame the browser offers too
 * early is skipped. A run flown by an autopilot is shown at 60 a second at most, whatever
 * this is. */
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
