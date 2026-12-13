#ifndef WGF_NET_WEBTRANSPORT_PRIV_H
#define WGF_NET_WEBTRANSPORT_PRIV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "wgf_net.h" /* wgf_net_stat_t, WGF_NET_STAT_NONE */

/* WebTransport as a platform makes it: the browser's (wgf_net_webtransport_web.c), or natively
 * libwtf on MsQuic (wgf_net_webtransport_native.c), whose callbacks come on MsQuic's threads and
 * are queued under a lock until polled; none where neither is (wgf_net_webtransport_none.c).
 *
 * Messages are framed on one unidirectional stream each way, which each end opens as the session
 * opens: each message its size as a QUIC variable-length integer, then its bytes. The first
 * unidirectional stream the other end opens is its messages'. */

#define WGF_NET_PRIV_WT_MESSAGE_MAX (16 * 1024 * 1024)
#define WGF_NET_PRIV_WT_LOST (-1) /* not made, or lost */
#define WGF_NET_PRIV_WT_TIMEOUT_MS 10000

typedef enum wgf_net_priv_wt_event_kind_t {
    WGF_NET_PRIV_WT_EVENT_NONE,
    WGF_NET_PRIV_WT_EVENT_OPEN,
    WGF_NET_PRIV_WT_EVENT_DATAGRAM,
    WGF_NET_PRIV_WT_EVENT_MESSAGE,
    WGF_NET_PRIV_WT_EVENT_CLOSED
} wgf_net_priv_wt_event_kind_t;

typedef struct wgf_net_priv_wt_event_t {
    wgf_net_priv_wt_event_kind_t kind;
    unsigned char *data; /* a datagram's, a message's, or a close's reason: malloc'd, NUL-ended, the taker's to free */
    size_t size;
    int code;            /* a close's */
    int max_datagram;    /* an open's */
} wgf_net_priv_wt_event_t;

typedef struct wgf_net_priv_wt_t wgf_net_priv_wt_t;

/* NULL when it can't be started; `hash` the pinned certificate's SHA-256, or NULL. A session that
 * can't connect is returned, and polls CLOSED. */
wgf_net_priv_wt_t *wgf_net_priv_wt_open(const char *url, const uint8_t *hash);
bool wgf_net_priv_wt_send_datagram(wgf_net_priv_wt_t *wt, const unsigned char *data, size_t size);
bool wgf_net_priv_wt_send_message(wgf_net_priv_wt_t *wt, const unsigned char *data, size_t size);
/* What has happened, oldest first; NONE for nothing more. */
wgf_net_priv_wt_event_t wgf_net_priv_wt_poll(wgf_net_priv_wt_t *wt);
/* A statistic of an open session's, as wgf_net_stat_t names it (wgf_net.h): WGF_NET_STAT_NONE
 * where it isn't had (yet). */
double wgf_net_priv_wt_stat(wgf_net_priv_wt_t *wt, int stat);
/* Closed, and let go of. */
void wgf_net_priv_wt_release(wgf_net_priv_wt_t *wt);

/* Each frame, on the main thread: a session released is let go of once its close has been sent,
 * or at once with `all` (the part's stop). */
void wgf_net_priv_wt_tick(bool all);

/* A message's framing: the size's QUIC variable-length integer written to `out` (8 bytes at
 * most), its length returned. */
size_t wgf_net_priv_wt_varint(uint64_t value, unsigned char out[8]);

/* Messages read from a stream's bytes as they arrive (wgf_net_priv_wt_frames_feed): a message
 * whole is handed to `done`, which owns its malloc'd, NUL-ended bytes. False for a message past
 * the limit, which ends the session. */
typedef struct wgf_net_priv_wt_frames_t {
    unsigned char header[8];
    size_t header_have, header_need;
    unsigned char *body;
    size_t body_have, body_need;
} wgf_net_priv_wt_frames_t;
bool wgf_net_priv_wt_frames_feed(wgf_net_priv_wt_frames_t *frames, const unsigned char *data, size_t size,
                                 void (*done)(void *context, unsigned char *data, size_t size), void *context);
void wgf_net_priv_wt_frames_free(wgf_net_priv_wt_frames_t *frames);

#endif
