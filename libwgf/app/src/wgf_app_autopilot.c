#include "wgf_app.h"
#include "wgf_app_autopilot_priv.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sokol_app.h" /* the window's events, which the autopilot's inputs are */
#include "wgf_app_autopilot_source_priv.h"
#include "wgf_core_load_priv.h"
#include "wgf_core_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_gamepad.h"
#include "wgf_keyboard.h"
#include "wgf_log.h"
#include "wgf_platform_gamepad_priv.h"
#include "wgf_platform_input_priv.h"
#include "wgf_platform_priv.h"
#include "wgf_probe.h"
#include "wgf_rng.h"
#include "wgf_time.h"
#include "wgf_window.h"
#include "wgf_core_format_priv.h"

/* An autopilot run (wgf_app_autopilot_priv.h): the autopilot parsed whole first, each line
 * checked, into commands sorted by frame, then played a frame at a time. */

#define LINE_MAX_BYTES 512
#define FRAME_MAX 100000000L /* about 19 days at 60 a second */
#define FINGERS SAPP_MAX_TOUCHPOINTS /* an autopilot's fingers, 0 to 7 */
#define FINGER_ID ((uintptr_t)0x57474600u) /* a finger's id as the window system's: this and its number */

typedef enum {
    CMD_KEY_DOWN,
    CMD_KEY_UP,
    CMD_TEXT,
    CMD_MOUSE_MOVE,
    CMD_MOUSE_DOWN,
    CMD_MOUSE_UP,
    CMD_MOUSE_SCROLL,
    CMD_PAD_CONNECT,
    CMD_PAD_DISCONNECT,
    CMD_PAD_DOWN,
    CMD_PAD_UP,
    CMD_PAD_AXIS,
    CMD_TOUCH_DOWN,
    CMD_TOUCH_MOVE,
    CMD_TOUCH_UP,
    CMD_ROTATE,
    CMD_EXPECT, /* inputs are before this; what follows isn't one */
    CMD_WAIT,
    CMD_LOG,
    CMD_SCREENSHOT,
    CMD_DUMP,
    CMD_END
} kind_t;

typedef enum { OP_EQ, OP_NE, OP_LT, OP_LE, OP_GT, OP_GE } op_t;

typedef struct command_t {
    long frame;
    int line;  /* in the autopilot, for what is logged */
    int order; /* its place in the autopilot, to preserve the order within a frame */
    kind_t kind;
    int code;  /* a key, a mouse button, a pad's button or axis, a finger */
    int pad;
    op_t op;
    float x, y; /* a position, a scroll, an axis's value */
    double value;
    char *text; /* text, a probe's name, a log's or a screenshot's */
    char *want; /* an expect's or a wait's text, for a text probe; NULL for a number */
    double within; /* a wait's longest, in real seconds (`within`); 0: WAIT_SECONDS */
    bool done;  /* played */
} command_t;

/* An autopilot parsed (wgf_app_autopilot_priv.h): the autopilot run's, or a replay's. */
struct wgf_app_priv_script_t {
    command_t *commands;
    int count, capacity, next;
    long end_frame; /* the end's frame, -1 when the autopilot doesn't have one */
    long last_frame; /* the last command's frame, -1 for none */
    char **allowed; /* what an error may contain and be let through (allow error) */
    int allowed_count;
    bool seeded;
    int seed;
    bool real;      /* its input is real input (an autopilot run's), not a replay's */
    float mouse_x, mouse_y;
    bool pads_taken;
    wgf_platform_priv_gamepad_t pads[WGF_PLATFORM_PRIV_GAMEPADS];
};

static struct {
    bool running;
    bool ended;
    bool passed;
    bool failed; /* provided and not passed: unread, refused, or FAIL at its end */
    wgf_app_priv_script_t script;
    int failures, expectations;
    int errors;          /* logged since it began, but for its own and those it allows */
    char first_error[200];
    long shift;     /* the application's frames waited (wait): the autopilot's frame is the application's less this */
    double waiting; /* when the wait under way began, in real seconds; -1 for none */
} autopilot;

/* ---- names ------------------------------------------------------------------ */

typedef struct name_t {
    const char *name;
    int code;
} name_t;

static const name_t keys[] = {
    {"space", WGF_KEY_SPACE}, {"apostrophe", WGF_KEY_APOSTROPHE}, {"comma", WGF_KEY_COMMA},
    {"minus", WGF_KEY_MINUS}, {"period", WGF_KEY_PERIOD}, {"slash", WGF_KEY_SLASH}, {"0", WGF_KEY_0},
    {"1", WGF_KEY_1}, {"2", WGF_KEY_2}, {"3", WGF_KEY_3}, {"4", WGF_KEY_4}, {"5", WGF_KEY_5}, {"6", WGF_KEY_6},
    {"7", WGF_KEY_7}, {"8", WGF_KEY_8}, {"9", WGF_KEY_9}, {"semicolon", WGF_KEY_SEMICOLON},
    {"equal", WGF_KEY_EQUAL}, {"a", WGF_KEY_A}, {"b", WGF_KEY_B}, {"c", WGF_KEY_C}, {"d", WGF_KEY_D},
    {"e", WGF_KEY_E}, {"f", WGF_KEY_F}, {"g", WGF_KEY_G}, {"h", WGF_KEY_H}, {"i", WGF_KEY_I}, {"j", WGF_KEY_J},
    {"k", WGF_KEY_K}, {"l", WGF_KEY_L}, {"m", WGF_KEY_M}, {"n", WGF_KEY_N}, {"o", WGF_KEY_O}, {"p", WGF_KEY_P},
    {"q", WGF_KEY_Q}, {"r", WGF_KEY_R}, {"s", WGF_KEY_S}, {"t", WGF_KEY_T}, {"u", WGF_KEY_U}, {"v", WGF_KEY_V},
    {"w", WGF_KEY_W}, {"x", WGF_KEY_X}, {"y", WGF_KEY_Y}, {"z", WGF_KEY_Z}, {"left_bracket", WGF_KEY_LEFT_BRACKET},
    {"backslash", WGF_KEY_BACKSLASH}, {"right_bracket", WGF_KEY_RIGHT_BRACKET},
    {"grave_accent", WGF_KEY_GRAVE_ACCENT}, {"escape", WGF_KEY_ESCAPE}, {"enter", WGF_KEY_ENTER},
    {"tab", WGF_KEY_TAB}, {"backspace", WGF_KEY_BACKSPACE}, {"insert", WGF_KEY_INSERT}, {"delete", WGF_KEY_DELETE},
    {"right", WGF_KEY_RIGHT}, {"left", WGF_KEY_LEFT}, {"down", WGF_KEY_DOWN}, {"up", WGF_KEY_UP},
    {"page_up", WGF_KEY_PAGE_UP}, {"page_down", WGF_KEY_PAGE_DOWN}, {"home", WGF_KEY_HOME}, {"end", WGF_KEY_END},
    {"f1", WGF_KEY_F1}, {"f2", WGF_KEY_F2}, {"f3", WGF_KEY_F3}, {"f4", WGF_KEY_F4}, {"f5", WGF_KEY_F5},
    {"f6", WGF_KEY_F6}, {"f7", WGF_KEY_F7}, {"f8", WGF_KEY_F8}, {"f9", WGF_KEY_F9}, {"f10", WGF_KEY_F10},
    {"f11", WGF_KEY_F11}, {"f12", WGF_KEY_F12}, {"left_shift", WGF_KEY_LEFT_SHIFT},
    {"left_control", WGF_KEY_LEFT_CONTROL}, {"left_alt", WGF_KEY_LEFT_ALT}, {"right_shift", WGF_KEY_RIGHT_SHIFT},
    {"right_control", WGF_KEY_RIGHT_CONTROL}, {"right_alt", WGF_KEY_RIGHT_ALT},
};

static const name_t mouse_buttons[] = {
    {"left", SAPP_MOUSEBUTTON_LEFT}, {"right", SAPP_MOUSEBUTTON_RIGHT}, {"middle", SAPP_MOUSEBUTTON_MIDDLE}};

static const name_t pad_buttons[] = {
    {"south", WGF_GAMEPAD_BUTTON_SOUTH}, {"east", WGF_GAMEPAD_BUTTON_EAST}, {"west", WGF_GAMEPAD_BUTTON_WEST},
    {"north", WGF_GAMEPAD_BUTTON_NORTH}, {"left_bumper", WGF_GAMEPAD_BUTTON_LEFT_BUMPER},
    {"right_bumper", WGF_GAMEPAD_BUTTON_RIGHT_BUMPER}, {"left_trigger", WGF_GAMEPAD_BUTTON_LEFT_TRIGGER},
    {"right_trigger", WGF_GAMEPAD_BUTTON_RIGHT_TRIGGER}, {"back", WGF_GAMEPAD_BUTTON_BACK},
    {"start", WGF_GAMEPAD_BUTTON_START}, {"guide", WGF_GAMEPAD_BUTTON_GUIDE},
    {"left_stick", WGF_GAMEPAD_BUTTON_LEFT_STICK}, {"right_stick", WGF_GAMEPAD_BUTTON_RIGHT_STICK},
    {"dpad_up", WGF_GAMEPAD_BUTTON_DPAD_UP}, {"dpad_down", WGF_GAMEPAD_BUTTON_DPAD_DOWN},
    {"dpad_left", WGF_GAMEPAD_BUTTON_DPAD_LEFT}, {"dpad_right", WGF_GAMEPAD_BUTTON_DPAD_RIGHT},
};

static const name_t pad_axes[] = {
    {"left_x", WGF_PLATFORM_PRIV_GAMEPAD_LEFT_X},
    {"left_y", WGF_PLATFORM_PRIV_GAMEPAD_LEFT_Y},
    {"right_x", WGF_PLATFORM_PRIV_GAMEPAD_RIGHT_X},
    {"right_y", WGF_PLATFORM_PRIV_GAMEPAD_RIGHT_Y},
    {"left_trigger", WGF_PLATFORM_PRIV_GAMEPAD_LEFT_TRIGGER},
    {"right_trigger", WGF_PLATFORM_PRIV_GAMEPAD_RIGHT_TRIGGER},
};

static const char *const ops[] = {"==", "!=", "<", "<=", ">", ">="};

const char *wgf_app_priv_autopilot_name(wgf_app_priv_name_kind_t kind, int code)
{
    const name_t *names = kind == WGF_APP_PRIV_NAME_KEY            ? keys
                          : kind == WGF_APP_PRIV_NAME_MOUSE_BUTTON ? mouse_buttons
                          : kind == WGF_APP_PRIV_NAME_PAD_BUTTON   ? pad_buttons
                                                                   : pad_axes;
    const size_t count = kind == WGF_APP_PRIV_NAME_KEY            ? sizeof(keys) / sizeof(keys[0])
                         : kind == WGF_APP_PRIV_NAME_MOUSE_BUTTON ? sizeof(mouse_buttons) / sizeof(mouse_buttons[0])
                         : kind == WGF_APP_PRIV_NAME_PAD_BUTTON   ? sizeof(pad_buttons) / sizeof(pad_buttons[0])
                                                                  : sizeof(pad_axes) / sizeof(pad_axes[0]);
    size_t i;
    for (i = 0; i < count; i++) {
        if (names[i].code == code) return names[i].name;
    }
    return NULL;
}

/* A wait's longest, in real seconds: a load on a slow machine, not a wait that will
 * never end. */
#define WAIT_SECONDS 30.0

static bool find_name(const name_t *names, size_t count, const char *word, int *code)
{
    size_t i;
    for (i = 0; i < count; i++) {
        if (strcmp(names[i].name, word) == 0) {
            *code = names[i].code;
            return true;
        }
    }
    return false;
}

/* ---- parsing ---------------------------------------------------------------- */

typedef struct parser_t {
    int line;
    int order;
    bool failed;
    wgf_app_priv_script_t *script;
    const char *who; /* what is logged before a bad line: the autopilot's or a replay's name */
} parser_t;

static void parse_error(parser_t *parser, const char *what, const char *word)
{
    wgf_log_error("%s: line %d: %s%s%s%s", parser->who, parser->line, what, word != NULL ? " (\"" : "",
                  word != NULL ? word : "", word != NULL ? "\")" : "");
    parser->failed = true;
}

/* The next word of `*at`, NUL-terminated in place; NULL at the line's end. */
static char *next_word(char **at)
{
    char *p = *at, *start;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0') {
        *at = p;
        return NULL;
    }
    start = p;
    while (*p != '\0' && *p != ' ' && *p != '\t') p++;
    if (*p != '\0') *p++ = '\0';
    *at = p;
    return start;
}

/* The rest of the line, its leading blanks dropped: a text's, a log's. */
static char *rest_of(char **at)
{
    char *p = *at;
    while (*p == ' ' || *p == '\t') p++;
    *at = p + strlen(p);
    return p;
}

/* Text in double quotes at `*at`, its \" and \\ undone, in place; NULL when it isn't
 * closed or something follows it on the line. */
static char *quoted(char **at)
{
    char *p = *at + 1, *out = p, *start = p;
    for (; *p != '\0' && *p != '"'; p++) {
        if (*p == '\\' && (p[1] == '"' || p[1] == '\\')) p++;
        *out++ = *p;
    }
    if (*p != '"') return NULL;
    *out = '\0';
    for (p++; *p == ' ' || *p == '\t'; p++) {
    }
    if (*p != '\0') return NULL;
    *at = p;
    return start;
}

static bool parse_long(const char *word, long min, long max, long *out)
{
    char *end;
    long value;
    if (word == NULL) return false;
    errno = 0;
    value = strtol(word, &end, 10);
    if (errno != 0 || end == word || *end != '\0' || value < min || value > max) return false;
    *out = value;
    return true;
}

/* A decimal number, [-+]digits[.digits][e[-+]digits], and nothing more: an autopilot's
 * thresholds and axis values. Read here rather than with strtod, whose full parse (hex
 * floats, infinities, exact rounding through long doubles) every application would link
 * for an autopilot's few numbers, about 14 KB of wasm (docs/HISTORY.md, "Web sizes"). */
static bool parse_number(const char *word, double *out)
{
    const char *p = word;
    double value = 0.0, scale = 1.0;
    bool negative = false, digits = false;
    long exponent = 0;
    if (word == NULL) return false;
    if (*p == '-' || *p == '+') negative = *p++ == '-';
    for (; *p >= '0' && *p <= '9'; p++, digits = true) value = value * 10.0 + (*p - '0');
    if (*p == '.') {
        for (p++; *p >= '0' && *p <= '9'; p++, digits = true) value += (*p - '0') * (scale *= 0.1);
    }
    if (!digits) return false;
    if (*p == 'e' || *p == 'E') {
        bool down = false, any = false;
        p++;
        if (*p == '-' || *p == '+') down = *p++ == '-';
        for (; *p >= '0' && *p <= '9' && exponent < 400; p++, any = true) exponent = exponent * 10 + (*p - '0');
        if (!any) return false;
        while (exponent-- > 0) value = down ? value / 10.0 : value * 10.0;
    }
    if (*p != '\0' || !isfinite(value)) return false;
    *out = negative ? -value : value;
    return true;
}

static command_t *add(parser_t *parser, long frame, kind_t kind)
{
    wgf_app_priv_script_t *script = parser->script;
    command_t *command;
    if (script->count == script->capacity) {
        const int capacity = script->capacity > 0 ? script->capacity * 2 : 64;
        command_t *grown = (command_t *)realloc(script->commands, sizeof(command_t) * (size_t)capacity);
        if (grown == NULL) {
            parse_error(parser, "out of memory", NULL);
            return NULL;
        }
        script->commands = grown;
        script->capacity = capacity;
    }
    command = &script->commands[script->count++];
    if (frame > script->last_frame) script->last_frame = frame;
    memset(command, 0, sizeof(*command));
    command->frame = frame;
    command->line = parser->line;
    command->order = parser->order++;
    command->kind = kind;
    return command;
}

static char *copy_of(parser_t *parser, const char *text)
{
    const size_t n = strlen(text) + 1;
    char *copy = (char *)malloc(n);
    if (copy == NULL) {
        parse_error(parser, "out of memory", NULL);
        return NULL;
    }
    memcpy(copy, text, n);
    return copy;
}

/* `at <frame> <command>`, the frame already read. */
static void parse_command(parser_t *parser, long frame, char *at)
{
    char *word = next_word(&at);
    command_t *command;
    if (word == NULL) {
        parse_error(parser, "a frame with no command", NULL);
        return;
    }
    if (strcmp(word, "key") == 0) {
        char *how = next_word(&at), *name = next_word(&at);
        int code;
        if (how == NULL || name == NULL || (strcmp(how, "down") != 0 && strcmp(how, "up") != 0 &&
                                            strcmp(how, "tap") != 0)) {
            parse_error(parser, "key accepts down, up, or tap, and a key", how);
            return;
        }
        if (!find_name(keys, sizeof(keys) / sizeof(keys[0]), name, &code)) {
            parse_error(parser, "no such key", name);
            return;
        }
        command = add(parser, frame, strcmp(how, "up") == 0 ? CMD_KEY_UP : CMD_KEY_DOWN);
        if (command != NULL) command->code = code;
        if (strcmp(how, "tap") == 0 && (command = add(parser, frame + 1, CMD_KEY_UP)) != NULL) command->code = code;
    } else if (strcmp(word, "text") == 0) {
        const char *text = rest_of(&at);
        if (text[0] == '\0') {
            parse_error(parser, "text with nothing to type", NULL);
            return;
        }
        if ((command = add(parser, frame, CMD_TEXT)) != NULL) command->text = copy_of(parser, text);
    } else if (strcmp(word, "mouse") == 0) {
        char *how = next_word(&at);
        if (how != NULL && (strcmp(how, "move") == 0 || strcmp(how, "scroll") == 0)) {
            double x, y;
            if (!parse_number(next_word(&at), &x) || !parse_number(next_word(&at), &y)) {
                parse_error(parser, "mouse move and scroll accept two numbers", how);
                return;
            }
            command = add(parser, frame, strcmp(how, "move") == 0 ? CMD_MOUSE_MOVE : CMD_MOUSE_SCROLL);
            if (command != NULL) {
                command->x = (float)x;
                command->y = (float)y;
            }
        } else if (how != NULL && (strcmp(how, "down") == 0 || strcmp(how, "up") == 0 || strcmp(how, "click") == 0)) {
            char *name = next_word(&at);
            int code;
            if (name == NULL || !find_name(mouse_buttons, 3, name, &code)) {
                parse_error(parser, "no such mouse button", name);
                return;
            }
            command = add(parser, frame, strcmp(how, "up") == 0 ? CMD_MOUSE_UP : CMD_MOUSE_DOWN);
            if (command != NULL) command->code = code;
            if (strcmp(how, "click") == 0 && (command = add(parser, frame + 1, CMD_MOUSE_UP)) != NULL) {
                command->code = code;
            }
        } else {
            parse_error(parser, "mouse accepts move, down, up, click, or scroll", how);
            return;
        }
    } else if (strcmp(word, "pad") == 0) {
        long pad;
        char *how;
        if (!parse_long(next_word(&at), 0, WGF_PLATFORM_PRIV_GAMEPADS - 1, &pad)) {
            parse_error(parser, "pad accepts a pad from 0 to 3", NULL);
            return;
        }
        how = next_word(&at);
        if (how != NULL && (strcmp(how, "connect") == 0 || strcmp(how, "disconnect") == 0)) {
            command = add(parser, frame, strcmp(how, "connect") == 0 ? CMD_PAD_CONNECT : CMD_PAD_DISCONNECT);
            if (command != NULL) command->pad = (int)pad;
        } else if (how != NULL && (strcmp(how, "down") == 0 || strcmp(how, "up") == 0 || strcmp(how, "tap") == 0)) {
            char *name = next_word(&at);
            int code;
            if (name == NULL || !find_name(pad_buttons, sizeof(pad_buttons) / sizeof(pad_buttons[0]), name, &code)) {
                parse_error(parser, "no such pad button", name);
                return;
            }
            /* each command filled as it is added: the next add may move them */
            if ((command = add(parser, frame, strcmp(how, "up") == 0 ? CMD_PAD_UP : CMD_PAD_DOWN)) != NULL) {
                command->code = code;
                command->pad = (int)pad;
            }
            if (strcmp(how, "tap") == 0 && (command = add(parser, frame + 1, CMD_PAD_UP)) != NULL) {
                command->code = code;
                command->pad = (int)pad;
            }
        } else if (how != NULL && strcmp(how, "axis") == 0) {
            char *name = next_word(&at);
            int code;
            double value;
            if (name == NULL || !find_name(pad_axes, sizeof(pad_axes) / sizeof(pad_axes[0]), name, &code)) {
                parse_error(parser, "no such pad axis", name);
                return;
            }
            if (!parse_number(next_word(&at), &value) || value < -1.0 || value > 1.0) {
                parse_error(parser, "an axis accepts a value from -1 to 1", name);
                return;
            }
            if ((command = add(parser, frame, CMD_PAD_AXIS)) != NULL) {
                command->code = code;
                command->pad = (int)pad;
                command->x = (float)value;
            }
        } else {
            parse_error(parser, "pad accepts connect, disconnect, down, up, tap, or axis", how);
            return;
        }
    } else if (strcmp(word, "touch") == 0) {
        char *how = next_word(&at);
        long finger;
        double x, y;
        if (how == NULL || (strcmp(how, "down") != 0 && strcmp(how, "move") != 0 && strcmp(how, "up") != 0)) {
            parse_error(parser, "touch accepts down, move, or up", how);
            return;
        }
        if (!parse_long(next_word(&at), 0, FINGERS - 1, &finger)) {
            parse_error(parser, "touch accepts a finger from 0 to 7", how);
            return;
        }
        if (!parse_number(next_word(&at), &x) || !parse_number(next_word(&at), &y)) {
            parse_error(parser, "touch accepts a finger and two numbers", how);
            return;
        }
        command = add(parser, frame, how[0] == 'd' ? CMD_TOUCH_DOWN : how[0] == 'm' ? CMD_TOUCH_MOVE : CMD_TOUCH_UP);
        if (command != NULL) {
            command->code = (int)finger;
            command->x = (float)x;
            command->y = (float)y;
        }
    } else if (strcmp(word, "expect") == 0 || strcmp(word, "wait") == 0) {
        const bool wait = word[0] == 'w';
        char *probe = next_word(&at), *op = next_word(&at), *want = NULL;
        double value = 0.0, within = 0.0;
        int i;
        while (*at == ' ' || *at == '\t') at++;
        if (*at == '"') {
            want = quoted(&at);
            if (want == NULL) {
                parse_error(parser, "unclosed \"text\", or more after it", probe);
                return;
            }
        } else if (probe == NULL || op == NULL || !parse_number(next_word(&at), &value)) {
            parse_error(parser, "expect and wait accept a probe, an operator, and a number", probe);
            return;
        }
        for (i = 0; op != NULL && i < 6 && strcmp(ops[i], op) != 0; i++) {
        }
        if (probe == NULL || op == NULL || i == 6) {
            parse_error(parser, "no such operator (==, !=, <, <=, >, >=)", op);
            return;
        }
        if (want != NULL && i != OP_EQ && i != OP_NE) {
            parse_error(parser, "text accepts == or !=", op);
            return;
        }
        { /* a wait's own longest: `within <seconds>` */
            char *before = at, *more = next_word(&at);
            if (more != NULL && strcmp(more, "within") == 0) {
                if (!wait || !parse_number(next_word(&at), &within) || !(within > 0.0)) {
                    parse_error(parser, "within accepts a wait's longest, in seconds above 0", more);
                    return;
                }
            } else {
                at = before; /* not one: what follows is refused below */
            }
        }
        command = add(parser, frame, wait ? CMD_WAIT : CMD_EXPECT);
        if (command != NULL) {
            command->op = (op_t)i;
            command->value = value;
            command->within = within;
            command->text = copy_of(parser, probe);
            command->want = want != NULL ? copy_of(parser, want) : NULL;
        }
    } else if (strcmp(word, "log") == 0 || strcmp(word, "screenshot") == 0) {
        const char *text = rest_of(&at);
        if (text[0] == '\0') {
            parse_error(parser, "log and screenshot accept a name or text", word);
            return;
        }
        command = add(parser, frame, word[0] == 'l' ? CMD_LOG : CMD_SCREENSHOT);
        if (command != NULL) command->text = copy_of(parser, text);
    } else if (strcmp(word, "dump") == 0) {
        add(parser, frame, CMD_DUMP);
    } else if (strcmp(word, "rotate") == 0) {
        add(parser, frame, CMD_ROTATE);
    } else if (strcmp(word, "end") == 0) {
        if (parser->script->end_frame >= 0) {
            parse_error(parser, "a second end", NULL);
            return;
        }
        parser->script->end_frame = frame;
        add(parser, frame, CMD_END);
    } else {
        parse_error(parser, "no such command", word);
        return;
    }
    if (!parser->failed && next_word(&at) != NULL)
        parse_error(parser, "more on the line than its command accepts", NULL);
}

static int by_frame(const void *a, const void *b)
{
    const command_t *x = (const command_t *)a, *y = (const command_t *)b;
    if (x->frame != y->frame) return x->frame < y->frame ? -1 : 1;
    return x->order < y->order ? -1 : (x->order > y->order ? 1 : 0);
}

static void clear_script(wgf_app_priv_script_t *script)
{
    int i;
    for (i = 0; i < script->count; i++) {
        free(script->commands[i].text);
        free(script->commands[i].want);
    }
    free(script->commands);
    for (i = 0; i < script->allowed_count; i++) free(script->allowed[i]);
    free(script->allowed);
    memset(script, 0, sizeof(*script));
    script->end_frame = -1;
    script->last_frame = -1;
}

static void clear(void)
{
    wgf_core_priv_log_set_error_hook(NULL); /* before what it reads goes */
    clear_script(&autopilot.script);
    memset(&autopilot, 0, sizeof(autopilot));
    autopilot.script.end_frame = -1;
    autopilot.script.last_frame = -1;
    autopilot.shift = 0;
    autopilot.waiting = -1.0;
}

/* Parse `text` whole; false, with each bad line logged, when anything is wrong. */
/* Where the line's comment starts: its first `#` outside double quotes; NULL for none. */
static char *comment_of(char *line)
{
    bool in_quotes = false;
    for (; *line != '\0'; line++) {
        if (in_quotes && *line == '\\' && line[1] != '\0') {
            line++;
        } else if (*line == '"') {
            in_quotes = !in_quotes;
        } else if (*line == '#' && !in_quotes) {
            return line;
        }
    }
    return NULL;
}

static bool parse(wgf_app_priv_script_t *script, const char *text, const char *who)
{
    parser_t parser = {0, 0, false, NULL, NULL};
    const char *p = text;
    bool header = false;
    parser.script = script;
    parser.who = who;
    clear_script(script);
    while (*p != '\0') {
        char line[LINE_MAX_BYTES], *at, *word;
        size_t n = strcspn(p, "\n");
        char *hash;
        parser.line++;
        if (n >= sizeof(line)) {
            parse_error(&parser, "a line longer than 511 bytes", NULL);
            break;
        }
        memcpy(line, p, n);
        line[n] = '\0';
        p += n + (p[n] == '\n' ? 1 : 0);
        if (n > 0 && line[n - 1] == '\r') line[n - 1] = '\0';
        for (at = line; *at != '\0'; at++) {
            if ((unsigned char)*at < 0x20 && *at != '\t') {
                parse_error(&parser, "a control character", NULL);
                break;
            }
        }
        hash = comment_of(line);
        if (hash != NULL) *hash = '\0';
        at = line;
        word = next_word(&at);
        if (word == NULL) continue;
        if (!header) {
            const char *version = strcmp(word, "wgf-autopilot") == 0 ? next_word(&at) : NULL;
            if (version == NULL || strcmp(version, "1") != 0 || next_word(&at) != NULL) {
                parse_error(&parser, "the first line is `wgf-autopilot 1`", word);
                break;
            }
            header = true;
        } else if (strcmp(word, "seed") == 0) {
            long seed;
            if (script->seeded || script->count > 0 ||
                !parse_long(next_word(&at), -2147483647L - 1, 2147483647L, &seed) ||
                next_word(&at) != NULL) {
                parse_error(&parser, "seed accepts one whole number, once, before the commands", NULL);
                continue;
            }
            script->seed = (int)seed;
            script->seeded = true;
        } else if (strcmp(word, "allow") == 0) {
            const char *what = next_word(&at);
            char **grown;
            at = rest_of(&at);
            if (script->count > 0 || what == NULL || strcmp(what, "error") != 0 || *at == '\0') {
                parse_error(&parser, "allow accepts `error` and text the error contains, before the commands", NULL);
                continue;
            }
            grown = (char **)realloc(script->allowed, sizeof(char *) * (size_t)(script->allowed_count + 1));
            if (grown != NULL) script->allowed = grown;
            if (grown == NULL || (grown[script->allowed_count] = copy_of(&parser, at)) == NULL) {
                parse_error(&parser, "out of memory", NULL);
                break;
            }
            script->allowed_count++;
        } else if (strcmp(word, "at") == 0) {
            long frame;
            if (!parse_long(next_word(&at), 0, FRAME_MAX, &frame)) {
                parse_error(&parser, "at accepts a frame from 0", NULL);
                continue;
            }
            parse_command(&parser, frame, at);
        } else {
            parse_error(&parser, "a line is `seed`, `allow`, `at`, or a comment", word);
        }
    }
    if (!header && !parser.failed) parse_error(&parser, "empty: the first line is `wgf-autopilot 1`", NULL);
    if (parser.failed) {
        clear_script(script);
        return false;
    }
    if (script->count > 0) qsort(script->commands, (size_t)script->count, sizeof(command_t), by_frame);
    return true;
}

/* ---- playing ---------------------------------------------------------------- */

/* An autopilot run's input is real input, as the window's is (held back while a replay
 * plays); a replay's goes straight to the application. */
static void deliver(const wgf_app_priv_script_t *script, sapp_event *event)
{
    if (script->real) {
        wgf_app_priv_input_event(event);
    } else {
        wgf_platform_priv_input_handle_event(event, wgf_platform_priv_get_dpi_scale());
    }
}

/* An autopilot run's pads replace the real ones as test pads; a replay's are read from
 * where they are (wgf_app_priv_script_get_pads). */
static void pads_changed(wgf_app_priv_script_t *script, int pad)
{
    int i;
    if (!script->real) return;
    if (!script->pads_taken) { /* from the first, every pad is the autopilot's */
        script->pads_taken = true;
        for (i = 0; i < WGF_PLATFORM_PRIV_GAMEPADS; i++) wgf_platform_priv_gamepad_set_test_pad(i, &script->pads[i]);
    }
    wgf_platform_priv_gamepad_set_test_pad(pad, &script->pads[pad]);
}

/* The code point at `*p`, advanced past it; 0xFFFD for a byte that starts none. */
static uint32_t next_code_point(const unsigned char **p)
{
    const unsigned char *s = *p;
    uint32_t c = s[0];
    int extra = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
    int i;
    if (extra < 0) {
        *p = s + 1;
        return 0xFFFDu;
    }
    c &= extra == 0 ? 0x7Fu : (0x3Fu >> extra);
    for (i = 1; i <= extra; i++) {
        if ((s[i] & 0xC0) != 0x80) {
            *p = s + i;
            return 0xFFFDu;
        }
        c = (c << 6) | (s[i] & 0x3Fu);
    }
    *p = s + extra + 1;
    return c;
}

static void play_input(wgf_app_priv_script_t *script, const command_t *command)
{
    sapp_event event;
    wgf_platform_priv_presentation_t to; /* logical to the framebuffer's pixels, as the window's events are */
    memset(&event, 0, sizeof(event));
    wgf_platform_priv_get_presentation(&to);
    if (command->kind == CMD_MOUSE_MOVE) {
        event.mouse_dx = (command->x - script->mouse_x) * to.scale_x;
        event.mouse_dy = (command->y - script->mouse_y) * to.scale_y;
        script->mouse_x = command->x;
        script->mouse_y = command->y;
    }
    event.mouse_x = to.offset_x + script->mouse_x * to.scale_x;
    event.mouse_y = to.offset_y + script->mouse_y * to.scale_y;
    switch (command->kind) {
        case CMD_KEY_DOWN:
        case CMD_KEY_UP:
            event.type = command->kind == CMD_KEY_DOWN ? SAPP_EVENTTYPE_KEY_DOWN : SAPP_EVENTTYPE_KEY_UP;
            event.key_code = (sapp_keycode)command->code;
            deliver(script, &event);
            break;
        case CMD_TEXT: {
            const unsigned char *p = (const unsigned char *)command->text;
            event.type = SAPP_EVENTTYPE_CHAR;
            while (*p != '\0') {
                event.char_code = next_code_point(&p);
                deliver(script, &event);
            }
            break;
        }
        case CMD_MOUSE_MOVE:
            event.type = SAPP_EVENTTYPE_MOUSE_MOVE;
            deliver(script, &event);
            break;
        case CMD_MOUSE_DOWN:
        case CMD_MOUSE_UP:
            event.type = command->kind == CMD_MOUSE_DOWN ? SAPP_EVENTTYPE_MOUSE_DOWN : SAPP_EVENTTYPE_MOUSE_UP;
            event.mouse_button = (sapp_mousebutton)command->code;
            deliver(script, &event);
            break;
        case CMD_MOUSE_SCROLL:
            event.type = SAPP_EVENTTYPE_MOUSE_SCROLL;
            event.scroll_x = command->x;
            event.scroll_y = command->y;
            deliver(script, &event);
            break;
        case CMD_PAD_CONNECT:
        case CMD_PAD_DISCONNECT: {
            wgf_platform_priv_gamepad_t *pad = &script->pads[command->pad];
            memset(pad, 0, sizeof(*pad));
            pad->connected = command->kind == CMD_PAD_CONNECT;
            if (pad->connected) {
                wgf_core_priv_format(pad->name, sizeof(pad->name), "%s", script->real ? "wgf_autopilot" : "wgf_replay");
            }
            pads_changed(script, command->pad);
            break;
        }
        case CMD_PAD_DOWN:
        case CMD_PAD_UP:
            script->pads[command->pad].buttons[command->code] = command->kind == CMD_PAD_DOWN;
            pads_changed(script, command->pad);
            break;
        case CMD_PAD_AXIS:
            script->pads[command->pad].axes[command->code] = command->x;
            pads_changed(script, command->pad);
            break;
        case CMD_TOUCH_DOWN:
        case CMD_TOUCH_MOVE:
        case CMD_TOUCH_UP:
            event.type = command->kind == CMD_TOUCH_DOWN   ? SAPP_EVENTTYPE_TOUCHES_BEGAN
                         : command->kind == CMD_TOUCH_MOVE ? SAPP_EVENTTYPE_TOUCHES_MOVED
                                                           : SAPP_EVENTTYPE_TOUCHES_ENDED;
            event.num_touches = 1;
            event.touches[0].identifier = FINGER_ID + (uintptr_t)command->code;
            event.touches[0].pos_x = to.offset_x + command->x * to.scale_x;
            event.touches[0].pos_y = to.offset_y + command->y * to.scale_y;
            event.touches[0].changed = true;
            deliver(script, &event);
            break;
        case CMD_ROTATE: wgf_platform_priv_rotate(); break;
        default:
            break;
    }
}

static bool holds(op_t op, double got, double want)
{
    switch (op) {
        case OP_EQ: return got == want;
        case OP_NE: return got != want;
        case OP_LT: return got < want;
        case OP_LE: return got <= want;
        case OP_GT: return got > want;
        default: return got >= want;
    }
}

/* Whether an expect's or a wait's probe holds: its number, or its text (== or != alone). */
/* The number an expect or a wait reads: the probe's, or for `core.loading`, which the
 * autopilot answers itself in every application, the loads in flight. False for a probe not set. */
static bool number_of(const char *name, double *value)
{
    if (strcmp(name, "core.loading") == 0) {
        *value = (double)wgf_core_priv_load_get_pending_count();
        return true;
    }
    *value = wgf_probe_get_value(name);
    return wgf_probe_has_value(name);
}

static bool probe_holds(const command_t *command)
{
    double value;
    if (command->want != NULL) {
        const bool same = strcmp(wgf_probe_get_text(command->text), command->want) == 0;
        return wgf_probe_has_value(command->text) && (command->op == OP_EQ ? same : !same);
    }
    return number_of(command->text, &value) && holds(command->op, value, command->value);
}

static void check(const command_t *command)
{
    double got;
    const bool set = number_of(command->text, &got);
    autopilot.expectations++;
    if (command->want != NULL) {
        if (!probe_holds(command)) {
            wgf_log_error("wgf_autopilot: FAIL at frame %ld (line %d): expect %s %s \"%s\": it is \"%s\"",
                          command->frame, command->line, command->text, ops[command->op], command->want,
                          wgf_probe_get_text(command->text));
            autopilot.failures++;
        }
        return;
    }
    if (!set || !holds(command->op, got, command->value)) {
        wgf_log_error("wgf_autopilot: FAIL at frame %ld (line %d): expect %s %s %g: %s %s %g", command->frame,
                      command->line, command->text, ops[command->op], command->value, command->text,
                      set ? "is" : "was never set, read as", got);
        autopilot.failures++;
    }
}

/* The log's hook: an error the autopilot doesn't allow fails the run at its end. */
static void on_error(const char *text)
{
    int i;
    if (strncmp(text, "wgf_autopilot:", 14) == 0) return; /* its own: a failure counted already */
    for (i = 0; i < autopilot.script.allowed_count; i++) {
        if (strstr(text, autopilot.script.allowed[i]) != NULL) return;
    }
    if (autopilot.errors++ == 0) {
        wgf_core_priv_format(autopilot.first_error, sizeof(autopilot.first_error), "%s", text);
    }
}

static void finish(long frames)
{
    wgf_core_priv_log_set_error_hook(NULL);
    if (autopilot.errors > 0) {
        wgf_log_error("wgf_autopilot: FAIL: %d error%s logged, the first: %s", autopilot.errors,
                      autopilot.errors == 1 ? " was" : "s were", autopilot.first_error);
    }
    autopilot.ended = true;
    autopilot.passed = autopilot.failures == 0 && autopilot.errors == 0;
    autopilot.failed = !autopilot.passed;
    wgf_log_format(autopilot.passed ? WGF_LOG_LEVEL_INFO : WGF_LOG_LEVEL_ERROR, WGF_LOG_FILE, __LINE__,
                   "wgf_autopilot: %s (%d of %d expectations failed, %ld frames)", autopilot.passed ? "PASS" : "FAIL",
                   autopilot.failures, autopilot.expectations, frames);
}

bool wgf_app_priv_autopilot_start_text(const char *text)
{
    clear();
    if (text == NULL || !parse(&autopilot.script, text, "wgf_autopilot")) {
        wgf_log_error("wgf_autopilot: can't run the autopilot; quitting");
        autopilot.failed = true;
        wgf_platform_priv_request_quit();
        return false;
    }
    autopilot.script.real = true;
    if (autopilot.script.seeded) wgf_rng_set_seed(WGF_RNG_GLOBAL, autopilot.script.seed);
    autopilot.running = true;
    wgf_core_priv_log_set_error_hook(on_error);
    wgf_log_info("wgf_autopilot: %d commands%s", autopilot.script.count,
                 autopilot.script.end_frame >= 0 ? "" : ", no end");
    return true;
}

bool wgf_app_enable_autopilot(void)
{
    static const wgf_app_priv_autopilot_t hooks = {wgf_app_priv_autopilot_start, wgf_app_priv_autopilot_begin_frame,
                                                   wgf_app_priv_autopilot_end_frame, wgf_app_priv_autopilot_stop};
    if (wgf_app_is_running()) return false;
    wgf_app_priv_set_autopilot(&hooks);
    return true;
}

bool wgf_app_priv_autopilot_start(void)
{
    bool named = false;
    char *text = wgf_app_priv_autopilot_read_source(&named);
    bool started = false;
    clear();
    if (text != NULL) {
        started = wgf_app_priv_autopilot_start_text(text);
        free(text);
    } else if (named) {
        wgf_log_error("wgf_autopilot: can't run the autopilot; quitting");
        autopilot.failed = true;
        wgf_platform_priv_request_quit();
    }
    return started;
}

bool wgf_app_priv_autopilot_is_running(void)
{
    return autopilot.running;
}

/* The inputs due by `frame` not yet played; a replay's (which doesn't read anything else) passed
 * for good. */
static void play_inputs(wgf_app_priv_script_t *script, long frame)
{
    int i;
    for (i = script->next; i < script->count && script->commands[i].frame <= frame; i++) {
        command_t *command = &script->commands[i];
        if (!command->done && command->kind < CMD_EXPECT) {
            play_input(script, command);
            command->done = true;
        }
    }
    if (!script->real) script->next = i;
}

void wgf_app_priv_autopilot_begin_frame(long frame)
{
    if (!autopilot.running) return;
    play_inputs(&autopilot.script, frame - autopilot.shift); /* the autopilot's frame */
    /* which way up, for an autopilot to expect on: a rotate's turn, and whether the device is
       held the way the game is made for (wgf_presentation_is_orientation_correct) */
    wgf_probe_set_text("window.orientation",
                       wgf_window_get_orientation() == WGF_WINDOW_ORIENTATION_PORTRAIT ? "portrait" : "landscape");
    wgf_probe_set_value("window.orientation_correct", wgf_platform_priv_is_turned() ? 0.0 : 1.0);
}

/* Each part's state that has one, as text (wgf_core_part_priv.h's dump), logged a line
 * at a time, each line "wgf_autopilot: DUMP <part>| <line>", between a BEGIN and an END. */
static void dump(long frame)
{
    const wgf_core_priv_part_t *part;
    for (part = wgf_core_priv_part_list(); part != NULL; part = part->next) {
        const char *text = part->dump != NULL ? part->dump() : NULL, *line;
        if (text == NULL) continue;
        wgf_log_info("wgf_autopilot: DUMP %s BEGIN at frame %ld", part->name, frame);
        for (line = text; *line != '\0';) {
            const char *end = strchr(line, '\n');
            const int length = end != NULL ? (int)(end - line) : (int)strlen(line);
            wgf_log_info("wgf_autopilot: DUMP %s| %.*s", part->name, length, line);
            line += length + (end != NULL ? 1 : 0);
        }
        wgf_log_info("wgf_autopilot: DUMP %s END", part->name);
    }
}

/* A wait at the autopilot's frame: true once its probe holds, so the autopilot goes on;
 * false while it doesn't, so the autopilot stays at this frame for the application's next
 * one; past WAIT_SECONDS of real time (or its own, `within`), it fails and the autopilot
 * goes on. */
static bool waited(const command_t *command)
{
    const double now = wgf_time_get_seconds();
    const double longest = command->within > 0.0 ? command->within : WAIT_SECONDS;
    const bool met = probe_holds(command);
    if (!met && autopilot.waiting < 0.0) autopilot.waiting = now;
    if (!met && now - autopilot.waiting <= longest) {
        autopilot.shift++; /* this autopilot frame again, for the application's next */
        return false;
    }
    if (!met) {
        wgf_log_error("wgf_autopilot: FAIL at line %d: wait timed out", command->line);
        autopilot.failures++;
    }
    autopilot.waiting = -1.0;
    return true;
}

void wgf_app_priv_autopilot_end_frame(long program_frame)
{
    const long frame = program_frame - autopilot.shift; /* the autopilot's frame */
    wgf_app_priv_script_t *script = &autopilot.script;
    if (!autopilot.running) return;
    while (script->next < script->count && script->commands[script->next].frame <= frame) {
        command_t *command = &script->commands[script->next];
        if (command->done) {
            script->next++;
            continue;
        }
        if (command->kind == CMD_WAIT && !waited(command)) return; /* the rest of the frame waits too */
        command->done = true;
        script->next++;
        switch (command->kind) {
            case CMD_EXPECT: check(command); break;
            case CMD_LOG: wgf_log_info("wgf_autopilot: %s", command->text); break;
            case CMD_SCREENSHOT: wgf_log_info("wgf_autopilot: SCREENSHOT %s", command->text); break;
            case CMD_DUMP: dump(frame); break;
            case CMD_END:
                finish(program_frame + 1);
                autopilot.running = false;
                wgf_platform_priv_request_quit();
                return;
            default: break; /* inputs are played before the frame */
        }
    }
}

bool wgf_app_priv_autopilot_stop(long frames)
{
    if (autopilot.running && autopilot.script.end_frame >= 0) {
        wgf_log_error("wgf_autopilot: FAIL: the application quit at frame %ld, before the end at %ld",
                      frames, autopilot.script.end_frame);
        autopilot.failures++;
        finish(frames);
    } else if (autopilot.running) {
        finish(frames); /* no end: the application decided when */
    }
    autopilot.running = false;
    return autopilot.failed;
}

int wgf_app_priv_autopilot_get_failures(void)
{
    return autopilot.failures;
}

bool wgf_app_priv_autopilot_has_passed(void)
{
    return autopilot.ended && autopilot.passed;
}

/* ---- scripts: an autopilot's inputs, played by a replay ---------------------- */

wgf_app_priv_script_t *wgf_app_priv_script_parse(const char *text, const char *who)
{
    wgf_app_priv_script_t *script = (wgf_app_priv_script_t *)calloc(1, sizeof(*script));
    if (script == NULL) {
        wgf_log_error("%s: out of memory", who);
        return NULL;
    }
    if (text == NULL) wgf_log_error("%s: no text", who);
    if (text == NULL || !parse(script, text, who)) {
        free(script);
        return NULL;
    }
    return script;
}

void wgf_app_priv_script_destroy(wgf_app_priv_script_t *script)
{
    if (script == NULL) return;
    clear_script(script);
    free(script);
}

long wgf_app_priv_script_get_length(const wgf_app_priv_script_t *script)
{
    return (script->end_frame >= 0 ? script->end_frame : script->last_frame) + 1;
}

void wgf_app_priv_script_play(wgf_app_priv_script_t *script, long frame)
{
    play_inputs(script, frame);
}

const wgf_platform_priv_gamepad_t *wgf_app_priv_script_get_pads(const wgf_app_priv_script_t *script)
{
    return script->pads;
}
