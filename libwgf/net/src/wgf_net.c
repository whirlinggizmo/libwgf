/* The net layer's own section (wgf_net.h): wgf_net_update, which advances net's clients without
 * libwgf's frame (their parts' updates, as the frame runs them), and network listeners, the
 * server's side of the transport.
 * Listeners and their sessions are objects of pools of their own ("net.listener", "net.session").
 * A listener's backend (wgf_net_listener_priv.h) runs its sessions on its own thread; update takes
 * what it queued into the listener's events, giving each session a handle at its REQUEST, and a
 * pop reads them, destroying a CLOSED session's handle at the next pop. Every call is the program
 * thread's. */

#include "wgf_net.h"

#include <stdlib.h>
#include <string.h>

#include "wgf_core_handle_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_log.h"
#include "wgf_net_listener_priv.h"

bool wgf_net_update(void)
{
    if (wgf_core_priv_part_is_framed()) return false;
    wgf_core_priv_part_update_orders(WGF_CORE_PRIV_PART_HTTP, WGF_CORE_PRIV_PART_WEBTRANSPORT, 0.0f);
    return true;
}

#define LISTENERS_MAX 64
#define SESSIONS_MAX 16384
#define EVENTS_INITIAL 32

typedef enum session_state_t { SESSION_REQUESTED = 1, SESSION_OPEN, SESSION_CLOSED } session_state_t;

typedef struct session_t {
    wgf_net_listener_t listener;
    uint32_t id; /* the backend's */
    session_state_t state;
    char *path, *origin, *address;
} session_t;

typedef struct event_t {
    wgf_net_priv_listen_event_t taken;
    wgf_net_session_t session;
} event_t;

typedef struct listener_t {
    wgf_net_priv_listen_t *listen;
    wgf_net_session_kind_t kind;
    int port;
    event_t *events; /* taken by update, popped in order */
    int event_count, event_capacity, event_next;
    event_t popped; /* the event the getters read; its session's handle freed at the next pop if CLOSED */
    bool has_popped;
} listener_t;

static struct {
    bool ready;
    wgf_core_priv_handle_pool_t listeners_pool, sessions_pool;
    listener_t *listeners;
    session_t *sessions;
} net;

static void stop(void);

static wgf_core_priv_part_t part = {.name = "net listeners",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_ASSET,
                                    .order = WGF_CORE_PRIV_PART_NET_LISTENER,
                                    .stop = stop};

static bool ready(void)
{
    if (!net.ready) {
        net.ready =
            wgf_core_priv_handle_pool_init(&net.listeners_pool, WGF_CORE_PRIV_HANDLE_KIND_NET_LISTENER,
                                           (void **)&net.listeners, sizeof(listener_t), 2, LISTENERS_MAX + 1) &&
            wgf_core_priv_handle_pool_init(&net.sessions_pool, WGF_CORE_PRIV_HANDLE_KIND_NET_SESSION,
                                           (void **)&net.sessions, sizeof(session_t), 16, SESSIONS_MAX + 1);
    }
    if (net.ready) wgf_core_priv_part_install(&part);
    return net.ready;
}

void wgf_net_priv_listen_event_clear(wgf_net_priv_listen_event_t *event)
{
    free(event->data);
    free(event->reason);
    free(event->path);
    free(event->origin);
    free(event->address);
    memset(event, 0, sizeof(*event));
}

char *wgf_net_priv_listen_strdup(const char *text)
{
    const size_t size = strlen(text != NULL ? text : "") + 1;
    char *copy = (char *)malloc(size);
    if (copy != NULL) memcpy(copy, text != NULL ? text : "", size);
    return copy;
}

static listener_t *listener_of(wgf_net_listener_t handle, const char *caller)
{
    uint16_t index;
    if (!net.ready || !wgf_core_priv_handle_pool_resolve_at(&net.listeners_pool, handle, &index, caller)) return NULL;
    return &net.listeners[index];
}

static session_t *session_of(wgf_net_session_t handle, const char *caller)
{
    uint16_t index;
    if (!net.ready || !wgf_core_priv_handle_pool_resolve_at(&net.sessions_pool, handle, &index, caller)) return NULL;
    return &net.sessions[index];
}

/* A session of a listener's, by its backend's id: 0 if it hasn't one. A listener's sessions are
 * few enough to be looked through. */
static wgf_net_session_t session_by_id(wgf_net_listener_t listener, uint32_t id)
{
    int i;
    for (i = 1; i < net.sessions_pool.capacity; i++) {
        if (net.sessions_pool.occupied[i] && net.sessions[i].listener == listener && net.sessions[i].id == id) {
            return wgf_core_priv_handle_pool_handle_from_index(&net.sessions_pool, (uint16_t)i);
        }
    }
    return 0;
}

static void session_free(wgf_net_session_t handle)
{
    session_t *session = session_of(handle, NULL);
    if (session == NULL) return;
    free(session->path);
    free(session->origin);
    free(session->address);
    memset(session, 0, sizeof(*session));
    wgf_core_priv_handle_pool_free(&net.sessions_pool, handle);
}

/* The popped event let go: its bytes freed, and a CLOSED session's handle. */
static void popped_clear(listener_t *listener)
{
    if (!listener->has_popped) return;
    if (listener->popped.taken.type == WGF_NET_EVENT_CLOSED) session_free(listener->popped.session);
    wgf_net_priv_listen_event_clear(&listener->popped.taken);
    listener->popped.session = 0;
    listener->has_popped = false;
}

static void listener_clear(wgf_net_listener_t handle, listener_t *listener)
{
    int i;
    popped_clear(listener);
    for (i = listener->event_next; i < listener->event_count; i++) {
        wgf_net_priv_listen_event_clear(&listener->events[i].taken);
    }
    free(listener->events);
    if (listener->listen != NULL) listener->listen->ops->stop(listener->listen);
    for (i = 1; i < net.sessions_pool.capacity; i++) {
        if (net.sessions_pool.occupied[i] && net.sessions[i].listener == handle) {
            session_free(wgf_core_priv_handle_pool_handle_from_index(&net.sessions_pool, (uint16_t)i));
        }
    }
    memset(listener, 0, sizeof(*listener));
}

static void stop(void)
{
    int i;
    for (i = 1; i < net.listeners_pool.capacity; i++) {
        if (net.listeners_pool.occupied[i]) {
            const wgf_net_listener_t handle =
                wgf_core_priv_handle_pool_handle_from_index(&net.listeners_pool, (uint16_t)i);
            listener_clear(handle, &net.listeners[i]);
        }
    }
    wgf_core_priv_handle_pool_destroy(&net.sessions_pool);
    wgf_core_priv_handle_pool_destroy(&net.listeners_pool);
    memset(&net, 0, sizeof(net));
}

static wgf_net_listener_t create(wgf_net_session_kind_t kind, int port, const char *certificate_path,
                                 const char *key_path, const char *caller)
{
    char why[256] = "";
    int actual = 0;
    wgf_net_priv_listen_t *listen;
    wgf_net_listener_t handle;
    uint16_t index;
    if (port < 0 || port > 65535) {
        wgf_log_error("%s: port %d isn't a port (0 to 65535; WGF_NET_PORT_ANY for a free one)", caller, port);
        return 0;
    }
    if ((certificate_path == NULL) != (key_path == NULL)) {
        wgf_log_error("%s: a certificate requires its key, and a key its certificate", caller);
        return 0;
    }
    if (!ready()) return 0;
    listen = kind == WGF_NET_SESSION_WEBSOCKET
                 ? wgf_net_priv_listen_websocket(port, certificate_path, key_path, &actual, why, sizeof(why))
                 : wgf_net_priv_listen_webtransport(port, certificate_path, key_path, &actual, why, sizeof(why));
    if (listen == NULL) {
        wgf_log_error("%s: port %d: %s", caller, port, why);
        return 0;
    }
    handle = wgf_core_priv_handle_pool_alloc(&net.listeners_pool);
    if (!wgf_core_priv_handle_pool_resolve(&net.listeners_pool, handle, &index)) {
        wgf_log_error("%s: no room for another listener", caller);
        listen->ops->stop(listen);
        return 0;
    }
    memset(&net.listeners[index], 0, sizeof(listener_t));
    net.listeners[index].listen = listen;
    net.listeners[index].kind = kind;
    net.listeners[index].port = actual;
    return handle;
}

WGF_API wgf_net_listener_t wgf_net_listener_create_websocket(int port, const char *certificate_path,
                                                             const char *key_path)
{
    return create(WGF_NET_SESSION_WEBSOCKET, port, certificate_path, key_path, "wgf_net_listener_create_websocket");
}

WGF_API wgf_net_listener_t wgf_net_listener_create_webtransport(int port, const char *certificate_path,
                                                                const char *key_path)
{
    if (certificate_path == NULL || key_path == NULL) {
        wgf_log_error("wgf_net_listener_create_webtransport: WebTransport requires a certificate and its key");
        return 0;
    }
    return create(WGF_NET_SESSION_WEBTRANSPORT, port, certificate_path, key_path,
                  "wgf_net_listener_create_webtransport");
}

WGF_API bool wgf_net_listener_destroy(wgf_net_listener_t handle)
{
    listener_t *listener = listener_of(handle, "wgf_net_listener_destroy");
    if (listener == NULL) return false;
    listener_clear(handle, listener);
    return wgf_core_priv_handle_pool_free(&net.listeners_pool, handle);
}

WGF_API int wgf_net_listener_get_port(wgf_net_listener_t handle)
{
    const listener_t *listener = listener_of(handle, "wgf_net_listener_get_port");
    return listener != NULL ? listener->port : 0;
}

WGF_API wgf_net_session_kind_t wgf_net_listener_get_kind(wgf_net_listener_t handle)
{
    const listener_t *listener = listener_of(handle, "wgf_net_listener_get_kind");
    return listener != NULL ? listener->kind : WGF_NET_SESSION_NONE;
}

/* ---- events ------------------------------------------------------------------------- */

/* An event taken from the backend, in order: a REQUEST gives its session a handle (none if there
 * isn't room: it is rejected, 503), and OPEN and CLOSED move its state. */
static void take(wgf_net_listener_t handle, listener_t *listener, wgf_net_priv_listen_event_t *taken)
{
    wgf_net_session_t session = 0;
    session_t *record;
    if (taken->type == WGF_NET_EVENT_REQUEST) {
        uint16_t index;
        session = wgf_core_priv_handle_pool_alloc(&net.sessions_pool);
        if (!wgf_core_priv_handle_pool_resolve(&net.sessions_pool, session, &index)) {
            wgf_log_warn("wgf_net_listener_update: no room for another session: one is rejected (503)");
            listener->listen->ops->reject(listener->listen, taken->id, 503);
            wgf_net_priv_listen_event_clear(taken);
            return;
        }
        record = &net.sessions[index];
        memset(record, 0, sizeof(*record));
        record->listener = handle;
        record->id = taken->id;
        record->state = SESSION_REQUESTED;
        record->path = wgf_net_priv_listen_strdup(taken->path);
        record->origin = wgf_net_priv_listen_strdup(taken->origin);
        record->address = wgf_net_priv_listen_strdup(taken->address);
    } else {
        session = session_by_id(handle, taken->id);
        record = session_of(session, NULL);
        if (record == NULL) { /* a session it didn't have room for: its CLOSED, after its rejection */
            wgf_net_priv_listen_event_clear(taken);
            return;
        }
        if (taken->type == WGF_NET_EVENT_OPEN) record->state = SESSION_OPEN;
        if (taken->type == WGF_NET_EVENT_CLOSED) record->state = SESSION_CLOSED;
    }
    if (listener->event_count == listener->event_capacity) {
        const int capacity = listener->event_capacity > 0 ? listener->event_capacity * 2 : EVENTS_INITIAL;
        event_t *grown = (event_t *)realloc(listener->events, (size_t)capacity * sizeof(event_t));
        if (grown == NULL) {
            wgf_net_priv_listen_event_clear(taken);
            return;
        }
        listener->events = grown;
        listener->event_capacity = capacity;
    }
    listener->events[listener->event_count].taken = *taken;
    listener->events[listener->event_count].session = session;
    listener->event_count++;
    memset(taken, 0, sizeof(*taken));
}

WGF_API bool wgf_net_listener_update(wgf_net_listener_t handle)
{
    listener_t *listener = listener_of(handle, "wgf_net_listener_update");
    wgf_net_priv_listen_event_t taken;
    if (listener == NULL) return false;
    if (listener->event_next > 0) { /* the events popped let go of: what is left moved down */
        memmove(listener->events, listener->events + listener->event_next,
                (size_t)(listener->event_count - listener->event_next) * sizeof(event_t));
        listener->event_count -= listener->event_next;
        listener->event_next = 0;
    }
    memset(&taken, 0, sizeof(taken));
    while (listener->listen->ops->poll(listener->listen, &taken)) take(handle, listener, &taken);
    return true;
}

WGF_API bool wgf_net_listener_pop_event(wgf_net_listener_t handle)
{
    listener_t *listener = listener_of(handle, "wgf_net_listener_pop_event");
    if (listener == NULL) return false;
    popped_clear(listener);
    if (listener->event_next == listener->event_count) return false;
    listener->popped = listener->events[listener->event_next++];
    listener->has_popped = true;
    return true;
}

/* The event popped, or NULL. */
static const event_t *popped(wgf_net_listener_t handle, const char *caller)
{
    const listener_t *listener = listener_of(handle, caller);
    return listener != NULL && listener->has_popped ? &listener->popped : NULL;
}

WGF_API wgf_net_event_type_t wgf_net_listener_get_event_type(wgf_net_listener_t handle)
{
    const event_t *event = popped(handle, "wgf_net_listener_get_event_type");
    return event != NULL ? event->taken.type : WGF_NET_EVENT_NONE;
}

WGF_API wgf_net_session_t wgf_net_listener_get_event_session(wgf_net_listener_t handle)
{
    const event_t *event = popped(handle, "wgf_net_listener_get_event_session");
    return event != NULL ? event->session : 0;
}

WGF_API const unsigned char *wgf_net_listener_get_data(wgf_net_listener_t handle)
{
    const event_t *event = popped(handle, "wgf_net_listener_get_data");
    return event != NULL ? event->taken.data : NULL;
}

WGF_API int wgf_net_listener_get_data_size(wgf_net_listener_t handle)
{
    const event_t *event = popped(handle, "wgf_net_listener_get_data_size");
    return event != NULL && event->taken.data != NULL ? event->taken.size : 0;
}

WGF_API bool wgf_net_listener_is_event_text(wgf_net_listener_t handle)
{
    const event_t *event = popped(handle, "wgf_net_listener_is_event_text");
    return event != NULL && event->taken.type == WGF_NET_EVENT_MESSAGE && event->taken.text;
}

WGF_API int wgf_net_listener_get_event_close_code(wgf_net_listener_t handle)
{
    const event_t *event = popped(handle, "wgf_net_listener_get_event_close_code");
    return event != NULL && event->taken.type == WGF_NET_EVENT_CLOSED ? event->taken.code : 0;
}

WGF_API const char *wgf_net_listener_get_event_close_reason(wgf_net_listener_t handle)
{
    const event_t *event = popped(handle, "wgf_net_listener_get_event_close_reason");
    return event != NULL && event->taken.type == WGF_NET_EVENT_CLOSED && event->taken.reason != NULL
               ? event->taken.reason
               : "";
}

/* ---- sessions ----------------------------------------------------------------------- */

/* A session of the listener's, in a state (0: any), and its listener; NULL otherwise. */
static session_t *session_in(wgf_net_listener_t handle, wgf_net_session_t session_handle, session_state_t state,
                             listener_t **listener_out, const char *caller)
{
    listener_t *listener = listener_of(handle, caller);
    session_t *session = listener != NULL ? session_of(session_handle, caller) : NULL;
    if (session == NULL || session->listener != handle || (state != 0 && session->state != state)) return NULL;
    if (listener_out != NULL) *listener_out = listener;
    return session;
}

WGF_API bool wgf_net_listener_accept_session(wgf_net_listener_t handle, wgf_net_session_t session_handle)
{
    listener_t *listener;
    session_t *session =
        session_in(handle, session_handle, SESSION_REQUESTED, &listener, "wgf_net_listener_accept_session");
    if (session == NULL) return false;
    listener->listen->ops->accept(listener->listen, session->id);
    session->state = SESSION_OPEN; /* answered: its OPEN, or its CLOSED, follows */
    return true;
}

WGF_API bool wgf_net_listener_reject_session(wgf_net_listener_t handle, wgf_net_session_t session_handle, int status)
{
    listener_t *listener;
    session_t *session =
        session_in(handle, session_handle, SESSION_REQUESTED, &listener, "wgf_net_listener_reject_session");
    if (session == NULL || status < 400 || status > 599) return false;
    listener->listen->ops->reject(listener->listen, session->id, status);
    session->state = SESSION_CLOSED; /* its CLOSED follows */
    return true;
}

WGF_API wgf_net_session_kind_t wgf_net_listener_get_session_kind(wgf_net_listener_t handle,
                                                                 wgf_net_session_t session_handle)
{
    listener_t *listener;
    return session_in(handle, session_handle, 0, &listener, "wgf_net_listener_get_session_kind") != NULL
               ? listener->kind
               : WGF_NET_SESSION_NONE;
}

WGF_API const char *wgf_net_listener_get_session_path(wgf_net_listener_t handle, wgf_net_session_t session_handle)
{
    const session_t *session = session_in(handle, session_handle, 0, NULL, "wgf_net_listener_get_session_path");
    return session != NULL && session->path != NULL ? session->path : "";
}

WGF_API const char *wgf_net_listener_get_session_origin(wgf_net_listener_t handle, wgf_net_session_t session_handle)
{
    const session_t *session = session_in(handle, session_handle, 0, NULL, "wgf_net_listener_get_session_origin");
    return session != NULL && session->origin != NULL ? session->origin : "";
}

WGF_API const char *wgf_net_listener_get_session_address(wgf_net_listener_t handle, wgf_net_session_t session_handle)
{
    const session_t *session =
        session_in(handle, session_handle, 0, NULL, "wgf_net_listener_get_session_address");
    return session != NULL && session->address != NULL ? session->address : "";
}

WGF_API double wgf_net_listener_get_session_stat(wgf_net_listener_t handle, wgf_net_session_t session_handle,
                                                 wgf_net_stat_t stat)
{
    listener_t *listener;
    const session_t *session =
        session_in(handle, session_handle, SESSION_OPEN, &listener, "wgf_net_listener_get_session_stat");
    if (session == NULL || (int)stat < 0 || stat > WGF_NET_STAT_BYTES_RECEIVED) return WGF_NET_STAT_NONE;
    return listener->listen->ops->stat(listener->listen, session->id, stat);
}

WGF_API bool wgf_net_listener_send_message(wgf_net_listener_t handle, wgf_net_session_t session_handle,
                                           const unsigned char *data, int size, bool text)
{
    listener_t *listener;
    const session_t *session =
        session_in(handle, session_handle, SESSION_OPEN, &listener, "wgf_net_listener_send_message");
    if (session == NULL || size < 0 || size > 16 * 1024 * 1024 || (data == NULL && size > 0)) return false;
    return listener->listen->ops->send(listener->listen, session->id, data, size, text);
}

WGF_API bool wgf_net_listener_send_datagram(wgf_net_listener_t handle, wgf_net_session_t session_handle,
                                            const unsigned char *data, int size)
{
    listener_t *listener;
    const session_t *session =
        session_in(handle, session_handle, SESSION_OPEN, &listener, "wgf_net_listener_send_datagram");
    if (session == NULL || size < 0 || (data == NULL && size > 0)) return false;
    return listener->listen->ops->send_datagram(listener->listen, session->id, data, size);
}

WGF_API int wgf_net_listener_get_max_datagram_size(wgf_net_listener_t handle, wgf_net_session_t session_handle)
{
    listener_t *listener;
    const session_t *session =
        session_in(handle, session_handle, SESSION_OPEN, &listener, "wgf_net_listener_get_max_datagram_size");
    return session != NULL ? listener->listen->ops->max_datagram(listener->listen, session->id) : 0;
}

WGF_API bool wgf_net_listener_close_session(wgf_net_listener_t handle, wgf_net_session_t session_handle, int code,
                                            const char *reason)
{
    listener_t *listener;
    session_t *session = session_in(handle, session_handle, SESSION_OPEN, &listener, "wgf_net_listener_close_session");
    if (session == NULL || code < 0) return false;
    if (listener->kind == WGF_NET_SESSION_WEBSOCKET && code != 1000 && (code < 3000 || code > 4999)) return false;
    listener->listen->ops->close(listener->listen, session->id, code, reason != NULL ? reason : "");
    session->state = SESSION_CLOSED; /* its CLOSED follows */
    return true;
}
