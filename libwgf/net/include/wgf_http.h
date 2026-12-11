#ifndef WGF_HTTP_H
#define WGF_HTTP_H

#include <stdbool.h>

#include "wgf_api.h"
#include "wgf_handle.h"

#ifdef __cplusplus
extern "C" {
#endif

/* HTTP requests: a leaderboard, a login, a web service. A request returns a task at once, which
 * is polled until it is DONE:
 *
 *     task = wgf_http_request("GET", "https://example.com/scores", NULL, NULL, 0);
 *     ...each frame, until it isn't PENDING:
 *     if (wgf_http_task_get_status(task) == WGF_HTTP_TASK_STATUS_DONE) {
 *         if (wgf_http_task_get_response_code(task) == 200) show(wgf_http_task_get_text(task));
 *         wgf_http_task_destroy(task);
 *     }
 *
 * - Use wgf_asset.h for a game's own files: it caches them.
 * - A status changes at the start of a frame, never inside a call.
 * - On the web the browser makes the request: another site's server must allow the page's
 *   (CORS), and a page on https can't request an http URL.
 * - Natively the system's client makes it: WinHTTP on Windows, libcurl on Linux, and Java's on
 *   Android. On macOS every request fails.
 * - Redirects are followed. A server's certificate is always verified. */

/* An HTTP task: what a request returns, polled until it isn't PENDING: a handle of kind
 * "net.http_task". */
typedef wgf_handle_t wgf_http_task_t;

typedef enum wgf_http_task_status_t {
    WGF_HTTP_TASK_STATUS_NONE = 0,    /* not a task */
    WGF_HTTP_TASK_STATUS_PENDING = 1,
    WGF_HTTP_TASK_STATUS_DONE = 2,    /* the server answered: its response code reports how */
    WGF_HTTP_TASK_STATUS_FAILED = 3   /* it didn't: get_error reports why */
} wgf_http_task_status_t;

/* Requests `url`, and returns a task.
 *
 * - `method` is the request's method, such as "GET", "POST", "PUT", or "DELETE". Android's client
 *   doesn't have "PATCH".
 * - `headers` is the request's headers, one "Name: value" a line. NULL or "" sends none of the
 *   application's own.
 * - `data` is the request's body, `size` bytes, copied before the call returns. NULL with a size
 *   of 0 sends none. A "GET" doesn't have one.
 *
 * Six requests are made at once. One past that waits, PENDING.
 *
 * Returns 0 (logged) if `url` isn't an http or https URL, if `method` isn't a word in capital
 * letters, if a header isn't "Name: value", if `data` is NULL with a size, if a "GET" or a "HEAD"
 * has data, or if there isn't room for another task. */
WGF_API wgf_http_task_t wgf_http_request(const char *method, const char *url, const char *headers,
                                         const unsigned char *data, int size);

/* Sets or gets how long a request may take, in seconds (default: 30). 0 doesn't limit it.
 *
 * It applies to the requests made after it. One that takes longer is FAILED. The setter returns
 * false for a number below 0, or one that isn't finite. */
WGF_API bool wgf_http_set_timeout(float seconds);
WGF_API float wgf_http_get_timeout(void);

/* Reads a task. A getter returns NONE, 0, "", or NULL for a handle that isn't a task. */
WGF_API wgf_http_task_status_t wgf_http_task_get_status(wgf_http_task_t task);
/* Returns a DONE task's response code, such as 200 or 404. Returns 0 until it is DONE. */
WGF_API int wgf_http_task_get_response_code(wgf_http_task_t task);
/* Returns a DONE task's response headers, one "name: value" a line, each name in small letters.
 * On the web another site's server chooses which of them the page may read. */
WGF_API const char *wgf_http_task_get_headers(wgf_http_task_t task);
/* Returns why a task is FAILED, as a person reads it. Returns "" for any other. */
WGF_API const char *wgf_http_task_get_error(wgf_http_task_t task);
/* Returns a DONE task's response body, and its size in bytes.
 *
 * The bytes end in a NUL, so they also read as text. They are valid until the task is destroyed.
 * Any other task returns NULL, 0, and "". A body past 64 MB fails its task. */
WGF_API const unsigned char *wgf_http_task_get_data(wgf_http_task_t task);
WGF_API int wgf_http_task_get_data_size(wgf_http_task_t task);
WGF_API const char *wgf_http_task_get_text(wgf_http_task_t task);
/* Destroys a task. One that is PENDING is given up: its answer is discarded, though the server
 * may have received the request. Returns false for a handle that isn't a task. */
WGF_API bool wgf_http_task_destroy(wgf_http_task_t task);

#ifdef __cplusplus
}
#endif

#endif
