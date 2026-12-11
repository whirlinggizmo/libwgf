#include "wgf_http.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_core_format_priv.h"
#include "wgf_core_handle_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_log.h"
#include "wgf_net_http_job_priv.h"

/* HTTP requests (wgf_http.h): tasks of a pool of their own ("net.http_task"), each a job the
 * platform makes (wgf_net_http_job_priv.h). A part, installed by the first request: at each
 * frame's start the jobs that have ended become their tasks' answers, and the tasks waiting are
 * started while fewer than six jobs are out. */

#define TASKS_MAX 1024
#define JOBS_MAX 6
#define TIMEOUT_DEFAULT 30.0f

typedef struct task_t {
    wgf_http_task_status_t status;
    wgf_net_priv_http_request_t *request; /* waiting to be started */
    wgf_net_priv_http_job_t *job;         /* out */
    wgf_net_priv_http_answer_t answer;
    uint64_t order; /* started in the order requested */
} task_t;

static struct {
    bool ready, timeout_set;
    float timeout;
    uint64_t orders;
    wgf_core_priv_handle_pool_t pool;
    task_t *tasks;
} ht;

static task_t *task_of_at(wgf_http_task_t task, const char *caller)
{
    uint16_t index;
    if (!ht.ready || !wgf_core_priv_handle_pool_resolve_at(&ht.pool, task, &index, caller)) return NULL;
    return &ht.tasks[index];
}
#define task_of(task) task_of_at((task), WGF_CORE_PRIV_CALLER)

static const task_t *done_of_at(wgf_http_task_t task, const char *caller)
{
    const task_t *task_ptr = task_of_at(task, caller);
    return task_ptr != NULL && task_ptr->status == WGF_HTTP_TASK_STATUS_DONE ? task_ptr : NULL;
}
#define done_of(task) done_of_at((task), WGF_CORE_PRIV_CALLER)

void wgf_net_priv_http_request_free(wgf_net_priv_http_request_t *request)
{
    if (request == NULL) return;
    free(request->url);
    free(request->headers);
    free(request->data);
    free(request);
}

/* What a task retains let go of, its job abandoned. */
static void task_clear(task_t *task_ptr)
{
    if (task_ptr->job != NULL) wgf_net_priv_http_job_abandon(task_ptr->job);
    wgf_net_priv_http_request_free(task_ptr->request);
    free(task_ptr->answer.headers);
    free(task_ptr->answer.body);
    memset(task_ptr, 0, sizeof(*task_ptr));
}

static void fail(task_t *task_ptr, const char *why)
{
    task_ptr->status = WGF_HTTP_TASK_STATUS_FAILED;
    wgf_core_priv_format(task_ptr->answer.why, sizeof(task_ptr->answer.why), "%s", why);
}

static void update(float dt)
{
    int out = 0, i;
    (void)dt;
    for (i = 1; i < ht.pool.capacity; i++) {
        task_t *task_ptr = &ht.tasks[i];
        if (!ht.pool.occupied[i] || task_ptr->job == NULL) continue;
        if (wgf_net_priv_http_job_poll(task_ptr->job, &task_ptr->answer)) {
            task_ptr->job = NULL;
            task_ptr->status =
                task_ptr->answer.answered ? WGF_HTTP_TASK_STATUS_DONE : WGF_HTTP_TASK_STATUS_FAILED;
        } else {
            out++;
        }
    }
    while (out < JOBS_MAX) {
        task_t *next = NULL;
        for (i = 1; i < ht.pool.capacity; i++) { /* the one that has waited longest */
            task_t *task_ptr = &ht.tasks[i];
            if (ht.pool.occupied[i] && task_ptr->request != NULL && (next == NULL || task_ptr->order < next->order)) {
                next = task_ptr;
            }
        }
        if (next == NULL) break;
        next->job = wgf_net_priv_http_job_start(next->request);
        if (next->job == NULL) {
            wgf_net_priv_http_request_free(next->request);
            fail(next, "the request couldn't be started");
        } else {
            out++;
        }
        next->request = NULL;
    }
}

static void stop(void)
{
    int i;
    for (i = 1; i < ht.pool.capacity; i++) {
        if (ht.pool.occupied[i]) task_clear(&ht.tasks[i]);
    }
    wgf_core_priv_handle_pool_destroy(&ht.pool);
    memset(&ht, 0, sizeof(ht));
}

static wgf_core_priv_part_t part = {.name = "http",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_ASSET,
                                    .order = WGF_CORE_PRIV_PART_HTTP,
                                    .update = update,
                                    .stop = stop};

static bool ready(void)
{
    if (!ht.ready) {
        ht.ready = wgf_core_priv_handle_pool_init(&ht.pool, WGF_CORE_PRIV_HANDLE_KIND_HTTP_TASK, (void **)&ht.tasks,
                                                  sizeof(task_t), 8, TASKS_MAX + 1);
    }
    if (ht.ready) wgf_core_priv_part_install(&part);
    return ht.ready;
}

/* ---- what is asked for, checked --------------------------------------------------------- */

static bool is_method(const char *method)
{
    size_t n = 0;
    if (method == NULL) return false;
    while (method[n] >= 'A' && method[n] <= 'Z') n++;
    return n > 0 && method[n] == '\0' && n < sizeof(((wgf_net_priv_http_request_t *)0)->method);
}

static bool starts(const char *text, const char *with)
{
    for (; *with != '\0'; text++, with++) {
        const char c = *text >= 'A' && *text <= 'Z' ? (char)(*text - 'A' + 'a') : *text;
        if (c != *with) return false;
    }
    return *text != '\0';
}

/* An http or https URL, without a space or a control character, which would end it early in a
 * request. */
static bool is_url(const char *url)
{
    if (url == NULL || !(starts(url, "http://") || starts(url, "https://"))) return false;
    for (; *url != '\0'; url++) {
        if ((unsigned char)*url <= ' ' || *url == 0x7F) return false;
    }
    return true;
}

static bool is_name_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           (c != '\0' && strchr("!#$%&'*+-.^_`|~", c) != NULL);
}

/* "Name: value" lines, a name of the characters HTTP allows, a value without a control one. */
static bool are_headers(const char *headers)
{
    const char *at = headers;
    if (headers == NULL) return true;
    while (*at != '\0') {
        const char *name = at;
        if (*at == '\n' || (at[0] == '\r' && at[1] == '\n')) { /* a blank line */
            at += *at == '\r' ? 2 : 1;
            continue;
        }
        while (is_name_char(*at)) at++;
        if (at == name || *at != ':') return false;
        while (*at != '\0' && *at != '\n') {
            const bool ends = at[0] == '\r' && at[1] == '\n';
            if (((unsigned char)*at < ' ' && *at != '\t' && !ends) || *at == 0x7F) return false;
            at++;
        }
        if (*at == '\n') at++;
    }
    return true;
}

static void *copy_of(const void *bytes, size_t size)
{
    char *copy = (char *)malloc(size + 1);
    if (copy == NULL) return NULL;
    memcpy(copy, bytes, size);
    copy[size] = '\0';
    return copy;
}

wgf_http_task_t wgf_http_request(const char *method, const char *url, const char *headers, const unsigned char *data,
                                 int size)
{
    const char *why = NULL;
    const bool has_headers = headers != NULL && headers[0] != '\0';
    const float seconds = wgf_http_get_timeout();
    wgf_net_priv_http_request_t *request;
    wgf_http_task_t task;
    task_t *task_ptr;
    uint16_t index;
    if (!is_method(method)) why = "the method isn't a word in capital letters";
    else if (!is_url(url)) why = "not an http or https URL";
    else if (!are_headers(headers)) why = "a header isn't \"Name: value\"";
    else if (size < 0 || (data == NULL && size > 0)) why = "a size without data";
    else if (size > 0 && (strcmp(method, "GET") == 0 || strcmp(method, "HEAD") == 0)) why = "a GET or a HEAD has data";
    if (why != NULL) {
        wgf_log_error("wgf_http_request: %s: %s", url != NULL ? url : "(NULL)", why);
        return 0;
    }
    if (!ready()) return 0;
    request = (wgf_net_priv_http_request_t *)calloc(1, sizeof(*request));
    if (request == NULL) return 0;
    wgf_core_priv_format(request->method, sizeof(request->method), "%s", method);
    request->url = (char *)copy_of(url, strlen(url));
    request->headers = has_headers ? (char *)copy_of(headers, strlen(headers)) : NULL;
    request->data = size > 0 ? (unsigned char *)copy_of(data, (size_t)size) : NULL;
    request->size = (size_t)size;
    request->timeout_ms = seconds > 0.0f ? (seconds < 2000000.0f ? (int)(seconds * 1000.0f) + 1 : 2000000000) : 0;
    task = request->url != NULL && (request->headers != NULL || !has_headers) && (request->data != NULL || size == 0)
               ? wgf_core_priv_handle_pool_alloc(&ht.pool)
               : 0;
    if (!wgf_core_priv_handle_pool_resolve(&ht.pool, task, &index)) {
        wgf_log_error("wgf_http_request: %s: no room for another request", url);
        wgf_net_priv_http_request_free(request);
        return 0;
    }
    task_ptr = &ht.tasks[index];
    memset(task_ptr, 0, sizeof(*task_ptr));
    task_ptr->status = WGF_HTTP_TASK_STATUS_PENDING;
    task_ptr->request = request;
    task_ptr->order = ++ht.orders;
    return task;
}

/* ---- its settings, and a task read ------------------------------------------------------- */

bool wgf_http_set_timeout(float seconds)
{
    if (!isfinite(seconds) || seconds < 0.0f || !ready()) return false;
    ht.timeout = seconds;
    ht.timeout_set = true;
    return true;
}

float wgf_http_get_timeout(void)
{
    return ht.timeout_set ? ht.timeout : TIMEOUT_DEFAULT;
}

wgf_http_task_status_t wgf_http_task_get_status(wgf_http_task_t task)
{
    const task_t *task_ptr = task_of(task);
    return task_ptr != NULL ? task_ptr->status : WGF_HTTP_TASK_STATUS_NONE;
}

int wgf_http_task_get_response_code(wgf_http_task_t task)
{
    const task_t *task_ptr = done_of(task);
    return task_ptr != NULL ? task_ptr->answer.status : 0;
}

const char *wgf_http_task_get_headers(wgf_http_task_t task)
{
    const task_t *task_ptr = done_of(task);
    return task_ptr != NULL && task_ptr->answer.headers != NULL ? task_ptr->answer.headers : "";
}

const char *wgf_http_task_get_error(wgf_http_task_t task)
{
    const task_t *task_ptr = task_of(task);
    return task_ptr != NULL && task_ptr->status == WGF_HTTP_TASK_STATUS_FAILED ? task_ptr->answer.why : "";
}

const unsigned char *wgf_http_task_get_data(wgf_http_task_t task)
{
    const task_t *task_ptr = done_of(task);
    return task_ptr != NULL ? task_ptr->answer.body : NULL;
}

int wgf_http_task_get_data_size(wgf_http_task_t task)
{
    const task_t *task_ptr = done_of(task);
    return task_ptr != NULL ? (int)task_ptr->answer.size : 0;
}

const char *wgf_http_task_get_text(wgf_http_task_t task)
{
    const task_t *task_ptr = done_of(task);
    return task_ptr != NULL && task_ptr->answer.body != NULL ? (const char *)task_ptr->answer.body : "";
}

bool wgf_http_task_destroy(wgf_http_task_t task)
{
    task_t *task_ptr = task_of(task);
    if (task_ptr == NULL) return false;
    task_clear(task_ptr);
    return wgf_core_priv_handle_pool_free(&ht.pool, task);
}
