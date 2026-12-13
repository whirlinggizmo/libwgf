#include "wgf_net_webtransport_priv.h"

#include <emscripten/em_js.h>
#include <stdlib.h>
#include <string.h>


/* The browser's WebTransport. What happens on it waits in JS until the poll requests it: JS never
 * calls into C, so C doesn't export anything. The JS stores its state under quoted keys, which a
 * minifier leaves alone. The other end's messages' stream arrives as bytes, framed here in C as
 * natively (wgf_net_priv_wt_frames_feed). */

typedef struct pending_t {
    struct pending_t *next;
    unsigned char *data;
    size_t size;
} pending_t;

struct wgf_net_priv_wt_t {
    int id;
    wgf_net_priv_wt_frames_t frames;
    pending_t *first, *last; /* messages framed, not yet polled */
    bool too_large;
};

static int last_id;

/* JS's events: 1 open (code: the largest datagram), 2 a datagram, 3 bytes of the other end's
 * messages' stream, 4 closed (code, and its reason's bytes). */
EM_JS(void, wgf_net_js_wt_open, (int id, const char *url, const unsigned char *hash), {
    const all = Module["wgf_webtransports"] || (Module["wgf_webtransports"] = new Map());
    const entry = {"transport": null, "messages": null, "datagrams": null, "events": [], "closed": false};
    const encoder = new TextEncoder();
    const happened = (kind, code, bytes) => entry["events"].push({"kind": kind, "code": code, "bytes": bytes});
    const closed = (code, reason) => {
        if (entry["closed"]) return;
        entry["closed"] = true;
        happened(4, code, encoder.encode(reason));
    };
    all.set(id, entry);
    let transport;
    try {
        const options = {};
        if (hash) {
            options["serverCertificateHashes"] = [{"algorithm": "sha-256", "value": HEAPU8.slice(hash, hash + 32)}];
        }
        transport = new WebTransport(UTF8ToString(url), options);
    } catch (e) {
        closed(-1, typeof WebTransport === "undefined" ? "WebTransport isn't in this browser"
                                                       : String(e && e.message || e));
        return;
    }
    entry["transport"] = transport;
    transport.closed.then((info) => closed(info && info["closeCode"] || 0, info && info["reason"] || ""),
                          (e) => closed(-1, String(e && e.message || e)));
    const read = async (stream, kind) => {
        const reader = stream.getReader();
        for (;;) {
            const got = await reader.read();
            if (got.done) return;
            happened(kind, 0, new Uint8Array(got.value));
        }
    };
    transport.ready.then(async () => {
        const send = await transport.createUnidirectionalStream();
        entry["messages"] = send.getWriter();
        entry["datagrams"] = transport.datagrams.writable.getWriter();
        happened(1, transport.datagrams.maxDatagramSize || 1200, new Uint8Array(0));
        read(transport.datagrams.readable, 2).catch(() => {});
        if (typeof transport.getStats === "function") { /* its statistics, refreshed every half second */
            const refresh = () => transport.getStats().then((stats) => { entry["stats"] = stats; }, () => {});
            refresh();
            entry["timer"] = setInterval(() => entry["closed"] ? clearInterval(entry["timer"]) : refresh(), 500);
        }
        const incoming = transport.incomingUnidirectionalStreams.getReader();
        const first = await incoming.read();
        if (!first.done) read(first.value, 3).catch(() => {});
    }).catch(() => {}); /* a failure arrives as closed */
})

/* The oldest event's kind, with its code and size; 0 for none. */
EM_JS(int, wgf_net_js_wt_next, (int id, int *code, int *size), {
    const event = Module["wgf_webtransports"].get(id)["events"][0];
    if (!event) return 0;
    HEAP32[code >> 2] = event["code"];
    HEAP32[size >> 2] = event["bytes"].length;
    return event["kind"];
})

/* It, taken: its bytes written to `out`, or dropped where that is 0. */
EM_JS(void, wgf_net_js_wt_take, (int id, unsigned char *out), {
    const event = Module["wgf_webtransports"].get(id)["events"].shift();
    if (out) HEAPU8.set(event["bytes"], out);
})

EM_JS(int, wgf_net_js_wt_send, (int id, int message, const unsigned char *data, int size), {
    const entry = Module["wgf_webtransports"].get(id);
    const writer = entry && entry[message ? "messages" : "datagrams"];
    if (!writer || entry["closed"]) return 0;
    writer.write(HEAPU8.slice(data, data + size)).catch(() => {});
    return 1;
})

/* A statistic, as wgf_net_stat_t names it, from its last getStats; -1 where it isn't had. */
EM_JS(double, wgf_net_js_wt_stat, (int id, int stat), {
    const entry = Module["wgf_webtransports"].get(id);
    const stats = entry && entry["stats"];
    const name = ["smoothedRtt", "minRtt", "rttVariation", "packetsSent", "packetsLost", "bytesSent",
                  "bytesReceived"][stat];
    const value = stats && name ? stats[name] : undefined;
    return typeof value === "number" ? value : (typeof value === "bigint" ? Number(value) : -1);
})

EM_JS(void, wgf_net_js_wt_release, (int id), {
    const entry = Module["wgf_webtransports"].get(id);
    Module["wgf_webtransports"].delete(id);
    if (entry && entry["timer"]) clearInterval(entry["timer"]);
    if (!entry || !entry["transport"] || entry["closed"]) return;
    entry["closed"] = true;
    try { entry["transport"].close({"closeCode": 0, "reason": ""}); } catch (e) {}
})

wgf_net_priv_wt_t *wgf_net_priv_wt_open(const char *url, const uint8_t *hash)
{
    wgf_net_priv_wt_t *wt = (wgf_net_priv_wt_t *)calloc(1, sizeof(*wt));
    if (wt == NULL) return NULL;
    wt->id = ++last_id;
    wgf_net_js_wt_open(wt->id, url, hash);
    return wt;
}

bool wgf_net_priv_wt_send_datagram(wgf_net_priv_wt_t *wt, const unsigned char *data, size_t size)
{
    return wgf_net_js_wt_send(wt->id, 0, data, (int)size) != 0;
}

bool wgf_net_priv_wt_send_message(wgf_net_priv_wt_t *wt, const unsigned char *data, size_t size)
{
    unsigned char header[8], *framed;
    const size_t header_size = wgf_net_priv_wt_varint((uint64_t)size, header);
    bool sent;
    framed = (unsigned char *)malloc(header_size + size);
    if (framed == NULL) return false;
    memcpy(framed, header, header_size);
    if (size > 0) memcpy(framed + header_size, data, size);
    sent = wgf_net_js_wt_send(wt->id, 1, framed, (int)(header_size + size)) != 0;
    free(framed);
    return sent;
}

static void framed(void *context, unsigned char *data, size_t size)
{
    wgf_net_priv_wt_t *wt = (wgf_net_priv_wt_t *)context;
    pending_t *message = (pending_t *)calloc(1, sizeof(*message));
    if (message == NULL) {
        free(data);
        return;
    }
    message->data = data;
    message->size = size;
    if (wt->last != NULL) wt->last->next = message;
    else wt->first = message;
    wt->last = message;
}

static unsigned char *text_copy(const char *text)
{
    const size_t size = strlen(text);
    unsigned char *out = (unsigned char *)malloc(size + 1);
    if (out != NULL) memcpy(out, text, size + 1);
    return out;
}

wgf_net_priv_wt_event_t wgf_net_priv_wt_poll(wgf_net_priv_wt_t *wt)
{
    wgf_net_priv_wt_event_t event = {WGF_NET_PRIV_WT_EVENT_NONE, NULL, 0, 0, 0};
    for (;;) {
        int code = 0, size = 0, kind;
        unsigned char *data;
        if (wt->first != NULL) { /* a message framed */
            pending_t *message = wt->first;
            wt->first = message->next;
            if (wt->first == NULL) wt->last = NULL;
            event.kind = WGF_NET_PRIV_WT_EVENT_MESSAGE;
            event.data = message->data;
            event.size = message->size;
            free(message);
            return event;
        }
        if (wt->too_large) {
            wt->too_large = false;
            wgf_net_js_wt_release(wt->id);
            event.kind = WGF_NET_PRIV_WT_EVENT_CLOSED;
            event.code = WGF_NET_PRIV_WT_LOST;
            event.data = text_copy("a message is larger than 16 MB");
            return event;
        }
        kind = wgf_net_js_wt_next(wt->id, &code, &size);
        if (kind == 0) return event;
        data = kind == 1 ? NULL : (unsigned char *)malloc((size_t)size + 1);
        wgf_net_js_wt_take(wt->id, data);
        if (data != NULL) data[size] = '\0';
        if (kind == 3) { /* the messages' bytes */
            if (data != NULL && !wgf_net_priv_wt_frames_feed(&wt->frames, data, (size_t)size, framed, wt)) {
                wt->too_large = true;
            }
            free(data);
            continue;
        }
        if (data == NULL && kind != 1 && kind != 4) continue; /* no memory for a datagram: dropped */
        event.kind = kind == 1 ? WGF_NET_PRIV_WT_EVENT_OPEN
                     : kind == 2 ? WGF_NET_PRIV_WT_EVENT_DATAGRAM
                                 : WGF_NET_PRIV_WT_EVENT_CLOSED;
        event.data = data;
        event.size = (size_t)size;
        event.code = kind == 4 ? code : 0;
        event.max_datagram = kind == 1 ? code : 0;
        return event;
    }
}

double wgf_net_priv_wt_stat(wgf_net_priv_wt_t *wt, int stat)
{
    return wgf_net_js_wt_stat(wt->id, stat);
}

void wgf_net_priv_wt_release(wgf_net_priv_wt_t *wt)
{
    wgf_net_js_wt_release(wt->id);
    while (wt->first != NULL) {
        pending_t *next = wt->first->next;
        free(wt->first->data);
        free(wt->first);
        wt->first = next;
    }
    wgf_net_priv_wt_frames_free(&wt->frames);
    free(wt);
}

void wgf_net_priv_wt_tick(bool all)
{
    (void)all;
}
