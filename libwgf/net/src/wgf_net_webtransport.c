#include "wgf_webtransport.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_core_handle_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_log.h"
#include "wgf_net_webtransport_priv.h"

/* WebTransport (wgf_webtransport.h): sessions, objects of a pool of their own ("net.webtransport"),
 * each made by the platform (wgf_net_webtransport_priv.h). A part, installed by the first: at each
 * frame's start what has happened on each session is read, its datagrams and messages queued here,
 * and the platform's sessions released are let go of once closed. */

#define SESSIONS_MAX 256

typedef struct packet_t {
    struct packet_t *next;
    unsigned char *data;
    size_t size;
} packet_t;

typedef struct queue_t {
    packet_t *first, *last;
    int count;
} queue_t;

typedef struct session_t {
    wgf_webtransport_status_t status;
    wgf_net_priv_wt_t *wt; /* NULL once CLOSED */
    queue_t datagrams, messages;
    packet_t *popped; /* the last datagram or message popped */
    int max_datagram;
    int close_code;
    char *close_reason; /* malloc'd; NULL for none */
} session_t;

static struct {
    bool ready;
    wgf_core_priv_handle_pool_t sessions_pool;
    session_t *sessions;
} wt;

static session_t *session_of_at(wgf_webtransport_t session, const char *caller)
{
    uint16_t index;
    if (!wt.ready || !wgf_core_priv_handle_pool_resolve_at(&wt.sessions_pool, session, &index, caller)) return NULL;
    return &wt.sessions[index];
}
#define session_of(session) session_of_at((session), WGF_CORE_PRIV_CALLER)

/* ---- queues ------------------------------------------------------------------------- */

static void packet_free(packet_t *packet)
{
    if (packet == NULL) return;
    free(packet->data);
    free(packet);
}

static void queue_clear(queue_t *queue)
{
    while (queue->first != NULL) {
        packet_t *next = queue->first->next;
        packet_free(queue->first);
        queue->first = next;
    }
    memset(queue, 0, sizeof(*queue));
}

static void queue_push(queue_t *queue, unsigned char *data, size_t size)
{
    packet_t *packet = (packet_t *)calloc(1, sizeof(*packet));
    if (packet == NULL) {
        free(data);
        return;
    }
    packet->data = data;
    packet->size = size;
    if (queue->last != NULL) queue->last->next = packet;
    else queue->first = packet;
    queue->last = packet;
    queue->count++;
}

static bool queue_pop(queue_t *queue, packet_t **popped)
{
    packet_free(*popped);
    *popped = queue->first;
    if (queue->first == NULL) return false;
    queue->first = queue->first->next;
    if (queue->first == NULL) queue->last = NULL;
    queue->count--;
    return true;
}

/* ---- framing ------------------------------------------------------------------------ */

size_t wgf_net_priv_wt_varint(uint64_t value, unsigned char out[8])
{
    size_t length = value < 64u ? 1 : value < 16384u ? 2 : value < 1073741824u ? 4 : 8, i;
    for (i = 0; i < length; i++) out[i] = (unsigned char)(value >> (8 * (length - 1 - i)));
    out[0] |= (unsigned char)((length == 1 ? 0 : length == 2 ? 1 : length == 4 ? 2 : 3) << 6);
    return length;
}

bool wgf_net_priv_wt_frames_feed(wgf_net_priv_wt_frames_t *frames, const unsigned char *data, size_t size,
                                 void (*done)(void *context, unsigned char *data, size_t size), void *context)
{
    while (size > 0) {
        if (frames->body == NULL) { /* the size's integer */
            uint64_t value = 0;
            size_t i;
            if (frames->header_have == 0) frames->header_need = (size_t)1 << (data[0] >> 6);
            while (frames->header_have < frames->header_need && size > 0) {
                frames->header[frames->header_have++] = *data++;
                size--;
            }
            if (frames->header_have < frames->header_need) return true;
            value = frames->header[0] & 0x3Fu;
            for (i = 1; i < frames->header_need; i++) value = value << 8 | frames->header[i];
            frames->header_have = 0;
            if (value > WGF_NET_PRIV_WT_MESSAGE_MAX) return false;
            frames->body = (unsigned char *)malloc((size_t)value + 1);
            if (frames->body == NULL) return false;
            frames->body_need = (size_t)value;
            frames->body_have = 0;
        }
        {
            const size_t take = frames->body_need - frames->body_have < size ? frames->body_need - frames->body_have
                                                                             : size;
            memcpy(frames->body + frames->body_have, data, take);
            frames->body_have += take;
            data += take;
            size -= take;
        }
        if (frames->body_have == frames->body_need) {
            unsigned char *body = frames->body;
            body[frames->body_need] = '\0';
            frames->body = NULL;
            done(context, body, frames->body_need);
        }
    }
    return true;
}

void wgf_net_priv_wt_frames_free(wgf_net_priv_wt_frames_t *frames)
{
    free(frames->body);
    memset(frames, 0, sizeof(*frames));
}

/* ---- the part ----------------------------------------------------------------------- */

static void session_clear(session_t *session)
{
    if (session->wt != NULL) wgf_net_priv_wt_release(session->wt);
    queue_clear(&session->datagrams);
    queue_clear(&session->messages);
    packet_free(session->popped);
    free(session->close_reason);
    memset(session, 0, sizeof(*session));
}

static void happened(session_t *session, wgf_net_priv_wt_event_t *event)
{
    switch (event->kind) {
        case WGF_NET_PRIV_WT_EVENT_OPEN:
            session->status = WGF_WEBTRANSPORT_STATUS_OPEN;
            session->max_datagram = event->max_datagram;
            break;
        case WGF_NET_PRIV_WT_EVENT_DATAGRAM:
            queue_push(&session->datagrams, event->data, event->size);
            break;
        case WGF_NET_PRIV_WT_EVENT_MESSAGE:
            queue_push(&session->messages, event->data, event->size);
            break;
        case WGF_NET_PRIV_WT_EVENT_CLOSED:
            session->status = WGF_WEBTRANSPORT_STATUS_CLOSED;
            session->close_code = event->code;
            session->close_reason = (char *)event->data;
            session->max_datagram = 0;
            break;
        default:
            break;
    }
}

static void poll_session(session_t *session)
{
    while (session->wt != NULL) {
        wgf_net_priv_wt_event_t event = wgf_net_priv_wt_poll(session->wt);
        if (event.kind == WGF_NET_PRIV_WT_EVENT_NONE) break;
        happened(session, &event);
        if (event.kind == WGF_NET_PRIV_WT_EVENT_CLOSED) {
            wgf_net_priv_wt_release(session->wt);
            session->wt = NULL;
        }
    }
}

/* A session made of a platform's, OPEN or CONNECTING; 0 if there isn't room (it is released). */
static wgf_webtransport_t session_add(wgf_net_priv_wt_t *made, const char *caller)
{
    const wgf_webtransport_t handle = wgf_core_priv_handle_pool_alloc(&wt.sessions_pool);
    uint16_t index;
    if (!wgf_core_priv_handle_pool_resolve(&wt.sessions_pool, handle, &index)) {
        wgf_log_error("%s: no room for another WebTransport session", caller);
        wgf_net_priv_wt_release(made);
        return 0;
    }
    memset(&wt.sessions[index], 0, sizeof(wt.sessions[index]));
    wt.sessions[index].status = WGF_WEBTRANSPORT_STATUS_CONNECTING;
    wt.sessions[index].wt = made;
    return handle;
}

static void update(float dt)
{
    int i;
    (void)dt;
    wgf_net_priv_wt_tick(false);
    for (i = 1; i < wt.sessions_pool.capacity; i++) {
        if (wt.sessions_pool.occupied[i]) poll_session(&wt.sessions[i]);
    }
}

static void stop(void)
{
    int i;
    for (i = 1; i < wt.sessions_pool.capacity; i++) {
        if (wt.sessions_pool.occupied[i]) session_clear(&wt.sessions[i]);
    }
    wgf_net_priv_wt_tick(true);
    wgf_core_priv_handle_pool_destroy(&wt.sessions_pool);
    memset(&wt, 0, sizeof(wt));
}

static wgf_core_priv_part_t part = {.name = "webtransport",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_ASSET,
                                    .order = WGF_CORE_PRIV_PART_WEBTRANSPORT,
                                    .update = update,
                                    .stop = stop};

static bool ready(void)
{
    if (!wt.ready) {
        wt.ready = wgf_core_priv_handle_pool_init(&wt.sessions_pool, WGF_CORE_PRIV_HANDLE_KIND_WEBTRANSPORT,
                                                  (void **)&wt.sessions, sizeof(session_t), 4, SESSIONS_MAX + 1);
    }
    if (wt.ready) wgf_core_priv_part_install(&part);
    return wt.ready;
}

/* ---- the calls ---------------------------------------------------------------------- */

/* Whether `url` starts "https://", whatever its capitals, and has a host and no fragment. */
static bool https_url(const char *url)
{
    static const char scheme[] = "https://";
    size_t i;
    if (url == NULL) return false;
    for (i = 0; i < sizeof(scheme) - 1; i++) {
        const char c = url[i] >= 'A' && url[i] <= 'Z' ? (char)(url[i] - 'A' + 'a') : url[i];
        if (c != scheme[i]) return false;
    }
    if (url[i] == '\0' || url[i] == '/' || url[i] == ':') return false;
    for (; url[i] != '\0'; i++) {
        if ((unsigned char)url[i] <= ' ' || url[i] == 0x7F || url[i] == '#') return false;
    }
    return true;
}

/* A SHA-256 in hexadecimal, colons between bytes allowed, into `out`; false for anything else. */
static bool parse_hash(const char *text, uint8_t out[32])
{
    int count = 0, digit = -1;
    for (; *text != '\0'; text++) {
        const char c = *text;
        int v;
        if (c == ':') continue;
        v = c >= '0' && c <= '9'   ? c - '0'
            : c >= 'a' && c <= 'f' ? c - 'a' + 10
            : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                   : -1;
        if (v < 0 || count == 32) return false;
        if (digit < 0) {
            digit = v;
        } else {
            out[count++] = (uint8_t)(digit << 4 | v);
            digit = -1;
        }
    }
    return count == 32 && digit < 0;
}

wgf_webtransport_t wgf_webtransport_create(const char *url, const char *certificate_hash)
{
    uint8_t hash[32];
    wgf_net_priv_wt_t *made;
    if (!https_url(url)) {
        wgf_log_error("wgf_webtransport_create: %s: not an https URL", url != NULL ? url : "(NULL)");
        return 0;
    }
    if (certificate_hash != NULL && !parse_hash(certificate_hash, hash)) {
        wgf_log_error("wgf_webtransport_create: %s: the certificate hash isn't a SHA-256 in hexadecimal", url);
        return 0;
    }
    if (!ready()) return 0;
    made = wgf_net_priv_wt_open(url, certificate_hash != NULL ? hash : NULL);
    if (made == NULL) {
        wgf_log_error("wgf_webtransport_create: %s: it couldn't be started", url);
        return 0;
    }
    return session_add(made, "wgf_webtransport_create");
}

bool wgf_webtransport_destroy(wgf_webtransport_t session)
{
    session_t *found = session_of(session);
    if (found == NULL) return false;
    session_clear(found);
    return wgf_core_priv_handle_pool_free(&wt.sessions_pool, session);
}

wgf_webtransport_status_t wgf_webtransport_get_status(wgf_webtransport_t session)
{
    const session_t *found = session_of(session);
    return found != NULL ? found->status : WGF_WEBTRANSPORT_STATUS_NONE;
}

int wgf_webtransport_get_close_code(wgf_webtransport_t session)
{
    const session_t *found = session_of(session);
    return found != NULL ? found->close_code : 0;
}

const char *wgf_webtransport_get_close_reason(wgf_webtransport_t session)
{
    const session_t *found = session_of(session);
    return found != NULL && found->close_reason != NULL ? found->close_reason : "";
}

bool wgf_webtransport_send_datagram(wgf_webtransport_t session, const unsigned char *data, int size)
{
    session_t *found = session_of(session);
    if (found == NULL || found->status != WGF_WEBTRANSPORT_STATUS_OPEN || size < 0 || size > found->max_datagram ||
        (data == NULL && size > 0)) {
        return false;
    }
    return wgf_net_priv_wt_send_datagram(found->wt, data, (size_t)size);
}

double wgf_webtransport_get_stat(wgf_webtransport_t session, wgf_net_stat_t stat)
{
    const session_t *found = session_of(session);
    if (found == NULL || found->status != WGF_WEBTRANSPORT_STATUS_OPEN || found->wt == NULL || (int)stat < 0 ||
        stat > WGF_NET_STAT_BYTES_RECEIVED) {
        return WGF_NET_STAT_NONE;
    }
    return wgf_net_priv_wt_stat(found->wt, (int)stat);
}

int wgf_webtransport_get_max_datagram_size(wgf_webtransport_t session)
{
    const session_t *found = session_of(session);
    return found != NULL && found->status == WGF_WEBTRANSPORT_STATUS_OPEN ? found->max_datagram : 0;
}

bool wgf_webtransport_send_message(wgf_webtransport_t session, const unsigned char *data, int size)
{
    session_t *found = session_of(session);
    if (found == NULL || found->status != WGF_WEBTRANSPORT_STATUS_OPEN || size < 0 ||
        size > WGF_NET_PRIV_WT_MESSAGE_MAX || (data == NULL && size > 0)) {
        return false;
    }
    return wgf_net_priv_wt_send_message(found->wt, data, (size_t)size);
}

int wgf_webtransport_get_datagram_count(wgf_webtransport_t session)
{
    const session_t *found = session_of(session);
    return found != NULL ? found->datagrams.count : 0;
}

int wgf_webtransport_get_message_count(wgf_webtransport_t session)
{
    const session_t *found = session_of(session);
    return found != NULL ? found->messages.count : 0;
}

bool wgf_webtransport_pop_datagram(wgf_webtransport_t session)
{
    session_t *found = session_of(session);
    return found != NULL && queue_pop(&found->datagrams, &found->popped);
}

bool wgf_webtransport_pop_message(wgf_webtransport_t session)
{
    session_t *found = session_of(session);
    return found != NULL && queue_pop(&found->messages, &found->popped);
}

const unsigned char *wgf_webtransport_get_data(wgf_webtransport_t session)
{
    const session_t *found = session_of(session);
    return found != NULL && found->popped != NULL ? found->popped->data : NULL;
}

int wgf_webtransport_get_data_size(wgf_webtransport_t session)
{
    const session_t *found = session_of(session);
    return found != NULL && found->popped != NULL ? (int)found->popped->size : 0;
}
