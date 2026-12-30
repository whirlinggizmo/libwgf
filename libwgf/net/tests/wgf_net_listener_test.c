#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "psa/crypto.h"
#include "wgf_core_os_priv.h"
#include "wgf_core_priv.h"
#include "wgf_core_thread_priv.h"
#include "wgf_net.h"
#include "wgf_net_listener_priv.h"
#include "wgf_time.h"
#include "wgf_webtransport.h"
#include "wgf_websocket.h"

/* A WebSocket listener (wgf_net.h) and libwgf's own client (wgf_websocket.h), in one process on
 * 127.0.0.1: a request, its path and address, accepted; messages each way, text and bytes, one of
 * 200 KB; the round trip from its pings; the server's close, a rejection, the client's close, and
 * a request not answered; and the calls refused. Then wss://, with a TLS client of the test's own
 * (mbedTLS, the certificate not checked), TLS 1.3 and 1.2: the opening, a message each way, the
 * server's close. Then a WebTransport listener and libwgf's client,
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

/* A frame's worth of both ends, without libwgf's frame: the clients advanced, and the listener's
 * events gathered. */
static void step(void)
{
    wgf_net_update();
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

/* The next event's type, within `seconds`; NONE without one. */
static wgf_net_event_type_t next_event(double seconds)
{
    int i;
    for (i = 0; i < (int)(seconds / 0.005); i++) {
        if (wgf_net_listener_pop_event(listener)) return wgf_net_listener_get_event_type(listener);
        step();
    }
    return WGF_NET_EVENT_NONE;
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

/* A TLS client connected to the listener, of at most `version`; false where it couldn't be. */
static bool tls_connect(mbedtls_net_context *net, mbedtls_ssl_context *ssl, mbedtls_ssl_config *conf,
                        mbedtls_ssl_protocol_version version)
{
    char port[16];
    int done;
    snprintf(port, sizeof(port), "%d", wgf_net_listener_get_port(listener));
    mbedtls_net_init(net);
    mbedtls_ssl_init(ssl);
    mbedtls_ssl_config_init(conf);
    if (mbedtls_net_connect(net, "127.0.0.1", port, MBEDTLS_NET_PROTO_TCP) != 0 ||
        mbedtls_ssl_config_defaults(conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT) != 0) {
        return false;
    }
    mbedtls_ssl_conf_authmode(conf, MBEDTLS_SSL_VERIFY_NONE); /* the test certificate, unchecked */
    mbedtls_ssl_conf_max_tls_version(conf, version);
    mbedtls_ssl_conf_read_timeout(conf, 5000);
    if (mbedtls_ssl_setup(ssl, conf) != 0) return false;
    mbedtls_ssl_set_bio(ssl, net, mbedtls_net_send, NULL, mbedtls_net_recv_timeout);
    while ((done = mbedtls_ssl_handshake(ssl)) == MBEDTLS_ERR_SSL_WANT_READ || done == MBEDTLS_ERR_SSL_WANT_WRITE) {
    }
    return done == 0;
}

static void tls_disconnect(mbedtls_net_context *net, mbedtls_ssl_context *ssl, mbedtls_ssl_config *conf)
{
    mbedtls_ssl_free(ssl);
    mbedtls_ssl_config_free(conf);
    mbedtls_net_free(net);
}

/* Bytes read until `want` of them came, through the steps between: how many. */
static int tls_read(mbedtls_ssl_context *ssl, unsigned char *out, int want)
{
    int have = 0;
    while (have < want) {
        const int count = mbedtls_ssl_read(ssl, out + have, (size_t)(want - have));
        if (count <= 0) break;
        have += count;
    }
    return have;
}

static void wss_once(mbedtls_ssl_protocol_version version)
{
    static const char opening[] = "GET /secure?token=t HTTP/1.1\r\nhost: localhost\r\nupgrade: websocket\r\n"
                                  "connection: Upgrade\r\nsec-websocket-key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                                  "sec-websocket-version: 13\r\n\r\n";
    const unsigned char mask[4] = {1, 2, 3, 4};
    unsigned char frame[32], reply[256];
    mbedtls_net_context net;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    wgf_net_session_t session;
    int i;
    CHECK(tls_connect(&net, &ssl, &conf, version));
    CHECK(mbedtls_ssl_write(&ssl, (const unsigned char *)opening, sizeof(opening) - 1) == (int)sizeof(opening) - 1);
    session = wait_event(WGF_NET_EVENT_REQUEST, 5.0);
    CHECK(session != 0 && strcmp(wgf_net_listener_get_session_path(listener, session), "/secure?token=t") == 0);
    CHECK(wgf_net_listener_accept_session(listener, session));
    CHECK(wait_event(WGF_NET_EVENT_OPEN, 5.0) == session);
    memset(reply, 0, sizeof(reply));
    CHECK(mbedtls_ssl_read(&ssl, reply, sizeof(reply) - 1) > 0 &&
          strstr((const char *)reply, "101 Switching Protocols") != NULL &&
          strstr((const char *)reply, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") != NULL);
    /* a client's masked text frame, "tls hi", and the server's back */
    frame[0] = 0x81;
    frame[1] = 0x80 | 6;
    memcpy(frame + 2, mask, 4);
    for (i = 0; i < 6; i++) frame[6 + i] = (unsigned char)("tls hi"[i] ^ mask[i & 3]);
    CHECK(mbedtls_ssl_write(&ssl, frame, 12) == 12);
    CHECK(wait_event(WGF_NET_EVENT_MESSAGE, 5.0) == session && wgf_net_listener_is_event_text(listener) &&
          strcmp((const char *)wgf_net_listener_get_data(listener), "tls hi") == 0);
    CHECK(wgf_net_listener_send_message(listener, session, (const unsigned char *)"tls back", 8, true));
    step();
    CHECK(tls_read(&ssl, reply, 10) == 10 && reply[0] == 0x81 && reply[1] == 8 &&
          memcmp(reply + 2, "tls back", 8) == 0);
    /* the server's close */
    CHECK(wgf_net_listener_close_session(listener, session, 4002, "done"));
    step();
    CHECK(tls_read(&ssl, reply, 2) == 2 && reply[0] == 0x88);
    tls_disconnect(&net, &ssl, &conf);
    CHECK(wait_event(WGF_NET_EVENT_CLOSED, 5.0) == session && wgf_net_listener_get_event_close_code(listener) == 4002);
}

static void wss_part(void)
{
    CHECK(wgf_net_listener_create_websocket(WGF_NET_PORT_ANY, CERT, WGF_NET_TEST_DIR "/no-such-key.pem") == 0);
    listener = wgf_net_listener_create_websocket(WGF_NET_PORT_ANY, CERT, KEY);
    CHECK(listener != 0);
    if (listener == 0) return;
    CHECK(psa_crypto_init() == PSA_SUCCESS);
    wss_once(MBEDTLS_SSL_VERSION_TLS1_3);
    wss_once(MBEDTLS_SSL_VERSION_TLS1_2);
    CHECK(wgf_net_listener_destroy(listener));
}

/* What a client does while its session is being connected, the listener not having it yet (libwtf has sent its
 * 200 by then): its stream and its messages arrive, or it closes. */
static wgf_webtransport_t early_client;
static bool early_close;
static void connecting(void)
{
    const double until = wgf_time_get_seconds() + 0.3;
    int sent = 0;
    while (wgf_time_get_seconds() < until) {
        wgf_net_update(); /* the client's alone: the listener's events are gathered later */
        if (sent == 0 && wgf_webtransport_get_status(early_client) == WGF_WEBTRANSPORT_STATUS_OPEN) {
            sent = 1;
            if (early_close) {
                wgf_webtransport_destroy(early_client);
                early_client = 0;
            } else {
                CHECK(wgf_webtransport_send_message(early_client, (const unsigned char *)"early", 5));
                CHECK(wgf_webtransport_send_datagram(early_client, (const unsigned char *)"early dg", 8));
            }
        }
        wgf_core_priv_os_sleep(0.005);
    }
    CHECK(sent == 1);
}

/* Clients that go on sending as the server closes their sessions, `CROWD` at once: each session is closed at its
 * first message, and its client, OPEN until it reads its CLOSED, sends until then (libwgf-beef's find: a crash in
 * MsQuic, which an idle machine doesn't reach, so that this keeps every processor busy, and an eighth more). */
#define CROWD 16
#define SPINNERS 72
/* ThreadSanitizer makes each step several times slower, and doesn't see this crash: a short run there, without
 * the load, which on CI's few processors starved the connections until they were lost. */
#if defined(__SANITIZE_THREAD__)
#define CLOSED_ROUNDS 2
#define CLOSED_LOADED false
#else
#define CLOSED_ROUNDS 16
#define CLOSED_LOADED true
#endif
static wgf_core_priv_mutex_t spin_lock;
static bool spinning;
static bool set_spinning(int on) /* 1 and 0 set it; -1 reads it */
{
    bool now;
    wgf_core_priv_mutex_lock(&spin_lock);
    if (on >= 0) spinning = on != 0;
    now = spinning;
    wgf_core_priv_mutex_unlock(&spin_lock);
    return now;
}

static void spin(void *arg)
{
    volatile int i;
    (void)arg;
    while (set_spinning(-1)) {
        for (i = 0; i < 2000000; i++) {
        }
    }
}

static void sending_as_closed_part(const char *at)
{
    wgf_webtransport_t clients[CROWD];
    wgf_core_priv_thread_t spinners[SPINNERS];
    const int wanted = CLOSED_LOADED ? wgf_core_priv_thread_get_cpu_count() * 9 / 8 + 1 : 0;
    int round, i, k, count = 0;
    wgf_core_priv_mutex_init(&spin_lock);
    set_spinning(1);
    while (count < wanted && count < SPINNERS && wgf_core_priv_thread_create(&spinners[count], spin, NULL)) count++;
    for (round = 0; round < CLOSED_ROUNDS; round++) {
        const double start = wgf_time_get_seconds();
        int closed = 0, ended = 0, sent = 0;
        for (i = 0; i < CROWD; i++) clients[i] = wgf_webtransport_create(at, HASH);
        while ((closed < CROWD || ended < CROWD) && wgf_time_get_seconds() - start < 30.0) {
            for (k = 0; k < 5; k++) { /* oftener than the server is advanced, so that they send meanwhile */
                wgf_net_update();
                for (i = closed = 0; i < CROWD; i++) {
                    const wgf_webtransport_status_t status = wgf_webtransport_get_status(clients[i]);
                    closed += status == WGF_WEBTRANSPORT_STATUS_CLOSED;
                    if (status != WGF_WEBTRANSPORT_STATUS_OPEN) continue;
                    sent += wgf_webtransport_send_message(clients[i], (const unsigned char *)"more", 4);
                    sent += wgf_webtransport_send_message(clients[i], (const unsigned char *)"more", 4);
                }
            }
            wgf_net_listener_update(listener);
            while (wgf_net_listener_pop_event(listener)) {
                const wgf_net_session_t session = wgf_net_listener_get_event_session(listener);
                const wgf_net_event_type_t type = wgf_net_listener_get_event_type(listener);
                if (type == WGF_NET_EVENT_REQUEST) wgf_net_listener_accept_session(listener, session);
                if (type == WGF_NET_EVENT_MESSAGE) wgf_net_listener_close_session(listener, session, 7, "bye");
                ended += type == WGF_NET_EVENT_CLOSED;
            }
        }
        CHECK(closed == CROWD && ended == CROWD && sent >= CROWD);
        for (i = 0; i < CROWD; i++) {
            const int code = wgf_webtransport_get_close_code(clients[i]);
            CHECK(code == 7);
            if (code != 7) {
                printf("round %d, client %d: closed with %d \"%s\" after %.1f s\n", round, i, code,
                       wgf_webtransport_get_close_reason(clients[i]), wgf_time_get_seconds() - start);
            }
            wgf_webtransport_destroy(clients[i]);
        }
    }
    set_spinning(0);
    while (count > 0) wgf_core_priv_thread_join(&spinners[--count]);
    wgf_core_priv_mutex_destroy(&spin_lock);
}

static void webtransport_part(void)
{
    char at[160];
    wgf_webtransport_t client;
    wgf_net_session_t session;
    int i;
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

    /* a client's message and datagram that arrive before the listener has its session: after its OPEN */
    wgf_net_priv_listen_webtransport_connecting = connecting;
    early_client = client = wgf_webtransport_create(at, HASH);
    session = wait_event(WGF_NET_EVENT_REQUEST, 10.0);
    CHECK(session != 0 && wgf_net_listener_accept_session(listener, session));
    wgf_net_priv_listen_webtransport_connecting = NULL;
    CHECK(next_event(5.0) == WGF_NET_EVENT_OPEN);
    {
        const wgf_net_event_type_t first = next_event(5.0), second = next_event(5.0);
        CHECK((first == WGF_NET_EVENT_MESSAGE && second == WGF_NET_EVENT_DATAGRAM) ||
              (first == WGF_NET_EVENT_DATAGRAM && second == WGF_NET_EVENT_MESSAGE));
    }
    CHECK(wgf_webtransport_send_message(client, (const unsigned char *)"later", 5));
    CHECK(wait_event(WGF_NET_EVENT_MESSAGE, 5.0) == session &&
          strcmp((const char *)wgf_net_listener_get_data(listener), "later") == 0);
    CHECK(wgf_net_listener_send_message(listener, session, (const unsigned char *)"down", 4, false));
    CHECK(wait_message(client, 5.0));
    wgf_webtransport_destroy(client);
    CHECK(wait_event(WGF_NET_EVENT_CLOSED, 10.0) == session);

    /* a datagram sent as a session opens arrives, on a busy machine too: both ends agreed on them before it */
    for (i = 0; i < 8; i++) {
        client = wgf_webtransport_create(at, HASH);
        session = wait_event(WGF_NET_EVENT_REQUEST, 10.0);
        CHECK(session != 0 && wgf_net_listener_accept_session(listener, session));
        CHECK(wait_event(WGF_NET_EVENT_OPEN, 10.0) == session);
        CHECK(wgf_net_listener_get_max_datagram_size(listener, session) > 0);
        CHECK(wgf_net_listener_send_datagram(listener, session, (const unsigned char *)"first", 5));
        CHECK(wait_datagram(client, 10.0) && wgf_webtransport_pop_datagram(client) &&
              strcmp((const char *)wgf_webtransport_get_data(client), "first") == 0);
        wgf_webtransport_destroy(client);
        CHECK(wait_event(WGF_NET_EVENT_CLOSED, 10.0) == session);
    }

    /* and one that closes before then: CLOSED, and never OPEN */
    early_close = true;
    wgf_net_priv_listen_webtransport_connecting = connecting;
    early_client = wgf_webtransport_create(at, HASH);
    session = wait_event(WGF_NET_EVENT_REQUEST, 10.0);
    CHECK(session != 0);
    wgf_net_listener_accept_session(listener, session);
    wgf_net_priv_listen_webtransport_connecting = NULL;
    CHECK(next_event(10.0) == WGF_NET_EVENT_CLOSED);

    sending_as_closed_part(at);

    CHECK(wgf_net_listener_destroy(listener));
}

int main(void)
{
    static unsigned char big[200 * 1024];
    wgf_websocket_t socket, other;
    wgf_net_session_t session, second;
    size_t i;
    wgf_core_priv_init();
    CHECK(wgf_net_update()); /* no app runs libwgf's frame here */

    /* refused */
    CHECK(wgf_net_listener_create_websocket(-5, NULL, NULL) == 0);
    CHECK(wgf_net_listener_create_websocket(WGF_NET_PORT_ANY, "cert.pem", NULL) == 0); /* a key requires its pair */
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

    wss_part();
    webtransport_part();

    wgf_core_priv_shutdown();
    printf("wgf_net_listener_test: %s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
