#ifndef WGF_AUDIO_DSP_PRIV_H
#define WGF_AUDIO_DSP_PRIV_H

#include <stdbool.h>
#include <stddef.h>

/* The effects' processing, natively (wgf_audio_dsp.c): each runs over interleaved stereo in
 * place, a bus's mix at a time, on the mixer's thread. Each is what the web's is, so a game
 * sounds the same in a browser: a filter is the Web Audio API's BiquadFilterNode (Robert
 * Bristow-Johnson's cookbook, as its specification states it), a delay its DelayNode in a
 * loop through a gain, and the reverb Freeverb (Jezar's, public domain), run in an
 * AudioWorklet on the web. A state's memory is made on the game's thread, never the mixer's. */

typedef enum wgf_audio_priv_filter_kind_t {
    WGF_AUDIO_PRIV_FILTER_LOW_PASS,
    WGF_AUDIO_PRIV_FILTER_HIGH_PASS,
    WGF_AUDIO_PRIV_FILTER_BAND_PASS
} wgf_audio_priv_filter_kind_t;

typedef struct wgf_audio_priv_biquad_t {
    float b0, b1, b2, a1, a2; /* normalized by a0 */
    float x1[2], x2[2], y1[2], y2[2];
} wgf_audio_priv_biquad_t;

/* Its coefficients for a cutoff in Hz and a Q (linear) at `rate`; its history kept. */
void wgf_audio_priv_biquad_set(wgf_audio_priv_biquad_t *biquad, wgf_audio_priv_filter_kind_t kind, float cutoff,
                               float q, int rate);
void wgf_audio_priv_biquad_run(wgf_audio_priv_biquad_t *biquad, float *stereo, int frames);

typedef struct wgf_audio_priv_delay_t {
    float *line; /* stereo frames: what went in, `size` of them */
    int size, at;
} wgf_audio_priv_delay_t;

/* A line of `seconds` at `rate`. False out of memory. */
bool wgf_audio_priv_delay_make(wgf_audio_priv_delay_t *delay, float seconds, int rate);
void wgf_audio_priv_delay_free(wgf_audio_priv_delay_t *delay);
/* Each frame heard with what went in `frames_back` before it, times `feedback` again each time
 * round: out = in * (1 - mix) + delayed * mix. */
void wgf_audio_priv_delay_run(wgf_audio_priv_delay_t *delay, float *stereo, int frames, int frames_back,
                              float feedback, float mix);

#define WGF_AUDIO_PRIV_COMBS 8
#define WGF_AUDIO_PRIV_ALLPASSES 4

typedef struct wgf_audio_priv_line_t {
    float *buffer;
    int size, at;
    float store; /* a comb's low-pass */
} wgf_audio_priv_line_t;

typedef struct wgf_audio_priv_reverb_t {
    wgf_audio_priv_line_t combs[2][WGF_AUDIO_PRIV_COMBS];
    wgf_audio_priv_line_t allpasses[2][WGF_AUDIO_PRIV_ALLPASSES];
    float *memory;
} wgf_audio_priv_reverb_t;

/* Freeverb's lines, its lengths scaled from 44.1 kHz to `rate`. False out of memory. */
bool wgf_audio_priv_reverb_make(wgf_audio_priv_reverb_t *reverb, int rate);
void wgf_audio_priv_reverb_free(wgf_audio_priv_reverb_t *reverb);
/* `room` 0..1 (how long it rings), `damping` 0..1 (how fast its highs die); out = in * (1 - mix) +
 * reverb * mix. */
void wgf_audio_priv_reverb_run(wgf_audio_priv_reverb_t *reverb, float *stereo, int frames, float room,
                               float damping, float mix);

#endif
