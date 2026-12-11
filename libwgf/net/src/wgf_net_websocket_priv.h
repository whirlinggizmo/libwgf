#ifndef WGF_NET_WEBSOCKET_PRIV_H
#define WGF_NET_WEBSOCKET_PRIV_H

#include <stdbool.h>
#include <stddef.h>

/* A WebSocket as a platform makes it: the browser's (wgf_net_websocket_web.c), or natively two
 * threads (wgf_net_websocket_native.c), one reading and one writing, over WinHTTP's
 * (wgf_net_websocket_winhttp.c) or the protocol itself (wgf_net_websocket_stream.c). */

#define WGF_NET_PRIV_WS_MESSAGE_MAX (16 * 1024 * 1024)
#define WGF_NET_PRIV_WS_LOST 1006 /* not made, or lost: never sent */

typedef enum wgf_net_priv_ws_event_kind_t {
    WGF_NET_PRIV_WS_EVENT_NONE,
    WGF_NET_PRIV_WS_EVENT_OPEN,
    WGF_NET_PRIV_WS_EVENT_MESSAGE,
    WGF_NET_PRIV_WS_EVENT_CLOSED
} wgf_net_priv_ws_event_kind_t;

typedef struct wgf_net_priv_ws_event_t {
    wgf_net_priv_ws_event_kind_t kind;
    bool text;           /* a message's */
    unsigned char *data; /* a message's, or a close's reason: malloc'd, NUL-ended, the taker's to free */
    size_t size;
    int code; /* a close's */
} wgf_net_priv_ws_event_t;

typedef struct wgf_net_priv_ws_t wgf_net_priv_ws_t;

/* NULL when it can't be started. */
wgf_net_priv_ws_t *wgf_net_priv_ws_open(const char *url);
bool wgf_net_priv_ws_send(wgf_net_priv_ws_t *ws, bool text, const unsigned char *data, size_t size);
/* What has happened, oldest first; NONE for nothing more. */
wgf_net_priv_ws_event_t wgf_net_priv_ws_poll(wgf_net_priv_ws_t *ws);
/* Closed, and let go of. */
void wgf_net_priv_ws_release(wgf_net_priv_ws_t *ws);

/* A URL's parts: "wss://host:8443/path?query". `host` without an IPv6 address's brackets. False
 * for one that isn't a ws or wss URL. */
typedef struct wgf_net_priv_ws_url_t {
    bool secure;
    char host[256];
    int port;
    const char *path; /* in the URL: "" for none */
} wgf_net_priv_ws_url_t;
bool wgf_net_priv_ws_parse(const char *url, wgf_net_priv_ws_url_t *out);

#endif
