#ifndef WGF_NET_LISTENER_PRIV_H
#define WGF_NET_LISTENER_PRIV_H

/* A network listener's backends (wgf_net.h's listeners, wgf_net.c): one for WebSockets
 * (wgf_net_listener_websocket.c) and one for WebTransport (wgf_net_listener_webtransport.c), or
 * none on a system without a listener (wgf_net_listener_none.c). A backend runs its sessions on
 * a thread of its own and queues what happens on them, under its lock; wgf_net.c, on the program's
 * thread, takes the events (poll) and answers them (accept, send, close), which the backend's
 * thread carries out. A backend names its sessions by an id of its own, never 0; wgf_net.c gives
 * each a handle. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "wgf_net.h"

/* What happened on a session, as a backend queues it. Its strings and bytes are the taker's to
 * free (wgf_net_priv_listen_event_clear). */
typedef struct wgf_net_priv_listen_event_t {
    wgf_net_event_type_t type;
    uint32_t id;
    unsigned char *data; /* MESSAGE, DATAGRAM: its bytes, a NUL after them */
    int size;
    bool text;
    int code;     /* CLOSED: how it ended (WGF_NET_CLOSE_LOST, or the closing end's code) */
    char *reason; /* CLOSED */
    char *path;   /* REQUEST: the path with its query, the origin ("" without), the address */
    char *origin;
    char *address;
} wgf_net_priv_listen_event_t;

void wgf_net_priv_listen_event_clear(wgf_net_priv_listen_event_t *event);

typedef struct wgf_net_priv_listen_t wgf_net_priv_listen_t;

/* A backend's calls, every one from the program's thread. A call on an id the backend has ended
 * is refused (false, or nothing). */
typedef struct wgf_net_priv_listen_ops_t {
    /* The next event queued, into `event`; false when there isn't one. */
    bool (*poll)(wgf_net_priv_listen_t *listen, wgf_net_priv_listen_event_t *event);
    void (*accept)(wgf_net_priv_listen_t *listen, uint32_t id);
    void (*reject)(wgf_net_priv_listen_t *listen, uint32_t id, int status);
    bool (*send)(wgf_net_priv_listen_t *listen, uint32_t id, const unsigned char *data, int size, bool text);
    bool (*send_datagram)(wgf_net_priv_listen_t *listen, uint32_t id, const unsigned char *data, int size);
    int (*max_datagram)(wgf_net_priv_listen_t *listen, uint32_t id);
    void (*close)(wgf_net_priv_listen_t *listen, uint32_t id, int code, const char *reason);
    double (*stat)(wgf_net_priv_listen_t *listen, uint32_t id, wgf_net_stat_t stat);
    /* Closes every session, ends its thread, and frees it. */
    void (*stop)(wgf_net_priv_listen_t *listen);
} wgf_net_priv_listen_ops_t;

/* A backend's listener begins with its calls. */
struct wgf_net_priv_listen_t {
    const wgf_net_priv_listen_ops_t *ops;
};

/* A listener started, its port (a free one's) in *port_out; NULL, why in `why`, where it can't be.
 * The certificate's paths are NULL for none (a WebSocket's ws://). */
wgf_net_priv_listen_t *wgf_net_priv_listen_websocket(int port, const char *certificate_path, const char *key_path,
                                                     int *port_out, char *why, size_t why_size);
wgf_net_priv_listen_t *wgf_net_priv_listen_webtransport(int port, const char *certificate_path, const char *key_path,
                                                        int *port_out, char *why, size_t why_size);

/* For tests: called as an accepted WebTransport session is connected, before the listener has it, when
 * its client may have opened its stream or closed already; NULL for none. */
extern void (*wgf_net_priv_listen_webtransport_connecting)(void);

/* A string copied, for an event: NULL as "". NULL only without memory. */
char *wgf_net_priv_listen_strdup(const char *text);

#endif
