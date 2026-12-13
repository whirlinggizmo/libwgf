#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_core_os_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_priv.h"
#include "wgf_net.h"
#include "wgf_webtransport.h"
#include "wgf_websocket.h"

/* A WebSocket listener (wgf_net.h) and libwgf's own client (wgf_websocket.h), in one process on
 * 127.0.0.1: a request, its path and address, accepted; messages each way, text and bytes, one of
 * 200 KB; the round trip from its pings; the server's close, a rejection, the client's close, and
 * a request not answered; and the calls refused. Then a WebTransport listener and libwgf's client,
 * its test certificate pinned: datagrams and messages each way, its statistics, the server's
 * close, a rejection with its status, the client's close (skipped without MsQuic). Skipped (77)
 * where the system doesn't have a WebSocket client. */

#define CERT WGF_NET_TEST_DIR "/wgf_net_webtransport_test_cert.pem"
#define KEY WGF_NET_TEST_DIR "/wgf_net_webtransport_test_key.pem"
#define HASH "cf:e5:c7:d9:5b:b5:42:87:1e:c4:ae:96:d3:8a:59:2c:40:6e:95:19:74:ac:a4:86:8b:f7:17:c7:46:78:36:f1"

static int failures;

#define CHECK(x)                                                                                                     \
    do {                                                                                                             \
        if (!(x)) {                                                                                                  \
            printf("FAIL: %s:%d: %s\n", __FILE__, __LINE__, #x);                                                    \
            failures++;                                                                                              \
        }                                                                                                            \
    } while (0)

static wgf_net_listener_t listener;
static char url[128];

/* A frame's worth of both ends: the client's part, and the listener's events gathered. */
static void step(void)
{
    wgf_core_priv_part_update(0.0f);
    wgf_net_listener_update(listener);
    wgf_core_priv_os_sleep(0.005);
}

/* Steps until the listener has an event of `type` (others popped past), within `seconds`: its
 * session, or 0. */
static wgf_net_session_t wait_event(wgf_net_event_type_t type, double seconds)
{
    int i;
    for (i = 0; i < (int)(seconds / 0.005); i++) {
        while (wgf_net_listener_pop_event(listener)) {
            if (wgf_net_listener_get_event_type(listener) == type) return wgf_net_listener_get_event_session(listener);
        }
        step();
    }
    return 0;
}

static bool wait_client(wgf_websocket_t socket, wgf_websocket_status_t status, double seconds)
{
    int i;
    for (i = 0; i < (int)(seconds / 0.005); i++) {
        if (status == WGF_WEBSOCKET_STATUS_NONE ? wgf_websocket_get_message_count(socket) > 0
                                                : wgf_websocket_get_status(socket) == status) {
            return true;
        }
        step();
    }
    return false;
}

/* A client asking, its request accepted: the session, OPEN at both ends. */
static wgf_net_session_t open_one(const char *path, wgf_websocket_t *socket)
{
    char full[256];
    wgf_net_session_t session;
    snprintf(full, sizeof(full), "%s%s", url, path);
    *socket = wgf_websocket_create(full);
    session = wait_event(WGF_NET_EVENT_REQUEST, 5.0);
    if (session == 0) return 0;
    CHECK(wgf_net_listener_accept_session(listener, session));
    CHECK(wait_event(WGF_NET_EVENT_OPEN, 5.0) == session);
    CHECK(wait_client(*socket, WGF_WEBSOCKET_STATUS_OPEN, 5.0));
    return session;
}

static bool wait_session(wgf_webtransport_t session, wgf_webtransport_status_t status, double seconds)
{
    int i;
    for (i = 0; i < (int)(seconds / 0.005); i++) {
        if (wgf_webtransport_get_status(session) == status) return true;
        step();
    }
    return false;
}

static bool wait_datagram(wgf_webtransport_t session, double seconds)
{
    int i;
    for (i = 0; i < (int)(seconds / 0.005); i++) {
        if (wgf_webtransport_get_datagram_count(session) > 0) return true;
        step();
    }
    return false;
}

static bool wait_message(wgf_webtransport_t session, double seconds)
{
    int i;
    for (i = 0; i < (int)(seconds / 0.005); i++) {
        if (wgf_webtransport_get_message_count(session) > 0) return true;
        step();
    }
    return false;
}

static void webtransport_part(void)
{
    char at[160];
    wgf_webtransport_t client;
    wgf_net_session_t session;
    listener = wgf_net_listener_create_webtransport(WGF_NET_PORT_ANY, CERT, KEY);
    if (listener == 0) {
        printf("wgf_net_listener_test: WebTransport SKIPPED (no MsQuic here)\n");
        return;
    }
    CHECK(wgf_net_listener_get_kind(listener) == WGF_NET_SESSION_WEBTRANSPORT);
    CHECK(wgf_net_listener_get_port(listener) > 0);
    snprintf(at, sizeof(at), "https://127.0.0.1:%d/play?token=xyz", wgf_net_listener_get_port(listener));

    /* a request, accepted */
    client = wgf_webtransport_create(at, HASH);
    session = wait_event(WGF_NET_EVENT_REQUEST, 10.0);
    CHECK(session != 0);
    CHECK(strcmp(wgf_net_listener_get_session_path(listener, session), "/play?token=xyz") == 0);
    CHECK(wgf_net_listener_get_session_kind(listener, session) == WGF_NET_SESSION_WEBTRANSPORT);
    CHECK(wgf_net_listener_accept_session(listener, session));
    CHECK(wait_event(WGF_NET_EVENT_OPEN, 10.0) == session);
    CHECK(wait_session(client, WGF_WEBTRANSPORT_STATUS_OPEN, 10.0));

    /* datagrams and messages each way */
    CHECK(wgf_webtransport_send_datagram(client, (const unsigned char *)"dg up", 5));
    CHECK(wait_event(WGF_NET_EVENT_DATAGRAM, 5.0) == session && wgf_net_listener_get_data_size(listener) == 5 &&
          strcmp((const char *)wgf_net_listener_get_data(listener), "dg up") == 0);
    CHECK(wgf_net_listener_get_max_datagram_size(listener, session) > 0);
    CHECK(wgf_net_listener_send_datagram(listener, session, (const unsigned char *)"dg down", 7));
    CHECK(wait_datagram(client, 5.0) && wgf_webtransport_pop_datagram(client) &&
          strcmp((const char *)wgf_webtransport_get_data(client), "dg down") == 0);
    CHECK(wgf_webtransport_send_message(client, (const unsigned char *)"msg up", 6));
    CHECK(wait_event(WGF_NET_EVENT_MESSAGE, 5.0) == session && !wgf_net_listener_is_event_text(listener) &&
          strcmp((const char *)wgf_net_listener_get_data(listener), "msg up") == 0);
    CHECK(wgf_net_listener_send_message(listener, session, (const unsigned char *)"msg down", 8, false));
    CHECK(wait_message(client, 5.0) && wgf_webtransport_pop_message(client) &&
          strcmp((const char *)wgf_webtransport_get_data(client), "msg down") == 0);
    CHECK(wgf_net_listener_get_session_stat(listener, session, WGF_NET_STAT_RTT) >= 0.0);
    CHECK(wgf_net_listener_get_session_stat(listener, session, WGF_NET_STAT_PACKETS_SENT) > 0.0);
    CHECK(wgf_net_listener_get_session_stat(listener, session, WGF_NET_STAT_BYTES_RECEIVED) > 0.0);

    /* the server's close */
    CHECK(wgf_net_listener_close_session(listener, session, 7, "bye"));
    CHECK(wait_event(WGF_NET_EVENT_CLOSED, 5.0) == session && wgf_net_listener_get_event_close_code(listener) == 7 &&
          strcmp(wgf_net_listener_get_event_close_reason(listener), "bye") == 0);
    CHECK(wait_session(client, WGF_WEBTRANSPORT_STATUS_CLOSED, 5.0) && wgf_webtransport_get_close_code(client) == 7);
    wgf_webtransport_destroy(client);

    /* rejected with a status */
    client = wgf_webtransport_create(at, HASH);
    session = wait_event(WGF_NET_EVENT_REQUEST, 10.0);
    CHECK(session != 0 && wgf_net_listener_reject_session(listener, session, 401));
    CHECK(wait_event(WGF_NET_EVENT_CLOSED, 5.0) == session && wgf_net_listener_get_event_close_code(listener) == 401);
    CHECK(wait_session(client, WGF_WEBTRANSPORT_STATUS_CLOSED, 10.0));
    wgf_webtransport_destroy(client);

    /* the client's close */
    client = wgf_webtransport_create(at, HASH);
    session = wait_event(WGF_NET_EVENT_REQUEST, 10.0);
    CHECK(session != 0 && wgf_net_listener_accept_session(listener, session));
    CHECK(wait_session(client, WGF_WEBTRANSPORT_STATUS_OPEN, 10.0));
    wgf_webtransport_destroy(client);
    CHECK(wait_event(WGF_NET_EVENT_CLOSED, 10.0) == session);

    CHECK(wgf_net_listener_destroy(listener));
}

int main(void)
{
    static unsigned char big[200 * 1024];
    wgf_websocket_t socket, other;
    wgf_net_session_t session, second;
    size_t i;
    wgf_core_priv_init();

    /* refused */
    CHECK(wgf_net_listener_create_websocket(-5, NULL, NULL) == 0);
    CHECK(wgf_net_listener_create_websocket(WGF_NET_PORT_ANY, "cert.pem", NULL) == 0);
    CHECK(wgf_net_listener_create_webtransport(WGF_NET_PORT_ANY, NULL, NULL) == 0);
    CHECK(!wgf_net_listener_update(0) && !wgf_net_listener_pop_event(0) && wgf_net_listener_get_port(0) == 0);
    CHECK(wgf_net_listener_get_event_type(0) == WGF_NET_EVENT_NONE && wgf_net_listener_get_data(0) == NULL);

    listener = wgf_net_listener_create_websocket(WGF_NET_PORT_ANY, NULL, NULL);
    CHECK(listener != 0 && wgf_net_listener_get_port(listener) > 0);
    CHECK(wgf_net_listener_get_kind(listener) == WGF_NET_SESSION_WEBSOCKET);
    snprintf(url, sizeof(url), "ws://127.0.0.1:%d", wgf_net_listener_get_port(listener));

    /* a request: its path with its query, its address; accepted */
    socket = wgf_websocket_create(strcat(strcpy((char[256]){0}, url), "/play?token=abc"));
    if (wgf_websocket_get_status(socket) == WGF_WEBSOCKET_STATUS_CLOSED) {
        printf("wgf_net_listener_test: SKIP (no WebSocket client here)\n");
        wgf_core_priv_shutdown();
        return 77;
    }
    session = wait_event(WGF_NET_EVENT_REQUEST, 5.0);
    CHECK(session != 0);
    CHECK(strcmp(wgf_net_listener_get_session_path(listener, session), "/play?token=abc") == 0);
    CHECK(strncmp(wgf_net_listener_get_session_address(listener, session), "127.0.0.1:", 10) == 0);
    CHECK(wgf_net_listener_get_session_kind(listener, session) == WGF_NET_SESSION_WEBSOCKET);
    CHECK(!wgf_net_listener_send_message(listener, session, (const unsigned char *)"x", 1, true)); /* not open */
    CHECK(wgf_net_listener_accept_session(listener, session));
    CHECK(!wgf_net_listener_accept_session(listener, session)); /* answered */
    CHECK(wait_event(WGF_NET_EVENT_OPEN, 5.0) == session);
    CHECK(wait_client(socket, WGF_WEBSOCKET_STATUS_OPEN, 5.0));

    /* messages each way */
    CHECK(wgf_websocket_send_text(socket, "hello"));
    CHECK(wait_event(WGF_NET_EVENT_MESSAGE, 5.0) == session);
    CHECK(wgf_net_listener_is_event_text(listener) && wgf_net_listener_get_data_size(listener) == 5 &&
          strcmp((const char *)wgf_net_listener_get_data(listener), "hello") == 0);
    CHECK(wgf_net_listener_send_message(listener, session, (const unsigned char *)"hi back", 7, true));
    CHECK(wait_client(socket, WGF_WEBSOCKET_STATUS_NONE, 5.0) && wgf_websocket_pop_message(socket) &&
          wgf_websocket_is_text(socket) && strcmp(wgf_websocket_get_text(socket), "hi back") == 0);
    for (i = 0; i < sizeof(big); i++) big[i] = (unsigned char)(i * 7);
    CHECK(wgf_websocket_send_data(socket, big, (int)sizeof(big)));
    CHECK(wait_event(WGF_NET_EVENT_MESSAGE, 5.0) == session);
    CHECK(!wgf_net_listener_is_event_text(listener) && wgf_net_listener_get_data_size(listener) == (int)sizeof(big) &&
          memcmp(wgf_net_listener_get_data(listener), big, sizeof(big)) == 0);
    CHECK(wgf_net_listener_send_message(listener, session, big, (int)sizeof(big), false));
    CHECK(wait_client(socket, WGF_WEBSOCKET_STATUS_NONE, 5.0) && wgf_websocket_pop_message(socket) &&
          !wgf_websocket_is_text(socket) && wgf_websocket_get_data_size(socket) == (int)sizeof(big) &&
          memcmp(wgf_websocket_get_data(socket), big, sizeof(big)) == 0);
    CHECK(!wgf_net_listener_send_datagram(listener, session, big, 10)); /* a WebSocket's: none */
    CHECK(wgf_net_listener_get_session_stat(listener, session, WGF_NET_STAT_PACKETS_LOST) == WGF_NET_STAT_NONE);
    CHECK(wgf_net_listener_get_session_stat(listener, session, WGF_NET_STAT_BYTES_RECEIVED) > sizeof(big));

    /* the round trip, from its pings */
    for (i = 0; i < 600 && wgf_net_listener_get_session_stat(listener, session, WGF_NET_STAT_RTT) < 0; i++) {
        while (wgf_net_listener_pop_event(listener)) {
        }
        step();
    }
    CHECK(wgf_net_listener_get_session_stat(listener, session, WGF_NET_STAT_RTT) >= 0.0);
    CHECK(wgf_net_listener_get_session_stat(listener, session, WGF_NET_STAT_RTT_MIN) >= 0.0);

    /* the server's close: the client told, the CLOSED popped, the session's handle gone after */
    CHECK(!wgf_net_listener_close_session(listener, session, 2000, "a code a WebSocket doesn't send"));
    CHECK(wgf_net_listener_close_session(listener, session, 4001, "bye"));
    CHECK(wait_event(WGF_NET_EVENT_CLOSED, 5.0) == session);
    CHECK(wgf_net_listener_get_event_close_code(listener) == 4001 &&
          strcmp(wgf_net_listener_get_event_close_reason(listener), "bye") == 0);
    CHECK(strcmp(wgf_net_listener_get_session_path(listener, session), "/play?token=abc") == 0); /* still read */
    CHECK(wait_client(socket, WGF_WEBSOCKET_STATUS_CLOSED, 5.0) && wgf_websocket_get_close_code(socket) == 4001);
    CHECK(!wgf_net_listener_pop_event(listener) || wgf_net_listener_get_event_session(listener) != session);
    CHECK(wgf_net_listener_get_session_kind(listener, session) == WGF_NET_SESSION_NONE); /* destroyed */
    wgf_websocket_destroy(socket);

    /* rejected: the client fails, the listener's CLOSED has the status */
    socket = wgf_websocket_create(strcat(strcpy((char[256]){0}, url), "/play"));
    session = wait_event(WGF_NET_EVENT_REQUEST, 5.0);
    CHECK(session != 0 && !wgf_net_listener_reject_session(listener, session, 200));
    CHECK(wgf_net_listener_reject_session(listener, session, 403));
    CHECK(wait_event(WGF_NET_EVENT_CLOSED, 5.0) == session && wgf_net_listener_get_event_close_code(listener) == 403);
    CHECK(wait_client(socket, WGF_WEBSOCKET_STATUS_CLOSED, 5.0));
    wgf_websocket_destroy(socket);

    /* the client's close, of one of two */
    session = open_one("/a", &socket);
    second = open_one("/b", &other);
    CHECK(session != 0 && second != 0 && session != second);
    CHECK(wgf_websocket_destroy(socket));
    CHECK(wait_event(WGF_NET_EVENT_CLOSED, 5.0) == session);
    CHECK(wgf_websocket_send_text(other, "still here"));
    CHECK(wait_event(WGF_NET_EVENT_MESSAGE, 5.0) == second);

    /* a request not answered: rejected, 503, after 5 seconds */
    socket = wgf_websocket_create(strcat(strcpy((char[256]){0}, url), "/late"));
    session = wait_event(WGF_NET_EVENT_REQUEST, 5.0);
    CHECK(session != 0);
    CHECK(wait_event(WGF_NET_EVENT_CLOSED, 8.0) == session && wgf_net_listener_get_event_close_code(listener) == 503);
    wgf_websocket_destroy(socket);

    /* destroyed: its sessions with it */
    CHECK(wgf_net_listener_destroy(listener));
    CHECK(!wgf_net_listener_destroy(listener));
    CHECK(wait_client(other, WGF_WEBSOCKET_STATUS_CLOSED, 5.0));
    wgf_websocket_destroy(other);

    webtransport_part();

    wgf_core_priv_shutdown();
    printf("wgf_net_listener_test: %s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
