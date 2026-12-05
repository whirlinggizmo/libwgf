#include "wgf_platform_priv.h"

#include "sokol_app.h"

/* sokol_app started where the application owns its entry (the desktop and the web):
 * sapp_run, which on the desktop returns when the application has quit, and on the web at
 * once, the browser running its frames. Android's is wgf_platform_system_android.c. */
void wgf_platform_priv_sokol_start(const sapp_desc *app)
{
    sapp_run(app);
}
