/* Effects (wgf_effect.h): records in a fixed table (they never move, so the mixer may read
 * them), each on a bus, in the order a bus's were added. What an effect does is each
 * platform's: natively the mixer's processing of a bus's mix (wgf_audio_mix.c), on the web a
 * bus's nodes (wgf_audio_voice_web.c). An effect destroyed while the mixer is working on it is
 * freed by the next sweep, as a voice is. The table is made by the first effect, so effects may
 * be added before audio starts. */
#include "wgf_effect.h"

#include <math.h>
#include <string.h>

#include "wgf_audio_priv.h"
#include "wgf_core_handle_priv.h"

#define MOST_EFFECTS (WGF_AUDIO_PRIV_MOST_BUSES * WGF_AUDIO_PRIV_BUS_EFFECTS)

static struct {
    bool ready;
    wgf_core_priv_handle_pool_t pool;
    wgf_audio_priv_effect_t *effects;
    wgf_handle_t chains[WGF_AUDIO_PRIV_MOST_BUSES + 1][WGF_AUDIO_PRIV_BUS_EFFECTS]; /* by a bus's index */
    int lengths[WGF_AUDIO_PRIV_MOST_BUSES + 1];
    int count; /* on a bus, every bus's */
} ep;

static bool ensure(void)
{
    if (!ep.ready) {
        ep.ready = wgf_core_priv_handle_pool_init(&ep.pool, WGF_CORE_PRIV_HANDLE_KIND_AUDIO_EFFECT,
                                                  (void **)&ep.effects, sizeof(wgf_audio_priv_effect_t),
                                                  MOST_EFFECTS + 1, MOST_EFFECTS + 1); /* slot 0 is none */
    }
    return ep.ready;
}

static wgf_audio_priv_effect_t *effect_of_at(wgf_handle_t effect, const char *caller)
{
    uint16_t index;
    if (!ensure() || !wgf_core_priv_handle_pool_resolve_at(&ep.pool, effect, &index, caller)) return NULL;
    return ep.effects[index].dying ? NULL : &ep.effects[index];
}
#define effect_of(effect) effect_of_at((effect), WGF_CORE_PRIV_CALLER)

/* Changes the mixer reads go under the lock, once audio runs. */
static void lock(void)
{
    if (wgf_audio_priv_is_running()) wgf_audio_priv_lock();
}

static void unlock(void)
{
    if (wgf_audio_priv_is_running()) wgf_audio_priv_unlock();
}

static void each_apply(wgf_handle_t voice, wgf_audio_priv_voice_t *voice_ptr, void *user)
{
    (void)user;
    wgf_audio_priv_platform_apply(voice, voice_ptr);
}

static void sweep(void);
static void reset(void);
static void bus_gone(wgf_bus_t bus);

/* The effects part installed: its hooks set (wgf_audio_priv.h), and, while audio runs, the web's
 * buses made nodes and every voice moved into its bus's. */
static void install(void)
{
    static wgf_audio_priv_effect_hooks_t hooks;
    if (wgf_audio_priv_get_effect_hooks() != NULL) return;
    memset(&hooks, 0, sizeof(hooks));
    hooks.sweep = sweep;
    hooks.reset = reset;
    hooks.bus_gone = bus_gone;
    wgf_audio_priv_platform_effect_hooks(&hooks);
    lock();
    wgf_audio_priv_set_effect_hooks(&hooks);
    if (wgf_audio_priv_is_running()) {
        if (hooks.start != NULL) hooks.start();
        wgf_audio_priv_voice_each(each_apply, NULL);
    }
    unlock();
}

static wgf_effect_t add(wgf_bus_t bus, wgf_effect_kind_t kind, wgf_filter_kind_t filter)
{
    const uint16_t at = wgf_audio_priv_bus_index(bus);
    wgf_handle_t effect;
    wgf_audio_priv_effect_t *e;
    uint16_t index;
    if (at == 0 || !ensure() || ep.lengths[at] == WGF_AUDIO_PRIV_BUS_EFFECTS) return 0;
    install();
    effect = wgf_core_priv_handle_pool_alloc(&ep.pool);
    if (effect == 0 || !wgf_core_priv_handle_pool_resolve(&ep.pool, effect, &index)) return 0;
    e = &ep.effects[index];
    memset(e, 0, sizeof(*e));
    e->kind = kind;
    e->bus = bus;
    e->enabled = true;
    e->filter = filter;
    e->cutoff = 1000.0f;
    e->resonance = 0.70710678f;
    e->time = 0.25f;
    e->feedback = 0.4f;
    e->room = 0.5f;
    e->damping = 0.5f;
    e->mix = kind == WGF_EFFECT_KIND_REVERB ? 0.3f : 0.5f;
    if (!wgf_audio_priv_platform_effect_make(effect, e)) { /* its memory: before the mixer can see it */
        wgf_core_priv_handle_pool_free(&ep.pool, effect);
        return 0;
    }
    lock();
    ep.chains[at][ep.lengths[at]++] = effect;
    ep.count++;
    wgf_audio_priv_platform_effect_chain(bus);
    unlock();
    return effect;
}

/* Off its bus's chain, under the lock; freed now, or by the sweep while the mixer has it. */
static void remove_effect(wgf_effect_t effect, wgf_audio_priv_effect_t *e)
{
    const uint16_t at = wgf_audio_priv_bus_index(e->bus);
    for (int i = 0; at != 0 && i < ep.lengths[at]; i++) {
        if (ep.chains[at][i] != effect) continue;
        memmove(&ep.chains[at][i], &ep.chains[at][i + 1], sizeof(wgf_handle_t) * (size_t)(ep.lengths[at] - i - 1));
        ep.lengths[at]--;
        ep.count--;
        break;
    }
    wgf_audio_priv_platform_effect_chain(e->bus);
    e->dying = true;
}

static void free_effect(wgf_handle_t effect, wgf_audio_priv_effect_t *e)
{
    wgf_audio_priv_platform_effect_free(effect, e);
    wgf_core_priv_handle_pool_free(&ep.pool, effect);
}

/* ---- the platforms' and buses' ----------------------------------------------------------- */

int wgf_audio_priv_effect_chain(uint16_t bus_index, wgf_handle_t *effects)
{
    if (!ep.ready || bus_index == 0 || bus_index > WGF_AUDIO_PRIV_MOST_BUSES) return 0;
    memcpy(effects, ep.chains[bus_index], sizeof(wgf_handle_t) * (size_t)ep.lengths[bus_index]);
    return ep.lengths[bus_index];
}

wgf_audio_priv_effect_t *wgf_audio_priv_effect_record(wgf_handle_t effect)
{
    uint16_t index;
    if (!ep.ready || !wgf_core_priv_handle_pool_resolve(&ep.pool, effect, &index)) return NULL;
    return &ep.effects[index];
}

bool wgf_audio_priv_effects_any(void)
{
    return ep.ready && ep.count > 0;
}

static void bus_gone(wgf_bus_t bus)
{
    const uint16_t at = wgf_audio_priv_bus_index(bus);
    if (!ep.ready || at == 0) return;
    while (ep.lengths[at] > 0) {
        const wgf_handle_t effect = ep.chains[at][0];
        remove_effect(effect, wgf_audio_priv_effect_record(effect));
    }
}

static void sweep(void)
{
    if (!ep.ready) return;
    for (uint16_t i = 1; i < ep.pool.capacity; i++) {
        const wgf_handle_t effect = wgf_core_priv_handle_pool_handle_from_index(&ep.pool, i);
        bool free_now;
        if (effect == 0 || !ep.effects[i].dying) continue;
        lock();
        free_now = !ep.effects[i].busy;
        unlock();
        if (free_now) free_effect(effect, &ep.effects[i]);
    }
}

static void reset(void)
{
    wgf_audio_priv_set_effect_hooks(NULL);
    if (!ep.ready) return;
    for (uint16_t i = 1; i < ep.pool.capacity; i++) {
        const wgf_handle_t effect = wgf_core_priv_handle_pool_handle_from_index(&ep.pool, i);
        if (effect != 0) wgf_audio_priv_platform_effect_free(effect, &ep.effects[i]);
    }
    wgf_core_priv_handle_pool_destroy(&ep.pool);
    memset(&ep, 0, sizeof(ep));
}

/* ---- the public API ---------------------------------------------------------------------- */

wgf_effect_t wgf_effect_create_filter(wgf_bus_t bus, wgf_filter_kind_t kind)
{
    if (kind != WGF_FILTER_LOW_PASS && kind != WGF_FILTER_HIGH_PASS && kind != WGF_FILTER_BAND_PASS) return 0;
    return add(bus, WGF_EFFECT_KIND_FILTER, kind);
}

wgf_effect_t wgf_effect_create_delay(wgf_bus_t bus)
{
    return add(bus, WGF_EFFECT_KIND_DELAY, WGF_FILTER_LOW_PASS);
}

wgf_effect_t wgf_effect_create_reverb(wgf_bus_t bus)
{
    return add(bus, WGF_EFFECT_KIND_REVERB, WGF_FILTER_LOW_PASS);
}

void wgf_effect_destroy(wgf_effect_t effect)
{
    wgf_audio_priv_effect_t *e = effect_of(effect);
    bool free_now;
    if (e == NULL) return;
    lock();
    remove_effect(effect, e);
    free_now = !e->busy;
    unlock();
    if (free_now) free_effect(effect, e);
}

wgf_effect_kind_t wgf_effect_get_kind(wgf_effect_t effect)
{
    const wgf_audio_priv_effect_t *e = effect_of(effect);
    return e != NULL ? (wgf_effect_kind_t)e->kind : WGF_EFFECT_KIND_NONE;
}

wgf_bus_t wgf_effect_get_bus(wgf_effect_t effect)
{
    const wgf_audio_priv_effect_t *e = effect_of(effect);
    return e != NULL ? e->bus : 0;
}

bool wgf_effect_set_enabled(wgf_effect_t effect, bool enabled)
{
    wgf_audio_priv_effect_t *e = effect_of(effect);
    if (e == NULL) return false;
    lock();
    e->enabled = enabled;
    wgf_audio_priv_platform_effect_chain(e->bus); /* the web's chain skips it */
    unlock();
    return true;
}

bool wgf_effect_is_enabled(wgf_effect_t effect)
{
    const wgf_audio_priv_effect_t *e = effect_of(effect);
    return e != NULL && e->enabled;
}

/* The effect, if it is `kind` (or, for the mix, a delay or a reverb). */
static wgf_audio_priv_effect_t *of_kind(wgf_effect_t effect, wgf_effect_kind_t kind)
{
    wgf_audio_priv_effect_t *e = effect_of(effect);
    if (e == NULL) return NULL;
    if (kind == WGF_EFFECT_KIND_NONE) {
        return e->kind == WGF_EFFECT_KIND_DELAY || e->kind == WGF_EFFECT_KIND_REVERB ? e : NULL;
    }
    return e->kind == (int)kind ? e : NULL;
}

static float clamped(float value, float low, float high)
{
    return value < low ? low : (value > high ? high : value);
}

/* A setting stored, clamped, where `value` is finite and not below `least` (above it, `above`). */
static bool set(wgf_effect_t effect, wgf_effect_kind_t kind, float *(*field)(wgf_audio_priv_effect_t *), float value,
                float least, bool above, float low, float high)
{
    wgf_audio_priv_effect_t *e = of_kind(effect, kind);
    if (e == NULL || !isfinite(value) || value < least || (above && value <= least)) return false;
    lock();
    *field(e) = clamped(value, low, high);
    wgf_audio_priv_platform_effect_apply(effect, e);
    unlock();
    return true;
}

static float get(wgf_effect_t effect, wgf_effect_kind_t kind, float *(*field)(wgf_audio_priv_effect_t *))
{
    wgf_audio_priv_effect_t *e = of_kind(effect, kind);
    return e != NULL ? *field(e) : 0.0f;
}

static float *cutoff_of(wgf_audio_priv_effect_t *e)
{
    return &e->cutoff;
}

static float *resonance_of(wgf_audio_priv_effect_t *e)
{
    return &e->resonance;
}

static float *time_of(wgf_audio_priv_effect_t *e)
{
    return &e->time;
}

static float *feedback_of(wgf_audio_priv_effect_t *e)
{
    return &e->feedback;
}

static float *room_of(wgf_audio_priv_effect_t *e)
{
    return &e->room;
}

static float *damping_of(wgf_audio_priv_effect_t *e)
{
    return &e->damping;
}

static float *mix_of(wgf_audio_priv_effect_t *e)
{
    return &e->mix;
}


bool wgf_effect_set_filter_kind(wgf_effect_t effect, wgf_filter_kind_t kind)
{
    wgf_audio_priv_effect_t *e = of_kind(effect, WGF_EFFECT_KIND_FILTER);
    if (e == NULL || (kind != WGF_FILTER_LOW_PASS && kind != WGF_FILTER_HIGH_PASS && kind != WGF_FILTER_BAND_PASS)) {
        return false;
    }
    lock();
    e->filter = kind;
    wgf_audio_priv_platform_effect_apply(effect, e);
    unlock();
    return true;
}

wgf_filter_kind_t wgf_effect_get_filter_kind(wgf_effect_t effect)
{
    const wgf_audio_priv_effect_t *e = of_kind(effect, WGF_EFFECT_KIND_FILTER);
    return e != NULL ? (wgf_filter_kind_t)e->filter : WGF_FILTER_LOW_PASS;
}

bool wgf_effect_set_cutoff(wgf_effect_t effect, float hz)
{
    return set(effect, WGF_EFFECT_KIND_FILTER, cutoff_of, hz, 0.0f, true, 10.0f, 22050.0f);
}

float wgf_effect_get_cutoff(wgf_effect_t effect)
{
    return get(effect, WGF_EFFECT_KIND_FILTER, cutoff_of);
}

bool wgf_effect_set_resonance(wgf_effect_t effect, float q)
{
    return set(effect, WGF_EFFECT_KIND_FILTER, resonance_of, q, 0.0f, true, 0.1f, 30.0f);
}

float wgf_effect_get_resonance(wgf_effect_t effect)
{
    return get(effect, WGF_EFFECT_KIND_FILTER, resonance_of);
}

bool wgf_effect_set_delay_time(wgf_effect_t effect, float seconds)
{
    return set(effect, WGF_EFFECT_KIND_DELAY, time_of, seconds, 0.0f, true, 0.01f, WGF_AUDIO_PRIV_DELAY_MOST);
}

float wgf_effect_get_delay_time(wgf_effect_t effect)
{
    return get(effect, WGF_EFFECT_KIND_DELAY, time_of);
}

bool wgf_effect_set_feedback(wgf_effect_t effect, float feedback)
{
    return set(effect, WGF_EFFECT_KIND_DELAY, feedback_of, feedback, 0.0f, false, 0.0f, 0.95f);
}

float wgf_effect_get_feedback(wgf_effect_t effect)
{
    return get(effect, WGF_EFFECT_KIND_DELAY, feedback_of);
}

bool wgf_effect_set_room_size(wgf_effect_t effect, float size)
{
    return set(effect, WGF_EFFECT_KIND_REVERB, room_of, size, 0.0f, false, 0.0f, 1.0f);
}

float wgf_effect_get_room_size(wgf_effect_t effect)
{
    return get(effect, WGF_EFFECT_KIND_REVERB, room_of);
}

bool wgf_effect_set_damping(wgf_effect_t effect, float damping)
{
    return set(effect, WGF_EFFECT_KIND_REVERB, damping_of, damping, 0.0f, false, 0.0f, 1.0f);
}

float wgf_effect_get_damping(wgf_effect_t effect)
{
    return get(effect, WGF_EFFECT_KIND_REVERB, damping_of);
}

bool wgf_effect_set_mix(wgf_effect_t effect, float mix)
{
    return set(effect, WGF_EFFECT_KIND_NONE, mix_of, mix, 0.0f, false, 0.0f, 1.0f);
}

float wgf_effect_get_mix(wgf_effect_t effect)
{
    return get(effect, WGF_EFFECT_KIND_NONE, mix_of);
}
