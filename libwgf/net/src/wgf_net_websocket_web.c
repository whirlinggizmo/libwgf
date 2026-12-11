#include "wgf_net_websocket_priv.h"

#include <emscripten/em_js.h>
#include <stdlib.h>

/* The browser's WebSocket. What happens on it waits in JS until the poll requests it: JS never
 * calls into C, so C doesn't export anything. The JS stores its state under quoted keys, which a
 * minifier leaves alone. */

struct wgf_net_priv_ws_t {
    int id;
};

static int last_id;

/* An event: its kind (wgf_net_priv_ws_event_kind_t's number), and its message's or its close's. */
EM_JS(void, wgf_net_js_ws_open, (int id, const char *url, int most), {
    const all = Module["wgf_websockets"] || (Module["wgf_websockets"] = new Map());
    const entry = {"socket": null, "events": []};
    const happened = (kind, text, code, bytes) => {
        entry["events"].push({"kind": kind, "text": text, "code": code, "bytes": bytes});
    };
    const encoder = new TextEncoder();
    all.set(id, entry);
    let socket;
    try {
        socket = new WebSocket(UTF8ToString(url));
    } catch (e) {
        happened(3, 0, 1006, encoder.encode(String(e && e.message || e)));
        return;
    }
    entry["socket"] = socket;
    socket.binaryType = "arraybuffer";
    socket.onopen = () => happened(1, 0, 0, new Uint8Array(0));
    socket.onclose = (e) => happened(3, 0, e.code, encoder.encode(e.reason));
    socket.onmessage = (e) => {
        const text = typeof e.data === "string";
        const bytes = text ? encoder.encode(e.data) : new Uint8Array(e.data);
        if (bytes.length <= most) {
            happened(2, text ? 1 : 0, 0, bytes);
            return;
        }
        socket.onopen = socket.onclose = socket.onmessage = null;
        socket.close();
        happened(3, 0, 1009, encoder.encode("a message is larger than 16 MB"));
    };
})

/* The oldest event's kind, with the rest of it; 0 for none. */
EM_JS(int, wgf_net_js_ws_next, (int id, int *text, int *code, int *size), {
    const event = Module["wgf_websockets"].get(id)["events"][0];
    if (!event) return 0;
    HEAP32[text >> 2] = event["text"];
    HEAP32[code >> 2] = event["code"];
    HEAP32[size >> 2] = event["bytes"].length;
    return event["kind"];
})

/* It, taken: its bytes written to `out`, or dropped where that is 0. */
EM_JS(void, wgf_net_js_ws_take, (int id, unsigned char *out), {
    const event = Module["wgf_websockets"].get(id)["events"].shift();
    if (out) HEAPU8.set(event["bytes"], out);
})

EM_JS(int, wgf_net_js_ws_send, (int id, int text, const unsigned char *data, int size), {
    const socket = Module["wgf_websockets"].get(id)["socket"];
    if (!socket || socket.readyState !== 1) return 0;
    const bytes = HEAPU8.slice(data, data + size);
    socket.send(text ? new TextDecoder().decode(bytes) : bytes);
    return 1;
})

EM_JS(void, wgf_net_js_ws_release, (int id), {
    const socket = Module["wgf_websockets"].get(id)["socket"];
    Module["wgf_websockets"].delete(id);
    if (!socket) return;
    socket.onopen = socket.onclose = socket.onmessage = null;
    socket.close(1000);
})

wgf_net_priv_ws_t *wgf_net_priv_ws_open(const char *url)
{
    wgf_net_priv_ws_t *ws = (wgf_net_priv_ws_t *)malloc(sizeof(*ws));
    if (ws == NULL) return NULL;
    ws->id = ++last_id;
    wgf_net_js_ws_open(ws->id, url, WGF_NET_PRIV_WS_MESSAGE_MAX);
    return ws;
}

bool wgf_net_priv_ws_send(wgf_net_priv_ws_t *ws, bool text, const unsigned char *data, size_t size)
{
    return wgf_net_js_ws_send(ws->id, text ? 1 : 0, data, (int)size) != 0;
}

wgf_net_priv_ws_event_t wgf_net_priv_ws_poll(wgf_net_priv_ws_t *ws)
{
    wgf_net_priv_ws_event_t event = {WGF_NET_PRIV_WS_EVENT_NONE, false, NULL, 0, 0};
    int text = 0, code = 0, size = 0;
    const int kind = wgf_net_js_ws_next(ws->id, &text, &code, &size);
    if (kind == 0) return event;
    if (kind != WGF_NET_PRIV_WS_EVENT_OPEN) {
        event.data = (unsigned char *)malloc((size_t)size + 1);
        if (event.data == NULL && kind == WGF_NET_PRIV_WS_EVENT_MESSAGE) { /* no memory for it: dropped */
            wgf_net_js_ws_take(ws->id, NULL);
            return event;
        }
    }
    event.kind = (wgf_net_priv_ws_event_kind_t)kind;
    event.text = text != 0;
    event.code = code;
    event.size = (size_t)size;
    wgf_net_js_ws_take(ws->id, event.data);
    if (event.data != NULL) event.data[size] = '\0';
    return event;
}

void wgf_net_priv_ws_release(wgf_net_priv_ws_t *ws)
{
    wgf_net_js_ws_release(ws->id);
    free(ws);
}
