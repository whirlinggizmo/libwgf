#include "wgf_net_websocket_native_priv.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "wgf.h"
#include "wgf_core_format_priv.h"
#include "wgf_net_stream_priv.h"
#include "wgf_net_websocket_key_priv.h"
#include "wgf_time.h"

/* The WebSocket protocol (RFC 6455), a client's side of it, over a stream: the request that opens
 * one, checked against its answer, then frames each way. A message may come in several frames,
 * with a ping's between them; what is sent is one frame a message, masked as a client's are. */

#define SLICE (16 * 1024)

typedef struct connection_t {
    wgf_net_priv_stream_t *stream;
    unsigned char in[SLICE]; /* read, and not yet used: [at, end) */
    size_t at, end;
} connection_t;

/* ---- the opening ------------------------------------------------------------------------- */

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static bool same(const char *a, const char *b, size_t size, bool any_case)
{
    size_t i;
    for (i = 0; i < size; i++) {
        if (any_case ? lower(a[i]) != lower(b[i]) : a[i] != b[i]) return false;
    }
    return true;
}

/* Whether the answer's head has `name`, with `value` ("websocket"'s capitals don't count). */
static bool has_header(const char *head, const char *name, const char *value, bool any_case)
{
    const size_t name_size = strlen(name), value_size = strlen(value);
    const char *line = head;
    while ((line = strstr(line, "\r\n")) != NULL) {
        line += 2;
        if (strlen(line) <= name_size || !same(line, name, name_size, true) || line[name_size] != ':') continue;
        {
            const char *at = line + name_size + 1;
            size_t size = strcspn(at, "\r");
            while (size > 0 && (*at == ' ' || *at == '\t')) at++, size--;
            while (size > 0 && (at[size - 1] == ' ' || at[size - 1] == '\t')) size--;
            if (size == value_size && same(at, value, size, any_case)) return true;
        }
    }
    return false;
}

/* The request that opens a WebSocket, and its answer; what was read past the answer is left in the
 * connection. False with `why`. */
static bool opened(connection_t *c, const wgf_net_priv_ws_url_t *url, char *why, size_t why_size)
{
    const bool v6 = strchr(url->host, ':') != NULL;
    const size_t path_size = strlen(url->path);
    unsigned char bytes[16];
    char key[32], accept[32], port[16] = "", *request;
    char head[SLICE + 1];
    double asked;
    int size;
    bool ok;
    if (!wgf_net_priv_stream_random(bytes, sizeof(bytes))) {
        wgf_core_priv_format(why, why_size, "the system doesn't have random numbers");
        return false;
    }
    wgf_net_priv_ws_base64(bytes, sizeof(bytes), key);
    wgf_net_priv_ws_accept_of(key, accept);
    if (url->port != (url->secure ? 443 : 80)) wgf_core_priv_format(port, sizeof(port), ":%d", url->port);
    request = (char *)malloc(path_size + 1024);
    if (request == NULL) {
        wgf_core_priv_format(why, why_size, "out of memory");
        return false;
    }
    size = wgf_core_priv_format(request, path_size + 1024,
                                "GET %s%s HTTP/1.1\r\nHost: %s%s%s%s\r\nUser-Agent: libwgf/%s\r\n"
                                "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\n"
                                "Sec-WebSocket-Version: 13\r\n\r\n",
                                url->path[0] == '/' ? "" : "/", url->path, v6 ? "[" : "", url->host, v6 ? "]" : "",
                                port, wgf_version_get(), key);
    ok = wgf_net_priv_stream_write(c->stream, (const unsigned char *)request, (size_t)size);
    free(request);
    c->at = c->end = 0;
    wgf_net_priv_stream_set_wait(c->stream, wgf_net_priv_ws_open_ms); /* a host that never answers is given up */
    asked = wgf_time_get_seconds();
    while (ok) {
        const size_t got =
            c->end < SLICE ? wgf_net_priv_stream_read(c->stream, c->in + c->end, SLICE - c->end) : 0;
        const char *end;
        if (got == 0) break;
        c->end += got;
        memcpy(head, c->in, c->end);
        head[c->end] = '\0';
        end = strstr(head, "\r\n\r\n");
        if (end == NULL) continue;
        c->at = (size_t)(end - head) + 4;
        head[c->at] = '\0';
        if (strncmp(head, "HTTP/1.1 101", 12) != 0) {
            wgf_core_priv_format(why, why_size, "the host answered %.*s", (int)strcspn(head, "\r"), head);
            return false;
        }
        if (has_header(head, "Upgrade", "websocket", true) && has_header(head, "Sec-WebSocket-Accept", accept, false)) {
            wgf_net_priv_stream_set_wait(c->stream, 0); /* a message takes as long as it takes */
            return true;
        }
        wgf_core_priv_format(why, why_size, "the host's answer isn't a WebSocket's");
        return false;
    }
    if (wgf_time_get_seconds() - asked >= wgf_net_priv_ws_open_ms / 1000.0) {
        wgf_core_priv_format(why, why_size, "the host didn't answer within %.0f seconds",
                             wgf_net_priv_ws_open_ms / 1000.0);
    } else {
        wgf_core_priv_format(why, why_size, "the host didn't answer");
    }
    return false;
}

int wgf_net_priv_ws_open_ms = 15000;

/* ---- frames ------------------------------------------------------------------------------ */

/* `size` bytes read, waiting for them; false once the stream has ended. */
static bool take(connection_t *c, unsigned char *out, size_t size)
{
    while (size > 0) {
        if (c->at == c->end) {
            c->at = 0;
            c->end = wgf_net_priv_stream_read(c->stream, c->in, SLICE);
            if (c->end == 0) return false;
        }
        {
            const size_t some = size < c->end - c->at ? size : c->end - c->at;
            memcpy(out, c->in + c->at, some);
            c->at += some;
            out += some;
            size -= some;
        }
    }
    return true;
}

static bool send_frame(void *connection, int opcode, const unsigned char *data, size_t size)
{
    connection_t *c = (connection_t *)connection;
    unsigned char *frame = (unsigned char *)malloc(size + 14);
    unsigned char *mask;
    size_t head = 2, i;
    bool ok;
    if (frame == NULL) return false;
    frame[0] = (unsigned char)(0x80 | opcode); /* the whole message */
    if (size < 126) {
        frame[1] = (unsigned char)(0x80 | size);
    } else if (size < 65536) {
        frame[1] = 0x80 | 126;
        frame[2] = (unsigned char)(size >> 8);
        frame[3] = (unsigned char)size;
        head = 4;
    } else {
        frame[1] = 0x80 | 127;
        for (i = 0; i < 8; i++) frame[2 + i] = (unsigned char)((uint64_t)size >> (56 - 8 * i));
        head = 10;
    }
    mask = frame + head;
    ok = wgf_net_priv_stream_random(mask, 4);
    for (i = 0; i < size; i++) frame[head + 4 + i] = data[i] ^ mask[i & 3];
    ok = ok && wgf_net_priv_stream_write(c->stream, frame, head + 4 + size);
    free(frame);
    return ok;
}

static void stop_stream(void *connection)
{
    wgf_net_priv_stream_stop(((connection_t *)connection)->stream);
}

static const wgf_net_priv_ws_writer_t writer = {send_frame, stop_stream, wgf_net_priv_stream_thread_begin,
                                                wgf_net_priv_stream_thread_end};

/* Closed by this side: the host told, with why. */
static void refuse(wgf_net_priv_ws_t *ws, int code, const char *reason)
{
    unsigned char data[125];
    const size_t size = strlen(reason);
    data[0] = (unsigned char)(code >> 8);
    data[1] = (unsigned char)code;
    memcpy(data + 2, reason, size);
    wgf_net_priv_ws_queue(ws, WGF_NET_PRIV_WS_CLOSE, data, size + 2);
    wgf_net_priv_ws_push_closed(ws, code, reason, size);
}

/* Frames read until the WebSocket closes, its close pushed. */
static void read_frames(wgf_net_priv_ws_t *ws, connection_t *c)
{
    static const char lost[] = "the connection was lost";
    unsigned char *message = NULL; /* so far */
    size_t size = 0;
    int kind = 0; /* its opcode; 0: none begun */
    for (;;) {
        unsigned char head[10];
        uint64_t length;
        int opcode, i;
        bool last;
        if (!take(c, head, 2)) break;
        last = (head[0] & 0x80) != 0;
        opcode = head[0] & 0x0F;
        length = head[1] & 0x7F;
        if ((head[0] & 0x70) != 0 || (head[1] & 0x80) != 0) { /* what wasn't agreed, or masked as a client's */
            refuse(ws, 1002, "a frame isn't a server's");
            goto done;
        }
        if (length >= 126) {
            const int bytes = length == 126 ? 2 : 8;
            if (!take(c, head + 2, (size_t)bytes)) break;
            length = 0;
            for (i = 0; i < bytes; i++) length = length << 8 | head[2 + i];
        }
        if (opcode >= 8) { /* a control frame, which may come between a message's */
            unsigned char data[125];
            if (length > sizeof(data) || !last) {
                refuse(ws, 1002, "a control frame is too long");
                goto done;
            }
            if (!take(c, data, (size_t)length)) break;
            if (opcode == WGF_NET_PRIV_WS_PING) {
                wgf_net_priv_ws_queue(ws, WGF_NET_PRIV_WS_PONG, data, (size_t)length);
            } else if (opcode == WGF_NET_PRIV_WS_CLOSE) {
                const bool coded = length >= 2;
                wgf_net_priv_ws_queue(ws, WGF_NET_PRIV_WS_CLOSE, data, coded ? 2 : 0); /* answered alike */
                wgf_net_priv_ws_push_closed(ws, coded ? data[0] << 8 | data[1] : 1005, (const char *)data + 2,
                                            coded ? (size_t)length - 2 : 0);
                goto done;
            } else if (opcode != WGF_NET_PRIV_WS_PONG) {
                refuse(ws, 1002, "an unknown frame");
                goto done;
            }
            continue;
        }
        if (opcode > WGF_NET_PRIV_WS_BINARY || (opcode == 0) != (kind != 0)) { /* a first inside another, or none */
            refuse(ws, 1002, "a message's frames are out of order");
            goto done;
        }
        if (opcode != 0) kind = opcode;
        if (length > WGF_NET_PRIV_WS_MESSAGE_MAX - size) {
            refuse(ws, 1009, "a message is larger than 16 MB");
            goto done;
        }
        {
            unsigned char *grown = (unsigned char *)realloc(message, size + (size_t)length + 1);
            if (grown == NULL) {
                refuse(ws, 1011, "out of memory");
                goto done;
            }
            message = grown;
        }
        if (!take(c, message + size, (size_t)length)) break;
        size += (size_t)length;
        message[size] = '\0';
        if (last) {
            wgf_net_priv_ws_push_message(ws, kind == WGF_NET_PRIV_WS_TEXT, message, size);
            message = NULL;
            size = 0;
            kind = 0;
        }
    }
    wgf_net_priv_ws_push_closed(ws, WGF_NET_PRIV_WS_LOST, lost, strlen(lost));
done:
    free(message);
}

void wgf_net_priv_ws_run(wgf_net_priv_ws_t *ws, const char *text)
{
    connection_t *c = (connection_t *)calloc(1, sizeof(*c));
    wgf_net_priv_ws_url_t url;
    char why[256] = "";
    if (c == NULL) {
        wgf_net_priv_ws_push_closed(ws, WGF_NET_PRIV_WS_LOST, why, 0);
        return;
    }
    wgf_net_priv_stream_thread_begin();
    wgf_net_priv_ws_parse(text, &url); /* a WebSocket's URL is one: it was checked */
    c->stream = wgf_net_priv_stream_open(url.host, url.port, url.secure, why, sizeof(why));
    if (c->stream != NULL && opened(c, &url, why, sizeof(why)) && !wgf_net_priv_ws_is_released(ws) &&
        wgf_net_priv_ws_writer_start(ws, &writer, c)) {
        wgf_net_priv_ws_push_open(ws);
        read_frames(ws, c);
        wgf_net_priv_ws_writer_end(ws);
    } else {
        wgf_net_priv_ws_push_closed(ws, WGF_NET_PRIV_WS_LOST, why, strlen(why));
    }
    if (c->stream != NULL) wgf_net_priv_stream_close(c->stream);
    wgf_net_priv_stream_thread_end();
    free(c);
}
