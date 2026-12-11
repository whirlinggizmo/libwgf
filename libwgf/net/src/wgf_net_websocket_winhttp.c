#include "wgf_net_websocket_native_priv.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>
#include <winhttp.h>

#include "wgf.h"
#include "wgf_core_format_priv.h"

/* A WebSocket on Windows: WinHTTP's, which makes the protocol itself, its pings answered. One
 * thread waits in its receive while the other sends. */

#define CONNECT_MS 15000
#define STALL_MS 30000
#define SLICE (16 * 1024)

typedef struct connection_t {
    void *volatile socket; /* an HINTERNET; NULL once closed, by whichever thread did */
    HINTERNET handle;
} connection_t;

static wchar_t *wide(const char *text)
{
    const int count = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
    wchar_t *out = count > 0 ? (wchar_t *)malloc(sizeof(wchar_t) * (size_t)count) : NULL;
    if (out != NULL) MultiByteToWideChar(CP_UTF8, 0, text, -1, out, count);
    return out;
}

static bool send_frame(void *connection, int opcode, const unsigned char *data, size_t size)
{
    connection_t *c = (connection_t *)connection;
    void *bytes = (void *)(uintptr_t)data;
    if (opcode == WGF_NET_PRIV_WS_CLOSE) {
        const bool coded = size >= 2;
        return WinHttpWebSocketShutdown(c->handle, coded ? (USHORT)(data[0] << 8 | data[1]) : 1000,
                                        size > 2 ? (void *)(uintptr_t)(data + 2) : NULL,
                                        size > 2 ? (DWORD)(size - 2) : 0) == NO_ERROR;
    }
    return WinHttpWebSocketSend(c->handle,
                                opcode == WGF_NET_PRIV_WS_TEXT ? WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE
                                                               : WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE,
                                size > 0 ? bytes : NULL, (DWORD)size) == NO_ERROR;
}

static void close_once(void *connection)
{
    connection_t *c = (connection_t *)connection;
    void *socket = InterlockedExchangePointer(&c->socket, NULL);
    if (socket != NULL) WinHttpCloseHandle((HINTERNET)socket); /* a receive waiting on it returns */
}

static const wgf_net_priv_ws_writer_t writer = {send_frame, close_once, NULL, NULL};

static void refuse(wgf_net_priv_ws_t *ws, int code, const char *reason)
{
    unsigned char data[125];
    const size_t size = strlen(reason);
    data[0] = (unsigned char)(code >> 8);
    data[1] = (unsigned char)code;
    memcpy(data + 2, reason, size);
    wgf_net_priv_ws_queue(ws, WGF_NET_PRIV_WS_CLOSE, data, size + 2);
    wgf_net_priv_ws_push_closed(ws, code, reason, size);
}

static void read_messages(wgf_net_priv_ws_t *ws, connection_t *c)
{
    static const char lost[] = "the connection was lost";
    unsigned char *message = NULL;
    size_t size = 0;
    for (;;) {
        unsigned char *grown = (unsigned char *)realloc(message, size + SLICE + 1);
        WINHTTP_WEB_SOCKET_BUFFER_TYPE type = WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE;
        DWORD got = 0;
        if (grown == NULL) {
            refuse(ws, 1011, "out of memory");
            break;
        }
        message = grown;
        if (WinHttpWebSocketReceive(c->handle, message + size, SLICE, &got, &type) != NO_ERROR) {
            wgf_net_priv_ws_push_closed(ws, WGF_NET_PRIV_WS_LOST, lost, strlen(lost));
            break;
        }
        if (type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
            unsigned char answer[2];
            char reason[124] = "";
            USHORT code = 1005;
            DWORD length = 0;
            WinHttpWebSocketQueryCloseStatus(c->handle, &code, reason, 123, &length);
            answer[0] = (unsigned char)(code >> 8);
            answer[1] = (unsigned char)code;
            wgf_net_priv_ws_queue(ws, WGF_NET_PRIV_WS_CLOSE, answer, code == 1005 ? 0 : 2);
            wgf_net_priv_ws_push_closed(ws, code, reason, length);
            break;
        }
        size += got;
        if (size > WGF_NET_PRIV_WS_MESSAGE_MAX) {
            refuse(ws, 1009, "a message is larger than 16 MB");
            break;
        }
        if (type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE ||
            type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE) {
            message[size] = '\0';
            wgf_net_priv_ws_push_message(ws, type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, message, size);
            message = NULL;
            size = 0;
        }
    }
    free(message);
}

static void failed(char *why, size_t why_size, const char *what)
{
    wgf_core_priv_format(why, why_size, "%s (WinHTTP error %lu)", what, (unsigned long)GetLastError());
}

void wgf_net_priv_ws_run(wgf_net_priv_ws_t *ws, const char *text)
{
    char why[256] = "", agent_text[64], *path_text;
    wgf_net_priv_ws_url_t url;
    wchar_t *host, *path = NULL, *agent;
    HINTERNET session = NULL, connection = NULL, call = NULL;
    connection_t c = {NULL, NULL};
    DWORD status = 0, size = sizeof(status), forever = 0;
    wgf_net_priv_ws_parse(text, &url); /* a WebSocket's URL is one: it was checked */
    path_text = (char *)malloc(strlen(url.path) + 2);
    if (path_text != NULL) {
        wgf_core_priv_format(path_text, strlen(url.path) + 2, "%s%s", url.path[0] == '/' ? "" : "/", url.path);
        path = wide(path_text);
        free(path_text);
    }
    wgf_core_priv_format(agent_text, sizeof(agent_text), "libwgf/%s", wgf_version_get());
    host = wide(url.host);
    agent = wide(agent_text);
    if (host != NULL && path != NULL && agent != NULL) {
        session =
            WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (session != NULL) {
        WinHttpSetTimeouts(session, CONNECT_MS, CONNECT_MS, STALL_MS, STALL_MS);
        connection = WinHttpConnect(session, host, (INTERNET_PORT)url.port, 0);
    }
    if (connection != NULL) {
        call = WinHttpOpenRequest(connection, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                  url.secure ? WINHTTP_FLAG_SECURE : 0);
    }
    if (call == NULL || !WinHttpSetOption(call, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, NULL, 0)) {
        failed(why, sizeof(why), "the connection couldn't be made");
    } else if (!WinHttpSendRequest(call, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
               !WinHttpReceiveResponse(call, NULL)) {
        failed(why, sizeof(why), "the host didn't answer");
    } else if (!WinHttpQueryHeaders(call, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) ||
               status != HTTP_STATUS_SWITCH_PROTOCOLS) {
        wgf_core_priv_format(why, sizeof(why), "the host answered %lu", (unsigned long)status);
    } else {
        WinHttpSetOption(call, WINHTTP_OPTION_RECEIVE_TIMEOUT, &forever, sizeof(forever)); /* a message's wait */
        c.handle = WinHttpWebSocketCompleteUpgrade(call, 0);
        c.socket = c.handle;
        if (c.handle == NULL) failed(why, sizeof(why), "the host's answer isn't a WebSocket's");
        else WinHttpSetOption(c.handle, WINHTTP_OPTION_RECEIVE_TIMEOUT, &forever, sizeof(forever));
    }
    if (c.handle != NULL && !wgf_net_priv_ws_is_released(ws) && wgf_net_priv_ws_writer_start(ws, &writer, &c)) {
        wgf_net_priv_ws_push_open(ws);
        read_messages(ws, &c);
        wgf_net_priv_ws_writer_end(ws);
    } else {
        wgf_net_priv_ws_push_closed(ws, WGF_NET_PRIV_WS_LOST, why, strlen(why));
    }
    close_once(&c);
    if (call != NULL) WinHttpCloseHandle(call);
    if (connection != NULL) WinHttpCloseHandle(connection);
    if (session != NULL) WinHttpCloseHandle(session);
    free(host);
    free(path);
    free(agent);
}
