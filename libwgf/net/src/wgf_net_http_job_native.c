#include "wgf_net_http_job_priv.h"

#include <stdlib.h>
#include <string.h>

#include "wgf_core_format_priv.h"
#include "wgf_core_thread_priv.h"
#include "wgf_net_http_priv.h"

/* Each request is made on a thread of its own, and waited for there. An abandoned one's thread
 * finishes it and frees the job: the system's clients can't all be stopped from outside. */

struct wgf_net_priv_http_job_t {
    wgf_net_priv_http_request_t *request;
    wgf_net_priv_http_t http;
    bool ok, ended, abandoned; /* ended and abandoned: under the lock */
};

static wgf_core_priv_mutex_t lock;
static bool locked_ready;

static void job_free(wgf_net_priv_http_job_t *job)
{
    wgf_net_priv_http_free(&job->http);
    wgf_net_priv_http_request_free(job->request);
    free(job);
}

static void run(void *arg)
{
    wgf_net_priv_http_job_t *job = (wgf_net_priv_http_job_t *)arg;
    const bool ok = wgf_net_priv_http_perform(&job->http);
    bool abandoned;
    wgf_core_priv_mutex_lock(&lock);
    job->ok = ok;
    job->ended = true;
    abandoned = job->abandoned;
    wgf_core_priv_mutex_unlock(&lock);
    if (abandoned) job_free(job);
}

wgf_net_priv_http_job_t *wgf_net_priv_http_job_start(wgf_net_priv_http_request_t *request)
{
    wgf_net_priv_http_job_t *job = (wgf_net_priv_http_job_t *)calloc(1, sizeof(*job));
    wgf_core_priv_thread_t thread;
    if (job == NULL) return NULL;
    if (!locked_ready) {
        wgf_core_priv_mutex_init(&lock); /* never destroyed: a thread may outlast the run */
        locked_ready = true;
    }
    wgf_net_priv_http_install();
    job->request = request;
    job->http.method = request->method;
    job->http.url = request->url;
    job->http.headers = request->headers;
    job->http.data = request->data;
    job->http.data_size = request->size;
    job->http.timeout_ms = request->timeout_ms;
    if (!wgf_core_priv_thread_create(&thread, run, job)) {
        free(job);
        return NULL;
    }
    wgf_core_priv_thread_detach(&thread);
    return job;
}

bool wgf_net_priv_http_job_poll(wgf_net_priv_http_job_t *job, wgf_net_priv_http_answer_t *answer)
{
    bool ended;
    wgf_core_priv_mutex_lock(&lock);
    ended = job->ended;
    wgf_core_priv_mutex_unlock(&lock);
    if (!ended) return false;
    memset(answer, 0, sizeof(*answer));
    answer->answered = job->ok;
    answer->status = job->http.status;
    wgf_core_priv_format(answer->why, sizeof(answer->why), "%s",
                         job->http.why[0] != '\0' ? job->http.why : "the request failed");
    if (job->ok) { /* the answer's now */
        answer->headers = job->http.response_headers;
        answer->body = job->http.body;
        answer->size = job->http.body_size;
        job->http.response_headers = NULL;
        job->http.body = NULL;
    }
    job_free(job);
    return true;
}

void wgf_net_priv_http_job_abandon(wgf_net_priv_http_job_t *job)
{
    bool ended;
    wgf_core_priv_mutex_lock(&lock);
    ended = job->ended;
    job->abandoned = true;
    wgf_core_priv_mutex_unlock(&lock);
    if (ended) job_free(job);
}
