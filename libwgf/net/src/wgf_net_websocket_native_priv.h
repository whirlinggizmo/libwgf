#ifndef WGF_NET_WEBSOCKET_NATIVE_PRIV_H
#define WGF_NET_WEBSOCKET_NATIVE_PRIV_H

#include "wgf_core_thread_priv.h"
#include "wgf_net_websocket_priv.h"

/* What a native WebSocket's two threads share with the main one (wgf_net_websocket_native.c). */

typedef enum wgf_net_priv_ws_opcode_t { /* the protocol's own numbers */
    WGF_NET_PRIV_WS_TEXT = 1,
    WGF_NET_PRIV_WS_BINARY = 2,
    WGF_NET_PRIV_WS_CLOSE = 8,
    WGF_NET_PRIV_WS_PING = 9,
    WGF_NET_PRIV_WS_PONG = 10
} wgf_net_priv_ws_opcode_t;

/* The reading thread's: connects to `url`, pushes an OPEN, starts the writer, pushes each message,
 * ends the writer, and returns with the close pushed. A system's own. */
void wgf_net_priv_ws_run(wgf_net_priv_ws_t *ws, const char *url);

/* How long the opening's answer is waited for, in ms (15000; a test's shorter). */
extern int wgf_net_priv_ws_open_ms;

/* For it. A message or a close pushed for the main thread: `data` malloc'd, NUL-ended, given. */
void wgf_net_priv_ws_push_open(wgf_net_priv_ws_t *ws);
void wgf_net_priv_ws_push_message(wgf_net_priv_ws_t *ws, bool text, unsigned char *data, size_t size);
void wgf_net_priv_ws_push_closed(wgf_net_priv_ws_t *ws, int code, const char *reason, size_t size);
/* A frame of the protocol's for the writer to send (a pong, a close's answer). */
void wgf_net_priv_ws_queue(wgf_net_priv_ws_t *ws, int opcode, const unsigned char *data, size_t size);
/* Whether the application has let go of it. */
bool wgf_net_priv_ws_is_released(wgf_net_priv_ws_t *ws);

/* How the writer sends a frame on `connection`, false when it couldn't; and how it makes a read
 * the reading thread waits in return. */
typedef struct wgf_net_priv_ws_writer_t {
    bool (*send)(void *connection, int opcode, const unsigned char *data, size_t size);
    void (*stop)(void *connection);
    void (*begin)(void); /* on its thread, first and last (Android's attach to the Java VM); NULL: nothing */
    void (*end)(void);
} wgf_net_priv_ws_writer_t;
bool wgf_net_priv_ws_writer_start(wgf_net_priv_ws_t *ws, const wgf_net_priv_ws_writer_t *writer, void *connection);
void wgf_net_priv_ws_writer_end(wgf_net_priv_ws_t *ws);

#endif
