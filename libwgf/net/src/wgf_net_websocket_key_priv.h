#ifndef WGF_NET_WEBSOCKET_KEY_PRIV_H
#define WGF_NET_WEBSOCKET_KEY_PRIV_H

#include <stddef.h>

/* The WebSocket protocol's opening: the key a client sends, and the answer that proves its host
 * read it. A file of their own, for a test's host. */

/* `out`: 4 characters for each 3 bytes or part of 3, and a NUL. */
void wgf_net_priv_ws_base64(const unsigned char *data, size_t size, char *out);
/* The answer a host gives to `key`, of at most 32 characters. */
void wgf_net_priv_ws_accept_of(const char *key, char out[32]);

#endif
