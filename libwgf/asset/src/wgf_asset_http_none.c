#include "wgf_asset_priv.h"

#include "wgf_core_format_priv.h"

/* A system libwgf's downloader doesn't have a client for yet (macOS's is on the ROADMAP),
 * or can't have (a wasm program under node): each request fails, logged with why. An
 * application there downloads the requests itself (wgf_asset_set_fetch_by_application). */

void wgf_asset_priv_http_install(void)
{
}

bool wgf_asset_priv_http_get(const char *url, const char *dest, int timeout_ms, char *why, size_t why_size)
{
    (void)url;
    (void)dest;
    (void)timeout_ms;
    wgf_core_priv_format(why, why_size, "libwgf doesn't download on this system yet");
    return false;
}

bool wgf_asset_priv_http_head(const char *url, int timeout_ms, char *why, size_t why_size)
{
    (void)url;
    (void)timeout_ms;
    wgf_core_priv_format(why, why_size, "libwgf doesn't download on this system yet");
    return false;
}
