#include "wgf_core_os_priv.h"

#include <direct.h>  /* _mkdir: Windows' mkdir doesn't accept a mode; _getcwd, _rmdir */
#include <io.h>      /* _findfirst and friends, to walk a directory */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <windows.h> /* MoveFileExA: rename there won't replace a file */
#include "wgf_core_format_priv.h"

FILE *wgf_core_priv_os_open_read(const char *path)
{
    return fopen(path, "rb");
}

bool wgf_core_priv_os_mkdir(const char *path)
{
    return _mkdir(path) == 0;
}

bool wgf_core_priv_os_rename_replace(const char *from, const char *to)
{
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

char *wgf_core_priv_os_getcwd(void)
{
    return _getcwd(NULL, 0); /* same NULL, 0 -> malloc contract as POSIX */
}

void wgf_core_priv_os_console_utf8(void)
{
    SetConsoleOutputCP(CP_UTF8);
}

void wgf_core_priv_os_sleep(double seconds)
{
    Sleep(seconds > 0.0 ? (DWORD)(seconds * 1000.0) : 0);
}

bool wgf_core_priv_os_is_dir(const char *path)
{
    struct _stat st;
    return _stat(path, &st) == 0 && (st.st_mode & _S_IFDIR) != 0;
}

bool wgf_core_priv_os_file_stamp(const char *path, long long *modified, long long *size)
{
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &data) ||
        (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return false;
    }
    /* 100-nanosecond intervals */
    *modified = (long long)((((unsigned long long)data.ftLastWriteTime.dwHighDateTime << 32) |
                             data.ftLastWriteTime.dwLowDateTime) * 100ULL);
    *size = (long long)(((unsigned long long)data.nFileSizeHigh << 32) | data.nFileSizeLow);
    return true;
}

bool wgf_core_priv_os_is_real_dir(const char *path)
{
    const DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
           (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0; /* a symbolic link or junction isn't one */
}

bool wgf_core_priv_os_list(const char *path, wgf_core_priv_names_t *names)
{
    char pattern[1100];
    struct _finddata_t entry;
    intptr_t find;
    bool ok = true;
    if ((size_t)wgf_core_priv_format(pattern, sizeof(pattern), "%s/*", path) >= sizeof(pattern)) return false;
    find = _findfirst(pattern, &entry);
    if (find == -1) return false;
    do {
        if (strcmp(entry.name, ".") == 0 || strcmp(entry.name, "..") == 0) continue;
        ok = wgf_core_priv_names_add(names, entry.name, strlen(entry.name), (entry.attrib & _A_SUBDIR) != 0) && ok;
    } while (_findnext(find, &entry) == 0);
    _findclose(find);
    return ok;
}

bool wgf_core_priv_os_remove_tree(const char *path)
{
    char pattern[1100];
    struct _finddata_t entry;
    intptr_t find;
    bool ok = true;
    if ((size_t)wgf_core_priv_format(pattern, sizeof(pattern), "%s/*", path) >= sizeof(pattern)) return false;
    find = _findfirst(pattern, &entry);
    if (find == -1) return false;
    do {
        char child[1100];
        if (strcmp(entry.name, ".") == 0 || strcmp(entry.name, "..") == 0) continue;
        if ((size_t)wgf_core_priv_format(child, sizeof(child), "%s/%s", path, entry.name) >= sizeof(child)) {
            ok = false;
            continue;
        }
        if (wgf_core_priv_os_is_real_dir(child)) {
            ok = wgf_core_priv_os_remove_tree(child) && ok;
        } else if ((entry.attrib & _A_SUBDIR) != 0) {
            ok = (_rmdir(child) == 0) && ok; /* a link to a directory: remove the link, not its target */
        } else {
            ok = (remove(child) == 0) && ok;
        }
    } while (_findnext(find, &entry) == 0);
    _findclose(find);
    return (_rmdir(path) == 0) && ok;
}

bool wgf_core_priv_os_rmdir(const char *path)
{
    return _rmdir(path) == 0;
}

bool wgf_core_priv_os_user_cache_dir(char *out, size_t out_size)
{
    char local[MAX_PATH];
    const DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", local, (DWORD)sizeof(local));
    return n > 0 && n < sizeof(local) && wgf_core_priv_format(out, out_size, "%s", local) < (int)out_size;
}

bool wgf_core_priv_os_user_data_dir(char *out, size_t out_size)
{
    char roaming[MAX_PATH];
    const DWORD n = GetEnvironmentVariableA("APPDATA", roaming, (DWORD)sizeof(roaming));
    return n > 0 && n < sizeof(roaming) && wgf_core_priv_format(out, out_size, "%s", roaming) < (int)out_size;
}

bool wgf_core_priv_os_executable_dir(char *out, size_t out_size)
{
    char path[MAX_PATH];
    const DWORD n = GetModuleFileNameA(NULL, path, (DWORD)sizeof(path));
    char *slash;
    if (n == 0 || n >= sizeof(path)) return false;
    for (char *c = path; *c != '\0'; c++) {
        if (*c == '\\') *c = '/'; /* Windows accepts either, and fs joins at "/" */
    }
    slash = strrchr(path, '/');
    if (slash == NULL) return false;
    return wgf_core_priv_format(out, out_size, "%.*s", (int)(slash - path), path) < (int)out_size;
}

bool wgf_core_priv_os_chdir(const char *path)
{
    return _chdir(path) == 0;
}

bool wgf_core_priv_os_executable_name(char *out, size_t out_size)
{
    char path[MAX_PATH];
    const char *name, *dot;
    const DWORD n = GetModuleFileNameA(NULL, path, (DWORD)sizeof(path));
    if (n == 0 || n >= sizeof(path)) return false;
    name = strrchr(path, '\\');
    name = name != NULL ? name + 1 : path;
    dot = strrchr(name, '.');
    if (name[0] == '\0') return false;
    return wgf_core_priv_format(out, out_size, "%.*s",
                                dot != NULL && dot != name ? (int)(dot - name) : (int)strlen(name), name) <
           (int)out_size;
}

