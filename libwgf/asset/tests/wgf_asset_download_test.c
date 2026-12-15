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
#endif

#include "wgf_asset.h"
#include "wgf_asset_priv.h"
#include "wgf_core_fs_priv.h"
#include "wgf_core_os_priv.h"
#include "wgf_core_priv.h"
#include "wgf_core_thread_priv.h"
#include "wgf_net_http_priv.h"

/* libwgf's downloader, natively (wgf_asset_set_fetching without
 * wgf_asset_set_fetch_by_application): a URL host's files downloaded by the system's HTTP
 * client, from a server of this test's own on 127.0.0.1, so the network isn't required. A
 * file downloaded into the cache and read back, a 404 (failed, its page never the file), a
 * redirect followed, a ping answered, and a ping of a port nothing listens on. Skipped (77)
 * where the system doesn't have a client. Files under asset_download_test/. */

#define TEST_DIR "asset_download_test"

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

static int served_count(void)
{
    int count;
    wgf_core_priv_mutex_lock(&lock);
    count = served;
    wgf_core_priv_mutex_unlock(&lock);
    return count;
}

static void answer(socket_t client, const char *status, const char *extra, const char *body, bool head)
{
    char reply[512];
    const int count = snprintf(reply, sizeof(reply),
                               "HTTP/1.1 %s\r\nContent-Length: %d\r\nConnection: close\r\n%s\r\n%s", status,
                               (int)strlen(body), extra, head ? "" : body);
    send(client, reply, count, 0);
}

/* One request a connection: its first line read, answered, closed. */
static void serve(void *unused)
{
    (void)unused;
    for (;;) {
        char request[2048] = "";
        int got = 0;
        socket_t client = accept(listening, NULL, NULL);
        if (client == INVALID_SOCKET || is_stopping()) {
            if (client != INVALID_SOCKET) close_socket(client);
            return;
        }
        while (got < (int)sizeof(request) - 1 && strstr(request, "\r\n\r\n") == NULL) {
            const int count = (int)recv(client, request + got, (int)sizeof(request) - 1 - got, 0);
            if (count <= 0) break;
            got += count;
            request[got] = '\0';
        }
        {
            const bool head = strncmp(request, "HEAD ", 5) == 0;
            const char *path = strchr(request, ' ');
            path = path != NULL ? path + 1 : "";
            if (strncmp(path, "/files/hello.txt ", 17) == 0) {
                answer(client, "200 OK", "", "hello", head);
            } else if (strncmp(path, "/moved.txt ", 11) == 0) {
                answer(client, "302 Found", "Location: /files/hello.txt\r\n", "", head);
            } else if (strncmp(path, "/ ", 2) == 0) {
                answer(client, "200 OK", "", "the root", head);
            } else {
                answer(client, "404 Not Found", "", "not the file", head);
            }
            wgf_core_priv_mutex_lock(&lock);
            served++;
            wgf_core_priv_mutex_unlock(&lock);
        }
        close_socket(client);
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

/* A task ticked until it finishes, a download's thread given its time: its last status. */
static wgf_asset_task_status_t finish(wgf_asset_task_t task)
{
    for (int i = 0; i < 2000 && wgf_asset_task_get_status(task) == WGF_ASSET_TASK_STATUS_PENDING; i++) {
        wgf_core_priv_update();
        CHECK(wgf_asset_fetch_next() == 0); /* libwgf's downloader takes them, never the application */
        wgf_core_priv_os_sleep(0.005);
    }
    return wgf_asset_task_get_status(task);
}

static bool cached(const char *path, const char *want)
{
    char full[1024], got[64] = "";
    FILE *f;
    snprintf(full, sizeof(full), "%s/%s", wgf_asset_get_cache_dir(), path);
    f = fopen(full, "rb");
    if (f == NULL) return false;
    if (fgets(got, sizeof(got), f) == NULL) got[0] = '\0';
    fclose(f);
    return strcmp(got, want) == 0;
}

int main(void)
{
    char exe_dir[1024], host[128], url[160], why[256] = "";
    wgf_core_priv_thread_t server;
    wgf_asset_task_t task;
    bool placed = false;
#if defined(__ANDROID__) /* in an APK (wgf_test ACTIVITY), its own files directory: its executable's isn't written */
    placed = wgf_core_priv_os_android_dir(false, exe_dir, sizeof(exe_dir)) && wgf_core_priv_os_chdir(exe_dir);
#endif
    if (!placed && wgf_core_priv_os_executable_dir(exe_dir, sizeof(exe_dir))) wgf_core_priv_os_chdir(exe_dir);
    wgf_core_priv_mutex_init(&lock);
    if (!start_server() || !wgf_core_priv_thread_create(&server, serve, NULL)) {
        printf("wgf_asset_download_test: SKIP (a server couldn't be started on 127.0.0.1)\n");
        return 77;
    }
    snprintf(host, sizeof(host), "http://127.0.0.1:%d", port);
    wgf_core_priv_init();
    wgf_core_priv_os_remove_tree(TEST_DIR);
    wgf_core_priv_os_mkdir(TEST_DIR);
    CHECK(wgf_asset_set_cache_dir(TEST_DIR "/cache"));
    CHECK(wgf_asset_set_fetching(true) && !wgf_asset_is_fetch_by_application());
    /* the system's client, asked directly first: without one the rest can't be tested */
    snprintf(url, sizeof(url), "%s/", host);
    if (!wgf_net_priv_http_head(url, 2000, why, sizeof(why))) {
        printf("wgf_asset_download_test: SKIP (%s)\n", why);
        stop_server(&server);
        wgf_core_priv_shutdown();
        wgf_core_priv_os_remove_tree(TEST_DIR);
        return 77;
    }
    CHECK(wgf_asset_set_host(host));

    /* a file the host has: downloaded into the cache, whole */
    task = wgf_asset_ensure("files/hello.txt", NULL, 0);
    CHECK(finish(task) == WGF_ASSET_TASK_STATUS_DONE);
    CHECK(cached("files/hello.txt", "hello"));
    wgf_asset_task_destroy(task);

    /* again: the cache's, without a request */
    {
        const int before = served_count();
        task = wgf_asset_ensure("files/hello.txt", NULL, 0);
        CHECK(finish(task) == WGF_ASSET_TASK_STATUS_DONE && served_count() == before);
        wgf_asset_task_destroy(task);
    }

    /* one it hasn't: failed, and its 404 page isn't left as the file */
    task = wgf_asset_ensure("files/absent.txt", NULL, 0);
    CHECK(finish(task) == WGF_ASSET_TASK_STATUS_FAILED);
    CHECK(!cached("files/absent.txt", "not the file"));
    wgf_asset_task_destroy(task);

    /* a redirect followed to the file */
    task = wgf_asset_ensure("moved.txt", NULL, 0);
    CHECK(finish(task) == WGF_ASSET_TASK_STATUS_DONE);
    CHECK(cached("moved.txt", "hello"));
    wgf_asset_task_destroy(task);

    /* a ping: the host answers; a port nothing listens on doesn't */
    task = wgf_asset_ping(NULL, 2000);
    CHECK(finish(task) == WGF_ASSET_TASK_STATUS_DONE && wgf_asset_task_get_milliseconds(task) >= 0.0f);
    wgf_asset_task_destroy(task);
    stop_server(&server);
    task = wgf_asset_ping(host, 2000);
    CHECK(finish(task) == WGF_ASSET_TASK_STATUS_FAILED);
    wgf_asset_task_destroy(task);

    /* a URL that isn't http: refused by the client itself */
    CHECK(!wgf_net_priv_http_head("file:///etc/hostname", 1000, why, sizeof(why)));

    wgf_asset_set_fetching(false);
    wgf_core_priv_shutdown();
    wgf_core_priv_os_remove_tree(TEST_DIR);
    printf("wgf_asset_download_test: %s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
