#include "wgf_audio_dsp_priv.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846

/* ---- a filter: the Web Audio API's BiquadFilterNode ------------------------------------- */

void wgf_audio_priv_biquad_set(wgf_audio_priv_biquad_t *biquad, wgf_audio_priv_filter_kind_t kind, float cutoff,
                               float q, int rate)
{
    const double nyquist = (double)rate * 0.5;
    const double f = cutoff < 1.0f ? 1.0 : (cutoff >= nyquist ? nyquist * 0.999 : (double)cutoff);
    const double w0 = 2.0 * PI * f / (double)rate, cos_w0 = cos(w0);
    const double alpha = sin(w0) / (2.0 * (q > 0.0001f ? (double)q : 0.0001));
    const double a0 = 1.0 + alpha;
    double b0, b1, b2;
    switch (kind) {
    case WGF_AUDIO_PRIV_FILTER_HIGH_PASS:
        b0 = (1.0 + cos_w0) * 0.5;
        b1 = -(1.0 + cos_w0);
        b2 = b0;
        break;
    case WGF_AUDIO_PRIV_FILTER_BAND_PASS:
        b0 = alpha;
        b1 = 0.0;
        b2 = -alpha;
        break;
    default:
        b0 = (1.0 - cos_w0) * 0.5;
        b1 = 1.0 - cos_w0;
        b2 = b0;
        break;
    }
    biquad->b0 = (float)(b0 / a0);
    biquad->b1 = (float)(b1 / a0);
    biquad->b2 = (float)(b2 / a0);
    biquad->a1 = (float)(-2.0 * cos_w0 / a0);
    biquad->a2 = (float)((1.0 - alpha) / a0);
}

void wgf_audio_priv_biquad_run(wgf_audio_priv_biquad_t *biquad, float *stereo, int frames)
{
    for (int c = 0; c < 2; c++) {
        float x1 = biquad->x1[c], x2 = biquad->x2[c], y1 = biquad->y1[c], y2 = biquad->y2[c];
        for (int i = 0; i < frames; i++) {
            const float x = stereo[i * 2 + c];
            float y = biquad->b0 * x + biquad->b1 * x1 + biquad->b2 * x2 - biquad->a1 * y1 - biquad->a2 * y2;
            if (fabsf(y) < 1e-20f) y = 0.0f; /* never a denormal, which is slow */
            x2 = x1;
            x1 = x;
            y2 = y1;
            y1 = y;
            stereo[i * 2 + c] = y;
        }
        biquad->x1[c] = x1;
        biquad->x2[c] = x2;
        biquad->y1[c] = y1;
        biquad->y2[c] = y2;
    }
}

/* ---- a delay: a DelayNode in a loop through a gain -------------------------------------- */

bool wgf_audio_priv_delay_make(wgf_audio_priv_delay_t *delay, float seconds, int rate)
{
    delay->size = (int)ceil((double)seconds * (double)rate) + 1;
    delay->at = 0;
    delay->line = (float *)calloc((size_t)delay->size * 2, sizeof(float));
    return delay->line != NULL;
}

void wgf_audio_priv_delay_free(wgf_audio_priv_delay_t *delay)
{
    free(delay->line);
    memset(delay, 0, sizeof(*delay));
}

void wgf_audio_priv_delay_run(wgf_audio_priv_delay_t *delay, float *stereo, int frames, int frames_back,
                              float feedback, float mix)
{
    if (delay->line == NULL) return;
    if (frames_back < 1) frames_back = 1;
    if (frames_back > delay->size - 1) frames_back = delay->size - 1;
    for (int i = 0; i < frames; i++) {
        int from = delay->at - frames_back;
        if (from < 0) from += delay->size;
        for (int c = 0; c < 2; c++) {
            const float in = stereo[i * 2 + c], delayed = delay->line[from * 2 + c];
            float next = in + delayed * feedback;
            if (fabsf(next) < 1e-20f) next = 0.0f;
            delay->line[delay->at * 2 + c] = next;
            stereo[i * 2 + c] = in * (1.0f - mix) + delayed * mix;
        }
        if (++delay->at == delay->size) delay->at = 0;
    }
}

/* ---- the reverb: Freeverb ---------------------------------------------------------------- */

static const int comb_lengths[WGF_AUDIO_PRIV_COMBS] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
static const int allpass_lengths[WGF_AUDIO_PRIV_ALLPASSES] = {556, 441, 341, 225};
#define SPREAD 23           /* the right channel's lines this much longer */
#define INPUT_GAIN 0.015f   /* Freeverb's fixedgain */
#define WET_SCALE 3.0f      /* its scalewet */
#define ROOM_SCALE 0.28f    /* its scaleroom and offsetroom: a comb's feedback */
#define ROOM_OFFSET 0.7f
#define DAMP_SCALE 0.4f     /* its scaledamp */
#define ALLPASS_FEEDBACK 0.5f

static int scaled(int length, int rate)
{
    const int at = (int)((double)length * (double)rate / 44100.0 + 0.5);
    return at > 0 ? at : 1;
}

bool wgf_audio_priv_reverb_make(wgf_audio_priv_reverb_t *reverb, int rate)
{
    size_t total = 0;
    float *at;
    memset(reverb, 0, sizeof(*reverb));
    for (int c = 0; c < 2; c++) {
        for (int i = 0; i < WGF_AUDIO_PRIV_COMBS; i++) total += (size_t)scaled(comb_lengths[i] + c * SPREAD, rate);
        for (int i = 0; i < WGF_AUDIO_PRIV_ALLPASSES; i++) {
            total += (size_t)scaled(allpass_lengths[i] + c * SPREAD, rate);
        }
    }
    reverb->memory = (float *)calloc(total, sizeof(float));
    if (reverb->memory == NULL) return false;
    at = reverb->memory;
    for (int c = 0; c < 2; c++) {
        for (int i = 0; i < WGF_AUDIO_PRIV_COMBS; i++) {
            reverb->combs[c][i].buffer = at;
            reverb->combs[c][i].size = scaled(comb_lengths[i] + c * SPREAD, rate);
            at += reverb->combs[c][i].size;
        }
        for (int i = 0; i < WGF_AUDIO_PRIV_ALLPASSES; i++) {
            reverb->allpasses[c][i].buffer = at;
            reverb->allpasses[c][i].size = scaled(allpass_lengths[i] + c * SPREAD, rate);
            at += reverb->allpasses[c][i].size;
        }
    }
    return true;
}

void wgf_audio_priv_reverb_free(wgf_audio_priv_reverb_t *reverb)
{
    free(reverb->memory);
    memset(reverb, 0, sizeof(*reverb));
}

static float comb(wgf_audio_priv_line_t *line, float in, float feedback, float damping)
{
    const float out = line->buffer[line->at];
    line->store = out * (1.0f - damping) + line->store * damping;
    if (fabsf(line->store) < 1e-20f) line->store = 0.0f;
    line->buffer[line->at] = in + line->store * feedback;
    if (++line->at == line->size) line->at = 0;
    return out;
}

static float allpass(wgf_audio_priv_line_t *line, float in)
{
    float held = line->buffer[line->at];
    if (fabsf(held) < 1e-20f) held = 0.0f;
    line->buffer[line->at] = in + held * ALLPASS_FEEDBACK;
    if (++line->at == line->size) line->at = 0;
    return held - in;
}

void wgf_audio_priv_reverb_run(wgf_audio_priv_reverb_t *reverb, float *stereo, int frames, float room,
                               float damping, float mix)
{
    const float feedback = room * ROOM_SCALE + ROOM_OFFSET, damp = damping * DAMP_SCALE;
    if (reverb->memory == NULL) return;
    for (int i = 0; i < frames; i++) {
        const float in = (stereo[i * 2] + stereo[i * 2 + 1]) * INPUT_GAIN;
        for (int c = 0; c < 2; c++) {
            float out = 0.0f;
            for (int k = 0; k < WGF_AUDIO_PRIV_COMBS; k++) out += comb(&reverb->combs[c][k], in, feedback, damp);
            for (int k = 0; k < WGF_AUDIO_PRIV_ALLPASSES; k++) out = allpass(&reverb->allpasses[c][k], out);
            stereo[i * 2 + c] = stereo[i * 2 + c] * (1.0f - mix) + out * WET_SCALE * mix;
        }
    }
}
