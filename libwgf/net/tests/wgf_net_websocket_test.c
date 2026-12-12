#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET socket_t;
typedef int socklen_t_;
#define close_socket closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int socket_t;
typedef socklen_t socklen_t_;
#define close_socket close
#define INVALID_SOCKET (-1)
#include <signal.h>
#endif

#include "wgf_core_os_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_priv.h"
#include "wgf_core_thread_priv.h"
#include "wgf_net_websocket_key_priv.h"
#include "wgf_net_websocket_native_priv.h"
#include "wgf_websocket.h"

/* WebSockets, natively (wgf_websocket.h), to a host of this test's own on 127.0.0.1, which makes
 * the protocol's other side: opened and closed from either end, with why; text and bytes each
 * way, of each length a frame has its own form for; a message in several frames with a ping
 * between them, its pong as the ping was; a host that isn't a WebSocket's, or proves itself
 * wrongly; one that breaks the protocol; one lost; one destroyed as it connects, and while it is
 * open, with what it sent before still sent; and the URLs refused. The key's answer is the
 * protocol's own example. Skipped (77) where the system doesn't have a client. */

static int failures;

#define CHECK(x)                                                                                                     \
    do {                                                                                                             \
        if (!(x)) {                                                                                                  \
            printf("FAIL: %s:%d: %s\n", __FILE__, __LINE__, #x);                                                    \
            failures++;                                                                                              \
        }                                                                                                            \
    } while (0)

/* ----------------------------------------------------------------- the server ---- */

static socket_t listening = INVALID_SOCKET;
static int port;
static wgf_core_priv_mutex_t lock; /* over what the server's thread and the test both read */
static bool stopping;

static bool is_stopping(void)
{
    bool now;
    wgf_core_priv_mutex_lock(&lock);
    now = stopping;
    wgf_core_priv_mutex_unlock(&lock);
    return now;
}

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

/* A frame, as a host sends one: unmasked; `first` its first byte (whether it is a message's last,
 * and its kind). */
static bool frame(socket_t client, int first, const void *data, size_t size)
{
    unsigned char head[10];
    size_t count = 2, i;
    head[0] = (unsigned char)first;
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

/* A client's frame: its kind, its bytes (the caller's to free); -1 once there isn't one, or for one
 * that isn't masked, as a client's must be. */
static int client_frame(socket_t client, unsigned char **data, size_t *size)
{
    unsigned char head[2], more[8], mask[4];
    unsigned long long length;
    size_t i;
    *data = NULL;
    if (!take(client, head, 2) || !(head[1] & 0x80) || !(head[0] & 0x80)) return -1;
    length = head[1] & 0x7F;
    if (length >= 126) {
        const size_t bytes = length == 126 ? 2 : 8;
        if (!take(client, more, bytes)) return -1;
        for (length = 0, i = 0; i < bytes; i++) length = length << 8 | more[i];
    }
    *size = (size_t)length;
    *data = (unsigned char *)malloc(*size + 1);
    if (!take(client, mask, 4) || !take(client, *data, *size)) {
        free(*data);
        *data = NULL;
        return -1;
    }
    for (i = 0; i < *size; i++) (*data)[i] ^= mask[i & 3];
    (*data)[*size] = '\0';
    return head[0] & 0x0F;
}

static char last_text[64]; /* the last a host's read of a client's, and its last close: under the lock */
static int last_close;

static void noted(int kind, const unsigned char *data, size_t size)
{
    wgf_core_priv_mutex_lock(&lock);
    if (kind == 8) last_close = size >= 2 ? data[0] << 8 | data[1] : 1005;
    else snprintf(last_text, sizeof(last_text), "%s", (const char *)data);
    wgf_core_priv_mutex_unlock(&lock);
}

/* One connection: opened as a WebSocket, then as its path says. */
static void serve_one(void *arg)
{
    const socket_t client = *(socket_t *)arg;
    char request[4096] = "", key[64] = "", accept[32], reply[256];
    const char *path, *at;
    unsigned char *data;
    size_t size, got = 0;
    int kind;
    free(arg);
    while (strstr(request, "\r\n\r\n") == NULL && got < sizeof(request) - 1) {
        const int count = (int)recv(client, request + got, 1, 0); /* a byte at a time: a frame may follow */
        if (count <= 0) goto closed;
        got += (size_t)count;
        request[got] = '\0';
    }
    path = strchr(request, ' ') != NULL ? strchr(request, ' ') + 1 : "";
    at = strstr(request, "Sec-WebSocket-Key: ");
    if (strncmp(path, "/slow ", 6) == 0) wgf_core_priv_os_sleep(0.5);
    if (strncmp(path, "/silent ", 8) == 0) { /* never answers */
        wgf_core_priv_os_sleep(3.0);
        goto closed;
    }
    if (at == NULL || strncmp(path, "/none ", 6) == 0) {
        at = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        send_all(client, at, strlen(at));
        goto closed;
    }
    sscanf(at + 19, "%63[^\r]", key);
    wgf_net_priv_ws_accept_of(strncmp(path, "/wrong ", 7) == 0 ? "another" : key, accept);
    snprintf(reply, sizeof(reply),
             "HTTP/1.1 101 Switching Protocols\r\nupgrade: WebSocket\r\nConnection: Upgrade\r\n"
             "Sec-WebSocket-Accept: %s\r\n\r\n",
             accept);
    send_all(client, reply, strlen(reply));
    if (strncmp(path, "/pieces ", 8) == 0) { /* right behind the answer */
        frame(client, 0x01, "one ", 4);
        frame(client, 0x89, "ping", 4);
        frame(client, 0x00, "two ", 4);
        frame(client, 0x80, "three", 5);
        kind = client_frame(client, &data, &size);
        frame(client, 0x81, kind == 10 ? "ponged" : "not", kind == 10 ? 6 : 3);
        frame(client, 0x81, size == 4 && data != NULL ? (const char *)data : "none", 4);
        free(data);
    } else if (strncmp(path, "/ends ", 6) == 0) {
        frame(client, 0x81, "last", 4);
        frame(client, 0x88, "\x0f\xa2" "enough", 8); /* 4002 */
    } else if (strncmp(path, "/breaks ", 8) == 0) {
        frame(client, 0x83, "?", 1); /* a kind there isn't */
    } else if (strncmp(path, "/lost ", 6) == 0) {
        send_all(client, "\x81\x10half", 6);
        goto closed;
    } else if (strncmp(path, "/query?a=1 ", 11) == 0) {
        frame(client, 0x81, "a=1", 3);
    }
    while ((kind = client_frame(client, &data, &size)) >= 0) { /* an echo, until it closes */
        noted(kind, data, size);
        if (kind == 1 || kind == 2) frame(client, 0x80 | kind, data, size);
        if (kind == 8) frame(client, 0x88, data, size >= 2 ? 2 : 0);
        free(data);
        if (kind == 8) break;
    }
closed:
    close_socket(client);
}

/* Each connection on a thread of its own, so a slow one doesn't hold the others. */
static void serve(void *unused)
{
    (void)unused;
    for (;;) {
        const socket_t client = accept(listening, NULL, NULL);
        wgf_core_priv_thread_t thread;
        socket_t *given;
        if (client == INVALID_SOCKET || is_stopping()) {
            if (client != INVALID_SOCKET) close_socket(client);
            return;
        }
        given = (socket_t *)malloc(sizeof(*given));
        if (given == NULL) return;
        *given = client;
        if (wgf_core_priv_thread_create(&thread, serve_one, given)) wgf_core_priv_thread_detach(&thread);
    }
}

static bool start_server(void)
{
    struct sockaddr_in address;
    socklen_t_ size = sizeof(address);
#if defined(_WIN32)
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
#endif
    listening = socket(AF_INET, SOCK_STREAM, 0);
    if (listening == INVALID_SOCKET) return false;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0; /* any free port */
    if (bind(listening, (struct sockaddr *)&address, sizeof(address)) != 0 || listen(listening, 8) != 0 ||
        getsockname(listening, (struct sockaddr *)&address, &size) != 0) {
        return false;
    }
    port = ntohs(address.sin_port);
    return true;
}

/* A connection of its own wakes the server's accept, which then sees `stopping`. */
static void stop_server(wgf_core_priv_thread_t *thread)
{
    struct sockaddr_in address;
    const socket_t wake = socket(AF_INET, SOCK_STREAM, 0);
    wgf_core_priv_mutex_lock(&lock);
    stopping = true;
    wgf_core_priv_mutex_unlock(&lock);
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons((unsigned short)port);
    connect(wake, (struct sockaddr *)&address, sizeof(address));
    wgf_core_priv_thread_join(thread);
    close_socket(wake);
    close_socket(listening);
}

/* ------------------------------------------------------------------ the tests ---- */

static char host[128];

static wgf_websocket_t connect_to(const char *path)
{
    char url[256];
    snprintf(url, sizeof(url), "%s%s", host, path);
    return wgf_websocket_create(url);
}

/* Updates until `status`, or a message where that is NONE: whether it came. */
static bool wait_for(wgf_websocket_t websocket, wgf_websocket_status_t status)
{
    int i;
    for (i = 0; i < 1000; i++) {
        wgf_core_priv_part_update(0.0f);
        if (status == WGF_WEBSOCKET_STATUS_NONE ? wgf_websocket_get_message_count(websocket) > 0
                                                : wgf_websocket_get_status(websocket) == status) {
            return true;
        }
        wgf_core_priv_os_sleep(0.005);
    }
    return false;
}

static bool next_is(wgf_websocket_t websocket, const char *text)
{
    return wait_for(websocket, WGF_WEBSOCKET_STATUS_NONE) && wgf_websocket_pop_message(websocket) &&
           wgf_websocket_is_text(websocket) && strcmp(wgf_websocket_get_text(websocket), text) == 0;
}

static bool noted_is(const char *text, int close)
{
    int i;
    for (i = 0; i < 400; i++) {
        bool is;
        wgf_core_priv_mutex_lock(&lock);
        is = strcmp(last_text, text) == 0 && last_close == close;
        wgf_core_priv_mutex_unlock(&lock);
        if (is) return true;
        wgf_core_priv_os_sleep(0.005);
    }
    return false;
}

int main(void)
{
    static const int sizes[] = {0, 1, 125, 126, 127, 65535, 65536, 300000};
    wgf_core_priv_thread_t server;
    wgf_websocket_t socket, other;
    char accept[32];
    unsigned char *bytes;
    size_t i;
    int k;
    wgf_net_priv_ws_accept_of("dGhlIHNhbXBsZSBub25jZQ==", accept); /* RFC 6455's, section 1.3 */
    CHECK(strcmp(accept, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") == 0);
#if !defined(_WIN32)
    signal(SIGPIPE, SIG_IGN);
#endif
    wgf_core_priv_mutex_init(&lock);
    if (!start_server() || !wgf_core_priv_thread_create(&server, serve, NULL)) {
        printf("wgf_net_websocket_test: SKIP (a server couldn't be started on 127.0.0.1)\n");
        return 77;
    }
    snprintf(host, sizeof(host), "ws://127.0.0.1:%d", port);
    wgf_core_priv_init();

    /* opened: nothing before an update */
    socket = connect_to("/echo");
    CHECK(socket != 0 && wgf_websocket_get_status(socket) == WGF_WEBSOCKET_STATUS_CONNECTING);
    CHECK(!wgf_websocket_send_text(socket, "early") && wgf_websocket_get_close_code(socket) == 0);
    if (!wait_for(socket, WGF_WEBSOCKET_STATUS_OPEN)) {
        const bool without = strstr(wgf_websocket_get_close_reason(socket), "libcurl isn't installed") != NULL ||
                             strstr(wgf_websocket_get_close_reason(socket), "without an activity") != NULL ||
                             strstr(wgf_websocket_get_close_reason(socket), "on this system") != NULL;
        printf("wgf_net_websocket_test: %s (%s)\n", without ? "SKIP" : "FAIL", wgf_websocket_get_close_reason(socket));
        return without ? 77 : 1;
    }

    /* text and bytes, each back as it was sent, and in order */
    CHECK(!wgf_websocket_pop_message(socket) && wgf_websocket_get_data(socket) == NULL &&
          wgf_websocket_get_text(socket)[0] == '\0' && !wgf_websocket_is_text(socket));
    CHECK(wgf_websocket_send_text(socket, "h\xc3\xa9llo") && wgf_websocket_send_text(socket, "two"));
    CHECK(next_is(socket, "h\xc3\xa9llo") && next_is(socket, "two"));
    CHECK(!wgf_websocket_pop_message(socket) && wgf_websocket_get_data_size(socket) == 0);
    bytes = (unsigned char *)malloc(300000);
    for (i = 0; i < 300000; i++) bytes[i] = (unsigned char)(i * 7 + i / 251);
    for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CHECK(wgf_websocket_send_data(socket, bytes, sizes[i]));
        CHECK(wait_for(socket, WGF_WEBSOCKET_STATUS_NONE) && wgf_websocket_get_message_count(socket) == 1 &&
              wgf_websocket_pop_message(socket) && !wgf_websocket_is_text(socket));
        CHECK(wgf_websocket_get_data_size(socket) == sizes[i] &&
              memcmp(wgf_websocket_get_data(socket), bytes, (size_t)sizes[i]) == 0);
    }
    CHECK(!wgf_websocket_send_text(socket, NULL) && !wgf_websocket_send_data(socket, NULL, 3) &&
          !wgf_websocket_send_data(socket, bytes, -1));
    free(bytes);

    /* destroyed: what was sent before is still sent, then the close */
    CHECK(wgf_websocket_send_text(socket, "goodbye") && wgf_websocket_destroy(socket));
    CHECK(wgf_websocket_get_status(socket) == WGF_WEBSOCKET_STATUS_NONE && !wgf_websocket_destroy(socket));
    CHECK(noted_is("goodbye", 1000));

    /* a message in pieces, a ping among them; a path with a query */
    socket = connect_to("/pieces");
    CHECK(next_is(socket, "one two three") && next_is(socket, "ponged") && next_is(socket, "ping"));
    wgf_websocket_destroy(socket);
    socket = connect_to("/query?a=1");
    CHECK(next_is(socket, "a=1"));
    wgf_websocket_destroy(socket);

    /* closed by its host: why, and the message before it still there */
    socket = connect_to("/ends");
    CHECK(wait_for(socket, WGF_WEBSOCKET_STATUS_CLOSED) && wgf_websocket_get_close_code(socket) == 4002 &&
          strcmp(wgf_websocket_get_close_reason(socket), "enough") == 0);
    CHECK(!wgf_websocket_send_text(socket, "late") && next_is(socket, "last"));
    wgf_websocket_destroy(socket);

    /* not a WebSocket's host; one that answers with another key's; one that breaks the protocol; lost */
    socket = connect_to("/none");
    CHECK(wait_for(socket, WGF_WEBSOCKET_STATUS_CLOSED) && wgf_websocket_get_close_code(socket) == 1006 &&
          strstr(wgf_websocket_get_close_reason(socket), "404") != NULL);
    wgf_websocket_destroy(socket);
    socket = connect_to("/wrong");
    CHECK(wait_for(socket, WGF_WEBSOCKET_STATUS_CLOSED) && wgf_websocket_get_close_code(socket) == 1006);
    wgf_websocket_destroy(socket);
    socket = connect_to("/breaks");
    CHECK(wait_for(socket, WGF_WEBSOCKET_STATUS_CLOSED) && wgf_websocket_get_message_count(socket) == 0);
    wgf_websocket_destroy(socket);
    socket = connect_to("/lost");
    CHECK(wait_for(socket, WGF_WEBSOCKET_STATUS_CLOSED) && wgf_websocket_get_close_code(socket) == 1006 &&
          wgf_websocket_get_message_count(socket) == 0);
    wgf_websocket_destroy(socket);
    wgf_net_priv_ws_open_ms = 500; /* a host that never answers: given up, here after half a second */
    socket = connect_to("/silent");
    CHECK(wait_for(socket, WGF_WEBSOCKET_STATUS_CLOSED) && wgf_websocket_get_close_code(socket) == 1006 &&
          strstr(wgf_websocket_get_close_reason(socket), "didn't answer within") != NULL);
    wgf_websocket_destroy(socket);
    wgf_net_priv_ws_open_ms = 15000;

    /* let go of as it connects; two at once, apart */
    socket = connect_to("/slow");
    wgf_core_priv_part_update(0.0f);
    CHECK(wgf_websocket_destroy(socket));
    socket = connect_to("/echo");
    other = connect_to("/echo");
    CHECK(wait_for(socket, WGF_WEBSOCKET_STATUS_OPEN) && wait_for(other, WGF_WEBSOCKET_STATUS_OPEN));
    wgf_websocket_send_text(socket, "mine");
    wgf_websocket_send_text(other, "theirs");
    CHECK(next_is(other, "theirs") && next_is(socket, "mine") && wgf_websocket_get_message_count(other) == 0);
    wgf_websocket_destroy(other);

    /* refused: 0 */
    for (k = 0; k < 10; k++) {
        static const char *const bad[] = {NULL,          "",            "http://a/", "ws://",          "ws://a b/",
                                          "ws://a/#top", "ws://a:0/",   "ws://a:x/", "ws://a:70000/",  "ws://me@a/"};
        CHECK(wgf_websocket_create(bad[k]) == 0);
    }

    /* a port nothing listens on; the library stopped with one open */
    stop_server(&server);
    other = connect_to("/echo");
    CHECK(wait_for(other, WGF_WEBSOCKET_STATUS_CLOSED) && wgf_websocket_get_close_code(other) == 1006 &&
          wgf_websocket_get_close_reason(other)[0] != '\0');
    CHECK(wgf_websocket_get_status(socket) == WGF_WEBSOCKET_STATUS_OPEN);
    wgf_core_priv_shutdown();
    CHECK(wgf_websocket_get_status(socket) == WGF_WEBSOCKET_STATUS_NONE);
    wgf_core_priv_os_sleep(1.5); /* its threads end on their own */
    printf("wgf_net_websocket_test: %s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
