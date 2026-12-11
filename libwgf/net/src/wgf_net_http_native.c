#include "wgf_net_http_priv.h"

#include <stdlib.h>
#include <string.h>

#include "wgf_core_format_priv.h"

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

bool wgf_net_priv_http_add_body(wgf_net_priv_http_t *http, const void *bytes, size_t size)
{
    if (http->file != NULL) {
        if (fwrite(bytes, 1, size, http->file) == size) return true;
        wgf_core_priv_format(http->why, sizeof(http->why), "the file couldn't be written");
        return false;
    }
    if (size > WGF_NET_PRIV_HTTP_BODY_MAX - http->body_size) {
        wgf_core_priv_format(http->why, sizeof(http->why), "the response is larger than 64 MB");
        return false;
    }
    if (http->body_size + size + 1 > http->body_capacity) {
        size_t capacity = http->body_capacity > 0 ? http->body_capacity * 2 : 4096;
        unsigned char *body;
        while (capacity < http->body_size + size + 1) capacity *= 2;
        body = (unsigned char *)realloc(http->body, capacity);
        if (body == NULL) {
            wgf_core_priv_format(http->why, sizeof(http->why), "out of memory");
            return false;
        }
        http->body = body;
        http->body_capacity = capacity;
    }
    memcpy(http->body + http->body_size, bytes, size);
    http->body_size += size;
    http->body[http->body_size] = '\0';
    return true;
}

void wgf_net_priv_http_add_header(wgf_net_priv_http_t *http, const char *line, size_t size)
{
    const char *colon = (const char *)memchr(line, ':', size);
    char *grown;
    size_t i, name;
    if (size >= 5 && memcmp(line, "HTTP/", 5) == 0) { /* a status line: another answer's headers follow */
        http->response_headers_size = 0;
        if (http->response_headers != NULL) http->response_headers[0] = '\0';
        return;
    }
    if (colon == NULL || colon == line) return;
    grown = (char *)realloc(http->response_headers, http->response_headers_size + size + 2);
    if (grown == NULL) return;
    http->response_headers = grown;
    grown += http->response_headers_size;
    name = (size_t)(colon - line);
    for (i = 0; i < size; i++) grown[i] = i < name ? lower(line[i]) : line[i];
    grown[size] = '\n';
    grown[size + 1] = '\0';
    http->response_headers_size += size + 1;
}

const char *wgf_net_priv_http_next_header(const char *headers, size_t *at, size_t *size)
{
    const char *line, *end;
    if (headers == NULL) return NULL;
    line = headers + *at;
    while (*line == '\n' || *line == '\r') line++;
    if (*line == '\0') return NULL;
    end = line;
    while (*end != '\0' && *end != '\n' && *end != '\r') end++;
    *size = (size_t)(end - line);
    *at = (size_t)(end - headers);
    return line;
}

void wgf_net_priv_http_free(wgf_net_priv_http_t *http)
{
    free(http->response_headers);
    free(http->body);
    http->response_headers = NULL;
    http->body = NULL;
    http->response_headers_size = http->body_size = http->body_capacity = 0;
}

bool wgf_net_priv_http_get(const char *url, const char *dest, int timeout_ms, char *why, size_t why_size)
{
    wgf_net_priv_http_t http;
    bool ok;
    memset(&http, 0, sizeof(http));
    http.method = "GET";
    http.url = url;
    http.timeout_ms = timeout_ms;
    http.file = fopen(dest, "wb");
    if (http.file == NULL) {
        wgf_core_priv_format(why, why_size, "%s couldn't be opened to write", dest);
        return false;
    }
    ok = wgf_net_priv_http_perform(&http);
    if (!ok) wgf_core_priv_format(why, why_size, "%s", http.why);
    if (fclose(http.file) != 0 && ok) {
        wgf_core_priv_format(why, why_size, "%s couldn't be written whole", dest);
        ok = false;
    }
    wgf_net_priv_http_free(&http);
    return ok;
}

bool wgf_net_priv_http_head(const char *url, int timeout_ms, char *why, size_t why_size)
{
    wgf_net_priv_http_t http;
    bool ok;
    memset(&http, 0, sizeof(http));
    http.method = "HEAD";
    http.url = url;
    http.timeout_ms = timeout_ms;
    ok = wgf_net_priv_http_perform(&http);
    if (!ok) wgf_core_priv_format(why, why_size, "%s", http.why);
    wgf_net_priv_http_free(&http);
    return ok;
}
