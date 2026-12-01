#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L /* setenv */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_core_os_priv.h"
#include "wgf_core_priv.h"
#include "wgf_fs.h"
#include "wgf_identity.h"

/* The application's own files, "user:" paths: written and read back under the user's data
 * directory by the application's identity natively (pointed here at a folder in the
 * working dir), and in the browser's store on the web. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static wgf_fs_task_status_t settle(wgf_fs_task_t task)
{
    int i;
    for (i = 0; i < 100 && wgf_fs_task_get_status(task) == WGF_FS_TASK_STATUS_PENDING; i++) wgf_core_priv_update();
    return wgf_fs_task_get_status(task);
}

/* A file the application shipped with, made under the root as an installer would. */
static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (f == NULL) return;
    fputs(text, f);
    fclose(f);
}

static bool got(const char *path, const char *text)
{
    char buffer[64] = "";
    FILE *f = fopen(path, "rb");
    size_t n;
    if (f == NULL) return false;
    n = fread(buffer, 1, sizeof(buffer) - 1, f);
    fclose(f);
    buffer[n] = '\0';
    return strcmp(buffer, text) == 0;
}

int main(void)
{
    wgf_fs_task_t t;
#if !WGF_TEST_BROWSER_FS
    char data[1024], expected[1200];
    char *cwd = wgf_core_priv_os_getcwd();
    snprintf(data, sizeof(data), "%s/fs_user_test_data", cwd != NULL ? cwd : ".");
    free(cwd);
#if defined(_WIN32)
    _putenv_s("APPDATA", data);
#else
    setenv("XDG_DATA_HOME", data, 1);
#endif
#endif
    expect(wgf_identity_set_company("WgfTest") && wgf_identity_set_product("fs_user_test"), "the identity");
    wgf_core_priv_init();
    expect(wgf_fs_set_root("fs_user_test_root"), "set_root");

    expect(wgf_fs_write_text("user:../escape.txt", "no") == 0, "a user: path above its root is refused");
    expect(wgf_fs_write_text("user:", "no") == 0, "a user: path not naming anything is refused");

    t = wgf_fs_write_text("user:saves/high.txt", "12345");
    expect(t != 0 && strcmp(wgf_fs_task_get_path(t), "user:saves/high.txt") == 0, "a user: write, its path retained");
    expect(settle(t) == WGF_FS_TASK_STATUS_DONE, "the write is DONE");
    wgf_fs_task_destroy(t);

    t = wgf_fs_read("user:saves/high.txt");
    expect(settle(t) == WGF_FS_TASK_STATUS_DONE && strcmp(wgf_fs_task_get_text(t), "12345") == 0,
           "the file reads back");
    wgf_fs_task_destroy(t);

    t = wgf_fs_read("saves/high.txt");
    expect(settle(t) == WGF_FS_TASK_STATUS_DONE && strcmp(wgf_fs_task_get_text(t), "12345") == 0,
           "a plain path reads the application's own copy");
    wgf_fs_task_destroy(t);

    /* a shipped file, under the root, and the application's own by the same path */
    wgf_core_priv_os_mkdir("fs_user_test_root");
    wgf_core_priv_os_mkdir("fs_user_test_root/levels");
    put("fs_user_test_root/config.txt", "shipped");
    put("fs_user_test_root/levels/a.txt", "a");
    t = wgf_fs_read("config.txt");
    expect(settle(t) == WGF_FS_TASK_STATUS_DONE && strcmp(wgf_fs_task_get_text(t), "shipped") == 0,
           "no copy of its own: the shipped file");
    wgf_fs_task_destroy(t);
    t = wgf_fs_write_text("config.txt", "mine");
    expect(t != 0 && strcmp(wgf_fs_task_get_path(t), "user:config.txt") == 0, "a plain write is the application's own");
    expect(settle(t) == WGF_FS_TASK_STATUS_DONE, "written");
    wgf_fs_task_destroy(t);
    expect(got("fs_user_test_root/config.txt", "shipped"), "the shipped file not changed");
    t = wgf_fs_read("config.txt");
    expect(settle(t) == WGF_FS_TASK_STATUS_DONE && strcmp(wgf_fs_task_get_text(t), "mine") == 0,
           "read back: its own copy, before the shipped file");
    wgf_fs_task_destroy(t);
    t = wgf_fs_write_text("levels/b.txt", "b");
    expect(settle(t) == WGF_FS_TASK_STATUS_DONE, "its own file beside shipped ones");
    wgf_fs_task_destroy(t);
    t = wgf_fs_list("levels");
    expect(settle(t) == WGF_FS_TASK_STATUS_DONE && strcmp(wgf_fs_task_get_text(t), "a.txt\nb.txt\n") == 0,
           "a list: the shipped names and its own");
    wgf_fs_task_destroy(t);
    t = wgf_fs_remove("config.txt");
    expect(settle(t) == WGF_FS_TASK_STATUS_DONE, "a plain removal: its own copy");
    wgf_fs_task_destroy(t);
    expect(got("fs_user_test_root/config.txt", "shipped"), "the shipped file preserved");
    t = wgf_fs_read("config.txt");
    expect(settle(t) == WGF_FS_TASK_STATUS_DONE && strcmp(wgf_fs_task_get_text(t), "shipped") == 0,
           "and read: the shipped file again");
    wgf_fs_task_destroy(t);
    expect(settle(wgf_fs_remove("levels/a.txt")) == WGF_FS_TASK_STATUS_NOT_FOUND, "a shipped file isn't removed");
    expect(got("fs_user_test_root/levels/a.txt", "a"), "still there");
    expect(settle(wgf_fs_remove("levels/b.txt")) == WGF_FS_TASK_STATUS_DONE, "its own removed");

#if !WGF_TEST_BROWSER_FS
    {
        FILE *f;
        snprintf(expected, sizeof(expected), "%s/WgfTest/fs_user_test/saves/high.txt", data);
        f = fopen(expected, "rb");
        expect(f != NULL, "natively, under <data>/<company>/<product>");
        if (f != NULL) fclose(f);
    }
#endif
    t = wgf_fs_remove("user:saves/high.txt");
    expect(settle(t) == WGF_FS_TASK_STATUS_DONE, "removed");
    wgf_fs_task_destroy(t);

    wgf_core_priv_shutdown();
    return failures == 0 ? 0 : 1;
}
