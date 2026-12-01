/* A sound's load, on the web, where the browser does all audio (docs/ROADMAP.md, phase
 * 2): the file's bytes read through fs; a decoded sound passed to decodeAudioData, its
 * AudioBuffer stored in a JS table by the sound's handle; a streamed one made a blob URL,
 * which an <audio> element plays (the same element reads its length now). The browser
 * works outside the frame, so finish queries in each update until it's done
 * (WGF_CORE_PRIV_LOAD_WAIT). The wasm doesn't have a decoder. A streamed sound whose file
 * isn't in the cache (core's arrival, phase 3) is fetched by its element alone, from
 * its URL, playing as it arrives: the redirects' URLs tried in turn while one fails
 * before it starts, READY at its metadata, its length 0 until the browser knows it,
 * FAILED on the element's error. */
#include <emscripten.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_audio_priv.h"
#include "wgf_core_fs_priv.h"
#include "wgf_core_load_priv.h"
#include "wgf_log.h"

/* The browser's side: one AudioContext, made by the first sound (it waits, suspended,
 * for the page's first input), and the sounds by handle: {state: 0 decoding, 1 ready,
 * 2 failed; buffer, the decoded AudioBuffer; url and element, a streamed sound's}. A
 * file's sound is made in `loading`, and takes its place in `sounds` once it is ready
 * (wgf_audio_js_sound_commit): one loaded again plays as it was until then, and stays as
 * it was if the new file fails. */
EM_JS(void, wgf_audio_js_sound_start, (int handle, int streamed, const unsigned char *bytes, int size, int type), {
    var audio = Module.wgf_audio || (Module.wgf_audio = {context: null, sounds: new Map()});
    var entry = {state: 0, buffer: null, url: null, element: null, duration: 0};
    var data = HEAPU8.slice(bytes, bytes + size); /* a copy: decodeAudioData detaches it */
    (audio.loading || (audio.loading = new Map())).set(handle, entry);
    if (!audio.context) audio.context = new (window.AudioContext || window.webkitAudioContext)();
    if (streamed) {
        var mime = ["", "audio/wav", "audio/mpeg", "audio/ogg"][type] || "";
        entry.url = URL.createObjectURL(new Blob([data], mime ? {type: mime} : {}));
        entry.element = new Audio();
        entry.element.preload = "metadata";
        entry.element.addEventListener("loadedmetadata", function() {
            entry.duration = entry.element.duration;
            entry.state = isFinite(entry.duration) && entry.duration > 0 ? 1 : 2;
        });
        entry.element.addEventListener("error", function() { entry.state = 2; });
        entry.element.src = entry.url;
    } else {
        audio.context.decodeAudioData(data.buffer).then(
            function(buffer) {
                entry.buffer = buffer;
                entry.duration = buffer.duration;
                entry.state = 1;
            },
            function() { entry.state = 2; });
    }
})

/* A streamed sound from the network: `urls`, one a line, tried in turn while the
 * element fails before its metadata; crossOrigin so createMediaElementSource hears a
 * file from another origin (which must allow it, as asset's fetch requires too). */
EM_JS(void, wgf_audio_js_sound_stream, (int handle, const char *urls_c), {
    var audio = Module.wgf_audio || (Module.wgf_audio = {context: null, sounds: new Map()});
    var urls = UTF8ToString(urls_c).split("\n");
    var entry = {state: 0, buffer: null, url: null, element: new Audio(), duration: 0};
    var at = 0;
    audio.sounds.set(handle, entry);
    if (!audio.context) audio.context = new (window.AudioContext || window.webkitAudioContext)();
    entry.element.crossOrigin = "anonymous";
    entry.element.preload = "metadata";
    entry.element.addEventListener("loadedmetadata", function() { entry.state = 1; });
    entry.element.addEventListener("durationchange", function() { entry.duration = entry.element.duration; });
    entry.element.addEventListener("error", function() {
        if (entry.state === 0 && ++at < urls.length) {
            entry.element.src = urls[at]; /* the next redirect's */
        } else {
            entry.state = 2;
        }
    });
    entry.element.src = urls[0];
})

/* A sound from samples: an AudioBuffer of `frames` frames of `channels`, interleaved at `samples`,
 * READY at once. False where the browser doesn't create a buffer of that rate. */
EM_JS(int, wgf_audio_js_sound_from_samples, (int handle, const float *samples, int frames, int channels, int rate), {
    var audio = Module.wgf_audio || (Module.wgf_audio = {context: null, sounds: new Map()});
    var buffer, c, i, data;
    if (!audio.context) audio.context = new (window.AudioContext || window.webkitAudioContext)();
    try {
        buffer = audio.context.createBuffer(channels, frames, rate);
    } catch (e) {
        return 0;
    }
    for (c = 0; c < channels; c++) {
        data = buffer.getChannelData(c);
        for (i = 0; i < frames; i++) data[i] = HEAPF32[(samples >> 2) + i * channels + c];
    }
    audio.sounds.set(handle, {state: 1, buffer: buffer, url: null, element: null, duration: buffer.duration});
    return 1;
})

/* The sound loading for `handle`, else the one it has. */
EM_JS(int, wgf_audio_js_sound_state, (int handle), {
    var audio = Module.wgf_audio;
    var entry = audio && ((audio.loading && audio.loading.get(handle)) || audio.sounds.get(handle));
    return entry ? entry.state : 2;
})

EM_JS(double, wgf_audio_js_sound_duration, (int handle), {
    var audio = Module.wgf_audio;
    var entry = audio && ((audio.loading && audio.loading.get(handle)) || audio.sounds.get(handle));
    return entry ? entry.duration : 0;
})

EM_JS(int, wgf_audio_js_sound_channels, (int handle), {
    var audio = Module.wgf_audio;
    var entry = audio && ((audio.loading && audio.loading.get(handle)) || audio.sounds.get(handle));
    return entry && entry.buffer ? entry.buffer.numberOfChannels : 2;
})

/* `which` 0: the sound `handle` has, let go of. 1: the one loading for it, let go of (its
 * load failed, or was dropped). 2: the one loading takes the place of the one it has, which
 * is let go of. */
EM_JS(void, wgf_audio_js_sound_end, (int handle, int which), {
    var audio = Module.wgf_audio;
    var loading = audio && audio.loading && audio.loading.get(handle);
    var entry = which === 1 ? loading : audio && audio.sounds.get(handle);
    if (!audio || (which === 2 && !loading)) return;
    if (entry) {
        if (entry.source) entry.source.disconnect();
        if (entry.element) {
            entry.element.pause();
            entry.element.removeAttribute("src");
        }
        if (entry.url) URL.revokeObjectURL(entry.url);
    }
    if (which !== 1) audio.sounds.delete(handle);
    if (which !== 0 && audio.loading) audio.loading.delete(handle);
    if (which === 2) audio.sounds.set(handle, loading);
})

EM_JS(void, wgf_audio_js_stop, (void), {
    var audio = Module.wgf_audio;
    if (!audio) return;
    audio.sounds.forEach(function(entry) { if (entry.url) URL.revokeObjectURL(entry.url); });
    audio.sounds.clear();
    if (audio.loading) {
        audio.loading.forEach(function(entry) { if (entry.url) URL.revokeObjectURL(entry.url); });
        audio.loading.clear();
    }
    if (audio.context) audio.context.close();
    Module.wgf_audio = null;
})

typedef struct prepared_t {
    unsigned char *bytes; /* fs's (wgf_core_priv_fs_read_free) */
    int size;
    wgf_audio_priv_format_t type; /* by the name, for a streamed sound's blob */
    bool started;
    wgf_handle_t loading; /* the sound the browser is creating this for, until it takes its place; 0 none */
    char path[WGF_CORE_PRIV_FS_PATH_MAX];
} prepared_t;

static bool ends_with(const char *s, const char *suffix)
{
    const size_t ls = strlen(s), lsuf = strlen(suffix);
    if (lsuf > ls) return false;
    for (size_t i = 0; i < lsuf; i++) {
        char c = s[ls - lsuf + i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c != suffix[i]) return false;
    }
    return true;
}

void *wgf_audio_priv_sound_prepare(const char *path, bool streamed)
{
    prepared_t *prepared = (prepared_t *)calloc(1, sizeof(prepared_t));
    (void)streamed;
    if (prepared == NULL) return NULL;
    if (!wgf_core_priv_fs_read(path, &prepared->bytes, &prepared->size)) {
        free(prepared);
        return NULL;
    }
    prepared->type = ends_with(path, ".wav")   ? WGF_AUDIO_PRIV_FORMAT_WAV
                     : ends_with(path, ".ogg") ? WGF_AUDIO_PRIV_FORMAT_OGG
                     : ends_with(path, ".mp3") ? WGF_AUDIO_PRIV_FORMAT_MP3
                                               : WGF_AUDIO_PRIV_FORMAT_NONE;
    strncpy(prepared->path, path, sizeof(prepared->path) - 1);
    return prepared;
}

wgf_core_priv_load_step_t wgf_audio_priv_sound_finish(void *data, wgf_handle_t sound, wgf_audio_priv_sound_t *record)
{
    prepared_t *prepared = (prepared_t *)data;
    int state;
    if (!prepared->started) {
        wgf_audio_js_sound_start((int)sound, record->streamed, prepared->bytes, prepared->size, (int)prepared->type);
        prepared->started = true;
        prepared->loading = sound;
        wgf_core_priv_fs_read_free(prepared->bytes); /* the browser has its copy */
        prepared->bytes = NULL;
        return WGF_CORE_PRIV_LOAD_WAIT;
    }
    state = wgf_audio_js_sound_state((int)sound);
    if (state == 0) return WGF_CORE_PRIV_LOAD_WAIT;
    if (state != 1) {
        wgf_log_warn("wgf_sound: %s: this browser can't play it", prepared->path);
        return WGF_CORE_PRIV_LOAD_FAILED; /* discard releases what was loading */
    }
    wgf_audio_js_sound_end((int)sound, 2); /* in place of what it had, if it had one */
    prepared->loading = 0;
    wgf_audio_priv_lock();
    record->format = prepared->type;
    record->channels = wgf_audio_js_sound_channels((int)sound);
    record->duration = (float)wgf_audio_js_sound_duration((int)sound);
    record->length_known = true;
    wgf_audio_priv_unlock();
    wgf_core_priv_resource_loaded(sound, NULL);
    return WGF_CORE_PRIV_LOAD_DONE;
}

/* Streamed sounds whose elements fetch their files: READY at their metadata, their
 * lengths as the browser learns them, FAILED on an error, queried each update. */
static wgf_handle_t *streaming;
static int streaming_count, streaming_capacity;

void wgf_audio_priv_sound_arrive(wgf_handle_t sound, wgf_audio_priv_sound_t *record, const char *path,
                                 wgf_handle_t arrival)
{
    char url[WGF_CORE_PRIV_FS_PATH_MAX + 512];
    char *urls = NULL;
    size_t length = 0;
    for (int i = 0; wgf_core_priv_load_hooks.arrival_source != NULL &&
                    wgf_core_priv_load_hooks.arrival_source(arrival, i, url, sizeof(url));
         i++) {
        const size_t n = strlen(url);
        char *grown = (char *)realloc(urls, length + n + 2);
        if (grown == NULL) break;
        urls = grown;
        if (length > 0) urls[length++] = '\n';
        memcpy(urls + length, url, n + 1);
        length += n;
    }
    if (wgf_core_priv_load_hooks.arrival_end != NULL) wgf_core_priv_load_hooks.arrival_end(arrival);
    if (streaming_count == streaming_capacity) {
        const int capacity = streaming_capacity > 0 ? streaming_capacity * 2 : 8;
        wgf_handle_t *grown = (wgf_handle_t *)realloc(streaming, sizeof(wgf_handle_t) * (size_t)capacity);
        if (grown != NULL) {
            streaming = grown;
            streaming_capacity = capacity;
        }
    }
    if (urls == NULL || streaming_count == streaming_capacity) {
        free(urls);
        wgf_core_priv_resource_failed(sound);
        return;
    }
    record->format = ends_with(path, ".wav")   ? WGF_AUDIO_PRIV_FORMAT_WAV
                     : ends_with(path, ".ogg") ? WGF_AUDIO_PRIV_FORMAT_OGG
                                               : WGF_AUDIO_PRIV_FORMAT_MP3;
    wgf_audio_js_sound_stream((int)sound, urls);
    free(urls);
    streaming[streaming_count++] = sound;
}

void wgf_audio_priv_sound_feed(void)
{
    for (int i = 0; i < streaming_count;) {
        const wgf_handle_t sound = streaming[i];
        wgf_audio_priv_sound_t *sound_ptr = wgf_audio_priv_sound_of(sound);
        const int state = sound_ptr != NULL ? wgf_audio_js_sound_state((int)sound) : 2;
        const double duration = wgf_audio_js_sound_duration((int)sound);
        const bool known = isfinite(duration) && duration > 0.0;
        if (sound_ptr == NULL || state == 2) {
            if (sound_ptr != NULL) {
                wgf_log_warn("wgf_sound: %s: its stream failed", sound_ptr->resource.path);
                wgf_audio_priv_lock();
                wgf_core_priv_resource_failed(sound);
                wgf_audio_priv_unlock();
            }
            streaming[i] = streaming[--streaming_count];
            continue;
        }
        if (state == 1 && (sound_ptr->resource.status != WGF_RESOURCE_STATUS_READY ||
                           (known && (!sound_ptr->length_known || (float)duration != sound_ptr->duration)))) {
            wgf_audio_priv_lock();
            sound_ptr->channels = 2;
            sound_ptr->duration = known ? (float)duration : 0.0f;
            sound_ptr->length_known = known;
            if (sound_ptr->resource.status != WGF_RESOURCE_STATUS_READY) wgf_core_priv_resource_loaded(sound, NULL);
            wgf_audio_priv_unlock();
        }
        i++;
    }
}

void wgf_audio_priv_sound_discard(void *data)
{
    prepared_t *prepared = (prepared_t *)data;
    if (prepared == NULL) return;
    if (prepared->loading != 0) wgf_audio_js_sound_end((int)prepared->loading, 1);
    if (prepared->bytes != NULL) wgf_core_priv_fs_read_free(prepared->bytes);
    free(prepared);
}

bool wgf_audio_priv_sound_from_samples(wgf_handle_t sound, wgf_audio_priv_sound_t *record, const float *samples,
                                       int frames, int channels, int sample_rate)
{
    if (!wgf_audio_js_sound_from_samples((int)sound, samples, frames, channels, sample_rate)) return false;
    wgf_audio_priv_lock();
    record->format = WGF_AUDIO_PRIV_FORMAT_NONE;
    record->channels = channels;
    record->sample_rate = sample_rate;
    record->duration = (float)((double)frames / (double)sample_rate);
    record->length_known = true;
    wgf_audio_priv_unlock();
    return true;
}

void wgf_audio_priv_sound_free(wgf_handle_t sound, wgf_audio_priv_sound_t *record)
{
    (void)record;
    wgf_audio_js_sound_end((int)sound, 0);
}

void wgf_audio_priv_sound_stop(void)
{
    wgf_audio_js_stop();
    free(streaming);
    streaming = NULL;
    streaming_count = streaming_capacity = 0;
}
