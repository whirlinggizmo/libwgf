#ifndef WGF_NET_HTTP_PRIV_H
#define WGF_NET_HTTP_PRIV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

/* The system's HTTP client, natively: one request, made on its caller's thread and waited for.
 * wgf_net_http_curl.c, _winhttp.c, _android.c, and _none.c each have one perform; asset's
 * downloads and wgf_http.h's requests are both made through it. */

#define WGF_NET_PRIV_HTTP_BODY_MAX (64 * 1024 * 1024) /* a response held in memory */

typedef struct wgf_net_priv_http_t {
    const char *method, *url;
    const char *headers; /* "Name: value" lines, or NULL */
    const unsigned char *data;
    size_t data_size;
    int timeout_ms; /* 0: none */
    FILE *file;     /* a 2xx response's body goes here, any other status a failure; NULL: to memory, any status an
                       answer */

    /* the answer */
    int status;
    char *response_headers; /* malloc'd, NUL-ended: "name: value\n" lines */
    size_t response_headers_size;
    unsigned char *body; /* malloc'd, NUL-ended */
    size_t body_size, body_capacity;
    char why[256]; /* why it failed */
} wgf_net_priv_http_t;

/* What a client requires made once, before its first request, on the main thread. */
void wgf_net_priv_http_install(void);

/* Makes the request; false with `why` when the host didn't answer, or the body couldn't be kept.
 * The URL's scheme is http or https, checked by the client. */
bool wgf_net_priv_http_perform(wgf_net_priv_http_t *http);

/* For the clients (wgf_net_http_native.c). A piece of the body, to the file or to memory; false
 * with `why` when it can't be kept. */
bool wgf_net_priv_http_add_body(wgf_net_priv_http_t *http, const void *bytes, size_t size);
/* A response header line, "Name: value" without its line's end: added with its name in small
 * letters. A status line ("HTTP/1.1 200 OK") starts them again, as a redirect's answer is
 * followed by another's. */
void wgf_net_priv_http_add_header(wgf_net_priv_http_t *http, const char *line, size_t size);
/* The next of `headers`' lines from `*at` (0 first): its start, and its length in `*size`. NULL
 * after the last. */
const char *wgf_net_priv_http_next_header(const char *headers, size_t *at, size_t *size);
void wgf_net_priv_http_free(wgf_net_priv_http_t *http); /* the answer's memory */

/* A file downloaded to `dest`, and whether a host answers at all (a HEAD): asset's downloader's. */
bool wgf_net_priv_http_get(const char *url, const char *dest, int timeout_ms, char *why, size_t why_size);
bool wgf_net_priv_http_head(const char *url, int timeout_ms, char *why, size_t why_size);

#endif
