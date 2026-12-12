/* Effects natively (wgf_effect.h), the mixer's half: an effect's state, and buses mixed apart.
 * The mixer (wgf_audio_mix.c) reaches this through the effect hooks (wgf_audio_priv.h), set by the
 * first effect, so an application without one doesn't link it. While any bus has an effect, each
 * bus is mixed apart, BUS_FRAMES at a time: the mixer mixes each voice into its bus's mix (its
 * call back, `jobs`), then each bus, the deepest first, goes through its effects
 * (wgf_audio_dsp.c) and its volume into its parent's, the master's into the output. An effect's
 * state is made on the game's thread, at the device's rate, and freed by the sweep once the
 * mixer has let go of it. */
#include <stdlib.h>
#include <string.h>

#include "wgf_audio_dsp_priv.h"
#include "wgf_audio_priv.h"
#include "wgf_effect.h"

#define BUSES (WGF_AUDIO_PRIV_MOST_BUSES + 1) /* by index; 0 is none */
#define BUS_FRAMES 256                         /* a bus's mix, so many frames at a time */

/* An effect's state, the mixer's: made on the game's thread, used on the mixer's. */
typedef struct effect_state_t {
    int rate; /* what its lines were made for */
    wgf_audio_priv_biquad_t biquad;
    int set_filter, set_rate; /* what the biquad's coefficients are for */
    float set_cutoff, set_resonance;
    wgf_audio_priv_delay_t delay;
    wgf_audio_priv_reverb_t reverb;
} effect_state_t;

typedef struct effect_job_t {
    wgf_audio_priv_effect_t *record; /* busy while the mixer has it */
    wgf_audio_priv_effect_t settings;
} effect_job_t;

typedef struct bus_job_t {
    bool present;
    uint16_t parent;
    float gain;
    int depth, count;
    effect_job_t effects[WGF_AUDIO_PRIV_BUS_EFFECTS];
} bus_job_t;

/* The mixer's alone: one mix at a time. */
static struct {
    float master;
    bus_job_t buses[BUSES];
    uint16_t order[BUSES]; /* the deepest first, so a bus is done before its parent */
    int count;
} at;

static void copy_bus(uint16_t index, uint16_t parent, float gain, void *user)
{
    bus_job_t *b = &at.buses[index];
    wgf_handle_t chain[WGF_AUDIO_PRIV_BUS_EFFECTS];
    const int length = wgf_audio_priv_effect_chain(index, chain);
    (void)user;
    b->present = true;
    b->parent = parent;
    b->gain = gain;
    b->count = 0;
    for (int i = 0; i < length; i++) {
        wgf_audio_priv_effect_t *e = wgf_audio_priv_effect_record(chain[i]);
        if (e == NULL || !e->enabled || e->state == NULL) continue;
        e->busy = true;
        b->effects[b->count].record = e;
        b->effects[b->count].settings = *e;
        b->count++;
    }
    at.order[at.count++] = index;
}

/* Under the lock: the buses and their effects copied, the deepest first; whether buses are mixed
 * apart (a bus has an effect). */
static bool mix_begin(void)
{
    if (!wgf_audio_priv_effects_any()) return false;
    for (int i = 0; i < BUSES; i++) at.buses[i].present = false;
    at.count = 0;
    at.master = wgf_audio_priv_get_volume();
    wgf_audio_priv_bus_each(copy_bus, NULL);
    for (int i = 0; i < at.count; i++) {
        bus_job_t *b = &at.buses[at.order[i]];
        uint16_t up = b->parent;
        b->depth = 0;
        while (up != 0 && b->depth < BUSES && at.buses[up].present) {
            b->depth++;
            up = at.buses[up].parent;
        }
    }
    for (int i = 1; i < at.count; i++) { /* by depth, deepest first */
        const uint16_t index = at.order[i];
        int j = i - 1;
        while (j >= 0 && at.buses[at.order[j]].depth < at.buses[index].depth) {
            at.order[j + 1] = at.order[j];
            j--;
        }
        at.order[j + 1] = index;
    }
    return true;
}

/* An effect over a bus's mix. */
static void run_effect(const effect_job_t *job, float *stereo, int frames, int rate)
{
    const wgf_audio_priv_effect_t *e = &job->settings;
    effect_state_t *state = (effect_state_t *)e->state;
    switch (e->kind) {
    case WGF_EFFECT_KIND_FILTER:
        if (state->set_filter != e->filter || state->set_rate != rate || state->set_cutoff != e->cutoff ||
            state->set_resonance != e->resonance) {
            wgf_audio_priv_biquad_set(&state->biquad, (wgf_audio_priv_filter_kind_t)e->filter, e->cutoff,
                                      e->resonance, rate);
            state->set_filter = e->filter;
            state->set_rate = rate;
            state->set_cutoff = e->cutoff;
            state->set_resonance = e->resonance;
        }
        wgf_audio_priv_biquad_run(&state->biquad, stereo, frames);
        break;
    case WGF_EFFECT_KIND_DELAY:
        wgf_audio_priv_delay_run(&state->delay, stereo, frames, (int)((double)e->time * (double)rate + 0.5),
                                 e->feedback, e->mix);
        break;
    case WGF_EFFECT_KIND_REVERB:
        wgf_audio_priv_reverb_run(&state->reverb, stereo, frames, e->room, e->damping, e->mix);
        break;
    default:
        break;
    }
}

/* Every voice into its bus (the mixer's `jobs`), each bus through its effects and its volume into
 * its parent's, the master's into `out`; BUS_FRAMES at a time. */
static void mix(float *out, int frames, int rate, void (*jobs)(float *const *buses, int frames, int rate, void *user),
                void *user)
{
    static float mixes[BUSES][BUS_FRAMES * 2];
    float *buses[BUSES];
    for (int i = 0; i < BUSES; i++) buses[i] = at.buses[i].present ? mixes[i] : NULL;
    for (int start = 0; start < frames; start += BUS_FRAMES) {
        const int n = frames - start < BUS_FRAMES ? frames - start : BUS_FRAMES;
        for (int i = 0; i < at.count; i++) memset(mixes[at.order[i]], 0, sizeof(float) * (size_t)n * 2);
        jobs(buses, n, rate, user);
        for (int i = 0; i < at.count; i++) {
            const uint16_t index = at.order[i];
            const bus_job_t *b = &at.buses[index];
            const bool top = b->parent == 0 || !at.buses[b->parent].present;
            float *to = top ? out + start * 2 : mixes[b->parent];
            const float gain = b->gain * (top ? at.master : 1.0f);
            for (int k = 0; k < b->count; k++) run_effect(&b->effects[k], mixes[index], n, rate);
            for (int f = 0; f < n * 2; f++) to[f] += mixes[index][f] * gain;
        }
    }
}

/* Under the lock: what the mixer let go of, its effects no longer busy. */
static void mix_end(void)
{
    for (int i = 0; i < at.count; i++) {
        bus_job_t *b = &at.buses[at.order[i]];
        for (int k = 0; k < b->count; k++) b->effects[k].record->busy = false;
    }
}

/* ---- the platform's half of effects ------------------------------------------------------ */

void wgf_audio_priv_platform_effect_hooks(wgf_audio_priv_effect_hooks_t *hooks)
{
    hooks->mix_begin = mix_begin;
    hooks->mix = mix;
    hooks->mix_end = mix_end;
}

bool wgf_audio_priv_platform_effect_make(wgf_handle_t effect, wgf_audio_priv_effect_t *e)
{
    effect_state_t *state = (effect_state_t *)calloc(1, sizeof(effect_state_t));
    const int rate = wgf_audio_priv_platform_rate();
    bool ok;
    (void)effect;
    if (state == NULL) return false;
    state->rate = rate > 0 ? rate : 48000; /* the device's, once it has started */
    state->set_rate = -1;
    if (e->kind == WGF_EFFECT_KIND_DELAY) {
        ok = wgf_audio_priv_delay_make(&state->delay, WGF_AUDIO_PRIV_DELAY_MOST, state->rate);
    } else if (e->kind == WGF_EFFECT_KIND_REVERB) {
        ok = wgf_audio_priv_reverb_make(&state->reverb, state->rate);
    } else {
        ok = true;
    }
    if (!ok) {
        wgf_audio_priv_delay_free(&state->delay);
        free(state);
        return false;
    }
    e->state = state;
    return true;
}

void wgf_audio_priv_platform_effect_apply(wgf_handle_t effect, wgf_audio_priv_effect_t *e)
{
    (void)effect;
    (void)e; /* the mixer reads its settings itself */
}

void wgf_audio_priv_platform_effect_chain(wgf_handle_t bus)
{
    (void)bus; /* the mixer reads a bus's effects itself */
}

void wgf_audio_priv_platform_effect_free(wgf_handle_t effect, wgf_audio_priv_effect_t *e)
{
    effect_state_t *state = (effect_state_t *)e->state;
    (void)effect;
    if (state == NULL) return;
    wgf_audio_priv_delay_free(&state->delay);
    wgf_audio_priv_reverb_free(&state->reverb);
    free(state);
    e->state = NULL;
}
