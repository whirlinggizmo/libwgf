/* mbedTLS's mutexes and condition variables (MBEDTLS_THREADING_ALT, wgf_net_tls_config.h): libwgf
 * core's own, whose types hold their system's. */
#ifndef WGF_NET_TLS_THREADING_ALT_H
#define WGF_NET_TLS_THREADING_ALT_H

#include "wgf_core_thread_priv.h"

typedef wgf_core_priv_mutex_t mbedtls_platform_mutex_t;
typedef wgf_core_priv_cond_t mbedtls_platform_condition_variable_t;

#endif
