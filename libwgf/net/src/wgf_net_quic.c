/* MsQuic, loaded as it is first required: WebTransport's QUIC (deps/libwtf), natively.
 *
 * MsQuic isn't linked. libwtf calls MsQuicOpenVersion and MsQuicClose, MsQuic's only exports,
 * and they are defined here: the first open loads the library (libmsquic.so.2 or libmsquic.so on
 * Linux and Android, msquic.dll on Windows), from beside the library this is in first (the network
 * library, libwgf-net, loaded by another language's FFI; for a program linking libwgf.a, the
 * executable), then beside the executable, where an application ships it (cmake/wgf_ship.cmake),
 * else the system's search path, and forwards to it. Its function table is everything else. Without the library an
 * open fails, and a WebTransport is CLOSED with the reason. Opens and closes come from the main
 * thread (a WebTransport's create and destroy). */

#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE /* dladdr */
#endif

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "msquic.h"
#include "wgf_core_format_priv.h"
#include "wgf_core_os_priv.h"
#include "wgf_net_quic_priv.h"

#if defined(_WIN32)
#include <windows.h>
#define QUIC_LIBRARY_COUNT 1
static const char *const library_names[QUIC_LIBRARY_COUNT] = {"msquic.dll"};
#else
#include <dlfcn.h>
#define QUIC_LIBRARY_COUNT 2
static const char *const library_names[QUIC_LIBRARY_COUNT] = {"libmsquic.so.2", "libmsquic.so"};
#endif

static struct {
    bool tried;
    MsQuicOpenVersionFn open;
    MsQuicCloseFn close;
    char why[160];
} quic;

static void *load_named(const char *name)
{
#if defined(_WIN32)
    return (void *)LoadLibraryA(name);
#else
    return dlopen(name, RTLD_NOW | RTLD_LOCAL);
#endif
}

static void *symbol(void *library, const char *name)
{
    void *found;
#if defined(_WIN32)
    *(FARPROC *)&found = GetProcAddress((HMODULE)library, name);
#else
    found = dlsym(library, name);
#endif
    return found;
}

/* The folder of the module this is compiled into, the executable or a shared library, into `dir`. */
static bool module_dir(char *dir, size_t size)
{
    char *slash;
#if defined(_WIN32)
    HMODULE module;
    DWORD length;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCSTR)(const void *)&quic, &module)) {
        return false;
    }
    length = GetModuleFileNameA(module, dir, (DWORD)size);
    if (length == 0 || length >= size) return false;
    slash = strrchr(dir, '\\');
#else
    Dl_info info;
    if (dladdr((const void *)&quic, &info) == 0 || info.dli_fname == NULL || strlen(info.dli_fname) >= size) {
        return false;
    }
    memcpy(dir, info.dli_fname, strlen(info.dli_fname) + 1);
    slash = strrchr(dir, '/');
#endif
    if (slash == NULL) return false;
    *slash = '\0';
    return true;
}

/* MsQuic beside a folder, if it is there. */
static void *load_beside(const char *dir)
{
    char path[1200];
    void *library = NULL;
    int i;
    for (i = 0; i < QUIC_LIBRARY_COUNT && library == NULL; i++) {
        wgf_core_priv_format(path, sizeof(path), "%s/%s", dir, library_names[i]);
        library = load_named(path);
    }
    return library;
}

static void load(void)
{
    char dir[1024];
    void *library = NULL;
    int i;
    quic.tried = true;
    /* shipped beside it, the one it was tested with */
    if (module_dir(dir, sizeof(dir))) library = load_beside(dir);
    if (library == NULL && wgf_core_priv_os_executable_dir(dir, sizeof(dir))) library = load_beside(dir);
    for (i = 0; i < QUIC_LIBRARY_COUNT && library == NULL; i++) library = load_named(library_names[i]);
    if (library == NULL) {
#if defined(_WIN32)
        wgf_core_priv_format(quic.why, sizeof(quic.why), "MsQuic isn't installed (%s), which WebTransport is made with",
                             library_names[0]);
#else
        wgf_core_priv_format(quic.why, sizeof(quic.why),
                             "MsQuic isn't installed (%s or %s), which WebTransport is made with", library_names[0],
                             library_names[1]);
#endif
        return;
    }
    *(void **)&quic.open = symbol(library, "MsQuicOpenVersion");
    *(void **)&quic.close = symbol(library, "MsQuicClose");
    if (quic.open == NULL || quic.close == NULL) {
        quic.open = NULL;
        wgf_core_priv_format(quic.why, sizeof(quic.why), "%s isn't MsQuic: it lacks MsQuicOpenVersion",
                             library_names[0]);
    }
}

const char *wgf_net_priv_quic_why(void)
{
    if (!quic.tried) load();
    return quic.open != NULL ? "" : quic.why;
}

QUIC_STATUS QUIC_API MsQuicOpenVersion(uint32_t Version, const void **QuicApi)
{
    if (!quic.tried) load();
    if (QuicApi == NULL) return QUIC_STATUS_INVALID_PARAMETER;
    *QuicApi = NULL;
    return quic.open != NULL ? quic.open(Version, QuicApi) : QUIC_STATUS_NOT_FOUND;
}

void QUIC_API MsQuicClose(const void *QuicApi)
{
    if (quic.close != NULL && QuicApi != NULL) quic.close(QuicApi);
}
