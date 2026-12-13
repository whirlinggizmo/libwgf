#include "wgf_net_webtransport_priv.h"

#include <stdlib.h>
#include <string.h>


/* No WebTransport on this system (macOS, and a web build under node): a session is CLOSED at once. */

struct wgf_net_priv_wt_t {
    bool polled;
};

wgf_net_priv_wt_t *wgf_net_priv_wt_open(const char *url, const uint8_t *hash)
{
    (void)url;
    (void)hash;
    return (wgf_net_priv_wt_t *)calloc(1, sizeof(wgf_net_priv_wt_t));
}

bool wgf_net_priv_wt_send_datagram(wgf_net_priv_wt_t *wt, const unsigned char *data, size_t size)
{
    (void)wt;
    (void)data;
    (void)size;
    return false;
}

bool wgf_net_priv_wt_send_message(wgf_net_priv_wt_t *wt, const unsigned char *data, size_t size)
{
    (void)wt;
    (void)data;
    (void)size;
    return false;
}

wgf_net_priv_wt_event_t wgf_net_priv_wt_poll(wgf_net_priv_wt_t *wt)
{
    static const char why[] = "WebTransport isn't made on this system";
    wgf_net_priv_wt_event_t event = {WGF_NET_PRIV_WT_EVENT_NONE, NULL, 0, 0, 0};
    if (wt->polled) return event;
    wt->polled = true;
    event.kind = WGF_NET_PRIV_WT_EVENT_CLOSED;
    event.code = WGF_NET_PRIV_WT_LOST;
    event.data = (unsigned char *)malloc(sizeof(why));
    if (event.data != NULL) memcpy(event.data, why, sizeof(why));
    return event;
}

double wgf_net_priv_wt_stat(wgf_net_priv_wt_t *wt, int stat)
{
    (void)wt;
    (void)stat;
    return WGF_NET_STAT_NONE;
}

void wgf_net_priv_wt_release(wgf_net_priv_wt_t *wt)
{
    free(wt);
}

void wgf_net_priv_wt_tick(bool all)
{
    (void)all;
}
