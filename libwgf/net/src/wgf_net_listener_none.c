/* A network listener's backends where there isn't a listener (wgf_net_listener_priv.h): the web,
 * whose page can't listen, and Android. */

#include "wgf_core_format_priv.h"
#include "wgf_net_listener_priv.h"

wgf_net_priv_listen_t *wgf_net_priv_listen_websocket(int port, const char *certificate_path, const char *key_path,
                                                     int *port_out, char *why, size_t why_size)
{
    (void)port;
    (void)certificate_path;
    (void)key_path;
    (void)port_out;
    wgf_core_priv_format(why, why_size, "this system doesn't have a network listener (Linux and Windows do)");
    return NULL;
}

wgf_net_priv_listen_t *wgf_net_priv_listen_webtransport(int port, const char *certificate_path, const char *key_path,
                                                        int *port_out, char *why, size_t why_size)
{
    return wgf_net_priv_listen_websocket(port, certificate_path, key_path, port_out, why, why_size);
}
