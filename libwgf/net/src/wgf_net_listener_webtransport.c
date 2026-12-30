/* A network listener's WebTransport backend (wgf_net_listener_priv.h): libwtf's server, on MsQuic
 * (deps/libwtf; MsQuic loaded as wgf_net_quic.c loads it), a context of its own for each listener.
 * libwtf calls back on MsQuic's threads; what happens is queued under the listener's lock for
 * wgf_net.c's update.
 *
 * A request is deferred (libwtf's WTF_CONNECTION_DEFER) and queued as its REQUEST; the program's
 * accept completes it, and libwtf raises its session's CONNECTED inside that call, on the
 * program's thread, so the session is matched to its request there. The client has libwtf's 200 before
 * then, so its stream, its datagrams, and its end may arrive on MsQuic's threads first: they are
 * matched to the request being accepted, and what they carry waits for the session's OPEN. Its reject sends its status
 * (wtf_connection_request_reject, libwgf's), and a request not answered in 5 seconds is rejected
 * (503) at the next update. Messages are framed on one unidirectional stream each way, as
 * wgf_webtransport.h states (wgf_net_priv_wt_frames_feed, the client's own). A session's record is
 * counted: libwtf's session, and its client's stream, each hold it until they end. Every libwtf call
 * is made outside the lock, since one may call back at once (a close raises its DISCONNECTED). */

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200112L /* clock_gettime */
#endif

#include <stdlib.h>
#include <string.h>

#include "wgf_core_format_priv.h"
#include "wgf_core_thread_priv.h"
#include "wgf_net_listener_priv.h"
#include "wgf_net_quic_priv.h"
#include "wgf_net_webtransport_priv.h"
#include "wtf.h"

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#endif

#define ANSWER_SECONDS 5.0
#define MESSAGE_MAX (16 * 1024 * 1024)

typedef enum record_state_t { RECORD_REQUESTED = 1, RECORD_OPEN, RECORD_ENDED } record_state_t;

typedef struct queued_t {
    wgf_net_priv_listen_event_t event;
    struct queued_t *next;
} queued_t;

typedef struct queue_t {
    queued_t *first, *last;
} queue_t;

/* What a libwtf session's context points to: the listener's, as the session is made, until CONNECTED gives
 * it its record's. */
typedef struct owner_t {
    struct transport_listen_t *listen;
    struct record_t *record; /* NULL in the listener's */
} owner_t;

typedef struct record_t {
    owner_t owner;
    uint32_t id;
    int refs;
    record_state_t state;
    wtf_connection_request_handle_t *request; /* while REQUESTED: the deferred one, until answered */
    double requested_at;
    wtf_session_t *session; /* once OPEN: retained */
    wtf_stream_t *send, *receive;
    wgf_net_priv_wt_frames_t frames;
    bool closed_here; /* close_session's: its code and reason are the CLOSED's */
    int close_code;
    char close_reason[124];
    queue_t early; /* while REQUESTED: what its session received already, queued after its OPEN */
    struct record_t *next;
} record_t;

typedef struct transport_listen_t {
    wgf_net_priv_listen_t base;
    owner_t owner;
    wtf_context_t *context;
    wtf_server_t *server;
    wgf_core_priv_mutex_t lock; /* over the records, the events, and accepting */
    record_t *records;
    queue_t events;
    uint32_t next_id;
    record_t *accepting; /* the record whose request accept is completing, which CONNECTED is */
} transport_listen_t;

void (*wgf_net_priv_listen_webtransport_connecting)(void);

static double now_seconds(void)
{
#if defined(_WIN32)
    return (double)GetTickCount64() / 1000.0;
#else
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
#endif
}

/* ---- events and records --------------------------------------------------------------- */

static queued_t *queued(wgf_net_priv_listen_event_t *event)
{
    queued_t *node = (queued_t *)calloc(1, sizeof(queued_t));
    if (node == NULL) wgf_net_priv_listen_event_clear(event);
    else node->event = *event;
    return node;
}

/* `node`, and those after it, at the end of `queue`: under the lock. */
static void append(queue_t *queue, queued_t *node)
{
    if (node == NULL) return;
    if (queue->last != NULL) queue->last->next = node;
    else queue->first = node;
    while (node->next != NULL) node = node->next;
    queue->last = node;
}

static void queue_clear(queue_t *queue)
{
    while (queue->first != NULL) {
        queued_t *node = queue->first;
        queue->first = node->next;
        wgf_net_priv_listen_event_clear(&node->event);
        free(node);
    }
    queue->last = NULL;
}

static void queue(transport_listen_t *wt, wgf_net_priv_listen_event_t *event)
{
    queued_t *node = queued(event);
    wgf_core_priv_mutex_lock(&wt->lock);
    append(&wt->events, node);
    wgf_core_priv_mutex_unlock(&wt->lock);
}

/* What a record's session received: queued, or held until its OPEN is. */
static void queue_received(record_t *record, wgf_net_priv_listen_event_t *event)
{
    transport_listen_t *wt = record->owner.listen;
    queued_t *node = queued(event);
    wgf_core_priv_mutex_lock(&wt->lock);
    append(record->state == RECORD_REQUESTED ? &record->early : &wt->events, node);
    wgf_core_priv_mutex_unlock(&wt->lock);
}

static void queue_closed(transport_listen_t *wt, uint32_t id, int code, const char *reason)
{
    wgf_net_priv_listen_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = WGF_NET_EVENT_CLOSED;
    event.id = id;
    event.code = code;
    event.reason = wgf_net_priv_listen_strdup(reason);
    queue(wt, &event);
}

/* A record found by its id, with a reference taken for the caller (record_unref); NULL if it
 * isn't one, or has ended. */
static record_t *record_take(transport_listen_t *wt, uint32_t id)
{
    record_t *record;
    wgf_core_priv_mutex_lock(&wt->lock);
    for (record = wt->records; record != NULL; record = record->next) {
        if (record->id == id && record->state != RECORD_ENDED) {
            record->refs++;
            break;
        }
    }
    wgf_core_priv_mutex_unlock(&wt->lock);
    return record;
}

static void record_unref(record_t *record)
{
    transport_listen_t *wt = record->owner.listen;
    bool last;
    wgf_core_priv_mutex_lock(&wt->lock);
    last = --record->refs == 0;
    if (last) {
        record_t **link = &wt->records;
        while (*link != NULL && *link != record) link = &(*link)->next;
        if (*link == record) *link = record->next;
    }
    wgf_core_priv_mutex_unlock(&wt->lock);
    if (!last) return;
    if (record->session != NULL) wtf_session_unref(record->session);
    if (record->request != NULL) wtf_connection_request_unref(record->request);
    wgf_net_priv_wt_frames_free(&record->frames);
    queue_clear(&record->early);
    free(record);
}

/* ---- libwtf's callbacks, on MsQuic's threads ------------------------------------------ */

static void message_done(void *context, unsigned char *data, size_t size)
{
    record_t *record = (record_t *)context;
    wgf_net_priv_listen_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = WGF_NET_EVENT_MESSAGE;
    event.id = record->id;
    event.data = data;
    event.size = (int)size;
    queue_received(record, &event);
}

static void on_receive(const wtf_stream_event_t *event)
{
    record_t *record = (record_t *)event->user_context;
    uint32_t i;
    if (record == NULL) return;
    if (event->type == WTF_STREAM_EVENT_DATA_RECEIVED) {
        for (i = 0; i < event->data_received.buffer_count; i++) {
            const wtf_buffer_t *buffer = &event->data_received.buffers[i];
            if (!wgf_net_priv_wt_frames_feed(&record->frames, buffer->data, buffer->length, message_done, record)) {
                if (record->session != NULL) wtf_session_close(record->session, 0, "a message past 16 MB");
                return;
            }
        }
    } else if (event->type == WTF_STREAM_EVENT_CLOSED || event->type == WTF_STREAM_EVENT_ABORTED) {
        wtf_stream_set_context(event->stream, NULL);
        record_unref(record); /* the stream's */
    }
}

static void on_ignored(const wtf_stream_event_t *event)
{
    (void)event;
}

static void address_text(const void *address, char *out, size_t size)
{
    const struct sockaddr *any = (const struct sockaddr *)address;
    char host[64] = "";
    out[0] = '\0';
    if (any == NULL) return;
    if (any->sa_family == AF_INET) {
        const struct sockaddr_in *v4 = (const struct sockaddr_in *)address;
        inet_ntop(AF_INET, &v4->sin_addr, host, sizeof(host));
        wgf_core_priv_format(out, size, "%s:%d", host, ntohs(v4->sin_port));
    } else if (any->sa_family == AF_INET6) {
        const struct sockaddr_in6 *v6 = (const struct sockaddr_in6 *)address;
        inet_ntop(AF_INET6, &v6->sin6_addr, host, sizeof(host));
        wgf_core_priv_format(out, size, "[%s]:%d", host, ntohs(v6->sin6_port));
    }
}

/* A request: deferred, its REQUEST queued. */
static wtf_connection_decision_t on_request(const wtf_connection_request_t *request,
                                            wtf_connection_response_t *response, void *user_context)
{
    transport_listen_t *wt = ((owner_t *)user_context)->listen;
    record_t *record = (record_t *)calloc(1, sizeof(record_t));
    wgf_net_priv_listen_event_t event;
    char address[96];
    (void)response;
    if (record == NULL) return WTF_CONNECTION_REJECT;
    record->request = request->handle; /* deferred: its reference this end's, which complete or reject consumes */
    record->refs = 1; /* the request's, then its session's */
    record->state = RECORD_REQUESTED;
    record->requested_at = now_seconds();
    record->owner.listen = wt;
    record->owner.record = record;
    address_text(request->peer_address, address, sizeof(address));
    wgf_core_priv_mutex_lock(&wt->lock);
    record->id = ++wt->next_id == 0 ? ++wt->next_id : wt->next_id;
    record->next = wt->records;
    wt->records = record;
    wgf_core_priv_mutex_unlock(&wt->lock);
    memset(&event, 0, sizeof(event));
    event.type = WGF_NET_EVENT_REQUEST;
    event.id = record->id;
    event.path = wgf_net_priv_listen_strdup(request->path);
    event.origin = wgf_net_priv_listen_strdup(request->origin);
    event.address = wgf_net_priv_listen_strdup(address);
    queue(wt, &event);
    return WTF_CONNECTION_DEFER;
}

/* A session's record: before its CONNECTED, that of the request accept is completing, one at a time. NULL once
 * the session has ended. */
static record_t *record_of(wtf_session_t *session)
{
    const owner_t *owner = (const owner_t *)wtf_session_get_context(session);
    record_t *record;
    if (owner == NULL || owner->record != NULL) return owner != NULL ? owner->record : NULL;
    wgf_core_priv_mutex_lock(&owner->listen->lock);
    record = owner->listen->accepting;
    wgf_core_priv_mutex_unlock(&owner->listen->lock);
    return record;
}

static void on_session(const wtf_session_event_t *event)
{
    transport_listen_t *wt;
    record_t *record = record_of(event->session);
    switch (event->type) {
    case WTF_SESSION_EVENT_CONNECTED: { /* inside accept's completion, on the program's thread */
        wtf_stream_t *send = NULL;
        bool ended;
        if (wgf_net_priv_listen_webtransport_connecting != NULL) wgf_net_priv_listen_webtransport_connecting();
        if (record == NULL) return; /* it has ended already */
        wt = record->owner.listen;
        wgf_core_priv_mutex_lock(&wt->lock);
        ended = record->state != RECORD_REQUESTED;
        if (!ended) {
            wtf_session_ref(event->session); /* neither calls back */
            wtf_session_set_context(event->session, &record->owner);
            record->session = event->session;
        }
        wgf_core_priv_mutex_unlock(&wt->lock);
        if (ended) return; /* as its record was found: accept queues its CLOSED */
        if (wtf_session_create_stream(event->session, WTF_STREAM_UNIDIRECTIONAL, on_ignored, NULL, &send) !=
            WTF_SUCCESS) {
            wtf_session_close(event->session, 0, "its messages' stream couldn't be opened");
            return;
        }
        {
            wgf_net_priv_listen_event_t opened;
            queued_t *node;
            memset(&opened, 0, sizeof(opened));
            opened.type = WGF_NET_EVENT_OPEN;
            opened.id = record->id;
            node = queued(&opened);
            wgf_core_priv_mutex_lock(&wt->lock);
            ended = record->state != RECORD_REQUESTED; /* as its stream was made: its CLOSED is queued */
            if (!ended) {
                record->send = send;
                record->state = RECORD_OPEN;
                append(&wt->events, node);
                append(&wt->events, record->early.first);
                memset(&record->early, 0, sizeof(record->early));
            }
            wgf_core_priv_mutex_unlock(&wt->lock);
            if (ended) {
                free(node);
                wtf_stream_unref(send);
            }
        }
        break;
    }
    case WTF_SESSION_EVENT_DATAGRAM_RECEIVED: {
        wgf_net_priv_listen_event_t datagram;
        if (record == NULL) return;
        memset(&datagram, 0, sizeof(datagram));
        datagram.type = WGF_NET_EVENT_DATAGRAM;
        datagram.id = record->id;
        datagram.data = (unsigned char *)malloc((size_t)event->datagram_received.length + 1);
        if (datagram.data == NULL) return;
        memcpy(datagram.data, event->datagram_received.data, event->datagram_received.length);
        datagram.data[event->datagram_received.length] = '\0';
        datagram.size = (int)event->datagram_received.length;
        queue_received(record, &datagram);
        break;
    }
    case WTF_SESSION_EVENT_STREAM_OPENED: {
        /* raised for this end's own streams too: the client's have its initiator's bit 0 (RFC 9000, 2.1) */
        wtf_stream_t *stream = event->stream_opened.stream;
        uint64_t id = 1;
        bool adopt = false;
        if (record == NULL) return;
        if (wtf_stream_get_id(stream, &id) != WTF_SUCCESS || (id & 1u) != 0) return;
        wgf_core_priv_mutex_lock(&record->owner.listen->lock);
        if (event->stream_opened.stream_type == WTF_STREAM_UNIDIRECTIONAL && record->receive == NULL) {
            record->receive = stream;
            record->refs++; /* the stream's */
            adopt = true;
        }
        wgf_core_priv_mutex_unlock(&record->owner.listen->lock);
        wtf_stream_set_context(stream, adopt ? record : NULL);
        wtf_stream_set_callback(stream, adopt ? on_receive : on_ignored);
        break;
    }
    case WTF_SESSION_EVENT_DISCONNECTED: {
        const char *reason = event->disconnected.reason != NULL ? event->disconnected.reason : "";
        wtf_stream_t *send;
        int code;
        bool connected;
        if (record == NULL) return;
        wt = record->owner.listen;
        wgf_core_priv_mutex_lock(&wt->lock);
        record->state = RECORD_ENDED;
        connected = record->session != NULL;
        wtf_session_set_context(event->session, NULL);
        send = record->send; /* the stream this end made, which it holds: let go of with its session */
        record->send = NULL;
        wgf_core_priv_mutex_unlock(&wt->lock);
        if (send != NULL) wtf_stream_unref(send);
        if (!connected) return; /* before its CONNECTED: accept, which has its record, queues its CLOSED */
        if (record->closed_here) {
            code = record->close_code;
            reason = record->close_reason;
        } else {
            code = strcmp(reason, "Connection shutdown") == 0 ? WGF_NET_CLOSE_LOST
                                                              : (int)event->disconnected.error_code;
        }
        queue_closed(wt, record->id, code, reason);
        record_unref(record); /* its session's */
        break;
    }
    default:
        break;
    }
}

/* ---- the program's calls ----------------------------------------------------------------- */

/* Requests not answered in 5 seconds rejected (503), each with its CLOSED. */
static void overdue(transport_listen_t *wt)
{
    const double now = now_seconds();
    for (;;) {
        record_t *record, *late = NULL;
        wgf_core_priv_mutex_lock(&wt->lock);
        for (record = wt->records; record != NULL; record = record->next) {
            if (record->state == RECORD_REQUESTED && now - record->requested_at > ANSWER_SECONDS) {
                late = record;
                late->state = RECORD_ENDED;
                break;
            }
        }
        wgf_core_priv_mutex_unlock(&wt->lock);
        if (late == NULL) return;
        wtf_connection_request_reject(late->request, 503);
        late->request = NULL; /* consumed */
        queue_closed(wt, late->id, 503, "not answered in 5 seconds");
        record_unref(late); /* the request's */
    }
}

static bool wt_poll(wgf_net_priv_listen_t *listen, wgf_net_priv_listen_event_t *event)
{
    transport_listen_t *wt = (transport_listen_t *)listen;
    queued_t *node;
    overdue(wt);
    wgf_core_priv_mutex_lock(&wt->lock);
    node = wt->events.first;
    if (node != NULL) {
        wt->events.first = node->next;
        if (wt->events.first == NULL) wt->events.last = NULL;
    }
    wgf_core_priv_mutex_unlock(&wt->lock);
    if (node == NULL) return false;
    *event = node->event;
    free(node);
    return true;
}

static void wt_accept(wgf_net_priv_listen_t *listen, uint32_t id)
{
    transport_listen_t *wt = (transport_listen_t *)listen;
    record_t *record = record_take(wt, id);
    wtf_connection_request_handle_t *request;
    if (record == NULL) return;
    if (record->state != RECORD_REQUESTED) {
        record_unref(record);
        return;
    }
    wgf_core_priv_mutex_lock(&wt->lock);
    request = record->request;
    record->request = NULL; /* consumed by its completion */
    wt->accepting = record;
    wgf_core_priv_mutex_unlock(&wt->lock);
    if (wtf_connection_request_complete(request, WTF_CONNECTION_ACCEPT) != WTF_SUCCESS || record->session == NULL) {
        wgf_core_priv_mutex_lock(&wt->lock);
        record->state = RECORD_ENDED;
        wgf_core_priv_mutex_unlock(&wt->lock);
        if (record->session == NULL) {
            queue_closed(wt, id, WGF_NET_CLOSE_LOST, "its session couldn't be made");
            record_unref(record); /* the request's */
        }
    }
    wgf_core_priv_mutex_lock(&wt->lock);
    wt->accepting = NULL;
    wgf_core_priv_mutex_unlock(&wt->lock);
    record_unref(record);
}

static void wt_reject(wgf_net_priv_listen_t *listen, uint32_t id, int status)
{
    transport_listen_t *wt = (transport_listen_t *)listen;
    record_t *record = record_take(wt, id);
    wtf_connection_request_handle_t *request;
    if (record == NULL) return;
    wgf_core_priv_mutex_lock(&wt->lock);
    request = record->state == RECORD_REQUESTED ? record->request : NULL;
    if (request != NULL) {
        record->request = NULL;
        record->state = RECORD_ENDED;
    }
    wgf_core_priv_mutex_unlock(&wt->lock);
    if (request != NULL) {
        wtf_connection_request_reject(request, (uint16_t)status);
        queue_closed(wt, id, status, "rejected");
        record_unref(record); /* the request's */
    }
    record_unref(record);
}

/* An open record's session, retained for the caller (wtf_session_unref), and its stream, retained
 * too (wtf_stream_unref); NULL if it isn't open. */
static wtf_session_t *open_session(transport_listen_t *wt, uint32_t id, record_t **record_out, wtf_stream_t **send)
{
    record_t *record = record_take(wt, id);
    wtf_session_t *session = NULL;
    if (record == NULL) return NULL;
    wgf_core_priv_mutex_lock(&wt->lock);
    if (record->state == RECORD_OPEN && record->session != NULL) {
        session = record->session;
        wtf_session_ref(session);
        if (send != NULL) { /* retained for the caller (wtf_stream_unref), as its session may end meanwhile */
            *send = record->send;
            if (record->send != NULL) wtf_stream_ref(record->send);
        }
    }
    wgf_core_priv_mutex_unlock(&wt->lock);
    if (session == NULL) {
        record_unref(record);
        return NULL;
    }
    *record_out = record;
    return session;
}

static bool wt_send(wgf_net_priv_listen_t *listen, uint32_t id, const unsigned char *data, int size, bool text)
{
    transport_listen_t *wt = (transport_listen_t *)listen;
    record_t *record;
    wtf_stream_t *send = NULL;
    wtf_session_t *session = open_session(wt, id, &record, &send);
    unsigned char *framed;
    size_t header_size;
    bool sent;
    (void)text; /* WebTransport's messages are bytes */
    if (session == NULL) return false;
    framed = (unsigned char *)malloc((size_t)size + 8);
    sent = framed != NULL && send != NULL;
    if (sent) {
        header_size = wgf_net_priv_wt_varint((uint64_t)size, framed);
        if (size > 0) memcpy(framed + header_size, data, (size_t)size);
        sent = wtf_stream_send_copy(send, framed, header_size + (size_t)size, false) == WTF_SUCCESS;
    }
    free(framed);
    if (send != NULL) wtf_stream_unref(send);
    wtf_session_unref(session);
    record_unref(record);
    return sent;
}

static bool wt_send_datagram(wgf_net_priv_listen_t *listen, uint32_t id, const unsigned char *data, int size)
{
    transport_listen_t *wt = (transport_listen_t *)listen;
    record_t *record;
    wtf_session_t *session = open_session(wt, id, &record, NULL);
    bool sent;
    if (session == NULL) return false;
    sent = (uint32_t)size <= wtf_session_get_max_datagram_size(session) &&
           wtf_session_send_datagram_copy(session, data, (size_t)size) == WTF_SUCCESS;
    wtf_session_unref(session);
    record_unref(record);
    return sent;
}

static int wt_max_datagram(wgf_net_priv_listen_t *listen, uint32_t id)
{
    transport_listen_t *wt = (transport_listen_t *)listen;
    record_t *record;
    wtf_session_t *session = open_session(wt, id, &record, NULL);
    int size;
    if (session == NULL) return 0;
    size = (int)wtf_session_get_max_datagram_size(session);
    wtf_session_unref(session);
    record_unref(record);
    return size;
}

static void wt_close(wgf_net_priv_listen_t *listen, uint32_t id, int code, const char *reason)
{
    transport_listen_t *wt = (transport_listen_t *)listen;
    record_t *record;
    wtf_session_t *session = open_session(wt, id, &record, NULL);
    if (session == NULL) return;
    record->closed_here = true;
    record->close_code = code;
    wgf_core_priv_format(record->close_reason, sizeof(record->close_reason), "%s", reason);
    wtf_session_close(session, (uint32_t)code, reason); /* its DISCONNECTED, inside the call */
    wtf_session_unref(session);
    record_unref(record);
}

static double wt_stat(wgf_net_priv_listen_t *listen, uint32_t id, wgf_net_stat_t stat)
{
    static const char *const keys[] = {"quic.smoothed_rtt_us", "quic.min_rtt_us", "quic.rtt_variance_us",
                                       "quic.packets_sent",    "quic.packets_lost", "quic.bytes_sent",
                                       "quic.bytes_received"};
    transport_listen_t *wt = (transport_listen_t *)listen;
    record_t *record;
    wtf_session_t *session = open_session(wt, id, &record, NULL);
    uint64_t value = 0;
    double result = WGF_NET_STAT_NONE;
    if (session == NULL) return WGF_NET_STAT_NONE;
    if (wtf_session_get_stat(session, keys[stat], &value) == WTF_SUCCESS) {
        result = stat <= WGF_NET_STAT_RTT_VARIANCE ? (double)value / 1000.0 : (double)value; /* µs to ms */
    }
    wtf_session_unref(session);
    record_unref(record);
    return result;
}

static void wt_stop(wgf_net_priv_listen_t *listen)
{
    transport_listen_t *wt = (transport_listen_t *)listen;
    record_t *record;
    for (;;) { /* requests not answered rejected while their server is there to send it */
        record_t *pending = NULL;
        wgf_core_priv_mutex_lock(&wt->lock);
        for (record = wt->records; record != NULL; record = record->next) {
            if (record->state == RECORD_REQUESTED && record->request != NULL) {
                pending = record;
                pending->state = RECORD_ENDED;
                break;
            }
        }
        wgf_core_priv_mutex_unlock(&wt->lock);
        if (pending == NULL) break;
        wtf_connection_request_reject(pending->request, 503);
        pending->request = NULL;
        record_unref(pending); /* the request's */
    }
    wtf_server_stop(wt->server); /* its sessions' DISCONNECTED raised as it stops */
    wtf_server_destroy(wt->server);
    wtf_context_destroy(wt->context);
    while ((record = wt->records) != NULL) { /* what libwtf didn't end */
        wt->records = record->next;
        if (record->send != NULL) wtf_stream_unref(record->send);
        if (record->session != NULL) wtf_session_unref(record->session);
        if (record->request != NULL) wtf_connection_request_unref(record->request);
        wgf_net_priv_wt_frames_free(&record->frames);
        queue_clear(&record->early);
        free(record);
    }
    queue_clear(&wt->events);
    wgf_core_priv_mutex_destroy(&wt->lock);
    free(wt);
}

static const wgf_net_priv_listen_ops_t ops = {
    .poll = wt_poll,
    .accept = wt_accept,
    .reject = wt_reject,
    .send = wt_send,
    .send_datagram = wt_send_datagram,
    .max_datagram = wt_max_datagram,
    .close = wt_close,
    .stat = wt_stat,
    .stop = wt_stop,
};

/* A UDP port free now, for WGF_NET_PORT_ANY: libwtf doesn't report the one it was given. 0 if
 * none could be had. */
static int free_udp_port(void)
{
    struct sockaddr_in address;
    socklen_t size = sizeof(address);
    int port = 0;
#if defined(_WIN32)
    WSADATA wsa;
    SOCKET probe;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 0;
    probe = socket(AF_INET, SOCK_DGRAM, 0);
    if (probe == INVALID_SOCKET) {
        WSACleanup();
        return 0;
    }
#else
    const int probe = socket(AF_INET, SOCK_DGRAM, 0);
    if (probe < 0) return 0;
#endif
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    if (bind(probe, (struct sockaddr *)&address, sizeof(address)) == 0 &&
        getsockname(probe, (struct sockaddr *)&address, &size) == 0) {
        port = ntohs(address.sin_port);
    }
#if defined(_WIN32)
    closesocket(probe);
    WSACleanup();
#else
    close(probe);
#endif
    return port;
}

wgf_net_priv_listen_t *wgf_net_priv_listen_webtransport(int port, const char *certificate_path, const char *key_path,
                                                        int *port_out, char *why, size_t why_size)
{
    transport_listen_t *wt;
    wtf_context_config_t context_config;
    wtf_certificate_config_t certificate;
    wtf_server_config_t config;
    if (wgf_net_priv_quic_why()[0] != '\0') {
        wgf_core_priv_format(why, why_size, "%s", wgf_net_priv_quic_why());
        return NULL;
    }
    if (port == 0 && (port = free_udp_port()) == 0) {
        wgf_core_priv_format(why, why_size, "no UDP port was free");
        return NULL;
    }
    wt = (transport_listen_t *)calloc(1, sizeof(transport_listen_t));
    if (wt == NULL) {
        wgf_core_priv_format(why, why_size, "out of memory");
        return NULL;
    }
    wt->base.ops = &ops;
    wt->owner.listen = wt;
    wgf_core_priv_mutex_init(&wt->lock);
    memset(&context_config, 0, sizeof(context_config));
    if (wtf_context_create(&context_config, &wt->context) != WTF_SUCCESS) {
        wgf_core_priv_format(why, why_size, "%s", wgf_net_priv_quic_why()[0] != '\0' ? wgf_net_priv_quic_why()
                                                                                      : "MsQuic couldn't be started");
        wgf_core_priv_mutex_destroy(&wt->lock);
        free(wt);
        return NULL;
    }
    memset(&certificate, 0, sizeof(certificate));
    certificate.cert_type = WTF_CERT_TYPE_FILE;
    certificate.cert_data.file.cert_path = certificate_path;
    certificate.cert_data.file.key_path = key_path;
    memset(&config, 0, sizeof(config));
    config.port = (uint16_t)port;
    config.cert_config = &certificate;
    config.max_sessions_per_connection = 1;
    config.max_streams_per_session = 16;
    config.idle_timeout_ms = 10000; /* a client that stops answering: lost, as a WebSocket's is */
    config.handshake_timeout_ms = 10000;
    config.connection_validator = on_request;
    config.session_callback = on_session;
    config.user_context = &wt->owner;
    if (wtf_server_create(wt->context, &config, &wt->server) != WTF_SUCCESS) {
        wgf_core_priv_format(why, why_size, "the certificate couldn't be read, or the server made");
        wtf_context_destroy(wt->context);
        wgf_core_priv_mutex_destroy(&wt->lock);
        free(wt);
        return NULL;
    }
    if (wtf_server_start(wt->server) != WTF_SUCCESS) {
        wgf_core_priv_format(why, why_size, "the port couldn't be listened on (in use?)");
        wtf_server_destroy(wt->server);
        wtf_context_destroy(wt->context);
        wgf_core_priv_mutex_destroy(&wt->lock);
        free(wt);
        return NULL;
    }
    *port_out = port;
    return &wt->base;
}
