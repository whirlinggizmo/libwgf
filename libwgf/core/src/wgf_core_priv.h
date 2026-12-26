#ifndef WGF_CORE_PRIV_H
#define WGF_CORE_PRIV_H

#include <stdbool.h>
#include <stddef.h>

/* core's start, stop, and update, run by app's runtime: start before anything
 * else, update once a frame, stop last. */

/* Start core: the clock, and file storage with its platform's default root.
 * Logging and the version work without it. Again while running: nothing. */
void wgf_core_priv_init(void);

/* Stop core. When it isn't running: nothing; init starts it again. */
void wgf_core_priv_shutdown(void);

/* Advance core's asynchronous work: tasks change status only here. When core
 * isn't running: nothing. */
void wgf_core_priv_update(void);

/* The application's identity (wgf_identity.h; libwgf/core/src/wgf_core_identity.c). `name` made one safe
 * path component into `out`, as the header states; false for a name refused (NULL, too
 * long, nothing left). And the directory the identity names under the user's cache,
 * <user cache>/<company>/<app> (Windows: .../cache under it), with "/"; false where
 * there isn't a user cache directory (the web). */
bool wgf_core_priv_app_clean_name(const char *name, char *out, size_t out_size);
bool wgf_core_priv_app_cache_dir(char *out, size_t out_size);
/* The application's own data directory: <user data>/<company>/<product>, with "/"; false
 * where there isn't a user data directory (the web). */
bool wgf_core_priv_app_data_dir(char *out, size_t out_size);

/* The log's history lock: made before the load workers start, gone after they stop. */
void wgf_core_priv_log_init(void);
void wgf_core_priv_log_deinit(void);
/* Called with the text of each error (or worse) as it is logged, from whichever thread logs it, one at a time,
 * until it is set to NULL. It doesn't log anything itself. An autopilot run counts them. */
void wgf_core_priv_log_set_error_hook(void (*hook)(const char *text));

#endif
