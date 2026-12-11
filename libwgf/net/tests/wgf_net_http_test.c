#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET socket_t;
typedef int socklen_t_;
#define close_socket closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int socket_t;
typedef socklen_t socklen_t_;
#define close_socket close
#define INVALID_SOCKET (-1)
#include <signal.h>
#endif

#include "wgf_core_os_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_priv.h"
#include "wgf_core_thread_priv.h"
#include "wgf_http.h"
#include "wgf_net_http_priv.h"

/* HTTP requests, natively (wgf_http.h), through the system's HTTP client, to a server of this
 * test's own on 127.0.0.1, so the network isn't required: each method, its headers and its body
 * as the server received them; the answer's code, headers, text, and bytes; a 404 an answer; a
 * redirect followed; a request that takes too long, and one to a port nothing listens on, FAILED
 * with why; more at once than are made at once; one destroyed while it is out; and what is
 * refused. Skipped (77) where the system doesn't have a client. */

static int failures;

#define CHECK(x)                                                                                                     \
    do {                                                                                                             \
        if (!(x)) {                                                                                                  \
            printf("FAIL: %s:%d: %s\n", __FILE__, __LINE__, #x);                                                    \
            failures++;                                                                                              \
        }                                                                                                            \
    } while (0)

/* ----------------------------------------------------------------- the server ---- */

static socket_t listening = INVALID_SOCKET;
static int port;
static wgf_core_priv_mutex_t lock; /* over what the server's thread and the test both read */
static int served;
static bool stopping;

static bool is_stopping(void)
{
    bool now;
    wgf_core_priv_mutex_lock(&lock);
    now = stopping;
    wgf_core_priv_mutex_unlock(&lock);
    return now;
}

/* Answers with `body`, `size` bytes of it. */
static void answer(socket_t client, const char *status, const char *extra, const char *body, int size, bool head)
{
    char reply[512];
    const int count = snprintf(reply, sizeof(reply), "HTTP/1.1 %s\r\nContent-Length: %d\r\nConnection: close\r\n%s\r\n",
                               status, size, extra);
    send(client, reply, count, 0);
    if (!head) send(client, body, size, 0);
}

/* One request's connection: its head and its body read, answered, closed. */
static void serve_one(void *arg)
{
    const socket_t client = *(socket_t *)arg;
    char request[8192] = "", echo[8192];
    const char *path, *body, *length;
    int got = 0, size = 0, want = 0;
    bool head;
    free(arg);
    for (;;) {
        const int count = (int)recv(client, request + got, (int)sizeof(request) - 1 - got, 0);
        if (count <= 0) break;
        got += count;
        request[got] = '\0';
        body = strstr(request, "\r\n\r\n");
        if (body == NULL) continue;
        length = strstr(request, "Content-Length: ");
        want = length != NULL && length < body ? atoi(length + 16) : 0;
        size = got - (int)(body + 4 - request);
        if (size >= want) break;
    }
    head = strncmp(request, "HEAD ", 5) == 0;
    path = strchr(request, ' ');
    path = path != NULL ? path + 1 : "";
    if (strncmp(path, "/echo ", 6) == 0) { /* the request as it arrived */
        const int count = snprintf(echo, sizeof(echo), "%s", request);
        answer(client, "200 OK", "X-Two-Words: As It Was\r\n", echo, count, head);
    } else if (strncmp(path, "/bytes ", 7) == 0) {
        answer(client, "200 OK", "", "a\0b\0", 4, head);
    } else if (strncmp(path, "/empty ", 7) == 0) {
        answer(client, "200 OK", "", "", 0, head);
    } else if (strncmp(path, "/moved ", 7) == 0) {
        answer(client, "302 Found", "Location: /bytes\r\nX-First: yes\r\n", "", 0, head);
    } else if (strncmp(path, "/slow ", 6) == 0) {
        wgf_core_priv_os_sleep(1.5);
        answer(client, "200 OK", "", "late", 4, head);
    } else {
        answer(client, "404 Not Found", "", "none here", 9, head);
    }
    wgf_core_priv_mutex_lock(&lock);
    served++;
    wgf_core_priv_mutex_unlock(&lock);
    close_socket(client);
}

/* Each connection on a thread of its own, so a slow one doesn't hold the others. */
static void serve(void *unused)
{
    (void)unused;
    for (;;) {
        const socket_t client = accept(listening, NULL, NULL);
        wgf_core_priv_thread_t thread;
        socket_t *given;
        if (client == INVALID_SOCKET || is_stopping()) {
            if (client != INVALID_SOCKET) close_socket(client);
            return;
        }
        given = (socket_t *)malloc(sizeof(*given));
        if (given == NULL) return;
        *given = client;
        if (wgf_core_priv_thread_create(&thread, serve_one, given)) wgf_core_priv_thread_detach(&thread);
    }
}

static bool start_server(void)
{
    struct sockaddr_in address;
    socklen_t_ size = sizeof(address);
#if defined(_WIN32)
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
#endif
    listening = socket(AF_INET, SOCK_STREAM, 0);
    if (listening == INVALID_SOCKET) return false;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0; /* any free port */
    if (bind(listening, (struct sockaddr *)&address, sizeof(address)) != 0 || listen(listening, 8) != 0 ||
        getsockname(listening, (struct sockaddr *)&address, &size) != 0) {
        return false;
    }
    port = ntohs(address.sin_port);
    return true;
}

/* A connection of its own wakes the server's accept, which then sees `stopping`. */
static void stop_server(wgf_core_priv_thread_t *thread)
{
    struct sockaddr_in address;
    const socket_t wake = socket(AF_INET, SOCK_STREAM, 0);
    wgf_core_priv_mutex_lock(&lock);
    stopping = true;
    wgf_core_priv_mutex_unlock(&lock);
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons((unsigned short)port);
    connect(wake, (struct sockaddr *)&address, sizeof(address));
    wgf_core_priv_thread_join(thread);
    close_socket(wake);
    close_socket(listening);
}

/* ------------------------------------------------------------------ the tests ---- */

static char host[128];

static wgf_http_task_t request(const char *method, const char *path, const char *headers, const char *body)
{
    char url[256];
    snprintf(url, sizeof(url), "%s%s", host, path);
    return wgf_http_request(method, url, headers, (const unsigned char *)body, body != NULL ? (int)strlen(body) : 0);
}

/* A task ticked until it isn't PENDING: its last status. */
static wgf_http_task_status_t finish(wgf_http_task_t task)
{
    for (int i = 0; i < 1000 && wgf_http_task_get_status(task) == WGF_HTTP_TASK_STATUS_PENDING; i++) {
        wgf_core_priv_part_update(0.0f);
        wgf_core_priv_os_sleep(0.005);
    }
    return wgf_http_task_get_status(task);
}

static bool has(const char *text, const char *part)
{
    return strstr(text, part) != NULL;
}

int main(void)
{
    char why[256] = "", url[160];
    wgf_core_priv_thread_t server;
    wgf_http_task_t task, many[20];
    int i;
#if !defined(_WIN32)
    signal(SIGPIPE, SIG_IGN); /* the server's, answering a request given up */
#endif
    wgf_core_priv_mutex_init(&lock);
    if (!start_server() || !wgf_core_priv_thread_create(&server, serve, NULL)) {
        printf("wgf_net_http_test: SKIP (a server couldn't be started on 127.0.0.1)\n");
        return 77;
    }
    snprintf(host, sizeof(host), "http://127.0.0.1:%d", port);
    wgf_core_priv_init();
    wgf_net_priv_http_install();
    snprintf(url, sizeof(url), "%s/", host);
    if (!wgf_net_priv_http_head(url, 2000, why, sizeof(why))) {
        printf("wgf_net_http_test: SKIP (%s)\n", why);
        stop_server(&server);
        wgf_core_priv_shutdown();
        return 77;
    }

    /* a GET: PENDING until an update, then its answer; its headers sent, the answer's in small letters */
    task = request("GET", "/echo", "X-Score: 12\nAccept: text/plain\r\n\nX-Last:none", NULL);
    CHECK(task != 0 && wgf_http_task_get_status(task) == WGF_HTTP_TASK_STATUS_PENDING);
    CHECK(wgf_http_task_get_response_code(task) == 0 && wgf_http_task_get_data(task) == NULL &&
          wgf_http_task_get_text(task)[0] == '\0');
    CHECK(finish(task) == WGF_HTTP_TASK_STATUS_DONE && wgf_http_task_get_response_code(task) == 200);
    CHECK(strncmp(wgf_http_task_get_text(task), "GET /echo HTTP/1.1\r\n", 20) == 0);
    CHECK(has(wgf_http_task_get_text(task), "X-Score: 12\r\n") &&
          has(wgf_http_task_get_text(task), "Accept: text/plain\r\n"));
    CHECK(has(wgf_http_task_get_headers(task), "x-two-words: As It Was\n") && wgf_http_task_get_error(task)[0] == '\0');
    CHECK(wgf_http_task_destroy(task) && !wgf_http_task_destroy(task));
    CHECK(wgf_http_task_get_status(task) == WGF_HTTP_TASK_STATUS_NONE);

    /* a POST and a PUT: the method, and the body */
    task = request("POST", "/echo", "Content-Type: application/json", "{\"score\": 5}");
    CHECK(finish(task) == WGF_HTTP_TASK_STATUS_DONE);
    CHECK(strncmp(wgf_http_task_get_text(task), "POST /echo ", 11) == 0);
    CHECK(has(wgf_http_task_get_text(task), "application/json\r\n") &&
          has(wgf_http_task_get_text(task), "\r\n\r\n{\"score\": 5}"));
    wgf_http_task_destroy(task);
    task = request("PUT", "/echo", NULL, "new");
    CHECK(finish(task) == WGF_HTTP_TASK_STATUS_DONE);
    CHECK(strncmp(wgf_http_task_get_text(task), "PUT /echo ", 10) == 0 &&
          has(wgf_http_task_get_text(task), "\r\n\r\nnew"));
    wgf_http_task_destroy(task);
    task = request("DELETE", "/echo", NULL, NULL);
    CHECK(finish(task) == WGF_HTTP_TASK_STATUS_DONE && strncmp(wgf_http_task_get_text(task), "DELETE /echo ", 13) == 0);
    wgf_http_task_destroy(task);

    /* bytes, with a NUL among them; an answer without any; a HEAD */
    task = request("GET", "/bytes", NULL, NULL);
    CHECK(finish(task) == WGF_HTTP_TASK_STATUS_DONE && wgf_http_task_get_data_size(task) == 4);
    CHECK(wgf_http_task_get_data_size(task) == 4 && memcmp(wgf_http_task_get_data(task), "a\0b\0\0", 5) == 0);
    wgf_http_task_destroy(task);
    task = request("GET", "/empty", NULL, NULL);
    CHECK(finish(task) == WGF_HTTP_TASK_STATUS_DONE && wgf_http_task_get_data_size(task) == 0 &&
          wgf_http_task_get_text(task)[0] == '\0');
    wgf_http_task_destroy(task);
    task = request("HEAD", "/bytes", NULL, NULL);
    CHECK(finish(task) == WGF_HTTP_TASK_STATUS_DONE && wgf_http_task_get_response_code(task) == 200 &&
          wgf_http_task_get_data_size(task) == 0);
    wgf_http_task_destroy(task);

    /* a 404 is an answer, its page read; a redirect followed, the last answer's headers alone */
    task = request("GET", "/absent", NULL, NULL);
    CHECK(finish(task) == WGF_HTTP_TASK_STATUS_DONE && wgf_http_task_get_response_code(task) == 404 &&
          strcmp(wgf_http_task_get_text(task), "none here") == 0);
    wgf_http_task_destroy(task);
    task = request("GET", "/moved", NULL, NULL);
    CHECK(finish(task) == WGF_HTTP_TASK_STATUS_DONE && wgf_http_task_get_response_code(task) == 200 &&
          wgf_http_task_get_data_size(task) == 4 && !has(wgf_http_task_get_headers(task), "x-first"));
    wgf_http_task_destroy(task);

    /* more than are made at once: each answered in the end */
    for (i = 0; i < 20; i++) many[i] = request("GET", "/bytes", NULL, NULL);
    for (i = 0; i < 20; i++) {
        CHECK(finish(many[i]) == WGF_HTTP_TASK_STATUS_DONE);
        wgf_http_task_destroy(many[i]);
    }

    /* one that takes too long; one destroyed while it is out, and one before it is made */
    CHECK(wgf_http_get_timeout() == 30.0f && wgf_http_set_timeout(0.25f) && wgf_http_get_timeout() == 0.25f);
    CHECK(!wgf_http_set_timeout(-1.0f) && wgf_http_get_timeout() == 0.25f);
    task = request("GET", "/slow", NULL, NULL);
    CHECK(finish(task) == WGF_HTTP_TASK_STATUS_FAILED && wgf_http_task_get_error(task)[0] != '\0' &&
          wgf_http_task_get_response_code(task) == 0);
    wgf_http_task_destroy(task);
    wgf_http_set_timeout(30.0f);
    task = request("GET", "/slow", NULL, NULL);
    wgf_core_priv_part_update(0.0f);
    CHECK(wgf_http_task_get_status(task) == WGF_HTTP_TASK_STATUS_PENDING && wgf_http_task_destroy(task));
    task = request("GET", "/bytes", NULL, NULL);
    CHECK(wgf_http_task_destroy(task));

    /* refused: 0 */
    CHECK(wgf_http_request("GET", NULL, NULL, NULL, 0) == 0 && wgf_http_request("GET", "", NULL, NULL, 0) == 0);
    CHECK(wgf_http_request("GET", "file:///etc/hostname", NULL, NULL, 0) == 0);
    CHECK(wgf_http_request("GET", "http://a b/", NULL, NULL, 0) == 0);
    CHECK(wgf_http_request("GET", "http://a/\r\nX: y", NULL, NULL, 0) == 0);
    CHECK(wgf_http_request("get", host, NULL, NULL, 0) == 0 && wgf_http_request(NULL, host, NULL, NULL, 0) == 0);
    CHECK(wgf_http_request("GET", host, "no colon", NULL, 0) == 0);
    CHECK(wgf_http_request("GET", host, "Two Words: x", NULL, 0) == 0);
    CHECK(wgf_http_request("POST", host, NULL, NULL, 3) == 0);
    CHECK(wgf_http_request("GET", host, NULL, (const unsigned char *)"x", 1) == 0);

    /* a port nothing listens on: FAILED, with why */
    stop_server(&server);
    task = request("GET", "/bytes", NULL, NULL);
    CHECK(finish(task) == WGF_HTTP_TASK_STATUS_FAILED && wgf_http_task_get_error(task)[0] != '\0');

    wgf_core_priv_shutdown(); /* with a task left */
    CHECK(wgf_http_task_get_status(task) == WGF_HTTP_TASK_STATUS_NONE);
    wgf_core_priv_os_sleep(1.6); /* the slow one's thread ends on its own */
    printf("wgf_net_http_test: %s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
