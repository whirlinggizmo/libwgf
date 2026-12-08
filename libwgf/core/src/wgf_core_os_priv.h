#ifndef WGF_CORE_OS_PRIV_H
#define WGF_CORE_OS_PRIV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

/* The few OS calls that differ between POSIX (native and the web) and
 * Windows, so the code above them doesn't have a platform #if.
 * wgf_core_os_posix.c and wgf_core_os_windows.c implement them. */

/* Open a file to read, as fopen(path, "rb") does; on Android a path under "/apk" is a file in
 * the APK (wgf_core_os_android.c). NULL when it isn't there. */
FILE *wgf_core_priv_os_open_read(const char *path);

/* Android: an application its activity started (an APK) reads its files from the APK, under
 * this root, and has its own directories. The start (platform's sokol_main) records the
 * activity's asset manager (an AAssetManager), internal data path, and arguments (its
 * intent's "args": "--name=value ...") before the application's main runs: what the process
 * was started with, as a program is with its arguments. A program without an activity (a test
 * over adb) is a POSIX program. */
#define WGF_CORE_PRIV_OS_APK "/apk"
#if defined(__ANDROID__)
void wgf_core_priv_os_android_start(void *asset_manager, const char *internal_data_path, const char *arguments);
/* The activity's Java VM (a JavaVM), recorded at the start with the rest, for what is only
 * reached through Java (asset's HTTP client); NULL without an activity. */
void wgf_core_priv_os_android_set_vm(void *vm);
void *wgf_core_priv_os_android_vm(void);
/* The arguments the activity was started with, separated by spaces; NULL without an activity. */
const char *wgf_core_priv_os_android_arguments(void);
/* WGF_CORE_PRIV_OS_APK into `out`, when started from an activity. */
bool wgf_core_priv_os_android_apk_root(char *out, size_t out_size);
/* The APK's file at `path` (under "/apk"), or any other file, opened to read. */
FILE *wgf_core_priv_os_android_open(const char *path);
/* Whether `path` under "/apk" is a directory of the APK's with a file in it: 1 or 0, or -1 for
 * a path that isn't the APK's. */
int wgf_core_priv_os_android_is_dir(const char *path);
/* The activity's directory: its files directory (`cache` false), or its cache directory. */
bool wgf_core_priv_os_android_dir(bool cache, char *out, size_t out_size);
#endif

/* Create one directory; false if it couldn't be made (it may already exist). */
bool wgf_core_priv_os_mkdir(const char *path);

/* Move `from` over `to` in one step, replacing what is there. */
bool wgf_core_priv_os_rename_replace(const char *from, const char *to);

/* The working directory, malloc'd (free it), or NULL. */
char *wgf_core_priv_os_getcwd(void);

/* Is `path` a directory? is_dir follows a symbolic link (or, on Windows, a
 * junction); is_real_dir doesn't, so a link to a directory isn't one. */
bool wgf_core_priv_os_is_dir(const char *path);
/* When the file at `path` was last written (nanoseconds, from the platform's epoch), and its
 * size: what identifies a file saved again; false for no such file. */
bool wgf_core_priv_os_file_stamp(const char *path, long long *modified, long long *size);
bool wgf_core_priv_os_is_real_dir(const char *path);

/* Remove the real directory `path` and everything in it. A link inside it is
 * removed itself, never followed, so a file outside `path` isn't touched. False
 * when anything couldn't be removed. */
bool wgf_core_priv_os_remove_tree(const char *path);

/* Names gathered, one a line ("name\n", a directory's "name/\n"), malloc'd as they grow. */
typedef struct wgf_core_priv_names_t {
    char *text;
    size_t length, capacity;
} wgf_core_priv_names_t;

/* `name` (a directory's when `dir`) added to `names`; false out of memory. */
bool wgf_core_priv_names_add(wgf_core_priv_names_t *names, const char *name, size_t length, bool dir);

/* The names in the real directory `path` (not . or ..) added to `names`; false when it can't
 * be read. */
bool wgf_core_priv_os_list(const char *path, wgf_core_priv_names_t *names);

/* Remove the directory `path` if it is empty; false otherwise. */
bool wgf_core_priv_os_rmdir(const char *path);

/* The user's cache directory, into `out`: $XDG_CACHE_HOME or ~/.cache on Linux,
 * ~/Library/Caches on macOS, %LOCALAPPDATA% on Windows. False where there isn't one (the
 * web, or no home). */
bool wgf_core_priv_os_user_cache_dir(char *out, size_t out_size);
/* The user's own data directory, where an application stores what must last (saves,
 * settings): $XDG_DATA_HOME or ~/.local/share on Linux, ~/Library/Application Support
 * on macOS, %APPDATA% on Windows; false where there isn't one (the web). */
bool wgf_core_priv_os_user_data_dir(char *out, size_t out_size);

/* The running application's executable's name, without its directory or extension
 * ("game" for /opt/game/bin/game, C:\game\game.exe); false when it can't be determined. */
bool wgf_core_priv_os_executable_name(char *out, size_t out_size);

/* The directory the running application's executable is in ("/opt/game/bin" for
 * /opt/game/bin/game; "C:/game" for C:\game\game.exe, with "/"), no trailing slash:
 * where an application's files are, wherever it was started from. False when it can't be
 * determined (the web). */
bool wgf_core_priv_os_executable_dir(char *out, size_t out_size);

/* Change the working directory; false when it can't be. For tests of what doesn't
 * depend on it. */
bool wgf_core_priv_os_chdir(const char *path);

/* Have the console show UTF-8 written to stdout and stderr. Windows' console
 * reads them in the old code page otherwise; elsewhere it already does. */
void wgf_core_priv_os_console_utf8(void);

/* Sleep about `seconds` (0 or less: yield the rest of the time slice). OS sleeps
 * overshoot by up to a millisecond or two. */
void wgf_core_priv_os_sleep(double seconds);

#endif
