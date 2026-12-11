#include "wgf_websocket.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_core_handle_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_log.h"
#include "wgf_net_websocket_priv.h"

/* WebSockets (wgf_websocket.h): objects of a pool of their own ("net.websocket"), each a
 * connection the platform makes (wgf_net_websocket_priv.h). A part, installed by the first: at
 * each frame's start what has happened on each is read, its messages queued here. */

#define SOCKETS_MAX 256

typedef struct message_t {
    struct message_t *next;
    unsigned char *data;
    size_t size;
    bool text;
} message_t;

typedef struct socket_t {
    wgf_websocket_status_t status;
    wgf_net_priv_ws_t *ws; /* NULL once CLOSED */
    message_t *first, *last; /* waiting to be popped */
    int count;
    message_t *popped;
    int close_code;
    char *close_reason; /* malloc'd; NULL for none */
} socket_t;

static struct {
    bool ready;
    wgf_core_priv_handle_pool_t pool;
    socket_t *sockets;
} wk;

static socket_t *socket_of_at(wgf_websocket_t websocket, const char *caller)
{
    uint16_t index;
    if (!wk.ready || !wgf_core_priv_handle_pool_resolve_at(&wk.pool, websocket, &index, caller)) return NULL;
    return &wk.sockets[index];
}
#define socket_of(websocket) socket_of_at((websocket), WGF_CORE_PRIV_CALLER)

static void message_free(message_t *message)
{
    if (message == NULL) return;
    free(message->data);
    free(message);
}

static void socket_clear(socket_t *socket_ptr)
{
    if (socket_ptr->ws != NULL) wgf_net_priv_ws_release(socket_ptr->ws);
    while (socket_ptr->first != NULL) {
        message_t *next = socket_ptr->first->next;
        message_free(socket_ptr->first);
        socket_ptr->first = next;
    }
    message_free(socket_ptr->popped);
    free(socket_ptr->close_reason);
    memset(socket_ptr, 0, sizeof(*socket_ptr));
}

static void happened(socket_t *socket_ptr, wgf_net_priv_ws_event_t *event)
{
    if (event->kind == WGF_NET_PRIV_WS_EVENT_OPEN) {
        socket_ptr->status = WGF_WEBSOCKET_STATUS_OPEN;
    } else if (event->kind == WGF_NET_PRIV_WS_EVENT_CLOSED) {
        socket_ptr->status = WGF_WEBSOCKET_STATUS_CLOSED;
        socket_ptr->close_code = event->code;
        socket_ptr->close_reason = (char *)event->data;
    } else {
        message_t *message = (message_t *)calloc(1, sizeof(*message));
        if (message == NULL) {
            free(event->data);
            return;
        }
        message->data = event->data;
        message->size = event->size;
        message->text = event->text;
        if (socket_ptr->last != NULL) socket_ptr->last->next = message;
        else socket_ptr->first = message;
        socket_ptr->last = message;
        socket_ptr->count++;
    }
}

static void update(float dt)
{
    int i;
    (void)dt;
    for (i = 1; i < wk.pool.capacity; i++) {
        socket_t *socket_ptr = &wk.sockets[i];
        if (!wk.pool.occupied[i]) continue;
        while (socket_ptr->ws != NULL) {
            wgf_net_priv_ws_event_t event = wgf_net_priv_ws_poll(socket_ptr->ws);
            if (event.kind == WGF_NET_PRIV_WS_EVENT_NONE) break;
            happened(socket_ptr, &event);
            if (event.kind == WGF_NET_PRIV_WS_EVENT_CLOSED) {
                wgf_net_priv_ws_release(socket_ptr->ws);
                socket_ptr->ws = NULL;
            }
        }
    }
}

static void stop(void)
{
    int i;
    for (i = 1; i < wk.pool.capacity; i++) {
        if (wk.pool.occupied[i]) socket_clear(&wk.sockets[i]);
    }
    wgf_core_priv_handle_pool_destroy(&wk.pool);
    memset(&wk, 0, sizeof(wk));
}

static wgf_core_priv_part_t part = {.name = "websockets",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_ASSET,
                                    .order = WGF_CORE_PRIV_PART_WEBSOCKETS,
                                    .update = update,
                                    .stop = stop};

static bool ready(void)
{
    if (!wk.ready) {
        wk.ready = wgf_core_priv_handle_pool_init(&wk.pool, WGF_CORE_PRIV_HANDLE_KIND_WEBSOCKET, (void **)&wk.sockets,
                                                  sizeof(socket_t), 4, SOCKETS_MAX + 1);
    }
    if (wk.ready) wgf_core_priv_part_install(&part);
    return wk.ready;
}

/* ---- the calls --------------------------------------------------------------------------- */

/* What follows `with` (in small letters) at `text`'s start, whatever its capitals; NULL if it doesn't
 * start so. */
static const char *after(const char *text, const char *with)
{
    for (; *with != '\0'; text++, with++) {
        const char c = *text >= 'A' && *text <= 'Z' ? (char)(*text - 'A' + 'a') : *text;
        if (c != *with) return NULL;
    }
    return text;
}

bool wgf_net_priv_ws_parse(const char *url, wgf_net_priv_ws_url_t *out)
{
    const char *at, *end, *port = NULL;
    size_t size;
    memset(out, 0, sizeof(*out));
    if (url == NULL) return false;
    at = after(url, "wss://");
    out->secure = at != NULL;
    if (at == NULL) at = after(url, "ws://");
    if (at == NULL) return false;
    for (end = at; *end != '\0'; end++) { /* a space or a control character would end a request's line */
        if ((unsigned char)*end <= ' ' || *end == 0x7F || *end == '#') return false;
    }
    end = at + strcspn(at, "/?");
    out->path = end;
    if (memchr(at, '@', (size_t)(end - at)) != NULL) return false; /* a name and a password: browsers refuse them */
    if (*at == '[') { /* an IPv6 address */
        const char *close = (const char *)memchr(at, ']', (size_t)(end - at));
        if (close == NULL) return false;
        size = (size_t)(close - at - 1);
        at++;
        if (close + 1 < end) {
            if (close[1] != ':') return false;
            port = close + 2;
        }
    } else {
        const char *colon = (const char *)memchr(at, ':', (size_t)(end - at));
        size = (size_t)((colon != NULL ? colon : end) - at);
        if (colon != NULL) port = colon + 1;
    }
    if (size == 0 || size >= sizeof(out->host)) return false;
    memcpy(out->host, at, size);
    out->port = out->secure ? 443 : 80;
    if (port != NULL && port < end) {
        out->port = 0;
        for (; port < end; port++) {
            if (*port < '0' || *port > '9' || out->port > 65535) return false;
            out->port = out->port * 10 + (*port - '0');
        }
        if (out->port < 1 || out->port > 65535) return false;
    }
    return true;
}

wgf_websocket_t wgf_websocket_create(const char *url)
{
    wgf_net_priv_ws_url_t parts;
    wgf_websocket_t websocket;
    uint16_t index;
    if (!wgf_net_priv_ws_parse(url, &parts)) {
        wgf_log_error("wgf_websocket_create: %s: not a ws or wss URL", url != NULL ? url : "(NULL)");
        return 0;
    }
    if (!ready()) return 0;
    websocket = wgf_core_priv_handle_pool_alloc(&wk.pool);
    if (!wgf_core_priv_handle_pool_resolve(&wk.pool, websocket, &index)) {
        wgf_log_error("wgf_websocket_create: %s: no room for another WebSocket", url);
        return 0;
    }
    memset(&wk.sockets[index], 0, sizeof(wk.sockets[index]));
    wk.sockets[index].status = WGF_WEBSOCKET_STATUS_CONNECTING;
    wk.sockets[index].ws = wgf_net_priv_ws_open(url);
    if (wk.sockets[index].ws == NULL) {
        wgf_log_error("wgf_websocket_create: %s: it couldn't be started", url);
        wgf_core_priv_handle_pool_free(&wk.pool, websocket);
        return 0;
    }
    return websocket;
}

bool wgf_websocket_destroy(wgf_websocket_t websocket)
{
    socket_t *socket_ptr = socket_of(websocket);
    if (socket_ptr == NULL) return false;
    socket_clear(socket_ptr);
    return wgf_core_priv_handle_pool_free(&wk.pool, websocket);
}

wgf_websocket_status_t wgf_websocket_get_status(wgf_websocket_t websocket)
{
    const socket_t *socket_ptr = socket_of(websocket);
    return socket_ptr != NULL ? socket_ptr->status : WGF_WEBSOCKET_STATUS_NONE;
}

int wgf_websocket_get_close_code(wgf_websocket_t websocket)
{
    const socket_t *socket_ptr = socket_of(websocket);
    return socket_ptr != NULL ? socket_ptr->close_code : 0;
}

const char *wgf_websocket_get_close_reason(wgf_websocket_t websocket)
{
    const socket_t *socket_ptr = socket_of(websocket);
    return socket_ptr != NULL && socket_ptr->close_reason != NULL ? socket_ptr->close_reason : "";
}

static bool send_on(socket_t *socket_ptr, bool text, const unsigned char *data, size_t size)
{
    if (socket_ptr == NULL || socket_ptr->status != WGF_WEBSOCKET_STATUS_OPEN) return false;
    return wgf_net_priv_ws_send(socket_ptr->ws, text, data, size);
}

bool wgf_websocket_send_text(wgf_websocket_t websocket, const char *text)
{
    if (text == NULL) return false;
    return send_on(socket_of(websocket), true, (const unsigned char *)text, strlen(text));
}

bool wgf_websocket_send_data(wgf_websocket_t websocket, const unsigned char *data, int size)
{
    if (size < 0 || (data == NULL && size > 0)) return false;
    return send_on(socket_of(websocket), false, data, (size_t)size);
}

int wgf_websocket_get_message_count(wgf_websocket_t websocket)
{
    const socket_t *socket_ptr = socket_of(websocket);
    return socket_ptr != NULL ? socket_ptr->count : 0;
}

bool wgf_websocket_pop_message(wgf_websocket_t websocket)
{
    socket_t *socket_ptr = socket_of(websocket);
    if (socket_ptr == NULL) return false;
    message_free(socket_ptr->popped);
    socket_ptr->popped = socket_ptr->first;
    if (socket_ptr->first == NULL) return false;
    socket_ptr->first = socket_ptr->first->next;
    if (socket_ptr->first == NULL) socket_ptr->last = NULL;
    socket_ptr->count--;
    return true;
}

bool wgf_websocket_is_text(wgf_websocket_t websocket)
{
    const socket_t *socket_ptr = socket_of(websocket);
    return socket_ptr != NULL && socket_ptr->popped != NULL && socket_ptr->popped->text;
}

const char *wgf_websocket_get_text(wgf_websocket_t websocket)
{
    const socket_t *socket_ptr = socket_of(websocket);
    return socket_ptr != NULL && socket_ptr->popped != NULL ? (const char *)socket_ptr->popped->data : "";
}

const unsigned char *wgf_websocket_get_data(wgf_websocket_t websocket)
{
    const socket_t *socket_ptr = socket_of(websocket);
    return socket_ptr != NULL && socket_ptr->popped != NULL ? socket_ptr->popped->data : NULL;
}

int wgf_websocket_get_data_size(wgf_websocket_t websocket)
{
    const socket_t *socket_ptr = socket_of(websocket);
    return socket_ptr != NULL && socket_ptr->popped != NULL ? (int)socket_ptr->popped->size : 0;
}
