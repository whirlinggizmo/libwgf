/* wgf-echo, the test server for libwgf's network calls, made on the network listener (wgf_net.h):
 * WebSocket on a TCP port and WebTransport on the UDP port of the same number, each on every address.
 * Staged in bin/<os>-<cpu>/ (libwgf/net/CMakeLists.txt), for libwgf's checks, and a binding's or a
 * game's own.
 *
 *     wgf-echo [--port N] [--cert cert.pem --key key.pem] [--wss] [--stdin] [--version] [--help]
 *
 * Its certificate: --cert and --key; else the files $WGF_ECHO_CERT and $WGF_ECHO_KEY name (a
 * certificate a browser trusts, from mkcert, say: then a client doesn't pin it); else the test
 * certificate beside it (wgf-echo-cert.pem and -key.pem, which a client pins by its hash). With one,
 * WebTransport is served. Its WebSocket is ws://, or with --wss wss:// on the certificate: a browser
 * accepts wss:// only from a certificate it trusts, which it can't pin as WebTransport's is. It
 * prints a line, "wgf-echo: ws://127.0.0.1:N/ https://127.0.0.1:N/" (the second "none" without
 * WebTransport: no certificate or MsQuic), then "wgf-echo: certificate PATH, SHA-256 HASH"
 * where it has one, and serves until it is stopped (Ctrl-C), or with --stdin until its standard
 * input ends, as a check that starts it requires. --version prints its version (libwgf's), --help
 * how it is used (CONVENTIONS.md, "Tooling"); an argument it
 * doesn't know, or an option without its value, is refused with that (exit 2), never ignored.
 *
 * Every session is accepted. A message comes back as it came, text as text and bytes as bytes
 * (WebTransport's as bytes, framed as wgf_webtransport.h states), and a datagram as it came; the text
 * message "close" ends a WebSocket with 4000 and "bye", the datagram "close" a WebTransport session
 * with 7 and "bye".
 *
 * It calls the public calls alone, as a server in another language does: it is linked with the
 * network layer's shared library (libwgf-net.so, wgf-net.dll), and its threads and clock are the
 * system's own, below. Built as its own program, and into the native WebTransport test
 * (wgf_net_webtransport_test.c) with WGF_NET_ECHO_LIBRARY: its WebTransport half on a thread of its
 * own (wgf_net_echo.h). */

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* nanosleep, readlink */
#endif

#include "wgf_net_echo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_net.h"

/* ---- the system's threads, a lock, a clock, and the program's folder ---------------------- */

#if defined(_WIN32)
#include <windows.h>
typedef HANDLE echo_thread_t;
typedef CRITICAL_SECTION echo_mutex_t;
typedef CONDITION_VARIABLE echo_cond_t;
typedef struct echo_start_t {
    void (*fn)(void *);
    void *argument;
} echo_start_t;
static DWORD WINAPI echo_trampoline(LPVOID start)
{
    echo_start_t run = *(echo_start_t *)start;
    free(start);
    run.fn(run.argument);
    return 0;
}
static bool thread_start(echo_thread_t *thread, void (*fn)(void *), void *argument)
{
    echo_start_t *start = (echo_start_t *)malloc(sizeof(echo_start_t));
    if (start == NULL) return false;
    start->fn = fn;
    start->argument = argument;
    *thread = CreateThread(NULL, 0, echo_trampoline, start, 0, NULL);
    if (*thread == NULL) free(start);
    return *thread != NULL;
}
static void thread_join(echo_thread_t *thread)
{
    WaitForSingleObject(*thread, INFINITE);
    CloseHandle(*thread);
}
static void mutex_init(echo_mutex_t *mutex) { InitializeCriticalSection(mutex); }
static void mutex_lock(echo_mutex_t *mutex) { EnterCriticalSection(mutex); }
static void mutex_unlock(echo_mutex_t *mutex) { LeaveCriticalSection(mutex); }
static void cond_init(echo_cond_t *cond) { InitializeConditionVariable(cond); }
static void cond_wait(echo_cond_t *cond, echo_mutex_t *mutex) { SleepConditionVariableCS(cond, mutex, INFINITE); }
static void cond_broadcast(echo_cond_t *cond) { WakeAllConditionVariable(cond); }
static void nap(void) { Sleep(2); }
#if !defined(WGF_NET_ECHO_LIBRARY) /* the program's alone: its test certificate beside it */
static bool program_dir(char *out, size_t size)
{
    char *slash;
    const DWORD length = GetModuleFileNameA(NULL, out, (DWORD)size);
    if (length == 0 || length >= size) return false;
    for (slash = out + length; slash > out && *slash != '\\' && *slash != '/'; slash--) {
    }
    *slash = '\0';
    return true;
}
#endif
#else
#include <pthread.h>
#include <time.h>
#include <unistd.h>
typedef pthread_t echo_thread_t;
typedef pthread_mutex_t echo_mutex_t;
typedef pthread_cond_t echo_cond_t;
typedef struct echo_start_t {
    void (*fn)(void *);
    void *argument;
} echo_start_t;
static void *echo_trampoline(void *start)
{
    echo_start_t run = *(echo_start_t *)start;
    free(start);
    run.fn(run.argument);
    return NULL;
}
static bool thread_start(echo_thread_t *thread, void (*fn)(void *), void *argument)
{
    echo_start_t *start = (echo_start_t *)malloc(sizeof(echo_start_t));
    if (start == NULL) return false;
    start->fn = fn;
    start->argument = argument;
    if (pthread_create(thread, NULL, echo_trampoline, start) == 0) return true;
    free(start);
    return false;
}
static void thread_join(echo_thread_t *thread) { pthread_join(*thread, NULL); }
static void mutex_init(echo_mutex_t *mutex) { pthread_mutex_init(mutex, NULL); }
static void mutex_lock(echo_mutex_t *mutex) { pthread_mutex_lock(mutex); }
static void mutex_unlock(echo_mutex_t *mutex) { pthread_mutex_unlock(mutex); }
static void cond_init(echo_cond_t *cond) { pthread_cond_init(cond, NULL); }
static void cond_wait(echo_cond_t *cond, echo_mutex_t *mutex) { pthread_cond_wait(cond, mutex); }
static void cond_broadcast(echo_cond_t *cond) { pthread_cond_broadcast(cond); }
static void nap(void)
{
    const struct timespec two_ms = {0, 2000000};
    nanosleep(&two_ms, NULL);
}
#if !defined(WGF_NET_ECHO_LIBRARY) /* the program's alone: its test certificate beside it */
static bool program_dir(char *out, size_t size)
{
    char *slash;
    const ssize_t length = readlink("/proc/self/exe", out, size - 1);
    if (length <= 0) return false;
    out[length] = '\0';
    slash = strrchr(out, '/');
    if (slash == NULL) return false;
    *slash = '\0';
    return true;
}
#endif
#endif

#if defined(WGF_NET_ECHO_WEBTRANSPORT)
#include "cert.h" /* libwtf's: the certificate's hash, which it prints */
#endif

/* ---- the echo ---------------------------------------------------------------------------- */

/* A listener's events answered: requests accepted, messages and datagrams sent back, "close"
 * closing. Its sessions' ends counted in *ended. */
static void echo(wgf_net_listener_t listener, int *ended)
{
    if (listener == 0) return;
    wgf_net_listener_update(listener);
    while (wgf_net_listener_pop_event(listener)) {
        const wgf_net_session_t session = wgf_net_listener_get_event_session(listener);
        const unsigned char *data = wgf_net_listener_get_data(listener);
        const int size = wgf_net_listener_get_data_size(listener);
        const bool is_close = size == 5 && memcmp(data, "close", 5) == 0;
        switch (wgf_net_listener_get_event_type(listener)) {
        case WGF_NET_EVENT_REQUEST:
            wgf_net_listener_accept_session(listener, session);
            break;
        case WGF_NET_EVENT_MESSAGE:
            if (is_close && wgf_net_listener_is_event_text(listener)) {
                wgf_net_listener_close_session(listener, session, 4000, "bye");
            } else {
                wgf_net_listener_send_message(listener, session, data, size, wgf_net_listener_is_event_text(listener));
            }
            break;
        case WGF_NET_EVENT_DATAGRAM:
            if (is_close) wgf_net_listener_close_session(listener, session, 7, "bye");
            else wgf_net_listener_send_datagram(listener, session, data, size);
            break;
        case WGF_NET_EVENT_CLOSED:
            if (ended != NULL) (*ended)++;
            break;
        default:
            break;
        }
    }
}

/* ---- its WebTransport half on a thread of its own, for a test's process ---------------- */

static struct {
    echo_thread_t thread;
    echo_mutex_t lock; /* over ended, stopping, started */
    echo_cond_t ready;
    int port;
    const char *certificate, *key;
    int ended;
    bool stopping, started, made;
} wt;

static void wt_run(void *argument)
{
    wgf_net_listener_t listener;
    int ended = 0;
    (void)argument;
    listener = wgf_net_listener_create_webtransport(wt.port, wt.certificate, wt.key);
    mutex_lock(&wt.lock);
    wt.made = listener != 0;
    wt.started = true;
    cond_broadcast(&wt.ready);
    mutex_unlock(&wt.lock);
    for (;;) {
        bool stopping;
        echo(listener, &ended);
        mutex_lock(&wt.lock);
        wt.ended = ended;
        stopping = wt.stopping || listener == 0;
        mutex_unlock(&wt.lock);
        if (stopping) break;
        nap();
    }
    if (listener != 0) wgf_net_listener_destroy(listener);
}

bool wgf_net_echo_wt_start(int port, const char *certificate_path, const char *key_path)
{
    bool made;
    memset(&wt, 0, sizeof(wt));
    mutex_init(&wt.lock);
    cond_init(&wt.ready);
    wt.port = port;
    wt.certificate = certificate_path;
    wt.key = key_path;
    if (!thread_start(&wt.thread, wt_run, NULL)) return false;
    mutex_lock(&wt.lock);
    while (!wt.started) cond_wait(&wt.ready, &wt.lock);
    made = wt.made;
    mutex_unlock(&wt.lock);
    if (!made) thread_join(&wt.thread);
    return made;
}

void wgf_net_echo_wt_stop(void)
{
    mutex_lock(&wt.lock);
    wt.stopping = true;
    mutex_unlock(&wt.lock);
    thread_join(&wt.thread);
}

int wgf_net_echo_wt_disconnects(void)
{
    int now;
    mutex_lock(&wt.lock);
    now = wt.ended;
    mutex_unlock(&wt.lock);
    return now;
}

/* ---- the program ------------------------------------------------------------------------- */

#if !defined(WGF_NET_ECHO_LIBRARY)

static bool readable(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) return false;
    fclose(file);
    return true;
}

/* The certificate and key, where none is named: $WGF_ECHO_CERT's and $WGF_ECHO_KEY's, else the
 * test certificate beside the program. False without either. */
static bool find_certificate(char *certificate, char *key, size_t size)
{
    char dir[1024];
    const char *cert_path = getenv("WGF_ECHO_CERT"), *key_path = getenv("WGF_ECHO_KEY");
    if (cert_path != NULL && cert_path[0] != '\0' && key_path != NULL && key_path[0] != '\0') {
        snprintf(certificate, size, "%s", cert_path);
        snprintf(key, size, "%s", key_path);
        if (readable(certificate) && readable(key)) return true;
        fprintf(stderr, "wgf-echo: WGF_ECHO_CERT or WGF_ECHO_KEY names a file that can't be read\n");
    }
    if (!program_dir(dir, sizeof(dir))) return false;
    snprintf(certificate, size, "%s/wgf-echo-cert.pem", dir);
    snprintf(key, size, "%s/wgf-echo-key.pem", dir);
    return readable(certificate) && readable(key);
}

/* "wgf-echo: certificate PATH, SHA-256 HASH", the hash a client pins it by (wgf_webtransport_create). */
static void print_certificate(const char *path)
{
#if defined(WGF_NET_ECHO_WEBTRANSPORT)
    uint8_t *der = NULL, digest[WTF_CERT_SHA256_SIZE];
    size_t length = 0, i;
    if (wtf_cert_load_der_from_file(path, &der, &length) != WTF_SUCCESS) return;
    if (wtf_cert_sha256(der, length, digest)) {
        printf("wgf-echo: certificate %s, SHA-256 ", path);
        for (i = 0; i < WTF_CERT_SHA256_SIZE; i++) printf("%s%02x", i > 0 ? ":" : "", digest[i]);
        printf("\n");
    }
    free(der);
#else
    (void)path;
#endif
}

static struct {
    echo_mutex_t lock;
    bool ended;
} input;

/* --stdin's watch: its standard input read to its end. */
static void watch_input(void *argument)
{
    (void)argument;
    while (getchar() != EOF) {
    }
    mutex_lock(&input.lock);
    input.ended = true;
    mutex_unlock(&input.lock);
}

#ifndef WGF_ECHO_VERSION
#define WGF_ECHO_VERSION "unknown"
#endif

#define USAGE                                                                                                \
    "usage: wgf-echo [--port N] [--cert cert.pem --key key.pem] [--wss] [--stdin]\n"                          \
    "  --port N        its WebSocket's TCP port and its WebTransport's UDP port (default: a free one)\n"      \
    "  --cert, --key   its certificate and key, PEM files (default: $WGF_ECHO_CERT and $WGF_ECHO_KEY,\n"      \
    "                  else the test certificate beside it); with one, WebTransport is served\n"             \
    "  --wss           its WebSocket as wss:// on the certificate, rather than ws://\n"                       \
    "  --stdin         serve until its standard input ends, rather than until it is stopped\n"                \
    "  --version       print the version and stop\n"                                                       \
    "  --help          print this and stop\n"

/* An argument refused, with why and how wgf-echo is used: its exit code. */
static int refuse(const char *argument, const char *why)
{
    fprintf(stderr, "wgf-echo: %s %s\n%s", argument, why, USAGE);
    return 2;
}

/* A port, 0 to 65535, from text that is a number alone. */
static bool port_of(const char *text, int *port)
{
    char *end;
    const long value = strtol(text, &end, 10);
    if (end == text || *end != '\0' || value < 0 || value > 65535) return false;
    *port = (int)value;
    return true;
}

int main(int argc, char **argv)
{
    char found_certificate[1200], found_key[1200];
    const char *certificate = NULL, *key = NULL;
    wgf_net_listener_t websocket, webtransport = 0;
    echo_thread_t watcher;
    int port = 0, i;
    bool until_stdin = false, wss = false;
    for (i = 1; i < argc; i++) {
        const char *name = argv[i], *value = i + 1 < argc ? argv[i + 1] : NULL;
        const bool valued = strcmp(name, "--port") == 0 || strcmp(name, "--cert") == 0 || strcmp(name, "--key") == 0;
        if (strcmp(name, "--help") == 0 || strcmp(name, "-h") == 0) {
            printf("%s", USAGE);
            return 0;
        }
        if (strcmp(name, "--version") == 0) {
            printf("wgf-echo %s\n", WGF_ECHO_VERSION);
            return 0;
        }
        if (strcmp(name, "--stdin") == 0) {
            until_stdin = true;
            continue;
        }
        if (strcmp(name, "--wss") == 0) {
            wss = true;
            continue;
        }
        if (!valued) return refuse(name, "isn't an option");
        if (value == NULL) return refuse(name, "requires a value");
        i++;
        if (strcmp(name, "--cert") == 0) certificate = value;
        else if (strcmp(name, "--key") == 0) key = value;
        else if (!port_of(value, &port)) return refuse(value, "isn't a port, 0 to 65535");
    }
    if ((certificate == NULL || key == NULL) &&
        find_certificate(found_certificate, found_key, sizeof(found_certificate))) {
        certificate = found_certificate;
        key = found_key;
    }
    websocket = wgf_net_listener_create_websocket(port, wss ? certificate : NULL, wss ? key : NULL);
    if (websocket == 0) {
        fprintf(stderr, "wgf-echo: port %d couldn't be listened on\n", port);
        return 1;
    }
    port = wgf_net_listener_get_port(websocket);
    if (certificate != NULL) webtransport = wgf_net_listener_create_webtransport(port, certificate, key);
    if (webtransport != 0) {
        printf("wgf-echo: %s://127.0.0.1:%d/ https://127.0.0.1:%d/\n", wss ? "wss" : "ws", port, port);
        print_certificate(certificate);
    } else {
        printf("wgf-echo: %s://127.0.0.1:%d/ none\n", wss && certificate != NULL ? "wss" : "ws", port);
    }
    fflush(stdout);
    mutex_init(&input.lock);
    if (until_stdin && !thread_start(&watcher, watch_input, NULL)) return 1;
    for (;;) { /* until it is stopped, or its standard input ends */
        bool ended;
        echo(websocket, NULL);
        echo(webtransport, NULL);
        mutex_lock(&input.lock);
        ended = input.ended;
        mutex_unlock(&input.lock);
        if (ended) break;
        nap();
    }
    wgf_net_listener_destroy(webtransport);
    wgf_net_listener_destroy(websocket);
    return 0;
}

#endif
