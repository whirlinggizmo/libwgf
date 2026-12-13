/* A network listener's WebSocket backend (wgf_net_listener_priv.h): a TCP port, its sessions on a
 * thread of its own, every socket non-blocking under one poll, so a slow client doesn't hold up
 * another or the program. The program's calls are queued for the thread, which a byte on a
 * loopback socket of its own wakes; what happens is queued for wgf_net.c's update.
 *
 * A connection's opening is read and its REQUEST queued (path, origin, address); the program's
 * accept writes the 101, its reject an HTTP status, and a request not answered in 5 seconds is
 * rejected (503). An open session's frames are read (a message's fragments joined, a client's
 * mask required, past 16 MB closed with 1009), pinged every 2 seconds for its round trip (smoothed
 * as TCP does, RFC 6298), and CLOSED, lost, after 10 seconds without a byte. With a certificate it
 * is wss://: each connection is TLS (deps/mbedtls), its encrypted bytes in buffers of their own
 * which mbedTLS reads and writes (never the socket), so it stays under the one poll. Linux and
 * Windows. */

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200112L /* clock_gettime, getaddrinfo's family */
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_core_format_priv.h"
#include "wgf_core_thread_priv.h"
#include "wgf_net_listener_priv.h"
#include "wgf_net_websocket_key_priv.h"

#include "mbedtls/pk.h"
#include "mbedtls/ssl.h"
#include "mbedtls/threading.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define BAD_SOCKET INVALID_SOCKET
#define close_socket closesocket
#define poll_sockets WSAPoll
#define SEND_FLAGS 0
static bool would_block(void)
{
    return WSAGetLastError() == WSAEWOULDBLOCK;
}
static double now_seconds(void)
{
    return (double)GetTickCount64() / 1000.0;
}
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
typedef int sock_t;
#define BAD_SOCKET (-1)
#define close_socket close
#define poll_sockets poll
#define SEND_FLAGS MSG_NOSIGNAL /* a client gone raises no SIGPIPE */
static bool would_block(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}
static double now_seconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
}
#endif

#define MESSAGE_MAX (16 * 1024 * 1024)
#define OPENING_MAX 8192
#define ANSWER_SECONDS 5.0
#define PING_SECONDS 2.0
#define SILENT_SECONDS 10.0
#define CLOSING_SECONDS 2.0

typedef struct buffer_t {
    unsigned char *data;
    size_t size, capacity;
} buffer_t;

typedef enum conn_state_t {
    CONN_OPENING = 1, /* its opening being read */
    CONN_REQUESTED,   /* its REQUEST queued, awaiting the program's answer */
    CONN_OPEN,
    CONN_CLOSING,  /* this end's close sent, the client's awaited */
    CONN_FLUSHING, /* its CLOSED queued: what is left sent, then the socket closed */
    CONN_DEAD
} conn_state_t;

typedef struct conn_t {
    uint32_t id;
    sock_t sock;
    conn_state_t state;
    buffer_t in, out;
    char accept[32];
    char address[64];
    buffer_t message; /* a fragmented message, joined */
    int message_opcode;
    double requested_at, heard_at, next_ping_at, ping_sent_at, deadline;
    bool ping_out;
    uint64_t ping_token;
    double srtt, rttvar, rtt_min; /* milliseconds; has_rtt once one is measured */
    bool has_rtt;
    uint64_t bytes_sent, bytes_received;
    int close_code;
    char close_reason[124];
    bool tls, handshaking; /* wss://: its TLS, and whether its handshake is under way */
    mbedtls_ssl_context ssl;
    buffer_t raw_in, raw_out; /* the encrypted bytes, from and to the socket */
    struct conn_t *next;
} conn_t;

typedef enum command_type_t { CMD_ACCEPT = 1, CMD_REJECT, CMD_SEND, CMD_CLOSE } command_type_t;

typedef struct command_t {
    command_type_t type;
    uint32_t id;
    unsigned char *data;
    int size;
    bool text;
    int code;
    char reason[124];
    struct command_t *next;
} command_t;

typedef struct queued_t {
    wgf_net_priv_listen_event_t event;
    struct queued_t *next;
} queued_t;

typedef struct websocket_listen_t {
    wgf_net_priv_listen_t base;
    sock_t listening, wake_in, wake_out;
    wgf_core_priv_thread_t thread;
    wgf_core_priv_mutex_t lock; /* over commands, events, stopping, and the connections' list and figures */
    command_t *commands, *commands_tail;
    queued_t *events, *events_tail;
    conn_t *conns;
    uint32_t next_id;
    uint64_t next_token;
    bool stopping;
    bool tls; /* wss://: its certificate, its key, and their configuration */
    mbedtls_ssl_config conf;
    mbedtls_x509_crt certificate;
    mbedtls_pk_context key;
} websocket_listen_t;

/* ---- buffers ------------------------------------------------------------------------ */

static bool buffer_add(buffer_t *buffer, const void *data, size_t size)
{
    if (buffer->size + size > buffer->capacity) {
        size_t capacity = buffer->capacity > 0 ? buffer->capacity : 4096;
        unsigned char *grown;
        while (capacity < buffer->size + size) capacity *= 2;
        grown = (unsigned char *)realloc(buffer->data, capacity);
        if (grown == NULL) return false;
        buffer->data = grown;
        buffer->capacity = capacity;
    }
    if (size > 0) memcpy(buffer->data + buffer->size, data, size);
    buffer->size += size;
    return true;
}

static void buffer_drop(buffer_t *buffer, size_t count)
{
    if (count >= buffer->size) {
        buffer->size = 0;
        return;
    }
    memmove(buffer->data, buffer->data + count, buffer->size - count);
    buffer->size -= count;
}

static void buffer_free(buffer_t *buffer)
{
    free(buffer->data);
    memset(buffer, 0, sizeof(*buffer));
}

/* ---- events, queued under the lock ------------------------------------------------- */

static void queue(websocket_listen_t *ws, wgf_net_priv_listen_event_t *event)
{
    queued_t *node = (queued_t *)calloc(1, sizeof(queued_t));
    if (node == NULL) {
        wgf_net_priv_listen_event_clear(event);
        return;
    }
    node->event = *event;
    wgf_core_priv_mutex_lock(&ws->lock);
    if (ws->events_tail != NULL) ws->events_tail->next = node;
    else ws->events = node;
    ws->events_tail = node;
    wgf_core_priv_mutex_unlock(&ws->lock);
}

static void queue_simple(websocket_listen_t *ws, conn_t *conn, wgf_net_event_type_t type)
{
    wgf_net_priv_listen_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = type;
    event.id = conn->id;
    queue(ws, &event);
}

static void queue_closed(websocket_listen_t *ws, conn_t *conn, int code, const char *reason)
{
    wgf_net_priv_listen_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = WGF_NET_EVENT_CLOSED;
    event.id = conn->id;
    event.code = code;
    event.reason = wgf_net_priv_listen_strdup(reason);
    queue(ws, &event);
}

/* ---- frames -------------------------------------------------------------------------- */

/* A server's frame, unmasked, onto the connection's outgoing bytes. */
static void frame_out(conn_t *conn, int opcode, const unsigned char *data, size_t size)
{
    unsigned char head[10];
    size_t length = 2;
    head[0] = (unsigned char)(0x80 | opcode);
    if (size < 126) {
        head[1] = (unsigned char)size;
    } else if (size < 65536) {
        head[1] = 126;
        head[2] = (unsigned char)(size >> 8);
        head[3] = (unsigned char)size;
        length = 4;
    } else {
        int i;
        head[1] = 127;
        for (i = 0; i < 8; i++) head[2 + i] = (unsigned char)((uint64_t)size >> (56 - 8 * i));
        length = 10;
    }
    buffer_add(&conn->out, head, length);
    buffer_add(&conn->out, data, size);
}

static void close_frame_out(conn_t *conn, int code, const char *reason)
{
    unsigned char payload[125];
    size_t size = 0;
    if (code > 0) {
        const size_t reason_size = strlen(reason) < 123 ? strlen(reason) : 123;
        payload[0] = (unsigned char)(code >> 8);
        payload[1] = (unsigned char)code;
        memcpy(payload + 2, reason, reason_size);
        size = 2 + reason_size;
    }
    frame_out(conn, 8, payload, size);
}

/* This end closes, for a reason of its own (a client's broken frame, its message too large): its
 * close frame sent, its CLOSED queued with this end's code. */
static void close_for(websocket_listen_t *ws, conn_t *conn, int code, const char *reason)
{
    close_frame_out(conn, code, reason);
    queue_closed(ws, conn, code, reason);
    conn->state = CONN_FLUSHING;
    conn->deadline = now_seconds() + CLOSING_SECONDS;
}

static void deliver(websocket_listen_t *ws, conn_t *conn, int opcode, const unsigned char *data, size_t size)
{
    wgf_net_priv_listen_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = WGF_NET_EVENT_MESSAGE;
    event.id = conn->id;
    event.text = opcode == 1;
    event.data = (unsigned char *)malloc(size + 1);
    if (event.data == NULL) return;
    if (size > 0) memcpy(event.data, data, size);
    event.data[size] = '\0';
    event.size = (int)size;
    queue(ws, &event);
}

static void rtt_measured(websocket_listen_t *ws, conn_t *conn, double sample)
{
    wgf_core_priv_mutex_lock(&ws->lock);
    if (!conn->has_rtt) {
        conn->srtt = sample;
        conn->rttvar = sample / 2.0;
        conn->rtt_min = sample;
        conn->has_rtt = true;
    } else {
        const double difference = conn->srtt > sample ? conn->srtt - sample : sample - conn->srtt;
        conn->rttvar = 0.75 * conn->rttvar + 0.25 * difference;
        conn->srtt = 0.875 * conn->srtt + 0.125 * sample;
        if (sample < conn->rtt_min) conn->rtt_min = sample;
    }
    wgf_core_priv_mutex_unlock(&ws->lock);
}

/* The frames a connection's incoming bytes hold, each acted on: a message delivered, a ping
 * answered, a pong measured, a close answered. */
static void frames_in(websocket_listen_t *ws, conn_t *conn)
{
    while ((conn->state == CONN_OPEN || conn->state == CONN_CLOSING) && conn->in.size >= 2) {
        const unsigned char *in = conn->in.data;
        const bool fin = (in[0] & 0x80) != 0, masked = (in[1] & 0x80) != 0;
        const int opcode = in[0] & 0x0f;
        uint64_t size = in[1] & 0x7f;
        size_t head = 2, i;
        unsigned char *payload;
        if (size == 126) {
            if (conn->in.size < 4) return;
            size = ((uint64_t)in[2] << 8) | in[3];
            head = 4;
        } else if (size == 127) {
            if (conn->in.size < 10) return;
            size = 0;
            for (i = 0; i < 8; i++) size = (size << 8) | in[2 + i];
            head = 10;
        }
        if (!masked) {
            close_for(ws, conn, 1002, "a client's frames are masked");
            return;
        }
        if (size > MESSAGE_MAX || conn->message.size + size > MESSAGE_MAX) {
            close_for(ws, conn, 1009, "a message past 16 MB");
            return;
        }
        if (conn->in.size < head + 4 + size) return;
        payload = conn->in.data + head + 4;
        for (i = 0; i < (size_t)size; i++) payload[i] ^= in[head + (i & 3)];
        switch (opcode) {
        case 0: /* a fragment's continuation */
            if (conn->message_opcode == 0) {
                close_for(ws, conn, 1002, "a continuation without its start");
                return;
            }
            buffer_add(&conn->message, payload, (size_t)size);
            if (fin) {
                deliver(ws, conn, conn->message_opcode, conn->message.data, conn->message.size);
                conn->message.size = 0;
                conn->message_opcode = 0;
            }
            break;
        case 1:
        case 2:
            if (conn->message_opcode != 0) {
                close_for(ws, conn, 1002, "a message inside a fragmented one");
                return;
            }
            if (fin) {
                if (conn->state == CONN_OPEN) deliver(ws, conn, opcode, payload, (size_t)size);
            } else {
                conn->message_opcode = opcode;
                buffer_add(&conn->message, payload, (size_t)size);
            }
            break;
        case 8: { /* close */
            char reason[124] = "";
            const int code = size >= 2 ? (payload[0] << 8) | payload[1] : 0;
            if (size > 2) {
                const size_t n = (size_t)size - 2 < sizeof(reason) - 1 ? (size_t)size - 2 : sizeof(reason) - 1;
                memcpy(reason, payload + 2, n);
                reason[n] = '\0';
            }
            if (conn->state == CONN_CLOSING) { /* the answer to this end's close */
                queue_closed(ws, conn, conn->close_code, conn->close_reason);
            } else {
                close_frame_out(conn, code, reason);
                queue_closed(ws, conn, code, reason);
            }
            conn->state = CONN_FLUSHING;
            conn->deadline = now_seconds() + CLOSING_SECONDS;
            buffer_drop(&conn->in, head + 4 + (size_t)size);
            return;
        }
        case 9: /* ping: answered with its bytes */
            if (size <= 125) frame_out(conn, 10, payload, (size_t)size);
            break;
        case 10: /* pong: this end's ping's, measured */
            if (conn->ping_out && size == 8) {
                uint64_t token = 0;
                for (i = 0; i < 8; i++) token = (token << 8) | payload[i];
                if (token == conn->ping_token) {
                    conn->ping_out = false;
                    rtt_measured(ws, conn, (now_seconds() - conn->ping_sent_at) * 1000.0);
                }
            }
            break;
        default:
            close_for(ws, conn, 1002, "an opcode WebSocket doesn't have");
            return;
        }
        buffer_drop(&conn->in, head + 4 + (size_t)size);
    }
}

/* ---- the opening ---------------------------------------------------------------------- */

/* A request header's value, its name matched without regard to case, spaces trimmed: into out.
 * False where it isn't there, or doesn't fit. */
static bool header_value(const char *request, const char *name, char *out, size_t size)
{
    const size_t name_length = strlen(name);
    const char *line = strstr(request, "\r\n");
    while (line != NULL && line[2] != '\r' && line[2] != '\0') {
        const char *field = line + 2;
        size_t i = 0, n;
        while (i < name_length && field[i] != '\0' && (field[i] | 0x20) == (name[i] | 0x20)) i++;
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

/* Whether `text` holds `word`, without regard to case. */
static bool holds_word(const char *text, const char *word)
{
    const size_t length = strlen(word);
    for (; *text != '\0'; text++) {
        size_t i = 0;
        while (i < length && text[i] != '\0' && (text[i] | 0x20) == (word[i] | 0x20)) i++;
        if (i == length) return true;
    }
    return false;
}

static const char *status_text(int status)
{
    switch (status) {
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 429: return "Too Many Requests";
    case 503: return "Service Unavailable";
    default: return status < 500 ? "Refused" : "Unavailable";
    }
}

static void status_out(conn_t *conn, int status)
{
    char reply[160];
    wgf_core_priv_format(reply, sizeof(reply),
                         "HTTP/1.1 %d %s\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", status,
                         status_text(status));
    buffer_add(&conn->out, reply, strlen(reply));
}

/* A connection's opening, read whole: a WebSocket's upgrade queued as its REQUEST, anything else
 * answered 400 and closed without an event. */
static void opening_in(websocket_listen_t *ws, conn_t *conn)
{
    char request[OPENING_MAX + 1], path[2048], key[64], origin[512], upgrade[64];
    const unsigned char *end;
    size_t length, path_length;
    wgf_net_priv_listen_event_t event;
    if (conn->in.size == 0) return; /* a TLS record that wasn't application data */
    if (conn->in.size > OPENING_MAX) {
        conn->state = CONN_DEAD;
        return;
    }
    memcpy(request, conn->in.data, conn->in.size);
    request[conn->in.size] = '\0';
    end = (const unsigned char *)strstr(request, "\r\n\r\n");
    if (end == NULL) return;
    length = (size_t)((const char *)end - request) + 4;
    path_length = strncmp(request, "GET ", 4) == 0 ? strcspn(request + 4, " \r\n") : 0;
    if (path_length == 0 || path_length >= sizeof(path) ||
        !header_value(request, "Sec-WebSocket-Key", key, sizeof(key)) ||
        !header_value(request, "Upgrade", upgrade, sizeof(upgrade)) || !holds_word(upgrade, "websocket")) {
        status_out(conn, 400);
        conn->state = CONN_FLUSHING;
        conn->deadline = now_seconds() + CLOSING_SECONDS;
        conn->id = 0; /* no event: the program never heard of it */
        return;
    }
    memcpy(path, request + 4, path_length);
    path[path_length] = '\0';
    if (!header_value(request, "Origin", origin, sizeof(origin))) origin[0] = '\0';
    wgf_net_priv_ws_accept_of(key, conn->accept);
    buffer_drop(&conn->in, length);
    conn->state = CONN_REQUESTED;
    conn->requested_at = now_seconds();
    memset(&event, 0, sizeof(event));
    event.type = WGF_NET_EVENT_REQUEST;
    event.id = conn->id;
    event.path = wgf_net_priv_listen_strdup(path);
    event.origin = wgf_net_priv_listen_strdup(origin);
    event.address = wgf_net_priv_listen_strdup(conn->address);
    queue(ws, &event);
}

/* ---- the thread ------------------------------------------------------------------------ */

static conn_t *conn_by_id(websocket_listen_t *ws, uint32_t id)
{
    conn_t *conn;
    for (conn = ws->conns; conn != NULL; conn = conn->next) {
        if (conn->id == id && conn->state != CONN_DEAD) return conn;
    }
    return NULL;
}

/* A session that ended without a close: lost, its CLOSED queued if the program knew of it. */
static void conn_lost(websocket_listen_t *ws, conn_t *conn, const char *reason)
{
    if (conn->state == CONN_REQUESTED || conn->state == CONN_OPEN) {
        queue_closed(ws, conn, WGF_NET_CLOSE_LOST, reason);
    } else if (conn->state == CONN_CLOSING) {
        queue_closed(ws, conn, conn->close_code, conn->close_reason);
    }
    conn->state = CONN_DEAD;
}

static void set_non_blocking(sock_t sock)
{
#if defined(_WIN32)
    u_long on = 1;
    ioctlsocket(sock, FIONBIO, &on);
#else
    fcntl(sock, F_SETFL, fcntl(sock, F_GETFL, 0) | O_NONBLOCK);
#endif
}

/* mbedTLS's I/O: the connection's encrypted buffers, which the poll fills and empties. */
static int tls_send(void *context, const unsigned char *data, size_t size)
{
    conn_t *conn = (conn_t *)context;
    return buffer_add(&conn->raw_out, data, size) ? (int)size : MBEDTLS_ERR_SSL_ALLOC_FAILED;
}

static int tls_receive(void *context, unsigned char *data, size_t size)
{
    conn_t *conn = (conn_t *)context;
    const size_t count = conn->raw_in.size < size ? conn->raw_in.size : size;
    if (count == 0) return MBEDTLS_ERR_SSL_WANT_READ;
    memcpy(data, conn->raw_in.data, count);
    buffer_drop(&conn->raw_in, count);
    return (int)count;
}

/* A TLS connection's encrypted bytes read: its handshake carried on, then its records decrypted into
 * its incoming bytes. False where it ended (its CLOSED queued, if the program knew of it). */
static bool tls_in(websocket_listen_t *ws, conn_t *conn)
{
    unsigned char plain[16384];
    if (conn->handshaking) {
        const int done = mbedtls_ssl_handshake(&conn->ssl);
        if (done == MBEDTLS_ERR_SSL_WANT_READ || done == MBEDTLS_ERR_SSL_WANT_WRITE) return true;
        if (done != 0) { /* not TLS, or a client that refused the certificate: the program never heard of it */
            conn->state = CONN_DEAD;
            return false;
        }
        conn->handshaking = false;
    }
    for (;;) {
        const int count = mbedtls_ssl_read(&conn->ssl, plain, sizeof(plain));
        if (count > 0) {
            buffer_add(&conn->in, plain, (size_t)count);
            continue;
        }
        if (count == MBEDTLS_ERR_SSL_WANT_READ || count == MBEDTLS_ERR_SSL_WANT_WRITE) return true;
        conn_lost(ws, conn, count == 0 || count == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY ? "its connection was closed"
                                                                                  : "its TLS failed");
        return false;
    }
}

static void accept_all(websocket_listen_t *ws)
{
    for (;;) {
        struct sockaddr_in from;
        socklen_t from_size = sizeof(from);
        char host[48] = "";
        const int on = 1;
        conn_t *conn;
        const sock_t sock = accept(ws->listening, (struct sockaddr *)&from, &from_size);
        if (sock == BAD_SOCKET) return;
        set_non_blocking(sock);
        setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, (const char *)&on, sizeof(on)); /* a game's small sends */
        conn = (conn_t *)calloc(1, sizeof(conn_t));
        if (conn == NULL) {
            close_socket(sock);
            continue;
        }
        inet_ntop(AF_INET, &from.sin_addr, host, sizeof(host));
        wgf_core_priv_format(conn->address, sizeof(conn->address), "%s:%d", host, ntohs(from.sin_port));
        conn->sock = sock;
        conn->state = CONN_OPENING;
        conn->heard_at = now_seconds();
        if (ws->tls) {
            mbedtls_ssl_init(&conn->ssl);
            if (mbedtls_ssl_setup(&conn->ssl, &ws->conf) != 0) {
                mbedtls_ssl_free(&conn->ssl);
                close_socket(sock);
                free(conn);
                continue;
            }
            mbedtls_ssl_set_bio(&conn->ssl, conn, tls_send, tls_receive, NULL);
            conn->tls = true;
            conn->handshaking = true;
        }
        wgf_core_priv_mutex_lock(&ws->lock);
        conn->id = ++ws->next_id == 0 ? ++ws->next_id : ws->next_id;
        conn->next = ws->conns;
        ws->conns = conn;
        wgf_core_priv_mutex_unlock(&ws->lock);
    }
}

static void read_in(websocket_listen_t *ws, conn_t *conn)
{
    unsigned char chunk[16384];
    for (;;) {
        const int count = (int)recv(conn->sock, (char *)chunk, (int)sizeof(chunk), 0);
        if (count == 0) {
            conn_lost(ws, conn, "its connection was closed");
            return;
        }
        if (count < 0) {
            if (!would_block()) conn_lost(ws, conn, "its connection failed");
            return;
        }
        wgf_core_priv_mutex_lock(&ws->lock);
        conn->bytes_received += (uint64_t)count;
        wgf_core_priv_mutex_unlock(&ws->lock);
        conn->heard_at = now_seconds();
        if (conn->state == CONN_FLUSHING) continue; /* what follows its close is dropped */
        if (conn->tls) {
            buffer_add(&conn->raw_in, chunk, (size_t)count);
            if (!tls_in(ws, conn)) return;
        } else {
            buffer_add(&conn->in, chunk, (size_t)count);
        }
        if (conn->state == CONN_OPENING) opening_in(ws, conn);
        else if (conn->state == CONN_OPEN || conn->state == CONN_CLOSING) frames_in(ws, conn);
        if (conn->state == CONN_DEAD) return;
    }
}

/* Whether a connection has bytes to send: its own, or its TLS's. */
static bool has_out(const conn_t *conn)
{
    return conn->out.size > 0 || conn->raw_out.size > 0;
}

/* A TLS connection's outgoing bytes encrypted into its encrypted buffer, once its handshake is done.
 * False where its TLS failed. */
static bool tls_out(websocket_listen_t *ws, conn_t *conn)
{
    while (!conn->handshaking && conn->out.size > 0) {
        const int count = mbedtls_ssl_write(&conn->ssl, conn->out.data, conn->out.size);
        if (count == MBEDTLS_ERR_SSL_WANT_READ || count == MBEDTLS_ERR_SSL_WANT_WRITE) break;
        if (count <= 0) {
            conn_lost(ws, conn, "its TLS failed");
            return false;
        }
        buffer_drop(&conn->out, (size_t)count);
    }
    return true;
}

static void write_out(websocket_listen_t *ws, conn_t *conn)
{
    buffer_t *bytes = conn->tls ? &conn->raw_out : &conn->out;
    if (conn->tls && !tls_out(ws, conn)) return;
    while (bytes->size > 0) {
        const int count = (int)send(conn->sock, (const char *)bytes->data, (int)bytes->size, SEND_FLAGS);
        if (count <= 0) {
            if (count < 0 && !would_block()) conn_lost(ws, conn, "its connection failed");
            return;
        }
        wgf_core_priv_mutex_lock(&ws->lock);
        conn->bytes_sent += (uint64_t)count;
        wgf_core_priv_mutex_unlock(&ws->lock);
        buffer_drop(bytes, (size_t)count);
    }
    if (conn->state == CONN_FLUSHING && !has_out(conn)) conn->state = CONN_DEAD;
}

static void command_free(command_t *command)
{
    free(command->data);
    free(command);
}

static void commands_run(websocket_listen_t *ws)
{
    command_t *command;
    wgf_core_priv_mutex_lock(&ws->lock);
    command = ws->commands;
    ws->commands = ws->commands_tail = NULL;
    wgf_core_priv_mutex_unlock(&ws->lock);
    while (command != NULL) {
        command_t *next = command->next;
        conn_t *conn = conn_by_id(ws, command->id);
        if (conn != NULL) {
            switch (command->type) {
            case CMD_ACCEPT:
                if (conn->state == CONN_REQUESTED) {
                    char reply[160];
                    wgf_core_priv_format(reply, sizeof(reply),
                                         "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                                         "Connection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n",
                                         conn->accept);
                    buffer_add(&conn->out, reply, strlen(reply));
                    conn->state = CONN_OPEN;
                    conn->heard_at = now_seconds();
                    conn->next_ping_at = conn->heard_at + PING_SECONDS;
                    queue_simple(ws, conn, WGF_NET_EVENT_OPEN);
                    frames_in(ws, conn); /* what it sent before its answer */
                }
                break;
            case CMD_REJECT:
                if (conn->state == CONN_REQUESTED) {
                    status_out(conn, command->code);
                    queue_closed(ws, conn, command->code, status_text(command->code));
                    conn->state = CONN_FLUSHING;
                    conn->deadline = now_seconds() + CLOSING_SECONDS;
                }
                break;
            case CMD_SEND:
                if (conn->state == CONN_OPEN) {
                    frame_out(conn, command->text ? 1 : 2, command->data, (size_t)command->size);
                }
                break;
            case CMD_CLOSE:
                if (conn->state == CONN_OPEN) {
                    close_frame_out(conn, command->code, command->reason);
                    conn->close_code = command->code;
                    wgf_core_priv_format(conn->close_reason, sizeof(conn->close_reason), "%s", command->reason);
                    conn->state = CONN_CLOSING;
                    conn->deadline = now_seconds() + CLOSING_SECONDS;
                }
                break;
            }
        }
        command_free(command);
        command = next;
    }
}

/* Each connection's clock: an unanswered request rejected, a ping due sent, a silent session
 * lost, a close not answered ended. */
static void timers(websocket_listen_t *ws)
{
    const double now = now_seconds();
    conn_t *conn;
    for (conn = ws->conns; conn != NULL; conn = conn->next) {
        if (conn->state == CONN_REQUESTED && now - conn->requested_at > ANSWER_SECONDS) {
            status_out(conn, 503);
            queue_closed(ws, conn, 503, "not answered in 5 seconds");
            conn->state = CONN_FLUSHING;
            conn->deadline = now + CLOSING_SECONDS;
        } else if (conn->state == CONN_OPEN && now - conn->heard_at > SILENT_SECONDS) {
            conn_lost(ws, conn, "it didn't answer for 10 seconds");
        } else if (conn->state == CONN_OPEN && now >= conn->next_ping_at) {
            unsigned char token[8];
            int i;
            conn->ping_token = ++ws->next_token;
            for (i = 0; i < 8; i++) token[i] = (unsigned char)(conn->ping_token >> (56 - 8 * i));
            frame_out(conn, 9, token, sizeof(token));
            conn->ping_out = true;
            conn->ping_sent_at = now;
            conn->next_ping_at = now + PING_SECONDS;
        } else if ((conn->state == CONN_CLOSING || conn->state == CONN_FLUSHING) && now > conn->deadline) {
            conn_lost(ws, conn, "its close wasn't answered");
        } else if (conn->state == CONN_OPENING && now - conn->heard_at > ANSWER_SECONDS) {
            conn->state = CONN_DEAD; /* an opening never finished */
        }
    }
}

static void reap(websocket_listen_t *ws)
{
    conn_t **link = &ws->conns;
    wgf_core_priv_mutex_lock(&ws->lock);
    while (*link != NULL) {
        conn_t *conn = *link;
        if (conn->state == CONN_DEAD) {
            *link = conn->next;
            close_socket(conn->sock);
            if (conn->tls) mbedtls_ssl_free(&conn->ssl);
            buffer_free(&conn->in);
            buffer_free(&conn->out);
            buffer_free(&conn->raw_in);
            buffer_free(&conn->raw_out);
            buffer_free(&conn->message);
            free(conn);
        } else {
            link = &conn->next;
        }
    }
    wgf_core_priv_mutex_unlock(&ws->lock);
}

static void run(void *argument)
{
    websocket_listen_t *ws = (websocket_listen_t *)argument;
    struct pollfd *fds = NULL;
    conn_t **polled = NULL;
    int capacity = 0;
    for (;;) {
        int count = 2, i, ready;
        conn_t *conn;
        bool stopping;
        wgf_core_priv_mutex_lock(&ws->lock);
        stopping = ws->stopping;
        wgf_core_priv_mutex_unlock(&ws->lock);
        if (stopping) break;
        for (conn = ws->conns; conn != NULL; conn = conn->next) count++;
        if (count > capacity) {
            struct pollfd *grown_fds = (struct pollfd *)realloc(fds, (size_t)count * 2 * sizeof(struct pollfd));
            conn_t **grown_polled = (conn_t **)realloc(polled, (size_t)count * 2 * sizeof(conn_t *));
            if (grown_fds != NULL) fds = grown_fds;
            if (grown_polled != NULL) polled = grown_polled;
            if (grown_fds == NULL || grown_polled == NULL) break;
            capacity = count * 2;
        }
        fds[0].fd = ws->listening;
        fds[0].events = POLLIN;
        fds[1].fd = ws->wake_in;
        fds[1].events = POLLIN;
        count = 2;
        for (conn = ws->conns; conn != NULL; conn = conn->next) {
            fds[count].fd = conn->sock;
            fds[count].events = (short)(POLLIN | (has_out(conn) ? POLLOUT : 0));
            fds[count].revents = 0;
            polled[count] = conn;
            count++;
        }
        fds[0].revents = fds[1].revents = 0;
        ready = poll_sockets(fds, (unsigned long)count, 250);
        if (ready > 0 && (fds[1].revents & POLLIN)) {
            char drain[64];
            while (recv(ws->wake_in, drain, sizeof(drain), 0) > 0) {
            }
        }
        commands_run(ws);
        if (ready > 0 && (fds[0].revents & POLLIN)) accept_all(ws);
        for (i = 2; ready > 0 && i < count; i++) {
            conn = polled[i];
            if (conn->state == CONN_DEAD) continue;
            if (fds[i].revents & (POLLIN | POLLHUP | POLLERR)) read_in(ws, conn);
            if (conn->state != CONN_DEAD && has_out(conn)) write_out(ws, conn);
        }
        for (conn = ws->conns; conn != NULL; conn = conn->next) { /* what the commands and timers added */
            if (conn->state != CONN_DEAD && has_out(conn)) write_out(ws, conn);
        }
        timers(ws);
        reap(ws);
    }
    free(fds);
    free(polled);
}

/* ---- the program's calls ----------------------------------------------------------------- */

static void command_post(websocket_listen_t *ws, command_t *command)
{
    const char byte = 1;
    wgf_core_priv_mutex_lock(&ws->lock);
    if (ws->commands_tail != NULL) ws->commands_tail->next = command;
    else ws->commands = command;
    ws->commands_tail = command;
    wgf_core_priv_mutex_unlock(&ws->lock);
    send(ws->wake_out, &byte, 1, 0);
}

static command_t *command_new(command_type_t type, uint32_t id)
{
    command_t *command = (command_t *)calloc(1, sizeof(command_t));
    if (command != NULL) {
        command->type = type;
        command->id = id;
    }
    return command;
}

static bool ws_poll(wgf_net_priv_listen_t *listen, wgf_net_priv_listen_event_t *event)
{
    websocket_listen_t *ws = (websocket_listen_t *)listen;
    queued_t *node;
    wgf_core_priv_mutex_lock(&ws->lock);
    node = ws->events;
    if (node != NULL) {
        ws->events = node->next;
        if (ws->events == NULL) ws->events_tail = NULL;
    }
    wgf_core_priv_mutex_unlock(&ws->lock);
    if (node == NULL) return false;
    *event = node->event;
    free(node);
    return true;
}

static void ws_accept(wgf_net_priv_listen_t *listen, uint32_t id)
{
    command_t *command = command_new(CMD_ACCEPT, id);
    if (command != NULL) command_post((websocket_listen_t *)listen, command);
}

static void ws_reject(wgf_net_priv_listen_t *listen, uint32_t id, int status)
{
    command_t *command = command_new(CMD_REJECT, id);
    if (command == NULL) return;
    command->code = status;
    command_post((websocket_listen_t *)listen, command);
}

static bool ws_send(wgf_net_priv_listen_t *listen, uint32_t id, const unsigned char *data, int size, bool text)
{
    command_t *command = command_new(CMD_SEND, id);
    if (command == NULL) return false;
    command->data = (unsigned char *)malloc(size > 0 ? (size_t)size : 1);
    if (command->data == NULL) {
        free(command);
        return false;
    }
    if (size > 0) memcpy(command->data, data, (size_t)size);
    command->size = size;
    command->text = text;
    command_post((websocket_listen_t *)listen, command);
    return true;
}

static bool ws_send_datagram(wgf_net_priv_listen_t *listen, uint32_t id, const unsigned char *data, int size)
{
    (void)listen;
    (void)id;
    (void)data;
    (void)size;
    return false; /* WebSockets don't have datagrams */
}

static int ws_max_datagram(wgf_net_priv_listen_t *listen, uint32_t id)
{
    (void)listen;
    (void)id;
    return 0;
}

static void ws_close(wgf_net_priv_listen_t *listen, uint32_t id, int code, const char *reason)
{
    command_t *command = command_new(CMD_CLOSE, id);
    if (command == NULL) return;
    command->code = code;
    wgf_core_priv_format(command->reason, sizeof(command->reason), "%s", reason);
    command_post((websocket_listen_t *)listen, command);
}

static double ws_stat(wgf_net_priv_listen_t *listen, uint32_t id, wgf_net_stat_t stat)
{
    websocket_listen_t *ws = (websocket_listen_t *)listen;
    double value = WGF_NET_STAT_NONE;
    conn_t *conn;
    wgf_core_priv_mutex_lock(&ws->lock);
    conn = conn_by_id(ws, id);
    if (conn != NULL) {
        switch (stat) {
        case WGF_NET_STAT_RTT: value = conn->has_rtt ? conn->srtt : WGF_NET_STAT_NONE; break;
        case WGF_NET_STAT_RTT_MIN: value = conn->has_rtt ? conn->rtt_min : WGF_NET_STAT_NONE; break;
        case WGF_NET_STAT_RTT_VARIANCE: value = conn->has_rtt ? conn->rttvar : WGF_NET_STAT_NONE; break;
        case WGF_NET_STAT_BYTES_SENT: value = (double)conn->bytes_sent; break;
        case WGF_NET_STAT_BYTES_RECEIVED: value = (double)conn->bytes_received; break;
        default: break; /* TCP doesn't count its packets, or show its losses */
        }
    }
    wgf_core_priv_mutex_unlock(&ws->lock);
    return value;
}

static void tls_free(websocket_listen_t *ws)
{
    if (!ws->tls) return;
    mbedtls_ssl_config_free(&ws->conf);
    mbedtls_x509_crt_free(&ws->certificate);
    mbedtls_pk_free(&ws->key);
    ws->tls = false;
}

static void ws_stop(wgf_net_priv_listen_t *listen)
{
    websocket_listen_t *ws = (websocket_listen_t *)listen;
    const char byte = 1;
    conn_t *conn;
    queued_t *node;
    command_t *command;
    wgf_core_priv_mutex_lock(&ws->lock);
    ws->stopping = true;
    wgf_core_priv_mutex_unlock(&ws->lock);
    send(ws->wake_out, &byte, 1, 0);
    wgf_core_priv_thread_join(&ws->thread);
    for (conn = ws->conns; conn != NULL; conn = conn->next) { /* a last close, told if it can be */
        if (conn->state == CONN_OPEN) {
            buffer_t *bytes = conn->tls ? &conn->raw_out : &conn->out;
            close_frame_out(conn, 1001, "the server stopped");
            if (conn->tls) tls_out(ws, conn);
            send(conn->sock, (const char *)bytes->data, (int)bytes->size, SEND_FLAGS);
        }
        conn->state = CONN_DEAD;
    }
    reap(ws);
    while ((node = ws->events) != NULL) {
        ws->events = node->next;
        wgf_net_priv_listen_event_clear(&node->event);
        free(node);
    }
    while ((command = ws->commands) != NULL) {
        ws->commands = command->next;
        command_free(command);
    }
    close_socket(ws->listening);
    close_socket(ws->wake_in);
    close_socket(ws->wake_out);
    wgf_core_priv_mutex_destroy(&ws->lock);
    tls_free(ws);
    free(ws);
#if defined(_WIN32)
    WSACleanup();
#endif
}

static const wgf_net_priv_listen_ops_t ops = {
    .poll = ws_poll,
    .accept = ws_accept,
    .reject = ws_reject,
    .send = ws_send,
    .send_datagram = ws_send_datagram,
    .max_datagram = ws_max_datagram,
    .close = ws_close,
    .stat = ws_stat,
    .stop = ws_stop,
};

/* The wake: a UDP socket on loopback the thread polls, and one connected to it the program sends
 * a byte through. */
static bool wake_pair(sock_t *in, sock_t *out)
{
    struct sockaddr_in address;
    socklen_t size = sizeof(address);
    *in = socket(AF_INET, SOCK_DGRAM, 0);
    *out = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (*in == BAD_SOCKET || *out == BAD_SOCKET || bind(*in, (struct sockaddr *)&address, sizeof(address)) != 0 ||
        getsockname(*in, (struct sockaddr *)&address, &size) != 0 ||
        connect(*out, (struct sockaddr *)&address, sizeof(address)) != 0) {
        if (*in != BAD_SOCKET) close_socket(*in);
        if (*out != BAD_SOCKET) close_socket(*out);
        return false;
    }
    set_non_blocking(*in);
    set_non_blocking(*out);
    return true;
}

/* mbedTLS's mutexes (wgf_net_tls_config.h): libwgf core's. */
static int tls_mutex_init(mbedtls_platform_mutex_t *mutex)
{
    wgf_core_priv_mutex_init(mutex);
    return 0;
}
static void tls_mutex_destroy(mbedtls_platform_mutex_t *mutex)
{
    wgf_core_priv_mutex_destroy(mutex);
}
static int tls_mutex_lock(mbedtls_platform_mutex_t *mutex)
{
    wgf_core_priv_mutex_lock(mutex);
    return 0;
}
static int tls_mutex_unlock(mbedtls_platform_mutex_t *mutex)
{
    wgf_core_priv_mutex_unlock(mutex);
    return 0;
}
static int tls_cond_init(mbedtls_platform_condition_variable_t *cond)
{
    wgf_core_priv_cond_init(cond);
    return 0;
}
static void tls_cond_destroy(mbedtls_platform_condition_variable_t *cond)
{
    wgf_core_priv_cond_destroy(cond);
}
static int tls_cond_broadcast(mbedtls_platform_condition_variable_t *cond) /* its signal too: a waiter more woken */
{
    wgf_core_priv_cond_broadcast(cond);
    return 0;
}
static int tls_cond_wait(mbedtls_platform_condition_variable_t *cond, mbedtls_platform_mutex_t *mutex)
{
    wgf_core_priv_cond_wait(cond, mutex);
    return 0;
}

/* PSA Crypto started, its mutexes set first, once: on the program's thread, as a listener is created. */
static bool tls_start(void)
{
    static bool threading_set;
    if (!threading_set) {
        mbedtls_threading_set_alt(tls_mutex_init, tls_mutex_destroy, tls_mutex_lock, tls_mutex_unlock, tls_cond_init,
                                  tls_cond_destroy, tls_cond_broadcast, tls_cond_broadcast, tls_cond_wait);
        threading_set = true;
    }
    return psa_crypto_init() == PSA_SUCCESS;
}

/* wss://'s configuration: the certificate and its key read (PEM), a server's TLS 1.2 and 1.3. False,
 * why in `why`, where they can't be read. */
static bool tls_configure(websocket_listen_t *ws, const char *certificate_path, const char *key_path, char *why,
                          size_t why_size)
{
    if (!tls_start()) {
        wgf_core_priv_format(why, why_size, "its cryptography couldn't be started");
        return false;
    }
    mbedtls_ssl_config_init(&ws->conf);
    mbedtls_x509_crt_init(&ws->certificate);
    mbedtls_pk_init(&ws->key);
    ws->tls = true;
    if (mbedtls_x509_crt_parse_file(&ws->certificate, certificate_path) != 0) {
        wgf_core_priv_format(why, why_size, "the certificate couldn't be read (a PEM file): %s", certificate_path);
    } else if (mbedtls_pk_parse_keyfile(&ws->key, key_path, NULL) != 0) {
        wgf_core_priv_format(why, why_size, "the key couldn't be read (a PEM file, unencrypted): %s", key_path);
    } else if (mbedtls_ssl_config_defaults(&ws->conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
                                           MBEDTLS_SSL_PRESET_DEFAULT) != 0 ||
               mbedtls_ssl_conf_own_cert(&ws->conf, &ws->certificate, &ws->key) != 0) {
        wgf_core_priv_format(why, why_size, "the certificate and its key don't go together");
    } else {
        return true;
    }
    tls_free(ws);
    return false;
}

wgf_net_priv_listen_t *wgf_net_priv_listen_websocket(int port, const char *certificate_path, const char *key_path,
                                                     int *port_out, char *why, size_t why_size)
{
    websocket_listen_t *ws;
    struct sockaddr_in address;
    socklen_t size = sizeof(address);
#if defined(_WIN32)
    {
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
            wgf_core_priv_format(why, why_size, "Winsock couldn't be started");
            return NULL;
        }
    }
#endif
    ws = (websocket_listen_t *)calloc(1, sizeof(websocket_listen_t));
    if (ws == NULL) {
        wgf_core_priv_format(why, why_size, "out of memory");
        return NULL;
    }
    ws->base.ops = &ops;
    if (certificate_path != NULL && !tls_configure(ws, certificate_path, key_path, why, why_size)) {
        free(ws);
#if defined(_WIN32)
        WSACleanup();
#endif
        return NULL;
    }
    ws->listening = socket(AF_INET, SOCK_STREAM, 0);
#if !defined(_WIN32) /* a port its last run left in TIME_WAIT listened on again at once */
    if (ws->listening != BAD_SOCKET) {
        const int on = 1;
        setsockopt(ws->listening, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    }
#endif
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons((unsigned short)port);
    if (ws->listening == BAD_SOCKET || bind(ws->listening, (struct sockaddr *)&address, sizeof(address)) != 0 ||
        listen(ws->listening, 64) != 0 || getsockname(ws->listening, (struct sockaddr *)&address, &size) != 0) {
        wgf_core_priv_format(why, why_size, "the port couldn't be listened on (in use?)");
        if (ws->listening != BAD_SOCKET) close_socket(ws->listening);
        tls_free(ws);
        free(ws);
#if defined(_WIN32)
        WSACleanup();
#endif
        return NULL;
    }
    set_non_blocking(ws->listening);
    if (!wake_pair(&ws->wake_in, &ws->wake_out)) {
        wgf_core_priv_format(why, why_size, "its thread's wake couldn't be made");
        close_socket(ws->listening);
        tls_free(ws);
        free(ws);
#if defined(_WIN32)
        WSACleanup();
#endif
        return NULL;
    }
    wgf_core_priv_mutex_init(&ws->lock);
    if (!wgf_core_priv_thread_create(&ws->thread, run, ws)) {
        wgf_core_priv_format(why, why_size, "its thread couldn't be started");
        close_socket(ws->listening);
        close_socket(ws->wake_in);
        close_socket(ws->wake_out);
        wgf_core_priv_mutex_destroy(&ws->lock);
        tls_free(ws);
        free(ws);
#if defined(_WIN32)
        WSACleanup();
#endif
        return NULL;
    }
    *port_out = ntohs(address.sin_port);
    return &ws->base;
}
