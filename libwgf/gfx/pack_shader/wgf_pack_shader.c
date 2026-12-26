/*
 * wgf-pack-shader: pack a custom material shader into a .wgfshader file (wgf_shader.h).
 *
 *     wgf-pack-shader name.glsl [-o name.wgfshader]
 *
 * Your file has a fragment shader `@fs fs` and may have a vertex hook `@block vertex`;
 * wgf.glsl (shaders/wgf.glsl in libwgf's staged tree, libwgf/gfx/shaders/ in a checkout) states
 * what libwgf provides them. This places wgf.glsl in front of your file, adds libwgf's model vertex
 * shader, compiles the result for every backend libwgf runs on (GL 4.1 and WebGL2) with
 * sokol-shdc, and writes one .wgfshader file: each backend's sources, what sokol needs to know
 * about them, and the parameters by name. Load it with wgf_shader_create(path). Only required to
 * create the file, never at run time.
 *
 * It runs from libwgf's staged tree, $WGF_HOME/bin/<os>-<cpu>/, where staging builds it, and
 * finds what it requires there: sokol-shdc beside it, and wgf.glsl in $WGF_HOME/shaders/.
 * The parameters are read from the compiled SPIR-V, not from the source.
 *
 * Its textures are texture2D, set with wgf_material_set_texture, or textureCube, a cubemap set
 * with wgf_material_set_cubemap.
 *
 * A fragment shader that includes wgf_screen instead of wgf_surface is a screen effect
 * (wgf_render_add_effect): it receives one program, drawn over the finished frame.
 *
 * libwgt's tools/pack_shader.py (wgrender's), in C so an application on libwgf in any language packs
 * its shaders with no Python: a surface shader's static and skinned model programs, where
 * libwgt has two sprite ones too (libwgf draws a sprite with a custom material as a model's
 * quad, by these).
 */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#endif

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
extern char **environ;
#endif

#ifndef WGF_PACK_SHADER_VERSION
#define WGF_PACK_SHADER_VERSION "unknown"
#endif

#define TOOL "wgf-pack-shader"
#define FORMAT_VERSION 4 /* 2: a surface's skinned program beside its static one; 3: a skinned
                            vertex's joints packed (wgf.glsl);
                             4: its lights' shadows, eight slots of wgf_frame */
#define FS_PARAMS_BINDING 2
#define VS_PARAMS_BINDING 3
#define DECALS_BINDING 4 /* libwgf's: wgf_decal_frame */
#define MAX_TEXTURES 8
#define MAX_PARAMS 32 /* libwgf/gfx/src/material/wgf_gfx_shader_priv.h */
#define NAME_MAX_LEN 32

static const char *const USAGE =
    "usage: " TOOL " name.glsl [-o name.wgfshader]\n"
    "\n"
    "Pack a custom material shader into a .wgfshader file (wgf_shader.h): wgf.glsl placed in front\n"
    "of it, libwgf's model vertex shader added, compiled for GL 4.1 and WebGL2 by sokol-shdc,\n"
    "and written as one file to load with wgf_shader_create(path).\n"
    "\n"
    "  -o FILE     where to write it (default: name.wgfshader beside it)\n"
    "  --version   print the version and stop\n"
    "  --help      print this and stop\n"
    "\n"
    "It runs from libwgf's staged tree ($WGF_HOME/bin/<os>-<cpu>/): sokol-shdc beside it,\n"
    "wgf.glsl in $WGF_HOME/shaders/.\n";

/* ---- failing, and the temporary folders removed first ---- */

static char *temp_dirs[4];
static int temp_dir_count;
static void remove_tree(const char *path);

static void cleanup(void)
{
    for (int i = 0; i < temp_dir_count; i++) {
        remove_tree(temp_dirs[i]);
        free(temp_dirs[i]);
    }
    temp_dir_count = 0;
}

static void fail(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    fprintf(stderr, TOOL ": ");
    vfprintf(stderr, format, args);
    fprintf(stderr, "\n");
    va_end(args);
    cleanup();
    exit(1);
}

static void *grow(void *data, size_t size)
{
    void *grown = realloc(data, size ? size : 1);
    if (!grown) {
        fail("out of memory");
    }
    return grown;
}

static char *copy_text(const char *text, size_t length)
{
    char *copy = grow(NULL, length + 1);
    memcpy(copy, text, length);
    copy[length] = '\0';
    return copy;
}

/* ---- text built up ---- */

typedef struct {
    char *data;
    size_t length, capacity;
} text_t;

static void text_add(text_t *text, const char *bytes, size_t length)
{
    if (text->length + length + 1 > text->capacity) {
        text->capacity = (text->length + length + 1) * 2;
        text->data = grow(text->data, text->capacity);
    }
    memcpy(text->data + text->length, bytes, length);
    text->length += length;
    text->data[text->length] = '\0';
}

static void text_put(text_t *text, const char *string)
{
    text_add(text, string, strlen(string));
}

#if defined(__MINGW32__)
__attribute__((format(__MINGW_PRINTF_FORMAT, 2, 3))) /* MinGW's own printf, which knows %zu */
#elif defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
static void text_printf(text_t *text, const char *format, ...)
{
    char line[512]; /* most lines fit; a longer one is made again at its length */
    va_list args;
    va_start(args, format);
    int length = vsnprintf(line, sizeof line, format, args);
    va_end(args);
    if (length < 0) {
        fail("can't format a line");
    }
    if ((size_t)length < sizeof line) {
        text_add(text, line, (size_t)length);
        return;
    }
    char *longer = grow(NULL, (size_t)length + 1);
    va_start(args, format);
    vsnprintf(longer, (size_t)length + 1, format, args);
    va_end(args);
    text_add(text, longer, (size_t)length);
    free(longer);
}

static bool starts_with(const char *text, const char *prefix)
{
    return strncmp(text, prefix, strlen(prefix)) == 0;
}

static bool ends_with(const char *text, const char *suffix)
{
    size_t length = strlen(text), suffix_length = strlen(suffix);
    return length >= suffix_length && strcmp(text + length - suffix_length, suffix) == 0;
}

static bool all_digits(const char *text, size_t length)
{
    if (length == 0) {
        return false;
    }
    for (size_t i = 0; i < length; i++) {
        if (text[i] < '0' || text[i] > '9') {
            return false;
        }
    }
    return true;
}

/* a line's text without the spaces, tabs, and line ends around it, in place */
static char *strip(char *line)
{
    while (*line == ' ' || *line == '\t' || *line == '\r' || *line == '\n') {
        line++;
    }
    size_t length = strlen(line);
    while (length && (line[length - 1] == ' ' || line[length - 1] == '\t' || line[length - 1] == '\r' ||
                      line[length - 1] == '\n')) {
        line[--length] = '\0';
    }
    return line;
}

/* ---- files ---- */

static char *read_file(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        return NULL;
    }
    text_t text = {0};
    char chunk[65536];
    size_t got;
    while ((got = fread(chunk, 1, sizeof chunk, file)) > 0) {
        text_add(&text, chunk, got);
    }
    fclose(file);
    if (!text.data) {
        text.data = copy_text("", 0);
    }
    if (size) {
        *size = text.length;
    }
    return text.data;
}

/* a text file, its line ends made \n, as Python's universal newlines read it */
static char *read_text(const char *path)
{
    char *text = read_file(path, NULL);
    if (!text) {
        return NULL;
    }
    char *to = text;
    for (const char *from = text; *from; from++) {
        if (*from == '\r') {
            *to++ = '\n';
            if (from[1] == '\n') {
                from++;
            }
        } else {
            *to++ = *from;
        }
    }
    *to = '\0';
    return text;
}

static void write_file(const char *path, const char *data, size_t size)
{
    FILE *file = fopen(path, "wb");
    if (!file || fwrite(data, 1, size, file) != size || fclose(file) != 0) {
        fail("can't write %s", path);
    }
}

static bool is_file(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (file) {
        fclose(file);
    }
    return file != NULL;
}

static char *join(const char *dir, const char *name)
{
    text_t text = {0};
    text_put(&text, dir);
    text_put(&text, "/");
    text_put(&text, name);
    return text.data;
}

static const char *base_name(const char *path)
{
    const char *name = path;
    for (const char *at = path; *at; at++) {
        if (*at == '/' || *at == '\\') {
            name = at + 1;
        }
    }
    return name;
}

/* this tool's folder, with / between its parts */
static char *own_dir(void)
{
    char path[4096];
#if defined(_WIN32)
    DWORD length = GetModuleFileNameA(NULL, path, (DWORD)sizeof path);
    if (length == 0 || length >= sizeof path) {
        fail("can't find where this tool is");
    }
    for (DWORD i = 0; i < length; i++) {
        if (path[i] == '\\') {
            path[i] = '/';
        }
    }
#elif defined(__APPLE__)
    uint32_t size = sizeof path;
    char found[4096];
    if (_NSGetExecutablePath(found, &size) != 0 || !realpath(found, path)) {
        fail("can't find where this tool is");
    }
#else
    ssize_t length = readlink("/proc/self/exe", path, sizeof path - 1);
    if (length <= 0) {
        fail("can't find where this tool is");
    }
    path[length] = '\0';
#endif
    char *slash = strrchr(path, '/');
    if (!slash) {
        fail("can't find where this tool is");
    }
    return copy_text(path, (size_t)(slash - path));
}

/* each name in a folder, sorted as bytes; their count in *count */
static int compare_names(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static char **list_dir(const char *dir, int *count)
{
    char **names = NULL;
    int n = 0;
#if defined(_WIN32)
    char *pattern = join(dir, "*");
    WIN32_FIND_DATAA found;
    HANDLE find = FindFirstFileA(pattern, &found);
    free(pattern);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (strcmp(found.cFileName, ".") && strcmp(found.cFileName, "..")) {
                names = grow(names, sizeof *names * (size_t)(n + 1));
                names[n++] = copy_text(found.cFileName, strlen(found.cFileName));
            }
        } while (FindNextFileA(find, &found));
        FindClose(find);
    }
#else
    DIR *opened = opendir(dir);
    if (opened) {
        struct dirent *entry;
        while ((entry = readdir(opened)) != NULL) {
            if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) {
                names = grow(names, sizeof *names * (size_t)(n + 1));
                names[n++] = copy_text(entry->d_name, strlen(entry->d_name));
            }
        }
        closedir(opened);
    }
#endif
    if (n > 1) {
        qsort(names, (size_t)n, sizeof *names, compare_names);
    }
    *count = n;
    return names;
}

static bool is_dir(const char *path)
{
#if defined(_WIN32)
    DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat info;
    return lstat(path, &info) == 0 && S_ISDIR(info.st_mode);
#endif
}

static void remove_tree(const char *path)
{
    if (is_dir(path)) {
        int count;
        char **names = list_dir(path, &count);
        for (int i = 0; i < count; i++) {
            char *inner = join(path, names[i]);
            remove_tree(inner);
            free(inner);
            free(names[i]);
        }
        free(names);
#if defined(_WIN32)
        RemoveDirectoryA(path);
#else
        rmdir(path);
#endif
    } else {
        remove(path);
    }
}

/* a new empty folder for this run's files, removed as it ends */
static char *make_temp_dir(const char *prefix)
{
    if (temp_dir_count == (int)(sizeof temp_dirs / sizeof temp_dirs[0])) {
        fail("too many temporary folders");
    }
    char *made = NULL;
#if defined(_WIN32)
    char base[MAX_PATH + 1];
    DWORD length = GetTempPathA((DWORD)sizeof base, base);
    if (length == 0 || length > MAX_PATH) {
        fail("no temporary folder");
    }
    for (DWORD i = 0; i < length; i++) {
        if (base[i] == '\\') {
            base[i] = '/';
        }
    }
    if (length && base[length - 1] == '/') {
        base[length - 1] = '\0';
    }
    for (int attempt = 0; attempt < 1000 && !made; attempt++) {
        text_t text = {0};
        text_printf(&text, "%s/%s.%lu.%d", base, prefix, (unsigned long)GetCurrentProcessId(), attempt);
        if (CreateDirectoryA(text.data, NULL)) {
            made = text.data;
        } else {
            free(text.data);
        }
    }
#else
    const char *base = getenv("TMPDIR");
    if (!base || !*base) {
        base = "/tmp";
    }
    text_t text = {0};
    text_printf(&text, "%s/%s.XXXXXX", base, prefix);
    made = mkdtemp(text.data);
    if (!made) {
        free(text.data);
    }
#endif
    if (!made) {
        fail("can't create a temporary folder");
    }
    temp_dirs[temp_dir_count++] = made;
    return made;
}

static void drop_temp_dir(const char *dir)
{
    for (int i = 0; i < temp_dir_count; i++) {
        if (temp_dirs[i] == dir) {
            remove_tree(temp_dirs[i]);
            free(temp_dirs[i]);
            temp_dirs[i] = temp_dirs[--temp_dir_count];
            return;
        }
    }
}

/* ---- running sokol-shdc, its output and errors stored in files ---- */

#if defined(_WIN32)
static void quote_argument(text_t *line, const char *argument)
{
    if (*argument && !strpbrk(argument, " \t\"")) {
        text_put(line, argument);
        return;
    }
    text_put(line, "\"");
    for (const char *at = argument;; at++) {
        size_t slashes = 0;
        while (*at == '\\') {
            slashes++, at++;
        }
        if (!*at) {
            for (size_t i = 0; i < slashes * 2; i++) {
                text_put(line, "\\");
            }
            break;
        }
        for (size_t i = 0; i < (*at == '"' ? slashes * 2 + 1 : slashes); i++) {
            text_put(line, "\\");
        }
        text_add(line, at, 1);
    }
    text_put(line, "\"");
}
#endif

/* the tool's exit code: what it wrote out in out_path, its errors in err_path */
static int run(const char *const *argv, const char *out_path, const char *err_path)
{
#if defined(_WIN32)
    text_t line = {0};
    for (int i = 0; argv[i]; i++) {
        if (i) {
            text_put(&line, " ");
        }
        quote_argument(&line, argv[i]);
    }
    SECURITY_ATTRIBUTES inherit = {sizeof inherit, NULL, TRUE};
    HANDLE out = CreateFileA(out_path, GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, 0, NULL);
    HANDLE err = CreateFileA(err_path, GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, 0, NULL);
    if (out == INVALID_HANDLE_VALUE || err == INVALID_HANDLE_VALUE) {
        fail("can't write sokol-shdc's output in the temporary folder");
    }
    STARTUPINFOA startup = {0};
    startup.cb = sizeof startup;
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = out;
    startup.hStdError = err;
    PROCESS_INFORMATION process = {0};
    BOOL started = CreateProcessA(NULL, line.data, NULL, NULL, TRUE, 0, NULL, NULL, &startup, &process);
    CloseHandle(out);
    CloseHandle(err);
    free(line.data);
    if (!started) {
        fail("can't run %s (error %lu)", argv[0], (unsigned long)GetLastError());
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hProcess);
    CloseHandle(process.hThread);
    return (int)code;
#else
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 1, out_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    posix_spawn_file_actions_addopen(&actions, 2, err_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    pid_t child;
    int started = posix_spawn(&child, argv[0], &actions, NULL, (char *const *)argv, environ);
    posix_spawn_file_actions_destroy(&actions);
    if (started != 0) {
        fail("can't run %s", argv[0]);
    }
    int status;
    while (waitpid(child, &status, 0) < 0) {
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
#endif
}

/* ---- the YAML sokol-shdc writes: maps of `key: value`, and lists of maps ("-" alone on a
 * line, the map indented below it) ---- */

typedef enum { NODE_SCALAR, NODE_MAP, NODE_LIST } node_kind_t;

typedef struct node node_t;
struct node {
    node_kind_t kind;
    char *scalar;
    char **keys;   /* a map's keys, each beside its item */
    node_t **items; /* a map's values, or a list's items */
    int count;
};

typedef struct {
    char **lines;
    int count, at;
} yaml_t;

static int indent_of(const char *line)
{
    int n = 0;
    while (line[n] == ' ') {
        n++;
    }
    return n;
}

static bool is_dash(const char *line)
{
    char *copy = copy_text(line, strlen(line));
    bool dash = strcmp(strip(copy), "-") == 0;
    free(copy);
    return dash;
}

static void node_add(node_t *node, char *key, node_t *item)
{
    node->keys = grow(node->keys, sizeof *node->keys * (size_t)(node->count + 1));
    node->items = grow(node->items, sizeof *node->items * (size_t)(node->count + 1));
    node->keys[node->count] = key;
    node->items[node->count++] = item;
}

static node_t *yaml_block(yaml_t *yaml, int level)
{
    node_t *node = grow(NULL, sizeof *node);
    memset(node, 0, sizeof *node);
    if (yaml->at < yaml->count && is_dash(yaml->lines[yaml->at])) {
        node->kind = NODE_LIST;
        while (yaml->at < yaml->count && indent_of(yaml->lines[yaml->at]) == level && is_dash(yaml->lines[yaml->at])) {
            yaml->at++;
            if (yaml->at >= yaml->count) {
                fail("sokol-shdc's reflection ends in a list item");
            }
            node_add(node, NULL, yaml_block(yaml, indent_of(yaml->lines[yaml->at])));
        }
        return node;
    }
    node->kind = NODE_MAP;
    while (yaml->at < yaml->count && indent_of(yaml->lines[yaml->at]) == level && !is_dash(yaml->lines[yaml->at])) {
        char *line = copy_text(yaml->lines[yaml->at], strlen(yaml->lines[yaml->at]));
        char *stripped = strip(line);
        char *colon = strchr(stripped, ':');
        char *value = colon ? colon + 1 : stripped + strlen(stripped);
        if (colon) {
            *colon = '\0';
        }
        char *key = copy_text(stripped, strlen(stripped));
        value = strip(value);
        yaml->at++;
        if (*value) {
            node_t *scalar = grow(NULL, sizeof *scalar);
            memset(scalar, 0, sizeof *scalar);
            scalar->kind = NODE_SCALAR;
            scalar->scalar = copy_text(value, strlen(value));
            node_add(node, key, scalar);
        } else {
            if (yaml->at >= yaml->count) {
                fail("sokol-shdc's reflection ends in a key with no value");
            }
            node_add(node, key, yaml_block(yaml, indent_of(yaml->lines[yaml->at])));
        }
        free(line);
    }
    return node;
}

static node_t *parse_yaml(char *text)
{
    yaml_t yaml = {0};
    for (char *line = text; line && *line;) {
        char *end = strchr(line, '\n');
        if (end) {
            *end = '\0';
        }
        char *copy = copy_text(line, strlen(line));
        if (*strip(copy)) {
            yaml.lines = grow(yaml.lines, sizeof *yaml.lines * (size_t)(yaml.count + 1));
            yaml.lines[yaml.count++] = line;
        }
        free(copy);
        line = end ? end + 1 : NULL;
    }
    if (yaml.count == 0) {
        fail("sokol-shdc's reflection is empty");
    }
    return yaml_block(&yaml, 0);
}

static node_t *get(const node_t *node, const char *key)
{
    if (!node || node->kind != NODE_MAP) {
        return NULL;
    }
    for (int i = 0; i < node->count; i++) {
        if (strcmp(node->keys[i], key) == 0) {
            return node->items[i];
        }
    }
    return NULL;
}

/* a scalar's text, or `otherwise` where there isn't one */
static const char *str_of(const node_t *node, const char *key, const char *otherwise)
{
    const node_t *item = get(node, key);
    return item && item->kind == NODE_SCALAR ? item->scalar : otherwise;
}

static const char *need(const node_t *node, const char *key)
{
    const char *value = str_of(node, key, NULL);
    if (!value) {
        fail("sokol-shdc's reflection doesn't have '%s' where it was expected", key);
    }
    return value;
}

static long int_of(const node_t *node, const char *key)
{
    return strtol(need(node, key), NULL, 10);
}

static int list_count(const node_t *node, const char *key)
{
    const node_t *item = get(node, key);
    return item && item->kind == NODE_LIST ? item->count : 0;
}

static const node_t *list_item(const node_t *node, const char *key, int i)
{
    return get(node, key)->items[i];
}

/* ---- the uniform blocks in a SPIR-V module, as the compiler laid them out ----
 * SPIR-V is a documented binary format (Khronos, "SPIR-V Specification", sections 2.3 and 3):
 * a five-word header, then instructions, each a word of (word count << 16 | opcode) and its
 * operands. This reads the handful that describe a uniform block -- names, decorations,
 * scalar, vector and struct types, pointers and variables -- and nothing else. */

enum {
    OP_NAME = 5, OP_MEMBER_NAME = 6, OP_TYPE_INT = 21, OP_TYPE_FLOAT = 22, OP_TYPE_VECTOR = 23,
    OP_TYPE_STRUCT = 30, OP_TYPE_POINTER = 32, OP_VARIABLE = 59, OP_DECORATE = 71, OP_MEMBER_DECORATE = 72,
    DECORATION_BLOCK = 2, DECORATION_BINDING = 33, DECORATION_OFFSET = 35, STORAGE_UNIFORM = 2,
};
#define SPIRV_MAGIC 0x07230203u

typedef struct {
    char name[64];
    char type[24];
    uint32_t offset;
} member_t;

typedef struct {
    char name[64];
    member_t *members;
    int count;
} block_t;

typedef struct {
    uint32_t target, index, value;
    char *text;
} record_t;

static char *spirv_string(const uint32_t *words, size_t count)
{
    text_t text = {0};
    for (size_t i = 0; i < count; i++) {
        for (int b = 0; b < 4; b++) {
            char c = (char)((words[i] >> (8 * b)) & 0xFF);
            if (!c) {
                return text.data ? text.data : copy_text("", 0);
            }
            text_add(&text, &c, 1);
        }
    }
    return text.data ? text.data : copy_text("", 0);
}

static void records_add(record_t **records, int *count, uint32_t target, uint32_t index, uint32_t value, char *text)
{
    *records = grow(*records, sizeof **records * (size_t)(*count + 1));
    (*records)[(*count)++] = (record_t){target, index, value, text};
}

static const record_t *records_find(const record_t *records, int count, uint32_t target, uint32_t index)
{
    for (int i = 0; i < count; i++) {
        if (records[i].target == target && records[i].index == index) {
            return &records[i];
        }
    }
    return NULL;
}

/* the uniform block at `binding` in a module: true, filling *found, when there is one */
static bool spirv_block(const unsigned char *bytes, size_t size, uint32_t binding, block_t *found)
{
    if (size < 20 || size % 4) {
        fail("a SPIR-V module from sokol-shdc is too short, or not whole words");
    }
    size_t count = size / 4;
    uint32_t *words = grow(NULL, size);
    bool big = !(bytes[0] == 0x03 && bytes[1] == 0x02 && bytes[2] == 0x23 && bytes[3] == 0x07);
    for (size_t i = 0; i < count; i++) {
        const unsigned char *w = bytes + i * 4;
        words[i] = big ? (uint32_t)w[0] << 24 | (uint32_t)w[1] << 16 | (uint32_t)w[2] << 8 | w[3]
                       : (uint32_t)w[3] << 24 | (uint32_t)w[2] << 16 | (uint32_t)w[1] << 8 | w[0];
    }
    if (words[0] != SPIRV_MAGIC) {
        fail("a module from sokol-shdc isn't SPIR-V: wrong magic number");
    }
    /* each stored as a record: names (target), member names (target, index), scalars (target,
     * value: 0 float, 1 int, 2 uint), vectors (target, index the component, value the count),
     * structs (target, then its member types by index), pointers (target, value the pointee,
     * index the storage), variables (target the pointer type, value the variable, index the
     * storage), block structs, bindings (target, value), offsets (target, index, value) */
    record_t *names = NULL, *member_names = NULL, *scalars = NULL, *vectors = NULL, *struct_members = NULL;
    record_t *pointers = NULL, *variables = NULL, *blocks = NULL, *bindings = NULL, *offsets = NULL;
    int n_names = 0, n_member_names = 0, n_scalars = 0, n_vectors = 0, n_struct_members = 0, n_pointers = 0;
    int n_variables = 0, n_blocks = 0, n_bindings = 0, n_offsets = 0;
    for (size_t at = 5; at < count;) {
        uint32_t length = words[at] >> 16, op = words[at] & 0xFFFF;
        if (length == 0 || at + length > count) {
            fail("a SPIR-V module from sokol-shdc has a malformed instruction at word %zu", at);
        }
        const uint32_t *args = words + at + 1;
        size_t n = length - 1;
        if (op == OP_NAME && n >= 1) {
            records_add(&names, &n_names, args[0], 0, 0, spirv_string(args + 1, n - 1));
        } else if (op == OP_MEMBER_NAME && n >= 2) {
            records_add(&member_names, &n_member_names, args[0], args[1], 0, spirv_string(args + 2, n - 2));
        } else if (op == OP_TYPE_FLOAT && n >= 1) {
            records_add(&scalars, &n_scalars, args[0], 0, 0, NULL);
        } else if (op == OP_TYPE_INT && n >= 3) {
            records_add(&scalars, &n_scalars, args[0], 0, args[2] ? 1 : 2, NULL);
        } else if (op == OP_TYPE_VECTOR && n >= 3) {
            records_add(&vectors, &n_vectors, args[0], args[1], args[2], NULL);
        } else if (op == OP_TYPE_STRUCT && n >= 1) {
            for (size_t i = 1; i < n; i++) {
                records_add(&struct_members, &n_struct_members, args[0], (uint32_t)(i - 1), args[i], NULL);
            }
            records_add(&struct_members, &n_struct_members, args[0], UINT32_MAX, (uint32_t)(n - 1), NULL);
        } else if (op == OP_TYPE_POINTER && n >= 3) {
            records_add(&pointers, &n_pointers, args[0], args[1], args[2], NULL);
        } else if (op == OP_VARIABLE && n >= 3) {
            records_add(&variables, &n_variables, args[0], args[2], args[1], NULL);
        } else if (op == OP_DECORATE && n >= 2) {
            if (args[1] == DECORATION_BLOCK) {
                records_add(&blocks, &n_blocks, args[0], 0, 0, NULL);
            } else if (args[1] == DECORATION_BINDING && n >= 3) {
                records_add(&bindings, &n_bindings, args[0], 0, args[2], NULL);
            }
        } else if (op == OP_MEMBER_DECORATE && n >= 4 && args[2] == DECORATION_OFFSET) {
            records_add(&offsets, &n_offsets, args[0], args[1], args[3], NULL);
        }
        at += length;
    }

    /* every uniform block, a later one at the same binding taking its place */
    bool got = false;
    for (int v = 0; v < n_variables; v++) {
        uint32_t pointer_type = variables[v].target, variable = variables[v].value, storage = variables[v].index;
        const record_t *bound = records_find(bindings, n_bindings, variable, 0);
        if (storage != STORAGE_UNIFORM || !bound || bound->value != binding) {
            continue;
        }
        const record_t *pointer = NULL;
        for (int p = 0; p < n_pointers; p++) {
            if (pointers[p].target == pointer_type) {
                pointer = &pointers[p];
            }
        }
        if (!pointer) {
            continue;
        }
        uint32_t pointee = pointer->value;
        const record_t *shape = records_find(struct_members, n_struct_members, pointee, UINT32_MAX);
        if (!shape || !records_find(blocks, n_blocks, pointee, 0)) {
            continue;
        }
        if (got) {
            free(found->members);
        }
        const record_t *named = records_find(names, n_names, pointee, 0);
        memset(found, 0, sizeof *found);
        snprintf(found->name, sizeof found->name, "%s", named ? named->text : "");
        found->count = (int)shape->value;
        found->members = grow(NULL, sizeof *found->members * (size_t)found->count);
        for (int i = 0; i < found->count; i++) {
            member_t *member = &found->members[i];
            const record_t *member_name = records_find(member_names, n_member_names, pointee, (uint32_t)i);
            if (member_name) {
                snprintf(member->name, sizeof member->name, "%s", member_name->text);
            } else {
                snprintf(member->name, sizeof member->name, "member%d", i);
            }
            uint32_t type = records_find(struct_members, n_struct_members, pointee, (uint32_t)i)->value;
            const record_t *scalar = NULL, *vector = NULL, *component = NULL;
            for (int k = 0; k < n_scalars; k++) {
                scalar = scalars[k].target == type ? &scalars[k] : scalar;
            }
            for (int k = 0; k < n_vectors; k++) {
                vector = vectors[k].target == type ? &vectors[k] : vector;
            }
            if (scalar) {
                snprintf(member->type, sizeof member->type, "%s",
                         scalar->value == 0 ? "float" : scalar->value == 1 ? "int" : "uint");
            } else if (vector) {
                for (int k = 0; k < n_scalars; k++) {
                    component = scalars[k].target == vector->index ? &scalars[k] : component;
                }
                const char *prefix = !component ? "?" : component->value == 0 ? "" : component->value == 1 ? "i" : "u";
                snprintf(member->type, sizeof member->type, "%svec%u", prefix, (unsigned)vector->value);
            } else {
                snprintf(member->type, sizeof member->type, "type%u", (unsigned)type);
            }
            const record_t *offset = records_find(offsets, n_offsets, pointee, (uint32_t)i);
            member->offset = offset ? offset->value : 0;
        }
        got = true;
    }
    free(words);
    return got;
}

/* ---- what a parameter may be: std140's size of each ---- */

static int param_size(const char *type)
{
    if (!strcmp(type, "float") || !strcmp(type, "int")) {
        return 4;
    }
    if (!strcmp(type, "vec2")) {
        return 8;
    }
    if (!strcmp(type, "vec3")) {
        return 12;
    }
    if (!strcmp(type, "vec4")) {
        return 16;
    }
    return 0;
}

/* the parameter block at `binding`, from the first SPIR-V module sokol-shdc saved that has
 * one, by name; members->count 0 when a module doesn't have one */
static block_t parameters(const char *work, uint32_t binding, const char *where)
{
    block_t block = {0};
    int count;
    char **names = list_dir(work, &count);
    for (int i = 0; i < count; i++) {
        if (!ends_with(names[i], ".spv")) {
            continue;
        }
        char *path = join(work, names[i]);
        size_t size;
        unsigned char *bytes = (unsigned char *)read_file(path, &size);
        free(path);
        if (!bytes) {
            fail("can't read %s/%s", work, names[i]);
        }
        bool got = spirv_block(bytes, size, binding, &block);
        free(bytes);
        if (got) {
            for (int m = 0; m < block.count; m++) {
                if (!param_size(block.members[m].type)) {
                    fail("%s parameter '%s' is %s: parameters are float, int, vec2, vec3 or vec4", where,
                         block.members[m].name, block.members[m].type);
                }
            }
            return block;
        }
    }
    return block;
}

/* ---- sokol-shdc's errors, the temporary file's line numbers made the user's ---- */

static void shdc_errors(const char *output, const char *temp_path, const char *user_path, int user_first_line)
{
    text_t said = {0};
    char *copy = copy_text(output, strlen(output));
    for (char *line = copy; line && *line;) {
        char *end = strchr(line, '\n');
        if (end) {
            *end = '\0';
        }
        if (strstr(line, ": error") || strstr(line, ": warning")) {
            char *text = strip(line);
            text_t remapped = {0};
            size_t prefix = strlen(temp_path);
            bool ours = starts_with(text, temp_path) && text[prefix] == ':';
            char *number = ours ? text + prefix + 1 : NULL;
            char *colon = ours ? strchr(number, ':') : NULL;
            if (ours && all_digits(number, colon ? (size_t)(colon - number) : strlen(number))) {
                int n = atoi(number);
                if (n >= user_first_line) {
                    text_printf(&remapped, "%s:%d", user_path, n - user_first_line + 1);
                } else {
                    text_printf(&remapped, "wgf.glsl or the vertex shader added to it (line %d)", n);
                }
                text_put(&remapped, colon ? colon : "");
            } else {
                text_put(&remapped, text);
            }
            /* once each */
            bool seen = false;
            for (char *at = said.data; at && *at && !seen;) {
                char *next = strchr(at, '\n');
                size_t length = next ? (size_t)(next - at) : strlen(at);
                seen = length == remapped.length && !memcmp(at, remapped.data, length);
                at = next ? next + 1 : NULL;
            }
            if (!seen) {
                if (said.length) {
                    text_put(&said, "\n");
                }
                text_put(&said, remapped.data);
            }
            free(remapped.data);
        }
        line = end ? end + 1 : NULL;
    }
    free(copy);
    if (said.length) {
        fprintf(stderr, "%s\n", said.data);
    } else {
        fprintf(stderr, TOOL ": sokol-shdc failed\n");
    }
    cleanup();
    exit(1);
}

/* ---- how sokol-shdc parses a file: each block's and fragment shader's input lines ---- */

typedef struct {
    int *lines;
    int count;
} lines_t;

typedef struct {
    char *name;
    lines_t lines;
} named_lines_t;

typedef struct {
    named_lines_t *items;
    int count;
} line_map_t;

static void lines_add(lines_t *set, int line)
{
    for (int i = 0; i < set->count; i++) {
        if (set->lines[i] == line) {
            return;
        }
    }
    set->lines = grow(set->lines, sizeof *set->lines * (size_t)(set->count + 1));
    set->lines[set->count++] = line;
}

static bool lines_has(const lines_t *set, int line)
{
    for (int i = 0; i < set->count; i++) {
        if (set->lines[i] == line) {
            return true;
        }
    }
    return false;
}

/* whether every line of a is in b, and b has more */
static bool lines_proper_subset(const lines_t *a, const lines_t *b)
{
    for (int i = 0; i < a->count; i++) {
        if (!lines_has(b, a->lines[i])) {
            return false;
        }
    }
    return b->count > a->count;
}

static const lines_t *map_get(const line_map_t *map, const char *name)
{
    for (int i = 0; i < map->count; i++) {
        if (!strcmp(map->items[i].name, name)) {
            return &map->items[i].lines;
        }
    }
    return NULL;
}

static void map_set(line_map_t *map, const char *name, lines_t lines)
{
    for (int i = 0; i < map->count; i++) {
        if (!strcmp(map->items[i].name, name)) {
            map->items[i].lines = lines;
            return;
        }
    }
    map->items = grow(map->items, sizeof *map->items * (size_t)(map->count + 1));
    map->items[map->count++] = (named_lines_t){copy_text(name, strlen(name)), lines};
}

static void structure(const char *shdc, const char *path, const char *work, const char *user_path, int first,
                      line_map_t *blocks, line_map_t *fragments)
{
    char *out = join(work, "parse");
    char *out_log = join(work, "parse.out"), *err_log = join(work, "parse.err");
    const char *argv[] = {shdc, "-i", path, "-o", out, "-t", work, "-l", "glsl410", "-f", "bare_yaml", "-d", NULL};
    int code = run(argv, out_log, err_log);
    char *said = read_text(out_log), *dump = read_text(err_log);
    if (!said || !dump) {
        fail("can't read sokol-shdc's output");
    }
    if (code != 0) {
        text_t both = {0};
        text_put(&both, said);
        text_put(&both, dump);
        shdc_errors(both.data, path, user_path, first);
    }
    /* the dump is on its errors' stream */
    lines_t *snippets = NULL;
    int snippet_count = 0;
    int current = -1;
    char section[64] = "";
    for (char *line = dump; line && *line;) {
        char *end = strchr(line, '\n');
        if (end) {
            *end = '\0';
        }
        char *copy = copy_text(line, strlen(line));
        char *text = strip(copy);
        if (starts_with(line, "  ") && !starts_with(line, "   ") && *text && ends_with(text, ":")) {
            snprintf(section, sizeof section, "%.*s", (int)strlen(text) - 1, text);
        } else if (!strcmp(section, "snippets")) {
            char *paren = strchr(text, '(');
            if (starts_with(text, "snippet ") && ends_with(text, ":")) {
                int index = atoi(text + strlen("snippet "));
                if (index < 0 || index > 100000) {
                    fail("sokol-shdc's dump names snippet %d", index);
                }
                if (index >= snippet_count) {
                    snippets = grow(snippets, sizeof *snippets * (size_t)(index + 1));
                    memset(snippets + snippet_count, 0, sizeof *snippets * (size_t)(index + 1 - snippet_count));
                    snippet_count = index + 1;
                }
                current = index;
            } else if (current >= 0 && starts_with(text, "name: ")) {
                /* its name isn't required: the maps name it */
            } else if (current >= 0 && paren && all_digits(text, (size_t)(paren - text))) {
                lines_add(&snippets[current], atoi(paren + 1));
            }
        } else if ((!strcmp(section, "block_map") || !strcmp(section, "fs_map")) && strstr(line, " => snippet ")) {
            char *arrow = strstr(text, " => snippet ");
            *arrow = '\0';
            int index = atoi(arrow + strlen(" => snippet "));
            if (index < 0 || index >= snippet_count) {
                fail("sokol-shdc's dump maps %s to a snippet it didn't list", text);
            }
            map_set(!strcmp(section, "block_map") ? blocks : fragments, text, snippets[index]);
        }
        free(copy);
        line = end ? end + 1 : NULL;
    }
    free(out);
    free(out_log);
    free(err_log);
    free(said);
    free(dump);
}

/* whether any of a block's own lines (less those of each block it includes: any block whose
 * lines it wholly contains) is one of `in`'s */
static bool own_lines_meet(const line_map_t *blocks, const char *name, const lines_t *in)
{
    const lines_t *mine = map_get(blocks, name);
    if (!mine || !in) {
        return false;
    }
    for (int i = 0; i < mine->count; i++) {
        int line = mine->lines[i];
        bool included = false;
        for (int b = 0; b < blocks->count && !included; b++) {
            const lines_t *other = &blocks->items[b].lines;
            included = strcmp(blocks->items[b].name, name) && other->count && lines_proper_subset(other, mine) &&
                       lines_has(other, line);
        }
        if (!included && lines_has(in, line)) {
            return true;
        }
    }
    return false;
}

/* ---- what libwgf can't bind, refused ---- */

static void check_program(const char *slang, const node_t *program, const block_t *fs, const block_t *vs)
{
    for (int i = 0; i < list_count(program, "uniform_blocks"); i++) {
        const node_t *block = list_item(program, "uniform_blocks", i);
        long slot = int_of(block, "slot"), size = int_of(block, "size");
        const char *stage = need(block, "stage");
        if (slot == 0 || slot == 1 || slot == DECALS_BINDING) {
            continue; /* libwgf's: the vertex shader's (camera, time, first record), the fragment's frame, its decals */
        }
        const block_t *expected = slot == FS_PARAMS_BINDING ? fs : slot == VS_PARAMS_BINDING ? vs : NULL;
        const char *expected_stage = slot == FS_PARAMS_BINDING ? "fragment" : "vertex";
        if (!expected || strcmp(stage, expected_stage)) {
            fail("uniform block binding %ld (%s): parameters go in binding %d (fragment) or %d (vertex hook)", slot,
                 stage, FS_PARAMS_BINDING, VS_PARAMS_BINDING);
        }
        long end = 0;
        for (int m = 0; m < expected->count; m++) {
            long reach = (long)expected->members[m].offset + param_size(expected->members[m].type);
            end = reach > end ? reach : end;
        }
        if ((end + 15) / 16 * 16 != size) {
            fail("%s: the parameter block at binding %ld is %ld bytes; expected %ld", slang, slot, size,
                 (end + 15) / 16 * 16);
        }
    }
    for (int i = 0; i < list_count(program, "views"); i++) {
        const node_t *texture = get(list_item(program, "views", i), "texture");
        const char *name = need(texture, "name");
        if (starts_with(name, "wgf_")) {
            continue; /* libwgf's, at bindings 8 and up */
        }
        if (strlen(name) >= NAME_MAX_LEN) {
            fail("texture %s: names are at most %d characters", name, NAME_MAX_LEN - 1);
        }
        const char *type = need(texture, "type");
        if (strcmp(need(texture, "stage"), "fragment") || (strcmp(type, "2d") && strcmp(type, "cube")) ||
            int_of(texture, "slot") >= MAX_TEXTURES) {
            fail("texture %s: textures are texture2D or textureCube (a cubemap) in the fragment shader, bindings 0-%d",
                 name, MAX_TEXTURES - 1);
        }
    }
}

/* what sokol needs to know about a program, a line each */
static void describe(text_t *out, const node_t *program)
{
    for (int i = 0; i < list_count(program, "attrs"); i++) {
        const node_t *attr = list_item(program, "attrs", i);
        text_printf(out, "attr %s %s\n", need(attr, "slot"), str_of(attr, "glsl_name", "-"));
    }
    for (int i = 0; i < list_count(program, "uniform_blocks"); i++) {
        const node_t *block = list_item(program, "uniform_blocks", i);
        const node_t *glsl = list_count(block, "glsl_uniforms") ? list_item(block, "glsl_uniforms", 0) : NULL;
        text_printf(out, "ub %s %s %s %s %s\n", need(block, "slot"), need(block, "stage"), need(block, "size"),
                    str_of(glsl, "glsl_name", "-"), str_of(glsl, "array_count", "0"));
    }
    for (int i = 0; i < list_count(program, "views"); i++) {
        const node_t *texture = get(list_item(program, "views", i), "texture");
        text_printf(out, "view %s %s %s %s %s\n", need(texture, "slot"), need(texture, "stage"), need(texture, "name"),
                    need(texture, "type"), need(texture, "sample_type"));
    }
    for (int i = 0; i < list_count(program, "samplers"); i++) {
        const node_t *sampler = list_item(program, "samplers", i);
        text_printf(out, "sampler %s %s %s %s\n", need(sampler, "slot"), need(sampler, "stage"), need(sampler, "name"),
                    need(sampler, "sampler_type"));
    }
    for (int i = 0; i < list_count(program, "texture_sampler_pairs"); i++) {
        const node_t *pair = list_item(program, "texture_sampler_pairs", i);
        text_printf(out, "pair %s %s %s %s %s\n", need(pair, "slot"), need(pair, "stage"), need(pair, "view_slot"),
                    need(pair, "sampler_slot"), str_of(pair, "glsl_name", "-"));
    }
}

/* ---- packing ---- */

static int compare_strings(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static void pack(const char *source, const char *out_path)
{
    char *home_bin = own_dir();
    char *interface_path = join(home_bin, "../../shaders/wgf.glsl");
#if defined(_WIN32)
    char *shdc = join(home_bin, "sokol-shdc.exe");
#else
    char *shdc = join(home_bin, "sokol-shdc");
#endif
    if (!is_file(interface_path)) {
        fail("no wgf.glsl in libwgf's staged tree (%s): this tool runs from $WGF_HOME/bin/<os>-<cpu>/",
             interface_path);
    }
    if (!is_file(shdc)) {
        fail("no sokol-shdc beside this tool (%s): a release of libwgf has it; in a checkout, staging places it "
             "there (tools/stage_variant.py, which fetches it with tools/setup_shdc.py)",
             shdc);
    }
    char *user = read_text(source);
    if (!user) {
        fail("can't read %s", source);
    }
    char *interface = read_text(interface_path);
    if (!interface) {
        fail("can't read %s", interface_path);
    }
    int first = 2; /* the user's line 1 in the files created here */
    for (const char *at = interface; *at; at++) {
        first += *at == '\n';
    }

    /* what the file contains, as sokol-shdc parses it: whether it has a vertex hook, and whether
     * its fragment shader includes wgf_screen (a screen effect, not a surface) */
    line_map_t blocks = {0}, fragments = {0};
    char *parse_dir = make_temp_dir(TOOL "-parse");
    char *parse_path = join(parse_dir, base_name(source));
    text_t parse_text = {0};
    text_put(&parse_text, interface);
    text_put(&parse_text, "\n");
    text_put(&parse_text, user);
    write_file(parse_path, parse_text.data, parse_text.length);
    structure(shdc, parse_path, parse_dir, source, first, &blocks, &fragments);
    drop_temp_dir(parse_dir);
    free(parse_path);
    free(parse_text.data);

    const lines_t *fs_lines = map_get(&fragments, "fs");
    if (!fs_lines) {
        fail("%s: requires a fragment shader `@fs fs` (see wgf.glsl)", source);
    }
    bool vertex_hook = map_get(&blocks, "vertex") != NULL;
    bool screen = own_lines_meet(&blocks, "wgf_screen", fs_lines);
    if (screen && vertex_hook) {
        fail("%s: a screen effect doesn't have a vertex hook (it draws over the finished frame)", source);
    }
    text_t generated = {0};
    if (screen) {
        text_put(&generated, "\n@vs wgf_vs_screen\n@include_block wgf_vs_screen_main\n@end\n\n"
                             "@program screen wgf_vs_screen fs\n");
    } else {
        const char *names[] = {"model", "model_skinned"};
        for (int i = 0; i < 2; i++) {
            text_printf(&generated,
                        "\n@vs wgf_vs_%s\n@include_block wgf_vs_model_uniforms\n@include_block %s\n"
                        "@include_block wgf_vs_%s_main\n@end\n\n@program %s wgf_vs_%s fs\n",
                        names[i], vertex_hook ? "vertex" : "wgf_vertex_default", names[i], names[i], names[i]);
        }
    }

    char *work = make_temp_dir(TOOL);
    char *combined_path = join(work, base_name(source));
    text_t combined = {0};
    text_put(&combined, interface);
    text_put(&combined, "\n");
    text_put(&combined, user);
    text_put(&combined, "\n");
    text_put(&combined, generated.data);
    write_file(combined_path, combined.data, combined.length);
    char *out = join(work, "out");
    char *out_log = join(work, "shdc.out.log"), *err_log = join(work, "shdc.err.log");
    const char *argv[] = {shdc, "-i", combined_path, "-o", out, "-t", work, "-l", "glsl410:glsl300es",
                          "-f", "bare_yaml", "--save-intermediate-spirv", NULL};
    int code = run(argv, out_log, err_log);
    if (code != 0) {
        char *said = read_text(out_log), *errors = read_text(err_log);
        text_t both = {0};
        text_put(&both, said ? said : "");
        text_put(&both, errors ? errors : "");
        shdc_errors(both.data, combined_path, source, first);
    }
    char *reflection_path = join(work, "out_reflection.yaml");
    char *reflection_text = read_text(reflection_path);
    if (!reflection_text) {
        fail("sokol-shdc didn't write a reflection (%s)", reflection_path);
    }
    node_t *reflection = parse_yaml(reflection_text);

    block_t fs = parameters(work, FS_PARAMS_BINDING, "fragment");
    block_t vs = parameters(work, VS_PARAMS_BINDING, "vertex");
    int param_count = fs.count + vs.count;
    for (int i = 0; i < param_count; i++) {
        const char *name = i < fs.count ? fs.members[i].name : vs.members[i - fs.count].name;
        if (strlen(name) >= NAME_MAX_LEN) {
            fail("parameter names are at most %d characters", NAME_MAX_LEN - 1);
        }
    }
    if (param_count > MAX_PARAMS) {
        fail("at most %d parameters", MAX_PARAMS);
    }
    for (int i = 0; i < param_count; i++) {
        for (int j = i + 1; j < param_count; j++) {
            const char *a = i < fs.count ? fs.members[i].name : vs.members[i - fs.count].name;
            const char *b = j < fs.count ? fs.members[j].name : vs.members[j - fs.count].name;
            if (!strcmp(a, b)) {
                fail("parameter names must differ between the vertex and fragment blocks");
            }
        }
    }

    text_t packed = {0};
    text_printf(&packed, "wgfshader %d\nkind %s\n", FORMAT_VERSION, screen ? "screen" : "surface");
    for (int i = 0; i < fs.count; i++) {
        text_printf(&packed, "param %s %s fs %u\n", fs.members[i].name, fs.members[i].type,
                    (unsigned)fs.members[i].offset);
    }
    for (int i = 0; i < vs.count; i++) {
        text_printf(&packed, "param %s %s vs %u\n", vs.members[i].name, vs.members[i].type,
                    (unsigned)vs.members[i].offset);
    }
    int texture_count = -1;
    const node_t *shaders = get(reflection, "shaders");
    for (int s = 0; shaders && s < shaders->count; s++) {
        const node_t *shader = shaders->items[s];
        const char *slang = need(shader, "slang");
        for (int p = 0; p < list_count(shader, "programs"); p++) {
            const node_t *program = list_item(shader, "programs", p);
            check_program(slang, program, &fs, &vs);
            if (texture_count < 0) {
                const char **names = NULL;
                texture_count = 0;
                for (int v = 0; v < list_count(program, "views"); v++) {
                    const char *name = need(get(list_item(program, "views", v), "texture"), "name");
                    if (!starts_with(name, "wgf_")) {
                        names = grow((void *)names, sizeof *names * (size_t)(texture_count + 1));
                        names[texture_count++] = name;
                    }
                }
                if (texture_count > 1) {
                    qsort((void *)names, (size_t)texture_count, sizeof *names, compare_strings);
                }
                for (int t = 0; t < texture_count; t++) {
                    text_printf(&packed, "texture %s\n", names[t]);
                }
                free((void *)names);
            }
            text_printf(&packed, "program %s %s\n", need(program, "name"), slang);
            describe(&packed, program);
            const char *stages[][2] = {{"vs", "vertex_func"}, {"fs", "fragment_func"}};
            for (int st = 0; st < 2; st++) {
                const char *path = need(get(program, stages[st][1]), "path");
                size_t size;
                char *code_bytes = read_file(path, &size);
                if (!code_bytes) {
                    fail("can't read sokol-shdc's %s", path);
                }
                text_printf(&packed, "source %s %zu\n", stages[st][0], size);
                text_add(&packed, code_bytes, size);
                text_put(&packed, "\n");
                free(code_bytes);
            }
        }
    }
    text_put(&packed, "end\n");
    cleanup();
    write_file(out_path, packed.data, packed.length);
    printf(TOOL ": wrote %s (%s, %d parameter(s), %d texture(s))\n", out_path,
           screen ? "screen effect" : "surface shader", param_count, texture_count < 0 ? 0 : texture_count);
}

int main(int argc, char **argv)
{
    const char *source = NULL, *out = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            fputs(USAGE, stdout);
            return 0;
        } else if (!strcmp(argv[i], "--version")) {
            printf(TOOL " %s\n", WGF_PACK_SHADER_VERSION);
            return 0;
        } else if (!strcmp(argv[i], "-o")) {
            if (++i == argc) {
                fail("-o requires a file");
            }
            out = argv[i];
        } else if (argv[i][0] == '-' && argv[i][1]) {
            fail("no option %s (--help states what it accepts)", argv[i]);
        } else if (source) {
            fail("one shader at a time (%s, then %s)", source, argv[i]);
        } else {
            source = argv[i];
        }
    }
    if (!source) {
        fputs(USAGE, stderr);
        return 2;
    }
    if (!ends_with(source, ".glsl")) {
        fail("%s: a shader is a .glsl file", source);
    }
    char *derived = NULL;
    if (!out) {
        size_t stem = strlen(source) - strlen(".glsl");
        derived = grow(NULL, stem + strlen(".wgfshader") + 1);
        memcpy(derived, source, stem);
        strcpy(derived + stem, ".wgfshader");
        out = derived;
    }
    pack(source, out);
    free(derived);
    return 0;
}
