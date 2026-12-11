#define _POSIX_C_SOURCE 200809L /* pthread_sigmask, under strict C11 */
#include "wgf_net_curl_priv.h"
#include "wgf_net_http_priv.h"

#include <dlfcn.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "wgf.h"
#include "wgf_core_format_priv.h"
#include "wgf_core_thread_priv.h"

/* The system's HTTP client on Linux: libcurl, loaded at run time, so libwgf doesn't link it,
 * doesn't carry a TLS library, and an application runs on a machine without it (a request
 * then fails, with why). Only curl's easy calls, with the option numbers of its ABI
 * (libcurl.so.4's, unchanged since 2006) written in wgf_net_curl_priv.h, since its headers
 * aren't a dependency. The calls wgutils-c's fetch_url makes, but verifying the peer and its host
 * (curl's defaults), which wgutils-c turns off. */

#define GLOBAL_DEFAULT 3L

#define STALL_SECONDS 30L /* a transfer under a byte a second for this long has stalled */

static struct {
    wgf_core_priv_mutex_t lock;
    bool installed, tried, loaded;
} loading;

wgf_net_priv_curl_t wgf_net_priv_curl;
#define curl wgf_net_priv_curl

void wgf_net_priv_http_install(void)
{
    if (loading.installed) return;
    wgf_core_priv_mutex_init(&loading.lock);
    loading.installed = true;
}

/* The library, loaded and started once, by the first request, under the lock: requests come
 * from several threads, and curl's start is its caller's to make once. */
bool wgf_net_priv_curl_load(void)
{
    static const char *const names[] = {"libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.so"};
    wgf_core_priv_mutex_lock(&loading.lock);
    if (!loading.tried) {
        void *library = NULL;
        loading.tried = true;
        for (size_t i = 0; i < sizeof(names) / sizeof(names[0]) && library == NULL; i++) {
            library = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
        }
        if (library != NULL) {
            /* a function's address through dlsym's object pointer: POSIX's own cast */
            *(void **)&curl.global_init = dlsym(library, "curl_global_init");
            *(void **)&curl.easy_init = dlsym(library, "curl_easy_init");
            *(void **)&curl.easy_setopt = dlsym(library, "curl_easy_setopt");
            *(void **)&curl.easy_perform = dlsym(library, "curl_easy_perform");
            *(void **)&curl.easy_cleanup = dlsym(library, "curl_easy_cleanup");
            *(void **)&curl.easy_strerror = dlsym(library, "curl_easy_strerror");
            *(void **)&curl.easy_getinfo = dlsym(library, "curl_easy_getinfo");
            *(void **)&curl.slist_append = dlsym(library, "curl_slist_append");
            *(void **)&curl.slist_free_all = dlsym(library, "curl_slist_free_all");
            *(void **)&curl.easy_send = dlsym(library, "curl_easy_send"); /* a stream's: checked there */
            *(void **)&curl.easy_recv = dlsym(library, "curl_easy_recv");
            loading.loaded = curl.global_init != NULL && curl.easy_init != NULL && curl.easy_setopt != NULL &&
                          curl.easy_perform != NULL && curl.easy_cleanup != NULL && curl.easy_strerror != NULL &&
                          curl.easy_getinfo != NULL && curl.slist_append != NULL && curl.slist_free_all != NULL &&
                          curl.global_init(GLOBAL_DEFAULT) == 0;
        }
    }
    wgf_core_priv_mutex_unlock(&loading.lock);
    return loading.loaded;
}

static size_t take_body(char *bytes, size_t size, size_t count, void *http)
{
    return wgf_net_priv_http_add_body((wgf_net_priv_http_t *)http, bytes, size * count) ? size * count : 0;
}

static size_t take_header(char *bytes, size_t size, size_t count, void *http)
{
    size_t length = size * count;
    while (length > 0 && (bytes[length - 1] == '\r' || bytes[length - 1] == '\n')) length--;
    wgf_net_priv_http_add_header((wgf_net_priv_http_t *)http, bytes, length);
    return size * count;
}

/* The request's header lines as curl's list; false when memory runs out. */
static bool header_list(const char *headers, void **list)
{
    const char *line;
    size_t at = 0, size;
    while ((line = wgf_net_priv_http_next_header(headers, &at, &size)) != NULL) {
        char *text = (char *)malloc(size + 1);
        void *grown;
        if (text == NULL) return false;
        memcpy(text, line, size);
        text[size] = '\0';
        if (size > 1 && memchr(line, ':', size) == line + size - 1) text[size - 1] = ';'; /* no value: curl's way */
        grown = curl.slist_append(*list, text);
        free(text);
        if (grown == NULL) return false;
        *list = grown;
    }
    return true;
}

bool wgf_net_priv_http_perform(wgf_net_priv_http_t *http)
{
    const bool head = strcmp(http->method, "HEAD") == 0, get = strcmp(http->method, "GET") == 0;
    char error[ERROR_SIZE] = "";
    char agent[64];
    sigset_t broken_pipe;
    void *easy, *list = NULL;
    long status = 0;
    int code;
    if (!wgf_net_priv_curl_load()) {
        wgf_core_priv_format(http->why, sizeof(http->why),
                             "libcurl isn't installed (libcurl.so.4), which requests are made with");
        return false;
    }
    /* a write to a connection its host has closed signals SIGPIPE, which ends the program: with
       NOSIGNAL curl leaves it to its caller. Blocked on this thread, the write fails instead */
    sigemptyset(&broken_pipe);
    sigaddset(&broken_pipe, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &broken_pipe, NULL);
    easy = curl.easy_init();
    if (easy == NULL || !header_list(http->headers, &list)) {
        wgf_core_priv_format(http->why, sizeof(http->why), "curl couldn't start a request");
        if (list != NULL) curl.slist_free_all(list);
        if (easy != NULL) curl.easy_cleanup(easy);
        return false;
    }
    wgf_core_priv_format(agent, sizeof(agent), "libwgf/%s", wgf_version_get());
    curl.easy_setopt(easy, (int)OPT_URL, http->url);
    curl.easy_setopt(easy, (int)OPT_USERAGENT, agent);
    curl.easy_setopt(easy, (int)OPT_ERRORBUFFER, error);
    curl.easy_setopt(easy, (int)OPT_NOSIGNAL, 1L); /* threads: no SIGALRM for its timeouts */
    curl.easy_setopt(easy, (int)OPT_FOLLOWLOCATION, 1L);
    curl.easy_setopt(easy, (int)OPT_MAXREDIRS, 10L);
    curl.easy_setopt(easy, (int)OPT_PROTOCOLS, PROTO_HTTP_AND_HTTPS);
    curl.easy_setopt(easy, (int)OPT_REDIR_PROTOCOLS, PROTO_HTTP_AND_HTTPS);
    curl.easy_setopt(easy, (int)OPT_CONNECTTIMEOUT_MS, CONNECT_MS);
    curl.easy_setopt(easy, (int)OPT_LOW_SPEED_LIMIT, 1L);
    curl.easy_setopt(easy, (int)OPT_LOW_SPEED_TIME, STALL_SECONDS);
    if (http->timeout_ms > 0) curl.easy_setopt(easy, (int)OPT_TIMEOUT_MS, (long)http->timeout_ms);
    if (list != NULL) curl.easy_setopt(easy, (int)OPT_HTTPHEADER, list);
    curl.easy_setopt(easy, (int)OPT_WRITEFUNCTION, take_body);
    curl.easy_setopt(easy, (int)OPT_WRITEDATA, (void *)http);
    curl.easy_setopt(easy, (int)OPT_HEADERFUNCTION, take_header);
    curl.easy_setopt(easy, (int)OPT_HEADERDATA, (void *)http);
    if (http->file != NULL) curl.easy_setopt(easy, (int)OPT_FAILONERROR, 1L); /* a 404's page is never the file */
    if (head) {
        curl.easy_setopt(easy, (int)OPT_NOBODY, 1L);
    } else if (!get) {
        if (http->data_size > 0 || strcmp(http->method, "POST") == 0) {
            curl.easy_setopt(easy, (int)OPT_POSTFIELDS, http->data_size > 0 ? (const char *)http->data : "");
            curl.easy_setopt(easy, (int)OPT_POSTFIELDSIZE, (long)http->data_size);
        }
        /* curl's own POST becomes a GET at a redirect, as a browser's does; another method is kept */
        if (strcmp(http->method, "POST") != 0) curl.easy_setopt(easy, (int)OPT_CUSTOMREQUEST, http->method);
    }
    code = curl.easy_perform(easy);
    curl.easy_getinfo(easy, INFO_RESPONSE_CODE, &status);
    http->status = (int)status;
    curl.easy_cleanup(easy);
    if (list != NULL) curl.slist_free_all(list);
    if (code != 0 && http->why[0] == '\0') {
        wgf_core_priv_format(http->why, sizeof(http->why), "%s", error[0] != '\0' ? error : curl.easy_strerror(code));
    }
    return code == 0;
}
