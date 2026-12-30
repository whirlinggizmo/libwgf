#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "layer/wgf_gfx_animation_events_priv.h"
#include "wgf_log.h"
#include "wgf_mesh.h"
#include "wgf_resource.h"

/* The events of a file's clips: passed as a model's clips play (wgf_gfx_animation.c), and added or removed
 * in code. The file's own are read as it loads (wgf_gfx_mesh_gltf.c). Apart from the player, since it is
 * compiled for size: a frame with no event to pass ends at its first test. */

static const wgf_gfx_priv_mesh_animation_t *clip_of(const wgf_gfx_priv_mesh_record_t *record, int animation)
{
    return animation >= 0 && animation < record->animation_count ? &record->animations[animation] : NULL;
}

/* The names of the events passed so far, each once: what a model's queue points to, and pop returns,
 * whatever becomes of the mesh that had the event. A game's are few. */
typedef struct passed_name_t {
    struct passed_name_t *next;
    char text[WGF_GFX_PRIV_MESH_EVENT_NAME_MAX];
} passed_name_t;
static passed_name_t *passed_names;

/* An event passed, queued for wgf_model_pop_animation_event; past the most, or out of memory, dropped. */
static void queue_event(wgf_gfx_priv_events_t *events, const char *name)
{
    passed_name_t *known = passed_names;
    if (events->count == WGF_GFX_PRIV_EVENTS) return;
    while (known != NULL && strcmp(known->text, name) != 0) known = known->next;
    if (known == NULL) {
        known = (passed_name_t *)malloc(sizeof(*known));
        if (known == NULL) return;
        strcpy(known->text, name);
        known->next = passed_names;
        passed_names = known;
    }
    events->names[events->count++] = known->text;
}

/* The events of the clip from `start` to `end` seconds, `start` included only when `with_start`, queued in
 * the order they were passed: `forward`, or back. */
static void events_between(wgf_gfx_priv_events_t *events, const wgf_gfx_priv_mesh_record_t *clips,
                           const wgf_gfx_priv_mesh_animation_t *clip, float start, float end, bool with_start,
                           bool forward)
{
    int i;
    for (i = 0; i < clips->event_count; i++) { /* in the order of their times */
        const wgf_gfx_priv_mesh_event_t *e = &clips->events[forward ? i : clips->event_count - 1 - i];
        if (!(forward ? e->time <= end : e->time >= end) || (e->time == start && !with_start)) continue;
        if ((forward ? e->time >= start : e->time <= start) && strcmp(e->clip, clip->name) == 0) {
            queue_event(events, e->name);
        }
    }
}

void wgf_gfx_priv_events_pass(wgf_gfx_priv_events_t *events, const wgf_gfx_priv_mesh_record_t *clips, int animation,
                              float from, float to, float duration, bool loop, bool first)
{
    const wgf_gfx_priv_mesh_animation_t *clip =
        clips != NULL && clips->event_count > 0 ? clip_of(clips, animation) : NULL;
    const bool forward = to >= from, wrapped = loop && (to > duration || to < 0.0f);
    const float ending = forward ? duration : 0.0f; /* where it goes round, to go on from the other end */
    if (duration <= 0.0f || clip == NULL || clip->name == NULL) return;
    events_between(events, clips, clip, from, wrapped ? ending : to, first, forward);
    if (wrapped) {
        const float past = forward ? fminf(to - duration, duration) : fmaxf(duration + to, 0.0f);
        events_between(events, clips, clip, duration - ending, past, true, forward);
    }
}

const char *wgf_gfx_priv_events_pop(wgf_gfx_priv_events_t *events)
{
    const char *name;
    if (events->count == 0) return "";
    name = events->names[0];
    events->count--;
    /* the cast is MSVC's: it takes an array of pointers to const for a const one (C4090) */
    memmove((void *)events->names, events->names + 1, sizeof(events->names[0]) * (size_t)events->count);
    return name;
}

/* Whether an event or its clip may be named `name`: what a record has room for, and not "". */
static bool nameable(const char *name)
{
    return name != NULL && name[0] != '\0' && strlen(name) < WGF_GFX_PRIV_MESH_EVENT_NAME_MAX;
}

bool wgf_gfx_priv_mesh_add_event(wgf_gfx_priv_mesh_record_t *record, const char *clip, float time, const char *name,
                                 bool from_file)
{
    wgf_gfx_priv_mesh_event_t *e;
    int i;
    if (!nameable(clip) || !nameable(name)) return false;
    e = (wgf_gfx_priv_mesh_event_t *)realloc(record->events, sizeof(*e) * ((size_t)record->event_count + 1));
    if (e == NULL) return false; /* few are added, and as a file loads: grown one at a time */
    record->events = e;
    for (i = record->event_count++; i > 0 && record->events[i - 1].time > time; i--) {
        record->events[i] = record->events[i - 1];
    }
    e = &record->events[i];
    strcpy(e->clip, clip);
    strcpy(e->name, name);
    e->time = time;
    e->from_file = from_file;
    return true;
}

/* `mesh`'s clip `animation`, one its events are stored under; NULL (warned) for anything else. */
static const wgf_gfx_priv_mesh_animation_t *event_clip(wgf_mesh_t mesh, int animation, const char *caller)
{
    const wgf_gfx_priv_mesh_record_t *record = wgf_gfx_priv_mesh_record(mesh);
    const wgf_gfx_priv_mesh_animation_t *clip;
    if (record == NULL || wgf_resource_get_status(mesh) != WGF_RESOURCE_STATUS_READY) return NULL;
    clip = clip_of(record, animation);
    if (clip == NULL || !nameable(clip->name)) {
        wgf_log_warn("%s: animation %d isn't a named clip of the file", caller, animation);
        return NULL;
    }
    return clip;
}

bool wgf_mesh_add_animation_event(wgf_mesh_t mesh, int animation, float time, const char *name)
{
    const wgf_gfx_priv_mesh_animation_t *clip = event_clip(mesh, animation, "wgf_mesh_add_animation_event");
    wgf_gfx_priv_mesh_record_t *record = wgf_gfx_priv_mesh_record(mesh);
    int i;
    if (clip == NULL) return false;
    if (!(time >= 0.0f && time <= clip->duration) || !nameable(name)) {
        wgf_log_warn("wgf_mesh_add_animation_event: %s: an event has a name of 1 to 63 bytes, and a time in [0, %g]",
                     clip->name, (double)clip->duration);
        return false;
    }
    for (i = 0; i < record->event_count; i++) { /* the one already there */
        const wgf_gfx_priv_mesh_event_t *e = &record->events[i];
        if (e->time == time && strcmp(e->name, name) == 0 && strcmp(e->clip, clip->name) == 0) return true;
    }
    return wgf_gfx_priv_mesh_add_event(record, clip->name, time, name, false);
}

bool wgf_mesh_remove_animation_events(wgf_mesh_t mesh, int animation, const char *name)
{
    const wgf_gfx_priv_mesh_animation_t *clip = event_clip(mesh, animation, "wgf_mesh_remove_animation_events");
    wgf_gfx_priv_mesh_record_t *record = wgf_gfx_priv_mesh_record(mesh);
    int i, kept = 0;
    if (clip == NULL) return false;
    if (name == NULL) name = ""; /* either is every event of the clip */
    for (i = 0; i < record->event_count; i++) { /* those left stay in their order */
        const wgf_gfx_priv_mesh_event_t *e = &record->events[i];
        if (strcmp(e->clip, clip->name) == 0 && (name[0] == '\0' || strcmp(e->name, name) == 0)) continue;
        if (kept != i) record->events[kept] = *e;
        kept++;
    }
    record->event_count = kept;
    return true;
}
