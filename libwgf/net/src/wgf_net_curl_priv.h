#ifndef WGF_NET_CURL_PRIV_H
#define WGF_NET_CURL_PRIV_H

#include <stdbool.h>
#include <stddef.h>

/* The system's libcurl, loaded as it is first required (wgf_net_http_curl.c): its easy calls, and
 * its ABI's numbers for what they are given. */

#define OPT_WRITEDATA 10001L
#define OPT_URL 10002L
#define OPT_ERRORBUFFER 10010L
#define OPT_POSTFIELDS 10015L
#define OPT_USERAGENT 10018L
#define OPT_HTTPHEADER 10023L
#define OPT_HEADERDATA 10029L
#define OPT_CUSTOMREQUEST 10036L
#define OPT_LOW_SPEED_LIMIT 19L
#define OPT_LOW_SPEED_TIME 20L
#define OPT_NOBODY 44L
#define OPT_FAILONERROR 45L
#define OPT_FOLLOWLOCATION 52L
#define OPT_POSTFIELDSIZE 60L
#define OPT_MAXREDIRS 68L
#define OPT_NOSIGNAL 99L
#define OPT_TIMEOUT_MS 155L
#define OPT_CONNECTTIMEOUT_MS 156L
#define OPT_PROTOCOLS 181L
#define OPT_REDIR_PROTOCOLS 182L
#define OPT_WRITEFUNCTION 20011L
#define OPT_HEADERFUNCTION 20079L
#define INFO_RESPONSE_CODE 0x200002
#define PROTO_HTTP_AND_HTTPS 3L
#define ERROR_SIZE 256
#define CONNECT_MS 15000L /* a connection that doesn't open */
#define OPT_HTTPPROXYTUNNEL 61L
#define OPT_HTTP_VERSION 84L
#define OPT_CONNECT_ONLY 141L
#define HTTP_VERSION_1_1 2L
#define INFO_ACTIVESOCKET 0x50002C
#define CODE_AGAIN 81

typedef struct wgf_net_priv_curl_t {
    int (*global_init)(long flags);
    void *(*easy_init)(void);
    int (*easy_setopt)(void *curl, int option, ...);
    int (*easy_perform)(void *curl);
    void (*easy_cleanup)(void *curl);
    const char *(*easy_strerror)(int code);
    int (*easy_getinfo)(void *curl, int info, ...);
    void *(*slist_append)(void *list, const char *text);
    void (*slist_free_all)(void *list);
    int (*easy_send)(void *curl, const void *data, size_t size, size_t *sent);
    int (*easy_recv)(void *curl, void *out, size_t size, size_t *got);
} wgf_net_priv_curl_t;

extern wgf_net_priv_curl_t wgf_net_priv_curl;

/* The library, loaded and started once, from any thread; false without one. */
bool wgf_net_priv_curl_load(void);

#endif
