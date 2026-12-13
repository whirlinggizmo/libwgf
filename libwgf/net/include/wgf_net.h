#ifndef WGF_NET_H
#define WGF_NET_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_handle.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A network listener: the server's side of the transport. It accepts WebSocket or WebTransport
 * sessions, and carries their messages and datagrams; what is done with them is the server's. Its
 * other end is a client's wgf_websocket or wgf_webtransport. A server offering both creates one
 * listener of each kind, and polls each; their sessions and events are alike.
 *
 *     listener = wgf_net_listener_create_webtransport(4433, "cert.pem", "key.pem");
 *     ...each tick:
 *     wgf_net_listener_update(listener);
 *     while (wgf_net_listener_pop_event(listener)) {
 *         session = wgf_net_listener_get_event_session(listener);
 *         switch (wgf_net_listener_get_event_type(listener)) {
 *         case WGF_NET_EVENT_REQUEST: ...check its path's token: accept_session or reject_session
 *         case WGF_NET_EVENT_MESSAGE: ...read get_data
 *         ...
 *         }
 *     }
 *     wgf_net_listener_send_message(listener, session, data, size, false);
 *
 * - It is polled: what happens on its sessions is gathered by update, never delivered by a call
 *   into the program. A server in another language (through its FFI: Node, Bun, Haxe) calls update
 *   and pops the events on its own thread, each tick; nothing calls back into it.
 * - A session is first a REQUEST, which the server accepts or rejects (by its path, its query's
 *   token, its origin), then OPEN, then CLOSED, however it ends: every session's CLOSED is popped.
 * - A WebSocket listener is on a TCP port: wss:// (TLS 1.2 and 1.3) with a certificate (PEM files),
 *   ws:// without. A WebTransport listener is on a UDP port, and requires a certificate, and MsQuic,
 *   loaded as wgf_webtransport loads it. The same number serves one of each.
 * - A session's messages are framed as wgf_webtransport.h states, so a client of libwgf's, or any
 *   that frames them so, exchanges them; a WebSocket's are its own frames, text or bytes. Its
 *   WebSockets are pinged every 2 seconds, their round trip measured, and one that doesn't answer
 *   for 10 is CLOSED, lost.
 * - Native systems alone (Linux, Windows): on the web and Android, create returns 0, logged with
 *   why. Every call is made from one thread.
 *
 * The network layer is in libwgf, and in a library of its own, for a program that doesn't run
 * libwgf's frame, a server's or a client's (beside libwgf.a in the staged tree): shared, libwgf-net.so
 * or wgf-net.dll, which another language loads through its FFI; and static, libwgf-net.a
 * (wgf-net-static.lib with MSVC), which a C program links. It has the listener, and net's clients
 * (wgf_http, wgf_websocket, wgf_webtransport), which wgf_net_update advances there. */

/* The port a create picks: a free one, which get_port then reads. */
#define WGF_NET_PORT_ANY 0
/* The close code of a session lost (its connection failed, or its client stopped answering), not
 * closed by either end. */
#define WGF_NET_CLOSE_LOST (-1)
/* A statistic a session's kind doesn't have. */
#define WGF_NET_STAT_NONE (-1.0)

/* Advances net's clients (wgf_http's tasks, wgf_websocket's sockets, wgf_webtransport's sessions)
 * as libwgf's frame does at its start, in a program that doesn't run the frame: one through the
 * network library's FFI, or a C program on libwgf-net.a. Called each tick, from the thread that
 * makes the clients' calls; what has happened on them since is read after it. A listener is
 * advanced by its own update.
 *
 * Returns false, advancing nothing, in a program running libwgf's app, whose frame advances them. */
WGF_API bool wgf_net_update(void);

/* A listener and a session are objects: handles of kind "net.listener" and "net.session". */
typedef wgf_handle_t wgf_net_listener_t;
typedef wgf_handle_t wgf_net_session_t;

typedef enum wgf_net_event_type_t {
    WGF_NET_EVENT_NONE = 0,     /* none popped */
    WGF_NET_EVENT_REQUEST = 1,  /* a client asks for a session: its path, origin, and address are
                                   read; accept_session or reject_session answers it */
    WGF_NET_EVENT_OPEN = 2,     /* a session accepted is open */
    WGF_NET_EVENT_MESSAGE = 3,  /* a message arrived: get_data reads it */
    WGF_NET_EVENT_DATAGRAM = 4, /* a datagram arrived (WebTransport's alone): get_data reads it */
    WGF_NET_EVENT_CLOSED = 5    /* a session ended, however it did: get_event_close_code and _reason
                                   say how. Its getters still read it; it is destroyed at the next pop */
} wgf_net_event_type_t;

typedef enum wgf_net_session_kind_t {
    WGF_NET_SESSION_NONE = 0, /* not a session */
    WGF_NET_SESSION_WEBSOCKET = 1,
    WGF_NET_SESSION_WEBTRANSPORT = 2
} wgf_net_session_kind_t;

typedef enum wgf_net_stat_t {
    WGF_NET_STAT_RTT = 0,          /* the round trip, smoothed, in milliseconds */
    WGF_NET_STAT_RTT_MIN = 1,      /* the least round trip seen, in milliseconds */
    WGF_NET_STAT_RTT_VARIANCE = 2, /* how much the round trip varies, in milliseconds */
    WGF_NET_STAT_PACKETS_SENT = 3, /* WebTransport's alone: TCP doesn't count them */
    WGF_NET_STAT_PACKETS_LOST = 4, /* WebTransport's alone: TCP hides its losses */
    WGF_NET_STAT_BYTES_SENT = 5,
    WGF_NET_STAT_BYTES_RECEIVED = 6
} wgf_net_stat_t;

/* Creates a WebSocket listener on a TCP port, on every address (WGF_NET_PORT_ANY for a free one).
 * The certificate and its key are PEM files (the key unencrypted), for wss://; NULL for both serves
 * ws://.
 *
 * Returns 0, logged with why, if the port can't be listened on, if a file can't be read, if one of
 * the two is given without the other, or on a system without a listener (the web, Android). */
WGF_API wgf_net_listener_t wgf_net_listener_create_websocket(int port, const char *certificate_path,
                                                             const char *key_path);
/* Creates a WebTransport listener on a UDP port, on every address (WGF_NET_PORT_ANY for a free one),
 * with a certificate and its key, PEM files, which WebTransport requires. On Windows it reads them
 * with MsQuic's OpenSSL build (msquic.dll from Microsoft.Native.Quic.MsQuic.OpenSSL, as wgf-echo
 * runs with): the Schannel build an application ships doesn't read a PEM file.
 *
 * Returns 0, logged with why, if the port can't be listened on, if either file is NULL or can't be
 * read, without MsQuic, or on a system without a listener (the web, Android). */
WGF_API wgf_net_listener_t wgf_net_listener_create_webtransport(int port, const char *certificate_path,
                                                                const char *key_path);
/* Closes every session and the listener, and destroys them. Returns false for a handle that isn't
 * one. */
WGF_API bool wgf_net_listener_destroy(wgf_net_listener_t listener);
/* Returns the port it listens on. Returns 0 for a handle that isn't one. */
WGF_API int wgf_net_listener_get_port(wgf_net_listener_t listener);
/* Returns the kind of session it accepts: NONE for a handle that isn't one. */
WGF_API wgf_net_session_kind_t wgf_net_listener_get_kind(wgf_net_listener_t listener);

/* Gathers what happened on its sessions since the last update into its events, in the order it
 * happened. Returns false for a handle that isn't one. */
WGF_API bool wgf_net_listener_update(wgf_net_listener_t listener);
/* Pops the next event, which the event getters then read, until the next pop.
 *
 * Returns false when there isn't one: the getters then read none. */
WGF_API bool wgf_net_listener_pop_event(wgf_net_listener_t listener);
/* Returns the event popped: its type, and its session. NONE and 0 for none. */
WGF_API wgf_net_event_type_t wgf_net_listener_get_event_type(wgf_net_listener_t listener);
WGF_API wgf_net_session_t wgf_net_listener_get_event_session(wgf_net_listener_t listener);
/* Returns a MESSAGE's or DATAGRAM's bytes, and their size. They end in a NUL, so a text message
 * reads as text. Returns NULL and 0 for another event. */
WGF_API const unsigned char *wgf_net_listener_get_data(wgf_net_listener_t listener);
WGF_API int wgf_net_listener_get_data_size(wgf_net_listener_t listener);
/* Returns whether a MESSAGE is text: a WebSocket's text frame. False for bytes, and for
 * WebTransport's, which are bytes. */
WGF_API bool wgf_net_listener_is_event_text(wgf_net_listener_t listener);
/* Returns how a CLOSED session ended: the code the client or the server closed it with (0 unless it
 * gave one; WGF_NET_CLOSE_LOST for a session lost), and its reason, which may be "". 0 and "" for
 * another event. */
WGF_API int wgf_net_listener_get_event_close_code(wgf_net_listener_t listener);
WGF_API const char *wgf_net_listener_get_event_close_reason(wgf_net_listener_t listener);

/* Accepts a REQUEST: its OPEN follows. Returns false for a handle that isn't a session awaiting an
 * answer. */
WGF_API bool wgf_net_listener_accept_session(wgf_net_listener_t listener, wgf_net_session_t session);
/* Rejects a REQUEST with an HTTP status (401 not signed in, 403 refused, 503 full; 400 to 599),
 * which its client reads as its session failing; its CLOSED follows. A request not answered within
 * 5 seconds is rejected with 503.
 *
 * Returns false for a handle that isn't a session awaiting an answer, or a status outside those. */
WGF_API bool wgf_net_listener_reject_session(wgf_net_listener_t listener, wgf_net_session_t session, int status);

/* Returns a session's kind: NONE for a handle that isn't one. */
WGF_API wgf_net_session_kind_t wgf_net_listener_get_session_kind(wgf_net_listener_t listener,
                                                                 wgf_net_session_t session);
/* Returns what a session's client asked for: its path with its query ("/play?token=abc"), which a
 * server routes and admits it by, as a browser can't send a header of its own; its origin, the site
 * a browser's page is from ("https://example.com"; a client that isn't a browser's sends one of its
 * own or none: libwgf's WebTransport client "https://libwgf.invalid", its WebSocket client none,
 * ""); and its address ("192.168.1.20:51234"). "" for a handle that isn't a session. */
WGF_API const char *wgf_net_listener_get_session_path(wgf_net_listener_t listener, wgf_net_session_t session);
WGF_API const char *wgf_net_listener_get_session_origin(wgf_net_listener_t listener, wgf_net_session_t session);
WGF_API const char *wgf_net_listener_get_session_address(wgf_net_listener_t listener, wgf_net_session_t session);
/* Returns a session's statistic, as of the call: WGF_NET_STAT_NONE where its kind doesn't have it,
 * and for a handle that isn't an open session. A WebSocket's round trip is its pings'. */
WGF_API double wgf_net_listener_get_session_stat(wgf_net_listener_t listener, wgf_net_session_t session,
                                                 wgf_net_stat_t stat);

/* Sends a session a message: reliable, and in order with the others. Text goes as a WebSocket's
 * text frame where `text` (WebTransport sends bytes either way). It is copied before the call
 * returns.
 *
 * Returns false for a handle that isn't an open session, if `data` is NULL with a size, or if
 * `size` is past 16 MB. */
WGF_API bool wgf_net_listener_send_message(wgf_net_listener_t listener, wgf_net_session_t session,
                                           const unsigned char *data, int size, bool text);
/* Sends a session a datagram, which may be lost. It is copied before the call returns.
 *
 * Returns false for a handle that isn't an open WebTransport session, if `data` is NULL with a
 * size, or if `size` is past get_max_datagram_size. */
WGF_API bool wgf_net_listener_send_datagram(wgf_net_listener_t listener, wgf_net_session_t session,
                                            const unsigned char *data, int size);
/* Returns the largest datagram a session sends, in bytes (usually about 1,200): 0 for one that
 * isn't an open WebTransport session. */
WGF_API int wgf_net_listener_get_max_datagram_size(wgf_net_listener_t listener, wgf_net_session_t session);
/* Closes a session with a code and a reason (NULL for ""): a WebSocket's code is 1000 or 3000 to
 * 4999, WebTransport's any number from 0. Its CLOSED event follows.
 *
 * Returns false for a handle that isn't an open session, or a WebSocket code outside those. */
WGF_API bool wgf_net_listener_close_session(wgf_net_listener_t listener, wgf_net_session_t session, int code,
                                            const char *reason);

#ifdef __cplusplus
}
#endif

#endif
