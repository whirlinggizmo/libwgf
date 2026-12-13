#ifndef WGF_WEBTRANSPORT_H
#define WGF_WEBTRANSPORT_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_handle.h"
#include "wgf_net.h"

#ifdef __cplusplus
extern "C" {
#endif

/* WebTransport: a session with a server over HTTP/3, for a fast game's traffic.
 *
 *     session = wgf_webtransport_create("https://example.com:4433/play", NULL);
 *     ...each frame:
 *     if (wgf_webtransport_get_status(session) == WGF_WEBTRANSPORT_STATUS_OPEN) ...it may send
 *     while (wgf_webtransport_pop_datagram(session)) read(wgf_webtransport_get_data(session));
 *     while (wgf_webtransport_pop_message(session)) read(wgf_webtransport_get_data(session));
 *
 * A session carries two kinds of traffic:
 * - Datagrams are unreliable and unordered: one may be lost, or arrive before one sent earlier.
 *   Positions and inputs are sent as datagrams, each newer than the last.
 * - Messages are reliable and ordered, as a WebSocket's are: loot, chat, and a door's state.
 *
 * - A status changes, and datagrams and messages arrive, at the start of a frame, never inside a
 *   call.
 * - On the web it is the browser's WebTransport. Natively it is made with MsQuic, which is
 *   loaded as the first session is created: libmsquic.so on Linux, msquic.dll on Windows, beside
 *   the executable, where an application is shipped with it, else the system's; on Android
 *   libmsquic.so, which an APK is packed with (Android 10 or later). Without MsQuic, and on macOS,
 *   a session is CLOSED at once, its reason saying so.
 *
 * Messages are framed on one unidirectional stream each way, which each end opens as the session
 * opens: a message is its size, as a QUIC variable-length integer (RFC 9000, section 16), then
 * its bytes. The first unidirectional stream the server opens is read as its messages. A server
 * of any kind speaks this to exchange messages; datagrams are WebTransport's own. */

/* A session is an object: a handle of kind "net.webtransport". */
typedef wgf_handle_t wgf_webtransport_t;

typedef enum wgf_webtransport_status_t {
    WGF_WEBTRANSPORT_STATUS_NONE = 0,       /* not a session */
    WGF_WEBTRANSPORT_STATUS_CONNECTING = 1,
    WGF_WEBTRANSPORT_STATUS_OPEN = 2,       /* it sends and receives */
    WGF_WEBTRANSPORT_STATUS_CLOSED = 3      /* it couldn't connect, or has ended: get_close_code reports how */
} wgf_webtransport_status_t;

/* Creates a session, CONNECTING to the server at `url`, an https URL.
 *
 * `certificate_hash` pins the server's certificate: the SHA-256 of its DER, as 64 hexadecimal
 * digits (colons between bytes are allowed). The certificate is then accepted without a
 * certificate authority, as a browser's serverCertificateHashes accepts it: for a server of
 * one's own, such as in development. A browser accepts only an ECDSA P-256 certificate valid for
 * at most 14 days this way. With NULL the certificate is verified as a site's is.
 *
 * A server that doesn't answer within 10 seconds is given up: the session is CLOSED with -1.
 *
 * Returns 0 (logged) if `url` isn't an https URL, if `certificate_hash` isn't a SHA-256 in
 * hexadecimal, or if there isn't room for another session. */
WGF_API wgf_webtransport_t wgf_webtransport_create(const char *url, const char *certificate_hash);
/* Closes the session and destroys it. Returns false for a handle that isn't one. */
WGF_API bool wgf_webtransport_destroy(wgf_webtransport_t session);

/* Returns the session's status as of this frame's start: NONE for a handle that isn't one. */
WGF_API wgf_webtransport_status_t wgf_webtransport_get_status(wgf_webtransport_t session);
/* Returns why a CLOSED session closed: the code the other end closed it with (0 unless it gave
 * one); WGF_NET_CLOSE_LOST (wgf_net.h) for a session that couldn't be made, or was lost. Returns 0
 * until it is CLOSED. */
WGF_API int wgf_webtransport_get_close_code(wgf_webtransport_t session);
/* Returns the reason with that code: the other end's, or the system's for a session lost. It may
 * be "". */
WGF_API const char *wgf_webtransport_get_close_reason(wgf_webtransport_t session);

/* Sends a datagram. It is copied before the call returns, and may be lost.
 *
 * Returns false if the session isn't OPEN, if `data` is NULL with a size, or if `size` is past
 * get_max_datagram_size. */
WGF_API bool wgf_webtransport_send_datagram(wgf_webtransport_t session, const unsigned char *data, int size);
/* Returns the largest datagram the session sends, in bytes, which the network's path sets
 * (usually about 1,200). Returns 0 until it is OPEN. */
WGF_API int wgf_webtransport_get_max_datagram_size(wgf_webtransport_t session);
/* Returns a statistic of an OPEN session's, as a network listener's sessions have them (wgf_net.h's
 * wgf_net_stat_t): its round trip, its least and its variance (milliseconds), packets sent and lost,
 * bytes sent and received. Natively they are MsQuic's, read as asked; on the web the browser's
 * (WebTransport's getStats), read every half second, which a browser may not have every one of.
 * Returns WGF_NET_STAT_NONE for one it doesn't have (yet), and for a session that isn't OPEN. */
WGF_API double wgf_webtransport_get_stat(wgf_webtransport_t session, wgf_net_stat_t stat);
/* Sends a message: reliable, and in order with the others. It is copied before the call returns.
 *
 * Returns false if the session isn't OPEN, if `data` is NULL with a size, or if `size` is past
 * 16 MB. */
WGF_API bool wgf_webtransport_send_message(wgf_webtransport_t session, const unsigned char *data, int size);

/* Returns how many datagrams, or messages, wait to be popped. They wait past the session's
 * close. */
WGF_API int wgf_webtransport_get_datagram_count(wgf_webtransport_t session);
WGF_API int wgf_webtransport_get_message_count(wgf_webtransport_t session);
/* Pops the next datagram, or message, which get_data and get_data_size then read, until the next
 * pop of either or the session's destroy.
 *
 * Returns false when there isn't one: the getters then read none. */
WGF_API bool wgf_webtransport_pop_datagram(wgf_webtransport_t session);
WGF_API bool wgf_webtransport_pop_message(wgf_webtransport_t session);
/* Returns the datagram or message popped, and its size. Its bytes end in a NUL, so a text message
 * reads as text. Returns NULL and 0 for none. A message past 16 MB closes the session. */
WGF_API const unsigned char *wgf_webtransport_get_data(wgf_webtransport_t session);
WGF_API int wgf_webtransport_get_data_size(wgf_webtransport_t session);

#ifdef __cplusplus
}
#endif

#endif
