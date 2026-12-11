#include "wgf_net_http_priv.h"

#include <stdlib.h>
#include <string.h>

#include <windows.h>
#include <winhttp.h>

#include "wgf.h"
#include "wgf_core_format_priv.h"

#if defined(_MSC_VER)
#pragma comment(lib, "winhttp") /* MinGW links it through CMake */
#endif

/* The system's HTTP client on Windows: WinHTTP, with the system's TLS and certificates. A
 * request is made synchronously on its caller's thread, in a session of its own. Redirects
 * are followed (WinHTTP's default, never from https to http). */

#define CONNECT_MS 15000 /* a connection that doesn't open */
#define STALL_MS 30000   /* a send or a receive that waits this long has stalled */
#define SLICE (64 * 1024)

static wchar_t *wide(const char *text)
{
    const int count = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
    wchar_t *out = count > 0 ? (wchar_t *)malloc(sizeof(wchar_t) * (size_t)count) : NULL;
    if (out != NULL) MultiByteToWideChar(CP_UTF8, 0, text, -1, out, count);
    return out;
}

void wgf_net_priv_http_install(void)
{
}

static bool failed(char *why, size_t why_size, const char *what)
{
    wgf_core_priv_format(why, why_size, "%s (WinHTTP error %lu)", what, (unsigned long)GetLastError());
    return false;
}

/* The request's header lines, each ended as HTTP ends one; NULL when memory runs out. */
static wchar_t *wide_headers(const char *headers)
{
    char *text = (char *)malloc(strlen(headers) * 2 + 3);
    const char *line;
    wchar_t *out;
    size_t at = 0, size, used = 0;
    if (text == NULL) return NULL;
    while ((line = wgf_net_priv_http_next_header(headers, &at, &size)) != NULL) {
        memcpy(text + used, line, size);
        used += size;
        text[used++] = '\r';
        text[used++] = '\n';
    }
    text[used] = '\0';
    out = wide(text);
    free(text);
    return out;
}

/* The answer's headers, as one text of lines. */
static void take_headers(wgf_net_priv_http_t *http, HINTERNET call)
{
    DWORD size = 0;
    wchar_t *lines;
    char *text;
    int count;
    WinHttpQueryHeaders(call, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER,
                        &size, WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) return;
    lines = (wchar_t *)malloc(size);
    if (lines == NULL) return;
    if (WinHttpQueryHeaders(call, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, lines, &size,
                            WINHTTP_NO_HEADER_INDEX)) {
        count = WideCharToMultiByte(CP_UTF8, 0, lines, -1, NULL, 0, NULL, NULL);
        text = count > 0 ? (char *)malloc((size_t)count) : NULL;
        if (text != NULL) {
            const char *line;
            size_t at = 0, length;
            WideCharToMultiByte(CP_UTF8, 0, lines, -1, text, count, NULL, NULL);
            while ((line = wgf_net_priv_http_next_header(text, &at, &length)) != NULL) {
                wgf_net_priv_http_add_header(http, line, length);
            }
            free(text);
        }
    }
    free(lines);
}

bool wgf_net_priv_http_perform(wgf_net_priv_http_t *http)
{
    const ULONGLONG began = GetTickCount64();
    const bool head = strcmp(http->method, "HEAD") == 0;
    wchar_t host[256] = L"", agent[64] = L"";
    wchar_t *wide_url = wide(http->url), *method = wide(http->method), *path = NULL, *headers = NULL;
    char *why = http->why;
    const size_t why_size = sizeof(http->why);
    char agent_text[64];
    URL_COMPONENTS parts;
    HINTERNET session = NULL, connection = NULL, call = NULL;
    DWORD status = 0, size = sizeof(status);
    bool ok = false;
    memset(&parts, 0, sizeof(parts));
    parts.dwStructSize = sizeof(parts);
    parts.lpszHostName = host;
    parts.dwHostNameLength = (DWORD)(sizeof(host) / sizeof(host[0]));
    parts.dwUrlPathLength = (DWORD)-1; /* a pointer into the URL: its path and query */
    if (wide_url == NULL || method == NULL || !WinHttpCrackUrl(wide_url, 0, 0, &parts) ||
        (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS)) {
        wgf_core_priv_format(why, why_size, "not an http or https URL");
        free(wide_url);
        free(method);
        return false;
    }
    if (http->headers != NULL) headers = wide_headers(http->headers);
    path = parts.lpszUrlPath != NULL && parts.lpszUrlPath[0] != L'\0' ? parts.lpszUrlPath : (wchar_t *)L"/";
    wgf_core_priv_format(agent_text, sizeof(agent_text), "libwgf/%s", wgf_version_get());
    MultiByteToWideChar(CP_UTF8, 0, agent_text, -1, agent, (int)(sizeof(agent) / sizeof(agent[0])));
    session = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session != NULL) {
        const int stall = http->timeout_ms > 0 && http->timeout_ms < STALL_MS ? http->timeout_ms : STALL_MS;
        const int connect = stall < CONNECT_MS ? stall : CONNECT_MS;
        WinHttpSetTimeouts(session, connect, connect, stall, stall);
        connection = WinHttpConnect(session, host, parts.nPort, 0);
    }
    if (connection != NULL) {
        call = WinHttpOpenRequest(connection, method, path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                  parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    }
    if (call == NULL) {
        failed(why, why_size, "the request couldn't be made");
    } else if (http->headers != NULL &&
               (headers == NULL || (headers[0] != L'\0' &&
                                    !WinHttpAddRequestHeaders(call, headers, (DWORD)-1,
                                                              WINHTTP_ADDREQ_FLAG_ADD |
                                                                  WINHTTP_ADDREQ_FLAG_REPLACE)))) {
        failed(why, why_size, "a header was refused");
    } else if (!WinHttpSendRequest(call, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                   http->data_size > 0 ? (LPVOID)(uintptr_t)http->data : WINHTTP_NO_REQUEST_DATA,
                                   (DWORD)http->data_size, (DWORD)http->data_size, 0) ||
               !WinHttpReceiveResponse(call, NULL)) {
        failed(why, why_size, "the host didn't answer");
    } else if (!WinHttpQueryHeaders(call, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) {
        failed(why, why_size, "the answer didn't have a status");
    } else if (http->file != NULL && (status < 200 || status >= 300)) {
        wgf_core_priv_format(why, why_size, "the host answered %lu", (unsigned long)status);
    } else {
        char *bytes = (char *)malloc(SLICE);
        http->status = (int)status;
        take_headers(http, call);
        ok = bytes != NULL;
        while (ok && !head) {
            DWORD got = 0;
            if (!WinHttpReadData(call, bytes, SLICE, &got)) {
                ok = failed(why, why_size, "the download broke off");
            } else if (got == 0) {
                break; /* whole */
            } else if (!wgf_net_priv_http_add_body(http, bytes, got)) {
                ok = false;
            } else if (http->timeout_ms > 0 && GetTickCount64() - began > (ULONGLONG)http->timeout_ms) {
                wgf_core_priv_format(why, why_size, "the request took longer than %d ms", http->timeout_ms);
                ok = false;
            }
        }
        free(bytes);
    }
    if (call != NULL) WinHttpCloseHandle(call);
    if (connection != NULL) WinHttpCloseHandle(connection);
    if (session != NULL) WinHttpCloseHandle(session);
    free(headers);
    free(method);
    free(wide_url);
    return ok;
}
