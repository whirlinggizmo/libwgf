/* mbedTLS's configuration for libwgf (deps/mbedtls), on its defaults: its thread safety, as a network
 * listener's TLS runs on the listener's thread and PSA Crypto's key store is shared by every one
 * (TF_PSA_CRYPTO_USER_CONFIG_FILE, libwgf/net/CMakeLists.txt). Its mutexes are libwgf core's
 * (threading_alt.h), one implementation on every system, MSVC's too, which hasn't pthreads;
 * wgf_net_listener_websocket.c sets them before PSA Crypto starts. */
#ifndef WGF_NET_TLS_CONFIG_H
#define WGF_NET_TLS_CONFIG_H

#define MBEDTLS_THREADING_C
#define MBEDTLS_THREADING_ALT

#endif
