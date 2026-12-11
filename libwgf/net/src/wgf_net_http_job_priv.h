#ifndef WGF_NET_HTTP_JOB_PRIV_H
#define WGF_NET_HTTP_JOB_PRIV_H

#include <stdbool.h>
#include <stddef.h>

/* A request of wgf_http.h's as a platform makes it: a thread and the system's client natively
 * (wgf_net_http_job_native.c), the browser's fetch on the web (wgf_net_http_job_web.c). */

typedef struct wgf_net_priv_http_request_t {
    char method[16];
    char *url, *headers; /* malloc'd; headers NULL for none */
    unsigned char *data; /* malloc'd; NULL for none */
    size_t size;
    int timeout_ms; /* 0: none */
} wgf_net_priv_http_request_t;

typedef struct wgf_net_priv_http_answer_t {
    bool answered; /* false: failed, `why` */
    int status;
    char *headers;       /* malloc'd, "name: value\n" lines; NULL for none */
    unsigned char *body; /* malloc'd, NUL-ended; NULL for none */
    size_t size;
    char why[256];
} wgf_net_priv_http_answer_t;

typedef struct wgf_net_priv_http_job_t wgf_net_priv_http_job_t;

void wgf_net_priv_http_request_free(wgf_net_priv_http_request_t *request);
/* Starts a request, which it then owns; NULL, the request the caller's still, when it can't. */
wgf_net_priv_http_job_t *wgf_net_priv_http_job_start(wgf_net_priv_http_request_t *request);
/* Whether the job has ended; `answer` is then the caller's to free, and the job is gone. */
bool wgf_net_priv_http_job_poll(wgf_net_priv_http_job_t *job, wgf_net_priv_http_answer_t *answer);
/* A job let go of before it has ended. */
void wgf_net_priv_http_job_abandon(wgf_net_priv_http_job_t *job);

#endif
