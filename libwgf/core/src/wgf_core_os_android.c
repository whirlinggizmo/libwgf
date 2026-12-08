#define _GNU_SOURCE /* funopen */

#include "wgf_core_os_priv.h"

#include <android/asset_manager.h>
#include <stdio.h>
#include <string.h>
#include "wgf_core_format_priv.h"

/* What differs on Android, beside wgf_core_os_posix.c. An application started by its activity
 * (an APK) has its files in the APK, read through Android's asset manager, and its own
 * directories, which the activity names: the start records them
 * (wgf_core_priv_os_android_start). The files are under a root that isn't a directory, "/apk",
 * so the rest of core joins and reads its paths as it does a directory's. A program run without
 * an activity (a test over adb) has neither, and is a POSIX program. */

static AAssetManager *apk;
static char files_dir[512];
static char arguments[2048];
static void *java_vm;

void wgf_core_priv_os_android_set_vm(void *vm)
{
    java_vm = vm;
}

void *wgf_core_priv_os_android_vm(void)
{
    return java_vm;
}

void wgf_core_priv_os_android_start(void *asset_manager, const char *internal_data_path, const char *args)
{
    apk = (AAssetManager *)asset_manager;
    wgf_core_priv_format(files_dir, sizeof(files_dir), "%s", internal_data_path != NULL ? internal_data_path : "");
    wgf_core_priv_format(arguments, sizeof(arguments), "%s", args != NULL ? args : "");
}

const char *wgf_core_priv_os_android_arguments(void)
{
    return apk != NULL ? arguments : NULL;
}

bool wgf_core_priv_os_android_apk_root(char *out, size_t out_size)
{
    return apk != NULL && wgf_core_priv_format(out, out_size, "%s", WGF_CORE_PRIV_OS_APK) < (int)out_size;
}

/* `path` under "/apk", into the asset manager's name for it: "." and empty parts dropped, ".."
 * taking the part before it, and never above the APK's assets (as a URL's path doesn't go above
 * its host). False for a path not under "/apk", or too long. */
static bool apk_name(const char *path, char *out, size_t out_size)
{
    const size_t root = sizeof(WGF_CORE_PRIV_OS_APK) - 1;
    size_t n = 0;
    const char *part;
    if (apk == NULL || strncmp(path, WGF_CORE_PRIV_OS_APK, root) != 0 || (path[root] != '/' && path[root] != '\0')) {
        return false;
    }
    part = path + root;
    out[0] = '\0';
    while (*part != '\0') {
        const char *end;
        size_t length;
        while (*part == '/') part++;
        end = strchr(part, '/');
        length = end != NULL ? (size_t)(end - part) : strlen(part);
        if (length == 0 || (length == 1 && part[0] == '.')) {
            /* nothing */
        } else if (length == 2 && part[0] == '.' && part[1] == '.') {
            while (n > 0 && out[n - 1] != '/') n--;
            if (n > 0) n--; /* its slash */
        } else {
            if (n + (n > 0) + length + 1 > out_size) return false;
            if (n > 0) out[n++] = '/';
            memcpy(out + n, part, length);
            n += length;
        }
        out[n] = '\0';
        part += length;
    }
    return true;
}

static int asset_read(void *cookie, char *buffer, int size)
{
    return AAsset_read((AAsset *)cookie, buffer, (size_t)size);
}

static fpos_t asset_seek(void *cookie, fpos_t offset, int whence)
{
    return (fpos_t)AAsset_seek64((AAsset *)cookie, (off64_t)offset, whence);
}

static int asset_close(void *cookie)
{
    AAsset_close((AAsset *)cookie);
    return 0;
}

FILE *wgf_core_priv_os_android_open(const char *path)
{
    char name[1100];
    AAsset *asset;
    FILE *file;
    if (!apk_name(path, name, sizeof(name))) return fopen(path, "rb");
    asset = name[0] != '\0' ? AAssetManager_open(apk, name, AASSET_MODE_RANDOM) : NULL;
    if (asset == NULL) return NULL;
    file = funopen(asset, asset_read, NULL, asset_seek, asset_close);
    if (file == NULL) AAsset_close(asset);
    return file;
}

int wgf_core_priv_os_android_is_dir(const char *path)
{
    char name[1100];
    AAssetDir *dir;
    bool any;
    if (!apk_name(path, name, sizeof(name))) return -1;
    if (name[0] == '\0') return 1; /* the APK's assets themselves */
    /* the asset manager lists a directory's files, not its directories: one with a file in it */
    dir = AAssetManager_openDir(apk, name);
    any = dir != NULL && AAssetDir_getNextFileName(dir) != NULL;
    if (dir != NULL) AAssetDir_close(dir);
    return any ? 1 : 0;
}

bool wgf_core_priv_os_android_dir(bool cache, char *out, size_t out_size)
{
    const char *slash;
    if (files_dir[0] == '\0') return false;
    if (!cache) return wgf_core_priv_format(out, out_size, "%s", files_dir) < (int)out_size;
    /* the application's cache directory, beside its files directory: <data>/<package>/cache */
    slash = strrchr(files_dir, '/');
    return slash != NULL && wgf_core_priv_format(out, out_size, "%.*s/cache", (int)(slash - files_dir), files_dir) <
                                (int)out_size;
}
