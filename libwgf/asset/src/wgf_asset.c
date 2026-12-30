#include "wgf_asset_priv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_core_fs_priv.h"
#include "wgf_core_load_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_log.h"
#include "wgf_time.h"
#include "wgf_core_format_priv.h"

/* The asset part: installed by the first resource made from a path or the first
 * wgf_asset_* call, it sets core's load hooks, so every load's file is made local here
 * (ROADMAP.md, phase 3). The host and the cache's settings, and what core requests. */

static struct {
    char host[512]; /* set with wgf_asset_set_host; "" = the default */
    wgf_asset_cache_mode_t cache_mode;
} settings;

/* ------------------------------------------------------------------- hooks ---- */

/* Core's locate hook: request `request`'s file local, its task made the first time it
 * is queried, and moved on at once (a file on disk is local in the same update). */
static wgf_core_priv_locate_t locate(wgf_handle_t request, char *path, size_t path_size, wgf_handle_t *arrival)
{
    uint16_t slot = wgf_asset_priv_task_of_request(request);
    wgf_asset_priv_task_t *task_ptr;
    /* a file loaded again is fetched anew, with what it names, never taken from this run's store */
    const unsigned int flags = wgf_core_priv_load_is_reload(request) ? WGF_ASSET_ENSURE_FORCE_FETCH : 0;
    if (slot == 0) {
        if (wgf_asset_priv_has_scheme(path)) { /* a URL: stored under its key, fetched from it */
            char key[WGF_ASSET_PRIV_PATH_MAX];
            if (!wgf_asset_priv_url_key(path, key, sizeof(key))) {
                wgf_log_warn("wgf_asset: %s: a URL not naming a file", path);
                return WGF_CORE_PRIV_LOCATE_FAILED;
            }
            slot = wgf_asset_priv_task_new(key, path, false, flags);
        } else if (wgf_asset_priv_found(path) != NULL) { /* an ensure's explicit source: read there */
            slot = wgf_asset_priv_task_new(path, wgf_asset_priv_found(path), true, flags);
        } else {
            slot = wgf_asset_priv_task_new(path, NULL, false, flags);
        }
        task_ptr = wgf_asset_priv_task_at(slot);
        if (task_ptr == NULL) return WGF_CORE_PRIV_LOCATE_FAILED;
        task_ptr->request = request;
        task_ptr->streams = arrival != NULL;
        wgf_asset_priv_tasks_step(slot);
    }
    task_ptr = wgf_asset_priv_task_at(slot);
    if (task_ptr == NULL) return WGF_CORE_PRIV_LOCATE_FAILED;
    if (task_ptr->state == WGF_ASSET_PRIV_DONE) {
        wgf_core_priv_format(path, path_size, "%s", task_ptr->path);
        wgf_asset_priv_task_free(slot);
        return WGF_CORE_PRIV_LOCATE_LOCAL;
    }
    if (task_ptr->state == WGF_ASSET_PRIV_FAILED) {
        wgf_asset_priv_task_free(slot);
        return WGF_CORE_PRIV_LOCATE_FAILED;
    }
    if (arrival != NULL && wgf_asset_priv_platform_arriving(task_ptr)) { /* bytes have come: the loader's from here */
        wgf_core_priv_format(path, path_size, "%s", task_ptr->path);
        task_ptr->request = 0;
        task_ptr->kept = true;
        task_ptr->arrival = true;
        *arrival = wgf_asset_priv_task_handle(slot);
        return WGF_CORE_PRIV_LOCATE_ARRIVING;
    }
    return WGF_CORE_PRIV_LOCATE_PENDING;
}

/* Core's arrival hooks: a file a loader reads while it arrives is its task, DONE once
 * whole (moved into place, and checked against a manifest that lists it). */
static wgf_core_priv_arrival_t arrival_of(wgf_handle_t arrival)
{
    const wgf_asset_priv_task_t *task_ptr = wgf_asset_priv_task_at(wgf_asset_priv_task_slot(arrival));
    if (task_ptr == NULL || !task_ptr->arrival || task_ptr->state == WGF_ASSET_PRIV_FAILED) {
        return WGF_CORE_PRIV_ARRIVAL_FAILED;
    }
    return task_ptr->state == WGF_ASSET_PRIV_DONE ? WGF_CORE_PRIV_ARRIVAL_WHOLE : WGF_CORE_PRIV_ARRIVAL_ARRIVING;
}

static void arrival_end(wgf_handle_t arrival)
{
    const uint16_t slot = wgf_asset_priv_task_slot(arrival);
    const wgf_asset_priv_task_t *task_ptr = wgf_asset_priv_task_at(slot);
    if (task_ptr == NULL || !task_ptr->arrival) return;
    if (task_ptr->streaming) {
        wgf_asset_priv_task_free(slot); /* it isn't fetched here */
    } else {
        wgf_asset_priv_task_let_go(slot); /* the download goes on, cached */
    }
}

/* Where a file at `path` is fetched from: `fetch_url`, its own source, or the host's. */
static bool source_url(const char *path, const char *fetch_url, char *url, size_t url_size)
{
    const int n = fetch_url[0] != '\0' ? wgf_core_priv_format(url, url_size, "%s", fetch_url)
                                       : wgf_core_priv_format(url, url_size, "%s/%s", wgf_asset_priv_host(), path);
    return n >= 0 && (size_t)n < url_size;
}

static bool arrival_source(wgf_handle_t arrival, int index, char *url, size_t url_size)
{
    const wgf_asset_priv_task_t *task_ptr = wgf_asset_priv_task_at(wgf_asset_priv_task_slot(arrival));
    const wgf_asset_priv_candidate_t *next;
    if (task_ptr == NULL || !task_ptr->arrival || index < 0) return false;
    if (index == 0) return source_url(task_ptr->path, task_ptr->fetch_url, url, url_size);
    if (task_ptr->candidates == NULL || task_ptr->candidate_next + index - 1 >= task_ptr->candidate_count) return false;
    next = &task_ptr->candidates[task_ptr->candidate_next + index - 1];
    return source_url(next->path, next->url, url, url_size);
}

static void forget(wgf_handle_t request)
{
    wgf_asset_priv_task_free(wgf_asset_priv_task_of_request(request));
}

/* A file that won't load may be a bad copy rather than a bad file: a host that
 * compresses once served gzip bytes under a file's name, and a cache retains what it was
 * given. Forget a cached copy and fetch once more before calling it a failure, as
 * wgrender's refetch_once; natively the file is the application's, and it isn't fetched
 * again. */
static bool refetch(const char *path)
{
    return wgf_asset_priv_platform_refetch(path);
}

/* Set by wgf_asset_enable_reload: the files loaded, watched (natively, from a local host), so
 * an application that never enables reload doesn't link any of it. */
static void (*watching)(void);

static void update(void)
{
    wgf_asset_priv_platform_update(); /* natively, the application's answers */
    wgf_asset_priv_tasks_step(0);
    if (watching != NULL) watching();
}

/* ------------------------------------------------------------- reloading ---- */

/* The files a loaded file named (a glTF's buffers and images), each with the file that
 * named it: what wgf_asset_reload loads again when one of them is saved. */
typedef struct named_t {
    char file[WGF_ASSET_PRIV_PATH_MAX];
    char named[WGF_ASSET_PRIV_PATH_MAX];
} named_t;

static named_t *names;
static int name_count, name_capacity;

void wgf_asset_priv_note_named(const char *file, const char *named)
{
    int i;
    for (i = 0; i < name_count; i++) {
        if (strcmp(names[i].file, file) == 0 && strcmp(names[i].named, named) == 0) return;
    }
    if (name_count == name_capacity) {
        const int capacity = name_capacity > 0 ? name_capacity * 2 : 16;
        named_t *grown = (named_t *)realloc(names, sizeof(named_t) * (size_t)capacity);
        if (grown == NULL) return; /* it won't be reloaded through what names it: nothing else lost */
        names = grown;
        name_capacity = capacity;
    }
    wgf_core_priv_format(names[name_count].file, sizeof(names[name_count].file), "%s", file);
    wgf_core_priv_format(names[name_count].named, sizeof(names[name_count].named), "%s", named);
    name_count++;
}

/* ---- the files loaded, watched ------------------------------------------------------------ */

#define WATCH_SECONDS 0.25 /* between looks at the files */
#define WATCH_LOADS_MAX 64 /* files loaded again a look, at the most: the rest at the next */

/* A file watched: what it was when last observed, and what it changed to, waiting a look to be
 * sure its save is done (an editor writes a file in more than one step). */
typedef struct watched_t {
    char path[WGF_ASSET_PRIV_PATH_MAX];  /* the file read */
    char load[WGF_ASSET_PRIV_PATH_MAX];  /* what loads again for it: its resource's path */
    long long modified, size;
    long long next_modified, next_size; /* changed to this, and not since: loaded again at the next look */
    bool changed, seen;
} watched_t;

static struct {
    watched_t *at;
    int count, capacity;
    double next; /* the next look, in wgf_time_get_seconds */
    char loads[WATCH_LOADS_MAX][WGF_ASSET_PRIV_PATH_MAX];
    int load_count;
} watch;

/* One file loaded, looked at: observed for the first time, the same, changed (waiting a look), or
 * changed and settled (to load again). */
static void look(const char *load, const char *path, void *user)
{
    long long modified, size;
    watched_t *w = NULL;
    int i;
    (void)user;
    if (!wgf_core_priv_fs_stamp(path, &modified, &size)) return; /* gone, or not on a disk */
    for (i = 0; i < watch.count && w == NULL; i++) {
        if (strcmp(watch.at[i].path, path) == 0) w = &watch.at[i];
    }
    if (w == NULL) {
        if (watch.count == watch.capacity) {
            const int capacity = watch.capacity > 0 ? watch.capacity * 2 : 64;
            watched_t *grown = (watched_t *)realloc(watch.at, sizeof(watched_t) * (size_t)capacity);
            if (grown == NULL) return; /* not watched: nothing else lost */
            watch.at = grown;
            watch.capacity = capacity;
        }
        w = &watch.at[watch.count++];
        memset(w, 0, sizeof(*w));
        wgf_core_priv_format(w->path, sizeof(w->path), "%s", path);
        wgf_core_priv_format(w->load, sizeof(w->load), "%s", load);
        w->modified = modified;
        w->size = size;
        w->seen = true;
        return;
    }
    w->seen = true;
    if (modified == w->modified && size == w->size) {
        w->changed = false;
        return;
    }
    if (!w->changed || modified != w->next_modified || size != w->next_size) { /* changing: a look more */
        w->changed = true;
        w->next_modified = modified;
        w->next_size = size;
        return;
    }
    w->changed = false;
    w->modified = modified;
    w->size = size;
    if (watch.load_count < WATCH_LOADS_MAX) {
        wgf_core_priv_format(watch.loads[watch.load_count++], WGF_ASSET_PRIV_PATH_MAX, "%s", load);
    }
}

static void look_at_resource(const char *path, const char *found, void *user)
{
    look(path, found, user);
}

/* The watch, each update: a look at every file loaded, and every file a loaded file names,
 * four times a second; each saved and settled loaded again. Natively from a local host only:
 * a page's files and a URL host's downloads aren't on a disk being edited. */
static void watch_files(void)
{
    const double now = wgf_time_get_seconds();
    int i, kept = 0;
    if (now < watch.next || wgf_asset_priv_platform_host_kind() != WGF_ASSET_PRIV_HOST_LOCAL) return;
    watch.next = now + WATCH_SECONDS;
    for (i = 0; i < watch.count; i++) watch.at[i].seen = false;
    watch.load_count = 0;
    wgf_core_priv_resource_each_file(look_at_resource, NULL);
    for (i = 0; i < name_count; i++) look(names[i].named, names[i].named, NULL);
    for (i = 0; i < watch.count; i++) { /* a file resources aren't made from any more: forgotten */
        if (watch.at[i].seen) watch.at[kept++] = watch.at[i];
    }
    watch.count = kept;
    for (i = 0; i < watch.load_count; i++) wgf_asset_reload(watch.loads[i]);
}

bool wgf_asset_enable_reload(void)
{
    wgf_core_priv_resource_reloads = true;
    watching = watch_files;
    return true;
}

bool wgf_asset_is_reload_enabled(void)
{
    return wgf_core_priv_resource_reloads;
}

#define NAMED_DEPTH_MAX 8 /* files that name files that name one */

/* The files that name `logical`, each once, loaded again: how many resources. One that no resource is made from
 * (a scene file only another names) is part of what names it, which loads again in its place. */
static int reload_namers(const char *logical, int depth)
{
    int count = 0, i, j;
    for (i = 0; i < name_count; i++) {
        int loaded;
        if (strcmp(names[i].named, logical) != 0) continue;
        for (j = 0; j < i && !(strcmp(names[j].named, logical) == 0 && strcmp(names[j].file, names[i].file) == 0);
             j++) {
        }
        if (j != i) continue;
        loaded = wgf_core_priv_resource_reload(names[i].file);
        if (loaded == 0 && depth < NAMED_DEPTH_MAX) loaded = reload_namers(names[i].file, depth + 1);
        count += loaded;
    }
    return count;
}

int wgf_asset_reload(const char *path)
{
    static bool told;
    char logical[WGF_ASSET_PRIV_PATH_MAX];
    if (!wgf_core_priv_resource_reloads) {
        if (!told) wgf_log_warn("wgf_asset_reload: reload isn't enabled (wgf_asset_enable_reload): nothing loaded");
        told = true;
        return 0;
    }
    wgf_asset_priv_install();
    if (path == NULL || !wgf_asset_priv_normalize_path(path, logical, sizeof(logical))) {
        wgf_log_warn("wgf_asset_reload: %s isn't a path under the host", path != NULL ? path : "(null)");
        return 0;
    }
    return wgf_core_priv_resource_reload(logical) + reload_namers(logical, 0);
}

/* Whether each resource made from the files that name `logical` can load again, counted into `made`. */
static bool namers_can_reload(const char *logical, int *made, int depth)
{
    int i;
    for (i = 0; i < name_count; i++) {
        const int before = *made;
        if (strcmp(names[i].named, logical) != 0) continue;
        if (!wgf_core_priv_resource_can_reload(names[i].file, made)) return false;
        if (*made == before && depth < NAMED_DEPTH_MAX && !namers_can_reload(names[i].file, made, depth + 1)) {
            return false;
        }
    }
    return true;
}

bool wgf_asset_can_reload(const char *path)
{
    char logical[WGF_ASSET_PRIV_PATH_MAX];
    int made = 0;
    if (!wgf_core_priv_resource_reloads || path == NULL ||
        !wgf_asset_priv_normalize_path(path, logical, sizeof(logical))) {
        return false;
    }
    return wgf_core_priv_resource_can_reload(logical, &made) && namers_can_reload(logical, &made, 0) && made > 0;
}

static void stop(void)
{
    free(watch.at);
    memset(&watch, 0, sizeof(watch));
    free(names);
    names = NULL;
    name_count = name_capacity = 0;
    wgf_asset_priv_tasks_stop();
    wgf_asset_priv_manifests_forget();
    memset(&wgf_core_priv_load_hooks, 0, sizeof(wgf_core_priv_load_hooks));
}

static wgf_core_priv_part_t part = {.name = "asset",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_ASSET,
                                    .order = WGF_CORE_PRIV_PART_ASSET,
                                    .stop = stop};

void wgf_asset_priv_install(void)
{
    if (part.installed) return;
    wgf_core_priv_part_install(&part);
    wgf_core_priv_load_hooks.update = update;
    wgf_core_priv_load_hooks.locate = locate;
    wgf_core_priv_load_hooks.forget = forget;
    wgf_core_priv_load_hooks.refetch = refetch;
    wgf_core_priv_load_hooks.url_key = wgf_asset_priv_url_key;
    wgf_core_priv_load_hooks.arrival = arrival_of;
    wgf_core_priv_load_hooks.arrival_end = arrival_end;
    wgf_core_priv_load_hooks.arrival_source = arrival_source;
    wgf_asset_priv_platform_install();
}

wgf_handle_t wgf_asset_priv_resource_create(wgf_core_priv_handle_kind_t kind, const char *path)
{
    wgf_asset_priv_install(); /* a path is an asset */
    return wgf_core_priv_resource_create(kind, path);
}

/* -------------------------------------------------------------- settings ---- */

const char *wgf_asset_priv_host(void)
{
    static char host[512];
    if (settings.host[0] != '\0') return settings.host;
    wgf_asset_priv_platform_default_host(host, sizeof(host));
    return host;
}

bool wgf_asset_priv_host_is_url(void)
{
    const char *host = wgf_asset_priv_host();
    return strstr(host, "://") != NULL && strncmp(host, "file:", 5) != 0;
}

wgf_asset_cache_mode_t wgf_asset_priv_cache_mode(void)
{
    return settings.cache_mode;
}

bool wgf_asset_set_host(const char *host)
{
    size_t n;
    wgf_asset_priv_install();
    if (host == NULL) host = "";
    if (strlen(host) >= sizeof(settings.host)) {
        wgf_log_warn("wgf_asset_set_host: a host of 512 bytes or more");
        return false;
    }
    wgf_core_priv_format(settings.host, sizeof(settings.host), "%s", host);
    n = strlen(settings.host);
    while (n > 1 && settings.host[n - 1] == '/') settings.host[--n] = '\0';
    return wgf_asset_priv_platform_set_host(settings.host);
}

const char *wgf_asset_get_host(void)
{
    wgf_asset_priv_install();
    return wgf_asset_priv_host();
}

bool wgf_asset_set_cache_mode(wgf_asset_cache_mode_t mode)
{
    wgf_asset_priv_install();
    if (mode != WGF_ASSET_CACHE_MODE_REVALIDATE && mode != WGF_ASSET_CACHE_MODE_TRUST &&
        mode != WGF_ASSET_CACHE_MODE_OFF) {
        wgf_log_warn("wgf_asset_set_cache_mode: %d isn't a cache mode", (int)mode);
        return false;
    }
    settings.cache_mode = mode;
    wgf_core_priv_fs_set_persistent(mode != WGF_ASSET_CACHE_MODE_OFF);
    return true;
}

wgf_asset_cache_mode_t wgf_asset_get_cache_mode(void)
{
    return settings.cache_mode;
}

bool wgf_asset_evict(const char *path)
{
    char logical[WGF_ASSET_PRIV_PATH_MAX];
    wgf_asset_priv_install();
    if (path == NULL || !wgf_asset_priv_normalize_path(path, logical, sizeof(logical))) {
        wgf_log_warn("wgf_asset_evict: %s isn't a path under the host", path != NULL ? path : "(null)");
        return false;
    }
    return wgf_asset_priv_platform_evict(logical);
}

void wgf_asset_clear_cache(void)
{
    wgf_asset_priv_install();
    wgf_core_priv_fs_clear();
    wgf_asset_priv_platform_clear(); /* natively, what libwgf downloaded, by its list */
    wgf_asset_priv_manifests_forget(); /* the root is queried again, and the rest as needed */
}
