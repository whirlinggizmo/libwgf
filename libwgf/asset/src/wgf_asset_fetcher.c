#include "wgf_asset_priv.h"

#include <stdlib.h>

#include "wgf_core_format_priv.h"
#include "wgf_core_thread_priv.h"
#include "wgf_log.h"
#include "wgf_net_http_priv.h"

/* libwgf's downloader, natively: each request the application doesn't take
 * (wgf_asset_set_fetch_by_application) is downloaded on a thread of its own by the system's
 * HTTP client (net's, wgf_net_http_priv.h), and answered as an application's downloader answers,
 * with wgf_asset_fetch_done. At most six are out at once, the native side's limit, so at
 * most six threads. A thread still downloading as libwgf stops finishes on its own; its
 * answer is turned away.
 *
 * An optional part: wgf_asset_set_fetching is here, so an application that never turns
 * fetching on links neither this file nor a system's client. */

typedef struct job_t {
    wgf_handle_t request;
    bool ping;
    int timeout_ms;
    char url[WGF_ASSET_PRIV_URL_MAX];
    char dest[1024];
} job_t;

static void run(void *arg)
{
    job_t *job = (job_t *)arg;
    char why[256] = "";
    const bool ok = job->ping ? wgf_net_priv_http_head(job->url, job->timeout_ms, why, sizeof(why))
                              : wgf_net_priv_http_get(job->url, job->dest, job->timeout_ms, why, sizeof(why));
    if (!ok) wgf_log_warn("wgf_asset: %s: %s", job->url, why[0] != '\0' ? why : "the request failed");
    wgf_asset_fetch_done(job->request, ok);
    free(job);
}

static void start(wgf_handle_t request, const char *url, const char *dest, bool ping, int timeout_ms)
{
    job_t *job = (job_t *)calloc(1, sizeof(*job));
    wgf_core_priv_thread_t thread;
    if (job != NULL) {
        job->request = request;
        job->ping = ping;
        job->timeout_ms = timeout_ms;
        wgf_core_priv_format(job->url, sizeof(job->url), "%s", url);
        wgf_core_priv_format(job->dest, sizeof(job->dest), "%s", dest);
    }
    if (job == NULL || !wgf_core_priv_thread_create(&thread, run, job)) {
        wgf_log_warn("wgf_asset: %s: a thread to download it on couldn't be started", url);
        free(job);
        wgf_asset_fetch_done(request, false);
        return;
    }
    wgf_core_priv_thread_detach(&thread);
}

bool wgf_asset_set_fetching(bool enabled)
{
    wgf_net_priv_http_install();
    wgf_asset_priv_native_set_fetching(enabled, start);
    return true;
}
