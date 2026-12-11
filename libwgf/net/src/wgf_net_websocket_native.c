#include "wgf_net_websocket_native_priv.h"

#include <stdlib.h>
#include <string.h>

#include "wgf_core_os_priv.h"
#include "wgf_net_http_priv.h"

/* A native WebSocket: a reading thread, the system's own (wgf_net_priv_ws_run), and a writing
 * one, which waits for what the application sends. All they share with the main thread is under
 * the WebSocket's lock. It is freed by whichever lets go of it last: the main thread, or the
 * reading one as it ends. */

typedef struct frame_t {
    struct frame_t *next;
    int opcode;
    unsigned char *data;
    size_t size;
} frame_t;

typedef struct event_t {
    struct event_t *next;
    wgf_net_priv_ws_event_t event;
} event_t;

struct wgf_net_priv_ws_t {
    char *url;
    wgf_core_priv_mutex_t lock;
    wgf_core_priv_cond_t changed; /* the writer's: a frame, or the end */
    frame_t *out, *out_last;
    event_t *in, *in_last;
    bool released, ended; /* by the main thread; the reading one */
    bool reading;         /* until the read has ended: the writer's to end with it */
    const wgf_net_priv_ws_writer_t *writer;
    void *connection;
    wgf_core_priv_thread_t writing;
};

static unsigned char *copy_of(const unsigned char *data, size_t size)
{
    unsigned char *copy = (unsigned char *)malloc(size + 1);
    if (copy == NULL) return NULL;
    if (size > 0) memcpy(copy, data, size);
    copy[size] = '\0';
    return copy;
}

static void ws_free(wgf_net_priv_ws_t *ws)
{
    while (ws->out != NULL) {
        frame_t *next = ws->out->next;
        free(ws->out->data);
        free(ws->out);
        ws->out = next;
    }
    while (ws->in != NULL) {
        event_t *next = ws->in->next;
        free(ws->in->event.data);
        free(ws->in);
        ws->in = next;
    }
    wgf_core_priv_cond_destroy(&ws->changed);
    wgf_core_priv_mutex_destroy(&ws->lock);
    free(ws->url);
    free(ws);
}

/* ---- the reading thread's ---------------------------------------------------------------- */

static void push(wgf_net_priv_ws_t *ws, wgf_net_priv_ws_event_t event)
{
    event_t *added = (event_t *)calloc(1, sizeof(*added));
    if (added == NULL) {
        free(event.data);
        return;
    }
    added->event = event;
    wgf_core_priv_mutex_lock(&ws->lock);
    if (ws->in_last != NULL) ws->in_last->next = added;
    else ws->in = added;
    ws->in_last = added;
    wgf_core_priv_mutex_unlock(&ws->lock);
}

void wgf_net_priv_ws_push_open(wgf_net_priv_ws_t *ws)
{
    push(ws, (wgf_net_priv_ws_event_t){.kind = WGF_NET_PRIV_WS_EVENT_OPEN});
}

void wgf_net_priv_ws_push_message(wgf_net_priv_ws_t *ws, bool text, unsigned char *data, size_t size)
{
    push(ws, (wgf_net_priv_ws_event_t){
                 .kind = WGF_NET_PRIV_WS_EVENT_MESSAGE, .text = text, .data = data, .size = size});
}

void wgf_net_priv_ws_push_closed(wgf_net_priv_ws_t *ws, int code, const char *reason, size_t size)
{
    push(ws, (wgf_net_priv_ws_event_t){.kind = WGF_NET_PRIV_WS_EVENT_CLOSED,
                                       .data = copy_of((const unsigned char *)reason, size),
                                       .size = size,
                                       .code = code});
}

bool wgf_net_priv_ws_is_released(wgf_net_priv_ws_t *ws)
{
    bool released;
    wgf_core_priv_mutex_lock(&ws->lock);
    released = ws->released;
    wgf_core_priv_mutex_unlock(&ws->lock);
    return released;
}

static void run(void *arg)
{
    wgf_net_priv_ws_t *ws = (wgf_net_priv_ws_t *)arg;
    bool released;
    wgf_net_priv_ws_run(ws, ws->url);
    wgf_core_priv_mutex_lock(&ws->lock);
    ws->ended = true;
    released = ws->released;
    wgf_core_priv_mutex_unlock(&ws->lock);
    if (released) ws_free(ws);
}

/* ---- the writing thread ------------------------------------------------------------------ */

static void write_frames(void *arg)
{
    static const unsigned char done[2] = {1000 >> 8, 1000 & 0xFF}; /* a close's code: done */
    wgf_net_priv_ws_t *ws = (wgf_net_priv_ws_t *)arg;
    const wgf_net_priv_ws_writer_t *writer = ws->writer;
    bool sending = true, closing = false;
    int i;
    if (writer->begin != NULL) writer->begin();
    wgf_core_priv_mutex_lock(&ws->lock);
    while (!closing && (ws->reading || ws->out != NULL)) { /* what is queued as a read ends is sent: a close's answer */
        frame_t *frame = ws->out;
        if (frame == NULL && !ws->released) {
            wgf_core_priv_cond_wait(&ws->changed, &ws->lock);
            continue;
        }
        if (frame != NULL) {
            ws->out = frame->next;
            if (ws->out == NULL) ws->out_last = NULL;
        }
        wgf_core_priv_mutex_unlock(&ws->lock);
        if (frame != NULL) {
            sending = sending && writer->send(ws->connection, frame->opcode, frame->data, frame->size);
            closing = frame->opcode == WGF_NET_PRIV_WS_CLOSE || !sending;
            free(frame->data);
            free(frame);
        } else { /* let go of, and all it sent is sent */
            writer->send(ws->connection, WGF_NET_PRIV_WS_CLOSE, done, sizeof(done));
            closing = true;
        }
        wgf_core_priv_mutex_lock(&ws->lock);
    }
    for (i = 0; i < 20 && ws->reading && sending; i++) { /* a second for the host's own close */
        wgf_core_priv_mutex_unlock(&ws->lock);
        wgf_core_priv_os_sleep(0.05);
        wgf_core_priv_mutex_lock(&ws->lock);
    }
    if (ws->reading) writer->stop(ws->connection);
    wgf_core_priv_mutex_unlock(&ws->lock);
    if (writer->end != NULL) writer->end();
}

bool wgf_net_priv_ws_writer_start(wgf_net_priv_ws_t *ws, const wgf_net_priv_ws_writer_t *writer, void *connection)
{
    ws->writer = writer;
    ws->connection = connection;
    ws->reading = true;
    if (wgf_core_priv_thread_create(&ws->writing, write_frames, ws)) return true;
    ws->reading = false;
    return false;
}

void wgf_net_priv_ws_writer_end(wgf_net_priv_ws_t *ws)
{
    wgf_core_priv_mutex_lock(&ws->lock);
    ws->reading = false;
    wgf_core_priv_cond_broadcast(&ws->changed);
    wgf_core_priv_mutex_unlock(&ws->lock);
    wgf_core_priv_thread_join(&ws->writing);
}

void wgf_net_priv_ws_queue(wgf_net_priv_ws_t *ws, int opcode, const unsigned char *data, size_t size)
{
    frame_t *frame = (frame_t *)calloc(1, sizeof(*frame));
    if (frame != NULL) frame->data = copy_of(data, size);
    if (frame == NULL || frame->data == NULL) {
        free(frame);
        return;
    }
    frame->opcode = opcode;
    frame->size = size;
    wgf_core_priv_mutex_lock(&ws->lock);
    if (ws->out_last != NULL) ws->out_last->next = frame;
    else ws->out = frame;
    ws->out_last = frame;
    wgf_core_priv_cond_broadcast(&ws->changed);
    wgf_core_priv_mutex_unlock(&ws->lock);
}

/* ---- the main thread's ------------------------------------------------------------------- */

wgf_net_priv_ws_t *wgf_net_priv_ws_open(const char *url)
{
    wgf_net_priv_ws_t *ws = (wgf_net_priv_ws_t *)calloc(1, sizeof(*ws));
    wgf_core_priv_thread_t thread;
    if (ws == NULL) return NULL;
    wgf_net_priv_http_install(); /* the client it is made through */
    wgf_core_priv_mutex_init(&ws->lock);
    wgf_core_priv_cond_init(&ws->changed);
    ws->url = (char *)copy_of((const unsigned char *)url, strlen(url));
    if (ws->url == NULL || !wgf_core_priv_thread_create(&thread, run, ws)) {
        ws_free(ws);
        return NULL;
    }
    wgf_core_priv_thread_detach(&thread);
    return ws;
}

bool wgf_net_priv_ws_send(wgf_net_priv_ws_t *ws, bool text, const unsigned char *data, size_t size)
{
    wgf_net_priv_ws_queue(ws, text ? WGF_NET_PRIV_WS_TEXT : WGF_NET_PRIV_WS_BINARY, data, size);
    return true;
}

wgf_net_priv_ws_event_t wgf_net_priv_ws_poll(wgf_net_priv_ws_t *ws)
{
    wgf_net_priv_ws_event_t event = {WGF_NET_PRIV_WS_EVENT_NONE, false, NULL, 0, 0};
    event_t *taken;
    wgf_core_priv_mutex_lock(&ws->lock);
    taken = ws->in;
    if (taken != NULL) {
        ws->in = taken->next;
        if (ws->in == NULL) ws->in_last = NULL;
    }
    wgf_core_priv_mutex_unlock(&ws->lock);
    if (taken != NULL) {
        event = taken->event;
        free(taken);
    }
    return event;
}

void wgf_net_priv_ws_release(wgf_net_priv_ws_t *ws)
{
    bool ended;
    wgf_core_priv_mutex_lock(&ws->lock);
    ws->released = true;
    ended = ws->ended;
    wgf_core_priv_cond_broadcast(&ws->changed);
    wgf_core_priv_mutex_unlock(&ws->lock);
    if (ended) ws_free(ws);
}
