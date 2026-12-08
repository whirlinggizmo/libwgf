#include "wgf_asset_priv.h"

#include <dlfcn.h>
#include <stdio.h>

#include "wgf.h"
#include "wgf_core_format_priv.h"
#include "wgf_core_thread_priv.h"

/* The system's HTTP client on Linux: libcurl, loaded at run time, so libwgf doesn't link it,
 * doesn't carry a TLS library, and an application runs on a machine without it (a download
 * then fails, logged with why). Only curl's easy calls, with the option numbers of its ABI
 * (libcurl.so.4's, unchanged since 2006) written here, since its headers aren't a
 * dependency. The calls wgutils-c's fetch_url makes, but verifying the peer and its host
 * (curl's defaults), which wgutils-c turns off. */

#define OPT_WRITEDATA 10001L
#define OPT_URL 10002L
#define OPT_ERRORBUFFER 10010L
#define OPT_USERAGENT 10018L
#define OPT_LOW_SPEED_LIMIT 19L
#define OPT_LOW_SPEED_TIME 20L
#define OPT_NOBODY 44L
#define OPT_FAILONERROR 45L
#define OPT_FOLLOWLOCATION 52L
#define OPT_MAXREDIRS 68L
#define OPT_NOSIGNAL 99L
#define OPT_TIMEOUT_MS 155L
#define OPT_CONNECTTIMEOUT_MS 156L
#define OPT_PROTOCOLS 181L
#define OPT_REDIR_PROTOCOLS 182L
#define OPT_WRITEFUNCTION 20011L
#define PROTO_HTTP_AND_HTTPS 3L
#define GLOBAL_DEFAULT 3L
#define ERROR_SIZE 256

#define CONNECT_MS 15000L /* a connection that doesn't open */
#define STALL_SECONDS 30L /* a transfer under a byte a second for this long has stalled */

static struct {
    wgf_core_priv_mutex_t lock;
    bool installed, tried, loaded;
    int (*global_init)(long flags);
    void *(*easy_init)(void);
    int (*easy_setopt)(void *curl, int option, ...);
    int (*easy_perform)(void *curl);
    void (*easy_cleanup)(void *curl);
    const char *(*easy_strerror)(int code);
} curl;

void wgf_asset_priv_http_install(void)
{
    if (curl.installed) return;
    wgf_core_priv_mutex_init(&curl.lock);
    curl.installed = true;
}

/* The library, loaded and started once, by the first request, under the lock: requests come
 * from several threads, and curl's start is its caller's to make once. */
static bool loaded(void)
{
    static const char *const names[] = {"libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.so"};
    wgf_core_priv_mutex_lock(&curl.lock);
    if (!curl.tried) {
        void *library = NULL;
        curl.tried = true;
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
            curl.loaded = curl.global_init != NULL && curl.easy_init != NULL && curl.easy_setopt != NULL &&
                          curl.easy_perform != NULL && curl.easy_cleanup != NULL && curl.easy_strerror != NULL &&
                          curl.global_init(GLOBAL_DEFAULT) == 0;
        }
    }
    wgf_core_priv_mutex_unlock(&curl.lock);
    return curl.loaded;
}

static size_t write_file(char *bytes, size_t size, size_t count, void *file)
{
    return fwrite(bytes, size, count, (FILE *)file);
}

static bool request(const char *url, FILE *file, int timeout_ms, char *why, size_t why_size)
{
    char error[ERROR_SIZE] = "";
    char agent[64];
    void *easy;
    int code;
    if (!loaded()) {
        wgf_core_priv_format(why, why_size, "libcurl isn't installed (libcurl.so.4), which downloads are made with");
        return false;
    }
    easy = curl.easy_init();
    if (easy == NULL) {
        wgf_core_priv_format(why, why_size, "curl couldn't start a request");
        return false;
    }
    wgf_core_priv_format(agent, sizeof(agent), "libwgf/%s", wgf_version_get());
    curl.easy_setopt(easy, (int)OPT_URL, url);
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
    if (timeout_ms > 0) curl.easy_setopt(easy, (int)OPT_TIMEOUT_MS, (long)timeout_ms);
    if (file != NULL) {
        curl.easy_setopt(easy, (int)OPT_FAILONERROR, 1L); /* a 404's page is never the file */
        curl.easy_setopt(easy, (int)OPT_WRITEFUNCTION, write_file);
        curl.easy_setopt(easy, (int)OPT_WRITEDATA, (void *)file);
    } else {
        curl.easy_setopt(easy, (int)OPT_NOBODY, 1L); /* a HEAD: any status is an answer */
    }
    code = curl.easy_perform(easy);
    curl.easy_cleanup(easy);
    if (code != 0) wgf_core_priv_format(why, why_size, "%s", error[0] != '\0' ? error : curl.easy_strerror(code));
    return code == 0;
}

bool wgf_asset_priv_http_get(const char *url, const char *dest, int timeout_ms, char *why, size_t why_size)
{
    FILE *file = fopen(dest, "wb");
    bool ok;
    if (file == NULL) {
        wgf_core_priv_format(why, why_size, "%s couldn't be opened to write", dest);
        return false;
    }
    ok = request(url, file, timeout_ms, why, why_size);
    if (fclose(file) != 0 && ok) {
        wgf_core_priv_format(why, why_size, "%s couldn't be written whole", dest);
        ok = false;
    }
    return ok;
}

bool wgf_asset_priv_http_head(const char *url, int timeout_ms, char *why, size_t why_size)
{
    return request(url, NULL, timeout_ms, why, why_size);
}
