#ifndef WGF_EFFECT_H
#define WGF_EFFECT_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_bus.h"
#include "wgf_handle.h"

#ifdef __cplusplus
extern "C" {
#endif

/* An effect is an object: a handle of kind "audio.effect". */
typedef wgf_handle_t wgf_effect_t;

/* Effects: what a bus's sound goes through before it is heard (wgf_bus.h).
 *
 * - An effect is added to a bus, after the effects added before it. What the bus's voices and
 *   the buses under it make goes through each in that order, then the bus's volume.
 * - A bus has at most 8 effects.
 * - Each kind has its own settings. A setting's call returns false for an effect of a kind
 *   without that setting, and its getter returns 0.
 * - It sounds the same natively and in a browser: each kind is the same arithmetic on both.
 * - Natively, while no bus has an effect, the mixer costs what it did before effects. */

typedef enum wgf_effect_kind_t {
    WGF_EFFECT_KIND_NONE = 0, /* not an effect */
    WGF_EFFECT_KIND_FILTER,   /* wgf_effect_create_filter */
    WGF_EFFECT_KIND_DELAY,    /* wgf_effect_create_delay */
    WGF_EFFECT_KIND_REVERB    /* wgf_effect_create_reverb */
} wgf_effect_kind_t;

typedef enum wgf_filter_kind_t {
    WGF_FILTER_LOW_PASS = 0, /* keeps what is below its cutoff: muffled, through a wall */
    WGF_FILTER_HIGH_PASS,    /* keeps what is above it: thin, through a radio */
    WGF_FILTER_BAND_PASS     /* keeps what is near it */
} wgf_filter_kind_t;

/* Adds a filter to `bus`: what is far from its cutoff is quieter.
 *
 * Its cutoff starts at 1000 Hz and its resonance at 0.7071 (a flat edge).
 *
 * Returns 0 if `bus` isn't a bus, if `kind` isn't a filter kind, or if the bus has 8 effects. */
WGF_API wgf_effect_t wgf_effect_create_filter(wgf_bus_t bus, wgf_filter_kind_t kind);
/* Adds a delay to `bus`: an echo, heard `time` seconds after the sound, and again, each time
 * quieter by its feedback.
 *
 * Its time starts at 0.25 seconds, its feedback at 0.4, and its mix at 0.5.
 *
 * Returns 0 if `bus` isn't a bus, or if the bus has 8 effects. */
WGF_API wgf_effect_t wgf_effect_create_delay(wgf_bus_t bus);
/* Adds a reverb to `bus`: the sound heard in a room, ringing on after it ends (Freeverb).
 *
 * Its room size starts at 0.5, its damping at 0.5, and its mix at 0.3.
 *
 * Returns 0 if `bus` isn't a bus, or if the bus has 8 effects. */
WGF_API wgf_effect_t wgf_effect_create_reverb(wgf_bus_t bus);
/* Removes the effect from its bus, and destroys it.
 *
 * Doesn't do anything for a handle that isn't an effect. */
WGF_API void wgf_effect_destroy(wgf_effect_t effect);

/* Returns the effect's kind. Returns WGF_EFFECT_KIND_NONE for a handle that isn't an effect. */
WGF_API wgf_effect_kind_t wgf_effect_get_kind(wgf_effect_t effect);
/* Returns the bus the effect is on. Returns 0 for a handle that isn't an effect. */
WGF_API wgf_bus_t wgf_effect_get_bus(wgf_effect_t effect);

/* Sets or gets whether the effect is heard. One that isn't lets the sound through unchanged, and
 * keeps its settings. An effect starts enabled.
 *
 * Returns false only for a handle that isn't an effect. */
WGF_API bool wgf_effect_set_enabled(wgf_effect_t effect, bool enabled);
WGF_API bool wgf_effect_is_enabled(wgf_effect_t effect);

/* Sets or gets a filter's kind.
 *
 * Returns false for a value that isn't a filter kind, and for a handle that isn't a filter. */
WGF_API bool wgf_effect_set_filter_kind(wgf_effect_t effect, wgf_filter_kind_t kind);
WGF_API wgf_filter_kind_t wgf_effect_get_filter_kind(wgf_effect_t effect);
/* Sets or gets a filter's cutoff, in Hz.
 *
 * Clamped to 10 Hz through 22050 Hz, and below half the output's sample rate as it is heard.
 * Returns false for a non-finite or non-positive cutoff, and for a handle that isn't a filter. */
WGF_API bool wgf_effect_set_cutoff(wgf_effect_t effect, float hz);
WGF_API float wgf_effect_get_cutoff(wgf_effect_t effect);
/* Sets or gets a filter's resonance, its Q: how sharp its edge is, and how loud what is right at
 * its cutoff is.
 *
 * - 0.7071 is a flat edge.
 * - Higher rings at the cutoff. A band pass's band is narrower.
 *
 * Clamped to 0.1 through 30. Returns false for a non-finite or non-positive resonance, and for a
 * handle that isn't a filter. */
WGF_API bool wgf_effect_set_resonance(wgf_effect_t effect, float q);
WGF_API float wgf_effect_get_resonance(wgf_effect_t effect);

/* Sets or gets a delay's time, in seconds: how long after the sound its echo is heard.
 *
 * Clamped to 0.01 through 2 seconds. Returns false for a non-finite or non-positive time, and for
 * a handle that isn't a delay. */
WGF_API bool wgf_effect_set_delay_time(wgf_effect_t effect, float seconds);
WGF_API float wgf_effect_get_delay_time(wgf_effect_t effect);
/* Sets or gets a delay's feedback: how loud each echo is against the one before it.
 *
 * - 0 is one echo.
 * - Toward 1 the echoes last longer.
 *
 * Clamped to 0 through 0.95, so its echoes always die away. Returns false for a non-finite or
 * negative feedback, and for a handle that isn't a delay. */
WGF_API bool wgf_effect_set_feedback(wgf_effect_t effect, float feedback);
WGF_API float wgf_effect_get_feedback(wgf_effect_t effect);

/* Sets or gets a reverb's room size: how long it rings.
 *
 * Clamped to 0 through 1. Returns false for a non-finite or negative size, and for a handle that
 * isn't a reverb. */
WGF_API bool wgf_effect_set_room_size(wgf_effect_t effect, float size);
WGF_API float wgf_effect_get_room_size(wgf_effect_t effect);
/* Sets or gets a reverb's damping: how fast its high sounds die away against its low ones.
 *
 * - 0 rings bright, as a tiled room.
 * - 1 rings dull, as a room of curtains.
 *
 * Clamped to 0 through 1. Returns false for a non-finite or negative damping, and for a handle
 * that isn't a reverb. */
WGF_API bool wgf_effect_set_damping(wgf_effect_t effect, float damping);
WGF_API float wgf_effect_get_damping(wgf_effect_t effect);

/* Sets or gets how much of a delay's or a reverb's sound is heard against the sound itself.
 *
 * - 0 is the sound alone, as if the effect weren't there.
 * - 1 is the effect's alone.
 *
 * Clamped to 0 through 1. Returns false for a non-finite or negative mix, and for a handle that
 * isn't a delay or a reverb. */
WGF_API bool wgf_effect_set_mix(wgf_effect_t effect, float mix);
WGF_API float wgf_effect_get_mix(wgf_effect_t effect);

#ifdef __cplusplus
}
#endif

#endif /* WGF_EFFECT_H */
