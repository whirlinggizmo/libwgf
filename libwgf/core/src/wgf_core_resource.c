#include "wgf_resource.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_core_load_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_log.h"
#include "wgf_core_format_priv.h"

/* The resource core, ported from wgrender's wgr_resource.c (wgf_core_resource_priv.h). */

#define KINDS (WGF_CORE_PRIV_HANDLE_KIND_MASK + 1)

static struct {
    wgf_core_priv_handle_pool_t *pool;
    const wgf_core_priv_resource_kind_t *kind;
} kinds[KINDS];

void wgf_core_priv_resource_register(wgf_core_priv_handle_pool_t *pool, const wgf_core_priv_resource_kind_t *kind)
{
    if (pool != NULL && pool->kind < KINDS) {
        kinds[pool->kind].pool = kind != NULL ? pool : NULL;
        kinds[pool->kind].kind = kind;
    }
}

/* The header of the record in slot `index` of `pool`. */
static wgf_core_priv_resource_t *header(const wgf_core_priv_handle_pool_t *pool, uint16_t index)
{
    return (wgf_core_priv_resource_t *)((char *)*pool->items + (size_t)index * pool->item_size);
}

static wgf_core_priv_handle_pool_t *pool_of(wgf_handle_t resource)
{
    return resource != 0 ? kinds[WGF_CORE_PRIV_HANDLE_KIND(resource)].pool : NULL;
}

wgf_core_priv_resource_t *wgf_core_priv_resource_get_at(wgf_handle_t resource, const char *caller)
{
    wgf_core_priv_handle_pool_t *pool_ptr = pool_of(resource);
    uint16_t index = 0;
    return pool_ptr != NULL && wgf_core_priv_handle_pool_resolve_at(pool_ptr, resource, &index, caller)
               ? header(pool_ptr, index)
               : NULL;
}

static void lock(const wgf_core_priv_resource_kind_t *kind)
{
    if (kind->lock != NULL) kind->lock();
}

static void unlock(const wgf_core_priv_resource_kind_t *kind)
{
    if (kind->unlock != NULL) kind->unlock();
}

/* Free the record of `resource`: what it contains, its loads, its slot. */
static void free_record(wgf_core_priv_handle_pool_t *pool, wgf_handle_t resource, wgf_core_priv_resource_t *record)
{
    const wgf_core_priv_resource_kind_t *kind = kinds[pool->kind].kind;
    wgf_core_priv_load_cancel(resource); /* its file's load, or one of the module's own beside it */
    lock(kind);
    kind->free(resource, record);
    memset(record, 0, pool->item_size);
    wgf_core_priv_handle_pool_free(pool, resource);
    unlock(kind);
}

void wgf_core_priv_resource_unregister(wgf_core_priv_handle_pool_t *pool)
{
    if (pool == NULL || pool->kind >= KINDS || kinds[pool->kind].pool != pool) return;
    for (uint16_t i = 1; i < pool->capacity; i++) {
        const wgf_handle_t resource = wgf_core_priv_handle_pool_handle_from_index(pool, i);
        if (resource != 0) free_record(pool, resource, header(pool, i));
    }
    kinds[pool->kind].pool = NULL;
    kinds[pool->kind].kind = NULL;
}

/* A new record of `kind`, with its defaults and one reference; 0 when the pool is full. */
static wgf_handle_t new_record(wgf_core_priv_handle_kind_t kind)
{
    wgf_core_priv_handle_pool_t *pool = (unsigned)kind < KINDS ? kinds[kind].pool : NULL;
    wgf_handle_t handle;
    uint16_t index = 0;

    if (pool == NULL) return 0;
    lock(kinds[kind].kind); /* the pool may grow, and move */
    handle = wgf_core_priv_handle_pool_alloc(pool);
    if (handle == 0 || !wgf_core_priv_handle_pool_resolve(pool, handle, &index)) {
        unlock(kinds[kind].kind);
        wgf_log_error("%s: no room for another", kinds[kind].kind->create);
        return 0;
    }
    memset(header(pool, index), 0, pool->item_size);
    if (kinds[kind].kind->init != NULL) kinds[kind].kind->init(header(pool, index));
    header(pool, index)->refs = 1;
    unlock(kinds[kind].kind);
    return handle;
}

wgf_handle_t wgf_core_priv_resource_add(wgf_core_priv_handle_kind_t kind)
{
    const wgf_handle_t handle = new_record(kind);
    wgf_core_priv_resource_t *record_ptr = wgf_core_priv_resource_get(handle);
    if (record_ptr != NULL) record_ptr->status = WGF_RESOURCE_STATUS_READY;
    return handle;
}

wgf_handle_t wgf_core_priv_resource_find(wgf_core_priv_handle_kind_t kind, const char *path)
{
    wgf_core_priv_handle_pool_t *pool = (unsigned)kind < KINDS ? kinds[kind].pool : NULL;
    char key[WGF_CORE_PRIV_FS_PATH_MAX];
    if (pool == NULL || !wgf_core_priv_fs_normalize_path(path, key, sizeof(key))) return 0;
    for (uint16_t i = 1; i < pool->capacity; i++) {
        if (pool->occupied[i] && strcmp(header(pool, i)->path, key) == 0) {
            header(pool, i)->refs++;
            return wgf_core_priv_handle_pool_handle_from_index(pool, i);
        }
    }
    return 0;
}

void wgf_core_priv_resource_set_path(wgf_handle_t resource, const char *path)
{
    wgf_core_priv_resource_t *record_ptr = wgf_core_priv_resource_get(resource);
    if (record_ptr == NULL || !wgf_core_priv_fs_normalize_path(path, record_ptr->path, sizeof(record_ptr->path))) {
        return;
    }
    wgf_core_priv_resource_loaded(resource, record_ptr->path);
}

wgf_handle_t wgf_core_priv_resource_create(wgf_core_priv_handle_kind_t kind, const char *path)
{
    return wgf_core_priv_resource_create_with(kind, path, NULL);
}

wgf_handle_t wgf_core_priv_resource_create_with(wgf_core_priv_handle_kind_t kind, const char *path,
                                               const wgf_core_priv_loader_t *loader)
{
    wgf_core_priv_handle_pool_t *pool = (unsigned)kind < KINDS ? kinds[kind].pool : NULL;
    const wgf_core_priv_resource_kind_t *desc = pool != NULL ? kinds[kind].kind : NULL;
    char key[WGF_CORE_PRIV_FS_PATH_MAX] = "";
    const char *request = path != NULL ? path : "";
    wgf_core_priv_resource_t *record;
    wgf_handle_t handle;

    if (desc == NULL) return 0; /* its module isn't running */
    if (wgf_core_priv_fs_normalize_path(path, key, sizeof(key)) ||
        (path != NULL && wgf_core_priv_load_hooks.url_key != NULL &&
         wgf_core_priv_load_hooks.url_key(path, key, sizeof(key)))) { /* a URL: its key, the asset part's */
        handle = wgf_core_priv_resource_find(kind, key); /* the same file: the same resource, whatever its status */
        if (handle != 0) return handle;
    } else {
        key[0] = '\0'; /* a bad path: never shared; the pipeline fails it in a later update */
    }
    handle = new_record(kind);
    record = wgf_core_priv_resource_get(handle);
    if (record == NULL) return 0;
    memcpy(record->path, key, sizeof(key));
    if (key[0] == '\0') {
        wgf_core_priv_format(record->found, sizeof(record->found), "%s", request);
    } else if (desc->map != NULL) {
        desc->map(key, record->found, sizeof(record->found));
    } else {
        memcpy(record->found, key, sizeof(key));
    }
    record->status = WGF_RESOURCE_STATUS_PENDING;
    if (loader == NULL) loader = desc->loader(record->found);
    if (!wgf_core_priv_load_request(loader, key[0] != '\0' && strstr(request, "://") != NULL
                                                ? request /* a URL, which the asset part maps */
                                                : record->found,
                                    handle)) {
        wgf_log_warn("%s: %s: nothing to load it with (is core running?)", desc->create, request);
        record->status = WGF_RESOURCE_STATUS_FAILED;
    }
    return handle;
}

void wgf_core_priv_resource_retain(wgf_handle_t resource)
{
    wgf_core_priv_resource_t *record_ptr = wgf_core_priv_resource_get(resource);
    if (record_ptr != NULL) record_ptr->refs++;
}

void wgf_core_priv_resource_loaded(wgf_handle_t resource, const char *found)
{
    wgf_core_priv_resource_t *record_ptr = wgf_core_priv_resource_get(resource);
    if (record_ptr == NULL) return;
    record_ptr->status = WGF_RESOURCE_STATUS_READY;
    record_ptr->reloading = false;
    if (found != NULL) wgf_core_priv_format(record_ptr->found, sizeof(record_ptr->found), "%s", found);
}

void wgf_core_priv_resource_failed(wgf_handle_t resource)
{
    wgf_core_priv_resource_t *record_ptr = wgf_core_priv_resource_get(resource);
    if (record_ptr == NULL) return;
    if (record_ptr->reloading) { /* what it had is retained */
        record_ptr->reloading = false;
        wgf_log_error("wgf_core: %s didn't load again: what was loaded is retained",
                      record_ptr->path[0] != '\0' ? record_ptr->path : record_ptr->found);
        return;
    }
    record_ptr->status = WGF_RESOURCE_STATUS_FAILED;
}

bool wgf_core_priv_resource_is_reloading(wgf_handle_t resource)
{
    const wgf_core_priv_resource_t *record_ptr = wgf_core_priv_resource_get(resource);
    return record_ptr != NULL && record_ptr->reloading;
}

bool wgf_core_priv_resource_reloads;

void wgf_core_priv_resource_each_file(void (*each)(const char *path, const char *found, void *user), void *user)
{
    for (unsigned kind = 0; kind < KINDS; kind++) {
        wgf_core_priv_handle_pool_t *pool = kinds[kind].pool;
        for (uint16_t i = 1; pool != NULL && i < pool->capacity; i++) {
            const wgf_core_priv_resource_t *record = header(pool, i);
            if (wgf_core_priv_handle_pool_handle_from_index(pool, i) == 0 || record->permanent ||
                record->path[0] == '\0') {
                continue;
            }
            each(record->path, record->found[0] != '\0' ? record->found : record->path, user);
        }
    }
}

int wgf_core_priv_resource_reload(const char *path)
{
    char key[WGF_CORE_PRIV_FS_PATH_MAX];
    int count = 0;
    if (!wgf_core_priv_fs_normalize_path(path, key, sizeof(key))) return 0;
    for (unsigned kind = 0; kind < KINDS; kind++) {
        wgf_core_priv_handle_pool_t *pool = kinds[kind].pool;
        const wgf_core_priv_resource_kind_t *desc = kinds[kind].kind;
        for (uint16_t i = 1; pool != NULL && i < pool->capacity; i++) {
            wgf_core_priv_resource_t *record = header(pool, i);
            const wgf_core_priv_loader_t *loader;
            const wgf_handle_t handle = wgf_core_priv_handle_pool_handle_from_index(pool, i);
            if (handle == 0 || record->permanent || record->reloading ||
                record->status == WGF_RESOURCE_STATUS_PENDING) {
                continue;
            }
            if (desc->reload != NULL && desc->reload(handle, record, key, true)) { /* the kind's own way */
                count++;
                continue;
            }
            if (strcmp(record->path, key) != 0 || desc->loader == NULL) continue;
            loader = desc->loader(record->found);
            if (loader == NULL || !loader->reloads) {
                wgf_log_warn("wgf_asset_reload: %s: a %s doesn't load again", key,
                             loader != NULL ? loader->name : "resource");
                continue;
            }
            record->reloading = true;
            if (!wgf_core_priv_load_request_reload(loader, record->found, handle)) {
                record = header(pool, i);
                record->reloading = false;
                continue;
            }
            count++;
        }
    }
    return count;
}

bool wgf_core_priv_resource_can_reload(const char *path, int *made)
{
    char key[WGF_CORE_PRIV_FS_PATH_MAX];
    if (!wgf_core_priv_fs_normalize_path(path, key, sizeof(key))) return true;
    for (unsigned kind = 0; kind < KINDS; kind++) {
        wgf_core_priv_handle_pool_t *pool = kinds[kind].pool;
        const wgf_core_priv_resource_kind_t *desc = kinds[kind].kind;
        for (uint16_t i = 1; pool != NULL && i < pool->capacity; i++) {
            wgf_core_priv_resource_t *record = header(pool, i);
            const wgf_handle_t handle = wgf_core_priv_handle_pool_handle_from_index(pool, i);
            const wgf_core_priv_loader_t *loader;
            if (handle == 0 || record->permanent) continue;
            if (desc->reload != NULL && desc->reload(handle, record, key, false)) { /* the kind's own way */
                (*made)++;
                continue;
            }
            if (strcmp(record->path, key) != 0 || desc->loader == NULL) continue;
            loader = desc->loader(record->found);
            if (loader == NULL || !loader->reloads) return false;
            (*made)++;
        }
    }
    return true;
}

bool wgf_core_priv_resource_load_again(wgf_handle_t resource, const wgf_core_priv_loader_t *loader)
{
    wgf_core_priv_resource_t *record_ptr = wgf_core_priv_resource_get(resource);
    if (record_ptr == NULL || loader == NULL || record_ptr->status != WGF_RESOURCE_STATUS_READY ||
        record_ptr->reloading || record_ptr->found[0] == '\0') {
        return false;
    }
    record_ptr->reloading = true;
    if (wgf_core_priv_load_request(loader, record_ptr->found, resource)) return true;
    record_ptr = wgf_core_priv_resource_get(resource); /* resolved again, as reload does */
    if (record_ptr != NULL) record_ptr->reloading = false;
    return false;
}

wgf_resource_status_t wgf_resource_get_status(wgf_handle_t resource)
{
    const wgf_core_priv_resource_t *record_ptr = wgf_core_priv_resource_get(resource);
    return record_ptr != NULL ? record_ptr->status : WGF_RESOURCE_STATUS_NONE;
}

static int count_of(wgf_resource_status_t status)
{
    int count = 0;
    for (unsigned kind = 0; kind < KINDS; kind++) {
        const wgf_core_priv_handle_pool_t *pool = kinds[kind].pool;
        for (uint16_t i = 1; pool != NULL && i < pool->capacity; i++) {
            if (pool->occupied[i] && header(pool, i)->status == status) count++;
        }
    }
    return count;
}

int wgf_resource_get_pending_count(void)
{
    return count_of(WGF_RESOURCE_STATUS_PENDING);
}

int wgf_resource_get_failed_count(void)
{
    return count_of(WGF_RESOURCE_STATUS_FAILED);
}

const char *wgf_resource_get_path(wgf_handle_t resource)
{
    const wgf_core_priv_resource_t *record_ptr = wgf_core_priv_resource_get(resource);
    return record_ptr != NULL && record_ptr->status == WGF_RESOURCE_STATUS_READY ? record_ptr->found : "";
}

/* ---- owners (wgf_resource.h) ----------------------------------------------------------
 * A list of the references given to owners, one entry a reference: an owner's actor and the
 * resource. A resource's header counts its entries, so a release looks at the list only for a
 * resource that has one. */

typedef struct owned_t {
    wgf_handle_t owner, resource;
} owned_t;

static struct {
    owned_t *at;
    int count, capacity;
    wgf_handle_t owner; /* the one set; 0 none */
} owned;

bool wgf_resource_set_owner(wgf_handle_t owner)
{
    if (owner != 0 && !wgf_handle_is_alive(owner)) return false;
    owned.owner = owner;
    return true;
}

wgf_handle_t wgf_resource_get_owner(void)
{
    if (owned.owner != 0 && !wgf_handle_is_alive(owned.owner)) owned.owner = 0; /* destroyed: none */
    return owned.owner;
}

wgf_handle_t wgf_core_priv_resource_own(wgf_handle_t resource)
{
    const wgf_handle_t owner = resource != 0 ? wgf_resource_get_owner() : 0;
    wgf_core_priv_resource_t *record_ptr = owner != 0 ? wgf_core_priv_resource_get(resource) : NULL;
    if (record_ptr == NULL || record_ptr->permanent) return resource;
    if (owned.count == owned.capacity) {
        const int capacity = owned.capacity > 0 ? owned.capacity * 2 : 64;
        owned_t *grown = (owned_t *)realloc(owned.at, sizeof(owned_t) * (size_t)capacity);
        if (grown == NULL) return resource; /* the caller's, as without an owner */
        owned.at = grown;
        owned.capacity = capacity;
    }
    owned.at[owned.count].owner = owner;
    owned.at[owned.count].resource = resource;
    owned.count++;
    record_ptr->owned++;
    return resource;
}

void wgf_core_priv_resource_owner_gone(wgf_handle_t owner)
{
    int i = 0;
    while (i < owned.count) { /* a release may free a resource whose free releases others: look again each time */
        wgf_handle_t resource;
        wgf_core_priv_resource_t *record_ptr;
        if (owned.at[i].owner != owner) {
            i++;
            continue;
        }
        resource = owned.at[i].resource;
        owned.at[i] = owned.at[--owned.count];
        record_ptr = wgf_handle_is_alive(resource) ? wgf_core_priv_resource_get(resource) : NULL;
        if (record_ptr == NULL) continue; /* its kind stopped before its owner went */
        if (record_ptr->owned > 0) record_ptr->owned--;
        wgf_core_priv_resource_release(resource);
    }
    if (owned.owner == owner) owned.owner = 0;
}

void wgf_core_priv_resource_deinit(void)
{
    free(owned.at);
    memset(&owned, 0, sizeof(owned));
}

/* The application's release: where an owner holds a reference to `resource`, that one is
 * released (the owner set's first, else any), so the owner doesn't release it again. */
bool wgf_resource_release(wgf_handle_t resource)
{
    wgf_core_priv_resource_t *record_ptr = resource != 0 ? wgf_core_priv_resource_get(resource) : NULL;
    if (record_ptr != NULL && record_ptr->owned > 0) {
        int i, at = -1;
        for (i = 0; i < owned.count; i++) {
            if (owned.at[i].resource != resource) continue;
            at = i;
            if (owned.at[i].owner == owned.owner) break;
        }
        if (at >= 0) {
            owned.at[at] = owned.at[--owned.count];
            record_ptr->owned--;
        }
    }
    return wgf_core_priv_resource_release(resource);
}

bool wgf_core_priv_resource_release(wgf_handle_t resource)
{
    wgf_core_priv_handle_pool_t *pool_ptr = pool_of(resource);
    wgf_core_priv_resource_t *record_ptr = wgf_core_priv_resource_get(resource);

    if (record_ptr == NULL) {
        if (resource != 0) {
            wgf_log_warn("wgf_resource_release: %u isn't a resource (released already, or an object)",
                         (unsigned int)resource);
        }
        return false;
    }
    if (record_ptr->permanent) return true;
    if (record_ptr->refs > 0) record_ptr->refs--;
    if (record_ptr->refs == 0) free_record(pool_ptr, resource, record_ptr);
    return true;
}

bool wgf_resource_set_load_budget(float milliseconds)
{
    if (!isfinite(milliseconds) || milliseconds < 0.0f) return false;
    wgf_core_priv_load_set_budget(milliseconds); /* 0: one step a frame */
    return true;
}

float wgf_resource_get_load_budget(void)
{
    return wgf_core_priv_load_get_budget();
}

void wgf_core_priv_resource_set_found(wgf_handle_t resource, const char *found)
{
    wgf_core_priv_resource_t *record_ptr = wgf_core_priv_resource_get(resource);
    if (record_ptr != NULL && found != NULL) wgf_core_priv_format(record_ptr->found, sizeof(record_ptr->found), "%s",
                                                                  found);
}
