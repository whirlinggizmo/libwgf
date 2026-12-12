#ifndef WGF_AUDIO_PRIV_H
#define WGF_AUDIO_PRIV_H

#include "wgf_core_handle_priv.h" /* WGF_CORE_PRIV_CALLER */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "wgf_core_resource_priv.h"
#include "wgf_handle.h"
#include "wgf_play_state.h"

/* audio's private parts, shared by its files: the lock, the sounds' records, and each
 * platform's half of a sound's load (wgf_audio_sound_native.c, wgf_audio_sound_web.c). */

/* The audio lock: what the mixer shares with the game thread (voices, sounds, the
 * reader's count, the mixer's settings, the pools) changes only under it. Not
 * recursive: an audio call doesn't take it inside another. Set up by the first sound. */
void wgf_audio_priv_lock(void);
void wgf_audio_priv_unlock(void);

/* Audio joins core's part list and its lock is made (wgf_audio.c): by the first sound.
 * Its stop frees every sound (wgf_audio_priv_sound_stop_all), then the lock. */
void wgf_audio_priv_install(void);
void wgf_audio_priv_sound_stop_all(void);

typedef enum wgf_audio_priv_format_t {
    WGF_AUDIO_PRIV_FORMAT_NONE = 0,
    WGF_AUDIO_PRIV_FORMAT_WAV,
    WGF_AUDIO_PRIV_FORMAT_MP3,
    WGF_AUDIO_PRIV_FORMAT_OGG
} wgf_audio_priv_format_t;

/* A streamed sound's file, natively: its bytes, and how many have arrived. A file that
 * is local has them all, stored at once (bytes); one still arriving (core's arrival) is
 * read into blocks as it comes, behind a table made once, so what the mixer reads
 * never moves. Copied under the lock; the bytes below `available` never change. */
#define WGF_AUDIO_PRIV_BLOCK (256 * 1024)
#define WGF_AUDIO_PRIV_BLOCKS 8192 /* 2 GB: the most a file arriving can be */
typedef struct wgf_audio_priv_reader_t {
    unsigned char *bytes;   /* a whole file */
    unsigned char **blocks; /* or one arriving: WGF_AUDIO_PRIV_BLOCK bytes each */
    size_t size;            /* the whole file's, once whole */
    size_t available;       /* arrived so far, from the start */
    bool whole;             /* all of it there */
} wgf_audio_priv_reader_t;

/* A place in a reader's bytes, read as a decoder reads a file: up to what has arrived,
 * which reads as the end for now. seek's origin is 0 from the start, 1 from here, 2 from
 * the end (only once whole); false, and nothing moved, past what has arrived. */
typedef struct wgf_audio_priv_cursor_t {
    wgf_audio_priv_reader_t reader;
    size_t at;
} wgf_audio_priv_cursor_t;
size_t wgf_audio_priv_cursor_read(wgf_audio_priv_cursor_t *cursor, void *out, size_t want);
bool wgf_audio_priv_cursor_seek(wgf_audio_priv_cursor_t *cursor, long long offset, int origin);

/* A named segment of a decoded sound (CONVENTIONS.md: a named segment is added to the
 * resource and selected by name on the object). Each allocated on its own and never
 * moved until its sound is freed, so a voice may point at it and its name be returned;
 * adding the same name again changes its range in place. */
typedef struct wgf_audio_priv_segment_t {
    char name[32];
    double start, end; /* seconds, as requested; the end clamped to the sound's length when used */
} wgf_audio_priv_segment_t;

typedef struct wgf_audio_priv_sound_t {
    wgf_core_priv_resource_t resource; /* first: the resource core's (status, path, references) */
    bool streamed;
    wgf_audio_priv_format_t format;
    int channels;    /* 1 or 2 */
    int sample_rate; /* natively; on the web the browser's */
    uint64_t frames; /* natively: sample frames, a channel's samples */
    float duration;  /* seconds */
    bool length_known; /* frames and duration: false for a file arriving that doesn't state it */
    float *pcm;      /* natively, decoded: interleaved */
    wgf_audio_priv_reader_t reader; /* natively, streamed */
    struct wgf_audio_priv_arriving_t *arriving; /* natively, its file arriving: the main thread's */
    wgf_audio_priv_segment_t **segments; /* decoded only; changed under the lock */
    int segment_count, segment_capacity;
    int polyphony; /* its plays at once (wgf_sound_play); 0 until set: WGF_AUDIO_PRIV_POLYPHONY */
    wgf_handle_t bus; /* its plays' (wgf_sound_set_bus); 0, or one gone: effects */
    bool unsuspendable; /* its plays sound while the game is suspended (wgf_sound_set_suspendable false) */
} wgf_audio_priv_sound_t;

/* A sound's plays at once until set, and every sound's (wgf_sound_play). */
#define WGF_AUDIO_PRIV_POLYPHONY 8
#define WGF_AUDIO_PRIV_PLAYS 64

/* The segment of `sound_ptr` named `name`; NULL for none. Under the lock. */
wgf_audio_priv_segment_t *wgf_audio_priv_sound_segment(const wgf_audio_priv_sound_t *sound_ptr, const char *name);

/* The sound `sound` is, decoded or streamed; NULL for anything else. Under the lock when
 * another thread may read it. */
wgf_audio_priv_sound_t *wgf_audio_priv_sound_of_at(wgf_handle_t sound, const char *caller);
#define wgf_audio_priv_sound_of(sound) wgf_audio_priv_sound_of_at((sound), WGF_CORE_PRIV_CALLER)

/* Each platform's half of a sound's load and life: prepare on any thread (the file at
 * `path`), finish on the main thread, discard what was prepared, free what a record
 * contains. finish publishes into the record under the lock. */
void *wgf_audio_priv_sound_prepare(const char *path, bool streamed);
/* Natively, a streamed sound's file still arriving (the loader's arrive, core's
 * arrival): read as it comes, READY once its start decodes, its length set once known.
 * On the web never called. feed, once an update (audio's part), reads what came. */
void wgf_audio_priv_sound_arrive(wgf_handle_t sound, wgf_audio_priv_sound_t *record, const char *path,
                                 wgf_handle_t arrival);
void wgf_audio_priv_sound_feed(void);
wgf_core_priv_load_step_t wgf_audio_priv_sound_finish(void *prepared, wgf_handle_t sound,
                                                      wgf_audio_priv_sound_t *record);
void wgf_audio_priv_sound_discard(void *prepared);
void wgf_audio_priv_sound_free(wgf_handle_t sound, wgf_audio_priv_sound_t *record);
/* A sound loads again in place (wgf_asset_reload): finish, called for one that is READY,
 * releases what the record contained as it takes the new. Natively it returns
 * WGF_CORE_PRIV_LOAD_MORE while the mixer is working on a voice, which may be reading the
 * old samples; on the web the new sound is decoded apart, and takes the old one's place
 * only once it is ready. A voice playing it then starts again
 * (wgf_audio_priv_voice_restart). */
/* A sound made from samples (wgf_sound_create_from_samples), checked: `frames` frames of
 * `channels`, interleaved, copied into `record` (natively its pcm, on the web an AudioBuffer)
 * with its rate, channels, and length. False without the memory. On the main thread. */
bool wgf_audio_priv_sound_from_samples(wgf_handle_t sound, wgf_audio_priv_sound_t *record, const float *samples,
                                       int frames, int channels, int sample_rate);
/* At audio's stop, after every sound is freed: what the platform retains for them all. */
void wgf_audio_priv_sound_stop(void);

/* ------------------------------------------------------------------ voices ---- */

struct wgf_audio_priv_decoder_t; /* natively, a streamed sound's decoder (wgf_audio_mix.c) */

/* A voice's record: the game thread sets it under the lock; natively the mixer reads it
 * under the lock, and works on a copy outside it. */
typedef struct wgf_audio_priv_voice_t {
    wgf_handle_t sound; /* a reference retained; 0 none */
    const wgf_audio_priv_segment_t *segment; /* its sound's, played as the whole; NULL the whole sound */
    wgf_play_state_t state;
    bool loop;
    float volume, pitch, pan;
    double position;     /* seconds from the sound's start */
    bool fresh;          /* played and not yet started: from the start in pitch's direction */
    unsigned generation; /* bumped by every change the mixer's copy mustn't write over (play,
                            stop, a position, a sound) */
    bool busy;           /* natively: the mixer is working on a copy, outside the lock */
    bool dying;          /* destroyed while busy: freed by the next sweep */
    wgf_handle_t let_go; /* natively: a sound let go of while busy: released by the next sweep */
    struct wgf_audio_priv_decoder_t *decoder; /* natively, streamed: the mixer's */
    bool played;         /* wgf_sound_play's: let go of by the sweep once COMPLETE */
    unsigned long long started; /* played: when, in plays, so the oldest is taken first */
    wgf_handle_t bus; /* heard through (wgf_bus.h); 0: effects */
    bool spatial;         /* heard from `place` by the listener */
    bool unsuspendable;  /* plays on while the game is suspended (wgf_voice_set_suspendable false) */
    bool held;            /* PLAYING to the game, held PAUSED while the game is (wgf_loop_set_suspended) */
    float place[3], range[2];
    /* a pushed voice's (wgf_voice_create_pushed): its rate (0 for a voice of a sound),
       channels, and capacity in frames; natively, its queue (wgf_audio_mix.c), the
       platform's, under the lock */
    int pushed_rate, pushed_channels, pushed_capacity;
    struct wgf_audio_priv_pushed_t *pushed;
} wgf_audio_priv_voice_t;

/* What a voice plays, in seconds of its sound: its segment's range (the end clamped to
 * the sound's length), or the whole sound. Under the lock. */
void wgf_audio_priv_voice_range(const wgf_audio_priv_voice_t *voice_ptr, double *start, double *end);

/* The voice `voice` is; NULL for anything else. Under the lock. */
wgf_audio_priv_voice_t *wgf_audio_priv_voice_of_at(wgf_handle_t voice, const char *caller);
#define wgf_audio_priv_voice_of(voice) wgf_audio_priv_voice_of_at((voice), WGF_CORE_PRIV_CALLER)

/* Every voice, for the mixer, under the lock: calls `each` with each live one. */
void wgf_audio_priv_voice_each(void (*each)(wgf_handle_t voice, wgf_audio_priv_voice_t *voice_ptr, void *user),
                               void *user);
/* Each PLAYING voice that is suspendable held where it is while the game is suspended
 * (wgf_core_priv_is_suspended), and each one held let go once it isn't, or once it is always
 * running; under the lock. A held voice reads PLAYING to the game. */
void wgf_audio_priv_voice_hold(void);

/* Buses (wgf_audio_bus.c): what a voice on `bus` (0, or one gone: effects) is heard at,
 * under the lock, from any thread; whether `bus` is one; their fades stepped, once a
 * frame (audio's update); and the table let go of at audio's stop. Whether audio runs
 * (its lock made). */
float wgf_audio_priv_bus_heard(wgf_handle_t bus);
bool wgf_audio_priv_bus_is(wgf_handle_t bus);
void wgf_audio_priv_bus_update(float dt);
void wgf_audio_priv_bus_reset(void);
bool wgf_audio_priv_is_running(void);

/* Effects (wgf_audio_effect.c). A bus has at most 8, a delay's line 2 seconds. Each effect's
 * record never moves; its settings are written under the lock, so the mixer may read them
 * there, and `state` is the platform's (natively the mixer's lines and filters). */
#define WGF_AUDIO_PRIV_MOST_BUSES 64
#define WGF_AUDIO_PRIV_BUS_EFFECTS 8
#define WGF_AUDIO_PRIV_DELAY_MOST 2.0f

typedef struct wgf_audio_priv_effect_t {
    int kind;   /* wgf_effect_kind_t */
    int filter; /* wgf_filter_kind_t */
    wgf_handle_t bus;
    bool enabled;
    float cutoff, resonance, time, feedback, room, damping, mix;
    void *state;
    bool busy;  /* natively: the mixer is working on it, outside the lock */
    bool dying; /* destroyed: freed once it isn't busy, by the sweep */
} wgf_audio_priv_effect_t;

/* Effects are an optional part: the first effect sets these hooks, and audio, buses, and the
 * mixer reach effects through them alone, so an application without one doesn't link them.
 * NULL until then.
 *   sweep      audio's update: what was destroyed while busy, freed
 *   reset      audio's stop: every effect freed, the hooks NULL again
 *   bus_gone   a bus is being destroyed (under the lock): its effects with it
 *   buses      after a change to a bus (under the lock): the web carries every bus into its nodes
 *   start      audio started, or the first effect made while it runs: the web's buses as nodes,
 *              every voice moved into its bus's
 *   mix_begin  natively, under the lock: whether buses are mixed apart, their effects copied
 *   mix        natively, outside it: `jobs` mixes each voice into its bus's mix (`buses` by index,
 *              NULL for one not mixed), each bus through its effects into its parent's, into `out`
 *   mix_end    natively, under the lock: the effects let go of
 * A hook a platform doesn't have is NULL. */
typedef struct wgf_audio_priv_effect_hooks_t {
    void (*sweep)(void);
    void (*reset)(void);
    void (*bus_gone)(wgf_handle_t bus);
    void (*buses)(void);
    void (*start)(void);
    bool (*mix_begin)(void);
    void (*mix)(float *out, int frames, int rate,
                void (*jobs)(float *const *buses, int frames, int rate, void *user), void *user);
    void (*mix_end)(void);
} wgf_audio_priv_effect_hooks_t;

void wgf_audio_priv_set_effect_hooks(const wgf_audio_priv_effect_hooks_t *hooks);
const wgf_audio_priv_effect_hooks_t *wgf_audio_priv_get_effect_hooks(void);
/* The platform's hooks filled in (wgf_audio_effect_mix.c natively, wgf_audio_effect_web.c). */
void wgf_audio_priv_platform_effect_hooks(wgf_audio_priv_effect_hooks_t *hooks);
/* Natively, the device's rate; 0 before it starts, or without one. */
int wgf_audio_priv_platform_rate(void);

/* A bus's effects, in order, into `effects` (room for 8): how many. Under the lock. */
int wgf_audio_priv_effect_chain(uint16_t bus_index, wgf_handle_t *effects);
/* The record of `effect`, dying or not; NULL for anything else. Under the lock. */
wgf_audio_priv_effect_t *wgf_audio_priv_effect_record(wgf_handle_t effect);
/* Whether any bus has an effect. Under the lock. */
bool wgf_audio_priv_effects_any(void);
/* A bus's index in its table, which the mixer's arrays are by; 0 for a handle that isn't a bus. */
uint16_t wgf_audio_priv_bus_index(wgf_handle_t bus);
/* Every bus, for the mixer, under the lock: its index, its parent's (0 for the master), and the
 * gain its own volume gives (0 muted). */
void wgf_audio_priv_bus_each(void (*each)(uint16_t index, uint16_t parent, float gain, void *user), void *user);
/* Every bus by its handle, likewise: its parent's handle (0 for the master), and its own gain. */
void wgf_audio_priv_bus_each_handle(void (*each)(wgf_handle_t bus, wgf_handle_t parent, float gain, void *user),
                                    void *user);

/* Each platform's half of effects, on the main thread:
 *   effect_make   its state made, before the mixer can see it (not under the lock): false out of memory
 *   effect_apply  a setting changed (under the lock): the web carries it into its nodes
 *   effect_chain  a bus's effects added, removed, enabled, or disabled (under the lock): the web
 *                 rewires the bus
 *   effect_free   its state freed (not under the lock; never while busy) */
bool wgf_audio_priv_platform_effect_make(wgf_handle_t effect, wgf_audio_priv_effect_t *e);
void wgf_audio_priv_platform_effect_apply(wgf_handle_t effect, wgf_audio_priv_effect_t *e);
void wgf_audio_priv_platform_effect_chain(wgf_handle_t bus);
void wgf_audio_priv_platform_effect_free(wgf_handle_t effect, wgf_audio_priv_effect_t *e);

/* The mixer's settings (wgf_audio.h), read under the lock. */
float wgf_audio_priv_get_volume(void);
bool wgf_audio_priv_is_paused(void);

/* Each platform's half of voices (wgf_audio_mix.c natively, wgf_audio_voice_web.c on the
 * web). All on the main thread, under the lock but free_voice:
 *   start      audio's install: the device (natively), the context (the web)
 *   stop       audio's stop, every voice already freed
 *   apply      after any change to `voice_ptr`: the web carries it into its nodes
 *   position   where it is now, in seconds (the web queries the audio clock)
 *   free_voice its platform state released (the lock not held; never while busy)
 *   update     once a frame (the part's update): the web's ended voices to COMPLETE */
void wgf_audio_priv_platform_start(void);
void wgf_audio_priv_platform_stop(void);
void wgf_audio_priv_platform_apply(wgf_handle_t voice, wgf_audio_priv_voice_t *voice_ptr);
double wgf_audio_priv_platform_position(wgf_handle_t voice, const wgf_audio_priv_voice_t *voice_ptr);
void wgf_audio_priv_platform_free_voice(wgf_handle_t voice, wgf_audio_priv_voice_t *voice_ptr);
void wgf_audio_priv_platform_update(void);
/* The master volume or pause changed: the web carries it into its master gain. */
void wgf_audio_priv_platform_master(float volume, bool paused);
/* Whether the platform is holding sound back until an input (wgf_audio_is_blocked): the
 * web's, before or after audio starts. */
bool wgf_audio_priv_platform_is_blocked(void);

/* A pushed voice's queue (wgf_voice_create_pushed), each platform's: natively a ring the
 * mixer takes from, on the web one in JS a ScriptProcessorNode takes from. All on the
 * main thread under the lock; the queue is let go of by free_voice.
 *   pushed_start      made, for the voice's rate, channels, and capacity; false without memory
 *   pushed_push       `frames` frames of interleaved floats queued, as many as there is room
 *                     for: how many
 *   pushed_queued     frames queued
 *   pushed_underruns  times it ran out while playing, after having had samples
 *   pushed_clear      emptied (stop), its next start not an underrun */
bool wgf_audio_priv_platform_pushed_start(wgf_handle_t voice, wgf_audio_priv_voice_t *voice_ptr);
int wgf_audio_priv_platform_pushed_push(wgf_handle_t voice, wgf_audio_priv_voice_t *voice_ptr, const float *samples,
                                        int frames);
int wgf_audio_priv_platform_pushed_queued(wgf_handle_t voice, const wgf_audio_priv_voice_t *voice_ptr);
int wgf_audio_priv_platform_pushed_underruns(wgf_handle_t voice, const wgf_audio_priv_voice_t *voice_ptr);
void wgf_audio_priv_platform_pushed_clear(wgf_handle_t voice, wgf_audio_priv_voice_t *voice_ptr);

/* A voice reached its end (natively, the mixer's write-back; on the web, 'ended'): to
 * COMPLETE at its end, under the lock. */
void wgf_audio_priv_voice_complete(wgf_audio_priv_voice_t *voice_ptr, double end);

/* Voices' sweep, once a frame and at stop: what was destroyed or let go of while busy,
 * and a voice whose sound failed, to COMPLETE. */
void wgf_audio_priv_voice_sweep(void);
/* The plays of `sound` (wgf_sound_play) sounding now, 0 for every sound's: for tests. */
int wgf_audio_priv_play_count(wgf_handle_t sound);
/* audio's stop: every voice freed. */
void wgf_audio_priv_voice_stop_all(void);
/* `sound` has loaded again: each voice PLAYING or PAUSED on it is at its start again, in
 * the new sound. Under the lock. */
void wgf_audio_priv_voice_restart(wgf_handle_t sound);
/* Natively, before a sound's samples or file are freed to be loaded again: false while the
 * mixer is working on a voice (its copy may point at them); else every voice's decoder
 * over `sound` closed, to open on the new file. Under the lock. */
bool wgf_audio_priv_mix_let_go(wgf_handle_t sound);

/* Natively: mix `frames` frames of every playing voice into `out`, interleaved stereo,
 * at `rate` frames a second (the device's callback, or a test pulling the mixer). */
void wgf_audio_priv_mix(float *out, int frames, int rate);

/* What the listener makes of a voice: its gain (1 for a voice that isn't spatial) and its
 * pan, its own and its side's (wgf_audio.c). Under the lock. */
void wgf_audio_priv_spatial(const wgf_audio_priv_voice_t *voice_ptr, float *gain, float *pan);

#endif /* WGF_AUDIO_PRIV_H */
