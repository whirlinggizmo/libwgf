#include "wgf_net_http_priv.h"

#include "wgf_core_format_priv.h"

/* A system libwgf doesn't have an HTTP client for yet (macOS's is on the ROADMAP): each request
 * fails, with why. An application there downloads its files itself
 * (wgf_asset_set_fetch_by_application). */

void wgf_net_priv_http_install(void)
{
}

bool wgf_net_priv_http_perform(wgf_net_priv_http_t *http)
{
    wgf_core_priv_format(http->why, sizeof(http->why), "libwgf doesn't make requests on this system yet");
    return false;
}
