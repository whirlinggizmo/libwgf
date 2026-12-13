/* wgf-echo, the test server for libwgf's network calls: WebSocket on a TCP port and WebTransport on
 * the UDP port of the same number. Staged in bin/<os>-<cpu>/ (libwgf/net/CMakeLists.txt), for
 * libwgf's checks, and a binding's or a game's own.
 *
 *     wgf-echo [--port N] [--host ADDRESS] [--cert cert.pem --key key.pem] [--stdin]
 *
 * The WebSocket listens on ADDRESS (default 127.0.0.1; 0.0.0.0 for every address, as a phone or
 * another machine requires), WebTransport on every address. Its certificate, WebTransport's: --cert
 * and --key; else the files $WGF_ECHO_CERT and $WGF_ECHO_KEY name (a certificate a browser trusts,
 * from mkcert, say: then a client doesn't pin it); else the test certificate beside it
 * (wgf-echo-cert.pem and -key.pem, which a client pins by its hash). It prints a line, "wgf-echo: ws://ADDRESS:N/
 * https://ADDRESS:N/" (the second "none" without a certificate, MsQuic, or libwtf), then
 * "wgf-echo: certificate PATH, SHA-256 HASH" where it has one, and serves until it is stopped
 * (Ctrl-C), or with --stdin until its standard input ends, as a check that starts it requires.
 *
 * - WebSocket: a message back as it came, text as text and bytes as bytes; the text "close" ends
 *   it with 4000 and "bye"; a ping answered; a close returned.
 * - WebTransport (libwtf directly, wgf_net_echo.h): datagrams back; the client's messages' stream's
 *   bytes back on the server's own, so its messages come back framed as sent; a datagram "close"
 *   ends the session with 7 and "bye".
 *
 * Built as its own program for the browser's checks (tools/check_features.py), and into the
 * native WebTransport test (wgf_net_webtransport_test.c), with WGF_NET_ECHO_LIBRARY. */

#include "wgf_net_echo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_core_format_priv.h"
#include "wgf_core_os_priv.h"
#include "wgf_core_thread_priv.h"
#include "wgf_net_quic_priv.h"

#if defined(WGF_NET_ECHO_WEBTRANSPORT)
#include "cert.h"
#include "wtf.h"
#endif

/* ---- WebTransport ------------------------------------------------------------------- */

static wgf_core_priv_mutex_t wt_lock;
static int wt_disconnects;

#if defined(WGF_NET_ECHO_WEBTRANSPORT)
static wtf_stream_t *echo_stream; /* one session at a time */
static wtf_context_t *wt_context;
static wtf_server_t *wt_server;

static void on_echo_stream(const wtf_stream_event_t *event)
{
    wtf_stream_t *out;
    uint32_t i;
    if (event->type != WTF_STREAM_EVENT_DATA_RECEIVED) return;
    wgf_core_priv_mutex_lock(&wt_lock);
    out = echo_stream;
    for (i = 0; out != NULL && i < event->data_received.buffer_count; i++) {
        wtf_stream_send_copy(out, event->data_received.buffers[i].data, event->data_received.buffers[i].length, false);
    }
    wgf_core_priv_mutex_unlock(&wt_lock);
}

static void on_ignored_stream(const wtf_stream_event_t *event)
{
    (void)event;
}

static void on_echo_session(const wtf_session_event_t *event)
{
    switch (event->type) {
        case WTF_SESSION_EVENT_CONNECTED: {
            wtf_stream_t *stream = NULL;
            wtf_session_create_stream(event->session, WTF_STREAM_UNIDIRECTIONAL, on_ignored_stream, NULL, &stream);
            wgf_core_priv_mutex_lock(&wt_lock);
            echo_stream = stream;
            wgf_core_priv_mutex_unlock(&wt_lock);
            break;
        }
        case WTF_SESSION_EVENT_STREAM_OPENED: { /* raised for its own stream too: a client's id is even */
            uint64_t id = 0;
            const bool clients = wtf_stream_get_id(event->stream_opened.stream, &id) == WTF_SUCCESS && (id & 1u) == 0;
            wtf_stream_set_callback(event->stream_opened.stream, clients ? on_echo_stream : on_ignored_stream);
            break;
        }
        case WTF_SESSION_EVENT_DATAGRAM_RECEIVED:
            if (event->datagram_received.length == 5 && memcmp(event->datagram_received.data, "close", 5) == 0) {
                wtf_session_close(event->session, 7, "bye");
            } else {
                wtf_session_send_datagram_copy(event->session, event->datagram_received.data,
                                               event->datagram_received.length);
            }
            break;
        case WTF_SESSION_EVENT_DISCONNECTED:
            wgf_core_priv_mutex_lock(&wt_lock);
            if (echo_stream != NULL) wtf_stream_unref(echo_stream);
            echo_stream = NULL;
            wt_disconnects++;
            wgf_core_priv_mutex_unlock(&wt_lock);
            break;
        default:
            break;
    }
}

static wtf_connection_decision_t on_echo_request(const wtf_connection_request_t *request,
                                                 wtf_connection_response_t *response, void *user_context)
{
    (void)request;
    (void)response;
    (void)user_context;
    return WTF_CONNECTION_ACCEPT;
}
#endif

bool wgf_net_echo_wt_start(int port, const char *certificate_path, const char *key_path)
{
#if defined(WGF_NET_ECHO_WEBTRANSPORT)
    wtf_context_config_t context_config;
    wtf_certificate_config_t certificate;
    wtf_server_config_t config;
    wgf_core_priv_mutex_init(&wt_lock);
    if (wgf_net_priv_quic_why()[0] != '\0') return false;
    memset(&context_config, 0, sizeof(context_config));
    if (wtf_context_create(&context_config, &wt_context) != WTF_SUCCESS) return false;
    memset(&certificate, 0, sizeof(certificate));
    certificate.cert_type = WTF_CERT_TYPE_FILE;
    certificate.cert_data.file.cert_path = certificate_path;
    certificate.cert_data.file.key_path = key_path;
    memset(&config, 0, sizeof(config));
    config.port = (uint16_t)port;
    config.cert_config = &certificate;
    config.max_sessions_per_connection = 1;
    config.max_streams_per_session = 16;
    config.idle_timeout_ms = 30000;
    config.handshake_timeout_ms = 10000;
    config.connection_validator = on_echo_request;
    config.session_callback = on_echo_session;
    return wtf_server_create(wt_context, &config, &wt_server) == WTF_SUCCESS &&
           wtf_server_start(wt_server) == WTF_SUCCESS;
#else
    (void)port;
    (void)certificate_path;
    (void)key_path;
    return false;
#endif
}

void wgf_net_echo_wt_stop(void)
{
#if defined(WGF_NET_ECHO_WEBTRANSPORT)
    if (wt_server != NULL) {
        wtf_server_stop(wt_server);
        wtf_server_destroy(wt_server);
        wt_server = NULL;
    }
#endif
}

int wgf_net_echo_wt_disconnects(void)
{
    int now;
    wgf_core_priv_mutex_lock(&wt_lock);
    now = wt_disconnects;
    wgf_core_priv_mutex_unlock(&wt_lock);
    return now;
}

/* ---- WebSocket, and the program ----------------------------------------------------- */

#if !defined(WGF_NET_ECHO_LIBRARY)

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET socket_t;
#define close_socket closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int socket_t;
#define close_socket close
#define INVALID_SOCKET (-1)
#endif

#include "wgf_net_websocket_key_priv.h"

static bool send_all(socket_t client, const void *data, size_t size)
{
    const char *at = (const char *)data;
    while (size > 0) {
        const int count = (int)send(client, at, (int)size, 0);
        if (count <= 0) return false;
        at += count;
        size -= (size_t)count;
    }
    return true;
}

static bool take(socket_t client, void *out, size_t size)
{
    char *at = (char *)out;
    while (size > 0) {
        const int count = (int)recv(client, at, (int)size, 0);
        if (count <= 0) return false;
        at += count;
        size -= (size_t)count;
    }
    return true;
}

/* A frame, as a host sends one: unmasked, final. */
static bool frame(socket_t client, int opcode, const void *data, size_t size)
{
    unsigned char head[10];
    size_t count = 2, i;
    head[0] = (unsigned char)(0x80 | opcode);
    if (size < 126) {
        head[1] = (unsigned char)size;
    } else if (size < 65536) {
        head[1] = 126;
        head[2] = (unsigned char)(size >> 8);
        head[3] = (unsigned char)size;
        count = 4;
    } else {
        head[1] = 127;
        for (i = 0; i < 8; i++) head[2 + i] = (unsigned char)((unsigned long long)size >> (56 - 8 * i));
        count = 10;
    }
    return send_all(client, head, count) && send_all(client, data, size);
}

/* A client's frame, unmasked: its opcode, its bytes (the caller's to free); -1 once there isn't one. */
static int client_frame(socket_t client, unsigned char **data, size_t *size)
{
    unsigned char head[2], more[8], mask[4];
    unsigned long long length;
    size_t i;
    *data = NULL;
    if (!take(client, head, 2) || !(head[1] & 0x80)) return -1;
    length = head[1] & 0x7F;
    if (length >= 126) {
        const size_t bytes = length == 126 ? 2 : 8;
        if (!take(client, more, bytes)) return -1;
        for (length = 0, i = 0; i < bytes; i++) length = length << 8 | more[i];
    }
    if (length > 64u * 1024u * 1024u) return -1;
    *size = (size_t)length;
    *data = (unsigned char *)malloc(*size + 1);
    if (*data == NULL || !take(client, mask, 4) || !take(client, *data, *size)) {
        free(*data);
        *data = NULL;
        return -1;
    }
    for (i = 0; i < *size; i++) (*data)[i] ^= mask[i & 3];
    (*data)[*size] = '\0';
    return head[0] & 0x0F;
}

/* A request header's value, its name matched without regard to case, as HTTP's are (a browser
 * sends "Sec-WebSocket-Key", Node "sec-websocket-key"), spaces after the colon skipped: copied
 * into out. False where the request doesn't have it, or it doesn't fit. */
static bool header_value(const char *request, const char *name, char *out, size_t size)
{
    const size_t name_length = strlen(name);
    const char *line = strstr(request, "\r\n");
    while (line != NULL && line[2] != '\r' && line[2] != '\0') {
        const char *field = line + 2;
        size_t i = 0, n;
        while (i < name_length && field[i] != '\0' &&
               (field[i] | 0x20) == (name[i] | 0x20)) i++; /* ASCII letters, '-' unchanged */
        if (i == name_length && field[i] == ':') {
            field += i + 1;
            while (*field == ' ' || *field == '\t') field++;
            n = strcspn(field, "\r\n");
            while (n > 0 && (field[n - 1] == ' ' || field[n - 1] == '\t')) n--;
            if (n >= size) return false;
            memcpy(out, field, n);
            out[n] = '\0';
            return true;
        }
        line = strstr(field, "\r\n");
    }
    return false;
}

/* One connection: its opening, then messages back until it closes. Fragmented messages aren't
 * joined: a browser's and libwgf's are one frame each. */
static void serve(void *argument)
{
    const socket_t client = (socket_t)(size_t)argument;
    char request[4096], accept[32], reply[160], key[64];
    size_t have = 0;
    for (;;) {
        const int count = (int)recv(client, request + have, (int)(sizeof(request) - 1 - have), 0);
        if (count <= 0) goto done;
        have += (size_t)count;
        request[have] = '\0';
        if (strstr(request, "\r\n\r\n") != NULL) break;
        if (have == sizeof(request) - 1) goto done;
    }
    if (!header_value(request, "Sec-WebSocket-Key", key, sizeof(key))) goto done;
    wgf_net_priv_ws_accept_of(key, accept);
    snprintf(reply, sizeof(reply),
             "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
             "Sec-WebSocket-Accept: %s\r\n\r\n",
             accept);
    if (!send_all(client, reply, strlen(reply))) goto done;
    for (;;) {
        unsigned char *data;
        size_t size;
        const int opcode = client_frame(client, &data, &size);
        bool ok = true;
        if (opcode < 0) break;
        if (opcode == 1 && size == 5 && memcmp(data, "close", 5) == 0) {
            static const unsigned char bye[] = {0x0F, 0xA0, 'b', 'y', 'e'}; /* 4000 */
            frame(client, 8, bye, sizeof(bye));
            free(data);
            break;
        }
        if (opcode == 1 || opcode == 2) ok = frame(client, opcode, data, size);
        else if (opcode == 9) ok = frame(client, 10, data, size);
        else if (opcode == 8) {
            frame(client, 8, data, size);
            free(data);
            break;
        }
        free(data);
        if (!ok) break;
    }
done:
    close_socket(client);
}

static void accept_loop(void *argument)
{
    const socket_t listening = (socket_t)(size_t)argument;
    for (;;) {
        wgf_core_priv_thread_t thread;
        const socket_t client = accept(listening, NULL, NULL);
        if (client == INVALID_SOCKET) return;
        if (!wgf_core_priv_thread_create(&thread, serve, (void *)(size_t)client)) close_socket(client);
    }
}

static bool readable(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) return false;
    fclose(file);
    return true;
}

/* The certificate and key WebTransport serves with, where none is named: $WGF_ECHO_CERT's and
 * $WGF_ECHO_KEY's, else the test certificate beside the program. False without either. */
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

int main(int argc, char **argv)
{
    char found_certificate[1200], found_key[1200];
    const char *certificate = NULL, *key = NULL, *host = "127.0.0.1";
    struct sockaddr_in address;
    socklen_t length = sizeof(address);
    wgf_core_priv_thread_t acceptor;
    socket_t listening;
    int port = 0, i;
    bool webtransport, until_stdin = false;
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--stdin") == 0) until_stdin = true;
        else if (i + 1 >= argc) break;
        else if (strcmp(argv[i], "--port") == 0) port = atoi(argv[++i]);
        else if (strcmp(argv[i], "--host") == 0) host = argv[++i];
        else if (strcmp(argv[i], "--cert") == 0) certificate = argv[++i];
        else if (strcmp(argv[i], "--key") == 0) key = argv[++i];
    }
#if defined(_WIN32)
    {
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;
    }
#else
    signal(SIGPIPE, SIG_IGN);
#endif
    if ((certificate == NULL || key == NULL) &&
        find_certificate(found_certificate, found_key, sizeof(found_certificate))) {
        certificate = found_certificate;
        key = found_key;
    }
    listening = socket(AF_INET, SOCK_STREAM, 0);
#if !defined(_WIN32) /* a port its last run left in TIME_WAIT listened on again at once (Windows's
                        SO_REUSEADDR would let two share it, so it isn't set there) */
    if (listening != INVALID_SOCKET) {
        const int on = 1;
        setsockopt(listening, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    }
#endif
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons((unsigned short)port);
    if (listening == INVALID_SOCKET || inet_pton(AF_INET, host, &address.sin_addr) != 1 ||
        bind(listening, (struct sockaddr *)&address, sizeof(address)) != 0 || listen(listening, 16) != 0 ||
        getsockname(listening, (struct sockaddr *)&address, &length) != 0) {
        fprintf(stderr, "wgf-echo: %s port %d couldn't be listened on\n", host, port);
        return 1;
    }
    port = ntohs(address.sin_port);
    webtransport = certificate != NULL && key != NULL && wgf_net_echo_wt_start(port, certificate, key);
    if (!wgf_core_priv_thread_create(&acceptor, accept_loop, (void *)(size_t)listening)) return 1;
    if (webtransport) printf("wgf-echo: ws://%s:%d/ https://%s:%d/\n", host, port, host, port);
    else printf("wgf-echo: ws://%s:%d/ none\n", host, port);
    if (webtransport) print_certificate(certificate);
    fflush(stdout);
    if (!until_stdin) {
        for (;;) wgf_core_priv_os_sleep(1.0); /* until it is stopped */
    }
    while (getchar() != EOF) {
    }
    wgf_net_echo_wt_stop();
    return 0;
}

#endif
