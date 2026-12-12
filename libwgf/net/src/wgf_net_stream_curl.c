#define _POSIX_C_SOURCE 200809L /* pthread_sigmask, under strict C11 */
#include "wgf_net_stream_priv.h"

#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>

#include "wgf_core_format_priv.h"
#include "wgf_core_thread_priv.h"
#include "wgf_net_curl_priv.h"

/* A stream on Linux: a connection libcurl makes and encrypts (its CONNECT_ONLY), then read and
 * written as bytes. Two threads can't use one of curl's handles at once, and neither call waits, so
 * each is made under a lock, and the waiting is outside it, on the socket. */

#define WAIT_MS 250 /* a wait's length, so a stream that is stopped is seen to be */

struct wgf_net_priv_stream_t {
    void *easy;
    int socket;
    wgf_core_priv_mutex_t lock; /* over easy, and stopped */
    bool stopped;
    int wait_ms; /* the reading thread's: a read's longest wait, 0 none */
    bool waited_out;
};

static double now(void)
{
    struct timespec at;
    clock_gettime(CLOCK_MONOTONIC, &at);
    return (double)at.tv_sec + (double)at.tv_nsec * 1e-9;
}

wgf_net_priv_stream_t *wgf_net_priv_stream_open(const char *host, int port, bool secure, char *why, size_t why_size)
{
    const bool v6 = strchr(host, ':') != NULL;
    wgf_net_priv_stream_t *stream;
    char error[ERROR_SIZE] = "", url[320];
    int code, at = -1;
    if (!wgf_net_priv_curl_load() || wgf_net_priv_curl.easy_send == NULL || wgf_net_priv_curl.easy_recv == NULL) {
        wgf_core_priv_format(why, why_size, "libcurl isn't installed (libcurl.so.4), which connections are made with");
        return NULL;
    }
    stream = (wgf_net_priv_stream_t *)calloc(1, sizeof(*stream));
    if (stream != NULL) stream->easy = wgf_net_priv_curl.easy_init();
    if (stream == NULL || stream->easy == NULL) {
        wgf_core_priv_format(why, why_size, "curl couldn't start a connection");
        free(stream);
        return NULL;
    }
    wgf_core_priv_format(url, sizeof(url), "%s://%s%s%s:%d/", secure ? "https" : "http", v6 ? "[" : "", host,
                         v6 ? "]" : "", port);
    wgf_net_priv_curl.easy_setopt(stream->easy, (int)OPT_URL, url);
    wgf_net_priv_curl.easy_setopt(stream->easy, (int)OPT_ERRORBUFFER, error);
    wgf_net_priv_curl.easy_setopt(stream->easy, (int)OPT_NOSIGNAL, 1L);
    wgf_net_priv_curl.easy_setopt(stream->easy, (int)OPT_CONNECT_ONLY, 1L);
    wgf_net_priv_curl.easy_setopt(stream->easy, (int)OPT_HTTP_VERSION, HTTP_VERSION_1_1); /* never HTTP/2's frames */
    wgf_net_priv_curl.easy_setopt(stream->easy, (int)OPT_HTTPPROXYTUNNEL, 1L); /* a proxy's, as a tunnel */
    wgf_net_priv_curl.easy_setopt(stream->easy, (int)OPT_CONNECTTIMEOUT_MS, CONNECT_MS);
    code = wgf_net_priv_curl.easy_perform(stream->easy);
    wgf_net_priv_curl.easy_setopt(stream->easy, (int)OPT_ERRORBUFFER, NULL);
    if (code != 0 || wgf_net_priv_curl.easy_getinfo(stream->easy, INFO_ACTIVESOCKET, &at) != 0 || at < 0) {
        wgf_core_priv_format(why, why_size, "%s", error[0] != '\0' ? error : wgf_net_priv_curl.easy_strerror(code));
        wgf_net_priv_curl.easy_cleanup(stream->easy);
        free(stream);
        return NULL;
    }
    stream->socket = at;
    wgf_core_priv_mutex_init(&stream->lock);
    return stream;
}

static void wait_for(const wgf_net_priv_stream_t *stream, short events)
{
    struct pollfd at;
    at.fd = stream->socket;
    at.events = events;
    at.revents = 0;
    poll(&at, 1, WAIT_MS);
}

void wgf_net_priv_stream_set_wait(wgf_net_priv_stream_t *stream, int ms)
{
    stream->wait_ms = ms > 0 ? ms : 0;
}

bool wgf_net_priv_stream_waited_out(const wgf_net_priv_stream_t *stream)
{
    return stream->waited_out;
}

size_t wgf_net_priv_stream_read(wgf_net_priv_stream_t *stream, unsigned char *out, size_t size)
{
    const double until = now() + stream->wait_ms / 1000.0;
    stream->waited_out = false;
    for (;;) {
        size_t got = 0;
        int code = -1;
        wgf_core_priv_mutex_lock(&stream->lock);
        if (!stream->stopped) code = wgf_net_priv_curl.easy_recv(stream->easy, out, size, &got);
        wgf_core_priv_mutex_unlock(&stream->lock);
        if (code == 0) return got;
        if (code != CODE_AGAIN) return 0;
        if (stream->wait_ms > 0 && now() >= until) {
            stream->waited_out = true;
            return 0;
        }
        wait_for(stream, POLLIN);
    }
}

bool wgf_net_priv_stream_write(wgf_net_priv_stream_t *stream, const unsigned char *data, size_t size)
{
    while (size > 0) {
        size_t sent = 0;
        int code = -1;
        wgf_core_priv_mutex_lock(&stream->lock);
        if (!stream->stopped) code = wgf_net_priv_curl.easy_send(stream->easy, data, size, &sent);
        wgf_core_priv_mutex_unlock(&stream->lock);
        if (code == 0) {
            data += sent;
            size -= sent;
        } else if (code == CODE_AGAIN) {
            wait_for(stream, POLLOUT);
        } else {
            return false;
        }
    }
    return true;
}

void wgf_net_priv_stream_stop(wgf_net_priv_stream_t *stream)
{
    wgf_core_priv_mutex_lock(&stream->lock);
    stream->stopped = true;
    wgf_core_priv_mutex_unlock(&stream->lock);
    shutdown(stream->socket, SHUT_RDWR); /* a wait on it returns */
}

void wgf_net_priv_stream_close(wgf_net_priv_stream_t *stream)
{
    wgf_net_priv_curl.easy_cleanup(stream->easy);
    wgf_core_priv_mutex_destroy(&stream->lock);
    free(stream);
}

void wgf_net_priv_stream_thread_begin(void)
{
    sigset_t broken_pipe; /* as a request's thread: wgf_net_http_curl.c */
    sigemptyset(&broken_pipe);
    sigaddset(&broken_pipe, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &broken_pipe, NULL);
}

void wgf_net_priv_stream_thread_end(void)
{
}
