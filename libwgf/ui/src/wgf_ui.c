#include "wgf_ui.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clay.h"
#include "render/wgf_gfx_render_priv.h"
#include "text/wgf_gfx_font_priv.h"
#include "wgf_core_handle_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_draw.h"
#include "wgf_gamepad.h"
#include "wgf_input.h"
#include "wgf_keyboard.h"
#include "wgf_log.h"
#include "wgf_probe.h"
#include "wgf_mouse.h"
#include "wgf_platform_priv.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_text_buffer.h"
#include "wgf_ui_popup_priv.h"
#include "wgf_ui_priv.h"
#include "wgf_ui_scroll_priv.h"
#include "wgf_ui_skin_priv.h"
#include "wgf_ui_target_priv.h"
#include "wgf_ui_text_priv.h"
#include "wgf_window.h"
#include "wgf_core_format_priv.h"

/* The ui module: Clay lays out and hit-tests, this file describes each frame's UI to it,
 * answers widgets from the input, moves the focus, and draws Clay's commands through
 * gfx's immediate mode (wgf_draw.h). Clay's state is one context in one arena, made by
 * the first wgf_ui_begin and freed at gfx's stop.
 *
 * A widget's look is a piece: a record of the frame's that its Clay element carries (as
 * its custom data), drawn by the function the widget provided it, so drawing calls only what
 * the application's widgets require. Its parts are drawn from their skins when the application set
 * any (wgf_ui_skin.c, reached through its hooks), else in the style's colors. */

#define ID_MAX 64       /* an id's bytes, with its NUL */
#define DEPTH_MAX 64    /* boxes inside boxes */
#define FIXED_MAX 64 /* the FIXED boxes a frame checks, and those warned of (debug builds) */
#define PLACED_Z 1      /* a box placed at a point (wgf_ui_set_position): over the laid-out boxes */
#define MODAL_Z 1000
#define ELEMENTS_FIRST 128 /* a layout's elements at first: grown as a frame outgrows them */
#define WORDS_FIRST 512    /* Clay's cache of measured words at first, likewise */
#define TEXT_BLOCK 16384
#define STYLE_COLORS 15 /* wgf_ui_color_t's */
#define STYLE_VALUES 17 /* wgf_ui_value_t's */
#define WIDGETS 16      /* wgf_ui_widget_t's */
#define CHOICES_MAX 32  /* a tab row's, a choice's, a combo's labels */

enum { KIND_ROOT, KIND_BOX, KIND_PANEL, KIND_GROUP, KIND_GRID, KIND_SCROLL, KIND_MODAL };

/* The arrows a focused widget retains for itself, not the focus's. */
enum { ARROWS_NONE, ARROWS_ACROSS, ARROWS_DOWN, ARROWS_ALL };

/* A widget's look this frame (see the top). widget is -1 for an image's, which a skin or
 * text offset doesn't reach. */
typedef struct piece_t piece_t;
typedef void (*piece_draw_t)(const piece_t *piece, Clay_BoundingBox box);
struct piece_t {
    piece_draw_t draw;
    int widget, state;
    bool on;     /* a checkbox checked, a list's item chosen, a scroll bar down */
    float value; /* a progress bar's or slider's, 0 to 1; how far a scroll bar's thumb is along */
    float size;  /* a scroll bar's share in view, 0 to 1 */
    wgf_texture_t texture, pressed;
    const wgf_ui_priv_field_t *field; /* a text field's: drawn as it is at the frame's end */
    const char *placeholder;          /* the frame's copy; NULL for none */
    bool masked, invalid, focused;
};

typedef struct focusable_t {
    char id[ID_MAX];
    uint32_t element; /* its Clay id: where it was laid out, for the arrows */
    int arrows;
} focusable_t;

/* A grid's columns, retained from one frame's layout for the next frame's cells. */
enum { GRIDS_MAX = 16, GRID_COLUMNS_MAX = 8 };
typedef struct grid_t {
    uint32_t id;      /* the grid's element */
    int columns;
    int count;        /* its children this frame */
    bool seen;        /* begun this frame */
    bool measured;    /* widths contains the last layout's */
    float widths[GRID_COLUMNS_MAX]; /* each column's widest child */
} grid_t;

/* A text view's lines, as its buffer was last broken into them: retained until the buffer's version,
 * the width it wraps to, its text's size, or the font changes, and the view until the UI stops. */
typedef struct text_view_t {
    char id[64];
    unsigned buffer;        /* wgf_text_buffer_t */
    int version;            /* the buffer's, as broken */
    float wrap;             /* the width it was wrapped to */
    float size;             /* its text's size */
    uint16_t font;          /* font_key()'s, as broken */
    int count, capacity;    /* its lines */
    int *starts, *lengths;  /* each line's bytes in the buffer's text */
} text_view_t;

typedef struct level_t level_t;
struct level_t {
    int kind;
    bool configured; /* Clay informed of its declaration: no more changes to it */
    bool solid;      /* drawn: the pointer over it is the UI's */
    Clay_ElementDeclaration declaration;
    void (*before_child)(level_t *level); /* a grid's: the row its next child goes in */
    int columns, count;                   /* a grid's columns, and its children so far */
    bool row_open;                        /* a grid's row is open in Clay */
    bool cell_open;                       /* a grid's cell is open in Clay: two elements */
    uint32_t grid_id;                     /* a grid's own element, which its cells' ids are made from */
    int grid;                             /* a grid's record among ui.here.grids, -1 when it doesn't have one */
    void (*close)(level_t *level);        /* a scroll area's or a modal's own close */
    Clay_ElementId window, bars[2];       /* a scroll area's window, and its bars across and down */
    int first_focusable;                  /* a scroll area's: the frame's first widget in it */
    int area;                             /* its record among the frame's areas, -1 none */
    bool shown[2];                        /* its bars shown */
    int bar_states[2];
    float thumbs[2][2]; /* each bar's share in view and how far its thumb is along, 0 to 1 */
    float offset[2];    /* how far it is scrolled, as it is laid out this frame */
    bool stretch;       /* its children stretched across it: a row's to its height (wgf_ui_set_stretch) */
    bool fixed;         /* FIXED across or down: its children checked against it (debug builds) */
};

/* The frame's copies of the text and ids given, which Clay points at until it draws:
 * blocks that never move, retained for the next frame and reused. */
typedef struct text_block_t {
    struct text_block_t *next;
    size_t size, used;
    char bytes[];
} text_block_t;

/* What a UI retains from frame to frame: the screen's, and each render target's own
 * (wgf_ui_begin_target), swapped into ui.here while it is begun. */
typedef struct surface_t {
    Clay_Context *clay; /* its layout, and the last frame's */
    void *memory;       /* Clay's */
    int elements, words; /* what Clay's arena contains: grown as a frame outgrows it */
    int grow_elements;   /* above `elements`: remade that big as the next frame begins */
    bool grow_words;     /* Clay's other capacities ran out: remade twice as big */
    float clock;        /* seconds of the frames it was begun in: a tooltip's wait */
    char focus[ID_MAX];
    bool focus_visible; /* moved by keys or pads: drawn */
    bool focus_seen;    /* the focused button was given this frame */
    bool focus_fresh;   /* given by wgf_ui_set_focus since the last end */
    char pressed[ID_MAX]; /* the button a press of the pointer started on */
    wgf_ui_priv_popups_t popups; /* the popup layer's: an open dropdown, a modal, a tooltip's wait */
    wgf_ui_priv_scroll_t scroll;
    grid_t grids[GRIDS_MAX];
} surface_t;

static struct {
    surface_t here; /* the UI begun's: the screen's, but while a target's is begun */
    /* a target's UI begun (wgf_ui_begin_target): its texture, the pointer given it, and what
       ends it, set by the target's file alone; 0 and NULL for the screen's */
    wgf_texture_t target;
    bool target_pointed;
    float target_x, target_y;
    void (*target_end)(void);
    void (*targets_stop)(void); /* the targets' UIs let go of as the UI stops */
    int element_count; /* the elements this frame opened in Clay */
    /* scrolling's, set by the first scroll area: a layout grown preserves where each was */
    void (*read_offsets)(void);
    void (*keep_offsets)(void);
    bool clay_full;    /* Clay ran out of a capacity this frame */
    bool started; /* the part installed, Clay's context made */
    bool begun;   /* between wgf_ui_begin and wgf_ui_end */
    bool ended;   /* wgf_ui_end ran this frame */
    bool captured; /* the UI set the captures, to let go of */
    level_t levels[DEPTH_MAX];
    int depth;
    void (*measure_grids)(void); /* set by the first grid, so only an application with a grid links it */
    text_view_t *views; /* the text views' lines */
    int view_count, view_capacity;
    text_block_t *blocks, *block;

    /* this frame's answers, from the input as the UI began */
    float pointer_x, pointer_y;
    float origin_x, origin_y; /* the visible area's top left: the UI lays out from it (wgf_presentation.h) */
    float width, height;      /* the visible area's size: the layout's */
    Clay_Padding safe;        /* what of each edge a phone's notch and corners cover: the root's padding */
    bool pointer_down, pointer_pressed, pointer_released;
    struct {
        bool activate, cancel, tab_next, tab_previous;
        bool up, down, left, right;                 /* pressed: the focus's */
        bool more_up, more_down, more_left, more_right; /* pressed or repeating: a slider's */
        bool page_up, page_down;                        /* pressed or repeating */
    } keys;
    bool disabled; /* the widgets given now are */
    bool invalid;  /* the text fields given now are */
    bool hovering; /* the pointer is over a widget that answers it (an image button's art) */
    float fade; /* 1 less the whole UI's alpha (wgf_ui_set_alpha): 0, drawn as given, until set */

    struct { /* the widget given last: a tooltip's */
        char id[ID_MAX];
        uint32_t element;
        bool over;
        bool activated; /* this frame: wgf_ui_is_activated's */
    } last;
    struct { /* a focused text field's: the on-screen keyboard wanted, its caret there */
        bool wanted;
        float x, y, height;
    } typing;


    focusable_t *focusables; /* this frame's, in order: the focus moves through them */
    int focusable_count, focusable_capacity;
    piece_t *pieces; /* this frame's looks */
    int piece_count, piece_capacity;
    uint32_t *solids; /* this frame's drawn boxes, panels, and buttons, by Clay id */
    int solid_count, solid_capacity;
    char *scratch; /* text NUL-terminated for measuring and drawing */
    size_t scratch_size;

    wgf_color_t colors[STYLE_COLORS];
    float values[STYLE_VALUES];
    wgf_font_t font;
    unsigned char fill[WIDGETS], from[WIDGETS]; /* a progress bar's and slider's wgf_ui_fill_t, wgf_ui_from_t */
    unsigned char align[WIDGETS][2];            /* where a face's text sits, across and down: wgf_ui_align_t */
    int stretching; /* the next element configured is a stretching box's child: 1 its height, 2 its width */
    float lines[8][2];                          /* the last frame's first lines of text, where drawn (tests) */
    int line_count;
#ifndef NDEBUG
    uint32_t fixed_boxes[FIXED_MAX]; /* this frame's FIXED boxes, by Clay id: checked once laid out */
    int fixed_count;
    uint32_t spilled[FIXED_MAX]; /* those warned of, once each */
    int spilled_count;
#endif
} ui;

/* The skins' hooks, set by their first call (wgf_ui_skin_priv.h); NULL draws in colors. */
static const wgf_ui_priv_skins_t *skins;

void wgf_ui_priv_set_skins(const wgf_ui_priv_skins_t *hooks)
{
    skins = hooks;
}

/* The popup layer's hooks, set by the first dropdown, modal, or tooltip (wgf_ui_popup_priv.h);
 * NULL with none. */
static const wgf_ui_priv_popup_hooks_t *popup_hooks;

void wgf_ui_priv_set_popup_hooks(const wgf_ui_priv_popup_hooks_t *hooks)
{
    popup_hooks = hooks;
}

/* The text fields' hooks, set by the first (wgf_ui_text_priv.h); NULL with none. */
static const wgf_ui_priv_text_hooks_t *text_hooks;

void wgf_ui_priv_set_text_hooks(const wgf_ui_priv_text_hooks_t *hooks)
{
    text_hooks = hooks;
}

static const wgf_color_t default_colors[STYLE_COLORS] = {
    0xE6E9F0FFu, /* text */
    0x1A1E28E6u, /* panel */
    0x2E3546FFu, /* button */
    0x3F4860FFu, /* hovered */
    0x232836FFu, /* pressed */
    0xF2F4F8FFu, /* button text */
    0xFFD040FFu, /* focus */
    0x2E3546FFu, /* bar: a button's color */
    0x5AA0E6FFu, /* bar fill */
    0x3F4860FFu, /* separator */
    0xF2F4F8FFu, /* handle */
    0x2A3040FAu, /* popup */
    0x00000099u, /* dim */
    0xE65A5AFFu, /* invalid */
    0x5AA0E666u, /* selection: the bar fill's, see-through */
};
static const float default_values[STYLE_VALUES] = {20.0f, 24.0f, 12.0f, 8.0f, 24.0f, 200.0f, 3.0f,  300.0f,
                                                   12.0f, 24.0f, 200.0f, 8.0f, 20.0f, 2.0f, 96.0f,  10.0f,
                                                   0.0f};

/* ---- the style ---------------------------------------------------------------------- */

static void style_defaults(void)
{
    int i;
    memcpy(ui.colors, default_colors, sizeof(ui.colors));
    memcpy(ui.values, default_values, sizeof(ui.values));
    for (i = 0; i < WIDGETS; i++) ui.align[i][0] = ui.align[i][1] = WGF_UI_ALIGN_CENTER;
}

static bool style_set;

static void style_ready(void)
{
    if (!style_set) {
        style_defaults();
        style_set = true;
    }
}

bool wgf_ui_set_style_color(wgf_ui_color_t which, wgf_color_t color)
{
    style_ready();
    if ((int)which < 0 || (int)which >= STYLE_COLORS) return false;
    ui.colors[which] = color;
    return true;
}

wgf_color_t wgf_ui_get_style_color(wgf_ui_color_t which)
{
    style_ready();
    return (int)which >= 0 && (int)which < STYLE_COLORS ? ui.colors[which] : 0;
}

bool wgf_ui_set_style_value(wgf_ui_value_t which, float value)
{
    style_ready();
    if ((int)which < 0 || (int)which >= STYLE_VALUES || !(value >= 0.0f) || !isfinite(value)) return false;
    ui.values[which] = value;
    return true;
}

float wgf_ui_get_style_value(wgf_ui_value_t which)
{
    style_ready();
    return (int)which >= 0 && (int)which < STYLE_VALUES ? ui.values[which] : 0.0f;
}

bool wgf_ui_set_style_font(wgf_font_t font)
{
    if (font != 0 && (WGF_CORE_PRIV_HANDLE_KIND(font) != WGF_CORE_PRIV_HANDLE_KIND_FONT ||
                      wgf_resource_get_status(font) == WGF_RESOURCE_STATUS_NONE))
        return false;
    if (font != 0) wgf_gfx_priv_font_retain(font); /* before the release, in case it is the same */
    if (ui.font != 0) wgf_core_priv_resource_release(ui.font);
    ui.font = font;
    return true;
}

wgf_font_t wgf_ui_get_style_font(void)
{
    return ui.font;
}

void wgf_ui_reset_style(void)
{
    style_defaults();
    style_set = true;
    wgf_ui_set_style_font(0);
    memset(ui.fill, 0, sizeof(ui.fill));
    memset(ui.from, 0, sizeof(ui.from));
    if (skins != NULL) skins->reset();
}

static bool fills(wgf_ui_widget_t widget)
{
    return widget == WGF_UI_WIDGET_PROGRESS || widget == WGF_UI_WIDGET_SLIDER;
}

bool wgf_ui_set_fill(wgf_ui_widget_t widget, wgf_ui_fill_t fill, wgf_ui_from_t from)
{
    if (!fills(widget) || (int)fill < 0 || (int)fill > 1 || (int)from < 0 || (int)from > 3) return false;
    ui.fill[widget] = (unsigned char)fill;
    ui.from[widget] = (unsigned char)from;
    return true;
}

wgf_ui_fill_t wgf_ui_get_fill(wgf_ui_widget_t widget)
{
    return fills(widget) ? (wgf_ui_fill_t)ui.fill[widget] : WGF_UI_FILL_STRETCHED;
}

wgf_ui_from_t wgf_ui_get_fill_from(wgf_ui_widget_t widget)
{
    return fills(widget) ? (wgf_ui_from_t)ui.from[widget] : WGF_UI_FROM_LEFT;
}

bool wgf_ui_set_text_align(wgf_ui_widget_t widget, wgf_ui_align_t x, wgf_ui_align_t y)
{
    style_ready();
    if ((int)widget < 0 || (int)widget >= WIDGETS || (int)x < 0 || (int)x > 2 || (int)y < 0 || (int)y > 2) {
        return false;
    }
    ui.align[widget][0] = (unsigned char)x;
    ui.align[widget][1] = (unsigned char)y;
    return true;
}

wgf_ui_align_t wgf_ui_get_text_align_x(wgf_ui_widget_t widget)
{
    style_ready();
    return (int)widget >= 0 && (int)widget < WIDGETS ? (wgf_ui_align_t)ui.align[widget][0] : WGF_UI_ALIGN_CENTER;
}

wgf_ui_align_t wgf_ui_get_text_align_y(wgf_ui_widget_t widget)
{
    style_ready();
    return (int)widget >= 0 && (int)widget < WIDGETS ? (wgf_ui_align_t)ui.align[widget][1] : WGF_UI_ALIGN_CENTER;
}

/* Whether the widget's track runs across (its fill from the left or right), else up and down. */
static bool across(int widget)
{
    return ui.from[widget] == WGF_UI_FROM_LEFT || ui.from[widget] == WGF_UI_FROM_RIGHT;
}

/* ---- the focus ---------------------------------------------------------------------- */

bool wgf_ui_set_focus(const char *id)
{
    if (id == NULL) id = "";
    if (strlen(id) >= ID_MAX) return false;
    wgf_core_priv_format(ui.here.focus, sizeof(ui.here.focus), "%s", id);
    ui.here.focus_visible = id[0] != '\0';
    ui.here.focus_fresh = true;
    ui.here.scroll.reveal_next = true;
    return true;
}

const char *wgf_ui_get_focus(void)
{
    return ui.here.focus;
}

/* ---- copies for Clay ---------------------------------------------------------------- */

/* `text`'s first `length` bytes retained until the next frame's begin, NUL after them. */
static const char *keep(const char *text, size_t length)
{
    text_block_t *block = ui.block;
    char *copy;
    while (block != NULL && block->size - block->used < length + 1) block = block->next;
    if (block == NULL) {
        const size_t size = length + 1 > TEXT_BLOCK ? length + 1 : TEXT_BLOCK;
        block = (text_block_t *)malloc(sizeof(text_block_t) + size);
        if (block == NULL) return NULL;
        block->size = size;
        block->used = 0;
        block->next = ui.blocks;
        ui.blocks = block;
    }
    ui.block = block;
    copy = block->bytes + block->used;
    memcpy(copy, text, length);
    copy[length] = '\0';
    block->used += length + 1;
    return copy;
}

static bool clay_string(const char *text, Clay_String *out)
{
    const size_t length = strlen(text);
    const char *copy = keep(text, length);
    if (copy == NULL) {
        wgf_log_error("wgf_ui: out of memory for the frame's text");
        return false;
    }
    out->isStaticallyAllocated = false;
    out->length = (int32_t)length;
    out->chars = copy;
    return true;
}

/* `slice` NUL-terminated, in the scratch buffer; NULL when out of memory. */
static const char *terminated(const char *chars, int32_t length)
{
    if (length < 0) length = 0;
    if ((size_t)length + 1 > ui.scratch_size) {
        const size_t size = (size_t)length + 1 > 256 ? (size_t)length + 1 : 256;
        char *grown = (char *)realloc(ui.scratch, size);
        if (grown == NULL) return NULL;
        ui.scratch = grown;
        ui.scratch_size = size;
    }
    memcpy(ui.scratch, chars, (size_t)length);
    ui.scratch[length] = '\0';
    return ui.scratch;
}

static bool add_focusable(const char *id, uint32_t element, int arrows)
{
    if (ui.focusable_count == ui.focusable_capacity) {
        const int capacity = ui.focusable_capacity > 0 ? ui.focusable_capacity * 2 : 16;
        focusable_t *grown = (focusable_t *)realloc(ui.focusables, sizeof(focusable_t) * (size_t)capacity);
        if (grown == NULL) return false;
        ui.focusables = grown;
        ui.focusable_capacity = capacity;
    }
    wgf_core_priv_format(ui.focusables[ui.focusable_count].id, ID_MAX, "%s", id);
    ui.focusables[ui.focusable_count].element = element;
    ui.focusables[ui.focusable_count++].arrows = arrows;
    return true;
}

/* A piece for the frame, as the custom data its element carries (its index plus one: NULL,
 * not drawing anything, when out of memory). */
static void *add_piece(piece_draw_t draw, int widget, int state)
{
    piece_t *piece;
    if (ui.piece_count == ui.piece_capacity) {
        const int capacity = ui.piece_capacity > 0 ? ui.piece_capacity * 2 : 32;
        piece_t *grown = (piece_t *)realloc(ui.pieces, sizeof(piece_t) * (size_t)capacity);
        if (grown == NULL) return NULL;
        ui.pieces = grown;
        ui.piece_capacity = capacity;
    }
    piece = &ui.pieces[ui.piece_count++];
    memset(piece, 0, sizeof(*piece));
    piece->draw = draw;
    piece->widget = widget;
    piece->state = state;
    return (void *)(intptr_t)ui.piece_count;
}

static piece_t *piece_at(void *data)
{
    const intptr_t index = (intptr_t)data - 1;
    return index >= 0 && index < ui.piece_count ? &ui.pieces[index] : NULL;
}

/* A face's children placed as its widget's text sits (wgf_ui_set_text_align). */
static void text_placed(Clay_ElementDeclaration *declaration, void *piece)
{
    static const Clay_LayoutAlignmentX xs[3] = {CLAY_ALIGN_X_LEFT, CLAY_ALIGN_X_CENTER, CLAY_ALIGN_X_RIGHT};
    static const Clay_LayoutAlignmentY ys[3] = {CLAY_ALIGN_Y_TOP, CLAY_ALIGN_Y_CENTER, CLAY_ALIGN_Y_BOTTOM};
    const piece_t *at = piece_at(piece);
    declaration->layout.childAlignment.x = xs[at != NULL ? ui.align[at->widget][0] : WGF_UI_ALIGN_CENTER];
    declaration->layout.childAlignment.y = ys[at != NULL ? ui.align[at->widget][1] : WGF_UI_ALIGN_CENTER];
}

static void add_solid(uint32_t id)
{
    if (ui.solid_count == ui.solid_capacity) {
        const int capacity = ui.solid_capacity > 0 ? ui.solid_capacity * 2 : 32;
        uint32_t *grown = (uint32_t *)realloc(ui.solids, sizeof(uint32_t) * (size_t)capacity);
        if (grown == NULL) return;
        ui.solids = grown;
        ui.solid_capacity = capacity;
    }
    ui.solids[ui.solid_count++] = id;
}

/* ---- Clay's hooks ------------------------------------------------------------------- */

static Clay_Dimensions measure(Clay_StringSlice text, Clay_TextElementConfig *config, void *user)
{
    const char *line = terminated(text.chars, text.length);
    wgf_vec2_t size;
    Clay_Dimensions out = {0.0f, 0.0f};
    (void)user;
    if (line == NULL) return out;
    size = wgf_font_measure(ui.font, line, (float)config->fontSize);
    out.width = size.x;
    out.height = size.y;
    return out;
}

static void on_error(Clay_ErrorData error)
{
    if (error.errorType == CLAY_ERROR_TYPE_ELEMENTS_CAPACITY_EXCEEDED ||
        error.errorType == CLAY_ERROR_TYPE_TEXT_MEASUREMENT_CAPACITY_EXCEEDED ||
        error.errorType == CLAY_ERROR_TYPE_HASH_MAP_CAPACITY_EXCEEDED) {
        ui.clay_full = true; /* the frame isn't drawn, and its layout grows: wgf_ui_end */
        return;
    }
    if (ui.clay_full || ui.element_count + 2 > ui.here.elements) return; /* outgrown: what follows from it */
    wgf_log_error("wgf_ui: %.*s", (int)error.errorText.length, error.errorText.chars);
}

/* Each element the UI opens in Clay, counted, so a frame that outgrows its layout reports by how
 * much. */
static void open_element(void)
{
    ui.element_count++;
    Clay__OpenElement();
}

static void open_element_with_id(Clay_ElementId id)
{
    ui.element_count++;
    Clay__OpenElementWithId(id);
}

static void open_text_element(Clay_String text, Clay_TextElementConfig config)
{
    ui.element_count++;
    Clay__OpenTextElement(text, config);
}

/* A Clay context for `elements` elements and `words` measured words, in an arena of its own
 * (`memory`, set); made current. The context current before retains its own counts. NULL out of
 * memory, logged as `who`. */
static Clay_Context *make_layout(int elements, int words, void **memory, const char *who)
{
    Clay_Context *was = Clay_GetCurrentContext();
    const int was_elements = was != NULL ? Clay_GetMaxElementCount() : 0;
    const int was_words = was != NULL ? Clay_GetMaxMeasureTextCacheWordCount() : 0;
    Clay_Dimensions dimensions = {1.0f, 1.0f};
    Clay_ErrorHandler handler;
    Clay_Context *made;
    uint32_t size;
    /* Clay sizes a context by the current one's counts (or its defaults with none) */
    Clay_SetMaxElementCount(elements);
    Clay_SetMaxMeasureTextCacheWordCount(words);
    size = Clay_MinMemorySize();
    *memory = malloc(size);
    if (*memory == NULL) {
        wgf_log_error("%s: out of memory (%u bytes for layout)", who, (unsigned)size);
        made = NULL;
    } else {
        handler.errorHandlerFunction = on_error;
        handler.userData = NULL;
        made = Clay_Initialize(Clay_CreateArenaWithCapacityAndMemory(size, *memory), dimensions, handler);
        Clay_SetMeasureTextFunction(measure, NULL);
    }
    if (was != NULL) { /* its counts as they were */
        Clay_SetCurrentContext(was);
        Clay_SetMaxElementCount(was_elements);
        Clay_SetMaxMeasureTextCacheWordCount(was_words);
        if (made != NULL) Clay_SetCurrentContext(made);
    }
    return made;
}

/* The UI begun's layout made as big as its last frame required, if that was more: a new context,
 * its last layout gone (what was under the pointer, for a frame), the old one let go of. */
static void grow_layout(void)
{
    surface_t *here = &ui.here;
    Clay_Context *old = here->clay, *grown;
    void *old_memory = here->memory, *memory;
    const int elements = here->grow_elements > here->elements ? here->grow_elements
                         : here->grow_words                    ? here->elements * 2
                                                               : here->elements;
    const int words = here->grow_words ? here->words * 2 : (elements * 4 > here->words ? elements * 4 : here->words);
    if (elements == here->elements && words == here->words) return;
    here->grow_elements = 0;
    here->grow_words = false;
    if (ui.read_offsets != NULL) ui.read_offsets(); /* from the old layout, as it is let go of */
    grown = make_layout(elements, words, &memory, "wgf_ui");
    if (grown == NULL) { /* retained as it is */
        Clay_SetCurrentContext(old);
        return;
    }
    free(old_memory);
    here->clay = grown;
    here->memory = memory;
    here->elements = elements;
    here->words = words;
    wgf_log_info("wgf_ui: its layout grown to %d elements and %d words", elements, words);
}

/* ---- the part ----------------------------------------------------------------------- */

static void let_go(void)
{
    if (ui.captured) {
        wgf_input_set_pointer_captured(false);
        wgf_input_set_keyboard_captured(false);
        ui.captured = false;
    }
}

/* After each frame: a frame that didn't describe a UI releases the pointer and keyboard, and
 * one that began without ending is reported. */
static void end_frame(void)
{
    if (ui.begun) {
        wgf_log_error("wgf_ui: wgf_ui_begin without wgf_ui_end in a frame: the UI wasn't drawn");
        ui.begun = false;
        ui.depth = 0;
        if (ui.target_end != NULL) ui.target_end(); /* a target's: the screen's UI back */
    }
    if (!ui.ended) {
        let_go();
        if (popup_hooks != NULL) popup_hooks->close(&ui.here.popups, ui.here.focus_fresh ? NULL : ui.here.focus);
        if (text_hooks != NULL) text_hooks->end(false, 0.0f, 0.0f, 0.0f);
    }
    ui.ended = false;
}

static void stop(void)
{
    text_block_t *block = ui.blocks;
    int i;
    let_go();
    if (ui.targets_stop != NULL) ui.targets_stop();
    while (block != NULL) {
        text_block_t *next = block->next;
        free(block);
        block = next;
    }
    /* the font may have gone with text, which stops first */
    if (ui.font != 0 && wgf_resource_get_status(ui.font) != WGF_RESOURCE_STATUS_NONE) {
        wgf_core_priv_resource_release(ui.font);
    }
    if (skins != NULL) skins->reset();
    if (text_hooks != NULL) text_hooks->stop();
    free(ui.here.memory);
    free(ui.focusables);
    free(ui.pieces);
    free(ui.solids);
    free(ui.here.scroll.areas);
    free(ui.here.scroll.before);
    free(ui.scratch);
    for (i = 0; i < ui.view_count; i++) {
        free(ui.views[i].starts);
        free(ui.views[i].lengths);
    }
    free(ui.views);
    wgf_platform_priv_input_set_ui_hit(0, NULL);
    memset(&ui, 0, sizeof(ui));
    style_set = false;
}

static wgf_core_priv_part_t part = {.name = "ui",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_UI,
                                    .end_frame = end_frame,
                                    .stop = stop};

static bool start(void)
{
    if (ui.started) return true;
    style_ready();
    ui.here.clay = make_layout(ELEMENTS_FIRST, WORDS_FIRST, &ui.here.memory, "wgf_ui");
    if (ui.here.clay == NULL) return false;
    ui.here.elements = ELEMENTS_FIRST;
    ui.here.words = WORDS_FIRST;
    ui.started = true;
    wgf_core_priv_part_install(&part);
    return true;
}

/* ---- describing ------------------------------------------------------------------- */

static Clay_Color clay_color(wgf_color_t color)
{
    Clay_Color out;
    out.r = (float)wgf_color_get_red(color);
    out.g = (float)wgf_color_get_green(color);
    out.b = (float)wgf_color_get_blue(color);
    out.a = (float)wgf_color_get_alpha(color);
    return out;
}

static wgf_color_t from_clay(Clay_Color color)
{
    return wgf_color_make((int)color.r, (int)color.g, (int)color.b, (int)color.a);
}

static uint16_t pixels(float value)
{
    return value <= 0.0f ? 0 : value >= 65535.0f ? 65535 : (uint16_t)(value + 0.5f);
}

static Clay_CornerRadius corners(float radius)
{
    Clay_CornerRadius out;
    out.topLeft = out.topRight = out.bottomLeft = out.bottomRight = radius;
    return out;
}

/* A color drawn in `state`: a disabled widget's at half its alpha. */
static wgf_color_t dim(wgf_color_t color, int state)
{
    return state == WGF_UI_STATE_DISABLED ? wgf_color_with_alpha(color, wgf_color_get_alpha(color) / 2) : color;
}

/* A color drawn at the whole UI's alpha (wgf_ui_set_alpha). */
static wgf_color_t faded(wgf_color_t color)
{
    if (ui.fade <= 0.0f) return color;
    return wgf_color_with_alpha(color, (int)((float)wgf_color_get_alpha(color) * (1.0f - ui.fade) + 0.5f));
}

bool wgf_ui_set_alpha(float alpha)
{
    if (!(alpha >= 0.0f) || !(alpha <= 1.0f)) return false;
    ui.fade = 1.0f - alpha;
    return true;
}

float wgf_ui_get_alpha(void)
{
    return 1.0f - ui.fade;
}

/* A stretching box's child's own declaration, sized to fill the box across (its height in a
 * row, its width in a column) where it would fit its content. Set by the first
 * wgf_ui_set_stretch, so an application that doesn't stretch anything doesn't link any of it. */
static void stretch_child(Clay_ElementDeclaration *declaration)
{
    Clay_SizingAxis *axis = ui.stretching == 1 ? &declaration->layout.sizing.height : &declaration->layout.sizing.width;
    if (axis->type == CLAY__SIZING_TYPE_FIT) {
        const float least = axis->size.minMax.min;
        memset(axis, 0, sizeof(*axis));
        axis->type = CLAY__SIZING_TYPE_GROW;
        axis->size.minMax.min = least;
    }
}

static void (*stretching_hook)(Clay_ElementDeclaration *declaration);

/* The open element's declaration passed to Clay: the first after a child of a stretching box is that
 * child's own, stretched. */
static void configure_element(Clay_ElementDeclaration *declaration)
{
    if (ui.stretching != 0) {
        if (stretching_hook != NULL) stretching_hook(declaration);
        ui.stretching = 0;
    }
    Clay__ConfigureOpenElement(*declaration);
}

/* The open level's declaration passed to Clay, before a child or its close. */

static void configure(void)
{
    level_t *level = &ui.levels[ui.depth - 1];
    if (level->configured) return;
    level->configured = true;
    configure_element(&level->declaration);
    if (level->solid) add_solid(Clay_GetOpenElementId());
#ifndef NDEBUG
    if (level->fixed && ui.fixed_count < FIXED_MAX) ui.fixed_boxes[ui.fixed_count++] = Clay_GetOpenElementId();
#endif
}

/* A child may go in the open level: false (logged) with no UI begun. A grid places it in
 * its row. */
static bool child(const char *what)
{
    level_t *level;
    if (!ui.begun) {
        wgf_log_error("wgf_ui: %s outside wgf_ui_begin and wgf_ui_end", what);
        return false;
    }
    configure();
    level = &ui.levels[ui.depth - 1];
    if (level->before_child != NULL) level->before_child(level);
    ui.stretching = !level->stretch ? 0 : level->declaration.layout.layoutDirection == CLAY_LEFT_TO_RIGHT ? 1 : 2;
    return true;
}

static void grid_close(level_t *grid, bool row);

/* A level's close in Clay: a grid's open cell and row first; a scroll area's its own. */
static void close_element(level_t *level)
{
    if (level->close != NULL) {
        level->close(level);
        return;
    }
    if (level->kind == KIND_GRID) grid_close(level, true);
    Clay__CloseElement();
}

static bool sizing(Clay_SizingAxis *axis, wgf_ui_sizing_t how, float value)
{
    if (!(value >= 0.0f) || !isfinite(value)) return false;
    memset(axis, 0, sizeof(*axis));
    switch (how) {
    case WGF_UI_SIZING_FIT:
        axis->type = CLAY__SIZING_TYPE_FIT;
        axis->size.minMax.min = value; /* the least it is: Godot's custom_minimum_size */
        break;
    case WGF_UI_SIZING_GROW: axis->type = CLAY__SIZING_TYPE_GROW; break;
    case WGF_UI_SIZING_FIXED:
        axis->type = CLAY__SIZING_TYPE_FIXED;
        axis->size.minMax.min = axis->size.minMax.max = value;
        break;
    case WGF_UI_SIZING_PERCENT:
        if (value > 1.0f) return false;
        axis->type = CLAY__SIZING_TYPE_PERCENT;
        axis->size.percent = value;
        break;
    default: return false;
    }
    return true;
}

static void fixed(Clay_ElementDeclaration *declaration, float width, float height)
{
    sizing(&declaration->layout.sizing.width, WGF_UI_SIZING_FIXED, width > 0.0f ? width : 0.0f);
    sizing(&declaration->layout.sizing.height, WGF_UI_SIZING_FIXED, height > 0.0f ? height : 0.0f);
}

static void draw_panel(const piece_t *piece, Clay_BoundingBox box);

/* A panel's layout (a group's, a modal's): padded, gapped, and rounded by the style, drawn
 * by `look` as `widget`; solid but for a group, an outline whose inside is the game's. */
static void panel_layout(level_t *level, int widget, piece_draw_t look)
{
    const uint16_t padding = pixels(ui.values[WGF_UI_VALUE_PADDING]);
    level->declaration.layout.padding.left = level->declaration.layout.padding.right = padding;
    level->declaration.layout.padding.top = level->declaration.layout.padding.bottom = padding;
    level->declaration.layout.childGap = pixels(ui.values[WGF_UI_VALUE_GAP]);
    level->declaration.cornerRadius = corners(ui.values[WGF_UI_VALUE_CORNER_RADIUS]);
    level->declaration.custom.customData = add_piece(look, widget, WGF_UI_STATE_NORMAL);
    level->solid = widget != WGF_UI_WIDGET_GROUP;
}

/* A box, panel, or group opened; `look` draws a panel's or group's (given by the call that
 * opens one, so only an application with groups links a group's drawing). */
static bool open_level(int kind, const char *id, wgf_ui_direction_t direction, piece_draw_t look)
{
    level_t *level;
    static const char *const names[] = {"", "wgf_ui_begin_box", "wgf_ui_begin_panel", "wgf_ui_begin_group",
                                        "wgf_ui_begin_grid"};
    if (!child(names[kind])) return false;
    if ((int)direction < 0 || (int)direction > 1) return false;
    if (ui.depth == DEPTH_MAX) {
        wgf_log_error("wgf_ui: more than %d boxes inside each other", DEPTH_MAX);
        return false;
    }
    if (id != NULL && id[0] != '\0') {
        Clay_String name;
        if (!clay_string(id, &name)) return false;
        open_element_with_id(Clay_GetElementId(name));
    } else {
        open_element();
    }
    level = &ui.levels[ui.depth++];
    memset(level, 0, sizeof(*level));
    level->kind = kind;
    level->declaration.layout.layoutDirection =
        direction == WGF_UI_DIRECTION_ROW ? CLAY_LEFT_TO_RIGHT : CLAY_TOP_TO_BOTTOM;
    if (kind == KIND_PANEL || kind == KIND_GROUP)
        panel_layout(level, kind == KIND_PANEL ? WGF_UI_WIDGET_PANEL : WGF_UI_WIDGET_GROUP, look);
    return true;
}

static bool close_level(int kind)
{
    if (!ui.begun || ui.depth <= 1 || ui.levels[ui.depth - 1].kind != kind) return false;
    configure();
    close_element(&ui.levels[ui.depth - 1]);
    ui.depth--;
    return true;
}

bool wgf_ui_begin_box(const char *id, wgf_ui_direction_t direction)
{
    return open_level(KIND_BOX, id, direction, NULL);
}

bool wgf_ui_end_box(void)
{
    return close_level(KIND_BOX);
}

/* The element that hugs a grid's child `index`, whose size after the layout is the child's own. */
static Clay_ElementId grid_cell_id(uint32_t grid_id, int index)
{
    static const Clay_String name = {.isStaticallyAllocated = true, .length = 4, .chars = "cell"};
    return Clay__HashStringWithOffset(name, (uint32_t)index, grid_id);
}

/* A grid's open cell and, with `row`, its open row, closed in Clay. */
static void grid_close(level_t *grid, bool row)
{
    if (grid->cell_open) {
        Clay__CloseElement();
        Clay__CloseElement();
        grid->cell_open = false;
    }
    if (row && grid->row_open) {
        Clay__CloseElement();
        grid->row_open = false;
    }
}

/* A grid's next child: a row of `columns` begun when the last is full, and a cell in it.
 *
 * A cell is two elements. The outer one is as wide as its column was in the last layout, and
 * as tall as its row, and places the child by the grid's alignment. The inner one hugs the
 * child, so the layout reports how wide the child is by itself (grids_measure). */
static void grid_cell(level_t *grid)
{
    Clay_ElementDeclaration row, cell;
    const int column = grid->count % grid->columns;
    grid_close(grid, column == 0);
    if (!grid->row_open) {
        memset(&row, 0, sizeof(row));
        row.layout.layoutDirection = CLAY_LEFT_TO_RIGHT;
        row.layout.childGap = grid->declaration.layout.childGap;
        open_element();
        configure_element(&row);
        grid->row_open = true;
    }
    memset(&cell, 0, sizeof(cell));
    cell.layout.childAlignment = grid->declaration.layout.childAlignment;
    cell.layout.sizing.height.type = CLAY__SIZING_TYPE_GROW;
    if (grid->grid >= 0 && ui.here.grids[grid->grid].measured && column < GRID_COLUMNS_MAX) {
        const float width = ui.here.grids[grid->grid].widths[column];
        cell.layout.sizing.width.type = CLAY__SIZING_TYPE_FIXED;
        cell.layout.sizing.width.size.minMax.min = cell.layout.sizing.width.size.minMax.max = width;
    }
    open_element();
    configure_element(&cell);
    memset(&cell, 0, sizeof(cell));
    open_element_with_id(grid_cell_id(grid->grid_id, grid->count));
    configure_element(&cell);
    grid->cell_open = true;
    grid->count++;
    if (grid->grid >= 0) ui.here.grids[grid->grid].count = grid->count;
}

/* The record of the grid whose element is `id`: last frame's, or a new one. -1 when the
 * frame has more grids than GRIDS_MAX, whose columns then don't line up. */
static int grid_record(uint32_t id, int columns)
{
    int i, free_at = -1;
    for (i = 0; i < GRIDS_MAX; i++) {
        grid_t *grid = &ui.here.grids[i];
        if (grid->id == id && grid->columns == columns && (grid->seen || grid->measured)) {
            grid->seen = true;
            return i;
        }
        if (free_at < 0 && !ui.here.grids[i].seen && !ui.here.grids[i].measured) free_at = i;
    }
    if (free_at < 0) return -1;
    memset(&ui.here.grids[free_at], 0, sizeof(ui.here.grids[free_at]));
    ui.here.grids[free_at].id = id;
    ui.here.grids[free_at].columns = columns;
    ui.here.grids[free_at].seen = true;
    return free_at;
}

/* After the layout: each of the frame's grids' columns measured, the widest child of each,
 * for the next frame's cells. A grid not in this frame is forgotten. */
static void grids_measure(void)
{
    int i, child, column;
    for (i = 0; i < GRIDS_MAX; i++) {
        grid_t *grid = &ui.here.grids[i];
        if (!grid->seen) {
            grid->measured = false;
            continue;
        }
        for (column = 0; column < GRID_COLUMNS_MAX; column++) grid->widths[column] = 0.0f;
        for (child = 0; child < grid->count; child++) {
            const Clay_ElementData data = Clay_GetElementData(grid_cell_id(grid->id, child));
            column = child % grid->columns;
            if (data.found && column < GRID_COLUMNS_MAX && data.boundingBox.width > grid->widths[column])
                grid->widths[column] = data.boundingBox.width;
        }
        grid->measured = true;
        grid->seen = false;
    }
}

bool wgf_ui_begin_grid(const char *id, int columns)
{
    level_t *grid;
    if (columns < 1 || !open_level(KIND_GRID, id, WGF_UI_DIRECTION_COLUMN, NULL)) return false;
    grid = &ui.levels[ui.depth - 1];
    grid->declaration.layout.childGap = pixels(ui.values[WGF_UI_VALUE_GAP]);
    grid->columns = columns;
    grid->grid_id = Clay_GetOpenElementId();
    grid->grid = grid_record(grid->grid_id, columns);
    grid->before_child = grid_cell;
    ui.measure_grids = grids_measure;
    return true;
}

bool wgf_ui_end_grid(void)
{
    return close_level(KIND_GRID);
}

bool wgf_ui_begin_panel(const char *id)
{
    return open_level(KIND_PANEL, id, WGF_UI_DIRECTION_COLUMN, draw_panel);
}

bool wgf_ui_end_panel(void)
{
    return close_level(KIND_PANEL);
}

/* The open level, still to be passed to Clay: one of the application's, not the screen. */
static level_t *settable(void)
{
    level_t *level;
    if (!ui.begun || ui.depth <= 1) return NULL;
    level = &ui.levels[ui.depth - 1];
    return level->configured ? NULL : level;
}

bool wgf_ui_set_width(wgf_ui_sizing_t how, float value)
{
    level_t *level = settable();
    Clay_SizingAxis axis;
    if (level == NULL || level->kind == KIND_SCROLL || !sizing(&axis, how, value)) return false;
    level->declaration.layout.sizing.width = axis;
    level->fixed = level->fixed || how == WGF_UI_SIZING_FIXED;
    return true;
}

bool wgf_ui_set_height(wgf_ui_sizing_t how, float value)
{
    level_t *level = settable();
    Clay_SizingAxis axis;
    if (level == NULL || level->kind == KIND_SCROLL || !sizing(&axis, how, value)) return false;
    level->declaration.layout.sizing.height = axis;
    level->fixed = level->fixed || how == WGF_UI_SIZING_FIXED;
    return true;
}

bool wgf_ui_set_padding(float x, float y)
{
    level_t *level = settable();
    if (level == NULL || !(x >= 0.0f) || !(y >= 0.0f) || !isfinite(x) || !isfinite(y)) return false;
    level->declaration.layout.padding.left = level->declaration.layout.padding.right = pixels(x);
    level->declaration.layout.padding.top = level->declaration.layout.padding.bottom = pixels(y);
    return true;
}

bool wgf_ui_set_gap(float gap)
{
    level_t *level = settable();
    if (level == NULL || !(gap >= 0.0f) || !isfinite(gap)) return false;
    level->declaration.layout.childGap = pixels(gap);
    return true;
}

bool wgf_ui_set_align(wgf_ui_align_t x, wgf_ui_align_t y)
{
    static const Clay_LayoutAlignmentX xs[3] = {CLAY_ALIGN_X_LEFT, CLAY_ALIGN_X_CENTER, CLAY_ALIGN_X_RIGHT};
    static const Clay_LayoutAlignmentY ys[3] = {CLAY_ALIGN_Y_TOP, CLAY_ALIGN_Y_CENTER, CLAY_ALIGN_Y_BOTTOM};
    level_t *level = settable();
    if (level == NULL || (int)x < 0 || (int)x > 2 || (int)y < 0 || (int)y > 2) return false;
    level->declaration.layout.childAlignment.x = xs[x];
    level->declaration.layout.childAlignment.y = ys[y];
    return true;
}

bool wgf_ui_set_position(float x, float y, wgf_ui_align_t x_align, wgf_ui_align_t y_align)
{
    static const Clay_FloatingAttachPointType points[3][3] = {
        {CLAY_ATTACH_POINT_LEFT_TOP, CLAY_ATTACH_POINT_LEFT_CENTER, CLAY_ATTACH_POINT_LEFT_BOTTOM},
        {CLAY_ATTACH_POINT_CENTER_TOP, CLAY_ATTACH_POINT_CENTER_CENTER, CLAY_ATTACH_POINT_CENTER_BOTTOM},
        {CLAY_ATTACH_POINT_RIGHT_TOP, CLAY_ATTACH_POINT_RIGHT_CENTER, CLAY_ATTACH_POINT_RIGHT_BOTTOM}};
    level_t *level = settable();
    Clay_FloatingElementConfig *floating;
    if (level == NULL || level->kind == KIND_SCROLL || level->kind == KIND_MODAL || !isfinite(x) || !isfinite(y) ||
        (int)x_align < 0 || (int)x_align > 2 || (int)y_align < 0 || (int)y_align > 2) {
        return false;
    }
    floating = &level->declaration.floating;
    floating->attachTo = CLAY_ATTACH_TO_ROOT;
    floating->attachPoints.parent = CLAY_ATTACH_POINT_LEFT_TOP;
    floating->attachPoints.element = points[x_align][y_align];
    floating->offset.x = x - ui.origin_x; /* the layout's coordinates start at the visible area */
    floating->offset.y = y - ui.origin_y;
    floating->zIndex = PLACED_Z;
    return true;
}

bool wgf_ui_set_stretch(bool stretch)
{
    level_t *level = settable();
    if (level == NULL || level->kind == KIND_GRID) return false;
    level->stretch = stretch;
    stretching_hook = stretch_child;
    return true;
}

bool wgf_ui_set_color(wgf_color_t color)
{
    level_t *level = settable();
    if (level == NULL) return false;
    level->declaration.backgroundColor = clay_color(color);
    level->solid = level->kind == KIND_PANEL || wgf_color_get_alpha(color) > 0;
    return true;
}

/* What Clay's cache of measured words knows the style's font by: its handle, whether it is
 * READY (before, it measures as the built-in font), and how many fonts have loaded again
 * in place (one that has retains its handle), so a word measured in one font is measured
 * again in another. */
static uint16_t font_key(void)
{
    const bool ready = ui.font != 0 && wgf_resource_get_status(ui.font) == WGF_RESOURCE_STATUS_READY;
    const uint32_t mixed = ui.font ^ (ui.font >> 15) ^ (wgf_gfx_priv_font_reloads() * 0x9E5u);
    return (uint16_t)((mixed & 0x7FFFu) | (ready ? 0x8000u : 0u));
}

/* Text, the first `length` bytes of `text`, `piece` (NULL for none) the widget whose text
 * offset moves it. */
static bool text_slice(const char *text, size_t length, float size, wgf_color_t color,
                       Clay_TextElementConfigWrapMode wrap, void *piece)
{
    Clay_String string;
    Clay_TextElementConfig config;
    string.isStaticallyAllocated = false;
    string.length = (int32_t)length;
    string.chars = keep(text, length);
    if (string.chars == NULL) {
        wgf_log_error("wgf_ui: out of memory for the frame's text");
        return false;
    }
    memset(&config, 0, sizeof(config));
    config.textColor = clay_color(color);
    config.fontSize = pixels(size > 0.0f ? size : ui.values[WGF_UI_VALUE_TEXT_SIZE]);
    config.wrapMode = wrap;
    config.userData = piece;
    config.fontId = font_key();
    ui.stretching = 0; /* text, not an element: it doesn't stretch anything */
    if (piece_at(piece) != NULL) { /* a face's text: its lines as its widget's text sits */
        static const Clay_TextAlignment lines[3] = {CLAY_TEXT_ALIGN_LEFT, CLAY_TEXT_ALIGN_CENTER,
                                                    CLAY_TEXT_ALIGN_RIGHT};
        config.textAlignment = lines[ui.align[piece_at(piece)->widget][0]];
    }
    open_text_element(string, config);
    return true;
}

static bool text_element(const char *text, float size, wgf_color_t color, Clay_TextElementConfigWrapMode wrap,
                         void *piece)
{
    return text_slice(text, strlen(text), size, color, wrap, piece);
}

bool wgf_ui_label(const char *text, float size)
{
    if (text == NULL || text[0] == '\0' || !child("wgf_ui_label")) return false;
    return text_element(text, size, ui.colors[WGF_UI_COLOR_TEXT], CLAY_TEXT_WRAP_NEWLINES, NULL);
}

static void draw_group(const piece_t *piece, Clay_BoundingBox box);

bool wgf_ui_begin_group(const char *id, const char *title)
{
    if (!open_level(KIND_GROUP, id, WGF_UI_DIRECTION_COLUMN, draw_group)) return false;
    if (title != NULL && title[0] != '\0') {
        configure();
        text_element(title, 0.0f, ui.colors[WGF_UI_COLOR_TEXT], CLAY_TEXT_WRAP_NEWLINES, NULL);
    }
    return true;
}

bool wgf_ui_end_group(void)
{
    return close_level(KIND_GROUP);
}

/* Whether the open level lays its children out in a row. */
static bool in_row(void)
{
    return ui.depth > 0 && ui.levels[ui.depth - 1].declaration.layout.layoutDirection == CLAY_LEFT_TO_RIGHT;
}

/* Room in the open element, across (in a row) or down: `size`, or the room left (0). */
static void room(bool across_it, float size)
{
    Clay_ElementDeclaration declaration;
    Clay_SizingAxis along;
    sizing(&along, size > 0.0f ? WGF_UI_SIZING_FIXED : WGF_UI_SIZING_GROW, size);
    memset(&declaration, 0, sizeof(declaration));
    if (across_it)
        declaration.layout.sizing.width = along;
    else
        declaration.layout.sizing.height = along;
    open_element();
    configure_element(&declaration);
    Clay__CloseElement();
}

bool wgf_ui_spacer(float size)
{
    if (!(size >= 0.0f) || !isfinite(size) || !child("wgf_ui_spacer")) return false;
    room(in_row(), size);
    return true;
}

bool wgf_ui_separator(void)
{
    Clay_ElementDeclaration declaration;
    const float line = ui.values[WGF_UI_VALUE_LINE_WIDTH];
    if (!child("wgf_ui_separator")) return false;
    memset(&declaration, 0, sizeof(declaration));
    if (in_row()) {
        sizing(&declaration.layout.sizing.width, WGF_UI_SIZING_FIXED, line);
        sizing(&declaration.layout.sizing.height, WGF_UI_SIZING_GROW, 0.0f);
    } else {
        sizing(&declaration.layout.sizing.width, WGF_UI_SIZING_GROW, 0.0f);
        sizing(&declaration.layout.sizing.height, WGF_UI_SIZING_FIXED, line);
    }
    declaration.backgroundColor = clay_color(ui.colors[WGF_UI_COLOR_SEPARATOR]);
    open_element();
    configure_element(&declaration);
    Clay__CloseElement();
    return true;
}

static bool is_kind(wgf_handle_t handle, int kind)
{
    return WGF_CORE_PRIV_HANDLE_KIND(handle) == kind && wgf_resource_get_status(handle) != WGF_RESOURCE_STATUS_NONE;
}

static void draw_image(const piece_t *piece, Clay_BoundingBox box);

/* An image's element, `widget` the widget it is part of (-1: none), `width` by `height`. */
static void image_element(wgf_texture_t texture, int widget, int state, float width, float height)
{
    Clay_ElementDeclaration declaration;
    piece_t *piece;
    memset(&declaration, 0, sizeof(declaration));
    fixed(&declaration, width, height);
    declaration.custom.customData = add_piece(draw_image, widget, state);
    piece = piece_at(declaration.custom.customData);
    if (piece != NULL) piece->texture = texture;
    open_element();
    configure_element(&declaration);
    Clay__CloseElement();
}

bool wgf_ui_image(wgf_texture_t texture, float width, float height)
{
    if (!is_kind(texture, WGF_CORE_PRIV_HANDLE_KIND_TEXTURE) || !child("wgf_ui_image")) return false;
    if (!(width > 0.0f) || !isfinite(width)) width = (float)wgf_texture_get_width(texture);
    if (!(height > 0.0f) || !isfinite(height)) height = (float)wgf_texture_get_height(texture);
    image_element(texture, -1, ui.disabled ? WGF_UI_STATE_DISABLED : WGF_UI_STATE_NORMAL, width, height);
    return true;
}

/* The element `id` names, for a widget: false (logged where it is the application's) for no
 * id, one of 64 bytes or more, or no UI begun. */
static bool widget_named(const char *id, const char *what, Clay_ElementId *element, Clay_String *named)
{
    Clay_String name;
    if (id == NULL || id[0] == '\0' || strlen(id) >= ID_MAX || !child(what)) return false;
    if (!clay_string(id, &name)) return false;
    *element = Clay_GetElementId(name);
    if (named != NULL) *named = name;
    return true;
}

static bool widget_id(const char *id, const char *what, Clay_ElementId *element)
{
    return widget_named(id, what, element, NULL);
}

bool wgf_ui_custom(const char *id, float width, float height)
{
    Clay_ElementId element;
    Clay_ElementDeclaration declaration;
    if (!(width >= 0.0f) || !(height >= 0.0f) || !isfinite(width) || !isfinite(height)) return false;
    if (!widget_id(id, "wgf_ui_custom", &element)) return false;
    memset(&declaration, 0, sizeof(declaration));
    fixed(&declaration, width, height);
    open_element_with_id(element);
    configure_element(&declaration);
    Clay__CloseElement();
    return true;
}

wgf_vec4_t wgf_ui_get_bounds(const char *id)
{
    float x = 0.0f, y = 0.0f, width = 0.0f, height = 0.0f;
    wgf_ui_priv_get_bounds(id, &x, &y, &width, &height);
    return wgf_vec4_make(x, y, width, height);
}

bool wgf_ui_set_enabled(bool enabled)
{
    if (!ui.begun) return false;
    ui.disabled = !enabled;
    return true;
}

bool wgf_ui_is_enabled(void)
{
    return ui.begun && !ui.disabled;
}

bool wgf_ui_is_activated(void)
{
    return ui.begun && ui.last.activated;
}

/* ---- answering ---------------------------------------------------------------------- */

/* What this frame's input did to a widget. */
typedef struct answer_t {
    bool over, held, activated, focused;
    int state; /* wgf_ui_state_t */
} answer_t;

/* A widget's answer, `over` whether the pointer is over it, `arrows` those it retains when
 * focused, `drags` whether a press on it holds it wherever the pointer goes (a slider's).
 * A disabled widget doesn't answer anything and isn't focusable. */
static void answer(const char *id, Clay_ElementId element, bool over, int arrows, bool drags, answer_t *out)
{
    memset(out, 0, sizeof(*out));
    wgf_core_priv_format(ui.last.id, sizeof(ui.last.id), "%s", id);
    ui.last.element = element.id;
    ui.last.over = over;
    ui.last.activated = false;
    if (ui.disabled) {
        out->state = WGF_UI_STATE_DISABLED;
        return;
    }
    out->over = over;
    if (over) ui.hovering = true;
    if (ui.pointer_pressed && over) {
        wgf_core_priv_format(ui.here.pressed, sizeof(ui.here.pressed), "%s", id);
        wgf_core_priv_format(ui.here.focus, sizeof(ui.here.focus), "%s", id);
        ui.here.focus_visible = false;
        ui.here.scroll.press_drags = drags;
    }
    if (ui.pointer_released && over && strcmp(ui.here.pressed, id) == 0) out->activated = true;
    out->focused = strcmp(ui.here.focus, id) == 0;
    if (out->focused) {
        ui.here.focus_seen = true;
        if (ui.keys.activate) {
            out->activated = true;
            ui.here.focus_visible = true;
        }
    }
    out->held = ui.pointer_down && (over || drags) && strcmp(ui.here.pressed, id) == 0;
    out->state = out->held ? WGF_UI_STATE_PRESSED : over ? WGF_UI_STATE_HOVERED : WGF_UI_STATE_NORMAL;
    if (!add_focusable(id, element.id, arrows)) wgf_log_error("wgf_ui: out of memory for the frame's widgets");
}

/* The line around a focused widget, when keys or a pad moved the focus. */
static void ring(Clay_ElementDeclaration *declaration, bool focused)
{
    if (focused && ui.here.focus_visible) {
        const uint16_t width = pixels(ui.values[WGF_UI_VALUE_FOCUS_WIDTH]);
        declaration->border.color = clay_color(ui.colors[WGF_UI_COLOR_FOCUS]);
        declaration->border.width.left = declaration->border.width.right = width;
        declaration->border.width.top = declaration->border.width.bottom = width;
    }
}

/* ---- widgets ------------------------------------------------------------------------ */

static void draw_face(const piece_t *piece, Clay_BoundingBox box);

/* An icon in a face, as tall as its text: the icon button's (given by it, so only an application
 * with icon buttons links images' drawing). */
static void icon_element(wgf_texture_t icon, int widget, int state)
{
    const float height = ui.values[WGF_UI_VALUE_TEXT_SIZE];
    const int w = wgf_texture_get_width(icon), h = wgf_texture_get_height(icon);
    image_element(icon, widget, state, w > 0 && h > 0 ? height * (float)w / (float)h : height, height);
}

typedef void (*icon_t)(wgf_texture_t icon, int widget, int state);

/* A button's face (a button, an icon button, a toggle): its icon (drawn by `with_icon`)
 * and text in it. False when refused; `activated` whether it was this frame. */
static bool face(const char *what, const char *id, int widget, wgf_texture_t icon, icon_t with_icon, const char *text,
                 bool on, bool *activated)
{
    Clay_ElementId element;
    Clay_ElementDeclaration declaration;
    answer_t answered;
    void *piece;
    const float padding = ui.values[WGF_UI_VALUE_BUTTON_PADDING];
    *activated = false;
    if (icon != 0 && !is_kind(icon, WGF_CORE_PRIV_HANDLE_KIND_TEXTURE)) return false;
    if (!widget_id(id, what, &element)) return false;
    /* where it was in the frame before */
    answer(id, element, Clay_PointerOver(element), ARROWS_NONE, false, &answered);
    if (on && answered.state != WGF_UI_STATE_DISABLED) answered.state = WGF_UI_STATE_PRESSED;
    piece = add_piece(draw_face, widget, answered.state);
    if (piece_at(piece) != NULL) piece_at(piece)->on = on;
    memset(&declaration, 0, sizeof(declaration));
    declaration.layout.sizing.width.type = CLAY__SIZING_TYPE_FIT;
    declaration.layout.sizing.width.size.minMax.min = ui.values[WGF_UI_VALUE_BUTTON_WIDTH];
    declaration.layout.padding.left = declaration.layout.padding.right = pixels(padding);
    declaration.layout.padding.top = declaration.layout.padding.bottom = pixels(padding * 0.5f);
    text_placed(&declaration, piece);
    declaration.layout.childGap = pixels(padding * 0.5f);
    declaration.cornerRadius = corners(ui.values[WGF_UI_VALUE_CORNER_RADIUS]);
    declaration.custom.customData = piece;
    ring(&declaration, answered.focused);
    open_element_with_id(element);
    configure_element(&declaration);
    add_solid(element.id);
    if (icon != 0 && with_icon != NULL) with_icon(icon, widget, answered.state);
    if (text != NULL && text[0] != '\0')
        text_element(text, 0.0f, dim(ui.colors[WGF_UI_COLOR_BUTTON_TEXT], answered.state), CLAY_TEXT_WRAP_NONE, piece);
    Clay__CloseElement();
    *activated = ui.last.activated = answered.activated;
    return true;
}

bool wgf_ui_button(const char *id, const char *text)
{
    bool activated;
    return face("wgf_ui_button", id, WGF_UI_WIDGET_BUTTON, 0, NULL, text, false, &activated) && activated;
}

bool wgf_ui_icon_button(const char *id, wgf_texture_t icon, const char *text)
{
    bool activated;
    return face("wgf_ui_icon_button", id, WGF_UI_WIDGET_BUTTON, icon, icon_element, text, false, &activated) &&
           activated;
}

bool wgf_ui_toggle(const char *id, const char *text, bool on)
{
    bool activated;
    return face("wgf_ui_toggle", id, WGF_UI_WIDGET_TOGGLE, 0, NULL, text, on, &activated) && activated ? !on : on;
}

/* Whether the pointer is on `mask` stretched over the element's last box: its pixel there
 * not clear. */
static bool on_mask(Clay_ElementId element, wgf_image_t mask)
{
    const Clay_ElementData data = Clay_GetElementData(element);
    const int width = wgf_image_get_width(mask), height = wgf_image_get_height(mask);
    int x, y;
    if (!data.found || data.boundingBox.width <= 0.0f || data.boundingBox.height <= 0.0f || width <= 0 || height <= 0)
        return false;
    x = (int)((ui.pointer_x - data.boundingBox.x) / data.boundingBox.width * (float)width);
    y = (int)((ui.pointer_y - data.boundingBox.y) / data.boundingBox.height * (float)height);
    if (x < 0 || y < 0 || x >= width || y >= height) return false;
    return wgf_color_get_alpha(wgf_image_get_pixel(mask, x, y)) > 0;
}

static void draw_image_button(const piece_t *piece, Clay_BoundingBox box);

bool wgf_ui_image_button(const char *id, wgf_texture_t normal, wgf_texture_t pressed, wgf_image_t mask)
{
    Clay_ElementId element;
    Clay_ElementDeclaration declaration;
    answer_t answered;
    piece_t *piece;
    bool over;
    if (!is_kind(normal, WGF_CORE_PRIV_HANDLE_KIND_TEXTURE) ||
        (pressed != 0 && !is_kind(pressed, WGF_CORE_PRIV_HANDLE_KIND_TEXTURE)) ||
        (mask != 0 && !is_kind(mask, WGF_CORE_PRIV_HANDLE_KIND_IMAGE))) {
        return false;
    }
    if (!widget_id(id, "wgf_ui_image_button", &element)) return false;
    over = Clay_PointerOver(element) && (mask == 0 || on_mask(element, mask));
    answer(id, element, over, ARROWS_NONE, false, &answered);
    memset(&declaration, 0, sizeof(declaration));
    fixed(&declaration, (float)wgf_texture_get_width(normal), (float)wgf_texture_get_height(normal));
    declaration.cornerRadius = corners(ui.values[WGF_UI_VALUE_CORNER_RADIUS]);
    declaration.custom.customData = add_piece(draw_image_button, -1, answered.state);
    piece = piece_at(declaration.custom.customData);
    if (piece != NULL) {
        piece->texture = normal;
        piece->pressed = pressed;
    }
    ring(&declaration, answered.focused);
    open_element_with_id(element);
    configure_element(&declaration);
    Clay__CloseElement();
    return ui.last.activated = answered.activated;
}

static void draw_check(const piece_t *piece, Clay_BoundingBox box);

bool wgf_ui_checkbox(const char *id, const char *text, bool on)
{
    Clay_ElementId element;
    Clay_ElementDeclaration row, box;
    answer_t answered;
    piece_t *piece;
    const float size = ui.values[WGF_UI_VALUE_CHECK_SIZE];
    if (!widget_id(id, "wgf_ui_checkbox", &element)) return on;
    answer(id, element, Clay_PointerOver(element), ARROWS_NONE, false, &answered);
    memset(&row, 0, sizeof(row));
    row.layout.layoutDirection = CLAY_LEFT_TO_RIGHT;
    row.layout.childGap = pixels(ui.values[WGF_UI_VALUE_BUTTON_PADDING] * 0.5f);
    row.layout.childAlignment.y = CLAY_ALIGN_Y_CENTER;
    open_element_with_id(element);
    configure_element(&row);
    add_solid(element.id);
    memset(&box, 0, sizeof(box));
    fixed(&box, size, size);
    box.cornerRadius = corners(fminf(ui.values[WGF_UI_VALUE_CORNER_RADIUS], size * 0.25f));
    box.custom.customData = add_piece(draw_check, WGF_UI_WIDGET_CHECKBOX, answered.state);
    piece = piece_at(box.custom.customData);
    if (piece != NULL) piece->on = on;
    ring(&box, answered.focused);
    open_element();
    configure_element(&box);
    Clay__CloseElement();
    if (text != NULL && text[0] != '\0')
        text_element(text, 0.0f, dim(ui.colors[WGF_UI_COLOR_TEXT], answered.state), CLAY_TEXT_WRAP_NONE, NULL);
    Clay__CloseElement();
    ui.last.activated = answered.activated;
    return answered.activated ? !on : on;
}

/* Where along a slider's last box the pointer is, 0 at its fill's start to 1 at its end,
 * its handle's center kept inside it. */
static float slider_at(Clay_BoundingBox box)
{
    const int from = ui.from[WGF_UI_WIDGET_SLIDER];
    const bool row = across(WGF_UI_WIDGET_SLIDER);
    const float handle = ui.values[WGF_UI_VALUE_HANDLE_SIZE];
    const float length = row ? box.width : box.height, span = length - handle;
    float at = row ? ui.pointer_x - box.x : ui.pointer_y - box.y;
    if (from == WGF_UI_FROM_RIGHT || from == WGF_UI_FROM_BOTTOM) at = length - at;
    if (span <= 0.0f) return 0.0f;
    at = (at - handle * 0.5f) / span;
    return at > 0.0f ? (at < 1.0f ? at : 1.0f) : 0.0f;
}

static void draw_slider(const piece_t *piece, Clay_BoundingBox box);

float wgf_ui_slider(const char *id, float value, float min, float max)
{
    Clay_ElementId element;
    Clay_ElementDeclaration declaration;
    answer_t answered;
    piece_t *piece;
    const int from = ui.from[WGF_UI_WIDGET_SLIDER];
    const bool row = across(WGF_UI_WIDGET_SLIDER);
    const float length = ui.values[WGF_UI_VALUE_SLIDER_WIDTH];
    const float thickness = fmaxf(ui.values[WGF_UI_VALUE_SLIDER_HEIGHT], ui.values[WGF_UI_VALUE_HANDLE_SIZE]);
    if (!isfinite(min) || !isfinite(max) || !(max > min)) return value;
    if (!widget_id(id, "wgf_ui_slider", &element)) return value;
    value = value > min ? (value < max ? value : max) : min; /* NaN too: min */
    answer(id, element, Clay_PointerOver(element), row ? ARROWS_ACROSS : ARROWS_DOWN, true, &answered);
    if (answered.held) {
        const Clay_ElementData data = Clay_GetElementData(element);
        if (data.found) value = min + slider_at(data.boundingBox) * (max - min);
    }
    if (answered.focused) {
        const bool more = from == WGF_UI_FROM_LEFT    ? ui.keys.more_right
                          : from == WGF_UI_FROM_RIGHT ? ui.keys.more_left
                          : from == WGF_UI_FROM_TOP   ? ui.keys.more_down
                                                      : ui.keys.more_up;
        const bool less = from == WGF_UI_FROM_LEFT    ? ui.keys.more_left
                          : from == WGF_UI_FROM_RIGHT ? ui.keys.more_right
                          : from == WGF_UI_FROM_TOP   ? ui.keys.more_up
                                                      : ui.keys.more_down;
        const float step = (max - min) / 20.0f;
        if (more != less) {
            value += more ? step : -step;
            value = value > min ? (value < max ? value : max) : min;
            ui.here.focus_visible = true;
        }
    }
    memset(&declaration, 0, sizeof(declaration));
    fixed(&declaration, row ? length : thickness, row ? thickness : length);
    declaration.cornerRadius = corners(fminf(ui.values[WGF_UI_VALUE_CORNER_RADIUS], thickness * 0.5f));
    declaration.custom.customData = add_piece(draw_slider, WGF_UI_WIDGET_SLIDER, answered.state);
    piece = piece_at(declaration.custom.customData);
    if (piece != NULL) piece->value = (value - min) / (max - min);
    ring(&declaration, answered.focused);
    open_element_with_id(element);
    configure_element(&declaration);
    add_solid(element.id);
    Clay__CloseElement();
    return value;
}

static void draw_progress(const piece_t *piece, Clay_BoundingBox box);

bool wgf_ui_progress(float value)
{
    Clay_ElementDeclaration declaration;
    piece_t *piece;
    const bool row = across(WGF_UI_WIDGET_PROGRESS);
    const float width = ui.values[WGF_UI_VALUE_BAR_WIDTH], height = ui.values[WGF_UI_VALUE_BAR_HEIGHT];
    if (!child("wgf_ui_progress")) return false;
    value = value > 0.0f ? (value < 1.0f ? value : 1.0f) : 0.0f; /* NaN too: 0 */
    memset(&declaration, 0, sizeof(declaration));
    fixed(&declaration, row ? width : height, row ? height : width);
    declaration.custom.customData =
        add_piece(draw_progress, WGF_UI_WIDGET_PROGRESS, ui.disabled ? WGF_UI_STATE_DISABLED : WGF_UI_STATE_NORMAL);
    piece = piece_at(declaration.custom.customData);
    if (piece != NULL) piece->value = value;
    open_element();
    configure_element(&declaration);
    Clay__CloseElement();
    return true;
}

/* `labels`' lines, their starts and lengths, up to CHOICES_MAX; how many. */
static int lines_of(const char *labels, const char **starts, size_t *lengths)
{
    int count = 0;
    while (labels != NULL && labels[0] != '\0' && count < CHOICES_MAX) {
        const char *end = strchr(labels, '\n');
        const size_t length = end != NULL ? (size_t)(end - labels) : strlen(labels);
        starts[count] = labels;
        lengths[count++] = length;
        labels = end != NULL ? end + 1 : NULL;
    }
    return count;
}

static int clamp_index(int index, int count)
{
    return index < 0 ? 0 : index >= count ? count - 1 : index;
}

/* A face's declaration: a button's padding and least width, its content centered. */
static void face_layout(Clay_ElementDeclaration *declaration, void *piece)
{
    const float padding = ui.values[WGF_UI_VALUE_BUTTON_PADDING];
    memset(declaration, 0, sizeof(*declaration));
    declaration->layout.padding.left = declaration->layout.padding.right = pixels(padding);
    declaration->layout.padding.top = declaration->layout.padding.bottom = pixels(padding * 0.5f);
    text_placed(declaration, piece);
    declaration->layout.childGap = pixels(padding * 0.5f);
    declaration->cornerRadius = corners(ui.values[WGF_UI_VALUE_CORNER_RADIUS]);
    declaration->custom.customData = piece;
}

/* The state of a part `i` of a widget (a tab, a number's minus or plus): disabled with it,
 * pressed while chosen or held, hovered under the pointer. */
static int part_state(const answer_t *answered, bool chosen, bool over)
{
    if (answered->state == WGF_UI_STATE_DISABLED) return WGF_UI_STATE_DISABLED;
    if (chosen || (over && ui.pointer_down && answered->held)) return WGF_UI_STATE_PRESSED;
    return over ? WGF_UI_STATE_HOVERED : WGF_UI_STATE_NORMAL;
}

/* Tabs and a choice: a row of faces, one a label, the chosen one pressed; a press chooses
 * the one it is on, and the arrows step when the row is focused. */
static int faces_row(const char *what, const char *id, const char *labels, int selected, int widget, float gap)
{
    const char *starts[CHOICES_MAX];
    size_t lengths[CHOICES_MAX];
    const int count = lines_of(labels, starts, lengths);
    Clay_ElementId element;
    Clay_ElementDeclaration row;
    Clay_String name;
    answer_t answered;
    int i, hovered = -1;
    if (count == 0 || !widget_named(id, what, &element, &name)) return selected;
    selected = clamp_index(selected, count);
    for (i = 0; i < count && hovered < 0; i++) {
        if (Clay_PointerOver(Clay_GetElementIdWithIndex(name, (uint32_t)i))) hovered = i;
    }
    answer(id, element, Clay_PointerOver(element), ARROWS_ACROSS, false, &answered);
    if (answered.state != WGF_UI_STATE_DISABLED) {
        if (ui.pointer_pressed && hovered >= 0) selected = hovered;
        if (answered.focused && ui.keys.more_left != ui.keys.more_right) {
            selected = clamp_index(selected + (ui.keys.more_right ? 1 : -1), count);
            ui.here.focus_visible = true;
        }
    }
    memset(&row, 0, sizeof(row));
    row.layout.layoutDirection = CLAY_LEFT_TO_RIGHT;
    row.layout.childGap = pixels(gap);
    row.cornerRadius = corners(ui.values[WGF_UI_VALUE_CORNER_RADIUS]);
    ring(&row, answered.focused);
    open_element_with_id(element);
    configure_element(&row);
    add_solid(element.id);
    for (i = 0; i < count; i++) {
        Clay_ElementDeclaration tab;
        const int state = part_state(&answered, i == selected, i == hovered);
        void *piece = add_piece(draw_face, widget, state);
        if (piece_at(piece) != NULL) piece_at(piece)->on = i == selected;
        face_layout(&tab, piece);
        tab.layout.padding.left = tab.layout.padding.right = pixels(ui.values[WGF_UI_VALUE_BUTTON_PADDING] * 0.5f);
        open_element_with_id(Clay_GetElementIdWithIndex(name, (uint32_t)i));
        configure_element(&tab);
        text_slice(starts[i], lengths[i], 0.0f, dim(ui.colors[WGF_UI_COLOR_BUTTON_TEXT], state), CLAY_TEXT_WRAP_NONE,
                   piece);
        Clay__CloseElement();
    }
    Clay__CloseElement();
    return selected;
}

int wgf_ui_tabs(const char *id, const char *labels, int selected)
{
    return faces_row("wgf_ui_tabs", id, labels, selected, WGF_UI_WIDGET_TAB, 2.0f);
}

int wgf_ui_choice(const char *id, const char *labels, int selected)
{
    return faces_row("wgf_ui_choice", id, labels, selected, WGF_UI_WIDGET_TOGGLE, ui.values[WGF_UI_VALUE_GAP] * 0.5f);
}

int wgf_ui_combo(const char *id, const char *labels, int selected)
{
    const char *starts[CHOICES_MAX];
    size_t lengths[CHOICES_MAX];
    const int count = lines_of(labels, starts, lengths);
    Clay_ElementId element;
    Clay_ElementDeclaration declaration;
    answer_t answered;
    void *piece;
    wgf_color_t color;
    if (count == 0 || !widget_id(id, "wgf_ui_combo", &element)) return selected;
    selected = clamp_index(selected, count);
    answer(id, element, Clay_PointerOver(element), ARROWS_ACROSS, false, &answered);
    if (answered.activated) selected = (selected + 1) % count;
    if (answered.focused && ui.keys.more_left != ui.keys.more_right) {
        selected = (selected + (ui.keys.more_right ? 1 : count - 1)) % count;
        ui.here.focus_visible = true;
    }
    piece = add_piece(draw_face, WGF_UI_WIDGET_COMBO, answered.state);
    face_layout(&declaration, piece);
    declaration.layout.sizing.width.type = CLAY__SIZING_TYPE_FIT;
    declaration.layout.sizing.width.size.minMax.min = ui.values[WGF_UI_VALUE_BUTTON_WIDTH];
    ring(&declaration, answered.focused);
    open_element_with_id(element);
    configure_element(&declaration);
    add_solid(element.id);
    color = dim(ui.colors[WGF_UI_COLOR_BUTTON_TEXT], answered.state);
    text_element("<", 0.0f, color, CLAY_TEXT_WRAP_NONE, piece);
    room(true, 0.0f);
    text_slice(starts[selected], lengths[selected], 0.0f, color, CLAY_TEXT_WRAP_NONE, piece);
    room(true, 0.0f);
    text_element(">", 0.0f, color, CLAY_TEXT_WRAP_NONE, piece);
    Clay__CloseElement();
    return selected;
}

static void draw_number_box(const piece_t *piece, Clay_BoundingBox box);

/* `value` stepped by `steps` of `step`, on the step's grid from `min`, within the range. */
static float stepped(float value, float min, float max, float step, int steps)
{
    value = min + roundf((value - min) / step + (float)steps) * step;
    return value > min ? (value < max ? value : max) : min;
}

float wgf_ui_number(const char *id, float value, float min, float max, float step)
{
    Clay_ElementId element, minus, plus;
    Clay_ElementDeclaration row, box;
    Clay_String name;
    answer_t answered;
    char text[48];
    int decimals = 0, i;
    if (!isfinite(min) || !isfinite(max) || !(max > min) || !(step > 0.0f) || !isfinite(step)) return value;
    if (!widget_named(id, "wgf_ui_number", &element, &name)) return value;
    value = value > min ? (value < max ? value : max) : min; /* NaN too: min */
    minus = Clay_GetElementIdWithIndex(name, 0);
    plus = Clay_GetElementIdWithIndex(name, 1);
    answer(id, element, Clay_PointerOver(element), ARROWS_ACROSS, false, &answered);
    if (answered.state != WGF_UI_STATE_DISABLED) {
        if (ui.pointer_pressed && Clay_PointerOver(minus)) value = stepped(value, min, max, step, -1);
        if (ui.pointer_pressed && Clay_PointerOver(plus)) value = stepped(value, min, max, step, 1);
        if (answered.focused && ui.keys.more_left != ui.keys.more_right) {
            value = stepped(value, min, max, step, ui.keys.more_right ? 1 : -1);
            ui.here.focus_visible = true;
        }
    }
    while (decimals < 4 &&
           fabsf(step * powf(10.0f, (float)decimals) - roundf(step * powf(10.0f, (float)decimals))) > 1e-3f)
        decimals++;
    wgf_core_priv_format(text, sizeof(text), "%.*f", decimals, (double)value);
    memset(&row, 0, sizeof(row));
    row.layout.layoutDirection = CLAY_LEFT_TO_RIGHT;
    row.layout.childGap = pixels(ui.values[WGF_UI_VALUE_GAP] * 0.5f);
    row.layout.childAlignment.y = CLAY_ALIGN_Y_CENTER;
    row.cornerRadius = corners(ui.values[WGF_UI_VALUE_CORNER_RADIUS]);
    ring(&row, answered.focused);
    open_element_with_id(element);
    configure_element(&row);
    add_solid(element.id);
    for (i = 0; i < 3; i++) {
        if (i == 1) { /* the value, in its box */
            void *piece = add_piece(draw_number_box, WGF_UI_WIDGET_NUMBER, answered.state);
            face_layout(&box, piece);
            box.layout.sizing.width.type = CLAY__SIZING_TYPE_FIT;
            box.layout.sizing.width.size.minMax.min = ui.values[WGF_UI_VALUE_BUTTON_WIDTH] * 0.5f;
            open_element();
            configure_element(&box);
            text_element(text, 0.0f, dim(ui.colors[WGF_UI_COLOR_TEXT], answered.state), CLAY_TEXT_WRAP_NONE, NULL);
            Clay__CloseElement();
        } else { /* the minus and the plus, buttons' faces */
            const Clay_ElementId which = i == 0 ? minus : plus;
            const int state = part_state(&answered, false, Clay_PointerOver(which));
            void *piece = add_piece(draw_face, WGF_UI_WIDGET_BUTTON, state);
            face_layout(&box, piece);
            box.layout.padding.left = box.layout.padding.right = box.layout.padding.top;
            open_element_with_id(which);
            configure_element(&box);
            text_element(i == 0 ? "-" : "+", 0.0f, dim(ui.colors[WGF_UI_COLOR_BUTTON_TEXT], state), CLAY_TEXT_WRAP_NONE,
                         piece);
            Clay__CloseElement();
        }
    }
    Clay__CloseElement();
    return value;
}

bool wgf_ui_tile(const char *id, wgf_texture_t picture, const char *text)
{
    Clay_ElementId element;
    Clay_ElementDeclaration declaration;
    answer_t answered;
    void *piece;
    const float size = ui.values[WGF_UI_VALUE_TILE_SIZE], padding = ui.values[WGF_UI_VALUE_BUTTON_PADDING] * 0.25f;
    if (picture != 0 && !is_kind(picture, WGF_CORE_PRIV_HANDLE_KIND_TEXTURE)) return false;
    if (!widget_id(id, "wgf_ui_tile", &element)) return false;
    answer(id, element, Clay_PointerOver(element), ARROWS_NONE, false, &answered);
    piece = add_piece(draw_face, WGF_UI_WIDGET_TILE, answered.state);
    face_layout(&declaration, piece);
    declaration.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
    declaration.layout.padding.left = declaration.layout.padding.right = pixels(padding);
    declaration.layout.padding.top = declaration.layout.padding.bottom = pixels(padding);
    sizing(&declaration.layout.sizing.width, WGF_UI_SIZING_FIXED, size);
    ring(&declaration, answered.focused);
    open_element_with_id(element);
    configure_element(&declaration);
    add_solid(element.id);
    if (picture != 0)
        image_element(picture, WGF_UI_WIDGET_TILE, answered.state, size - padding * 2.0f, size - padding * 2.0f);
    if (text != NULL && text[0] != '\0')
        text_element(text, 0.0f, dim(ui.colors[WGF_UI_COLOR_BUTTON_TEXT], answered.state), CLAY_TEXT_WRAP_NONE, piece);
    Clay__CloseElement();
    return ui.last.activated = answered.activated;
}

/* ---- scrolling ---------------------------------------------------------------------- */

#define DRAG_SLOP 6.0f /* logical pixels a press moves before it is a drag's */

/* A list's item's height, and how far a wheel's notch scrolls. */
static float row_height(void)
{
    return ui.values[WGF_UI_VALUE_TEXT_SIZE] + ui.values[WGF_UI_VALUE_BUTTON_PADDING] * 0.5f;
}

static float clamped(float value, float most)
{
    return value > 0.0f ? (value < most ? value : most) : 0.0f; /* NaN too: 0 */
}

/* Each frame's start for scrolling, once a scroll area or list was given (wgf_ui_scroll.c,
 * through the hook it sets: set here, the optimizer would call it in every UI). */
static wgf_ui_priv_scroll_frame_t scroll_frame;

void wgf_ui_priv_set_scroll_frame(wgf_ui_priv_scroll_frame_t frame)
{
    scroll_frame = frame;
}

/* How far the area whose window is `window` was scrolled as last laid out (`now` if it
 * wasn't): what the frame before's bounds inside it are offset by. */
static void laid_out(uint32_t window, const float now[2], float out[2])
{
    int i;
    out[0] = now[0];
    out[1] = now[1];
    for (i = 0; i < ui.here.scroll.before_count; i++) {
        if (ui.here.scroll.before[i].window == window) {
            out[0] = ui.here.scroll.before[i].offset[0];
            out[1] = ui.here.scroll.before[i].offset[1];
        }
    }
}

/* A scroll bar's thumb along a track `track` long: its start and length, `share` of what
 * it scrolls in view and `at` (0 to 1) of the way scrolled. */
static void thumb_of(float track, float share, float at, float *start, float *length)
{
    *length = fminf(track, fmaxf(track * share, ui.values[WGF_UI_VALUE_SCROLL_BAR] * 2.0f));
    *start = (track - *length) * at;
}

/* What the input does to a scroll area before it is laid out: `offset`, how far it is
 * scrolled across and down, moved by the wheel, a drag, a fling, or its bars (`bars`), as it
 * was last laid out (`view` of `content` each way), the ways it scrolls `ways`; and held to
 * its content. A `live` one alone answers. */
static void scroll_input(uint32_t window, const Clay_ElementId bars[2], const bool ways[2], const float view[2],
                         const float content[2], bool live, float offset[2])
{
    const float pointer[2] = {ui.pointer_x, ui.pointer_y};
    const float dt = (float)wgf_platform_priv_get_frame_duration();
    float before[2], most[2];
    int a;
    for (a = 0; a < 2; a++) {
        most[a] = ways[a] ? fmaxf(content[a] - view[a], 0.0f) : 0.0f;
        before[a] = offset[a];
        if (live && ui.here.scroll.target == window) offset[a] -= ui.here.scroll.wheel[a] * row_height();
    }
    if (live && ui.here.scroll.held == window && ui.pointer_down) {
        if (!ui.here.scroll.started) { /* the press: on a thumb it holds, on a track it pages */
            ui.here.scroll.started = true;
            for (a = 0; a < 2; a++) {
                const Clay_ElementData bar = Clay_GetElementData(bars[a]);
                const float track = a == 0 ? bar.boundingBox.width : bar.boundingBox.height;
                const float at = pointer[a] - (a == 0 ? bar.boundingBox.x : bar.boundingBox.y);
                float start, length;
                ui.here.scroll.from[a] = pointer[a];
                ui.here.scroll.offset_from[a] = offset[a];
                if (most[a] <= 0.0f || !bar.found || !Clay_PointerOver(bars[a])) continue;
                thumb_of(track, view[a] / content[a], offset[a] / most[a], &start, &length);
                if (at >= start && at < start + length) {
                    ui.here.scroll.bar = a;
                    ui.here.scroll.grab = at - start;
                } else {
                    ui.here.scroll.bar = 2;
                    offset[a] += at < start ? -view[a] : view[a];
                }
            }
        } else if (ui.here.scroll.bar == 0 || ui.here.scroll.bar == 1) { /* the thumb dragged */
            const Clay_ElementData bar = Clay_GetElementData(bars[ui.here.scroll.bar]);
            a = ui.here.scroll.bar;
            if (bar.found && most[a] > 0.0f) {
                const float track = a == 0 ? bar.boundingBox.width : bar.boundingBox.height;
                const float at = pointer[a] - (a == 0 ? bar.boundingBox.x : bar.boundingBox.y);
                float start, length;
                thumb_of(track, view[a] / content[a], 0.0f, &start, &length);
                if (track > length) offset[a] = (at - ui.here.scroll.grab) / (track - length) * most[a];
            }
        } else if (ui.here.scroll.bar < 0 && !ui.here.scroll.dragging && !ui.here.scroll.press_drags) {
            for (a = 0; a < 2; a++) {
                if (most[a] > 0.0f && fabsf(pointer[a] - ui.here.scroll.from[a]) > DRAG_SLOP) {
                    ui.here.scroll.dragging = true;
                }
            }
            if (ui.here.scroll.dragging) ui.here.pressed[0] = '\0'; /* the widget it began on is let go */
        }
        if (ui.here.scroll.dragging) {
            for (a = 0; a < 2; a++) {
                offset[a] = ui.here.scroll.offset_from[a] - (pointer[a] - ui.here.scroll.from[a]);
                ui.here.scroll.velocity[a] = dt > 0.0f ? (clamped(offset[a], most[a]) - before[a]) / dt : 0.0f;
            }
        }
    }
    if (live && ui.here.scroll.flung == window) {
        const float decay = powf(0.05f, dt); /* to a twentieth in a second */
        for (a = 0; a < 2; a++) {
            offset[a] += ui.here.scroll.velocity[a] * dt;
            ui.here.scroll.velocity[a] *= decay;
        }
        if (fabsf(ui.here.scroll.velocity[0]) < 20.0f && fabsf(ui.here.scroll.velocity[1]) < 20.0f) {
            ui.here.scroll.flung = 0;
        }
    }
    for (a = 0; a < 2; a++) offset[a] = clamped(offset[a], most[a]);
}

static void close_scroll(level_t *level);

/* Clay's scroll data for the window `id`. */
static Clay_ScrollContainerData scroll_data(uint32_t id)
{
    Clay_ElementId window;
    memset(&window, 0, sizeof(window));
    window.id = id;
    return Clay_GetScrollContainerData(window);
}

/* Each of the frame's areas' offsets read again from Clay as its layout is let go of (a reveal
 * or wgf_ui_set_scroll may have moved one after it was recorded). */
static void read_offsets(void)
{
    int i;
    for (i = 0; i < ui.here.scroll.area_count; i++) {
        wgf_ui_priv_area_t *area = &ui.here.scroll.areas[i];
        const Clay_ScrollContainerData data = scroll_data(area->window);
        if (data.found && data.scrollPosition != NULL) {
            area->offset[0] = -data.scrollPosition->x;
            area->offset[1] = -data.scrollPosition->y;
        }
    }
}

/* Where the window `id` was scrolled the frame before, into `offset`; left as it is if it wasn't
 * there. */
static void offset_before(uint32_t id, float offset[2])
{
    int i;
    for (i = 0; i < ui.here.scroll.before_count; i++) {
        if (ui.here.scroll.before[i].window == id) {
            offset[0] = ui.here.scroll.before[i].offset[0];
            offset[1] = ui.here.scroll.before[i].offset[1];
            return;
        }
    }
}

/* The frame's areas new to Clay passed the offsets they were laid out with, which Clay, making
 * their scroll data now, started at 0. */
static void keep_offsets(void)
{
    int i;
    for (i = 0; i < ui.here.scroll.area_count; i++) {
        const wgf_ui_priv_area_t *area = &ui.here.scroll.areas[i];
        Clay_ScrollContainerData data;
        if (!area->fresh) continue;
        data = scroll_data(area->window);
        if (data.found && data.scrollPosition != NULL) {
            data.scrollPosition->x = -area->offset[0];
            data.scrollPosition->y = -area->offset[1];
        }
    }
}

/* A scroll area opened, a list's too: `element` its id's, `name` its id, `width` by `height`
 * (0: the room left, at least `least` wide), padded by `padding`, drawn by `look` (NULL: its
 * content alone), scrolling the ways `ways`; its window the open level, for its content. */
static bool open_scroll(Clay_ElementId element, Clay_String name, float width, float height, float least,
                        float padding, void *look, bool focused, const bool ways[2], bool live)
{
    Clay_ElementDeclaration outer, row;
    const Clay_ElementId window = Clay_GetElementIdWithIndex(name, 0);
    const Clay_ScrollContainerData data = Clay_GetScrollContainerData(window);
    float view[2] = {0.0f, 0.0f}, content[2] = {0.0f, 0.0f}, offset[2] = {0.0f, 0.0f};
    level_t *level;
    int a;
    if (ui.depth == DEPTH_MAX) {
        wgf_log_error("wgf_ui: more than %d boxes inside each other", DEPTH_MAX);
        return false;
    }
    wgf_ui_priv_install_scrolling();
    if (ui.here.scroll.area_count == ui.here.scroll.area_capacity) {
        const int capacity = ui.here.scroll.area_capacity > 0 ? ui.here.scroll.area_capacity * 2 : 8;
        wgf_ui_priv_area_t *grown =
            (wgf_ui_priv_area_t *)realloc(ui.here.scroll.areas, sizeof(wgf_ui_priv_area_t) * (size_t)capacity);
        if (grown != NULL) {
            ui.here.scroll.areas = grown;
            ui.here.scroll.area_capacity = capacity;
        }
    }
    level = &ui.levels[ui.depth];
    memset(level, 0, sizeof(*level));
    level->bars[0] = Clay_GetElementIdWithIndex(name, 2);
    level->bars[1] = Clay_GetElementIdWithIndex(name, 1);
    ui.read_offsets = read_offsets;
    ui.keep_offsets = keep_offsets;
    if (data.found && data.scrollPosition != NULL) {
        view[0] = data.scrollContainerDimensions.width;
        view[1] = data.scrollContainerDimensions.height;
        content[0] = data.contentDimensions.width;
        content[1] = data.contentDimensions.height;
        offset[0] = -data.scrollPosition->x;
        offset[1] = -data.scrollPosition->y;
    }
    scroll_input(window.id, level->bars, ways, view, content, live, offset);
    /* new to Clay, its size unknown (held to none): where it was, if the layout was made anew */
    if (!data.found) offset_before(window.id, offset);
    if (data.found && data.scrollPosition != NULL) {
        data.scrollPosition->x = -offset[0];
        data.scrollPosition->y = -offset[1];
    }
    level->area = -1;
    /* for the next frame: under the pointer, laid out */
    if (ui.here.scroll.area_count < ui.here.scroll.area_capacity) {
        wgf_ui_priv_area_t *area = &ui.here.scroll.areas[ui.here.scroll.area_count++];
        level->area = ui.here.scroll.area_count - 1;
        area->bare = false;
        area->element = element.id;
        area->window = window.id;
        area->offset[0] = offset[0];
        area->offset[1] = offset[1];
        area->fresh = !data.found;
    }
    memset(&outer, 0, sizeof(outer));
    outer.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
    if (width > 0.0f) {
        sizing(&outer.layout.sizing.width, WGF_UI_SIZING_FIXED, width);
    } else {
        outer.layout.sizing.width.type = CLAY__SIZING_TYPE_GROW;
        outer.layout.sizing.width.size.minMax.min = least;
    }
    sizing(&outer.layout.sizing.height, height > 0.0f ? WGF_UI_SIZING_FIXED : WGF_UI_SIZING_GROW, height);
    outer.layout.padding.left = outer.layout.padding.right = pixels(padding);
    outer.layout.padding.top = outer.layout.padding.bottom = pixels(padding);
    outer.cornerRadius = corners(look != NULL ? ui.values[WGF_UI_VALUE_CORNER_RADIUS] : 0.0f);
    outer.custom.customData = look;
    ring(&outer, focused);
    open_element_with_id(element);
    configure_element(&outer);
    add_solid(element.id); /* the wheel over it is the UI's */
    memset(&row, 0, sizeof(row));
    row.layout.sizing.width.type = row.layout.sizing.height.type = CLAY__SIZING_TYPE_GROW;
    row.layout.layoutDirection = CLAY_LEFT_TO_RIGHT;
    open_element();
    configure_element(&row);
    open_element_with_id(window);
    level->kind = KIND_SCROLL;
    level->declaration.layout.sizing.width.type = level->declaration.layout.sizing.height.type =
        CLAY__SIZING_TYPE_GROW;
    level->declaration.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
    level->declaration.clip.horizontal = level->declaration.clip.vertical = true;
    level->declaration.clip.childOffset.x = -offset[0];
    level->declaration.clip.childOffset.y = -offset[1];
    level->close = close_scroll;
    level->window = window;
    level->first_focusable = ui.focusable_count;
    for (a = 0; a < 2; a++) {
        const float most = content[a] - view[a];
        const bool more = most > 0.5f;
        level->offset[a] = offset[a];
        level->shown[a] = ways[a] && (more || ui.values[WGF_UI_VALUE_SCROLL_BAR_ALWAYS] > 0.0f);
        if (!level->shown[a]) continue;
        level->thumbs[a][0] = more ? view[a] / content[a] : 1.0f; /* all in view: the thumb the whole track */
        level->thumbs[a][1] = more ? offset[a] / most : 0.0f;
        level->bar_states[a] = !live || !more                                         ? WGF_UI_STATE_DISABLED
                               : ui.here.scroll.held == window.id && ui.here.scroll.bar == a   ? WGF_UI_STATE_PRESSED
                               : Clay_PointerOver(level->bars[a])                    ? WGF_UI_STATE_HOVERED
                                                                                     : WGF_UI_STATE_NORMAL;
    }
    ui.depth++;
    return true;
}

static void draw_scroll_bar(const piece_t *piece, Clay_BoundingBox box);

/* A scroll area's bar across (0) or down (1). */
static void scroll_bar(const level_t *level, int a)
{
    Clay_ElementDeclaration bar;
    piece_t *piece;
    const float thickness = ui.values[WGF_UI_VALUE_SCROLL_BAR];
    memset(&bar, 0, sizeof(bar));
    sizing(a == 0 ? &bar.layout.sizing.width : &bar.layout.sizing.height, WGF_UI_SIZING_GROW, 0.0f);
    sizing(a == 0 ? &bar.layout.sizing.height : &bar.layout.sizing.width, WGF_UI_SIZING_FIXED, thickness);
    bar.custom.customData = add_piece(draw_scroll_bar, WGF_UI_WIDGET_SCROLL, level->bar_states[a]);
    piece = piece_at(bar.custom.customData);
    if (piece != NULL) {
        piece->on = a == 1;
        piece->size = level->thumbs[a][0];
        piece->value = level->thumbs[a][1];
    }
    open_element_with_id(level->bars[a]);
    configure_element(&bar);
    Clay__CloseElement();
}

/* A scroll area's close: the widget in it the focus moved to scrolled into view, and Page Up
 * or Down paging while the focus is in it, but on a list (shown from the next frame); its
 * window closed, and its bars beside and below it. */
static void close_scroll(level_t *level)
{
    const Clay_ScrollContainerData data = Clay_GetScrollContainerData(level->window);
    int i, at = -1;
    if (level->area >= 0) ui.here.scroll.areas[level->area].bare = ui.focusable_count == level->first_focusable;
    for (i = level->first_focusable; i < ui.focusable_count && at < 0; i++) {
        if (strcmp(ui.focusables[i].id, ui.here.focus) == 0) at = i;
    }
    if (at >= 0 && data.found && data.scrollPosition != NULL) {
        const float view[2] = {data.scrollContainerDimensions.width, data.scrollContainerDimensions.height};
        const float content[2] = {data.contentDimensions.width, data.contentDimensions.height};
        float offset[2];
        int a;
        offset[0] = level->offset[0];
        offset[1] = level->offset[1];
        if (ui.here.scroll.reveal) {
            Clay_ElementId focused;
            Clay_ElementData widget, window;
            memset(&focused, 0, sizeof(focused));
            focused.id = ui.focusables[at].element;
            widget = Clay_GetElementData(focused);
            window = Clay_GetElementData(level->window);
            if (widget.found && window.found) {
                const float margin = ui.values[WGF_UI_VALUE_FOCUS_WIDTH] * 3.0f;
                float laid[2], place[2];
                laid_out(level->window.id, offset, laid);
                place[0] = widget.boundingBox.x - window.boundingBox.x + laid[0];
                place[1] = widget.boundingBox.y - window.boundingBox.y + laid[1];
                for (a = 0; a < 2; a++) {
                    const float size = a == 0 ? widget.boundingBox.width : widget.boundingBox.height;
                    offset[a] = fminf(offset[a], place[a] - margin);
                    offset[a] = fmaxf(offset[a], place[a] + size + margin - view[a]);
                }
            }
        }
        if (ui.keys.page_down != ui.keys.page_up && ui.focusables[at].arrows != ARROWS_DOWN &&
            ui.focusables[at].arrows != ARROWS_ALL)
            offset[1] += ui.keys.page_down ? view[1] : -view[1];
        for (a = 0; a < 2; a++) {
            offset[a] = level->shown[a] ? clamped(offset[a], fmaxf(content[a] - view[a], 0.0f)) : level->offset[a];
        }
        data.scrollPosition->x = -offset[0];
        data.scrollPosition->y = -offset[1];
    }
    Clay__CloseElement(); /* the window */
    if (level->shown[1]) scroll_bar(level, 1);
    Clay__CloseElement(); /* the row */
    if (level->shown[0]) {
        Clay_ElementDeclaration row;
        memset(&row, 0, sizeof(row));
        row.layout.sizing.width.type = CLAY__SIZING_TYPE_GROW;
        row.layout.layoutDirection = CLAY_LEFT_TO_RIGHT;
        open_element();
        configure_element(&row);
        scroll_bar(level, 0);
        if (level->shown[1]) {
            Clay_ElementDeclaration corner;
            memset(&corner, 0, sizeof(corner));
            fixed(&corner, ui.values[WGF_UI_VALUE_SCROLL_BAR], 0.0f);
            open_element();
            configure_element(&corner);
            Clay__CloseElement();
        }
        Clay__CloseElement();
    }
    Clay__CloseElement(); /* the area */
}

/* An area that didn't have anything in it to focus, and more than it shows (both as the frame before
 * laid it out), takes the focus itself: focused, its arrows scroll it a row and the page
 * keys a page (helix-legacy's). Whether it is focused. */
static bool bare_area(const char *id, Clay_ElementId element, Clay_ElementId window)
{
    const Clay_ScrollContainerData data = Clay_GetScrollContainerData(window);
    answer_t answered;
    float most[2], by[2] = {0.0f, 0.0f};
    bool bare = false;
    int i;
    for (i = 0; i < ui.here.scroll.before_count; i++) {
        if (ui.here.scroll.before[i].window == window.id) bare = ui.here.scroll.before[i].bare;
    }
    if (!bare || !data.found || data.scrollPosition == NULL) return false;
    most[0] = data.contentDimensions.width - data.scrollContainerDimensions.width;
    most[1] = data.contentDimensions.height - data.scrollContainerDimensions.height;
    if (most[0] <= 0.5f && most[1] <= 0.5f) return false;
    answer(id, element, false, most[1] <= 0.5f ? ARROWS_ACROSS : most[0] <= 0.5f ? ARROWS_DOWN : ARROWS_ALL, false,
           &answered);
    if (!answered.focused) return false;
    if (ui.keys.more_right != ui.keys.more_left) by[0] = ui.keys.more_right ? row_height() : -row_height();
    if (ui.keys.more_down != ui.keys.more_up) by[1] = ui.keys.more_down ? row_height() : -row_height();
    if (ui.keys.page_down != ui.keys.page_up) {
        by[1] = ui.keys.page_down ? data.scrollContainerDimensions.height : -data.scrollContainerDimensions.height;
    }
    if (by[0] != 0.0f || by[1] != 0.0f) ui.here.focus_visible = true;
    data.scrollPosition->x -= by[0]; /* held to its content as it opens */
    data.scrollPosition->y -= by[1];
    return true;
}

bool wgf_ui_begin_scroll(const char *id, float width, float height)
{
    static const bool both[2] = {true, true};
    Clay_ElementId element;
    Clay_String name;
    if (!(width >= 0.0f) || !(height >= 0.0f) || !isfinite(width) || !isfinite(height)) return false;
    if (!widget_named(id, "wgf_ui_begin_scroll", &element, &name)) return false;
    return open_scroll(element, name, width, height, 0.0f, 0.0f, NULL,
                       bare_area(id, element, Clay_GetElementIdWithIndex(name, 0)), both, true);
}

bool wgf_ui_end_scroll(void)
{
    return close_level(KIND_SCROLL);
}

/* The Clay data of the scroll area or list `id`: false for one not laid out. */
static bool scroll_named(const char *id, Clay_ScrollContainerData *data)
{
    Clay_String name;
    if (!ui.started || id == NULL || id[0] == '\0') return false;
    name.isStaticallyAllocated = false;
    name.length = (int32_t)strlen(id);
    name.chars = id;
    *data = Clay_GetScrollContainerData(Clay_GetElementIdWithIndex(name, 0));
    return data->found && data->scrollPosition != NULL;
}

bool wgf_ui_set_scroll(const char *id, float x, float y)
{
    Clay_ScrollContainerData data;
    if (!isfinite(x) || !isfinite(y) || !scroll_named(id, &data)) return false;
    /* held to its content: 0 when the content is shorter than the area */
    data.scrollPosition->x =
        -clamped(x, fmaxf(data.contentDimensions.width - data.scrollContainerDimensions.width, 0.0f));
    data.scrollPosition->y =
        -clamped(y, fmaxf(data.contentDimensions.height - data.scrollContainerDimensions.height, 0.0f));
    ui.here.scroll.flung = 0;
    return true;
}

wgf_vec2_t wgf_ui_get_scroll(const char *id)
{
    Clay_ScrollContainerData data;
    if (!scroll_named(id, &data)) return wgf_vec2_make(0.0f, 0.0f);
    return wgf_vec2_make(-data.scrollPosition->x, -data.scrollPosition->y);
}

/* ---- text views -------------------------------------------------------------------------- */

static float line_height(float size);

/* The view `id`'s lines, made (empty) if it doesn't have one: NULL when out of memory. */
static text_view_t *text_view_named(const char *id)
{
    int i;
    for (i = 0; i < ui.view_count; i++) {
        if (strcmp(ui.views[i].id, id) == 0) return &ui.views[i];
    }
    if (ui.view_count == ui.view_capacity) {
        const int capacity = ui.view_capacity > 0 ? ui.view_capacity * 2 : 4;
        text_view_t *grown = (text_view_t *)realloc(ui.views, sizeof(text_view_t) * (size_t)capacity);
        if (grown == NULL) return NULL;
        ui.views = grown;
        ui.view_capacity = capacity;
    }
    memset(&ui.views[ui.view_count], 0, sizeof(text_view_t));
    wgf_core_priv_format(ui.views[ui.view_count].id, sizeof(ui.views[0].id), "%s", id);
    ui.views[ui.view_count].version = -1; /* never broken */
    return &ui.views[ui.view_count++];
}

/* One more line, bytes `start` to `end`, its spaces at its end left off. False when out of memory. */
static bool add_line(text_view_t *view, const char *text, int start, int end)
{
    while (end > start && text[end - 1] == ' ') end--;
    if (view->count == view->capacity) {
        const int capacity = view->capacity > 0 ? view->capacity * 2 : 64;
        int *starts = (int *)realloc(view->starts, sizeof(int) * (size_t)capacity);
        int *lengths;
        if (starts == NULL) return false;
        view->starts = starts;
        lengths = (int *)realloc(view->lengths, sizeof(int) * (size_t)capacity);
        if (lengths == NULL) return false;
        view->lengths = lengths;
        view->capacity = capacity;
    }
    view->starts[view->count] = start;
    view->lengths[view->count++] = end - start;
    return true;
}

static float width_of(const char *text, int length, float size)
{
    const char *line = terminated(text, length);
    return line != NULL ? wgf_font_measure(ui.font, line, size).x : 0.0f;
}

/* `text` broken into lines `wrap` wide at `size`: at each newline, and before a word that would
 * pass the width; a word wider than the width alone broken at a character. Each word measured
 * once, so a change costs the text's length. False when out of memory. */
static bool break_lines(text_view_t *view, const char *text, float wrap, float size)
{
    const float space = width_of(" ", 1, size);
    int at = 0;
    view->count = 0;
    while (true) { /* a paragraph: to its newline or the end */
        int start = at;
        float width = 0.0f;
        while (text[at] != '\0' && text[at] != '\n') {
            int end = at;
            float word;
            while (text[end] != '\0' && text[end] != '\n' && text[end] != ' ') end++;
            word = width_of(text + at, end - at, size);
            if (width > 0.0f && width + space + word > wrap) { /* the word on the next line */
                if (!add_line(view, text, start, at)) return false;
                start = at;
                width = 0.0f;
            }
            while (word > wrap && end - at > 1) { /* wider than a line: broken at a character */
                int cut = at + 1, fits = at;
                while (cut <= end) {
                    if (width_of(text + start, cut - start, size) > wrap) break;
                    fits = cut;
                    do cut++; while (cut < end && (text[cut] & 0xC0) == 0x80); /* whole UTF-8 characters */
                }
                if (fits <= start) { /* not even a character fits: one alone */
                    fits = start + 1;
                    while (fits < end && (text[fits] & 0xC0) == 0x80) fits++;
                }
                if (!add_line(view, text, start, fits)) return false;
                start = at = fits;
                word = width_of(text + at, end - at, size);
                width = 0.0f;
            }
            width += (width > 0.0f ? space : 0.0f) + word;
            at = end;
            while (text[at] == ' ') at++;
        }
        if (!add_line(view, text, start, at)) return false;
        if (text[at] == '\0') return true;
        at++; /* past the newline */
    }
}

static void spacer_of(float height)
{
    Clay_ElementDeclaration space;
    if (height <= 0.0f) return;
    memset(&space, 0, sizeof(space));
    sizing(&space.layout.sizing.width, WGF_UI_SIZING_GROW, 0.0f);
    sizing(&space.layout.sizing.height, WGF_UI_SIZING_FIXED, height);
    open_element();
    configure_element(&space);
    Clay__CloseElement();
}

bool wgf_ui_text_view(const char *id, wgf_text_buffer_t text, float width, float height, bool follow)
{
    static const bool down[2] = {false, true};
    Clay_ElementId element;
    Clay_String name;
    Clay_ScrollContainerData data;
    text_view_t *view;
    level_t *level;
    const char *chars;
    const float size = ui.values[WGF_UI_VALUE_TEXT_SIZE], line = line_height(size);
    const wgf_color_t color = ui.colors[WGF_UI_COLOR_TEXT];
    float wrap, total, end;
    bool at_end;
    int version, first, last, i;
    if (text == 0 || !(width >= 0.0f) || !(height >= 0.0f) || !isfinite(width) || !isfinite(height)) return false;
    if (!widget_named(id, "wgf_ui_text_view", &element, &name)) return false;
    view = text_view_named(id);
    if (view == NULL) {
        wgf_log_error("wgf_ui: out of memory for a text view");
        return false;
    }
    data = Clay_GetScrollContainerData(Clay_GetElementIdWithIndex(name, 0));
    at_end = !data.found || data.scrollPosition == NULL ||
             -data.scrollPosition->y >= data.contentDimensions.height - data.scrollContainerDimensions.height - 1.0f;
    if (!open_scroll(element, name, width, height, 0.0f, 0.0f, NULL,
                     bare_area(id, element, Clay_GetElementIdWithIndex(name, 0)), down, true)) {
        return false;
    }
    level = &ui.levels[ui.depth - 1];
    level->declaration.layout.childGap = 0;
    memset(&level->declaration.layout.padding, 0, sizeof(level->declaration.layout.padding));
    /* the width it wraps to, as last laid out, less the bar's room shown or not, so the bar
       coming and going never wraps it again */
    wrap = data.found ? data.scrollContainerDimensions.width : width;
    if (data.found && !level->shown[1]) wrap -= ui.values[WGF_UI_VALUE_SCROLL_BAR];
    version = wgf_text_buffer_get_version(text);
    chars = wgf_text_buffer_get_text(text);
    if (wrap <= 0.0f) {
        view->count = 0; /* nothing laid out yet: its lines from the next frame */
    } else if (view->buffer != text || view->version != version || view->wrap != wrap || view->size != size ||
               view->font != font_key()) {
        const bool grew = view->buffer == text && view->version != version;
        if (!break_lines(view, chars, wrap, size)) {
            wgf_log_error("wgf_ui: out of memory for a text view's lines");
            view->count = 0;
        }
        view->buffer = text;
        view->version = version;
        view->wrap = wrap;
        view->size = size;
        view->font = font_key();
        total = (float)view->count * line;
        if (follow && grew && at_end && data.found && data.scrollPosition != NULL) { /* kept at its end */
            end = total - data.scrollContainerDimensions.height;
            level->offset[1] = end > 0.0f ? end : 0.0f;
            data.scrollPosition->y = -level->offset[1];
            level->declaration.clip.childOffset.y = -level->offset[1];
        }
    }
    total = (float)view->count * line;
    first = (int)floorf(level->offset[1] / line);
    last = (int)ceilf((level->offset[1] + (data.found ? data.scrollContainerDimensions.height : height)) / line);
    if (first < 0) first = 0;
    if (last > view->count) last = view->count;
    if (first > last) first = last;
    spacer_of((float)first * line); /* the lines above the view: their room, not laid out */
    for (i = first; i < last; i++) {
        Clay_ElementDeclaration row;
        memset(&row, 0, sizeof(row));
        sizing(&row.layout.sizing.width, WGF_UI_SIZING_GROW, 0.0f);
        sizing(&row.layout.sizing.height, WGF_UI_SIZING_FIXED, line);
        open_element();
        configure_element(&row);
        if (view->lengths[i] > 0)
            text_slice(chars + view->starts[i], (size_t)view->lengths[i], size, color, CLAY_TEXT_WRAP_NONE, NULL);
        Clay__CloseElement();
    }
    spacer_of(total - (float)last * line); /* and below */
    return close_level(KIND_SCROLL);
}

static void draw_list_box(const piece_t *piece, Clay_BoundingBox box);
static void draw_list_item(const piece_t *piece, Clay_BoundingBox box);

/* A list's item, a dropdown's (`widget`), the first `length` bytes of `text`; `id` its Clay
 * id (NULL: none). */
static void list_item(const char *text, size_t length, int widget, int state, bool chosen, const Clay_ElementId *id)
{
    Clay_ElementDeclaration item;
    void *look = add_piece(draw_list_item, widget, state);
    piece_t *piece = piece_at(look);
    const float padding = ui.values[WGF_UI_VALUE_BUTTON_PADDING] * 0.5f;
    if (piece != NULL) piece->on = chosen;
    memset(&item, 0, sizeof(item));
    sizing(&item.layout.sizing.width, WGF_UI_SIZING_GROW, 0.0f);
    sizing(&item.layout.sizing.height, WGF_UI_SIZING_FIXED, row_height());
    item.layout.padding.left = item.layout.padding.right = pixels(padding);
    item.layout.childAlignment.y = CLAY_ALIGN_Y_CENTER;
    item.cornerRadius = corners(ui.values[WGF_UI_VALUE_CORNER_RADIUS] * 0.5f);
    item.custom.customData = look;
    if (id != NULL)
        open_element_with_id(*id);
    else
        open_element();
    configure_element(&item);
    if (length > 0)
        text_slice(text, length, 0.0f, dim(ui.colors[WGF_UI_COLOR_TEXT], state), CLAY_TEXT_WRAP_NONE, look);
    Clay__CloseElement();
}

int wgf_ui_list(const char *id, const char *items, int selected, int rows)
{
    static const bool down[2] = {false, true};
    Clay_ElementId element, window;
    Clay_String name;
    Clay_ScrollContainerData data;
    answer_t answered;
    const float row = row_height(), padding = floorf(ui.values[WGF_UI_VALUE_CORNER_RADIUS] * 0.5f);
    const char *at;
    float view, offset = 0.0f;
    int count = 0, over = -1, first, last, i;
    if (rows < 1 || !widget_named(id, "wgf_ui_list", &element, &name)) return selected;
    for (at = items; at != NULL && at[0] != '\0'; count++) {
        at = strchr(at, '\n');
        if (at != NULL) at++;
    }
    selected = selected < -1 ? -1 : selected >= count ? count - 1 : selected;
    view = row * (float)rows;
    window = Clay_GetElementIdWithIndex(name, 0);
    data = Clay_GetScrollContainerData(window);
    if (data.found && data.scrollPosition != NULL) offset = -data.scrollPosition->y;
    answer(id, element, Clay_PointerOver(element), ARROWS_DOWN, false, &answered);
    if (answered.state != WGF_UI_STATE_DISABLED) {
        const Clay_ElementData box = Clay_GetElementData(window);
        int step = 0;
        if (box.found && Clay_PointerOver(window) && row > 0.0f) {
            const float now[2] = {0.0f, offset};
            float laid[2];
            laid_out(window.id, now, laid);
            over = (int)floorf((ui.pointer_y - box.boundingBox.y + laid[1]) / row);
            if (over >= count) over = -1;
        }
        if (ui.pointer_pressed && answered.over) {
            ui.here.scroll.item = over;
            ui.here.scroll.item_chosen = over >= 0 && over == selected;
        }
        if (ui.pointer_released && answered.activated && over >= 0 && over == ui.here.scroll.item) {
            ui.last.activated = ui.here.scroll.item_chosen; /* a press and release on the chosen one again */
            selected = over;
        }
        if (answered.focused && ui.keys.activate && selected >= 0) ui.last.activated = true;
        if (answered.focused && ui.keys.more_down != ui.keys.more_up) step = ui.keys.more_down ? 1 : -1;
        if (answered.focused && ui.keys.page_down != ui.keys.page_up) step = ui.keys.page_down ? rows : -rows;
        if (step != 0 && count > 0) {
            selected = selected < 0 ? 0 : clamp_index(selected + step, count);
            ui.here.focus_visible = true;
            if (data.found && data.scrollPosition != NULL) { /* the chosen one into view */
                offset = fmaxf(fminf(offset, row * (float)selected), row * (float)(selected + 1) - view);
                data.scrollPosition->y = -offset;
            }
        }
    }
    if (!open_scroll(element, name, 0.0f, view + padding * 2.0f, ui.values[WGF_UI_VALUE_BUTTON_WIDTH], padding,
                     add_piece(draw_list_box, WGF_UI_WIDGET_LIST, answered.state), answered.focused, down,
                     answered.state != WGF_UI_STATE_DISABLED))
        return selected;
    offset = ui.levels[ui.depth - 1].offset[1];
    configure();
    first = row > 0.0f ? (int)floorf(offset / row) : 0; /* the items in view alone, the rest room */
    last = row > 0.0f ? (int)ceilf((offset + view) / row) : count;
    first = first < 0 ? 0 : first > count ? count : first;
    last = last < first ? first : last > count ? count : last;
    if (first > 0) wgf_ui_spacer(row * (float)first);
    for (i = 0, at = items; i < last && at != NULL; i++) {
        const char *end = strchr(at, '\n');
        if (i >= first) {
            const int state = answered.state == WGF_UI_STATE_DISABLED ? WGF_UI_STATE_DISABLED
                              : i == selected                          ? WGF_UI_STATE_PRESSED
                              : i == over                              ? WGF_UI_STATE_HOVERED
                                                                       : WGF_UI_STATE_NORMAL;
            list_item(at, end != NULL ? (size_t)(end - at) : strlen(at), WGF_UI_WIDGET_LIST, state, i == selected,
                      NULL);
        }
        at = end != NULL ? end + 1 : NULL;
    }
    if (last < count) wgf_ui_spacer(row * (float)(count - last));
    close_level(KIND_SCROLL);
    return selected;
}

/* ---- the popup layer ---------------------------------------------------------------- */

#define POPUP_Z 2000      /* a dropdown's list: over a modal */
#define TOOLTIP_Z 3000
#define TOOLTIP_WAIT 0.5f /* seconds the pointer or the focus rests on a widget before its tooltip shows */

/* A popup `width` by `height` hung from `anchor`, as it was last laid out: below it, or above
 * when the screen doesn't have room below and more above; its left at the anchor's (`centered`: its
 * center at the anchor's), moved across to stay on the screen. */
static void hang(Clay_ElementId anchor, float width, float height, bool centered, Clay_FloatingElementConfig *floating)
{
    const Clay_ElementData data = Clay_GetElementData(anchor);
    const float gap = ui.values[WGF_UI_VALUE_FOCUS_WIDTH];
    bool above = false;
    float shift = 0.0f;
    memset(floating, 0, sizeof(*floating));
    floating->attachTo = CLAY_ATTACH_TO_ELEMENT_WITH_ID;
    floating->parentId = anchor.id;
    if (data.found) {
        const Clay_BoundingBox box = data.boundingBox;
        /* on the screen less what its notch and corners cover */
        const float left = (float)ui.safe.left, right = ui.width - (float)ui.safe.right;
        const float below = ui.height - (float)ui.safe.bottom - (box.y + box.height);
        const float x = centered ? box.x + (box.width - width) * 0.5f : box.x;
        above = below < height + gap && box.y - (float)ui.safe.top > below;
        if (x + width > right) shift = right - width - x;
        if (x + shift < left) shift = left - x;
    }
    floating->attachPoints.parent =
        above ? (centered ? CLAY_ATTACH_POINT_CENTER_TOP : CLAY_ATTACH_POINT_LEFT_TOP)
              : (centered ? CLAY_ATTACH_POINT_CENTER_BOTTOM : CLAY_ATTACH_POINT_LEFT_BOTTOM);
    floating->attachPoints.element =
        above ? (centered ? CLAY_ATTACH_POINT_CENTER_BOTTOM : CLAY_ATTACH_POINT_LEFT_BOTTOM)
              : (centered ? CLAY_ATTACH_POINT_CENTER_TOP : CLAY_ATTACH_POINT_LEFT_TOP);
    floating->offset.x = shift;
    floating->offset.y = above ? -gap : gap;
}

static void draw_chevron(const piece_t *piece, Clay_BoundingBox box);
static void draw_popup(const piece_t *piece, Clay_BoundingBox box);

/* A dropdown's open list: its items, `selected` chosen and `hot` stepped to, hung from its face. */
static void dropdown_list(Clay_ElementId face, Clay_String name, const char *const *starts, const size_t *lengths,
                          int count, int selected)
{
    const Clay_ElementData laid = Clay_GetElementData(face);
    const Clay_ElementId list = Clay_GetElementIdWithIndex(name, CHOICES_MAX);
    const float inset = floorf(ui.values[WGF_UI_VALUE_CORNER_RADIUS] * 0.5f);
    const float padding = ui.values[WGF_UI_VALUE_BUTTON_PADDING] * 0.5f;
    Clay_ElementDeclaration box;
    float width = 0.0f, height;
    int i;
    for (i = 0; i < count; i++) {
        const char *line = terminated(starts[i], (int32_t)lengths[i]);
        if (line != NULL) width = fmaxf(width, wgf_font_measure(ui.font, line, ui.values[WGF_UI_VALUE_TEXT_SIZE]).x);
    }
    width = fmaxf(width + padding * 2.0f + inset * 2.0f, laid.found ? laid.boundingBox.width : 0.0f);
    height = row_height() * (float)count + inset * 2.0f;
    memset(&box, 0, sizeof(box));
    box.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
    box.layout.padding.left = box.layout.padding.right = box.layout.padding.top = box.layout.padding.bottom =
        pixels(inset);
    fixed(&box, width, height);
    hang(face, width, height, false, &box.floating);
    box.floating.zIndex = POPUP_Z;
    box.cornerRadius = corners(ui.values[WGF_UI_VALUE_CORNER_RADIUS]);
    box.custom.customData = add_piece(draw_popup, WGF_UI_WIDGET_POPUP, WGF_UI_STATE_NORMAL);
    open_element_with_id(list);
    configure_element(&box);
    add_solid(list.id);
    for (i = 0; i < count; i++) {
        const Clay_ElementId item = Clay_GetElementIdWithIndex(name, (uint32_t)i);
        const int state = i == selected                 ? WGF_UI_STATE_PRESSED
                          : i == ui.here.popups.dropdown.hot ? WGF_UI_STATE_HOVERED
                                                        : WGF_UI_STATE_NORMAL;
        list_item(starts[i], lengths[i], WGF_UI_WIDGET_DROPDOWN, state, i == selected, &item);
    }
    Clay__CloseElement();
    ui.here.popups.dropdown.list = list.id;
    ui.here.popups.dropdown.face = face.id;
}

int wgf_ui_dropdown(const char *id, const char *labels, int selected)
{
    const char *starts[CHOICES_MAX];
    size_t lengths[CHOICES_MAX];
    const int count = lines_of(labels, starts, lengths);
    const float size = ui.values[WGF_UI_VALUE_TEXT_SIZE] * 0.75f; /* its chevron's */
    Clay_ElementId element;
    Clay_ElementDeclaration declaration, chevron;
    Clay_String name;
    answer_t answered;
    piece_t *piece;
    void *look;
    bool was_open, open;
    int i, over = -1;
    if (count == 0 || !widget_named(id, "wgf_ui_dropdown", &element, &name)) return selected;
    wgf_ui_priv_install_popups();
    selected = clamp_index(selected, count);
    was_open = open = strcmp(ui.here.popups.dropdown.owner, id) == 0;
    for (i = 0; open && i < count && over < 0; i++) {
        if (Clay_PointerOver(Clay_GetElementIdWithIndex(name, (uint32_t)i))) over = i;
    }
    answer(id, element, Clay_PointerOver(element), open ? ARROWS_ALL : ARROWS_NONE, false, &answered);
    if (answered.state == WGF_UI_STATE_DISABLED || !answered.focused) open = false;
    if (open) {
        const bool moved =
            ui.pointer_x != ui.here.popups.dropdown.pointer[0] || ui.pointer_y != ui.here.popups.dropdown.pointer[1];
        if (over >= 0 && (moved || ui.pointer_pressed)) ui.here.popups.dropdown.hot = over;
        if (ui.keys.more_down != ui.keys.more_up) {
            ui.here.popups.dropdown.hot =
                clamp_index(ui.here.popups.dropdown.hot + (ui.keys.more_down ? 1 : -1), count);
            ui.here.focus_visible = true;
        }
        if (ui.pointer_pressed) ui.here.popups.dropdown.item = over;
        if (ui.keys.cancel) {
            open = false;
        } else if (ui.keys.activate) { /* the item stepped to */
            selected = ui.here.popups.dropdown.hot;
            open = false;
        } else if (ui.pointer_released && over >= 0 && over == ui.here.popups.dropdown.item) {
            selected = over;
            open = false;
        } else if (answered.activated) { /* its face pressed and released again */
            open = false;
        }
    } else if (answered.activated && !was_open) {
        open = true;
        ui.here.popups.dropdown.hot = selected;
        ui.here.popups.dropdown.item = -1;
    }
    ui.here.popups.dropdown.pointer[0] = ui.pointer_x;
    ui.here.popups.dropdown.pointer[1] = ui.pointer_y;
    if (open) {
        wgf_core_priv_format(ui.here.popups.dropdown.owner, sizeof(ui.here.popups.dropdown.owner), "%s", id);
        ui.here.popups.dropdown.seen = true;
    } else if (was_open) {
        ui.here.popups.dropdown.owner[0] = '\0';
    }
    look = add_piece(draw_face, WGF_UI_WIDGET_DROPDOWN, answered.state);
    face_layout(&declaration, look);
    declaration.layout.sizing.width.type = CLAY__SIZING_TYPE_FIT;
    declaration.layout.sizing.width.size.minMax.min = ui.values[WGF_UI_VALUE_BUTTON_WIDTH];
    ring(&declaration, answered.focused);
    open_element_with_id(element);
    configure_element(&declaration);
    add_solid(element.id);
    text_slice(starts[selected], lengths[selected], 0.0f, dim(ui.colors[WGF_UI_COLOR_BUTTON_TEXT], answered.state),
               CLAY_TEXT_WRAP_NONE, look);
    room(true, 0.0f);
    memset(&chevron, 0, sizeof(chevron));
    fixed(&chevron, size, size);
    chevron.custom.customData = add_piece(draw_chevron, WGF_UI_WIDGET_DROPDOWN, answered.state);
    piece = piece_at(chevron.custom.customData);
    if (piece != NULL) piece->on = open;
    open_element();
    configure_element(&chevron);
    Clay__CloseElement();
    Clay__CloseElement();
    if (open) dropdown_list(element, name, starts, lengths, count, selected);
    return selected;
}

/* A modal's close: its panel, then the dimmed screen it is on. */
static void close_modal(level_t *level)
{
    (void)level;
    Clay__CloseElement();
    Clay__CloseElement();
    ui.here.popups.modal.last = ui.focusable_count;
}

bool wgf_ui_begin_modal(const char *id)
{
    Clay_ElementId element, screen;
    Clay_ElementDeclaration dim_screen;
    Clay_String name;
    level_t *level;
    if (ui.here.popups.modal.seen || !widget_named(id, "wgf_ui_begin_modal", &element, &name)) return false;
    if (ui.depth == DEPTH_MAX) {
        wgf_log_error("wgf_ui: more than %d boxes inside each other", DEPTH_MAX);
        return false;
    }
    wgf_ui_priv_install_popups();
    screen = Clay_GetElementIdWithIndex(name, 0);
    memset(&dim_screen, 0, sizeof(dim_screen));
    dim_screen.layout.sizing.width.type = dim_screen.layout.sizing.height.type = CLAY__SIZING_TYPE_GROW;
    dim_screen.layout.childAlignment.x = CLAY_ALIGN_X_CENTER;
    dim_screen.layout.childAlignment.y = CLAY_ALIGN_Y_CENTER;
    dim_screen.layout.padding = ui.safe; /* the dim over the whole screen, its panel in the safe area */
    dim_screen.backgroundColor = clay_color(ui.colors[WGF_UI_COLOR_DIM]);
    dim_screen.floating.attachTo = CLAY_ATTACH_TO_ROOT; /* capturing the pointer: what is under it doesn't answer */
    dim_screen.floating.zIndex = MODAL_Z;
    open_element_with_id(screen);
    configure_element(&dim_screen);
    add_solid(screen.id);
    open_element_with_id(element);
    level = &ui.levels[ui.depth++];
    memset(level, 0, sizeof(*level));
    level->kind = KIND_MODAL;
    level->declaration.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
    panel_layout(level, WGF_UI_WIDGET_PANEL, draw_panel);
    level->close = close_modal;
    ui.here.popups.modal.seen = true;
    ui.here.popups.modal.first = ui.here.popups.modal.last = ui.focusable_count;
    return true;
}

bool wgf_ui_end_modal(void)
{
    return close_level(KIND_MODAL);
}

bool wgf_ui_is_modal_cancelled(void)
{
    /* open the frame before too: the press that opened it (Escape pausing a game) doesn't close it */
    return ui.begun && ui.here.popups.modal.seen && ui.here.popups.modal.was && ui.keys.cancel &&
           !ui.here.popups.dropdown.was_open;
}

bool wgf_ui_tooltip(const char *text)
{
    Clay_ElementDeclaration box;
    Clay_ElementId anchor;
    wgf_vec2_t size;
    float across_pad, down_pad;
    bool pointed;
    if (text == NULL || text[0] == '\0') return false;
    if (!ui.begun) {
        wgf_log_error("wgf_ui: wgf_ui_tooltip outside wgf_ui_begin and wgf_ui_end");
        return false;
    }
    if (ui.last.id[0] == '\0') return false;
    wgf_ui_priv_install_popups();
    pointed = (ui.last.over && !ui.pointer_down) || (ui.here.focus_visible && strcmp(ui.here.focus, ui.last.id) == 0);
    if (!pointed) return true;
    if (strcmp(ui.here.popups.tip.id, ui.last.id) != 0) { /* waits from the next frame, unless another is already */
        char *next = ui.here.popups.tip.next;
        if (next[0] == '\0') wgf_core_priv_format(next, sizeof(ui.here.popups.tip.next), "%s", ui.last.id);
        return true;
    }
    ui.here.popups.tip.seen = true;
    if (ui.here.clock - ui.here.popups.tip.since < TOOLTIP_WAIT) return true;
    size = wgf_font_measure(ui.font, text, ui.values[WGF_UI_VALUE_TEXT_SIZE]);
    across_pad = ui.values[WGF_UI_VALUE_BUTTON_PADDING] * 0.5f;
    down_pad = ui.values[WGF_UI_VALUE_BUTTON_PADDING] * 0.25f;
    memset(&box, 0, sizeof(box));
    memset(&anchor, 0, sizeof(anchor));
    anchor.id = ui.last.element;
    box.layout.padding.left = box.layout.padding.right = pixels(across_pad);
    box.layout.padding.top = box.layout.padding.bottom = pixels(down_pad);
    hang(anchor, size.x + across_pad * 2.0f, size.y + down_pad * 2.0f, true, &box.floating);
    box.floating.zIndex = TOOLTIP_Z;
    box.floating.pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH;
    box.cornerRadius = corners(ui.values[WGF_UI_VALUE_CORNER_RADIUS] * 0.5f);
    box.custom.customData = add_piece(draw_popup, WGF_UI_WIDGET_POPUP, WGF_UI_STATE_NORMAL);
    configure();
    open_element_with_id(Clay_GetElementId(CLAY_STRING("wgf-ui-tooltip"))); /* one at a time: a test finds it */
    configure_element(&box);
    text_element(text, 0.0f, ui.colors[WGF_UI_COLOR_TEXT], CLAY_TEXT_WRAP_NEWLINES, NULL);
    Clay__CloseElement();
    return true;
}

/* ---- text fields -------------------------------------------------------------------- */

#define CLICK_TIME 0.4f /* seconds from a press to the next of a double or triple press */
#define DOT 0.6f        /* a password's dot's advance, of the text size */

/* A line of text's height at `size`. */
static float line_height(float size)
{
    const float height = wgf_font_measure(ui.font, "A", size).y;
    return height > 0.0f ? height : size;
}

/* The caret's width at `size`. */
static float caret_width(float size)
{
    return fmaxf(1.0f, roundf(size / 16.0f));
}

/* How wide `field`'s first `bytes` are drawn at `size`: a password's as dots. */
static float field_width(const wgf_ui_priv_field_t *field, int bytes, bool masked, float size)
{
    const char *line;
    if (bytes <= 0) return 0.0f;
    if (masked) return (float)wgf_ui_priv_field_count(field->text, bytes) * size * DOT;
    line = terminated(field->text, bytes);
    return line != NULL ? wgf_font_measure(ui.font, line, size).x : 0.0f;
}

/* The byte between characters nearest `x` along the field's text, from its start. */
static int field_at(const wgf_ui_priv_field_t *field, float x, bool masked, float size)
{
    float before = 0.0f;
    int at = 0;
    while (at < field->length) {
        const int next = wgf_ui_priv_field_step(field->text, field->length, at, 1);
        const float width = field_width(field, next, masked, size);
        if (width >= x) return x - before < width - x ? at : next;
        before = width;
        at = next;
    }
    return field->length;
}

static bool held_either(wgf_keyboard_key_t a, wgf_keyboard_key_t b)
{
    return wgf_keyboard_is_down(a) || wgf_keyboard_is_down(b);
}

/* What this frame's keys do to a focused field: Ctrl's shortcuts and words, Cmd's and Alt's
 * on macOS. Ctrl with Alt is AltGr, whose characters are typed. */
static void field_keys(wgf_ui_priv_edit_t *edit, int most, bool masked)
{
    const wgf_window_os_t os = wgf_window_get_os();
    const bool mac = os == WGF_WINDOW_OS_MACOS || os == WGF_WINDOW_OS_IOS;
    const bool ctrl = held_either(WGF_KEY_LEFT_CONTROL, WGF_KEY_RIGHT_CONTROL);
    const bool alt = held_either(WGF_KEY_LEFT_ALT, WGF_KEY_RIGHT_ALT);
    const bool super = held_either(WGF_KEY_LEFT_SUPER, WGF_KEY_RIGHT_SUPER);
    const bool command = mac ? super : ctrl && !alt;
    const bool shift = held_either(WGF_KEY_LEFT_SHIFT, WGF_KEY_RIGHT_SHIFT);
    const bool z = command && wgf_keyboard_is_pressed(WGF_KEY_Z);
    memset(edit, 0, sizeof(*edit));
    edit->typed = command ? "" : wgf_input_get_chars();
    edit->left = ui.keys.more_left;
    edit->right = ui.keys.more_right;
    edit->home = wgf_keyboard_is_repeated(WGF_KEY_HOME) || (mac && super && edit->left);
    edit->end = wgf_keyboard_is_repeated(WGF_KEY_END) || (mac && super && edit->right);
    if (mac && super) edit->left = edit->right = false;
    edit->back = wgf_keyboard_is_repeated(WGF_KEY_BACKSPACE);
    edit->forward = wgf_keyboard_is_repeated(WGF_KEY_DELETE);
    edit->word = mac ? alt : ctrl;
    edit->shift = shift;
    edit->all = command && wgf_keyboard_is_pressed(WGF_KEY_A);
    edit->copy = command && wgf_keyboard_is_pressed(WGF_KEY_C);
    edit->cut = command && wgf_keyboard_is_pressed(WGF_KEY_X);
    edit->paste = command && wgf_keyboard_is_pressed(WGF_KEY_V);
    edit->undo = z && !shift;
    edit->redo = (z && shift) || (command && wgf_keyboard_is_pressed(WGF_KEY_Y));
    edit->most = most;
    edit->masked = masked;
}

/* A press on a field: the caret placed where it is (Shift: the selection extended to it); a
 * second soon after selects the word, a third the whole. */
static void field_press(wgf_ui_priv_field_t *field, float x, bool masked, float size)
{
    const int at = field_at(field, x, masked, size);
    const bool again = ui.here.clock - field->click_at <= CLICK_TIME &&
                       fabsf(ui.pointer_x - field->click_x) <= DRAG_SLOP * 2.0f &&
                       fabsf(ui.pointer_y - field->click_y) <= DRAG_SLOP * 2.0f;
    field->clicks = again ? field->clicks % 3 + 1 : 1;
    field->click_at = ui.here.clock;
    field->click_x = ui.pointer_x;
    field->click_y = ui.pointer_y;
    if (field->clicks == 1) {
        const bool shift = held_either(WGF_KEY_LEFT_SHIFT, WGF_KEY_RIGHT_SHIFT);
        wgf_ui_priv_field_place(field, at, shift ? field->anchor : at, ui.here.clock);
    } else if (field->clicks == 2 && !masked) {
        int start, end;
        wgf_ui_priv_field_word(field, at, &start, &end);
        wgf_ui_priv_field_place(field, end, start, ui.here.clock);
    } else {
        wgf_ui_priv_field_place(field, field->length, 0, ui.here.clock);
    }
}

static void draw_field(const piece_t *piece, Clay_BoundingBox box);

/* The field's text, changed by its player or cut to its most, given to its buffer. */
static void written(wgf_ui_priv_field_t *field, wgf_text_buffer_t buffer)
{
    if (wgf_text_buffer_set_text(buffer, field->text)) field->version = wgf_text_buffer_get_version(buffer);
}

static bool text_field(const char *what, const char *id, wgf_text_buffer_t buffer, const char *placeholder,
                       int max_length, bool masked)
{
    Clay_ElementId element;
    Clay_ElementDeclaration declaration;
    Clay_ElementData laid;
    answer_t answered;
    wgf_ui_priv_field_t *field;
    piece_t *piece;
    const float size = ui.values[WGF_UI_VALUE_TEXT_SIZE], padding = ui.values[WGF_UI_VALUE_BUTTON_PADDING] * 0.5f;
    const bool visible = ui.here.focus_visible;
    float left = 0.0f, inside = 0.0f, caret;
    bool submitted = false, editable;
    int state, version, length;
    if (buffer == 0 || !widget_id(id, what, &element)) return false;
    field = wgf_ui_priv_field(id, true);
    if (field == NULL) {
        wgf_log_error("wgf_ui: out of memory for a text field");
        return false;
    }
    /* the buffer's text taken when it changed outside the field: set, added to, loaded, or another buffer */
    version = wgf_text_buffer_get_version(buffer);
    editable = version != 0; /* READY: a buffer loading, failed, or released shows "" and doesn't accept anything */
    if (field->buffer != buffer || field->version != version) {
        if (!wgf_ui_priv_field_take(field, wgf_text_buffer_get_text(buffer))) {
            wgf_log_error("wgf_ui: out of memory for a text field");
            return false;
        }
        field->buffer = buffer;
        field->version = version;
    }
    length = field->length;
    wgf_ui_priv_field_limit(field, max_length);
    if (field->length != length) written(field, buffer);
    answer(id, element, Clay_PointerOver(element), ARROWS_ACROSS, true, &answered);
    laid = Clay_GetElementData(element);
    if (laid.found) {
        left = laid.boundingBox.x + padding;
        inside = fmaxf(laid.boundingBox.width - padding * 2.0f, 0.0f);
    }
    if (answered.focused) {
        ui.here.focus_visible = visible; /* Space and Enter type in it, not moving the focus */
        if (ui.pointer_pressed && !answered.over) { /* a press off it releases the focus */
            ui.here.focus[0] = '\0';
            answered.focused = false;
        }
    }
    if (answered.state != WGF_UI_STATE_DISABLED) {
        if (ui.pointer_pressed && answered.over) {
            field_press(field, ui.pointer_x - left + field->scroll, masked, size);
        } else if (answered.held && field->clicks == 1) { /* a drag selects */
            wgf_ui_priv_field_place(field, field_at(field, ui.pointer_x - left + field->scroll, masked, size),
                                    field->anchor, ui.here.clock);
        }
        if (answered.focused && editable) {
            wgf_ui_priv_edit_t edit;
            if (!field->was_focused && ui.here.focus_visible) {
                wgf_ui_priv_field_place(field, field->length, 0, ui.here.clock);
            }
            field_keys(&edit, max_length, masked);
            if (wgf_ui_priv_field_edit(field, &edit, ui.here.clock)) written(field, buffer);
            submitted = wgf_keyboard_is_pressed(WGF_KEY_ENTER) || wgf_keyboard_is_pressed(WGF_KEY_KP_ENTER);
        }
    }
    field->was_focused = answered.focused;
    caret = field_width(field, field->caret, masked, size);
    if (inside > 0.0f) { /* the caret kept in view */
        const float total = field_width(field, field->length, masked, size), bar = caret_width(size);
        if (caret + bar - field->scroll > inside) field->scroll = caret + bar - inside;
        if (caret < field->scroll) field->scroll = caret;
        field->scroll = clamped(field->scroll, fmaxf(total + bar - inside, 0.0f));
    }
    state = answered.state == WGF_UI_STATE_DISABLED ? WGF_UI_STATE_DISABLED
            : answered.focused                       ? WGF_UI_STATE_PRESSED
                                                     : answered.state;
    if (state == WGF_UI_STATE_PRESSED && laid.found) {
        ui.typing.wanted = true;
        ui.typing.x = ui.origin_x + left + caret - field->scroll;
        ui.typing.y = ui.origin_y + laid.boundingBox.y;
        ui.typing.height = laid.boundingBox.height;
    }
    memset(&declaration, 0, sizeof(declaration));
    declaration.layout.sizing.width.type = CLAY__SIZING_TYPE_GROW;
    declaration.layout.sizing.width.size.minMax.min = ui.values[WGF_UI_VALUE_BUTTON_WIDTH];
    sizing(&declaration.layout.sizing.height, WGF_UI_SIZING_FIXED, line_height(size) + padding * 2.0f);
    declaration.cornerRadius = corners(ui.values[WGF_UI_VALUE_CORNER_RADIUS]);
    declaration.custom.customData = add_piece(draw_field, WGF_UI_WIDGET_TEXT, state);
    piece = piece_at(declaration.custom.customData);
    if (piece != NULL) {
        piece->field = field;
        piece->masked = masked;
        piece->invalid = ui.invalid;
        piece->focused = state == WGF_UI_STATE_PRESSED;
        piece->placeholder =
            placeholder != NULL && placeholder[0] != '\0' ? keep(placeholder, strlen(placeholder)) : NULL;
    }
    ring(&declaration, answered.focused);
    open_element_with_id(element);
    configure_element(&declaration);
    add_solid(element.id);
    Clay__CloseElement();
    return submitted;
}

bool wgf_ui_text_field(const char *id, wgf_text_buffer_t text, const char *placeholder, int max_length)
{
    return text_field("wgf_ui_text_field", id, text, placeholder, max_length, false);
}

bool wgf_ui_password_field(const char *id, wgf_text_buffer_t text, const char *placeholder, int max_length)
{
    return text_field("wgf_ui_password_field", id, text, placeholder, max_length, true);
}

bool wgf_ui_set_invalid(bool invalid)
{
    if (!ui.begun) return false;
    ui.invalid = invalid;
    return true;
}

bool wgf_ui_is_invalid(void)
{
    return ui.begun && ui.invalid;
}

/* ---- the frame ---------------------------------------------------------------------- */

static bool any_pad(wgf_gamepad_button_t button)
{
    int pad;
    for (pad = 0; pad < 4; pad++) {
        if (wgf_gamepad_is_pressed(pad, button)) return true;
    }
    return false;
}

/* A target's UI's input: the pointer given it, pressed as the mouse's left button is, or
 * none (far off it); no keys or pads, which stay the screen UI's. */
static void read_target_input(void)
{
    const bool pointed = ui.target_pointed;
    ui.pointer_x = pointed ? ui.target_x : -1e9f;
    ui.pointer_y = pointed ? ui.target_y : -1e9f;
    ui.pointer_down = pointed && wgf_mouse_is_down(WGF_MOUSE_BUTTON_LEFT);
    ui.pointer_pressed = pointed && wgf_mouse_is_pressed(WGF_MOUSE_BUTTON_LEFT);
    ui.pointer_released = wgf_mouse_is_released(WGF_MOUSE_BUTTON_LEFT); /* a press let go off it too */
    memset(&ui.keys, 0, sizeof(ui.keys));
}

static void read_input(void)
{
    const wgf_vec2_t pointer = wgf_mouse_get_position();
    const bool shift = wgf_keyboard_is_down(WGF_KEY_LEFT_SHIFT) || wgf_keyboard_is_down(WGF_KEY_RIGHT_SHIFT);
    const bool tab = wgf_keyboard_is_pressed(WGF_KEY_TAB);
    const bool pad_up = any_pad(WGF_GAMEPAD_BUTTON_DPAD_UP), pad_down = any_pad(WGF_GAMEPAD_BUTTON_DPAD_DOWN);
    const bool pad_left = any_pad(WGF_GAMEPAD_BUTTON_DPAD_LEFT), pad_right = any_pad(WGF_GAMEPAD_BUTTON_DPAD_RIGHT);
    ui.pointer_x = pointer.x - ui.origin_x; /* in the layout's coordinates, which start at the visible area */
    ui.pointer_y = pointer.y - ui.origin_y;
    ui.pointer_down = wgf_mouse_is_down(WGF_MOUSE_BUTTON_LEFT);
    ui.pointer_pressed = wgf_mouse_is_pressed(WGF_MOUSE_BUTTON_LEFT);
    ui.pointer_released = wgf_mouse_is_released(WGF_MOUSE_BUTTON_LEFT);
    ui.keys.activate = wgf_keyboard_is_pressed(WGF_KEY_ENTER) || wgf_keyboard_is_pressed(WGF_KEY_KP_ENTER) ||
                       wgf_keyboard_is_pressed(WGF_KEY_SPACE) || any_pad(WGF_GAMEPAD_BUTTON_SOUTH);
    ui.keys.cancel = wgf_keyboard_is_pressed(WGF_KEY_ESCAPE) || any_pad(WGF_GAMEPAD_BUTTON_EAST);
    ui.keys.tab_next = tab && !shift;
    ui.keys.tab_previous = tab && shift;
    ui.keys.up = wgf_keyboard_is_pressed(WGF_KEY_UP) || pad_up;
    ui.keys.down = wgf_keyboard_is_pressed(WGF_KEY_DOWN) || pad_down;
    ui.keys.left = wgf_keyboard_is_pressed(WGF_KEY_LEFT) || pad_left;
    ui.keys.right = wgf_keyboard_is_pressed(WGF_KEY_RIGHT) || pad_right;
    ui.keys.more_up = wgf_keyboard_is_repeated(WGF_KEY_UP) || pad_up;
    ui.keys.more_down = wgf_keyboard_is_repeated(WGF_KEY_DOWN) || pad_down;
    ui.keys.more_left = wgf_keyboard_is_repeated(WGF_KEY_LEFT) || pad_left;
    ui.keys.more_right = wgf_keyboard_is_repeated(WGF_KEY_RIGHT) || pad_right;
    ui.keys.page_up = wgf_keyboard_is_repeated(WGF_KEY_PAGE_UP);
    ui.keys.page_down = wgf_keyboard_is_repeated(WGF_KEY_PAGE_DOWN);
}

/* The root's padding: the visible area less the safe area (wgf_presentation_get_safe_visible),
 * each edge rounded in to a whole logical pixel. */
static void safe_padding(void)
{
    float x, y, width, height;
    float edges[4];
    uint16_t *sides[4];
    int i;
    wgf_gfx_priv_render_get_safe_visible(&x, &y, &width, &height);
    edges[0] = x - ui.origin_x;
    edges[1] = ui.origin_x + ui.width - (x + width);
    edges[2] = y - ui.origin_y;
    edges[3] = ui.origin_y + ui.height - (y + height);
    sides[0] = &ui.safe.left;
    sides[1] = &ui.safe.right;
    sides[2] = &ui.safe.top;
    sides[3] = &ui.safe.bottom;
    for (i = 0; i < 4; i++) {
        const float edge = ceilf(edges[i] - 0.01f);
        *sides[i] = (uint16_t)(edge > 0.0f ? (edge < 65535.0f ? edge : 65535.0f) : 0.0f);
    }
}

/* The UI begun: the screen's, or a target's whose surface is swapped in (wgf_ui_priv_enter),
 * its input read by `read` (a target's names read_target_input, so only it links that). */
static bool begin_ui(void (*read)(void))
{
    level_t *root;
    Clay_Dimensions dimensions;
    Clay_Vector2 pointer;
    if (ui.here.grow_elements > 0 || ui.here.grow_words) grow_layout();
    ui.element_count = 0;
#ifndef NDEBUG
    ui.fixed_count = 0;
#endif
    ui.clay_full = false;
    for (ui.block = ui.blocks; ui.block != NULL; ui.block = ui.block->next) ui.block->used = 0;
    ui.block = ui.blocks;
    ui.focusable_count = ui.solid_count = ui.piece_count = 0;
    ui.here.focus_seen = false;
    ui.disabled = ui.invalid = false;
    ui.typing.wanted = false;
    ui.hovering = false;
    ui.last.id[0] = '\0';
    ui.here.clock += (float)wgf_platform_priv_get_frame_duration();
    wgf_gfx_priv_render_get_visible(&ui.origin_x, &ui.origin_y, &dimensions.width, &dimensions.height);
    ui.width = dimensions.width;
    ui.height = dimensions.height;
    safe_padding();
    read();
    Clay_SetLayoutDimensions(dimensions);
    pointer.x = ui.pointer_x;
    pointer.y = ui.pointer_y;
    Clay_SetPointerState(pointer, ui.pointer_down);
    if (popup_hooks != NULL)
        popup_hooks->begin(&ui.here.popups, &ui.pointer_pressed, &ui.pointer_down, &ui.pointer_released);
    ui.here.scroll.reveal = ui.here.scroll.reveal_next;
    ui.here.scroll.reveal_next = false;
    if (scroll_frame != NULL) scroll_frame(&ui.here.scroll, ui.pointer_pressed, ui.pointer_down);
    Clay_BeginLayout();
    open_element();
    root = &ui.levels[0];
    memset(root, 0, sizeof(*root));
    root->kind = KIND_ROOT;
    root->declaration.layout.sizing.width.type = CLAY__SIZING_TYPE_GROW;
    root->declaration.layout.sizing.height.type = CLAY__SIZING_TYPE_GROW;
    root->declaration.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
    root->declaration.layout.childAlignment.x = CLAY_ALIGN_X_CENTER;
    root->declaration.layout.childAlignment.y = CLAY_ALIGN_Y_CENTER;
    root->declaration.layout.childGap = pixels(ui.values[WGF_UI_VALUE_GAP]);
    root->declaration.layout.padding = ui.safe; /* widgets in the safe area; a modal's dim over all */
    ui.depth = 1;
    ui.begun = true;
    return true;
}

/* Whether a UI may begin now; `who` names the call refused. */
static bool may_begin(const char *who)
{
    if (ui.begun) {
        wgf_log_error("%s: a UI is already begun", who);
        return false;
    }
    if (!wgf_gfx_priv_is_in_frame() && !wgf_gfx_priv_render_is_lost()) { /* lost: laid out, drawing nothing */
        wgf_log_error("%s: outside a frame (call it in the frame callback)", who);
        return false;
    }
    return start();
}

bool wgf_ui_priv_can_begin(const char *who)
{
    return may_begin(who);
}

bool wgf_ui_begin(void)
{
    if (!may_begin("wgf_ui_begin")) return false;
    return begin_ui(read_input);
}

size_t wgf_ui_priv_surface_size(void)
{
    return sizeof(surface_t);
}

bool wgf_ui_priv_enter(void *surface, void *screen, wgf_texture_t target, bool pointed, float x, float y,
                       void (*end)(void))
{
    surface_t *own = (surface_t *)surface;
    if (!may_begin("wgf_ui_begin_target")) return false;
    if (own->clay == NULL) { /* its first frame: a layout of its own, small until it grows */
        own->clay = make_layout(ELEMENTS_FIRST, WORDS_FIRST, &own->memory, "wgf_ui_begin_target");
        Clay_SetCurrentContext(ui.here.clay);
        if (own->clay == NULL) return false;
        own->elements = ELEMENTS_FIRST;
        own->words = WORDS_FIRST;
    }
    memcpy(screen, &ui.here, sizeof(surface_t));
    memcpy(&ui.here, own, sizeof(surface_t));
    Clay_SetCurrentContext(ui.here.clay);
    ui.target = target;
    ui.target_pointed = pointed;
    ui.target_x = x;
    ui.target_y = y;
    ui.target_end = end;
    if (begin_ui(read_target_input)) return true;
    wgf_ui_priv_leave(surface, screen);
    return false;
}

void wgf_ui_priv_leave(void *surface, const void *screen)
{
    memcpy(surface, &ui.here, sizeof(surface_t));
    memcpy(&ui.here, screen, sizeof(surface_t));
    Clay_SetCurrentContext(ui.here.clay);
    ui.target = 0;
    ui.target_end = NULL;
}

void wgf_ui_priv_free_surface(void *surface)
{
    surface_t *own = (surface_t *)surface;
    free(own->memory);
    free(own->scroll.areas);
    free(own->scroll.before);
    memset(own, 0, sizeof(*own));
}

void wgf_ui_priv_set_targets_stop(void (*release)(void))
{
    ui.targets_stop = release;
}

/* The focusable nearest the one at `from` the way (dx, dy) points (a unit along an axis), as
 * this frame laid them out: of those whose centers are that way, the least distance along
 * it plus twice the distance across (helix-legacy's); -1 for none. */
static int nearest(int from, float dx, float dy, int lo, int hi)
{
    Clay_ElementId id;
    Clay_ElementData a, b;
    float best = 0.0f;
    int i, found = -1;
    memset(&id, 0, sizeof(id));
    id.id = ui.focusables[from].element;
    a = Clay_GetElementData(id);
    if (!a.found) return -1;
    for (i = lo; i < hi; i++) {
        float x, y, along, across, score;
        if (i == from) continue;
        id.id = ui.focusables[i].element;
        b = Clay_GetElementData(id);
        if (!b.found) continue;
        x = (b.boundingBox.x + b.boundingBox.width * 0.5f) - (a.boundingBox.x + a.boundingBox.width * 0.5f);
        y = (b.boundingBox.y + b.boundingBox.height * 0.5f) - (a.boundingBox.y + a.boundingBox.height * 0.5f);
        along = x * dx + y * dy;
        across = fabsf(x * dy - y * dx);
        if (along < 1.0f) continue;
        score = along + 2.0f * across;
        if (found < 0 || score < best) {
            best = score;
            found = i;
        }
    }
    return found;
}

const char *wgf_ui_priv_focusable_id(int index)
{
    return index >= 0 && index < ui.focusable_count ? ui.focusables[index].id : "";
}

/* The frame's widget named `id`; -1 for none. */
int wgf_ui_priv_focusable_named(const char *id)
{
    int i;
    for (i = 0; i < ui.focusable_count; i++) {
        if (strcmp(ui.focusables[i].id, id) == 0) return i;
    }
    return -1;
}

/* The focus moved: by an arrow the focused widget doesn't retain, to the nearest widget that
 * way, else through the frame's widgets in order (Down and Right the next, Up and Left the
 * one before), wrapping; by Tab and Shift+Tab, in order. The first press places it on the
 * first or the last. While a modal is given, its widgets alone: the focus placed on its first
 * as it opens, and given back as it closes. */
static void navigate(void)
{
    int at, arrows, to, lo = 0, hi = ui.focusable_count;
    float dx = 0.0f, dy = 0.0f;
    bool next, previous;
    if (!ui.here.focus_seen && !ui.here.focus_fresh) ui.here.focus[0] = '\0';
    ui.here.focus_fresh = false;
    at = ui.here.focus[0] != '\0' ? wgf_ui_priv_focusable_named(ui.here.focus) : -1;
    if (popup_hooks != NULL && popup_hooks->focus(&ui.here.popups, ui.here.focus, &at, &lo, &hi)) {
        ui.here.scroll.reveal_next = true;
    }
    arrows = at >= 0 ? ui.focusables[at].arrows : ARROWS_NONE;
    if (arrows != ARROWS_DOWN && arrows != ARROWS_ALL && ui.keys.down != ui.keys.up) dy = ui.keys.down ? 1.0f : -1.0f;
    else if (arrows != ARROWS_ACROSS && arrows != ARROWS_ALL && ui.keys.right != ui.keys.left)
        dx = ui.keys.right ? 1.0f : -1.0f;
    next = ui.keys.tab_next || dx > 0.0f || dy > 0.0f;
    previous = ui.keys.tab_previous || dx < 0.0f || dy < 0.0f;
    if (next == previous || hi <= lo) return;
    if (at < 0) {
        to = next ? lo : hi - 1;
    } else {
        to = ui.keys.tab_next || ui.keys.tab_previous ? -1 : nearest(at, dx, dy, lo, hi);
        if (to < 0) to = lo + (at - lo + (next ? 1 : hi - lo - 1)) % (hi - lo);
    }
    wgf_core_priv_format(ui.here.focus, sizeof(ui.here.focus), "%s", ui.focusables[to].id);
    ui.here.focus_visible = true;
    ui.here.scroll.reveal_next = true;
}

/* Whether last frame's screen UI drew a box, panel, or widget at a point (logical pixels):
 * a finger landing there is the UI's, not an on-screen stick's (the input layer's UI hit). */
static bool hit(float x, float y)
{
    int i;
    if (!ui.captured) return false;
    x -= ui.origin_x;
    y -= ui.origin_y;
    for (i = 0; i < ui.solid_count; i++) {
        Clay_ElementId id;
        Clay_ElementData data;
        memset(&id, 0, sizeof(id));
        id.id = ui.solids[i];
        data = Clay_GetElementData(id);
        if (data.found && x >= data.boundingBox.x && y >= data.boundingBox.y &&
            x < data.boundingBox.x + data.boundingBox.width && y < data.boundingBox.y + data.boundingBox.height) {
            return true;
        }
    }
    return false;
}

static void capture(void)
{
    bool pointer = ((ui.here.pressed[0] != '\0' || ui.here.scroll.held != 0) && ui.pointer_down) || ui.hovering;
    int i;
    for (i = 0; i < ui.solid_count && !pointer; i++) {
        Clay_ElementId id;
        memset(&id, 0, sizeof(id));
        id.id = ui.solids[i];
        pointer = Clay_PointerOver(id);
    }
    if (!ui.pointer_down) ui.here.pressed[0] = '\0';
    wgf_input_set_pointer_captured(pointer);
    wgf_input_set_keyboard_captured(ui.here.focus[0] != '\0');
    ui.captured = true;
    wgf_platform_priv_input_set_ui_hit(0, hit);
}

/* ---- drawing ------------------------------------------------------------------------ */

/* A rectangle with rounded corners as an outline's points, inset by `inset`, into `out`
 * (room for 4 * (SEGMENTS + 1) points); how many floats it filled. */
#define SEGMENTS 6
static int rounded(Clay_BoundingBox box, Clay_CornerRadius radius, float inset, float *out)
{
    const float x0 = box.x + inset, y0 = box.y + inset, x1 = box.x + box.width - inset, y1 = box.y + box.height - inset;
    const float most = fminf(x1 - x0, y1 - y0) * 0.5f;
    const float r[4] = {radius.topLeft, radius.topRight, radius.bottomRight, radius.bottomLeft};
    const float cx[4] = {x0, x1, x1, x0}, cy[4] = {y0, y0, y1, y1};
    /* a quarter turn's cosines at each fifteen degrees (its sines, the same from the end): no
       trigonometry linked for corners */
    static const float quarter[SEGMENTS + 1] = {1.0f,        0.96592583f, 0.86602540f, 0.70710678f,
                                                0.5f,        0.25881905f, 0.0f};
    int corner, s, n = 0;
    for (corner = 0; corner < 4; corner++) {
        const float rr = fmaxf(0.0f, fminf(r[corner] - inset, most));
        const float ox = corner == 0 || corner == 3 ? rr : -rr, oy = corner < 2 ? rr : -rr;
        for (s = 0; s <= SEGMENTS; s++) {
            /* from the corner's start (the top left's at a half turn, then a quarter on each) */
            const float c = quarter[s], t = quarter[SEGMENTS - s];
            const float dx = corner == 0 ? -c : corner == 1 ? t : corner == 2 ? c : -t;
            const float dy = corner == 0 ? -t : corner == 1 ? -c : corner == 2 ? t : c;
            out[n++] = cx[corner] + ox + dx * rr;
            out[n++] = cy[corner] + oy + dy * rr;
            if (rr == 0.0f) break;
        }
    }
    return n;
}

/* A rectangle in a color, its corners rounded by `radius`. */
static void flat(Clay_BoundingBox box, float radius, wgf_color_t color)
{
    float points[8 * (SEGMENTS + 1)];
    if (box.width <= 0.0f || box.height <= 0.0f) return;
    wgf_draw_polygon(points, rounded(box, corners(radius), 0.0f, points), faded(color));
}

/* A widget's part drawn from its skin; false, not drawing anything, for one without. */
static bool skinned(int widget, int which, int state, Clay_BoundingBox box)
{
    return skins != NULL && widget >= 0 &&
           skins->draw(widget, which, state, box.x, box.y, box.width, box.height, 1.0f - ui.fade);
}

/* A widget's part painted from its skin, else in `color`, rounded by `radius`: but for a
 * widget whose base is art, whose other parts are drawn from art alone (a skinned slider
 * with no fill skin doesn't have one, as helix-raylib's). */
static void paint(int widget, int which, int state, Clay_BoundingBox box, wgf_color_t color, float radius)
{
    if (skinned(widget, which, state, box)) return;
    if (which != WGF_UI_PART_BASE && skins != NULL && widget >= 0 && skins->has(widget, WGF_UI_PART_BASE)) return;
    flat(box, radius, dim(color, state));
}

/* A face's color in its state. */
static wgf_color_t face_color(int state)
{
    return ui.colors[state == WGF_UI_STATE_PRESSED   ? WGF_UI_COLOR_BUTTON_PRESSED
                     : state == WGF_UI_STATE_HOVERED ? WGF_UI_COLOR_BUTTON_HOVERED
                                                     : WGF_UI_COLOR_BUTTON];
}

static void draw_panel(const piece_t *piece, Clay_BoundingBox box)
{
    paint(piece->widget, WGF_UI_PART_BASE, piece->state, box, ui.colors[WGF_UI_COLOR_PANEL],
         ui.values[WGF_UI_VALUE_CORNER_RADIUS]);
}

static void draw_group(const piece_t *piece, Clay_BoundingBox box)
{
    float points[8 * (SEGMENTS + 1)];
    const float line = ui.values[WGF_UI_VALUE_LINE_WIDTH];
    if (skinned(piece->widget, WGF_UI_PART_BASE, piece->state, box) || line <= 0.0f) return;
    wgf_draw_polyline(points, rounded(box, corners(ui.values[WGF_UI_VALUE_CORNER_RADIUS]), line * 0.5f, points), true,
                      line, faded(ui.colors[WGF_UI_COLOR_SEPARATOR]));
}

/* A face: a toggle that is on, and the chosen tab or choice, in the fill's color, so it is distinguished
 * from the rest at a glance (a skin draws each state). */
static void draw_face(const piece_t *piece, Clay_BoundingBox box)
{
    const bool chosen = piece->on && piece->state != WGF_UI_STATE_DISABLED;
    paint(piece->widget, WGF_UI_PART_BASE, piece->state, box,
          chosen ? ui.colors[WGF_UI_COLOR_BAR_FILL] : face_color(piece->state), ui.values[WGF_UI_VALUE_CORNER_RADIUS]);
}

static void draw_number_box(const piece_t *piece, Clay_BoundingBox box)
{
    paint(piece->widget, WGF_UI_PART_BASE, piece->state, box, ui.colors[WGF_UI_COLOR_BAR],
          ui.values[WGF_UI_VALUE_CORNER_RADIUS]);
}

/* A texture stretched over the box, dimmed when disabled. */
static void stretched(wgf_texture_t texture, Clay_BoundingBox box, int state)
{
    wgf_draw_texture_nine_slice(texture, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, box.x, box.y, box.width,
                                box.height, faded(dim(WGF_COLOR_WHITE, state)));
}

static void draw_image(const piece_t *piece, Clay_BoundingBox box)
{
    if (skins != NULL && piece->widget >= 0) { /* a face's icon moves with its text */
        float x = 0.0f, y = 0.0f;
        skins->text_offset(piece->widget, piece->state, &x, &y);
        box.x += x;
        box.y += y;
    }
    stretched(piece->texture, box, piece->state);
}

static void draw_image_button(const piece_t *piece, Clay_BoundingBox box)
{
    stretched(piece->state == WGF_UI_STATE_PRESSED && piece->pressed != 0 ? piece->pressed : piece->texture, box,
              piece->state);
}

static void draw_check(const piece_t *piece, Clay_BoundingBox box)
{
    const float inset = box.width * 0.25f;
    Clay_BoundingBox check = box;
    paint(piece->widget, WGF_UI_PART_BASE, piece->state, box, face_color(piece->state),
         fminf(ui.values[WGF_UI_VALUE_CORNER_RADIUS], box.width * 0.25f));
    if (!piece->on || skinned(piece->widget, WGF_UI_PART_FILL, piece->state, box)) return;
    if (skins != NULL && skins->has(piece->widget, WGF_UI_PART_BASE)) return; /* art alone, as paint */
    check.x += inset;
    check.y += inset;
    check.width -= inset * 2.0f;
    check.height -= inset * 2.0f;
    flat(check, check.width * 0.25f, dim(ui.colors[WGF_UI_COLOR_BAR_FILL], piece->state));
}

/* The part of `track` that `amount` (0 to 1) of it covers, from its widget's fill end. */
static Clay_BoundingBox covered(Clay_BoundingBox track, float amount, int from)
{
    Clay_BoundingBox covering = track;
    switch (from) {
    case WGF_UI_FROM_RIGHT:
        covering.width = track.width * amount;
        covering.x = track.x + track.width - covering.width;
        break;
    case WGF_UI_FROM_TOP: covering.height = track.height * amount; break;
    case WGF_UI_FROM_BOTTOM:
        covering.height = track.height * amount;
        covering.y = track.y + track.height - covering.height;
        break;
    default: covering.width = track.width * amount; break;
    }
    return covering;
}

/* A track's fill, `amount` of it: stretched over the part covered, or drawn over the whole
 * track and clipped to that part; its edge, a skin's alone, at its front. */
static void fill(int widget, int state, Clay_BoundingBox track, float amount, float radius)
{
    const int from = ui.from[widget];
    const Clay_BoundingBox covering = covered(track, amount, from);
    if (amount <= 0.0f) return;
    if (ui.fill[widget] == WGF_UI_FILL_CLIPPED) {
        wgf_render_push_clip(covering.x, covering.y, covering.width, covering.height);
        paint(widget, WGF_UI_PART_FILL, state, track, ui.colors[WGF_UI_COLOR_BAR_FILL], radius);
        wgf_render_pop_clip();
    } else {
        paint(widget, WGF_UI_PART_FILL, state, covering, ui.colors[WGF_UI_COLOR_BAR_FILL], radius);
    }
    if (skins != NULL) {
        const float x = from == WGF_UI_FROM_LEFT    ? covering.x + covering.width
                        : from == WGF_UI_FROM_RIGHT ? covering.x
                                                    : covering.x + covering.width * 0.5f;
        const float y = from == WGF_UI_FROM_TOP      ? covering.y + covering.height
                        : from == WGF_UI_FROM_BOTTOM ? covering.y
                                                     : covering.y + covering.height * 0.5f;
        skins->draw_at(widget, WGF_UI_PART_EDGE, state, x, y, 1.0f - ui.fade);
    }
}

static void draw_progress(const piece_t *piece, Clay_BoundingBox box)
{
    const float thickness = across(piece->widget) ? box.height : box.width;
    const float radius = fminf(ui.values[WGF_UI_VALUE_CORNER_RADIUS], thickness * 0.5f);
    paint(piece->widget, WGF_UI_PART_BASE, piece->state, box, ui.colors[WGF_UI_COLOR_BAR], radius);
    fill(piece->widget, piece->state, box, piece->value, radius);
}

static void draw_slider(const piece_t *piece, Clay_BoundingBox box)
{
    const int from = ui.from[piece->widget];
    const bool row = across(piece->widget);
    const float handle = ui.values[WGF_UI_VALUE_HANDLE_SIZE];
    const float length = row ? box.width : box.height;
    /* the handle's center, from the start */
    const float at = handle * 0.5f + piece->value * fmaxf(0.0f, length - handle);
    Clay_BoundingBox track = box, knob = box;
    float radius;
    if (row) {
        track.height = fminf(ui.values[WGF_UI_VALUE_SLIDER_HEIGHT], box.height);
        track.y = box.y + (box.height - track.height) * 0.5f;
        knob.width = handle;
        knob.x = from == WGF_UI_FROM_LEFT ? box.x + at - handle * 0.5f : box.x + box.width - at - handle * 0.5f;
    } else {
        track.width = fminf(ui.values[WGF_UI_VALUE_SLIDER_HEIGHT], box.width);
        track.x = box.x + (box.width - track.width) * 0.5f;
        knob.height = handle;
        knob.y = from == WGF_UI_FROM_TOP ? box.y + at - handle * 0.5f : box.y + box.height - at - handle * 0.5f;
    }
    radius = fminf(ui.values[WGF_UI_VALUE_CORNER_RADIUS], (row ? track.height : track.width) * 0.5f);
    paint(piece->widget, WGF_UI_PART_BASE, piece->state, track, ui.colors[WGF_UI_COLOR_BAR], radius);
    fill(piece->widget, piece->state, track, length > 0.0f ? at / length : 0.0f, radius);
    paint(piece->widget, WGF_UI_PART_HANDLE, piece->state, knob, ui.colors[WGF_UI_COLOR_HANDLE],
         fminf(knob.width, knob.height) * 0.5f);
}

static void draw_list_box(const piece_t *piece, Clay_BoundingBox box)
{
    paint(piece->widget, WGF_UI_PART_BASE, piece->state, box, ui.colors[WGF_UI_COLOR_BAR],
          ui.values[WGF_UI_VALUE_CORNER_RADIUS]);
}

/* A list's item: the chosen one in the fill's color, one under the pointer as a hovered
 * button, the rest the box's (a skin draws each). */
static void draw_list_item(const piece_t *piece, Clay_BoundingBox box)
{
    if (skinned(piece->widget, WGF_UI_PART_ITEM, piece->state, box)) return;
    if (!piece->on && piece->state != WGF_UI_STATE_HOVERED) return;
    paint(piece->widget, WGF_UI_PART_ITEM, piece->state, box,
          ui.colors[piece->on ? WGF_UI_COLOR_BAR_FILL : WGF_UI_COLOR_BUTTON_HOVERED],
          ui.values[WGF_UI_VALUE_CORNER_RADIUS] * 0.5f);
}

/* A scroll bar: its track, and its thumb as long as the share in view and as far along as
 * the scroll, in the handle's color (half its alpha but under the pointer or held). */
static void draw_scroll_bar(const piece_t *piece, Clay_BoundingBox box)
{
    const float track = piece->on ? box.height : box.width, radius = (piece->on ? box.width : box.height) * 0.5f;
    const wgf_color_t handle = ui.colors[WGF_UI_COLOR_HANDLE];
    Clay_BoundingBox thumb = box;
    float start, length;
    thumb_of(track, piece->size, piece->value, &start, &length);
    if (piece->on) {
        thumb.y += start;
        thumb.height = length;
    } else {
        thumb.x += start;
        thumb.width = length;
    }
    paint(piece->widget, WGF_UI_PART_BASE, piece->state == WGF_UI_STATE_DISABLED ? piece->state : WGF_UI_STATE_NORMAL,
          box, ui.colors[WGF_UI_COLOR_BAR], radius);
    paint(piece->widget, WGF_UI_PART_HANDLE, piece->state, thumb,
          piece->state == WGF_UI_STATE_NORMAL ? wgf_color_with_alpha(handle, wgf_color_get_alpha(handle) / 2) : handle,
          radius);
}

static void draw_popup(const piece_t *piece, Clay_BoundingBox box)
{
    paint(piece->widget, WGF_UI_PART_BASE, piece->state, box, ui.colors[WGF_UI_COLOR_POPUP],
          ui.values[WGF_UI_VALUE_CORNER_RADIUS]);
}

/* A dropdown's chevron: a triangle in its text's color, pointing down, up while open. */
static void draw_chevron(const piece_t *piece, Clay_BoundingBox box)
{
    const float top = box.y + box.height * 0.25f, bottom = box.y + box.height * 0.75f;
    const float tip = piece->on ? top : bottom, base = piece->on ? bottom : top;
    const float points[6] = {box.x, base, box.x + box.width * 0.5f, tip, box.x + box.width, base};
    wgf_draw_polygon(points, 6, faded(dim(ui.colors[WGF_UI_COLOR_BUTTON_TEXT], piece->state)));
}

/* A text field: its box, the selection behind its text (while it is focused), its text or
 * a password's dots scrolled and clipped to its inside (its placeholder, dimmed, while
 * empty), the caret blinking, and an invalid one's outline. */
static void draw_field(const piece_t *piece, Clay_BoundingBox box)
{
    const wgf_ui_priv_field_t *field = piece->field;
    const float size = ui.values[WGF_UI_VALUE_TEXT_SIZE], padding = ui.values[WGF_UI_VALUE_BUTTON_PADDING] * 0.5f;
    const float line = line_height(size), top = box.y + (box.height - line) * 0.5f, x = box.x + padding - field->scroll;
    const int caret = field->caret < field->length ? field->caret : field->length;
    const int anchor = field->anchor < field->length ? field->anchor : field->length;
    const wgf_color_t text = dim(ui.colors[piece->invalid ? WGF_UI_COLOR_INVALID : WGF_UI_COLOR_TEXT], piece->state);
    const float width = ui.values[WGF_UI_VALUE_LINE_WIDTH];
    paint(piece->widget, WGF_UI_PART_BASE, piece->state, box,
          ui.colors[piece->state == WGF_UI_STATE_HOVERED ? WGF_UI_COLOR_BUTTON_HOVERED : WGF_UI_COLOR_BAR],
          ui.values[WGF_UI_VALUE_CORNER_RADIUS]);
    wgf_render_push_clip(box.x + padding, box.y, fmaxf(box.width - padding * 2.0f, 0.0f), box.height);
    if (piece->focused && caret != anchor) {
        const int lo = caret < anchor ? caret : anchor, hi = caret < anchor ? anchor : caret;
        Clay_BoundingBox selected;
        selected.x = x + field_width(field, lo, piece->masked, size);
        selected.width = x + field_width(field, hi, piece->masked, size) - selected.x;
        selected.y = top;
        selected.height = line;
        flat(selected, 0.0f, ui.colors[WGF_UI_COLOR_SELECTION]);
    }
    if (field->length > 0 && piece->masked) {
        const int count = wgf_ui_priv_field_count(field->text, field->length);
        const float dot = size * DOT;
        int i;
        for (i = 0; i < count; i++) {
            const float center = x + dot * ((float)i + 0.5f);
            Clay_BoundingBox spot; /* a box rounded to a circle: no trigonometry of its own */
            spot.width = spot.height = size * 0.36f;
            spot.x = center - spot.width * 0.5f;
            spot.y = top + (line - spot.height) * 0.5f;
            if (center + dot >= box.x && center - dot <= box.x + box.width) flat(spot, spot.width * 0.5f, text);
        }
    } else if (field->length > 0) {
        wgf_draw_text(ui.font, field->text, x, top, size, faded(text));
    } else if (piece->placeholder != NULL) {
        wgf_draw_text(ui.font, piece->placeholder, box.x + padding, top, size,
                      faded(wgf_color_with_alpha(text, wgf_color_get_alpha(text) / 2)));
    }
    if (piece->focused && fmodf(ui.here.clock - field->since, 1.0f) < 0.5f) {
        Clay_BoundingBox bar;
        bar.x = x + field_width(field, caret, piece->masked, size);
        bar.y = top;
        bar.width = caret_width(size);
        bar.height = line;
        flat(bar, 0.0f, dim(ui.colors[WGF_UI_COLOR_TEXT], piece->state));
    }
    wgf_render_pop_clip();
    if (piece->invalid && width > 0.0f) {
        float points[8 * (SEGMENTS + 1)];
        wgf_draw_polyline(points, rounded(box, corners(ui.values[WGF_UI_VALUE_CORNER_RADIUS]), width * 0.5f, points),
                          true, width, faded(dim(ui.colors[WGF_UI_COLOR_INVALID], piece->state)));
    }
}

static void draw(Clay_RenderCommandArray commands)
{
    float points[8 * (SEGMENTS + 1)];
    int i;
    ui.line_count = 0;
    for (i = 0; i < commands.length; i++) {
        const Clay_RenderCommand *command = Clay_RenderCommandArray_Get(&commands, i);
        Clay_BoundingBox box = command->boundingBox;
        box.x += ui.origin_x; /* drawn where the visible area is */
        box.y += ui.origin_y;
        switch (command->commandType) {
        case CLAY_RENDER_COMMAND_TYPE_RECTANGLE: {
            const Clay_RectangleRenderData *rect = &command->renderData.rectangle;
            wgf_draw_polygon(points, rounded(box, rect->cornerRadius, 0.0f, points),
                             faded(from_clay(rect->backgroundColor)));
            break;
        }
        case CLAY_RENDER_COMMAND_TYPE_CUSTOM: {
            const piece_t *piece = piece_at(command->renderData.custom.customData);
            if (piece != NULL) piece->draw(piece, box);
            break;
        }
        case CLAY_RENDER_COMMAND_TYPE_BORDER: {
            const Clay_BorderRenderData *border = &command->renderData.border;
            const float width = (float)border->width.left;
            if (width > 0.0f) {
                wgf_draw_polyline(points, rounded(box, border->cornerRadius, width * 0.5f, points), true, width,
                                  faded(from_clay(border->color)));
            }
            break;
        }
        case CLAY_RENDER_COMMAND_TYPE_TEXT: {
            const Clay_TextRenderData *text = &command->renderData.text;
            const piece_t *piece = piece_at(command->userData); /* a face's: moved by its text offset */
            const char *line = terminated(text->stringContents.chars, text->stringContents.length);
            if (piece != NULL && skins != NULL) {
                float x = 0.0f, y = 0.0f;
                skins->text_offset(piece->widget, piece->state, &x, &y);
                box.x += x;
                box.y += y;
            }
            if (line != NULL)
                wgf_draw_text(ui.font, line, box.x, box.y, (float)text->fontSize, faded(from_clay(text->textColor)));
            if (ui.line_count < 8) {
                ui.lines[ui.line_count][0] = box.x;
                ui.lines[ui.line_count++][1] = box.y;
            }
            break;
        }
        case CLAY_RENDER_COMMAND_TYPE_SCISSOR_START: wgf_render_push_clip(box.x, box.y, box.width, box.height); break;
        case CLAY_RENDER_COMMAND_TYPE_SCISSOR_END: wgf_render_pop_clip(); break;
        default: break; /* images and overlays: libwgf's UI doesn't create any */
        }
    }
}

#ifndef NDEBUG
/* Each FIXED box whose children, laid out, are bigger than it, warned of once (debug builds):
 * they spill past it. A box that fits its children (FIT) grows to them instead. */
static void check_fixed(void)
{
    int i, j;
    for (i = 0; i < ui.fixed_count; i++) {
        float width, height, need_width, need_height;
        const char *name;
        int length;
        bool warned = false;
        if (!wgf_ui_priv_clay_children_need(ui.fixed_boxes[i], &width, &height, &need_width, &need_height, &name,
                                            &length) ||
            (need_width <= width + 0.5f && need_height <= height + 0.5f)) {
            continue;
        }
        for (j = 0; j < ui.spilled_count; j++) warned = warned || ui.spilled[j] == ui.fixed_boxes[i];
        if (warned || ui.spilled_count == FIXED_MAX) continue;
        ui.spilled[ui.spilled_count++] = ui.fixed_boxes[i];
        wgf_log_warn("wgf_ui: the FIXED box %s%.*s%s is %.0f x %.0f, and its children require %.0f x %.0f: they spill "
                     "past it (FIT grows to them, at least its value)",
                     length > 0 ? "\"" : "with no id", length, name, length > 0 ? "\"" : "", width, height,
                     need_width, need_height);
    }
}
#endif

bool wgf_ui_end(void)
{
    Clay_RenderCommandArray commands;
    bool balanced;
    if (!ui.begun) {
        wgf_log_error("wgf_ui_end: no UI begun");
        return false;
    }
    balanced = ui.depth == 1;
    if (!balanced) wgf_log_error("wgf_ui_end: %d box(es) or panel(s) left open, closed", ui.depth - 1);
    while (ui.depth > 0) {
        configure();
        close_element(&ui.levels[ui.depth - 1]);
        ui.depth--;
    }
    ui.begun = false;
    commands = Clay_EndLayout((float)wgf_platform_priv_get_frame_duration());
    /* Clay reserves one element of its own, and refuses the last of its capacity */
    if (ui.element_count + 2 > ui.here.elements) {
        ui.here.grow_elements = (ui.element_count + 2) * 3 / 2;
    } else if (ui.clay_full) {
        ui.here.grow_words = true; /* its words, or the commands wrapped text draws */
    }
    if (ui.here.grow_elements > 0 || ui.here.grow_words) {
        /* outgrown: laid out short, so drawn not at all; the next frame's layout fits it */
    } else {
        if (ui.measure_grids != NULL) ui.measure_grids();
#ifndef NDEBUG
        check_fixed();
#endif
        if (ui.fade < 1.0f) draw(commands);
        if (ui.keep_offsets != NULL) ui.keep_offsets();
    }
    if (popup_hooks != NULL) popup_hooks->end(&ui.here.popups, ui.here.clock);
    navigate();
    if (ui.target_end != NULL) { /* a target's: no captures, no on-screen keyboard; the screen's UI back */
        ui.target_end();
        return balanced;
    }
    ui.ended = true;
    capture();
    if (text_hooks != NULL) text_hooks->end(ui.typing.wanted, ui.typing.x, ui.typing.y, ui.typing.height);
    wgf_probe_set_text("ui.focus", ui.here.focus); /* what an autopilot can expect on: the focused widget's id */
    return balanced;
}

void wgf_ui_priv_get_layout_size(int *elements, int *words)
{
    *elements = ui.here.elements;
    *words = ui.here.words;
}

bool wgf_ui_priv_get_text_line(int line, float *x, float *y)
{
    if (line < 0 || line >= ui.line_count) return false;
    *x = ui.lines[line][0];
    *y = ui.lines[line][1];
    return true;
}

bool wgf_ui_priv_get_bounds(const char *id, float *x, float *y, float *width, float *height)
{
    Clay_String name;
    Clay_ElementData data;
    if (!ui.started || id == NULL || id[0] == '\0') return false;
    name.isStaticallyAllocated = false;
    name.length = (int32_t)strlen(id);
    name.chars = id;
    data = Clay_GetElementData(Clay_GetElementId(name));
    if (!data.found) return false;
    *x = data.boundingBox.x + ui.origin_x;
    *y = data.boundingBox.y + ui.origin_y;
    *width = data.boundingBox.width;
    *height = data.boundingBox.height;
    return true;
}
