#include "wgf_net_webtransport_priv.h"

#include <stdlib.h>
#include <string.h>

#include "wgf_core_format_priv.h"
#include "wgf_core_thread_priv.h"
#include "wgf_core_time_priv.h"
#include "wgf_net_quic_priv.h"
#include "wtf.h"

/* WebTransport natively: libwtf (deps/libwtf) on MsQuic, which wgf_net_quic.c loads. libwtf's
 * callbacks come on MsQuic's threads; what they report is queued on its session under the
 * session's lock until the frame polls it. A session released is closed, and its client destroyed
 * once libwtf reports it disconnected, or 2 seconds on (wgf_net_priv_wt_tick); it is freed when
 * libwtf has let go of it too. Each session has a libwtf context of its own, as a context has one
 * client. */

#define RELEASE_SECONDS 2.0

typedef struct event_t {
    struct event_t *next;
    wgf_net_priv_wt_event_t event;
} event_t;

struct wgf_net_priv_wt_t {
    wgf_core_priv_mutex_t lock;
    event_t *first, *last;
    int refs; /* the owner's, and libwtf's until it reports the session disconnected */
    bool opened;
    wtf_client_t *client;   /* a client's */
    wtf_session_t *session; /* retained */
    wtf_stream_t *send;     /* retained: this end's messages */
    wtf_stream_t *receive;  /* the other end's messages */
    wgf_net_priv_wt_frames_t frames;
    wtf_context_t *context; /* its own: libwtf has one client to a context */
    bool disconnected;    /* libwtf has reported it */
    double released_at;   /* when the owner let go of it, waiting for its close to be sent */
    bool disconnecting;   /* its client's connection shutting down, since released_at */
    struct wgf_net_priv_wt_t *next_released;
};

/* Sessions released, whose clients are destroyed once libwtf reports them disconnected: destroying
 * a client at once closes its connection silently, and the server isn't told. */
static wgf_net_priv_wt_t *released;

/* A libwtf context for one client; NULL with why. */
static wtf_context_t *context_make(char *why, size_t why_size)
{
    wtf_context_config_t config;
    wtf_context_t *made = NULL;
    wtf_result_t result;
    if (wgf_net_priv_quic_why()[0] != '\0') {
        wgf_core_priv_format(why, why_size, "%s", wgf_net_priv_quic_why());
        return NULL;
    }
    memset(&config, 0, sizeof(config));
    config.log_level = WTF_LOG_LEVEL_NONE;
    config.execution_profile = WTF_EXECUTION_PROFILE_LOW_LATENCY;
    result = wtf_context_create(&config, &made);
    if (result != WTF_SUCCESS) {
        wgf_core_priv_format(why, why_size, "MsQuic couldn't be started (%s)", wtf_result_to_string(result));
        return NULL;
    }
    return made;
}

/* ---- a session's events ------------------------------------------------------------- */

static void push(wgf_net_priv_wt_t *wt, wgf_net_priv_wt_event_kind_t kind, unsigned char *data, size_t size, int code,
                 int max_datagram)
{
    event_t *event = (event_t *)calloc(1, sizeof(*event));
    if (event == NULL) {
        free(data);
        return;
    }
    event->event.kind = kind;
    event->event.data = data;
    event->event.size = size;
    event->event.code = code;
    event->event.max_datagram = max_datagram;
    wgf_core_priv_mutex_lock(&wt->lock);
    if (wt->last != NULL) wt->last->next = event;
    else wt->first = event;
    wt->last = event;
    wgf_core_priv_mutex_unlock(&wt->lock);
}

static unsigned char *copy(const void *data, size_t size)
{
    unsigned char *out = (unsigned char *)malloc(size + 1);
    if (out == NULL) return NULL;
    if (size > 0) memcpy(out, data, size);
    out[size] = '\0';
    return out;
}

static void session_free(wgf_net_priv_wt_t *wt)
{
    while (wt->first != NULL) {
        event_t *next = wt->first->next;
        free(wt->first->event.data);
        free(wt->first);
        wt->first = next;
    }
    wgf_net_priv_wt_frames_free(&wt->frames);
    wgf_core_priv_mutex_destroy(&wt->lock);
    free(wt);
}

static void unref(wgf_net_priv_wt_t *wt)
{
    int refs;
    wgf_core_priv_mutex_lock(&wt->lock);
    refs = --wt->refs;
    wgf_core_priv_mutex_unlock(&wt->lock);
    if (refs == 0) session_free(wt);
}

static void message_done(void *wt, unsigned char *data, size_t size)
{
    push((wgf_net_priv_wt_t *)wt, WGF_NET_PRIV_WT_EVENT_MESSAGE, data, size, 0, 0);
}

static void on_receive(const wtf_stream_event_t *event)
{
    wgf_net_priv_wt_t *wt = (wgf_net_priv_wt_t *)event->user_context;
    uint32_t i;
    if (wt == NULL || event->type != WTF_STREAM_EVENT_DATA_RECEIVED) return;
    for (i = 0; i < event->data_received.buffer_count; i++) {
        const wtf_buffer_t *buffer = &event->data_received.buffers[i];
        if (!wgf_net_priv_wt_frames_feed(&wt->frames, buffer->data, buffer->length, message_done, wt)) {
            wtf_session_close(wt->session, 0, "a message is larger than 16 MB");
            return;
        }
    }
}

static void on_send(const wtf_stream_event_t *event)
{
    (void)event; /* messages are sent as copies: nothing to let go of */
}

static void on_ignored(const wtf_stream_event_t *event)
{
    (void)event;
}

/* Opened, either end: this end's messages' stream started, and OPEN queued. */
static void opened(wgf_net_priv_wt_t *wt, wtf_session_t *session)
{
    wtf_stream_t *send = NULL;
    if (wtf_session_create_stream(session, WTF_STREAM_UNIDIRECTIONAL, on_send, wt, &send) != WTF_SUCCESS) {
        wtf_session_close(session, 0, "its messages' stream couldn't be opened");
        return;
    }
    wgf_core_priv_mutex_lock(&wt->lock);
    wt->send = send;
    wt->opened = true;
    wgf_core_priv_mutex_unlock(&wt->lock);
    push(wt, WGF_NET_PRIV_WT_EVENT_OPEN, NULL, 0, 0, (int)wtf_session_get_max_datagram_size(session));
}

static void on_session(const wtf_session_event_t *event)
{
    wgf_net_priv_wt_t *wt = (wgf_net_priv_wt_t *)event->user_context;
    if (wt == NULL) return;
    switch (event->type) {
        case WTF_SESSION_EVENT_CONNECTED:
            opened(wt, event->session);
            break;
        case WTF_SESSION_EVENT_DATAGRAM_RECEIVED: {
            unsigned char *data = copy(event->datagram_received.data, event->datagram_received.length);
            if (data != NULL) push(wt, WGF_NET_PRIV_WT_EVENT_DATAGRAM, data, event->datagram_received.length, 0, 0);
            break;
        }
        case WTF_SESSION_EVENT_STREAM_OPENED: {
            /* raised for this end's own streams too: the other end's has its initiator's bit in its id
               (RFC 9000, 2.1), a client's 0 and a server's 1 */
            wtf_stream_t *stream = event->stream_opened.stream;
            uint64_t id = 0;
            const bool theirs = wtf_stream_get_id(stream, &id) == WTF_SUCCESS && (int)(id & 1u) == (wt->client != NULL);
            bool adopt;
            if (!theirs) break;
            wgf_core_priv_mutex_lock(&wt->lock);
            adopt = event->stream_opened.stream_type == WTF_STREAM_UNIDIRECTIONAL && wt->receive == NULL;
            if (adopt) wt->receive = stream;
            wgf_core_priv_mutex_unlock(&wt->lock);
            wtf_stream_set_context(stream, adopt ? wt : NULL);
            wtf_stream_set_callback(stream, adopt ? on_receive : on_ignored);
            break;
        }
        case WTF_SESSION_EVENT_DISCONNECTED: {
            const char *reason = event->disconnected.reason != NULL ? event->disconnected.reason : "";
            bool was_open;
            wgf_core_priv_mutex_lock(&wt->lock);
            was_open = wt->opened;
            wt->disconnected = true;
            wgf_core_priv_mutex_unlock(&wt->lock);
            if (!was_open && reason[0] == '\0') reason = "the server couldn't be reached";
            push(wt, WGF_NET_PRIV_WT_EVENT_CLOSED, copy(reason, strlen(reason)), 0,
                 was_open ? (int)event->disconnected.error_code : WGF_NET_PRIV_WT_LOST, 0);
            unref(wt); /* libwtf's */
            break;
        }
        default:
            break;
    }
}

static wgf_net_priv_wt_t *session_new(void)
{
    wgf_net_priv_wt_t *wt = (wgf_net_priv_wt_t *)calloc(1, sizeof(*wt));
    if (wt == NULL) return NULL;
    wgf_core_priv_mutex_init(&wt->lock);
    wt->refs = 2;
    return wt;
}

/* Closed at once: CLOSED queued, and libwtf's reference dropped, as it won't report. */
static wgf_net_priv_wt_t *failed(wgf_net_priv_wt_t *wt, const char *why)
{
    wt->disconnected = true;
    push(wt, WGF_NET_PRIV_WT_EVENT_CLOSED, copy(why, strlen(why)), 0, WGF_NET_PRIV_WT_LOST, 0);
    unref(wt);
    return wt;
}

/* ---- a client's session ------------------------------------------------------------- */

wgf_net_priv_wt_t *wgf_net_priv_wt_open(const char *url, const uint8_t *hash)
{
    wgf_net_priv_wt_t *wt = session_new();
    wtf_client_config_t config;
    wtf_result_t result;
    char why[256];
    if (wt == NULL) return NULL;
    wt->context = context_make(why, sizeof(why));
    if (wt->context == NULL) return failed(wt, why);
    memset(&config, 0, sizeof(config));
    config.url = url;
    config.origin = "https://libwgf.invalid"; /* draft-02 servers require an origin; a native client has none */
    config.draft = WTF_WEBTRANSPORT_DRAFT_AUTO; /* draft-07 with a server of libwgf's: datagrams are agreed on in the
                                                   settings, before a session. Draft-15 requires MsQuic patched */
    config.require_unreliable = true;
    config.pinned_server_certificate_sha256 = hash;
    config.idle_timeout_ms = 30000;
    config.handshake_timeout_ms = WGF_NET_PRIV_WT_TIMEOUT_MS;
    config.session_callback = on_session;
    config.user_context = wt;
    result = wtf_client_create(wt->context, &config, &wt->client);
    if (result != WTF_SUCCESS) {
        wt->client = NULL;
        wgf_core_priv_format(why, sizeof(why), "it couldn't be made (%s)", wtf_result_to_string(result));
        return failed(wt, why);
    }
    result = wtf_client_open(wt->client, &wt->session);
    if (result != WTF_SUCCESS) {
        wt->session = NULL;
        wgf_core_priv_format(why, sizeof(why), "it couldn't be opened (%s)", wtf_result_to_string(result));
        return failed(wt, why);
    }
    return wt;
}

bool wgf_net_priv_wt_send_datagram(wgf_net_priv_wt_t *wt, const unsigned char *data, size_t size)
{
    return wt->session != NULL && wtf_session_send_datagram_copy(wt->session, data, size) == WTF_SUCCESS;
}

bool wgf_net_priv_wt_send_message(wgf_net_priv_wt_t *wt, const unsigned char *data, size_t size)
{
    unsigned char header[8], *framed;
    const size_t header_size = wgf_net_priv_wt_varint((uint64_t)size, header);
    wtf_stream_t *send;
    bool sent;
    wgf_core_priv_mutex_lock(&wt->lock);
    send = wt->send;
    wgf_core_priv_mutex_unlock(&wt->lock);
    if (send == NULL) return false;
    framed = (unsigned char *)malloc(header_size + size);
    if (framed == NULL) return false;
    memcpy(framed, header, header_size);
    if (size > 0) memcpy(framed + header_size, data, size);
    sent = wtf_stream_send_copy(send, framed, header_size + size, false) == WTF_SUCCESS;
    free(framed);
    return sent;
}

wgf_net_priv_wt_event_t wgf_net_priv_wt_poll(wgf_net_priv_wt_t *wt)
{
    wgf_net_priv_wt_event_t none = {WGF_NET_PRIV_WT_EVENT_NONE, NULL, 0, 0, 0}, out;
    event_t *event;
    wgf_core_priv_mutex_lock(&wt->lock);
    event = wt->first;
    if (event != NULL) {
        wt->first = event->next;
        if (wt->first == NULL) wt->last = NULL;
    }
    wgf_core_priv_mutex_unlock(&wt->lock);
    if (event == NULL) return none;
    out = event->event;
    free(event);
    return out;
}

double wgf_net_priv_wt_stat(wgf_net_priv_wt_t *wt, int stat)
{
    static const char *const keys[] = {"quic.smoothed_rtt_us", "quic.min_rtt_us", "quic.rtt_variance_us",
                                       "quic.packets_sent",    "quic.packets_lost", "quic.bytes_sent",
                                       "quic.bytes_received"};
    uint64_t value = 0;
    if (wt->session == NULL || stat < 0 || stat > 6) return WGF_NET_STAT_NONE;
    if (wtf_session_get_stat(wt->session, keys[stat], &value) != WTF_SUCCESS) return WGF_NET_STAT_NONE;
    return stat <= 2 ? (double)value / 1000.0 : (double)value; /* µs to milliseconds */
}

void wgf_net_priv_wt_release(wgf_net_priv_wt_t *wt)
{
    wtf_stream_t *send;
    wgf_core_priv_mutex_lock(&wt->lock);
    send = wt->send;
    wt->send = NULL;
    wgf_core_priv_mutex_unlock(&wt->lock);
    if (send != NULL) {
        wtf_stream_close(send);
        wtf_stream_unref(send);
    }
    if (wt->session != NULL) wtf_session_close(wt->session, 0, "");
    wt->released_at = wgf_core_priv_time_monotonic();
    wt->next_released = released;
    released = wt;
}

/* A session released, let go of: its client destroyed, and the owner's reference dropped. */
static void finish(wgf_net_priv_wt_t *wt)
{
    if (wt->client != NULL) wtf_client_destroy(wt->client);
    if (wt->session != NULL) wtf_session_unref(wt->session);
    if (wt->context != NULL) wtf_context_destroy(wt->context);
    unref(wt);
}

/* Whether a session released may be let go of: its session closed (or 2 seconds on), then its
 * client's connection shut down (or 2 seconds more). */
static bool settled(wgf_net_priv_wt_t *wt, double now, bool all)
{
    bool disconnected;
    wgf_core_priv_mutex_lock(&wt->lock);
    disconnected = wt->disconnected;
    wgf_core_priv_mutex_unlock(&wt->lock);
    if (all || wt->client == NULL) return true;
    if (!wt->disconnecting) {
        if (!disconnected && now - wt->released_at < RELEASE_SECONDS) return false;
        wtf_client_disconnect(wt->client, 0, "");
        wt->disconnecting = true;
        wt->released_at = now;
        return false;
    }
    {
        const wtf_client_state_t state = wtf_client_get_state(wt->client);
        return state == WTF_CLIENT_DISCONNECTED || state == WTF_CLIENT_CLOSED ||
               now - wt->released_at >= RELEASE_SECONDS;
    }
}

void wgf_net_priv_wt_tick(bool all)
{
    wgf_net_priv_wt_t **at = &released;
    const double now = wgf_core_priv_time_monotonic();
    while (*at != NULL) {
        wgf_net_priv_wt_t *wt = *at;
        if (!settled(wt, now, all)) {
            at = &wt->next_released;
            continue;
        }
        *at = wt->next_released;
        finish(wt);
    }
}
