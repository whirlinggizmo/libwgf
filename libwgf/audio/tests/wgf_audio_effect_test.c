#include <math.h>
#include <stdio.h>
#include <string.h>

#include "wgf_audio_priv.h"
#include "wgf_bus.h"
#include "wgf_core_fs_priv.h"
#include "wgf_core_load_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_priv.h"
#include "wgf_effect.h"
#include "wgf_handle.h"
#include "wgf_sound.h"
#include "wgf_time.h"
#include "wgf_voice.h"

/* Effects natively, headless, the mixer pulled by the test: each kind's settings, defaults,
 * clamps and refusals; a bus with an effect mixed apart, its volumes and mutes heard as before;
 * a filter's effect on a constant (a low pass lets it through, a high pass takes it away); a
 * delay's echo, where and how loud; a reverb's tail after an impulse; an effect disabled and
 * destroyed; and a bus's effects destroyed with it. */

#define RATE 44100
#define CENTER 0.70710678f /* a mono sound at pan 0, on each side: equal power */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static bool near(float a, float b, float within)
{
    return fabsf(a - b) < within;
}

/* A second of a constant sample, 16-bit mono at 44.1 kHz. */
static int make_wav(unsigned char *wav)
{
    const int frames = RATE, data = frames * 2;
    memcpy(wav, "RIFF", 4);
    *(unsigned *)(wav + 4) = (unsigned)(36 + data);
    memcpy(wav + 8, "WAVEfmt ", 8);
    *(unsigned *)(wav + 16) = 16;
    *(unsigned short *)(wav + 20) = 1;
    *(unsigned short *)(wav + 22) = 1;
    *(unsigned *)(wav + 24) = RATE;
    *(unsigned *)(wav + 28) = RATE * 2;
    *(unsigned short *)(wav + 32) = 2;
    *(unsigned short *)(wav + 34) = 16;
    memcpy(wav + 36, "data", 4);
    *(unsigned *)(wav + 40) = (unsigned)data;
    for (int i = 0; i < frames; i++) *(short *)(wav + 44 + i * 2) = 16384; /* 0.5 */
    return 44 + data;
}

/* What the mixer produces next, on the left, after `settle` frames have gone by. */
static float level_after(int settle)
{
    static float out[RATE * 2];
    wgf_audio_priv_mix(out, settle + 64, RATE);
    return out[(settle + 63) * 2] / CENTER; /* the sound's own level: a mono sound at pan 0 is 0.707 of it */
}

/* An impulse of 1, pushed on `bus`, and `frames` frames mixed into `out`. */
static void impulse(wgf_bus_t bus, float *out, int frames)
{
    static float samples[RATE];
    const wgf_voice_t voice = wgf_voice_create_pushed(RATE, 1, RATE);
    memset(samples, 0, sizeof(samples));
    samples[0] = 1.0f;
    wgf_voice_set_bus(voice, bus);
    wgf_voice_push(voice, samples, frames < RATE ? frames : RATE);
    wgf_voice_play(voice);
    wgf_audio_priv_mix(out, frames, RATE);
    wgf_voice_destroy(voice);
}

int main(void)
{
    static unsigned char wav[44 + RATE * 2];
    static float out[RATE * 2];
    const int size = make_wav(wav);
    wgf_bus_t master, effects, mine;
    wgf_handle_t sound, voice;
    wgf_effect_t filter, delay, reverb;
    double start;

    wgf_core_priv_init();
    wgf_core_priv_fs_set_root("audio_effect_test_root");
    master = wgf_bus_get_master();
    effects = wgf_bus_get_effects();
    mine = wgf_bus_create(master);

    /* each kind's settings */
    filter = wgf_effect_create_filter(mine, WGF_FILTER_LOW_PASS);
    expect(filter != 0 && wgf_effect_get_kind(filter) == WGF_EFFECT_KIND_FILTER && wgf_effect_get_bus(filter) == mine &&
               wgf_effect_is_enabled(filter) && wgf_effect_get_filter_kind(filter) == WGF_FILTER_LOW_PASS &&
               wgf_effect_get_cutoff(filter) == 1000.0f && near(wgf_effect_get_resonance(filter), 0.7071f, 1e-4f),
           "a filter, before audio starts: its defaults");
    expect(wgf_effect_set_cutoff(filter, 50000.0f) && wgf_effect_get_cutoff(filter) == 22050.0f &&
               wgf_effect_set_cutoff(filter, 1.0f) && wgf_effect_get_cutoff(filter) == 10.0f &&
               !wgf_effect_set_cutoff(filter, 0.0f) && !wgf_effect_set_cutoff(filter, NAN) &&
               wgf_effect_set_resonance(filter, 100.0f) && wgf_effect_get_resonance(filter) == 30.0f &&
               !wgf_effect_set_resonance(filter, -1.0f),
           "a filter's cutoff and resonance clamped; none, a negative, or not finite refused");
    expect(!wgf_effect_set_filter_kind(filter, (wgf_filter_kind_t)7) &&
               wgf_effect_set_filter_kind(filter, WGF_FILTER_BAND_PASS) &&
               wgf_effect_get_filter_kind(filter) == WGF_FILTER_BAND_PASS,
           "a filter's kind");
    expect(!wgf_effect_set_delay_time(filter, 1.0f) && !wgf_effect_set_mix(filter, 0.5f) &&
               wgf_effect_get_mix(filter) == 0.0f && !wgf_effect_set_room_size(filter, 0.5f),
           "a filter doesn't have a delay's, a mix, or a reverb's settings");
    delay = wgf_effect_create_delay(mine);
    expect(delay != 0 && wgf_effect_get_kind(delay) == WGF_EFFECT_KIND_DELAY &&
               wgf_effect_get_delay_time(delay) == 0.25f && near(wgf_effect_get_feedback(delay), 0.4f, 1e-6f) &&
               wgf_effect_get_mix(delay) == 0.5f &&
               wgf_effect_set_delay_time(delay, 5.0f) && wgf_effect_get_delay_time(delay) == 2.0f &&
               wgf_effect_set_feedback(delay, 1.5f) && near(wgf_effect_get_feedback(delay), 0.95f, 1e-6f) &&
               !wgf_effect_set_feedback(delay, -0.1f) && !wgf_effect_set_cutoff(delay, 100.0f),
           "a delay: its defaults, clamps, and refusals");
    reverb = wgf_effect_create_reverb(mine);
    expect(reverb != 0 && wgf_effect_get_room_size(reverb) == 0.5f && wgf_effect_get_damping(reverb) == 0.5f &&
               near(wgf_effect_get_mix(reverb), 0.3f, 1e-6f) && wgf_effect_set_room_size(reverb, 2.0f) &&
               wgf_effect_get_room_size(reverb) == 1.0f && !wgf_effect_set_damping(reverb, NAN) &&
               wgf_effect_set_mix(reverb, 1.5f) && wgf_effect_get_mix(reverb) == 1.0f,
           "a reverb: its defaults, clamps, and refusals");
    expect(wgf_effect_create_filter(0, WGF_FILTER_LOW_PASS) == 0 && wgf_effect_create_delay(filter) == 0 &&
               wgf_effect_create_filter(mine, (wgf_filter_kind_t)-1) == 0 &&
               wgf_effect_get_kind(mine) == WGF_EFFECT_KIND_NONE && !wgf_effect_set_enabled(mine, false),
           "a handle that isn't a bus, a kind that isn't one, or a bus as an effect refused");
    {
        int made = 3;
        while (wgf_effect_create_filter(mine, WGF_FILTER_LOW_PASS) != 0 && made < 20) made++;
        expect(made == 8, "8 effects on a bus at most");
    }
    wgf_bus_destroy(mine);
    expect(wgf_effect_get_kind(filter) == WGF_EFFECT_KIND_NONE && wgf_effect_get_bus(reverb) == 0,
           "a bus destroyed: its effects with it");

    /* mixing */
    expect(wgf_core_priv_fs_write("sounds/half.wav", wav, size), "the WAV written");
    sound = wgf_sound_create("sounds/half.wav");
    start = wgf_time_get_seconds();
    while (wgf_core_priv_load_get_pending_count() > 0 && wgf_time_get_seconds() - start < 30.0) wgf_core_priv_update();
    wgf_core_priv_part_update(0.0f);
    voice = wgf_voice_create(sound);
    wgf_voice_set_loop(voice, true);
    wgf_voice_play(voice);
    expect(near(level_after(0), 0.5f, 1e-3f), "without effects: as it is");

    filter = wgf_effect_create_filter(effects, WGF_FILTER_LOW_PASS);
    wgf_effect_set_enabled(filter, false);
    expect(!wgf_effect_is_enabled(filter) && near(level_after(0), 0.5f, 1e-3f), "a disabled effect: as it is");
    expect(wgf_bus_set_volume(effects, 0.5f) && wgf_bus_set_volume(master, 0.5f) && near(level_after(0), 0.125f, 1e-3f),
           "a bus with an effect mixed apart: its volume and its parents' heard as before");
    expect(wgf_bus_set_muted(master, true) && level_after(0) == 0.0f, "and a muted parent");
    wgf_bus_set_muted(master, false);
    wgf_bus_set_volume(master, 1.0f);
    wgf_bus_set_volume(effects, 1.0f);
    {
        const wgf_bus_t other = wgf_bus_create(master);
        const wgf_voice_t second = wgf_voice_create(sound);
        wgf_voice_set_bus(second, other);
        wgf_voice_set_loop(second, true);
        wgf_voice_play(second);
        wgf_bus_set_volume(other, 0.5f);
        expect(near(level_after(0), 0.75f, 1e-3f), "two buses mixed apart, summed at the master");
        wgf_voice_destroy(second);
        wgf_bus_destroy(other);
    }

    wgf_effect_set_enabled(filter, true);
    expect(near(level_after(RATE / 10), 0.5f, 1e-3f), "a low pass lets a constant through");
    wgf_effect_set_filter_kind(filter, WGF_FILTER_HIGH_PASS);
    expect(fabsf(level_after(RATE / 10)) < 1e-3f, "a high pass takes it away");
    wgf_effect_set_filter_kind(filter, WGF_FILTER_BAND_PASS);
    expect(fabsf(level_after(RATE / 10)) < 1e-3f, "and a band pass, around 1000 Hz");
    wgf_effect_destroy(filter);
    expect(wgf_effect_get_kind(filter) == WGF_EFFECT_KIND_NONE && near(level_after(0), 0.5f, 1e-3f),
           "destroyed: as it is again");
    wgf_voice_stop(voice);

    delay = wgf_effect_create_delay(effects);
    wgf_effect_set_delay_time(delay, 0.01f); /* 441 frames */
    wgf_effect_set_feedback(delay, 0.5f);
    wgf_effect_set_mix(delay, 1.0f);
    impulse(effects, out, 2000);
    expect(fabsf(out[0]) < 1e-6f && near(out[441 * 2], CENTER, 1e-4f) && near(out[882 * 2], 0.5f * CENTER, 1e-4f) &&
               near(out[1323 * 2 + 1], 0.25f * CENTER, 1e-4f) && fabsf(out[600 * 2]) < 1e-6f,
           "a delay's echoes: 10 ms apart, each half the one before");
    wgf_effect_set_mix(delay, 0.0f);
    impulse(effects, out, 1000);
    expect(near(out[0], CENTER, 1e-4f) && fabsf(out[441 * 2]) < 1e-6f, "a mix of 0: the sound alone");
    wgf_effect_destroy(delay);

    reverb = wgf_effect_create_reverb(effects);
    wgf_effect_set_mix(reverb, 1.0f);
    impulse(effects, out, RATE / 2);
    {
        double early = 0.0, late = 0.0;
        for (int i = 2000; i < 6000; i++) early += fabs(out[i * 2]);
        for (int i = 18000; i < 22000; i++) late += fabs(out[i * 2]);
        expect(early > 0.01 && late > 0.0 && late < early, "a reverb rings on after an impulse, dying away");
    }
    wgf_effect_destroy(reverb);

    wgf_voice_destroy(voice);
    wgf_resource_release(sound);
    wgf_core_priv_fs_rmdir("sounds");
    wgf_core_priv_shutdown();
    if (failures == 0) printf("wgf_audio_effect_test: PASS\n");
    return failures == 0 ? 0 : 1;
}
