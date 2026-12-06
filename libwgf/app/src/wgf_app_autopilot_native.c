#include "wgf_app_autopilot_source_priv.h"

#include <stdio.h>
#include <stdlib.h>

#include "wgf_core_fs_priv.h"
#include "wgf_log.h"

/* An autopilot, natively: the file named by LIBWGF_AUTOPILOT, read at the runtime's start. It is
 * a tool's way in, not the application's, so it is read before the first frame rather than as a
 * task. On Android, LIBWGF_AUTOPILOT is set from the intent's "autopilot" extra
 * (wgf_platform_system_android.c), and a relative path is read through core's file layer, so a
 * file in the APK (or the application's own copy of it) is found. An absolute path is opened as
 * it is, on every system. */

#define AUTOPILOT_MAX_BYTES (1 << 20)

char *wgf_app_priv_autopilot_read_source(bool *named)
{
    const char *path = getenv("LIBWGF_AUTOPILOT");
    FILE *f;
    char *text;
    size_t n;
    *named = path != NULL && path[0] != '\0';
    if (!*named) return NULL;
#if defined(__ANDROID__)
    if (path[0] != '/') {
        unsigned char *data = NULL;
        int size = 0;
        if (!wgf_core_priv_fs_read(path, &data, &size)) {
            wgf_log_error("wgf_autopilot: LIBWGF_AUTOPILOT names %s, which can't be read", path);
            return NULL;
        }
        if (size > AUTOPILOT_MAX_BYTES) {
            wgf_log_error("wgf_autopilot: %s is larger than 1 MB", path);
            wgf_core_priv_fs_read_free(data);
            return NULL;
        }
        wgf_log_info("wgf_autopilot: running %s", path);
        return (char *)data; /* NUL-terminated, and freed with free() */
    }
#endif
    f = fopen(path, "rb");
    if (f == NULL) {
        wgf_log_error("wgf_autopilot: LIBWGF_AUTOPILOT names %s, which can't be opened", path);
        return NULL;
    }
    text = (char *)malloc(AUTOPILOT_MAX_BYTES + 1);
    n = text != NULL ? fread(text, 1, AUTOPILOT_MAX_BYTES + 1, f) : 0;
    fclose(f);
    if (text == NULL || n > AUTOPILOT_MAX_BYTES) {
        wgf_log_error("wgf_autopilot: %s is larger than 1 MB, or out of memory", path);
        free(text);
        return NULL;
    }
    text[n] = '\0';
    wgf_log_info("wgf_autopilot: running %s", path);
    return text;
}
