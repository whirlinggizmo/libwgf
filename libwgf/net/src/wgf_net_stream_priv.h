#ifndef WGF_NET_STREAM_PRIV_H
#define WGF_NET_STREAM_PRIV_H

#include <stdbool.h>
#include <stddef.h>

/* A connection to a host, encrypted or not, its bytes read by one thread and written by another:
 * what a WebSocket is made over. Windows' is Winsock's with Schannel's encryption
 * (wgf_net_stream_schannel.c), Linux's libcurl's (wgf_net_stream_curl.c), Android's Java's
 * (wgf_net_stream_android.c). */

typedef struct wgf_net_priv_stream_t wgf_net_priv_stream_t;

/* Connects, the host's certificate verified where `secure`. NULL with `why`. */
wgf_net_priv_stream_t *wgf_net_priv_stream_open(const char *host, int port, bool secure, char *why, size_t why_size);
/* Waits for bytes, and reads up to `size`: how many, or 0 once it has ended. */
size_t wgf_net_priv_stream_read(wgf_net_priv_stream_t *stream, unsigned char *out, size_t size);
bool wgf_net_priv_stream_write(wgf_net_priv_stream_t *stream, const unsigned char *data, size_t size);
/* A read waits at most `ms` for bytes, then returns 0 as if it had ended; 0, as it starts, waits as
 * long as they take. The opening's answer is waited for so, so a host that never answers is given up. */
void wgf_net_priv_stream_set_wait(wgf_net_priv_stream_t *stream, int ms);
/* Whether the last read returned 0 because it waited that long, not because the stream ended.
 * Each stream reads the system's own clock: core's isn't a network thread's to read. */
bool wgf_net_priv_stream_waited_out(const wgf_net_priv_stream_t *stream);
/* Ends it, from any thread: a read waiting returns 0. */
void wgf_net_priv_stream_stop(wgf_net_priv_stream_t *stream);
void wgf_net_priv_stream_close(wgf_net_priv_stream_t *stream);

/* Around a thread's use of a stream (Android's attach to the Java VM). */
void wgf_net_priv_stream_thread_begin(void);
void wgf_net_priv_stream_thread_end(void);

/* Bytes nobody can guess, for the protocol's key and masks. */
bool wgf_net_priv_stream_random(unsigned char *out, size_t size);

#endif
