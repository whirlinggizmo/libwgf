/* The mixer, natively, ported from wgrender's wgr_audio.c (mix_sound, stream_fill):
 * every playing voice summed into the device's buffer, resampled to its rate by its
 * pitch, on sokol_audio's thread. It copies what it requires of each playing voice under
 * the audio lock, marking the voice busy, mixes outside it (decoding a streamed sound
 * as it goes), then writes each voice's position back under the lock, unless the game
 * changed the voice meanwhile (its generation moved on), and marks it not busy. A
 * voice's decoder is the mixer's while it's busy, and the main thread's otherwise.
 * Without a window (a headless build) there isn't a device: tests pull the mixer
 * themselves (wgf_audio_priv_mix). This file is also voices' platform half natively
 * (wgf_audio_priv.h): the mixer reads the voices, so there isn't anything to carry over. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dr_mp3.h"
#include "dr_wav.h"
#include "vorbis/vorbisfile.h"
#include "wgf_audio_priv.h"
#include "wgf_audio_dsp_priv.h"
#include "wgf_bus.h"
#include "wgf_effect.h"
#include "wgf_log.h"
#if !defined(SOKOL_DUMMY_BACKEND)
#include "sokol_audio.h"
#endif

#define CHUNK_FRAMES 4096 /* a streamed sound decoded so many frames at a time */
#define MOST_VOICES 256   /* mixed at once; past it, the rest wait a buffer */
/* While its file arrives, a decoder reads only with this much past where it is: dr_mp3
 * and vorbisfile treat a short read as the end, and don't read on after it. More than
 * an Ogg page (at most 64 KB) and an MP3 frame. */
#define ARRIVING_MARGIN (128 * 1024)

/* ------------------------------------------------------ a reader's cursor ---- */

size_t wgf_audio_priv_cursor_read(wgf_audio_priv_cursor_t *cursor, void *out, size_t want)
{
    const wgf_audio_priv_reader_t *reader = &cursor->reader;
    const size_t left = reader->available > cursor->at ? reader->available - cursor->at : 0;
    size_t done = 0;
    if (want > left) want = left; /* what hasn't arrived reads as the end, for now */
    if (reader->bytes != NULL) {
        memcpy(out, reader->bytes + cursor->at, want);
        done = want;
    }
    while (reader->bytes == NULL && done < want) { /* across blocks */
        const size_t at = cursor->at + done, offset = at % WGF_AUDIO_PRIV_BLOCK;
        size_t n = WGF_AUDIO_PRIV_BLOCK - offset;
        if (n > want - done) n = want - done;
        memcpy((unsigned char *)out + done, reader->blocks[at / WGF_AUDIO_PRIV_BLOCK] + offset, n);
        done += n;
    }
    cursor->at += done;
    return done;
}

bool wgf_audio_priv_cursor_seek(wgf_audio_priv_cursor_t *cursor, long long offset, int origin)
{
    const wgf_audio_priv_reader_t *reader = &cursor->reader;
    long long to;
    if (origin == 2 && !reader->whole) return false; /* its end isn't known yet */
    to = origin == 0 ? offset : origin == 1 ? (long long)cursor->at + offset : (long long)reader->size + offset;
    if (to < 0 || to > (long long)reader->available) return false;
    cursor->at = (size_t)to;
    return true;
}

/* ---------------------------------------------- a streamed sound's decoder ---- */

typedef struct wgf_audio_priv_decoder_t {
    wgf_handle_t sound; /* what it decodes: reopened when the voice's sound changes */
    wgf_audio_priv_format_t format;
    int channels;
    /* the reader as the mixer last copied it, and the decoders' place in it */
    wgf_audio_priv_cursor_t cursor;
    bool unseekable; /* an Ogg opened while its file arrived: read on, or from the start again */
    drwav wav;
    drmp3 mp3;
    OggVorbis_File ogg;
    bool open;
    float buffer[CHUNK_FRAMES * 2];
    uint64_t start; /* the frame buffer[0] is */
    int count;      /* frames in the buffer */
    uint64_t next;  /* the frame the decoder reads next */
} wgf_audio_priv_decoder_t;

static size_t reader_read(void *user, void *out, size_t want)
{
    return wgf_audio_priv_cursor_read(&((wgf_audio_priv_decoder_t *)user)->cursor, out, want);
}

/* origin 0 from the start, 1 from here, 2 from the end, as each decoder numbers them */
static bool reader_seek(wgf_audio_priv_decoder_t *dec, long long offset, int origin)
{
    return wgf_audio_priv_cursor_seek(&dec->cursor, offset, origin);
}

static drwav_bool32 wav_seek(void *user, int offset, drwav_seek_origin origin)
{
    return reader_seek((wgf_audio_priv_decoder_t *)user, offset,
                       origin == DRWAV_SEEK_SET ? 0 : origin == DRWAV_SEEK_CUR ? 1 : 2);
}

static drwav_bool32 wav_tell(void *user, drwav_int64 *cursor)
{
    *cursor = (drwav_int64)((wgf_audio_priv_decoder_t *)user)->cursor.at;
    return DRWAV_TRUE;
}

static drmp3_bool32 mp3_seek(void *user, int offset, drmp3_seek_origin origin)
{
    return reader_seek((wgf_audio_priv_decoder_t *)user, offset,
                       origin == DRMP3_SEEK_SET ? 0 : origin == DRMP3_SEEK_CUR ? 1 : 2);
}

static drmp3_bool32 mp3_tell(void *user, drmp3_int64 *cursor)
{
    *cursor = (drmp3_int64)((wgf_audio_priv_decoder_t *)user)->cursor.at;
    return DRMP3_TRUE;
}

static size_t ogg_read(void *out, size_t size, size_t count, void *user)
{
    return size > 0 ? reader_read(user, out, size * count) / size : 0;
}

static int ogg_seek(void *user, ogg_int64_t offset, int whence)
{
    return reader_seek((wgf_audio_priv_decoder_t *)user, offset,
                       whence == SEEK_SET ? 0 : whence == SEEK_CUR ? 1 : 2)
               ? 0
               : -1;
}

static long ogg_tell(void *user)
{
    return (long)((wgf_audio_priv_decoder_t *)user)->cursor.at;
}

/* Whether a decoder may read on: the file whole, or the margin past where it is there. */
static bool may_read(const wgf_audio_priv_decoder_t *dec)
{
    return dec->cursor.reader.whole || dec->cursor.reader.available >= dec->cursor.at + ARRIVING_MARGIN;
}

static void decoder_shut(wgf_audio_priv_decoder_t *dec)
{
    if (dec->open) {
        if (dec->format == WGF_AUDIO_PRIV_FORMAT_WAV) drwav_uninit(&dec->wav);
        else if (dec->format == WGF_AUDIO_PRIV_FORMAT_MP3) drmp3_uninit(&dec->mp3);
        else ov_clear(&dec->ogg);
    }
    dec->open = false;
}

static void decoder_close(wgf_audio_priv_decoder_t *dec)
{
    if (dec == NULL) return;
    decoder_shut(dec);
    free(dec);
}

/* Opened from the start; false when it won't, or not enough has arrived to try. An Ogg
 * opened while its file arrives can't seek (vorbisfile would look for its end). */
static bool decoder_open(wgf_audio_priv_decoder_t *dec)
{
    decoder_shut(dec);
    dec->cursor.at = 0;
    dec->start = dec->next = 0;
    dec->count = 0;
    if (!may_read(dec)) return false;
    if (dec->format == WGF_AUDIO_PRIV_FORMAT_WAV) {
        dec->open = drwav_init(&dec->wav, reader_read, wav_seek, wav_tell, dec, NULL);
    } else if (dec->format == WGF_AUDIO_PRIV_FORMAT_MP3) {
        dec->open = drmp3_init(&dec->mp3, reader_read, mp3_seek, mp3_tell, NULL, dec, NULL);
    } else {
        const ov_callbacks callbacks = {ogg_read, ogg_seek, NULL, ogg_tell};
        const ov_callbacks unseekable = {ogg_read, NULL, NULL, NULL};
        dec->unseekable = !dec->cursor.reader.whole;
        dec->open = ov_open_callbacks(dec, &dec->ogg, NULL, 0, dec->unseekable ? unseekable : callbacks) == 0;
    }
    return dec->open;
}

static int decoder_fill(wgf_audio_priv_decoder_t *dec);

static bool decoder_seek(wgf_audio_priv_decoder_t *dec, uint64_t frame)
{
    bool sought;
    if (dec->unseekable) { /* from the start again when behind, then read on to it */
        if (frame < dec->next && !decoder_open(dec)) return false;
        while (dec->next + CHUNK_FRAMES <= frame) {
            if (!may_read(dec) || decoder_fill(dec) == 0) return false;
        }
        return true;
    }
    if (!may_read(dec)) return false;
    if (dec->format == WGF_AUDIO_PRIV_FORMAT_WAV) sought = drwav_seek_to_pcm_frame(&dec->wav, frame);
    else if (dec->format == WGF_AUDIO_PRIV_FORMAT_MP3) sought = drmp3_seek_to_pcm_frame(&dec->mp3, frame);
    else sought = ov_pcm_seek(&dec->ogg, (ogg_int64_t)frame) == 0;
    dec->next = frame;
    dec->count = 0;
    return sought;
}

/* The next chunk into the buffer; its frame count (0: the end, or what hasn't arrived). */
static int decoder_fill(wgf_audio_priv_decoder_t *dec)
{
    uint64_t got = 0;
    if (dec->format == WGF_AUDIO_PRIV_FORMAT_WAV) {
        got = drwav_read_pcm_frames_f32(&dec->wav, CHUNK_FRAMES, dec->buffer);
    } else if (dec->format == WGF_AUDIO_PRIV_FORMAT_MP3) {
        got = drmp3_read_pcm_frames_f32(&dec->mp3, CHUNK_FRAMES, dec->buffer);
    } else {
        float **planes;
        int section;
        while (got < CHUNK_FRAMES) {
            const long read = ov_read_float(&dec->ogg, &planes, (int)(CHUNK_FRAMES - got), &section);
            if (read == 0) break;
            if (read < 0) continue; /* a hole in the data: skipped */
            for (long f = 0; f < read; f++) {
                for (int c = 0; c < dec->channels; c++)
                    dec->buffer[(got + (uint64_t)f) * (uint64_t)dec->channels + (uint64_t)c] = planes[c][f];
            }
            got += (uint64_t)read;
        }
    }
    dec->start = dec->next;
    dec->count = (int)got;
    dec->next += got;
    return dec->count;
}

/* Frame `index` of a streamed sound, into `l` and `r`; false when it isn't there (past
 * the end, or not arrived). */
static bool decoder_frame(wgf_audio_priv_decoder_t *dec, uint64_t index, float *l, float *r)
{
    const float *frame;
    if (index < dec->start || index >= dec->start + (uint64_t)dec->count) {
        if (index != dec->next && !decoder_seek(dec, index)) return false; /* rewound, or jumped */
        if (!may_read(dec)) return false; /* not arrived: wait */
        if (decoder_fill(dec) == 0 || index >= dec->start + (uint64_t)dec->count) return false;
    }
    frame = &dec->buffer[(index - dec->start) * (uint64_t)dec->channels];
    *l = frame[0];
    *r = dec->channels > 1 ? frame[1] : frame[0];
    return true;
}

/* ---------------------------------------------------- a pushed voice's queue ---- */

/* A ring of interleaved frames, the game pushing in and the mixer taking out, both
 * under the lock; and where the mixer is between two frames (`a`, the one it plays, and
 * `b`, the next, which it took once it needed to look ahead), resampling linearly by
 * `t`, how far past `a` it is. t at 1 or more: `a` played, the next one wanted. */
typedef struct wgf_audio_priv_pushed_t {
    float *ring;
    int channels, capacity;
    int head, count; /* the oldest frame, and how many are queued */
    float a[2], b[2];
    bool has_b;
    double t;
    bool starved;  /* ran out, or nothing pushed since the start: running out isn't a new underrun */
    int underruns;
} wgf_audio_priv_pushed_t;

static void pushed_reset(wgf_audio_priv_pushed_t *pushed)
{
    pushed->head = pushed->count = 0;
    pushed->has_b = false;
    pushed->t = 1.0; /* the first frame wanted */
    pushed->starved = true;
}

/* The oldest frame taken into `to`, as stereo; false when one isn't queued. */
static bool pushed_pop(wgf_audio_priv_pushed_t *pushed, float *to)
{
    const float *frame;
    if (pushed->count == 0) return false;
    frame = &pushed->ring[pushed->head * pushed->channels];
    to[0] = frame[0];
    to[1] = pushed->channels > 1 ? frame[1] : frame[0];
    pushed->head = (pushed->head + 1) % pushed->capacity;
    pushed->count--;
    return true;
}

/* The frames a frame at `t` is made from, `a` and, between two, `b`, taken as needed;
 * false when the queue ran out first. `taken` counts the frames moved past. */
static bool pushed_ready(wgf_audio_priv_pushed_t *pushed, double *taken)
{
    while (pushed->t >= 1.0) { /* on to the next frame */
        if (pushed->has_b) {
            pushed->a[0] = pushed->b[0], pushed->a[1] = pushed->b[1];
            pushed->has_b = false;
        } else if (!pushed_pop(pushed, pushed->a)) {
            return false;
        }
        pushed->t -= 1.0;
        *taken += 1.0;
    }
    if (pushed->t > 0.0 && !pushed->has_b) { /* between two: the next one too */
        if (!pushed_pop(pushed, pushed->b)) return false;
        pushed->has_b = true;
    }
    return true;
}

/* Up to `frames` frames into `out` (stereo, written), stepping `step` frames of the queue
 * each: how many it made before the queue ran out (an underrun, once a time it runs out).
 * `taken` counts the frames it moved past. Under the lock. */
static int pushed_pull(wgf_audio_priv_pushed_t *pushed, float *out, int frames, double step, double *taken)
{
    for (int i = 0; i < frames; i++) {
        if (!pushed_ready(pushed, taken)) {
            if (!pushed->starved) pushed->underruns++;
            pushed->starved = true;
            return i;
        }
        out[i * 2] = pushed->a[0];
        out[i * 2 + 1] = pushed->a[1];
        if (pushed->t > 0.0) {
            out[i * 2] += (pushed->b[0] - pushed->a[0]) * (float)pushed->t;
            out[i * 2 + 1] += (pushed->b[1] - pushed->a[1]) * (float)pushed->t;
        }
        pushed->t += step;
    }
    return frames;
}

bool wgf_audio_priv_platform_pushed_start(wgf_handle_t voice, wgf_audio_priv_voice_t *voice_ptr)
{
    wgf_audio_priv_pushed_t *pushed = (wgf_audio_priv_pushed_t *)calloc(1, sizeof(*pushed));
    (void)voice;
    if (pushed == NULL) return false;
    pushed->ring =
        (float *)malloc(sizeof(float) * (size_t)voice_ptr->pushed_capacity * (size_t)voice_ptr->pushed_channels);
    if (pushed->ring == NULL) {
        free(pushed);
        return false;
    }
    pushed->channels = voice_ptr->pushed_channels;
    pushed->capacity = voice_ptr->pushed_capacity;
    pushed_reset(pushed);
    voice_ptr->pushed = pushed;
    return true;
}

int wgf_audio_priv_platform_pushed_push(wgf_handle_t voice, wgf_audio_priv_voice_t *voice_ptr, const float *samples,
                                        int frames)
{
    wgf_audio_priv_pushed_t *pushed = voice_ptr->pushed;
    int taken;
    (void)voice;
    if (pushed == NULL) return 0;
    taken = frames < pushed->capacity - pushed->count ? frames : pushed->capacity - pushed->count;
    for (int done = 0; done < taken;) { /* in at most two runs, around the ring's end */
        const int at = (pushed->head + pushed->count) % pushed->capacity;
        const int run = taken - done < pushed->capacity - at ? taken - done : pushed->capacity - at;
        memcpy(&pushed->ring[at * pushed->channels], &samples[done * pushed->channels],
               sizeof(float) * (size_t)run * (size_t)pushed->channels);
        pushed->count += run;
        done += run;
    }
    if (taken > 0) pushed->starved = false;
    return taken;
}

int wgf_audio_priv_platform_pushed_queued(wgf_handle_t voice, const wgf_audio_priv_voice_t *voice_ptr)
{
    (void)voice;
    return voice_ptr->pushed != NULL ? voice_ptr->pushed->count : 0;
}

int wgf_audio_priv_platform_pushed_underruns(wgf_handle_t voice, const wgf_audio_priv_voice_t *voice_ptr)
{
    (void)voice;
    return voice_ptr->pushed != NULL ? voice_ptr->pushed->underruns : 0;
}

void wgf_audio_priv_platform_pushed_clear(wgf_handle_t voice, wgf_audio_priv_voice_t *voice_ptr)
{
    (void)voice;
    if (voice_ptr->pushed != NULL) pushed_reset(voice_ptr->pushed);
}

static void pushed_free(wgf_audio_priv_pushed_t *pushed)
{
    if (pushed == NULL) return;
    free(pushed->ring);
    free(pushed);
}

/* ------------------------------------------------------------------- mixing ---- */

typedef struct job_t {
    wgf_handle_t voice, sound;
    unsigned generation;
    const float *pcm;           /* decoded */
    wgf_audio_priv_decoder_t *decoder; /* streamed */
    wgf_audio_priv_pushed_t *pushed;   /* a pushed voice's queue, taken from under the lock */
    wgf_audio_priv_format_t format;
    wgf_audio_priv_reader_t reader; /* streamed */
    int channels, rate;
    uint64_t frames;
    bool length_known;
    double position; /* frames */
    double low, high; /* what it plays, in frames: its segment, or the whole sound */
    float pitch, gain_l, gain_r;
    bool loop, done;
    double end;
    uint16_t bus; /* its bus's index, where buses are mixed apart */
} job_t;

/* ---- a bus mixed apart: while any bus has an effect ------------------------------------- */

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

typedef struct snapshot_t {
    job_t jobs[MOST_VOICES];
    int count;
    float master;
    bool apart;      /* buses mixed apart, each through its effects */
    uint16_t heard;  /* the effects bus's index: a voice's whose bus is gone */
    bus_job_t buses[BUSES];
    uint16_t order[BUSES]; /* the deepest first, so a bus is done before its parent */
    int bus_count;
} snapshot_t;

static void copy_bus(uint16_t index, uint16_t parent, float gain, void *user)
{
    snapshot_t *snapshot = (snapshot_t *)user;
    bus_job_t *b = &snapshot->buses[index];
    wgf_handle_t chain[WGF_AUDIO_PRIV_BUS_EFFECTS];
    const int length = wgf_audio_priv_effect_chain(index, chain);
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
    snapshot->order[snapshot->bus_count++] = index;
}

/* The buses and their effects, under the lock; the deepest first. */
static void copy_buses(snapshot_t *snapshot)
{
    for (int i = 0; i < BUSES; i++) snapshot->buses[i].present = false;
    snapshot->bus_count = 0;
    snapshot->heard = wgf_audio_priv_bus_index(wgf_bus_get_effects());
    wgf_audio_priv_bus_each(copy_bus, snapshot);
    for (int i = 0; i < snapshot->bus_count; i++) {
        bus_job_t *b = &snapshot->buses[snapshot->order[i]];
        uint16_t up = b->parent;
        b->depth = 0;
        while (up != 0 && b->depth < BUSES && snapshot->buses[up].present) {
            b->depth++;
            up = snapshot->buses[up].parent;
        }
    }
    for (int i = 1; i < snapshot->bus_count; i++) { /* by depth, deepest first */
        const uint16_t at = snapshot->order[i];
        int j = i - 1;
        while (j >= 0 && snapshot->buses[snapshot->order[j]].depth < snapshot->buses[at].depth) {
            snapshot->order[j + 1] = snapshot->order[j];
            j--;
        }
        snapshot->order[j + 1] = at;
    }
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

static void mix_job(job_t *job, float *out, int frames, int rate);

/* Every job into its bus, each bus through its effects and its volume into its parent, the
 * master into `out`; BUS_FRAMES at a time. */
static void mix_apart(snapshot_t *snapshot, float *out, int frames, int rate)
{
    static float buses[BUSES][BUS_FRAMES * 2]; /* the mixer's alone: one mix at a time */
    for (int start = 0; start < frames; start += BUS_FRAMES) {
        const int n = frames - start < BUS_FRAMES ? frames - start : BUS_FRAMES;
        for (int i = 0; i < snapshot->bus_count; i++) {
            memset(buses[snapshot->order[i]], 0, sizeof(float) * (size_t)n * 2);
        }
        for (int j = 0; j < snapshot->count; j++) {
            job_t *job = &snapshot->jobs[j];
            if (!job->done && snapshot->buses[job->bus].present) mix_job(job, buses[job->bus], n, rate);
        }
        for (int i = 0; i < snapshot->bus_count; i++) {
            const uint16_t at = snapshot->order[i];
            const bus_job_t *b = &snapshot->buses[at];
            const bool top = b->parent == 0 || !snapshot->buses[b->parent].present;
            float *to = top ? out + start * 2 : buses[b->parent];
            const float gain = b->gain * (top ? snapshot->master : 1.0f);
            for (int k = 0; k < b->count; k++) run_effect(&b->effects[k], buses[at], n, rate);
            for (int f = 0; f < n * 2; f++) to[f] += buses[at][f] * gain;
        }
    }
}

/* What the mixer let go of: its effects, no longer busy. Under the lock. */
static void release_buses(snapshot_t *snapshot)
{
    for (int i = 0; i < snapshot->bus_count; i++) {
        bus_job_t *b = &snapshot->buses[snapshot->order[i]];
        for (int k = 0; k < b->count; k++) b->effects[k].record->busy = false;
    }
}

static void copy_voice(wgf_handle_t voice, wgf_audio_priv_voice_t *voice_ptr, void *user)
{
    snapshot_t *snapshot = (snapshot_t *)user;
    const wgf_audio_priv_sound_t *sound_ptr;
    job_t *job;
    if (voice_ptr->state != WGF_PLAY_STATE_PLAYING || voice_ptr->fresh || snapshot->count == MOST_VOICES) return;
    sound_ptr = wgf_audio_priv_sound_of(voice_ptr->sound);
    if (voice_ptr->pushed == NULL &&
        (sound_ptr == NULL || sound_ptr->resource.status != WGF_RESOURCE_STATUS_READY || sound_ptr->sample_rate <= 0)) {
        return;
    }
    job = &snapshot->jobs[snapshot->count++];
    memset(job, 0, sizeof(*job));
    job->voice = voice;
    job->sound = voice_ptr->sound;
    job->generation = voice_ptr->generation;
    job->pitch = voice_ptr->pitch;
    if (voice_ptr->pushed != NULL) { /* its queue, at its rate */
        job->pushed = voice_ptr->pushed;
        job->rate = voice_ptr->pushed_rate;
        job->position = voice_ptr->position * (double)job->rate;
    } else {
        double start, end;
        job->pcm = sound_ptr->pcm;
        job->decoder = voice_ptr->decoder;
        job->format = sound_ptr->format;
        job->reader = sound_ptr->reader;
        job->length_known = sound_ptr->length_known;
        job->channels = sound_ptr->channels;
        job->rate = sound_ptr->sample_rate;
        job->frames = sound_ptr->frames;
        job->position = voice_ptr->position * (double)sound_ptr->sample_rate;
        wgf_audio_priv_voice_range(voice_ptr, &start, &end);
        job->low = floor(start * (double)sound_ptr->sample_rate + 0.5); /* the nearest frame */
        job->high = floor(end * (double)sound_ptr->sample_rate + 0.5);
        if (sound_ptr->length_known && job->high > (double)sound_ptr->frames) job->high = (double)sound_ptr->frames;
    }
    {
        float gain, pan, heard;
        wgf_audio_priv_spatial(voice_ptr, &gain, &pan);
        if (snapshot->apart) { /* the bus's volume, and the master's, are its bus's to give */
            const uint16_t bus = wgf_audio_priv_bus_index(voice_ptr->bus);
            job->bus = bus != 0 ? bus : snapshot->heard;
            heard = voice_ptr->volume * gain;
        } else {
            heard = voice_ptr->volume * gain * snapshot->master * wgf_audio_priv_bus_heard(voice_ptr->bus);
        }
        if (job->pushed != NULL ? voice_ptr->pushed_channels == 1 : job->channels == 1) {
            /* mono: equal power, as the web's StereoPannerNode, so it is as loud wherever it is */
            const float angle = (pan + 1.0f) * 0.78539816f;
            job->gain_l = pan >= 1.0f ? 0.0f : heard * cosf(angle);
            job->gain_r = pan <= -1.0f ? 0.0f : heard * sinf(angle);
        } else { /* stereo: a balance, the far side turned down */
            job->gain_l = heard * (pan > 0.0f ? 1.0f - pan : 1.0f);
            job->gain_r = heard * (pan < 0.0f ? 1.0f + pan : 1.0f);
        }
    }
    job->loop = voice_ptr->loop;
    voice_ptr->busy = true;
}

/* Frame `index` of a decoded sound. */
static void pcm_frame(const job_t *job, uint64_t index, float *l, float *r)
{
    const float *frame = &job->pcm[index * (uint64_t)job->channels];
    *l = frame[0];
    *r = job->channels > 1 ? frame[1] : frame[0];
}

/* A pushed voice's queue summed into `out`, taken under the lock a chunk at a time, while
 * the game hasn't changed the voice (played, paused, stopped, re-pitched) since the copy. */
static void mix_pushed(job_t *job, float *out, int frames, int rate)
{
    static float chunk[CHUNK_FRAMES * 2]; /* the mixer's alone: one mix at a time */
    const double step = (double)job->pitch * (double)job->rate / (double)rate;
    if (job->pitch == 0.0f) return; /* held where it is: silent, nothing taken */
    for (int done = 0; done < frames;) {
        const int n = frames - done < CHUNK_FRAMES ? frames - done : CHUNK_FRAMES;
        const wgf_audio_priv_voice_t *voice_ptr;
        double taken = 0.0;
        int made = 0;
        wgf_audio_priv_lock();
        voice_ptr = wgf_audio_priv_voice_of(job->voice);
        if (voice_ptr != NULL && voice_ptr->generation == job->generation && !voice_ptr->dying) {
            made = pushed_pull(job->pushed, chunk, n, step, &taken);
        }
        wgf_audio_priv_unlock();
        for (int i = 0; i < made; i++) {
            out[(done + i) * 2] += chunk[i * 2] * job->gain_l;
            out[(done + i) * 2 + 1] += chunk[i * 2 + 1] * job->gain_r;
        }
        job->position += taken;
        if (made < n) return; /* ran out, or changed: the rest silent */
        done += n;
    }
}

/* `job` summed into `out`, `frames` frames at `rate`, linearly interpolated. */
static void mix_job(job_t *job, float *out, int frames, int rate)
{
    const double step = (double)job->pitch * (double)job->rate / (double)rate;
    const double length = job->high - job->low;
    if (job->pushed != NULL) {
        mix_pushed(job, out, frames, rate);
        return;
    }
    if (job->pitch == 0.0f || length <= 0.0) return; /* held where it is: silent */
    if (job->pcm == NULL) {
        if (job->decoder != NULL && job->decoder->sound != job->sound) { /* the voice's sound changed */
            decoder_close(job->decoder);
            job->decoder = NULL;
        }
        if (job->decoder == NULL) {
            job->decoder = (wgf_audio_priv_decoder_t *)calloc(1, sizeof(wgf_audio_priv_decoder_t));
            if (job->decoder == NULL) return;
            job->decoder->sound = job->sound;
            job->decoder->format = job->format;
            job->decoder->channels = job->channels;
        }
        job->decoder->cursor.reader = job->reader;
        if (!job->decoder->open && !decoder_open(job->decoder)) return; /* not enough there yet */
    }
    for (int i = 0; i < frames; i++) {
        const uint64_t index = (uint64_t)floor(job->position);
        const float t = (float)(job->position - floor(job->position));
        uint64_t following = index + 1;
        float l0, r0, l1, r1;
        if ((double)following >= job->high) following = job->loop ? (uint64_t)job->low : (uint64_t)job->high - 1;
        if (job->pcm != NULL) {
            pcm_frame(job, index < job->frames ? index : job->frames - 1, &l0, &r0);
            pcm_frame(job, following, &l1, &r1);
        } else if (!decoder_frame(job->decoder, index, &l0, &r0)) {
            if ((double)index >= job->high) { /* the end */
                job->done = !job->loop;
                job->end = job->high;
                if (job->done) return;
                job->position = job->low;
                continue;
            }
            return; /* not arrived: wait, where it is */
        } else if (!decoder_frame(job->decoder, following, &l1, &r1)) {
            l1 = l0;
            r1 = r0;
        }
        out[i * 2] += (l0 + (l1 - l0) * t) * job->gain_l;
        out[i * 2 + 1] += (r0 + (r1 - r0) * t) * job->gain_r;
        job->position += step;
        if (job->position >= job->high) {
            if (!job->loop) {
                job->done = true;
                job->end = job->high;
                return;
            }
            job->position = job->low + fmod(job->position - job->low, length);
        } else if (job->position < job->low) {
            if (!job->loop) {
                job->done = true;
                job->end = job->low;
                return;
            }
            job->position = job->high - fmod(job->low - job->position, length);
        }
    }
}

void wgf_audio_priv_mix(float *out, int frames, int rate)
{
    static snapshot_t snapshot; /* the mixer's alone: one mix at a time */
    memset(out, 0, sizeof(float) * (size_t)frames * 2);
    if (rate <= 0) return;
    wgf_audio_priv_lock();
    snapshot.count = 0;
    snapshot.master = wgf_audio_priv_get_volume();
    snapshot.apart = wgf_audio_priv_effects_any() && !wgf_audio_priv_is_paused(); /* paused: silent, tails held */
    snapshot.bus_count = 0;
    if (snapshot.apart) copy_buses(&snapshot); /* before the voices: their buses' indices */
    if (!wgf_audio_priv_is_paused()) wgf_audio_priv_voice_each(copy_voice, &snapshot);
    wgf_audio_priv_unlock();

    if (snapshot.apart) {
        mix_apart(&snapshot, out, frames, rate);
    } else {
        for (int j = 0; j < snapshot.count; j++) mix_job(&snapshot.jobs[j], out, frames, rate);
    }

    wgf_audio_priv_lock();
    release_buses(&snapshot);
    for (int j = 0; j < snapshot.count; j++) {
        const job_t *job = &snapshot.jobs[j];
        wgf_audio_priv_voice_t *voice_ptr = wgf_audio_priv_voice_of(job->voice);
        if (voice_ptr == NULL) {
            decoder_close(job->decoder); /* can't be: a busy voice isn't freed; but never leak */
            continue;
        }
        voice_ptr->busy = false;
        voice_ptr->decoder = job->decoder;
        if (voice_ptr->generation != job->generation || voice_ptr->dying) continue; /* changed meanwhile */
        if (job->done) wgf_audio_priv_voice_complete(voice_ptr, job->end / (double)job->rate);
        else voice_ptr->position = job->position / (double)job->rate;
    }
    wgf_audio_priv_unlock();
}

/* ------------------------------------------------------------- the device ---- */

#if !defined(SOKOL_DUMMY_BACKEND)
static int device_rate; /* read once at the start, under the lock: the callback must not
                           call sokol_audio (saudio_shutdown clears its state) */
static float device_stereo[CHUNK_FRAMES * 2];

static void device_callback(float *buffer, int frames, int channels)
{
    int rate;
    wgf_audio_priv_lock();
    rate = device_rate;
    wgf_audio_priv_unlock();
    if (channels == 2) {
        wgf_audio_priv_mix(buffer, frames, rate);
        return;
    }
    for (int done = 0; done < frames;) { /* another layout: mixed in stereo, then spread */
        const int n = frames - done < CHUNK_FRAMES ? frames - done : CHUNK_FRAMES;
        wgf_audio_priv_mix(device_stereo, n, rate);
        for (int i = 0; i < n; i++) {
            for (int c = 0; c < channels; c++) {
                buffer[(done + i) * channels + c] =
                    channels == 1 ? (device_stereo[i * 2] + device_stereo[i * 2 + 1]) * 0.5f
                                  : (c < 2 ? device_stereo[i * 2 + c] : 0.0f);
            }
        }
        done += n;
    }
}
#endif

#if !defined(SOKOL_DUMMY_BACKEND)
/* saudio_setup was called: saudio_shutdown must be too, a device or not, or the next
 * start's setup asserts (a runner with no sound card stops and starts audio again). */
static bool device_set_up;
#endif

void wgf_audio_priv_platform_start(void)
{
#if !defined(SOKOL_DUMMY_BACKEND)
    saudio_desc desc;
    memset(&desc, 0, sizeof(desc));
    desc.num_channels = 2;
    desc.stream_cb = device_callback;
    saudio_setup(&desc);
    device_set_up = true;
    if (!saudio_isvalid()) {
        wgf_log_warn("wgf_audio: no audio device; voices play on, unheard");
        return;
    }
    wgf_audio_priv_lock();
    device_rate = saudio_sample_rate();
    wgf_audio_priv_unlock();
#endif
}

void wgf_audio_priv_platform_stop(void)
{
#if !defined(SOKOL_DUMMY_BACKEND)
    if (device_set_up) saudio_shutdown(); /* stops the device's thread before anything is freed */
    device_set_up = false;
    device_rate = 0;
#endif
}

void wgf_audio_priv_platform_apply(wgf_handle_t voice, wgf_audio_priv_voice_t *voice_ptr)
{
    (void)voice;
    (void)voice_ptr; /* the mixer reads the voice itself */
}

double wgf_audio_priv_platform_position(wgf_handle_t voice, const wgf_audio_priv_voice_t *voice_ptr)
{
    (void)voice;
    return voice_ptr->position;
}

void wgf_audio_priv_platform_free_voice(wgf_handle_t voice, wgf_audio_priv_voice_t *voice_ptr)
{
    (void)voice;
    decoder_close(voice_ptr->decoder);
    voice_ptr->decoder = NULL;
    pushed_free(voice_ptr->pushed);
    voice_ptr->pushed = NULL;
}

void wgf_audio_priv_platform_update(void)
{
}

/* ---- effects' state ---------------------------------------------------------------------- */

bool wgf_audio_priv_platform_effect_make(wgf_handle_t effect, wgf_audio_priv_effect_t *e)
{
    effect_state_t *state = (effect_state_t *)calloc(1, sizeof(effect_state_t));
    bool ok;
    (void)effect;
    if (state == NULL) return false;
#if !defined(SOKOL_DUMMY_BACKEND)
    state->rate = device_rate > 0 ? device_rate : 48000; /* the device's, once it has started */
#else
    state->rate = 48000;
#endif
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

void wgf_audio_priv_platform_buses(void)
{
    /* the mixer reads the buses itself */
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

typedef struct letting_go_t {
    wgf_handle_t sound;
    bool busy;
} letting_go_t;

static void find_busy(wgf_handle_t voice, wgf_audio_priv_voice_t *voice_ptr, void *user)
{
    (void)voice;
    if (voice_ptr->busy) ((letting_go_t *)user)->busy = true;
}

static void close_over(wgf_handle_t voice, wgf_audio_priv_voice_t *voice_ptr, void *user)
{
    (void)voice;
    if (voice_ptr->sound != ((const letting_go_t *)user)->sound) return;
    decoder_close(voice_ptr->decoder); /* the main thread's: voices aren't busy */
    voice_ptr->decoder = NULL;
}

bool wgf_audio_priv_mix_let_go(wgf_handle_t sound)
{
    letting_go_t letting_go = {sound, false};
    /* any voice: one whose sound was changed while busy still mixes its old one */
    wgf_audio_priv_voice_each(find_busy, &letting_go);
    if (letting_go.busy) return false;
    wgf_audio_priv_voice_each(close_over, &letting_go);
    return true;
}

void wgf_audio_priv_platform_master(float volume, bool paused)
{
    (void)volume;
    (void)paused; /* the mixer reads them itself */
}

bool wgf_audio_priv_platform_is_blocked(void)
{
    return false;
}
