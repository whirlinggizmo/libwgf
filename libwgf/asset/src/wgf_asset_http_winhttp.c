#include "wgf_asset_priv.h"

#include <stdio.h>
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

void wgf_asset_priv_http_install(void)
{
}

static bool failed(char *why, size_t why_size, const char *what)
{
    wgf_core_priv_format(why, why_size, "%s (WinHTTP error %lu)", what, (unsigned long)GetLastError());
    return false;
}

/* `file` NULL: a HEAD, any status an answer. */
static bool request(const char *url, FILE *file, int timeout_ms, char *why, size_t why_size)
{
    wchar_t host[256] = L"", agent[64] = L"";
    wchar_t *wide_url = wide(url), *path = NULL;
    char agent_text[64];
    URL_COMPONENTS parts;
    HINTERNET session = NULL, connection = NULL, call = NULL;
    const ULONGLONG began = GetTickCount64();
    DWORD status = 0, size = sizeof(status);
    bool ok = false;
    memset(&parts, 0, sizeof(parts));
    parts.dwStructSize = sizeof(parts);
    parts.lpszHostName = host;
    parts.dwHostNameLength = (DWORD)(sizeof(host) / sizeof(host[0]));
    parts.dwUrlPathLength = (DWORD)-1; /* a pointer into the URL: its path and query */
    if (wide_url == NULL || !WinHttpCrackUrl(wide_url, 0, 0, &parts) ||
        (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS)) {
        wgf_core_priv_format(why, why_size, "not an http or https URL");
        free(wide_url);
        return false;
    }
    path = parts.lpszUrlPath != NULL && parts.lpszUrlPath[0] != L'\0' ? parts.lpszUrlPath : (wchar_t *)L"/";
    wgf_core_priv_format(agent_text, sizeof(agent_text), "libwgf/%s", wgf_version_get());
    MultiByteToWideChar(CP_UTF8, 0, agent_text, -1, agent, (int)(sizeof(agent) / sizeof(agent[0])));
    session = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session != NULL) {
        WinHttpSetTimeouts(session, CONNECT_MS, CONNECT_MS, STALL_MS, STALL_MS);
        connection = WinHttpConnect(session, host, parts.nPort, 0);
    }
    if (connection != NULL) {
        call = WinHttpOpenRequest(connection, file != NULL ? L"GET" : L"HEAD", path, NULL, WINHTTP_NO_REFERER,
                                  WINHTTP_DEFAULT_ACCEPT_TYPES,
                                  parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    }
    if (call == NULL) {
        failed(why, why_size, "the request couldn't be made");
    } else if (!WinHttpSendRequest(call, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
               !WinHttpReceiveResponse(call, NULL)) {
        failed(why, why_size, "the host didn't answer");
    } else if (file == NULL) {
        ok = true;
    } else if (!WinHttpQueryHeaders(call, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) {
        failed(why, why_size, "the answer didn't have a status");
    } else if (status < 200 || status >= 300) {
        wgf_core_priv_format(why, why_size, "the host answered %lu", (unsigned long)status);
    } else {
        char *bytes = (char *)malloc(SLICE);
        ok = bytes != NULL;
        while (ok) {
            DWORD got = 0;
            if (!WinHttpReadData(call, bytes, SLICE, &got)) {
                ok = failed(why, why_size, "the download broke off");
            } else if (got == 0) {
                break; /* whole */
            } else if (fwrite(bytes, 1, got, file) != got) {
                wgf_core_priv_format(why, why_size, "the file couldn't be written");
                ok = false;
            } else if (timeout_ms > 0 && GetTickCount64() - began > (ULONGLONG)timeout_ms) {
                wgf_core_priv_format(why, why_size, "the download took longer than %d ms", timeout_ms);
                ok = false;
            }
        }
        free(bytes);
    }
    if (call != NULL) WinHttpCloseHandle(call);
    if (connection != NULL) WinHttpCloseHandle(connection);
    if (session != NULL) WinHttpCloseHandle(session);
    free(wide_url);
    return ok;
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
