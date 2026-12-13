#ifndef WGF_WEBSOCKET_H
#define WGF_WEBSOCKET_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_handle.h"

#ifdef __cplusplus
extern "C" {
#endif

/* WebSockets: a connection to a server that stays open, for messages each way as a game runs.
 *
 *     socket = wgf_websocket_create("wss://example.com/play");
 *     ...each frame:
 *     if (wgf_websocket_get_status(socket) == WGF_WEBSOCKET_STATUS_OPEN) ...it may send
 *     while (wgf_websocket_pop_message(socket)) read(wgf_websocket_get_text(socket));
 *
 * - A status changes, and messages arrive, at the start of a frame, never inside a call.
 * - Messages arrive whole, in the order sent.
 * - A page on https can't open a ws URL: it requires wss, which is encrypted.
 * - Natively it is made on Windows, Linux, and Android. On macOS each is CLOSED at once. A wss
 *   server's certificate is always verified. */

/* A WebSocket is an object: a handle of kind "net.websocket". */
typedef wgf_handle_t wgf_websocket_t;

typedef enum wgf_websocket_status_t {
    WGF_WEBSOCKET_STATUS_NONE = 0,       /* not a WebSocket */
    WGF_WEBSOCKET_STATUS_CONNECTING = 1,
    WGF_WEBSOCKET_STATUS_OPEN = 2,       /* it sends and receives */
    WGF_WEBSOCKET_STATUS_CLOSED = 3      /* it couldn't connect, or has ended: get_close_code reports how */
} wgf_websocket_status_t;

/* Creates a WebSocket, CONNECTING to `url`.
 *
 * Natively, a host that isn't reached within 15 seconds, or doesn't answer the opening within 15
 * more, is given up: the WebSocket is CLOSED with 1006. On the web the browser gives up when it does.
 *
 * Returns 0 (logged) if `url` isn't a ws or wss URL, if it has a fragment ("#"), or if there
 * isn't room for another WebSocket. */
WGF_API wgf_websocket_t wgf_websocket_create(const char *url);
/* Closes the WebSocket and destroys it. What was sent before is still sent. Returns false for a
 * handle that isn't one. */
WGF_API bool wgf_websocket_destroy(wgf_websocket_t websocket);

/* Returns the WebSocket's status as of this frame's start: NONE for a handle that isn't one. */
WGF_API wgf_websocket_status_t wgf_websocket_get_status(wgf_websocket_t websocket);
/* Returns why a CLOSED one closed: the code its server gave, such as 1000 (done) or 1001 (going
 * away). 1006 is a connection that couldn't be made, or was lost. Returns 0 until it is CLOSED. */
WGF_API int wgf_websocket_get_close_code(wgf_websocket_t websocket);
/* Returns the reason with that code: the server's, or the system's for 1006. It may be "", and
 * always is for 1006 on the web, where the browser writes the reason to its console. */
WGF_API const char *wgf_websocket_get_close_reason(wgf_websocket_t websocket);

/* Sends a message: text, or bytes. It is copied before the call returns.
 *
 * Returns false if the WebSocket isn't OPEN, if `text` is NULL, or if `data` is NULL with a size. */
WGF_API bool wgf_websocket_send_text(wgf_websocket_t websocket, const char *text);
WGF_API bool wgf_websocket_send_data(wgf_websocket_t websocket, const unsigned char *data, int size);

/* Returns how many messages wait to be popped. Messages wait past the WebSocket's close. */
WGF_API int wgf_websocket_get_message_count(wgf_websocket_t websocket);
/* Pops the next message, which get_text, get_data, and is_text then read,
 * until the next pop or the WebSocket's destroy.
 *
 * Returns false when there isn't one: the getters then read none. */
WGF_API bool wgf_websocket_pop_message(wgf_websocket_t websocket);
/* Returns whether the message popped was sent as text. */
WGF_API bool wgf_websocket_is_text(wgf_websocket_t websocket);
/* Returns the message popped, as text: any message's bytes end in a NUL. Returns "" for none. */
WGF_API const char *wgf_websocket_get_text(wgf_websocket_t websocket);
/* Returns the message popped, as bytes, and its size. Returns NULL and 0 for none. A message past
 * 16 MB closes the WebSocket. */
WGF_API const unsigned char *wgf_websocket_get_data(wgf_websocket_t websocket);
WGF_API int wgf_websocket_get_data_size(wgf_websocket_t websocket);

#ifdef __cplusplus
}
#endif

#endif
