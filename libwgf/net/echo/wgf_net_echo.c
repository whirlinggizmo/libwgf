/* wgf-echo, the test server for libwgf's network calls, made on the network listener (wgf_net.h):
 * WebSocket on a TCP port and WebTransport on the UDP port of the same number, each on every address.
 * Staged in bin/<os>-<cpu>/ (libwgf/net/CMakeLists.txt), for libwgf's checks, and a binding's or a
 * game's own.
 *
 *     wgf-echo [--port N] [--cert cert.pem --key key.pem] [--wss] [--stdin]
 *
 * Its certificate: --cert and --key; else the files $WGF_ECHO_CERT and $WGF_ECHO_KEY name (a
 * certificate a browser trusts, from mkcert, say: then a client doesn't pin it); else the test
 * certificate beside it (wgf-echo-cert.pem and -key.pem, which a client pins by its hash). With one,
 * WebTransport is served. Its WebSocket is ws://, or with --wss wss:// on the certificate: a browser
 * accepts wss:// only from a certificate it trusts, which it can't pin as WebTransport's is. It
 * prints a line, "wgf-echo: ws://127.0.0.1:N/ https://127.0.0.1:N/" (the second "none" without
 * WebTransport: no certificate or MsQuic), then "wgf-echo: certificate PATH, SHA-256 HASH"
 * where it has one, and serves until it is stopped (Ctrl-C), or with --stdin until its standard
 * input ends, as a check that starts it requires.
 *
 * Every session is accepted. A message comes back as it came, text as text and bytes as bytes
 * (WebTransport's as bytes, framed as wgf_webtransport.h states), and a datagram as it came; the text
 * message "close" ends a WebSocket with 4000 and "bye", the datagram "close" a WebTransport session
 * with 7 and "bye".
 *
 * Built as its own program, and into the native WebTransport test (wgf_net_webtransport_test.c) with
 * WGF_NET_ECHO_LIBRARY: its WebTransport half on a thread of its own (wgf_net_echo.h). */

#include "wgf_net_echo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_core_format_priv.h"
#include "wgf_core_os_priv.h"
#include "wgf_core_thread_priv.h"
#include "wgf_net.h"

#if defined(WGF_NET_ECHO_WEBTRANSPORT)
#include "cert.h" /* libwtf's: the certificate's hash, which it prints */
#endif

/* ---- the echo ---------------------------------------------------------------------------- */

/* A listener's events answered: requests accepted, messages and datagrams sent back, "close"
 * closing. Its sessions' ends counted in *ended. */
static void echo(wgf_net_listener_t listener, int *ended)
{
    if (listener == 0) return;
    wgf_net_listener_update(listener);
    while (wgf_net_listener_pop_event(listener)) {
        const wgf_net_session_t session = wgf_net_listener_get_event_session(listener);
        const unsigned char *data = wgf_net_listener_get_data(listener);
        const int size = wgf_net_listener_get_data_size(listener);
        const bool is_close = size == 5 && memcmp(data, "close", 5) == 0;
        switch (wgf_net_listener_get_event_type(listener)) {
        case WGF_NET_EVENT_REQUEST:
            wgf_net_listener_accept_session(listener, session);
            break;
        case WGF_NET_EVENT_MESSAGE:
            if (is_close && wgf_net_listener_is_event_text(listener)) {
                wgf_net_listener_close_session(listener, session, 4000, "bye");
            } else {
                wgf_net_listener_send_message(listener, session, data, size, wgf_net_listener_is_event_text(listener));
            }
            break;
        case WGF_NET_EVENT_DATAGRAM:
            if (is_close) wgf_net_listener_close_session(listener, session, 7, "bye");
            else wgf_net_listener_send_datagram(listener, session, data, size);
            break;
        case WGF_NET_EVENT_CLOSED:
            if (ended != NULL) (*ended)++;
            break;
        default:
            break;
        }
    }
}

/* ---- its WebTransport half on a thread of its own, for a test's process ---------------- */

static struct {
    wgf_core_priv_thread_t thread;
    wgf_core_priv_mutex_t lock; /* over ended, stopping, started */
    wgf_core_priv_cond_t ready;
    int port;
    const char *certificate, *key;
    int ended;
    bool stopping, started, made;
} wt;

static void wt_run(void *argument)
{
    wgf_net_listener_t listener;
    int ended = 0;
    (void)argument;
    listener = wgf_net_listener_create_webtransport(wt.port, wt.certificate, wt.key);
    wgf_core_priv_mutex_lock(&wt.lock);
    wt.made = listener != 0;
    wt.started = true;
    wgf_core_priv_cond_broadcast(&wt.ready);
    wgf_core_priv_mutex_unlock(&wt.lock);
    for (;;) {
        bool stopping;
        echo(listener, &ended);
        wgf_core_priv_mutex_lock(&wt.lock);
        wt.ended = ended;
        stopping = wt.stopping || listener == 0;
        wgf_core_priv_mutex_unlock(&wt.lock);
        if (stopping) break;
        wgf_core_priv_os_sleep(0.002);
    }
    if (listener != 0) wgf_net_listener_destroy(listener);
}

bool wgf_net_echo_wt_start(int port, const char *certificate_path, const char *key_path)
{
    bool made;
    memset(&wt, 0, sizeof(wt));
    wgf_core_priv_mutex_init(&wt.lock);
    wgf_core_priv_cond_init(&wt.ready);
    wt.port = port;
    wt.certificate = certificate_path;
    wt.key = key_path;
    if (!wgf_core_priv_thread_create(&wt.thread, wt_run, NULL)) return false;
    wgf_core_priv_mutex_lock(&wt.lock);
    while (!wt.started) wgf_core_priv_cond_wait(&wt.ready, &wt.lock);
    made = wt.made;
    wgf_core_priv_mutex_unlock(&wt.lock);
    if (!made) wgf_core_priv_thread_join(&wt.thread);
    return made;
}

void wgf_net_echo_wt_stop(void)
{
    wgf_core_priv_mutex_lock(&wt.lock);
    wt.stopping = true;
    wgf_core_priv_mutex_unlock(&wt.lock);
    wgf_core_priv_thread_join(&wt.thread);
}

int wgf_net_echo_wt_disconnects(void)
{
    int now;
    wgf_core_priv_mutex_lock(&wt.lock);
    now = wt.ended;
    wgf_core_priv_mutex_unlock(&wt.lock);
    return now;
}

/* ---- the program ------------------------------------------------------------------------- */

#if !defined(WGF_NET_ECHO_LIBRARY)

static bool readable(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) return false;
    fclose(file);
    return true;
}

/* The certificate and key, where none is named: $WGF_ECHO_CERT's and $WGF_ECHO_KEY's, else the
 * test certificate beside the program. False without either. */
static bool find_certificate(char *certificate, char *key, size_t size)
{
    char dir[1024];
    const char *cert_path = getenv("WGF_ECHO_CERT"), *key_path = getenv("WGF_ECHO_KEY");
    if (cert_path != NULL && cert_path[0] != '\0' && key_path != NULL && key_path[0] != '\0') {
        wgf_core_priv_format(certificate, size, "%s", cert_path);
        wgf_core_priv_format(key, size, "%s", key_path);
        if (readable(certificate) && readable(key)) return true;
        fprintf(stderr, "wgf-echo: WGF_ECHO_CERT or WGF_ECHO_KEY names a file that can't be read\n");
    }
    if (!wgf_core_priv_os_executable_dir(dir, sizeof(dir))) return false;
    wgf_core_priv_format(certificate, size, "%s/wgf-echo-cert.pem", dir);
    wgf_core_priv_format(key, size, "%s/wgf-echo-key.pem", dir);
    return readable(certificate) && readable(key);
}

/* "wgf-echo: certificate PATH, SHA-256 HASH", the hash a client pins it by (wgf_webtransport_create). */
static void print_certificate(const char *path)
{
#if defined(WGF_NET_ECHO_WEBTRANSPORT)
    uint8_t *der = NULL, digest[WTF_CERT_SHA256_SIZE];
    size_t length = 0, i;
    if (wtf_cert_load_der_from_file(path, &der, &length) != WTF_SUCCESS) return;
    if (wtf_cert_sha256(der, length, digest)) {
        printf("wgf-echo: certificate %s, SHA-256 ", path);
        for (i = 0; i < WTF_CERT_SHA256_SIZE; i++) printf("%s%02x", i > 0 ? ":" : "", digest[i]);
        printf("\n");
    }
    free(der);
#else
    (void)path;
#endif
}

static struct {
    wgf_core_priv_mutex_t lock;
    bool ended;
} input;

/* --stdin's watch: its standard input read to its end. */
static void watch_input(void *argument)
{
    (void)argument;
    while (getchar() != EOF) {
    }
    wgf_core_priv_mutex_lock(&input.lock);
    input.ended = true;
    wgf_core_priv_mutex_unlock(&input.lock);
}

int main(int argc, char **argv)
{
    char found_certificate[1200], found_key[1200];
    const char *certificate = NULL, *key = NULL;
    wgf_net_listener_t websocket, webtransport = 0;
    wgf_core_priv_thread_t watcher;
    int port = 0, i;
    bool until_stdin = false, wss = false;
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--stdin") == 0) until_stdin = true;
        else if (strcmp(argv[i], "--wss") == 0) wss = true;
        else if (i + 1 >= argc) break;
        else if (strcmp(argv[i], "--port") == 0) port = atoi(argv[++i]);
        else if (strcmp(argv[i], "--cert") == 0) certificate = argv[++i];
        else if (strcmp(argv[i], "--key") == 0) key = argv[++i];
    }
    if ((certificate == NULL || key == NULL) &&
        find_certificate(found_certificate, found_key, sizeof(found_certificate))) {
        certificate = found_certificate;
        key = found_key;
    }
    websocket = wgf_net_listener_create_websocket(port, wss ? certificate : NULL, wss ? key : NULL);
    if (websocket == 0) {
        fprintf(stderr, "wgf-echo: port %d couldn't be listened on\n", port);
        return 1;
    }
    port = wgf_net_listener_get_port(websocket);
    if (certificate != NULL) webtransport = wgf_net_listener_create_webtransport(port, certificate, key);
    if (webtransport != 0) {
        printf("wgf-echo: %s://127.0.0.1:%d/ https://127.0.0.1:%d/\n", wss ? "wss" : "ws", port, port);
        print_certificate(certificate);
    } else {
        printf("wgf-echo: %s://127.0.0.1:%d/ none\n", wss && certificate != NULL ? "wss" : "ws", port);
    }
    fflush(stdout);
    wgf_core_priv_mutex_init(&input.lock);
    if (until_stdin && !wgf_core_priv_thread_create(&watcher, watch_input, NULL)) return 1;
    for (;;) { /* until it is stopped, or its standard input ends */
        bool ended;
        echo(websocket, NULL);
        echo(webtransport, NULL);
        wgf_core_priv_mutex_lock(&input.lock);
        ended = input.ended;
        wgf_core_priv_mutex_unlock(&input.lock);
        if (ended) break;
        wgf_core_priv_os_sleep(0.002);
    }
    wgf_net_listener_destroy(webtransport);
    wgf_net_listener_destroy(websocket);
    return 0;
}

#endif
