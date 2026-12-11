#include "wgf_net_websocket_native_priv.h"

#include <string.h>

/* A system libwgf doesn't make WebSockets on yet (macOS): each is closed at once. */
void wgf_net_priv_ws_run(wgf_net_priv_ws_t *ws, const char *url)
{
    static const char why[] = "libwgf doesn't make WebSockets on this system yet";
    (void)url;
    wgf_net_priv_ws_push_closed(ws, WGF_NET_PRIV_WS_LOST, why, strlen(why));
}
