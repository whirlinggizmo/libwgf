#include "wgf_net_http_job_priv.h"

#include <emscripten/em_js.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_core_format_priv.h"

/* The browser's fetch. Its answer waits in JS until the task's poll requests it: JS never calls
 * into C, so C doesn't export anything. The JS stores its state under quoted keys, which a
 * minifier leaves alone. */

#define BODY_MAX (64 * 1024 * 1024)

struct wgf_net_priv_http_job_t {
    int id;
};

static int last_id;

EM_JS(void, wgf_net_js_http_start, (int id, const char *method, const char *url, const char *headers,
                                    const unsigned char *data, int size, int timeout_ms), {
    const all = Module["wgf_http"] || (Module["wgf_http"] = new Map());
    const address = UTF8ToString(url); /* now: the caller frees it, and fetch is called later */
    const controller = new AbortController();
    const entry = {"done": false, "status": 0, "headers": "", "bytes": null, "why": "", "controller": controller};
    const init = {method: UTF8ToString(method), credentials: "same-origin", signal: controller.signal,
                  cache: "no-store"};
    let timedOut = false;
    const timer = timeout_ms > 0 ? setTimeout(() => { timedOut = true; controller.abort(); }, timeout_ms) : 0;
    const finish = () => { clearTimeout(timer); entry["done"] = true; };
    all.set(id, entry);
    if (size > 0) init.body = HEAPU8.slice(data, data + size);
    try {
        init.headers = UTF8ToString(headers).split("\n").filter((line) => line.trim()).map((line) => {
            const colon = line.indexOf(":");
            return [line.slice(0, colon).trim(), line.slice(colon + 1).trim()];
        });
    } catch (e) {
    }
    Promise.resolve().then(() => fetch(address, init))
        .then((response) => {
            response.headers.forEach((value, name) => { entry["headers"] += name + ": " + value + "\n"; });
            entry["status"] = response.status;
            return response.arrayBuffer();
        })
        .then((buffer) => { entry["bytes"] = new Uint8Array(buffer); finish(); })
        .catch((e) => {
            entry["bytes"] = null;
            entry["why"] = timedOut ? "the request took too long" : String(e && e.message || e);
            finish();
        });
})

/* 1 once fetch `id` has answered, with its status and its headers' and body's sizes; -1 once it
 * has failed, with why; 0 until then. */
EM_JS(int, wgf_net_js_http_poll, (int id, int *status, int *headers_size, int *size, char *why, int why_size), {
    const entry = Module["wgf_http"].get(id);
    if (!entry["done"]) return 0;
    if (!entry["bytes"]) {
        stringToUTF8(entry["why"], why, why_size);
        return -1;
    }
    HEAP32[status >> 2] = entry["status"];
    HEAP32[headers_size >> 2] = lengthBytesUTF8(entry["headers"]) + 1;
    HEAP32[size >> 2] = entry["bytes"].length;
    return 1;
})

EM_JS(void, wgf_net_js_http_take, (int id, char *headers, int headers_size, unsigned char *body), {
    const entry = Module["wgf_http"].get(id);
    stringToUTF8(entry["headers"], headers, headers_size);
    HEAPU8.set(entry["bytes"], body);
})

EM_JS(void, wgf_net_js_http_end, (int id), {
    const entry = Module["wgf_http"].get(id);
    Module["wgf_http"].delete(id);
    if (entry && !entry["done"]) entry["controller"].abort();
})

wgf_net_priv_http_job_t *wgf_net_priv_http_job_start(wgf_net_priv_http_request_t *request)
{
    wgf_net_priv_http_job_t *job = (wgf_net_priv_http_job_t *)malloc(sizeof(*job));
    if (job == NULL) return NULL;
    job->id = ++last_id;
    wgf_net_js_http_start(job->id, request->method, request->url, request->headers != NULL ? request->headers : "",
                          request->data, (int)request->size, request->timeout_ms);
    wgf_net_priv_http_request_free(request); /* copied into JS */
    return job;
}

bool wgf_net_priv_http_job_poll(wgf_net_priv_http_job_t *job, wgf_net_priv_http_answer_t *answer)
{
    int status = 0, headers_size = 0, size = 0, ended;
    memset(answer, 0, sizeof(*answer));
    ended = wgf_net_js_http_poll(job->id, &status, &headers_size, &size, answer->why, (int)sizeof(answer->why));
    if (ended == 0) return false;
    if (ended > 0 && size > BODY_MAX) {
        wgf_core_priv_format(answer->why, sizeof(answer->why), "the response is larger than 64 MB");
    } else if (ended > 0) {
        answer->headers = (char *)malloc((size_t)headers_size);
        answer->body = (unsigned char *)malloc((size_t)size + 1);
        if (answer->headers != NULL && answer->body != NULL) {
            wgf_net_js_http_take(job->id, answer->headers, headers_size, answer->body);
            answer->body[size] = '\0';
            answer->answered = true;
            answer->status = status;
            answer->size = (size_t)size;
        } else {
            free(answer->headers);
            free(answer->body);
            answer->headers = NULL;
            answer->body = NULL;
            wgf_core_priv_format(answer->why, sizeof(answer->why), "out of memory");
        }
    }
    wgf_net_priv_http_job_abandon(job);
    return true;
}

void wgf_net_priv_http_job_abandon(wgf_net_priv_http_job_t *job)
{
    wgf_net_js_http_end(job->id);
    free(job);
}
