#ifndef WGF_NET_ECHO_H
#define WGF_NET_ECHO_H

#include <stdbool.h>

/* The echo server's WebTransport half (wgf_net_echo.c), for a test that runs it in its own
 * process: false where it can't be started (no MsQuic, or libwtf isn't built). */
bool wgf_net_echo_wt_start(int port, const char *certificate_path, const char *key_path);
void wgf_net_echo_wt_stop(void);
/* How many of its sessions have ended. */
int wgf_net_echo_wt_disconnects(void);

#endif
