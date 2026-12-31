#include "wgf_scene_file.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "wgf_actor.h"
#include "wgf_asset_priv.h" /* a resource made from a path: the asset part locates it */
#include "wgf_behavior.h"
#include "wgf_component.h"
#include "wgf_bounds.h"
#include "wgf_camera2d.h"
#include "wgf_camera3d.h"
#include "wgf_collider.h"
#include "wgf_core_fs_priv.h"
#include "wgf_core_handle_priv.h"
#include "wgf_core_load_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_ecs_priv.h"
#include "wgf_ecs_scene_file_priv.h"
#include "wgf_font.h"
#include "wgf_lifetime.h"
#include "wgf_log.h"
#include "wgf_motion.h"
#include "wgf_shape2d.h"
#include "wgf_sound.h"
#include "wgf_sprite.h"
#include "wgf_text.h"
#include "wgf_texture.h"
#include "wgf_voice.h"
#include "wgf_core_format_priv.h"
#include "texture/wgf_gfx_texture_priv.h"
#include "wgf_audio_create_priv.h"
#include "wgf_ecs_create_priv.h"
#include "wgf_gfx_create_priv.h"

/* Scene files (wgf_scene_file.h): a resource whose file is read and parsed whole on a worker, every
 * line checked against the table of kinds, components, and keys below, stored as each
 * line's settings in their text; creating an actor creates it of its kind, applies its lines in
 * order (a prefab's first when it starts as one), then creates its children (the prefab's,
 * then its own). The format's values are parsed by the same functions when the file is
 * read and when its lines are applied, so what was checked is what is used. Loaded again in
 * place (wgf_asset_reload), where wgf_scene_file_enable_reload was called: what each actor's block
 * changed in the file is changed on it, blocks gone are removed and new ones made, by their
 * paths: wgf_ecs_scene_file_reload.c, a file of its own, reached through the pointer
 * wgf_scene_file_enable_reload sets, so an application that never calls it doesn't link any of it. */

#define FILE_MAX (4 << 20)
#define LINE_MAX_BYTES 4096
#define WORDS_MAX 128
#define POINTS_MAX 2048 /* floats in a polygon: 1024 points, as wgf_shape2d_set_polygon accepts */
#define DEPTH_MAX WGF_ECS_PRIV_SCENE_FILE_DEPTH_MAX /* actors inside actors */
#define KEYS_MAX 40     /* a line's keys, an emitter's the most */

/* ---- the format's table --------------------------------------------------------------- */

enum {
    V_NUM,    /* one number */
    V_NUM2,   /* two, a list */
    V_NUM3,
    V_NUM4,
    V_POINTS, /* an even list of 6 to POINTS_MAX */
    V_INT,
    V_BOOL,
    V_COLOR,
    V_COLOR2,
    V_TEXT,   /* a word or quoted text */
    V_MODE,   /* wrap, clamp, destroy, bounce */
    V_ALIGN,  /* left|center|right,top|middle|bottom */
    V_ALPHA,  /* opaque, mask, blend, add */
    V_FACING, /* camera, camera-y, up, free */
    V_COLORS, /* 1 to 8 colors, a list */
    V_NUM12,  /* one or two numbers */
    V_NUM23,
    V_NUM24,
    V_NUM35,
    V_SIZE_KEYS,  /* 1 to 8 of t:size, t in 0..1, a list: times in n[0..], sizes in n[8..] */
    V_COLOR_KEYS, /* 1 to 8 of t:#.., a list: times in n[0..], colors in colors[] */
    V_LIGHT,      /* directional, point, spot */
    V_FILTER,     /* hard, soft, softer */
    V_TONEMAP,    /* none, neutral, aces */
    V_REF         /* a reference to an actor, @name or @path; "" for none */
};

typedef struct scene_key_t {
    const char *key;
    int value;
} scene_key_t;

enum {
    ROLE_TRANSFORM = WGF_ECS_PRIV_SCENE_FILE_ROLE_TRANSFORM,
    ROLE_KIND = WGF_ECS_PRIV_SCENE_FILE_ROLE_KIND,
    ROLE_COMPONENT = WGF_ECS_PRIV_SCENE_FILE_ROLE_COMPONENT,
    ROLE_BEHAVIOR = WGF_ECS_PRIV_SCENE_FILE_ROLE_BEHAVIOR,
    ROLE_SCENE = WGF_ECS_PRIV_SCENE_FILE_ROLE_SCENE
};

typedef struct kind_t {
    const char *name;
    int role;
    int what; /* a kind's wgf_actor_kind_t, a component's wgf_component_t */
    scene_key_t keys[KEYS_MAX];
    bool open; /* any key: a behavior's parameters */
} kind_t;

/* the keys a 2D and a 3D emitter share; each adds its own shapes, velocity, and gravity */
#define EMITTER_KEYS                                                                                                   \
    {"texture", V_TEXT}, {"source_rect", V_NUM4}, {"frames", V_NUM4}, {"rate", V_NUM}, {"emitting", V_BOOL},           \
        {"max", V_INT}, {"life", V_NUM2}, {"burst", V_INT}, {"prewarm", V_NUM}, {"drag", V_NUM}, {"inherit", V_NUM},   \
        {"stretch", V_NUM}, {"size", V_NUM23}, {"color", V_COLOR2}, {"palette", V_COLORS}, {"spin", V_NUM2},           \
        {"size_keys", V_SIZE_KEYS}, {"color_keys", V_COLOR_KEYS}, {"alpha", V_ALPHA}, {"cutoff", V_NUM},               \
        {"seed", V_INT}, {"ending", V_BOOL}, {"lingering", V_BOOL},                                                    \
        {"spawn_shell", V_BOOL}, {"aligned", V_BOOL}, {"wander", V_NUM2}, {"orbit", V_NUM2}, {"pulse", V_NUM2},       \
        {"local_space", V_BOOL}, {"palette_blend", V_BOOL}, {"birth_color", V_COLOR}, {"visible", V_BOOL},           \
        {"pickable", V_BOOL}, {"normal_velocity", V_NUM12}

static const kind_t kinds[] = {
    {"transform", ROLE_TRANSFORM, 0, {{"position", V_NUM3}, {"rotation", V_NUM3}, {"scale", V_NUM3}}, false},
    {"motion",
     ROLE_COMPONENT,
     WGF_COMPONENT_MOTION,
     {{"velocity", V_NUM3}, {"spin", V_NUM3}, {"damping", V_NUM}, {"max_speed", V_NUM}},
     false},
    {"bounds",
     ROLE_COMPONENT,
     WGF_COMPONENT_BOUNDS,
     {{"rect", V_NUM4}, {"mode", V_MODE}, {"margin", V_NUM}, {"visible_area", V_BOOL}},
     false},
    {"lifetime", ROLE_COMPONENT, WGF_COMPONENT_LIFETIME, {{"seconds", V_NUM}}, false},
    {"collider",
     ROLE_COMPONENT,
     WGF_COMPONENT_COLLIDER,
     {{"radius", V_NUM},
      {"rectangle", V_NUM2},
      {"box", V_NUM3},
      {"polygon", V_POINTS},
      {"segment", V_NUM4},
      {"mesh", V_BOOL},
      {"offset", V_NUM2},
      {"collision_layer", V_INT},
      {"collision_mask", V_INT},
      {"collidable", V_BOOL}},
     false},
    {"arcade2d",
     ROLE_COMPONENT,
     WGF_COMPONENT_ARCADE2D,
     {{"size", V_NUM2}, {"velocity", V_NUM2}, {"gravity", V_NUM}, {"max_fall", V_NUM}, {"solid_mask", V_INT}},
     false},
    {"arcade3d",
     ROLE_COMPONENT,
     WGF_COMPONENT_ARCADE3D,
     {{"size", V_NUM3},
      {"capsule", V_NUM2},
      {"velocity", V_NUM3},
      {"gravity", V_NUM},
      {"max_fall", V_NUM},
      {"solid_mask", V_INT},
      {"step_height", V_NUM},
      {"max_slope", V_NUM}},
     false},
    {"behavior", ROLE_BEHAVIOR, 0, {{"name", V_TEXT}}, true},
    /* physics3d's (wgf_body3d.h, wgf_vehicle.h): any key, its text passed to physics, which
       reads it, so an application without physics doesn't carry any of its keys */
    {"body3d", ROLE_COMPONENT, WGF_COMPONENT_BODY3D, {{NULL, 0}}, true},
    {"vehicle", ROLE_COMPONENT, WGF_COMPONENT_VEHICLE, {{NULL, 0}}, true},
    /* physics2d's (wgf_body2d.h, wgf_joint2d.h), the same way */
    {"body2d", ROLE_COMPONENT, WGF_COMPONENT_BODY2D, {{NULL, 0}}, true},
    {"joint2d", ROLE_COMPONENT, WGF_COMPONENT_JOINT2D, {{NULL, 0}}, true},
    {"shape2d",
     ROLE_KIND,
     WGF_ACTOR_KIND_SHAPE2D,
     {{"rectangle", V_NUM2},
      {"circle", V_NUM},
      {"line", V_NUM4},
      {"polygon", V_POINTS},
      {"outline", V_NUM},
      {"corner", V_NUM},
      {"color", V_COLOR},
      {"pivot", V_NUM2},
      {"visible", V_BOOL},
      {"pickable", V_BOOL}},
     false},
    {"sprite",
     ROLE_KIND,
     WGF_ACTOR_KIND_SPRITE,
     {{"texture", V_TEXT}, {"source_rect", V_NUM4}, {"size", V_NUM2}, {"pivot", V_NUM2}, {"tint", V_COLOR},
      {"alpha", V_ALPHA}, {"cutoff", V_NUM}, {"facing", V_FACING}, {"pick_alpha", V_NUM}, {"visible", V_BOOL},
      {"pickable", V_BOOL}},
     false},
    {"text",
     ROLE_KIND,
     WGF_ACTOR_KIND_TEXT,
     {{"string", V_TEXT}, {"font", V_TEXT}, {"size", V_NUM}, {"color", V_COLOR}, {"wrap", V_NUM}, {"align", V_ALIGN},
      {"facing", V_FACING}, {"outline_width", V_NUM}, {"outline_color", V_COLOR}, {"shadow_offset", V_NUM2},
      {"shadow_color", V_COLOR}, {"visible", V_BOOL}, {"pickable", V_BOOL}},
     false},
    {"emitter2d",
     ROLE_KIND,
     WGF_ACTOR_KIND_EMITTER2D,
     {EMITTER_KEYS,
      {"spawn_box", V_NUM2},
      {"spawn_ellipse", V_NUM2},
      {"velocity", V_NUM24},
      {"gravity", V_NUM2}},
     false},
    {"emitter3d",
     ROLE_KIND,
     WGF_ACTOR_KIND_EMITTER3D,
     {EMITTER_KEYS,
      {"spawn_box", V_NUM3},
      {"spawn_ellipsoid", V_NUM3},
      {"velocity", V_NUM35},
      {"gravity", V_NUM3},
      {"lit", V_NUM},
      {"light_layer", V_INT}},
     false},
    {"decal3d",
     ROLE_KIND,
     WGF_ACTOR_KIND_DECAL3D,
     {{"texture", V_TEXT},
      {"normal_texture", V_TEXT},
      {"size", V_NUM3},
      {"tint", V_COLOR},
      {"roughness", V_NUM},
      {"emissive", V_COLOR},
      {"emissive_intensity", V_NUM},
      {"decal_mask", V_INT},
      {"visible", V_BOOL},
      {"pickable", V_BOOL}},
     false},
    {"trail3d",
     ROLE_KIND,
     WGF_ACTOR_KIND_TRAIL3D,
     {{"edge_start", V_NUM3},
      {"edge_end", V_NUM3},
      {"emitting", V_BOOL},
      {"life", V_NUM},
      {"color", V_COLOR2},
      {"alpha", V_ALPHA},
      {"visible", V_BOOL},
      {"pickable", V_BOOL}},
     false},
    {"voice",
     ROLE_COMPONENT,
     WGF_COMPONENT_VOICE,
     {{"sound", V_TEXT},
      {"streamed", V_BOOL},
      {"volume", V_NUM},
      {"pitch", V_NUM},
      {"pan", V_NUM},
      {"loop", V_BOOL},
      {"play", V_BOOL}},
     false},
    {"model",
     ROLE_KIND,
     WGF_ACTOR_KIND_MODEL,
     {{"plane", V_NUM3},
      {"cube", V_NUM3},
      {"sphere", V_NUM3},
      {"cylinder", V_NUM3},
      {"cone", V_NUM3},
      {"capsule", V_NUM4},
      {"torus", V_NUM4},
      {"path", V_TEXT},
      {"tint", V_COLOR},
      {"roughness", V_NUM},
      {"metallic", V_NUM},
      {"cast_shadows", V_BOOL},
      {"receive_shadows", V_BOOL},
      {"visible", V_BOOL},
      {"pickable", V_BOOL}},
     false},
    {"camera2d", ROLE_KIND, WGF_ACTOR_KIND_CAMERA2D, {{"zoom", V_NUM}}, false},
    {"clip2d", ROLE_KIND, WGF_ACTOR_KIND_CLIP2D, {{"size", V_NUM2}}, false},
    {"camera3d",
     ROLE_KIND,
     WGF_ACTOR_KIND_CAMERA3D,
     {{"fov", V_NUM}, {"clip", V_NUM2}, {"orthographic", V_BOOL}, {"ortho_height", V_NUM}},
     false},
    /* a light's and a 3D layer's through the 3D side's hooks (wgf_gfx_layer3d_scene_file.c) */
    {"light",
     ROLE_KIND,
     WGF_ACTOR_KIND_LIGHT,
     {{"type", V_LIGHT},
      {"color", V_COLOR},
      {"intensity", V_NUM},
      {"range", V_NUM},
      {"cone", V_NUM2},
      {"specular", V_NUM},
      {"priority", V_INT},
      {"shadows", V_BOOL},
      {"shadow_distance", V_NUM},
      {"shadow_map_size", V_INT},
      {"shadow_strength", V_NUM},
      {"shadow_filter", V_FILTER},
      {"shadow_color", V_COLOR},
      {"shadow_bias", V_NUM2},
      {"visible", V_BOOL}},
     false},
    /* a layer, and the scene's own settings: a top actor's alone, in a file that describes a
       whole scene (wgf_scene_create_from_file, whose side makes them) */
    {"layer2d", ROLE_KIND, WGF_ACTOR_KIND_LAYER2D, {{"camera", V_REF}}, false},
    {"layer3d",
     ROLE_KIND,
     WGF_ACTOR_KIND_LAYER3D,
     {{"camera", V_REF},
      {"ambient", V_COLOR},
      {"ambient_intensity", V_NUM},
      {"tonemap", V_TONEMAP},
      {"exposure", V_NUM},
      {"culling", V_BOOL},
      {"depth_cleared", V_BOOL},
      {"environment", V_TEXT},
      {"environment_intensity", V_NUM},
      {"environment_rotation", V_NUM},
      {"background", V_TEXT},
      {"background_blur", V_NUM}},
     false},
    {"scene", ROLE_SCENE, 0, {{"opaque", V_BOOL}, {"pausing", V_BOOL}, {"wait_loads", V_BOOL}}, false},
};
#define KIND_COUNT ((int)(sizeof(kinds) / sizeof(kinds[0])))

/* ---- values ------------------------------------------------------------------------- */

typedef struct value_t {
    double n[POINTS_MAX];
    int count; /* numbers in n */
    wgf_color_t colors[8];
    bool truth;
    char text[LINE_MAX_BYTES];
} value_t;

static bool parse_number(const char *text, size_t length, double *out)
{
    char buffer[64], *end;
    if (length == 0 || length >= sizeof(buffer)) return false;
    memcpy(buffer, text, length);
    buffer[length] = '\0';
    errno = 0;
    *out = wgf_core_priv_parse_double(buffer, &end);
    return errno == 0 && *end == '\0' && isfinite(*out);
}

static bool parse_list(const char *text, value_t *v, int least, int most)
{
    const char *p = text;
    v->count = 0;
    for (;;) {
        const char *comma = strchr(p, ',');
        const size_t length = comma != NULL ? (size_t)(comma - p) : strlen(p);
        if (v->count == most || !parse_number(p, length, &v->n[v->count])) return false;
        v->count++;
        if (comma == NULL) break;
        p = comma + 1;
    }
    return v->count >= least;
}

static bool parse_color(const char *text, size_t length, wgf_color_t *out)
{
    unsigned value = 0;
    size_t i;
    if ((length != 7 && length != 9) || text[0] != '#') return false;
    for (i = 1; i < length; i++) {
        const char c = text[i];
        const int digit = c >= '0' && c <= '9' ? c - '0' : (c >= 'a' && c <= 'f' ? c - 'a' + 10 :
                                                         (c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1));
        if (digit < 0) return false;
        value = value * 16u + (unsigned)digit;
    }
    *out = length == 7 ? (value << 8) | 0xFFu : value;
    return true;
}

/* A curve's keys, "t:value" each (a size, or a color), 1 to 8 of them, each t in 0..1:
 * the times in n[0..], the values in n[8..] or colors[]. */
static bool parse_keys(const char *text, value_t *v, bool colors)
{
    const char *p = text;
    v->count = 0;
    for (;;) {
        const char *comma = strchr(p, ',');
        const size_t length = comma != NULL ? (size_t)(comma - p) : strlen(p);
        const char *colon = memchr(p, ':', length);
        double *t = &v->n[v->count];
        if (v->count == 8 || colon == NULL || !parse_number(p, (size_t)(colon - p), t) || *t < 0.0 || *t > 1.0) {
            return false;
        }
        if (colors ? !parse_color(colon + 1, length - (size_t)(colon - p) - 1, &v->colors[v->count])
                   : !parse_number(colon + 1, length - (size_t)(colon - p) - 1, &v->n[8 + v->count]) ||
                         v->n[8 + v->count] < 0.0) {
            return false;
        }
        v->count++;
        if (comma == NULL) return true;
        p = comma + 1;
    }
}

/* One of `count` words, its place among them in n[0]. */
static bool parse_word(const char *text, value_t *v, const char *const *words, int count)
{
    int i;
    for (i = 0; i < count && strcmp(text, words[i]) != 0; i++) {
    }
    v->n[0] = i;
    v->count = 1;
    return i < count;
}

/* A value's text (already unquoted) as `type` specifies: false when it isn't one. */
static bool parse_value(int type, const char *text, value_t *v)
{
    switch (type) {
        case V_LIGHT: { /* wgf_light_type_t's order */
            static const char *const types[] = {"directional", "point", "spot"};
            return parse_word(text, v, types, 3);
        }
        case V_FILTER: { /* wgf_light_shadow_filter_t's order */
            static const char *const filters[] = {"hard", "soft", "softer"};
            return parse_word(text, v, filters, 3);
        }
        case V_TONEMAP: { /* wgf_layer3d_tonemap_t's order */
            static const char *const tonemaps[] = {"none", "neutral", "aces"};
            return parse_word(text, v, tonemaps, 3);
        }
        case V_REF:
            wgf_core_priv_format(v->text, sizeof(v->text), "%s", text);
            return text[0] == '\0' || (text[0] == '@' && text[1] != '\0');
        case V_NUM: return parse_list(text, v, 1, 1);
        case V_NUM2: return parse_list(text, v, 2, 2);
        case V_NUM3: return parse_list(text, v, 3, 3);
        case V_NUM4: return parse_list(text, v, 4, 4);
        case V_NUM12: return parse_list(text, v, 1, 2);
        case V_NUM23: return parse_list(text, v, 2, 3);
        case V_NUM24: return parse_list(text, v, 2, 4);
        case V_NUM35: return parse_list(text, v, 3, 5);
        case V_ALPHA: {
            static const char *const modes[] = {"opaque", "mask", "blend", "add"};
            int i;
            for (i = 0; i < 4 && strcmp(text, modes[i]) != 0; i++) {
            }
            v->n[0] = i;
            return i < 4;
        }
        case V_FACING: { /* wgf_sprite_facing_t's order */
            static const char *const facings[] = {"camera", "camera-y", "up", "free"};
            int i;
            for (i = 0; i < 4 && strcmp(text, facings[i]) != 0; i++) {
            }
            v->n[0] = i;
            return i < 4;
        }
        case V_COLORS: {
            const char *p = text;
            v->count = 0;
            for (;;) {
                const char *comma = strchr(p, ',');
                const size_t length = comma != NULL ? (size_t)(comma - p) : strlen(p);
                if (v->count == 8 || !parse_color(p, length, &v->colors[v->count])) return false;
                v->count++;
                if (comma == NULL) return true;
                p = comma + 1;
            }
        }
        case V_POINTS: return parse_list(text, v, 6, POINTS_MAX) && v->count % 2 == 0;
        case V_SIZE_KEYS: return parse_keys(text, v, false);
        case V_COLOR_KEYS: return parse_keys(text, v, true);
        case V_INT: {
            char *end;
            long value;
            errno = 0;
            value = strtol(text, &end, 0);
            v->n[0] = (double)value;
            v->count = 1;
            return errno == 0 && end != text && *end == '\0' && value >= -2147483647L - 1 && value <= 2147483647L;
        }
        case V_BOOL:
            v->truth = strcmp(text, "true") == 0;
            return v->truth || strcmp(text, "false") == 0;
        case V_COLOR: return parse_color(text, strlen(text), &v->colors[0]);
        case V_COLOR2: {
            const char *comma = strchr(text, ',');
            return comma != NULL && parse_color(text, (size_t)(comma - text), &v->colors[0]) &&
                   parse_color(comma + 1, strlen(comma + 1), &v->colors[1]);
        }
        case V_MODE: {
            static const char *const modes[] = {"wrap", "clamp", "destroy", "bounce"}; /* wgf_bounds_mode_t's order */
            int mode;
            for (mode = 0; mode < 4; mode++) {
                if (strcmp(text, modes[mode]) == 0) {
                    v->n[0] = mode;
                    return true;
                }
            }
            return false;
        }
        case V_ALIGN: {
            static const char *const across[] = {"left", "center", "right"},
                              *const down[] = {"top", "middle", "bottom"};
            const char *comma = strchr(text, ',');
            int i, a = -1, d = -1;
            if (comma == NULL) return false;
            for (i = 0; i < 3; i++) {
                if (strlen(across[i]) == (size_t)(comma - text) &&
                    strncmp(text, across[i], (size_t)(comma - text)) == 0)
                    a = i;
                if (strcmp(comma + 1, down[i]) == 0) d = i;
            }
            v->n[0] = a;
            v->n[1] = d;
            return a >= 0 && d >= 0;
        }
        default: /* V_TEXT */
            wgf_core_priv_format(v->text, sizeof(v->text), "%s", text);
            return true;
    }
}

/* ---- the parsed file ---------------------------------------------------------------- */

/* its types are the scene file's reload's too (wgf_ecs_scene_file_priv.h) */
typedef wgf_ecs_priv_scene_file_setting_t setting_t;
typedef wgf_ecs_priv_scene_file_line_t line_t;
typedef wgf_ecs_priv_scene_file_thing_t thing_t;
#define PATH_MAX_BYTES WGF_ECS_PRIV_SCENE_FILE_PATH_MAX

void wgf_ecs_priv_scene_file_data_free(wgf_ecs_priv_scene_file_data_t *data)
{
    int i, j, k;
    if (data == NULL) return;
    for (i = 0; i < data->count; i++) {
        for (j = 0; j < data->things[i].count; j++) {
            for (k = 0; k < data->things[i].lines[j].count; k++) free(data->things[i].lines[j].settings[k].value);
            free(data->things[i].lines[j].settings);
        }
        free(data->things[i].lines);
    }
    for (i = 0; i < data->file_count; i++) free(data->files[i]);
    free(data->files);
    free(data->things);
    free(data);
}

#define LAYER_NAMES_MAX 32

/* `path` NULL: parsed for what the file names (the lister), without logging, nor reading them. */
typedef struct parser_t {
    const struct parser_t *above; /* the file's that names this one in a `from` line; NULL for the first */
    const char *path;
    int line;
    bool failed;
    value_t *scratch; /* the parse's own: scene files parse on several workers at once natively */
    struct {      /* the file's collider layers, by name (its `collider_layers` lines) */
        char name[WGF_ECS_PRIV_NAME_MAX];
        int bits;
    } layers[LAYER_NAMES_MAX];
    int layer_count;
} parser_t;

static void fail(parser_t *parser, const char *what, const char *word)
{
    parser->failed = true;
    if (parser->path == NULL) return; /* the lister's parse: the loader reports why */
    wgf_log_error("wgf_scene_file: %s:%d: %s%s%s%s", parser->path, parser->line, what, word != NULL ? " (\"" : "",
                  word != NULL ? word : "", word != NULL ? "\")" : "");
}

/* The line's words into `words`: split at blanks, a double-quoted run (with \" and \\)
 * one word, unquoted in place; a key=value word's value may be quoted. NULL-terminated.
 * False for an unclosed quote or too many words. */
static bool split(char *line, char **words, int most)
{
    char *p = line;
    int n = 0;
    for (;;) {
        char *out;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') break;
        if (n == most - 1) return false;
        words[n++] = out = p;
        while (*p != '\0' && *p != ' ' && *p != '\t') {
            if (*p == '"') { /* a quoted run, unquoted where it is */
                p++;
                while (*p != '"') {
                    if (*p == '\0') return false;
                    if (*p == '\\' && (p[1] == '"' || p[1] == '\\')) p++;
                    *out++ = *p++;
                }
                p++;
            } else {
                *out++ = *p++;
            }
        }
        if (*p != '\0') p++;
        *out = '\0';
    }
    words[n] = NULL;
    return true;
}

static int find_kind(const char *name)
{
    int i;
    for (i = 0; i < KIND_COUNT; i++) {
        if (strcmp(kinds[i].name, name) == 0) return i;
    }
    return -1;
}

static int key_type(int kind, const char *key)
{
    int i;
    for (i = 0; i < KEYS_MAX && kinds[kind].keys[i].key != NULL; i++) {
        if (strcmp(kinds[kind].keys[i].key, key) == 0) return kinds[kind].keys[i].value;
    }
    return kinds[kind].open ? V_TEXT : -1; /* a behavior's parameter: any text */
}

static int find_prefab(const wgf_ecs_priv_scene_file_data_t *data, const char *name)
{
    int i;
    for (i = 0; i < data->count; i++) {
        if (data->things[i].prefab && data->things[i].parent < 0 && strcmp(data->things[i].name, name) == 0) return i;
    }
    return -1;
}

/* The block above whose path is `path`, a prefab's or a scene file's actor's as `prefab` specifies;
 * -1 for none. */
static int find_path(const wgf_ecs_priv_scene_file_data_t *data, const char *path, bool prefab)
{
    int i;
    for (i = 0; i < data->count; i++) {
        if (data->things[i].prefab == prefab && strcmp(data->things[i].path, path) == 0) return i;
    }
    return -1;
}

/* A new block at `path`, under block `parent` (-1: at the top), its first line `number`; NULL out of memory. */
static thing_t *add_thing(wgf_ecs_priv_scene_file_data_t *data, bool prefab, int parent, const char *path, int number)
{
    const char *slash = path != NULL ? strrchr(path, '/') : NULL;
    thing_t *thing;
    if (data->count == data->capacity) {
        const int capacity = data->capacity > 0 ? data->capacity * 2 : 16;
        thing_t *grown = (thing_t *)realloc(data->things, sizeof(thing_t) * (size_t)capacity);
        if (grown == NULL) return NULL;
        data->things = grown;
        data->capacity = capacity;
    }
    thing = &data->things[data->count++];
    memset(thing, 0, sizeof(*thing));
    thing->prefab = prefab;
    thing->parent = parent;
    thing->from = -1;
    thing->kind = -1;
    thing->number = number;
    if (path != NULL) {
        wgf_core_priv_format(thing->name, sizeof(thing->name), "%s", slash != NULL ? slash + 1 : path);
        wgf_core_priv_format(thing->path, sizeof(thing->path), "%s", path);
    }
    return thing;
}

/* Whether block `thing` is at or under a glTF file's model (a `model path=` line, its own or
 * its prefab's): what is under it may name the file's nodes. */
static bool under_file(const wgf_ecs_priv_scene_file_data_t *data, int thing, int depth)
{
    const thing_t *block;
    int i, j;
    if (thing < 0 || depth >= DEPTH_MAX) return false;
    block = &data->things[thing];
    if (block->implied || block->missing) return true; /* what a missing file has isn't known */
    for (i = 0; i < block->count; i++) {
        const line_t *line = &block->lines[i];
        if (kinds[line->kind].role != ROLE_KIND || kinds[line->kind].what != WGF_ACTOR_KIND_MODEL) continue;
        for (j = 0; j < line->count; j++) {
            if (strcmp(line->settings[j].key, "path") == 0) return true;
        }
    }
    return under_file(data, block->from, depth + 1) || under_file(data, block->parent, depth + 1);
}

/* The block at `path`, where one isn't written: implied, for a glTF file's node between a block
 * and one written above it, at or under the file's model (so a path mistyped elsewhere is
 * still refused); -1 where it can't be. */
static int imply(wgf_ecs_priv_scene_file_data_t *data, const char *path, bool prefab, int number)
{
    char above[PATH_MAX_BYTES];
    const char *slash = strrchr(path, '/');
    const char *name = slash != NULL ? slash + 1 : path;
    thing_t *thing;
    int parent;
    if (slash == NULL || name[0] == '\0' || strlen(name) >= WGF_ECS_PRIV_NAME_MAX) return -1;
    wgf_core_priv_format(above, sizeof(above), "%.*s", (int)(slash - path), path);
    parent = find_path(data, above, prefab);
    if (parent < 0) parent = imply(data, above, prefab, number);
    if (parent < 0 || !under_file(data, parent, 0)) return -1;
    thing = add_thing(data, prefab, parent, path, number);
    if (thing == NULL) return -1;
    thing->implied = true;
    return data->count - 1;
}

/* The kind a block is: its own kind line's, or its prefab's (-1: a plain actor). */
static int kind_of(const wgf_ecs_priv_scene_file_data_t *data, int thing)
{
    int depth;
    for (depth = 0; thing >= 0 && depth < DEPTH_MAX; depth++) {
        if (data->things[thing].kind >= 0) return data->things[thing].kind;
        thing = data->things[thing].from;
    }
    return -1;
}

static bool is_layer(int kind)
{
    return kinds[kind].role == ROLE_KIND &&
           (kinds[kind].what == WGF_ACTOR_KIND_LAYER2D || kinds[kind].what == WGF_ACTOR_KIND_LAYER3D);
}

/* A `collider_layers` line's words, each name=bits, added to the file's names; false, failed,
 * for one that isn't, a name written twice, or more than 32. */
static bool add_layer_names(parser_t *parser, char **words)
{
    int i, j;
    for (i = 1; words[i] != NULL; i++) {
        char *eq = strchr(words[i], '='), *rest = NULL;
        long bits;
        if (eq != NULL) *eq = '\0';
        errno = 0;
        bits = eq != NULL ? strtol(eq + 1, &rest, 0) : 0;
        if (eq == NULL || eq == words[i] || rest == eq + 1 || *rest != '\0' || errno != 0 ||
            strlen(words[i]) >= WGF_ECS_PRIV_NAME_MAX || (words[i][0] >= '0' && words[i][0] <= '9') ||
            words[i][0] == '-' || strchr(words[i], '|') != NULL) {
            fail(parser, "a collider layer is name=bits, its name not starting with a digit", words[i]);
            return false;
        }
        for (j = 0; j < parser->layer_count; j++) {
            if (strcmp(parser->layers[j].name, words[i]) == 0) {
                fail(parser, "a collider layer named twice", words[i]);
                return false;
            }
        }
        if (parser->layer_count == LAYER_NAMES_MAX) {
            fail(parser, "more than 32 collider layers named", words[i]);
            return false;
        }
        wgf_core_priv_format(parser->layers[parser->layer_count].name, WGF_ECS_PRIV_NAME_MAX, "%s", words[i]);
        parser->layers[parser->layer_count++].bits = (int)bits;
    }
    return true;
}

/* A collision_layer=, collision_mask=, or solid_mask= written with the file's layer names
 * (`rock|bullet`) into `out` as its number; false for a name the file doesn't have. A value
 * written as a number is left alone (out empty). */
static bool layer_bits(const parser_t *parser, const char *key, const char *value, char *out, size_t out_size)
{
    const char *at = value;
    int bits = 0, j;
    out[0] = '\0';
    if (strcmp(key, "collision_layer") != 0 && strcmp(key, "collision_mask") != 0 && strcmp(key, "solid_mask") != 0) {
        return true;
    }
    if (value[0] == '\0' || value[0] == '-' || (value[0] >= '0' && value[0] <= '9')) return true;
    while (*at != '\0') {
        const char *bar = strchr(at, '|');
        const size_t length = bar != NULL ? (size_t)(bar - at) : strlen(at);
        for (j = 0; j < parser->layer_count; j++) {
            if (strlen(parser->layers[j].name) == length && strncmp(parser->layers[j].name, at, length) == 0) break;
        }
        if (j == parser->layer_count) return false;
        bits |= parser->layers[j].bits;
        at += length + (bar != NULL ? 1 : 0);
        if (bar != NULL && *at == '\0') return false; /* a | with nothing after it */
    }
    wgf_core_priv_format(out, out_size, "%d", bits);
    return true;
}

static bool add_line(parser_t *parser, thing_t *thing, int kind, char **words)
{
    line_t *line;
    int i, n = 0;
    for (n = 0; words[n] != NULL; n++) {
    }
    if (thing->count == thing->capacity) {
        const int capacity = thing->capacity > 0 ? thing->capacity * 2 : 8;
        line_t *grown = (line_t *)realloc(thing->lines, sizeof(line_t) * (size_t)capacity);
        if (grown == NULL) return false;
        thing->lines = grown;
        thing->capacity = capacity;
    }
    line = &thing->lines[thing->count];
    line->kind = kind;
    line->number = parser->line;
    line->count = 0;
    line->settings = n > 0 ? (setting_t *)calloc((size_t)n, sizeof(setting_t)) : NULL;
    if (n > 0 && line->settings == NULL) return false;
    thing->count++;
    for (i = 0; i < n; i++) {
        char *eq = strchr(words[i], '=');
        char number[16];
        const char *text;
        int type;
        if (eq == NULL || eq == words[i]) {
            fail(parser, "a setting is key=value", words[i]);
            return true;
        }
        *eq = '\0';
        if (strpbrk(words[i], ".[]") != NULL) {
            fail(parser, "a key with . [ or ] is reserved for structured values", words[i]);
            return true;
        }
        type = key_type(kind, words[i]);
        if (type < 0) {
            fail(parser, "no such key for this line", words[i]);
            return true;
        }
        if ((size_t)(eq - words[i]) >= WGF_ECS_PRIV_NAME_MAX || strlen(eq + 1) >= WGF_ECS_PRIV_VALUE_MAX * 16) {
            fail(parser, "a key or value too long", words[i]);
            return true;
        }
        number[0] = '\0';
        if (kinds[kind].role != ROLE_BEHAVIOR && !layer_bits(parser, words[i], eq + 1, number, sizeof(number))) {
            fail(parser, "a collider layer the file doesn't name (a `collider_layers` line above it)", eq + 1);
            return true;
        }
        text = number[0] != '\0' ? number : eq + 1;
        if (!parse_value(type, text, parser->scratch)) {
            fail(parser, "a value of the wrong shape for its key", words[i]);
            return true;
        }
        wgf_core_priv_format(line->settings[i].key, sizeof(line->settings[i].key), "%s", words[i]);
        line->settings[i].value = (char *)malloc(strlen(text) + 1);
        if (line->settings[i].value == NULL) return false;
        memcpy(line->settings[i].value, text, strlen(text) + 1);
        line->count++;
    }
    return true;
}

static wgf_ecs_priv_scene_file_data_t *parse(const char *text, size_t size, const char *path, const parser_t *namer);

/* `file` retained as one that the data's `from` lines name; false out of memory. */
static bool name_file(wgf_ecs_priv_scene_file_data_t *data, const char *file)
{
    char **grown;
    int i;
    for (i = 0; i < data->file_count; i++) {
        if (strcmp(data->files[i], file) == 0) return true;
    }
    grown = (char **)realloc(data->files, sizeof(char *) * (size_t)(data->file_count + 1));
    if (grown == NULL) return false;
    data->files = grown;
    grown[data->file_count] = (char *)malloc(strlen(file) + 1);
    if (grown[data->file_count] == NULL) return false;
    strcpy(grown[data->file_count++], file);
    return true;
}

/* A path of the file `hash` is of, as the data it is brought into has it: it can't be one of its own blocks',
 * and stays the same as either file loads again. False where it is too long. */
static bool outside_path(uint32_t hash, const thing_t *from, char out[PATH_MAX_BYTES])
{
    if (from->outside) { /* another file's already */
        strcpy(out, from->path);
        return true;
    }
    wgf_core_priv_format(out, PATH_MAX_BYTES, "%08x:%s", (unsigned)hash, from->path);
    return strlen(from->path) + 9 < PATH_MAX_BYTES;
}

/* Prefab `top` of `from`, another file's data, brought into `data` with everything it is made of: its blocks,
 * and the prefabs they start as. Its lines are moved, not copied. Its block there, or -1 out of memory, or for a
 * path too long. */
static int bring(wgf_ecs_priv_scene_file_data_t *data, wgf_ecs_priv_scene_file_data_t *from, int top, uint32_t hash)
{
    int *place = (int *)malloc(sizeof(int) * (size_t)from->count); /* each block's in `data`; -1 not brought */
    bool more = true, ok = place != NULL;
    int i;
    if (!ok) return -1;
    for (i = 0; i < from->count; i++) place[i] = i == top ? 0 : -1;
    while (more) { /* 0: to be brought, with what is under it and what it starts as */
        more = false;
        for (i = 0; i < from->count; i++) {
            const thing_t *thing = &from->things[i];
            if (place[i] < 0 && thing->parent >= 0 && place[thing->parent] >= 0) {
                place[i] = 0;
                more = true;
            }
            if (place[i] >= 0 && thing->from >= 0 && place[thing->from] < 0) {
                place[thing->from] = 0;
                more = true;
            }
        }
    }
    for (i = 0; ok && i < from->count; i++) { /* a parent before what is under it, as they are read */
        thing_t *thing = &from->things[i], *made;
        char path[PATH_MAX_BYTES];
        int there;
        if (place[i] < 0) continue;
        ok = outside_path(hash, thing, path);
        there = ok ? find_path(data, path, true) : -1;
        if (there >= 0) { /* by way of another file */
            place[i] = there;
            thing->from = -1;
            continue;
        }
        made = ok ? add_thing(data, true, thing->parent >= 0 ? place[thing->parent] : -1, path, thing->number) : NULL;
        ok = made != NULL;
        if (!ok) break;
        place[i] = data->count - 1;
        made->outside = true;
        made->implied = thing->implied;
        made->missing = thing->missing;
        made->kind = thing->kind;
        made->lines = thing->lines;
        made->count = thing->count;
        made->capacity = thing->capacity;
        thing->lines = NULL;
        thing->count = thing->capacity = 0;
    }
    for (i = 0; ok && i < from->count; i++) {
        if (place[i] >= 0 && from->things[i].from >= 0) data->things[place[i]].from = place[from->things[i].from];
    }
    i = ok ? place[top] : -1;
    free(place);
    return i;
}

/* `from "file" name`: block `open` starts as prefab `name` of the scene file at `file`, a path from the root as
 * each file a line names. Where there isn't one the block is a placeholder, logged. */
static void start_from(parser_t *parser, wgf_ecs_priv_scene_file_data_t *data, int open, const char *file,
                       const char *name)
{
    const parser_t *up;
    wgf_ecs_priv_scene_file_data_t *from = NULL;
    char path[WGF_CORE_PRIV_FS_PATH_MAX], at[PATH_MAX_BYTES];
    unsigned char *bytes;
    uint32_t hash = 2166136261u;
    const char *c;
    int size, prefab = -1;
    if (!name_file(data, file)) {
        fail(parser, "out of memory", NULL);
        return;
    }
    if (parser->path == NULL) {
        data->things[open].missing = true;
        return;
    }
    if (!wgf_core_priv_fs_normalize_path(file, path, sizeof(path))) {
        fail(parser, "`from` names a file by its path under the root", file);
        return;
    }
    for (up = parser; up != NULL; up = up->above) {
        if (strcmp(up->path, path) == 0) {
            fail(parser, "a file that starts as a prefab of its own, by way of the files they name", file);
            return;
        }
    }
    for (c = path; *c != '\0'; c++) hash = (hash ^ (uint8_t)*c) * 16777619u;
    wgf_core_priv_format(at, sizeof(at), "%08x:%s", (unsigned)hash, name);
    prefab = find_path(data, at, true); /* brought by a block above */
    if (prefab < 0) {
        if (wgf_core_priv_fs_read(path, &bytes, &size)) {
            from = parse((const char *)bytes, (size_t)size, path, parser);
            wgf_core_priv_fs_read_free(bytes);
        }
        prefab = from != NULL ? find_prefab(from, name) : -1;
        if (prefab < 0) {
            wgf_log_error("wgf_scene_file: %s:%d: no prefab %s in %s%s: a placeholder is in its place", parser->path,
                          parser->line, name, file, from != NULL ? "" : ", which isn't there or can't be read");
            data->things[open].missing = true;
            wgf_ecs_priv_scene_file_data_free(from);
            return;
        }
        prefab = bring(data, from, prefab, hash);
        wgf_ecs_priv_scene_file_data_free(from);
        if (prefab < 0) {
            fail(parser, "a prefab with a path too long, or out of memory", name);
            return;
        }
    }
    data->things[open].from = prefab;
}

wgf_ecs_priv_scene_file_data_t *wgf_ecs_priv_scene_file_parse(const char *text, size_t size, const char *path)
{
    return parse(text, size, path, NULL);
}

static wgf_ecs_priv_scene_file_data_t *parse(const char *text, size_t size, const char *path, const parser_t *namer)
{
    parser_t parser = {0};
    wgf_ecs_priv_scene_file_data_t *data = (wgf_ecs_priv_scene_file_data_t *)calloc(1, sizeof(*data));
    const char *p = text, *end = text + size;
    int open = -1; /* the block open, into things */
    bool header = false;
    parser.path = path;
    parser.above = namer;
    parser.scratch = (value_t *)malloc(sizeof(value_t));
    if (data == NULL || parser.scratch == NULL) {
        free(data);
        free(parser.scratch);
        if (path != NULL) wgf_log_error("wgf_scene_file: %s: out of memory", path);
        return NULL;
    }
    data->scene = -1;
    if (size > FILE_MAX) {
        if (path != NULL) wgf_log_error("wgf_scene_file: %s: larger than 4 MB", path);
        wgf_ecs_priv_scene_file_data_free(data);
        free(parser.scratch);
        return NULL;
    }
    while (p < end && !parser.failed) {
        char line[LINE_MAX_BYTES], *words[WORDS_MAX], *hash;
        const char *newline = (const char *)memchr(p, '\n', (size_t)(end - p));
        size_t n = newline != NULL ? (size_t)(newline - p) : (size_t)(end - p), i;
        parser.line++;
        if (n >= sizeof(line)) {
            fail(&parser, "a line longer than 4096 bytes", NULL);
            break;
        }
        memcpy(line, p, n);
        line[n] = '\0';
        p += n + (newline != NULL ? 1 : 0);
        if (n > 0 && line[n - 1] == '\r') line[--n] = '\0';
        for (i = 0; i < n; i++) {
            if ((unsigned char)line[i] < 0x20 && line[i] != '\t') {
                fail(&parser, "a control character", NULL);
                break;
            }
        }
        if (parser.failed) break;
        /* a comment: from a # outside quotes */
        {
            bool quoted = false;
            for (hash = line; *hash != '\0'; hash++) {
                if (*hash == '"' && (hash == line || hash[-1] != '\\')) quoted = !quoted;
                if (*hash == '#' && !quoted) {
                    /* a color's # follows =, a comma, or a key's time (t:#..): a value, not a comment */
                    if (hash > line && (hash[-1] == '=' || hash[-1] == ',' || hash[-1] == ':')) continue;
                    *hash = '\0';
                    break;
                }
            }
        }
        if (!split(line, words, WORDS_MAX)) {
            fail(&parser, "an unclosed quote, or more than 127 words", NULL);
            break;
        }
        if (words[0] == NULL) continue;
        if (!header) {
            if (strcmp(words[0], "wgf-scene") == 0 && words[1] != NULL && strcmp(words[1], "1") == 0) {
                fail(&parser, "version 1's entities are actors now: the file's blocks are `actor`, at `wgf-scene 2`",
                     NULL);
                break;
            }
            if (strcmp(words[0], "wgf-scene") != 0 || words[1] == NULL || strcmp(words[1], "2") != 0 ||
                words[2] != NULL) {
                fail(&parser, "the first line is `wgf-scene 2`", words[0]);
                break;
            }
            header = true;
            continue;
        }
        if (strcmp(words[0], "prefab") == 0 || strcmp(words[0], "actor") == 0) {
            const bool prefab = words[0][0] == 'p';
            const char *slash = words[1] != NULL ? strrchr(words[1], '/') : NULL;
            const char *name = slash != NULL ? slash + 1 : words[1];
            int parent = -1, depth = 0;
            thing_t *thing;
            if (open >= 0) {
                fail(&parser, "a block inside another: blocks are flat, a part naming its parent by path", words[0]);
                break;
            }
            if ((prefab && words[1] == NULL) || (words[1] != NULL && words[2] != NULL) ||
                (words[1] != NULL && strlen(words[1]) >= PATH_MAX_BYTES) ||
                (name != NULL && (name[0] == '\0' || strlen(name) >= WGF_ECS_PRIV_NAME_MAX))) {
                fail(&parser, prefab ? "prefab accepts a path, its name under 64 bytes"
                                     : "actor accepts a path or none, its name under 64 bytes", NULL);
                break;
            }
            if (slash != NULL) { /* a part: its parent a block above, at that path */
                char above[PATH_MAX_BYTES];
                const char *c;
                wgf_core_priv_format(above, sizeof(above), "%.*s", (int)(slash - words[1]), words[1]);
                parent = find_path(data, above, prefab);
                if (parent < 0) parent = imply(data, above, prefab, parser.line); /* a file's nodes in between */
                for (c = words[1]; *c != '\0'; c++) depth += *c == '/';
                if (parent < 0) {
                    fail(&parser, "no block above at its parent's path", above);
                    break;
                }
                if (depth >= DEPTH_MAX) {
                    fail(&parser, "a path deeper than 32", words[1]);
                    break;
                }
                if (parent == data->scene) {
                    fail(&parser, "the scene's block doesn't have actors under it: they are on its layers", words[1]);
                    break;
                }
            }
            if (words[1] != NULL && find_path(data, words[1], prefab) >= 0) {
                fail(&parser, prefab ? "a second prefab block at that path" : "a second actor block at that path",
                     words[1]);
                break;
            }
            thing = add_thing(data, prefab, parent, words[1], parser.line);
            if (thing == NULL) break;
            if (parent < 0 && prefab) data->prefabs++;
            else if (parent < 0) data->actors++;
            open = data->count - 1;
        } else if (strcmp(words[0], "end") == 0) {
            if (open < 0 || words[1] != NULL) {
                fail(&parser, open < 0 ? "an `end` with nothing to end" : "`end` doesn't accept anything", NULL);
                break;
            }
            open = -1;
        } else if (strcmp(words[0], "from") == 0) {
            thing_t *thing = open >= 0 ? &data->things[open] : NULL;
            const int prefab = thing != NULL && words[1] != NULL ? find_prefab(data, words[1]) : -1;
            if (thing == NULL || thing->count > 0 || thing->from >= 0 || thing->missing || words[1] == NULL ||
                (words[2] != NULL && words[3] != NULL)) {
                fail(&parser, "`from <prefab>`, or `from <file> <prefab>`, comes first in an actor or prefab", NULL);
                break;
            }
            if (words[2] != NULL) {
                start_from(&parser, data, open, words[1], words[2]);
                continue;
            }
            if (prefab < 0) {
                fail(&parser, "no prefab of that name above it", words[1]);
                break;
            }
            thing->from = prefab;
        } else if (open < 0 && strcmp(words[0], "collider_layers") == 0) {
            if (!add_layer_names(&parser, words)) break;
        } else {
            const int kind = find_kind(words[0]);
            thing_t *thing = open >= 0 ? &data->things[open] : NULL;
            if (thing == NULL) {
                fail(&parser, "a line is `prefab`, `actor`, `end`, or a line inside one", words[0]);
                break;
            }
            if (kind < 0) {
                fail(&parser, "no such kind or component", words[0]);
                break;
            }
            if (kinds[kind].role == ROLE_KIND || kinds[kind].role == ROLE_SCENE) {
                /* one kind, its own or its prefab's */
                const int inherited = thing->from >= 0 ? kind_of(data, thing->from) : -1;
                const bool layer = is_layer(kind), scene = kinds[kind].role == ROLE_SCENE;
                if ((thing->kind >= 0 && thing->kind != kind) || (inherited >= 0 && inherited != kind)) {
                    fail(&parser, "an actor is one kind: put the other in a part of it (a block at its path/<name>)",
                         words[0]);
                    break;
                }
                if ((layer || scene) && (thing->prefab || thing->parent >= 0 || thing->from >= 0)) {
                    fail(&parser, layer ? "a layer is a top actor: never a prefab, from one, or inside another actor"
                                        : "the scene's own block is a top actor: never a prefab, from one, or inside "
                                          "another actor",
                         words[0]);
                    break;
                }
                if (scene && data->scene >= 0 && data->scene != open) {
                    fail(&parser, "a second block with a scene line: a file describes one scene", NULL);
                    break;
                }
                if (layer && thing->kind < 0) data->layers++;
                if (scene) data->scene = open;
                thing->kind = kind;
            }
            if (!add_line(&parser, thing, kind, words + 1)) {
                if (path != NULL) wgf_log_error("wgf_scene_file: %s: out of memory", path);
                parser.failed = true;
            }
        }
    }
    if (!parser.failed && !header) fail(&parser, "empty: the first line is `wgf-scene 2`", NULL);
    if (!parser.failed && open >= 0)
        fail(&parser, "the file ended inside an actor or prefab: its `end` is missing", NULL);
    if (!parser.failed && WGF_ECS_PRIV_SCENE_FILE_WHOLE(data)) { /* a whole scene: its top actors its layers */
        int i;
        for (i = 0; i < data->count && !parser.failed; i++) {
            const thing_t *thing = &data->things[i];
            if (thing->prefab || thing->parent >= 0 || i == data->scene) continue;
            if (thing->kind >= 0 && is_layer(thing->kind)) continue;
            parser.line = thing->number;
            fail(&parser, "a file with a layer or a scene line describes a scene, whose top actors are its layers: "
                          "put this actor on a layer (a block at <layer>/<name>)", thing->path);
        }
    }
    free(parser.scratch);
    if (parser.failed) {
        wgf_ecs_priv_scene_file_data_free(data);
        return NULL;
    }
    return data;
}

/* ---- applying a line -------------------------------------------------------------- */

typedef struct after_t { /* what happens once the actor is placed: a burst or a prewarm, a voice played */
    int burst;
    float prewarm;
    bool play;
    bool surface[2]; /* a model's roughness and metallic, set once its mesh is */
    float surface_value[2];
} after_t;

/* A model's roughness= and metallic=, applied once its lines have provided it its mesh. */
static void apply_surface(wgf_actor_t model, const after_t *after)
{
    const wgf_gfx_priv_model_hooks_t *hooks = wgf_gfx_priv_get_model_hooks();
    int i;
    for (i = 0; i < 2; i++) {
        if (!after->surface[i] || hooks == NULL || hooks->set_surface(model, i == 1, after->surface_value[i])) continue;
        wgf_log_warn("wgf_scene_file: model %s=: not set: a glTF file's root (set it in a node's block), a model "
                     "without a mesh, or a custom material",
                     i == 1 ? "metallic" : "roughness");
    }
}

static float f(const value_t *v, int i)
{
    return (float)v->n[i];
}

/* What a line's settings set: a kind's (KIND + its actor type), a component's, the
 * transform's, a behavior's. */
#define KIND 100
#define BEHAVIOR (-1)
#define SCENE (-2)

static int what_of(int kind)
{
    switch (kinds[kind].role) {
        case ROLE_TRANSFORM: return 0;
        case ROLE_KIND: return KIND + kinds[kind].what;
        case ROLE_BEHAVIOR: return BEHAVIOR;
        case ROLE_SCENE: return SCENE;
        default: return kinds[kind].what;
    }
}

/* An emitter's key, 2D or 3D, through the particles part's hooks (set: it made the
 * emitter); a burst and a prewarm retained for when it is placed. */
static void apply_emitter(wgf_actor_t e, const char *key, const value_t *v, after_t *after)
{
    const wgf_gfx_priv_emitter_scene_file_t *hooks = wgf_gfx_priv_get_emitter_scene_file();
    if (strcmp(key, "burst") == 0) {
        after->burst = (int)v->n[0];
    } else if (strcmp(key, "prewarm") == 0) {
        after->prewarm = f(v, 0);
    } else if (hooks != NULL) {
        hooks->apply(e, key, v->n, v->count, v->colors, v->count, v->truth, v->text);
    }
}

/* Whether `what` (an arcade line, a collider's box) can be applied: its arcade body enabled
 * (wgf_app_enable_arcade2d, _arcade3d), which sets what applies an arcade2d line's setting, or an
 * arcade3d line's or a collider's box (wgf_ecs_priv_get_arcade). Without it, an error, once: an
 * application that loads scene files doesn't link an arcade body, or box colliders' meetings. */
static bool arcade_enabled(bool three, const char *what)
{
    static bool logged[2];
    if (wgf_ecs_priv_get_arcade(three) != NULL) return true;
    if (!logged[three]) {
        wgf_log_error("wgf_scene_file: %s: arcade%s bodies aren't enabled (wgf_app_enable_arcade%s): skipped, as "
                      "every %s is",
                      what, three ? "3d" : "2d", three ? "3d" : "2d",
                      three ? "arcade3d line and collider box or mesh" : "arcade2d line");
        logged[three] = true;
    }
    return false;
}

/* Set by wgf_scene_create_from_file (wgf_ecs_scene_from_file.c): the scenes' side, which creates a
 * file's layers and applies a 2D layer's and the scene's own settings. NULL: a file that
 * describes a scene isn't spawned, and an application that loads scene files doesn't link
 * scenes or layers through them. */
static const wgf_ecs_priv_scene_file_scene_t *scene_side;

/* The actor a V_REF's text refers to from `actor`; 0 for "" and for none. */
static wgf_actor_t reference(wgf_actor_t actor, const char *text)
{
    return text[0] == '@' ? wgf_ecs_priv_resolve_reference(actor, text + 1) : 0;
}

static void apply_setting(wgf_actor_t actor, int kind, const setting_t *s, value_t *v, after_t *after, int behavior)
{
    const wgf_actor_t e = actor;
    const char *key = s->key;
    const int type = key_type(kind, key);
    if (!parse_value(type, s->value, v)) return; /* checked as the file was read */
    if (kinds[kind].role == ROLE_KIND && strcmp(key, "visible") == 0) { /* every kind's: the actor's flag */
        wgf_actor_set_visible(e, v->truth);
        return;
    }
    if (kinds[kind].role == ROLE_KIND && strcmp(key, "pickable") == 0) { /* every kind's too */
        wgf_actor_set_pickable(e, v->truth);
        return;
    }
    switch (what_of(kind)) {
        case 0:
            if (strcmp(key, "position") == 0) wgf_actor_set_position(e, f(v, 0), f(v, 1), f(v, 2));
            else if (strcmp(key, "rotation") == 0) wgf_actor_set_rotation(e, f(v, 0), f(v, 1), f(v, 2));
            else wgf_actor_set_scale(e, f(v, 0), f(v, 1), f(v, 2));
            break;
        case WGF_COMPONENT_MOTION:
            if (strcmp(key, "velocity") == 0) wgf_motion_set_velocity(e, f(v, 0), f(v, 1), f(v, 2));
            else if (strcmp(key, "spin") == 0) wgf_motion_set_spin(e, f(v, 0), f(v, 1), f(v, 2));
            else if (strcmp(key, "damping") == 0) wgf_motion_set_damping(e, f(v, 0));
            else wgf_motion_set_max_speed(e, f(v, 0));
            break;
        case WGF_COMPONENT_BOUNDS:
            if (strcmp(key, "rect") == 0) wgf_bounds_set_rect(e, f(v, 0), f(v, 1), f(v, 2), f(v, 3));
            else if (strcmp(key, "mode") == 0) wgf_bounds_set_mode(e, (wgf_bounds_mode_t)(int)v->n[0]);
            else if (strcmp(key, "visible_area") == 0) wgf_bounds_set_visible_area(e, v->truth);
            else wgf_bounds_set_margin(e, f(v, 0));
            break;
        case WGF_COMPONENT_LIFETIME: wgf_lifetime_set_seconds(e, f(v, 0)); break;
        case WGF_COMPONENT_COLLIDER:
            if (strcmp(key, "radius") == 0) wgf_collider_set_radius(e, f(v, 0));
            else if (strcmp(key, "rectangle") == 0) wgf_collider_set_rectangle(e, f(v, 0), f(v, 1));
            else if (strcmp(key, "box") == 0 || strcmp(key, "mesh") == 0) {
                /* through the hook, which links box colliders' meetings and mesh colliders' triangles */
                const bool mesh = key[0] == 'm';
                if ((!mesh || v->truth) && arcade_enabled(true, mesh ? "a collider's mesh" : "a collider's box")) {
                    wgf_ecs_priv_get_arcade(true)(e, WGF_COMPONENT_COLLIDER, key, v->n);
                }
            }
            else if (strcmp(key, "polygon") == 0) {
                float points[WGF_COLLIDER_POLYGON_MAX * 2];
                int i, n = v->count < WGF_COLLIDER_POLYGON_MAX * 2 ? v->count : WGF_COLLIDER_POLYGON_MAX * 2;
                for (i = 0; i < n; i++) points[i] = f(v, i);
                if (!wgf_collider_set_polygon(e, points, v->count)) {
                    wgf_log_warn("wgf_scene_file: a collider's polygon has 3 to %d points", WGF_COLLIDER_POLYGON_MAX);
                }
            } else if (strcmp(key, "segment") == 0) wgf_collider_set_segment(e, f(v, 0), f(v, 1), f(v, 2), f(v, 3));
            else if (strcmp(key, "offset") == 0) wgf_collider_set_offset(e, f(v, 0), f(v, 1));
            else if (strcmp(key, "collision_layer") == 0) wgf_collider_set_collision_layer(e, (int)v->n[0]);
            else if (strcmp(key, "collidable") == 0) wgf_actor_set_collidable(e, v->truth);
            else wgf_collider_set_collision_mask(e, (int)v->n[0]);
            break;
        case WGF_COMPONENT_ARCADE2D:
        case WGF_COMPONENT_ARCADE3D:
        { /* through its hook: its line wasn't added without it */
            const wgf_ecs_priv_arcade_set_t set = wgf_ecs_priv_get_arcade(what_of(kind) == WGF_COMPONENT_ARCADE3D);
            if (set != NULL) set(e, (wgf_component_t)what_of(kind), key, v->n);
            break;
        }
        case WGF_COMPONENT_BODY3D:
        case WGF_COMPONENT_VEHICLE:
        case WGF_COMPONENT_BODY2D:
        case WGF_COMPONENT_JOINT2D: { /* through physics' hooks: one wasn't added without them */
            const wgf_ecs_priv_part_component_t *part = wgf_ecs_priv_get_part_component((wgf_component_t)what_of(kind));
            if (part != NULL && wgf_actor_has_component(e, (wgf_component_t)what_of(kind))) {
                part->set(e, key, v->text);
            }
            break;
        }
        case BEHAVIOR: /* its name, which added it, is its line's */
            if (strcmp(key, "name") != 0) wgf_behavior_set_param(e, behavior, key, v->text);
            break;
        case KIND + WGF_ACTOR_KIND_SHAPE2D:
            if (strcmp(key, "rectangle") == 0) wgf_shape2d_set_rectangle(actor, f(v, 0), f(v, 1));
            else if (strcmp(key, "circle") == 0) wgf_shape2d_set_circle(actor, f(v, 0));
            else if (strcmp(key, "line") == 0) wgf_shape2d_set_line(actor, f(v, 0), f(v, 1), f(v, 2), f(v, 3));
            else if (strcmp(key, "polygon") == 0) {
                float points[POINTS_MAX];
                int i;
                for (i = 0; i < v->count; i++) points[i] = f(v, i);
                wgf_shape2d_set_polygon(actor, points, v->count);
            } else if (strcmp(key, "outline") == 0) wgf_shape2d_set_outline(actor, f(v, 0));
            else if (strcmp(key, "corner") == 0) wgf_shape2d_set_corner_radius(actor, f(v, 0));
            else if (strcmp(key, "color") == 0) wgf_shape2d_set_color(actor, v->colors[0]);
            else wgf_shape2d_set_pivot(actor, f(v, 0), f(v, 1));
            break;
        case KIND + WGF_ACTOR_KIND_SPRITE:
            if (strcmp(key, "texture") == 0) {
                const wgf_texture_t texture = wgf_gfx_priv_texture_create(v->text);
                wgf_sprite_set_texture(actor, texture);
                wgf_core_priv_resource_release(texture); /* the sprite retains its own */
            } else if (strcmp(key, "source_rect") == 0)
                wgf_sprite_set_source_rect(actor, f(v, 0), f(v, 1), f(v, 2), f(v, 3));
            else if (strcmp(key, "size") == 0) wgf_sprite_set_size(actor, f(v, 0), f(v, 1));
            else if (strcmp(key, "pivot") == 0) wgf_sprite_set_pivot(actor, f(v, 0), f(v, 1));
            else if (strcmp(key, "alpha") == 0) {
                wgf_sprite_set_alpha_mode(actor, (wgf_alpha_mode_t)(int)v->n[0], wgf_sprite_get_alpha_cutoff(actor));
            } else if (strcmp(key, "cutoff") == 0) {
                wgf_sprite_set_alpha_mode(actor, wgf_sprite_get_alpha_mode(actor), f(v, 0));
            } else if (strcmp(key, "facing") == 0) wgf_sprite_set_facing(actor, (wgf_sprite_facing_t)(int)v->n[0]);
            else if (strcmp(key, "pick_alpha") == 0) wgf_sprite_set_pick_alpha(actor, f(v, 0));
            else wgf_sprite_set_tint(actor, v->colors[0]);
            break;
        case KIND + WGF_ACTOR_KIND_TEXT:
            if (strcmp(key, "string") == 0) wgf_text_set_string(actor, v->text);
            else if (strcmp(key, "font") == 0) {
                const wgf_font_t font = v->text[0] != '\0' ? wgf_gfx_priv_font_create(v->text) : 0;
                wgf_text_set_font(actor, font);
                if (font != 0) wgf_core_priv_resource_release(font);
            } else if (strcmp(key, "size") == 0) wgf_text_set_font_size(actor, f(v, 0));
            else if (strcmp(key, "color") == 0) wgf_text_set_color(actor, v->colors[0]);
            else if (strcmp(key, "wrap") == 0) wgf_text_set_wrap_width(actor, f(v, 0));
            else if (strcmp(key, "facing") == 0) wgf_text_set_facing(actor, (wgf_sprite_facing_t)(int)v->n[0]);
            else if (strcmp(key, "outline_width") == 0) wgf_text_set_outline_width(actor, f(v, 0));
            else if (strcmp(key, "outline_color") == 0) wgf_text_set_outline_color(actor, v->colors[0]);
            else if (strcmp(key, "shadow_offset") == 0) wgf_text_set_shadow_offset(actor, f(v, 0), f(v, 1));
            else if (strcmp(key, "shadow_color") == 0) wgf_text_set_shadow_color(actor, v->colors[0]);
            else wgf_text_set_align(actor, (wgf_text_halign_t)(int)v->n[0], (wgf_text_valign_t)(int)v->n[1]);
            break;
        case KIND + WGF_ACTOR_KIND_MODEL: { /* through a layer's hooks: a model wasn't made without one */
            const wgf_gfx_priv_model_hooks_t *hooks = wgf_gfx_priv_get_model_hooks();
            float params[4];
            int i;
            if (hooks == NULL || wgf_actor_get_kind(actor) != WGF_ACTOR_KIND_MODEL) break;
            if (strcmp(key, "cast_shadows") == 0 || strcmp(key, "receive_shadows") == 0) {
                hooks->set_shadows(actor, key[0] == 'c', v->truth);
                break;
            }
            if (strcmp(key, "tint") == 0) {
                hooks->set_tint(actor, v->colors[0]);
                break;
            }
            if (strcmp(key, "roughness") == 0 || strcmp(key, "metallic") == 0) {
                after->surface[key[0] == 'm'] = true;
                after->surface_value[key[0] == 'm'] = f(v, 0);
                break;
            }
            if (strcmp(key, "path") == 0) {
                hooks->set_path(actor, v->text);
                break;
            }
            for (i = 0; i < 4; i++) params[i] = i < v->count ? f(v, i) : 0.0f;
            hooks->set_shape(actor, key, params, v->count);
            break;
        }
        case KIND + WGF_ACTOR_KIND_EMITTER2D:
        case KIND + WGF_ACTOR_KIND_EMITTER3D:
            apply_emitter(actor, key, v, after);
            break;
        case KIND + WGF_ACTOR_KIND_CAMERA2D: wgf_camera2d_set_zoom(actor, f(v, 0)); break;
        case KIND + WGF_ACTOR_KIND_DECAL3D: { /* set: it made the decal */
            const wgf_gfx_priv_decal3d_scene_file_t *hooks = wgf_gfx_priv_get_decal3d_scene_file();
            if (hooks != NULL) hooks->apply(actor, key, v->n, v->colors[0], v->text);
            break;
        }
        case KIND + WGF_ACTOR_KIND_TRAIL3D: { /* set: it made the trail */
            const wgf_gfx_priv_trail3d_scene_file_t *hooks = wgf_gfx_priv_get_trail3d_scene_file();
            if (hooks != NULL) hooks->apply(actor, key, v->n, v->colors, v->truth);
            break;
        }
        case KIND + WGF_ACTOR_KIND_CLIP2D: { /* set: it made the clip */
            const wgf_gfx_priv_clip2d_scene_file_t *hooks = wgf_gfx_priv_get_clip2d_scene_file();
            if (hooks != NULL) hooks->set_size(actor, f(v, 0), f(v, 1));
            break;
        }
        case KIND + WGF_ACTOR_KIND_CAMERA3D:
            if (strcmp(key, "fov") == 0) wgf_camera3d_set_fov(actor, f(v, 0));
            else if (strcmp(key, "clip") == 0) wgf_camera3d_set_clip(actor, f(v, 0), f(v, 1));
            else if (strcmp(key, "orthographic") == 0) wgf_camera3d_set_orthographic(actor, v->truth);
            else wgf_camera3d_set_ortho_height(actor, f(v, 0));
            break;
        case KIND + WGF_ACTOR_KIND_LIGHT:
        case KIND + WGF_ACTOR_KIND_LAYER3D: { /* through the 3D side's hooks: one wasn't made without them */
            const wgf_gfx_priv_scene3d_t *hooks = wgf_gfx_priv_get_scene3d();
            if (hooks == NULL || (int)wgf_actor_get_kind(actor) != what_of(kind) - KIND) break;
            hooks->apply(actor, key, v->n, v->colors[0], v->truth, v->text,
                         type == V_REF ? reference(actor, v->text) : 0);
            break;
        }
        case KIND + WGF_ACTOR_KIND_LAYER2D:
        case SCENE: /* through the scenes' side: neither is made without it */
            if (scene_side == NULL) break;
            scene_side->apply(actor, key, v->truth, type == V_REF ? reference(actor, v->text) : 0);
            break;
        default: { /* the voice */
            const wgf_voice_t voice = wgf_actor_get_voice(e);
            if (strcmp(key, "sound") == 0 || strcmp(key, "streamed") == 0) {
                /* the sound once both are known: a streamed one is another kind */
                break;
            }
            if (strcmp(key, "volume") == 0) wgf_voice_set_volume(voice, f(v, 0));
            else if (strcmp(key, "pitch") == 0) wgf_voice_set_pitch(voice, f(v, 0));
            else if (strcmp(key, "pan") == 0) wgf_voice_set_pan(voice, f(v, 0));
            else if (strcmp(key, "loop") == 0) wgf_voice_set_loop(voice, v->truth);
            else after->play = v->truth;
            break;
        }
    }
}

/* A voice line's sound: its path and whether streamed, both read first. */
static void apply_sound(wgf_actor_t e, const line_t *line, value_t *v)
{
    const char *path = NULL;
    bool streamed = false;
    int i;
    for (i = 0; i < line->count; i++) {
        if (strcmp(line->settings[i].key, "sound") == 0) path = line->settings[i].value;
        if (strcmp(line->settings[i].key, "streamed") == 0 && parse_value(V_BOOL, line->settings[i].value, v)) {
            streamed = v->truth;
        }
    }
    if (path != NULL) {
        const wgf_sound_t sound =
            path[0] == '\0' ? 0
            : streamed       ? wgf_audio_priv_sound_create_streamed(path)
                             : wgf_audio_priv_sound_create(path);
        wgf_voice_set_sound(wgf_actor_get_voice(e), sound);
        if (sound != 0) wgf_core_priv_resource_release(sound);
    }
}

/* A block's lines on `actor`, a prefab's it starts as first. */
static value_t scratch; /* a value parsed into as a setting is applied: the main thread's */

static void apply_thing(const wgf_ecs_priv_scene_file_data_t *data, const thing_t *thing, wgf_actor_t actor,
                        after_t *after,
                        int *behavior, int depth)
{
    value_t *v = &scratch;
    int i, j;
    if (thing->from >= 0 && depth < DEPTH_MAX) {
        apply_thing(data, &data->things[thing->from], actor, after, behavior, depth + 1);
    }
    for (i = 0; i < thing->count; i++) {
        const line_t *line = &thing->lines[i];
        if (kinds[line->kind].role == ROLE_COMPONENT) {
            const int what = kinds[line->kind].what;
            if ((what == WGF_COMPONENT_ARCADE2D || what == WGF_COMPONENT_ARCADE3D) &&
                !arcade_enabled(what == WGF_COMPONENT_ARCADE3D,
                                what == WGF_COMPONENT_ARCADE2D ? "an arcade2d line" : "an arcade3d line")) {
                continue;
            }
            wgf_actor_add_component(actor, (wgf_component_t)what);
        }
        if (kinds[line->kind].role == ROLE_BEHAVIOR) {
            for (j = 0; j < line->count; j++) { /* name= adds one; without it, the last one's parameters */
                if (strcmp(line->settings[j].key, "name") == 0)
                    *behavior = wgf_actor_add_behavior(actor, line->settings[j].value);
            }
            if (*behavior == 0) {
                wgf_log_warn("wgf_scene_file: line %d: parameters for a behavior, but the actor doesn't have one yet",
                             line->number);
                continue;
            }
        }
        if (kinds[line->kind].what == WGF_COMPONENT_VOICE && kinds[line->kind].role == ROLE_COMPONENT) {
            apply_sound(actor, line, v);
        }
        for (j = 0; j < line->count; j++) apply_setting(actor, line->kind, &line->settings[j], v, after, *behavior);
    }
}

/* The type a light's block specifies, its prefab's first, the last `type=` of its light lines;
 * directional for none. */
static int light_type(const wgf_ecs_priv_scene_file_data_t *data, int thing, int depth)
{
    const thing_t *block = &data->things[thing];
    int type = block->from >= 0 && depth < DEPTH_MAX ? light_type(data, block->from, depth + 1) : 0;
    int i, j;
    for (i = 0; i < block->count; i++) {
        const line_t *line = &block->lines[i];
        if (what_of(line->kind) != KIND + WGF_ACTOR_KIND_LIGHT) continue;
        for (j = 0; j < line->count; j++) {
            if (strcmp(line->settings[j].key, "type") == 0 && parse_value(V_LIGHT, line->settings[j].value, &scratch)) {
                type = (int)scratch.n[0];
            }
        }
    }
    return type;
}

/* A layer's camera found, once what its file makes under it is made: its last `camera=`
 * applied again, one that doesn't refer to an actor warned. */
static void settle(const wgf_ecs_priv_scene_file_data_t *data, int thing, wgf_actor_t actor)
{
    const thing_t *block = &data->things[thing];
    const setting_t *camera = NULL;
    after_t after = {0};
    int i, j, kind = -1;
    if (block->kind < 0 || !is_layer(block->kind)) return;
    for (i = 0; i < block->count; i++) {
        const line_t *line = &block->lines[i];
        for (j = 0; is_layer(line->kind) && j < line->count; j++) {
            if (strcmp(line->settings[j].key, "camera") != 0) continue;
            camera = &line->settings[j];
            kind = line->kind;
        }
    }
    if (camera == NULL) return;
    if (camera->value[0] != '\0' && reference(actor, camera->value) == 0) {
        wgf_log_warn("wgf_scene_file: %s's camera=%s doesn't refer to an actor (a name on the layer, unique there, or "
                     "a path from one)",
                     block->path, camera->value);
    }
    apply_setting(actor, kind, camera, &scratch, &after, 0);
}

/* Whether a block starts as a prefab there isn't, its own `from` or one it leads to. */
static bool is_missing(const wgf_ecs_priv_scene_file_data_t *data, int thing)
{
    int depth;
    for (depth = 0; thing >= 0 && depth < DEPTH_MAX; depth++) {
        if (data->things[thing].missing) return true;
        thing = data->things[thing].from;
    }
    return false;
}

/* What shows where a prefab's file is missing: the placeholder checker, as a failed model's cube on a 3D
 * layer and as a sprite elsewhere, but for an actor made under none, which is plain. */
static wgf_actor_t make_placeholder(wgf_actor_t parent)
{
    const wgf_gfx_priv_model_hooks_t *hooks = wgf_gfx_priv_get_model_hooks();
    const wgf_actor_kind_t root = parent != 0 ? wgf_gfx_priv_actor_get_root_type(parent) : WGF_ACTOR_KIND_NONE;
    wgf_actor_t actor;
    if (root == WGF_ACTOR_KIND_LAYER3D && hooks != NULL) {
        actor = hooks->create();
        hooks->set_placeholder(actor);
        return actor;
    }
    if (root != WGF_ACTOR_KIND_LAYER2D) return wgf_actor_create();
    actor = wgf_sprite_create(wgf_gfx_priv_texture_get_placeholder());
    wgf_sprite_set_size(actor, 32, 32);
    return actor;
}

/* An actor of a block's kind (its own kind line's, or its prefab's): a plain actor for none,
 * and for a model before any layer is made (logged by the hooks' absence). */
static wgf_actor_t make_kind(const wgf_ecs_priv_scene_file_data_t *data, int thing, wgf_actor_t parent)
{
    const int kind = kind_of(data, thing);
    if (is_missing(data, thing)) return make_placeholder(parent);
    switch (kind >= 0 ? kinds[kind].what : -1) {
        case WGF_ACTOR_KIND_SHAPE2D: return wgf_shape2d_create();
        case WGF_ACTOR_KIND_SPRITE: return wgf_sprite_create(0);
        case WGF_ACTOR_KIND_TEXT: return wgf_text_create(0);
        case WGF_ACTOR_KIND_EMITTER2D:
        case WGF_ACTOR_KIND_EMITTER3D: {
            /* through the particles part's hooks: an application makes emitters to link them */
            const wgf_gfx_priv_emitter_scene_file_t *hooks = wgf_gfx_priv_get_emitter_scene_file();
            if (hooks != NULL) return hooks->create(kinds[kind].what == WGF_ACTOR_KIND_EMITTER2D);
            wgf_log_error("wgf_scene_file: the application doesn't have particles (a game: \"emitters\" in wgf.json's "
                          "features; C: call wgf_emitter2d_create): a plain actor made in its place");
            return wgf_actor_create();
        }
        case WGF_ACTOR_KIND_CAMERA2D: return wgf_camera2d_create();
        case WGF_ACTOR_KIND_CLIP2D: { /* through the pointer clips' enable sets */
            static bool logged;
            const wgf_gfx_priv_clip2d_scene_file_t *hooks = wgf_gfx_priv_get_clip2d_scene_file();
            if (hooks != NULL) return hooks->create();
            if (!logged) {
                wgf_log_error("wgf_scene_file: a clip2d: clips aren't enabled (wgf_app_enable_clips): a plain actor "
                              "made in its place");
            }
            logged = true;
            return wgf_actor_create();
        }
        case WGF_ACTOR_KIND_DECAL3D: { /* and decals' */
            static bool logged;
            const wgf_gfx_priv_decal3d_scene_file_t *hooks = wgf_gfx_priv_get_decal3d_scene_file();
            if (hooks != NULL) return hooks->create();
            if (!logged) {
                wgf_log_error("wgf_scene_file: a decal3d: decals aren't enabled (wgf_app_enable_decals): a plain "
                              "actor made in its place");
            }
            logged = true;
            return wgf_actor_create();
        }
        case WGF_ACTOR_KIND_TRAIL3D: { /* and trails' */
            static bool logged;
            const wgf_gfx_priv_trail3d_scene_file_t *hooks = wgf_gfx_priv_get_trail3d_scene_file();
            if (hooks != NULL) return hooks->create();
            if (!logged) {
                wgf_log_error("wgf_scene_file: a trail3d: trails aren't enabled (wgf_app_enable_trails): a plain "
                              "actor made in its place");
            }
            logged = true;
            return wgf_actor_create();
        }
        case WGF_ACTOR_KIND_CAMERA3D: return wgf_camera3d_create();
        case WGF_ACTOR_KIND_LIGHT: { /* through the 3D side's hooks, as a model is */
            const wgf_gfx_priv_scene3d_t *hooks = wgf_gfx_priv_get_scene3d();
            if (hooks != NULL) return hooks->create_light(light_type(data, thing, 0));
            wgf_log_warn("wgf_scene_file: a light lights a 3D layer: make one first (a plain actor created in its "
                         "place)");
            return wgf_actor_create();
        }
        case WGF_ACTOR_KIND_LAYER2D:
        case WGF_ACTOR_KIND_LAYER3D: /* through the scenes' side: a file with one isn't made without it */
            if (kinds[kind].role != ROLE_KIND || scene_side == NULL) return wgf_actor_create();
            return scene_side->create_layer(kinds[kind].what == WGF_ACTOR_KIND_LAYER3D);
        case WGF_ACTOR_KIND_MODEL: { /* through a layer's hooks: an application with no layer doesn't link 3D */
            const wgf_gfx_priv_model_hooks_t *hooks = wgf_gfx_priv_get_model_hooks();
            if (hooks != NULL) return hooks->create();
            wgf_log_warn("wgf_scene_file: a model is drawn on a layer: make one first (a plain actor created in its "
                         "place)");
            return wgf_actor_create();
        }
        default: return wgf_actor_create();
    }
}

static wgf_actor_t make(const wgf_ecs_priv_scene_file_data_t *data, int thing, wgf_actor_t parent, int depth);
static void overlay(const wgf_ecs_priv_scene_file_data_t *data, int thing, wgf_actor_t node, int depth);
static bool defer(int thing, wgf_actor_t root, int depth);
static void remember(int thing, wgf_actor_t actor, bool node);

/* Where a spawn_at places the top actor it creates, before it is snapped; none otherwise. */
static struct {
    bool set;
    float x, y, z, angle;
} placement;

/* The scene file whose blocks are being made: what a glTF file's root waits with. */
static wgf_scene_file_t making;

/* The node of a glTF file named `name` directly under `actor` (a file's root or one of its
 * nodes); 0 for none, and for any other actor. */
static wgf_actor_t file_node(wgf_actor_t actor, const char *name)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
    int i;
    if (actor_ptr == NULL || name[0] == '\0' ||
        !(actor_ptr->from_file || (actor_ptr->type == WGF_ACTOR_KIND_MODEL && actor_ptr->as.model.file_root))) {
        return 0;
    }
    for (i = 0; i < wgf_actor_get_child_count(actor); i++) {
        const wgf_actor_t child = wgf_actor_get_child(actor, i);
        const wgf_gfx_priv_actor_t *child_ptr = wgf_gfx_priv_actor_of(child);
        if (child_ptr != NULL && child_ptr->from_file && strcmp(wgf_actor_get_name(child), name) == 0) return child;
    }
    return 0;
}

/* Whether `actor` is a glTF file's root whose file is still loading: its tree isn't made yet. */
static bool file_loading(wgf_actor_t actor)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_MODEL && actor_ptr->as.model.file_root &&
           wgf_resource_get_status(actor_ptr->as.model.mesh) == WGF_RESOURCE_STATUS_PENDING;
}

/* Block `thing` made under `actor`, its parent's: a block naming one of a glTF file's nodes
 * there is that node, its lines applied to it (overlay); any other a new actor, but for an
 * implied one, which is only ever a node: what is under it isn't created, warned. The node or
 * the actor; 0 for none. */
static wgf_actor_t make_under(const wgf_ecs_priv_scene_file_data_t *data, int thing, wgf_actor_t actor, int depth)
{
    const wgf_actor_t node = file_node(actor, data->things[thing].name);
    if (node != 0) {
        overlay(data, thing, node, depth);
        return node;
    }
    if (data->things[thing].implied) {
        wgf_log_warn("wgf_scene_file: %s: not a node of its glTF file, and without a block of its own: what is "
                     "written under it isn't created",
                     data->things[thing].path);
        return 0;
    }
    return make(data, thing, actor, depth);
}

/* The blocks inside block `thing`, each made under `actor` (make_under). */
static void make_children(const wgf_ecs_priv_scene_file_data_t *data, int thing, wgf_actor_t actor, int depth)
{
    int i;
    if (depth >= DEPTH_MAX) return;
    if (data->things[thing].from >= 0) make_children(data, data->things[thing].from, actor, depth + 1);
    for (i = thing + 1; i < data->count; i++) {
        if (data->things[i].parent == thing) make_under(data, i, actor, depth + 1);
    }
}

/* The blocks inside block `thing`, under `actor`: made now, or, `actor` a glTF file's root
 * still loading, once its tree is (its nodes are what they name). */
static void make_children_of(const wgf_ecs_priv_scene_file_data_t *data, int thing, wgf_actor_t actor, int depth)
{
    if (file_loading(actor) && defer(thing, actor, depth)) return;
    make_children(data, thing, actor, depth);
}

/* Block `thing`'s lines on a glTF file's node, which the file made: its kind the file's. */
static void overlay(const wgf_ecs_priv_scene_file_data_t *data, int thing, wgf_actor_t node, int depth)
{
    after_t after = {0};
    int behavior = 0;
    const int kind = kind_of(data, thing);
    if (kind >= 0 && kinds[kind].role == ROLE_KIND && (int)kinds[kind].what != (int)wgf_actor_get_kind(node)) {
        wgf_log_warn("wgf_scene_file: %s: a glTF file's node is the kind its file makes it, not a %s",
                     data->things[thing].path, kinds[kind].name);
    }
    remember(thing, node, true);
    apply_thing(data, &data->things[thing], node, &after, &behavior, 0);
    apply_surface(node, &after);
    make_children_of(data, thing, node, depth);
    wgf_actor_snap(node);
    if (after.play) wgf_voice_play(wgf_actor_get_voice(node));
}

/* Block `thing`'s actor, its lines applied, then its children made, then it placed where it
 * is, its smoothing ended: so what is made with it (a burst) starts there. */
static wgf_actor_t make(const wgf_ecs_priv_scene_file_data_t *data, int thing, wgf_actor_t parent, int depth)
{
    after_t after = {0};
    int behavior = 0;
    const thing_t *block = &data->things[thing];
    const wgf_actor_t actor = make_kind(data, thing, parent);
    if (actor == 0) return 0;
    if (parent != 0) wgf_actor_set_parent(actor, parent);
    if (block->name[0] != '\0' && (!block->prefab || block->parent >= 0)) wgf_actor_set_name(actor, block->name);
    remember(thing, actor, false);
    apply_thing(data, block, actor, &after, &behavior, 0);
    apply_surface(actor, &after);
    make_children_of(data, thing, actor, depth);
    settle(data, thing, actor);
    if (depth == 0 && placement.set) {
        wgf_vec3_t angles = wgf_actor_get_rotation(actor);
        if (wgf_gfx_priv_actor_get_root_type(actor) == WGF_ACTOR_KIND_LAYER3D) {
            angles.y = placement.angle;
        } else {
            angles.z = placement.angle;
        }
        wgf_actor_set_position(actor, placement.x, placement.y, placement.z);
        wgf_actor_set_rotation(actor, angles.x, angles.y, angles.z);
    }
    wgf_actor_snap(actor);
    if ((after.prewarm > 0.0f || after.burst > 0) && wgf_gfx_priv_get_emitter_scene_file() != NULL) {
        wgf_gfx_priv_get_emitter_scene_file()->placed(actor, after.prewarm, after.burst); /* nothing for another kind */
    }
    if (after.play) wgf_voice_play(wgf_actor_get_voice(actor));
    return actor;
}

/* ---- the resource ---------------------------------------------------------------- */

typedef struct scene_t {
    wgf_core_priv_resource_t resource; /* first: the resource core's */
    wgf_ecs_priv_scene_file_data_t *data;
    wgf_prefab_t *prefabs; /* by block, its prefab's handle once found; NULL until the first */
} scene_t;

/* A prefab: its scene file, and its block there. */
typedef struct prefab_t {
    wgf_scene_file_t scene_file;
    int thing;
} prefab_t;

static bool prefabs_ready;
static wgf_core_priv_handle_pool_t prefab_pool;
static prefab_t *prefab_records;

static bool pool_ready;
static wgf_core_priv_handle_pool_t scene_pool;
static scene_t *scene_files;
static wgf_core_priv_resource_kind_t resource_kind;

static scene_t *scene_of_at(wgf_scene_file_t scene_file, const char *caller)
{
    uint16_t index;
    if (!pool_ready || !wgf_core_priv_handle_pool_resolve_at(&scene_pool, scene_file, &index, caller)) return NULL;
    return &scene_files[index];
}
#define scene_of(...) scene_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

static void *prepare(const char *path)
{
    unsigned char *bytes;
    int size;
    wgf_ecs_priv_scene_file_data_t *data;
    if (!wgf_core_priv_fs_read(path, &bytes, &size)) {
        wgf_log_warn("wgf_scene_file: %s: couldn't be read", path);
        return NULL;
    }
    data = wgf_ecs_priv_scene_file_parse((const char *)bytes, (size_t)size, path);
    wgf_core_priv_fs_read_free(bytes);
    return data;
}

/* Set by wgf_scene_file_enable_reload: what a scene's file loaded again changes, and what it retains
 * to change (wgf_ecs_scene_file_reload.c). NULL: scene files don't load again, and it doesn't retain anything. */
static const wgf_ecs_priv_scene_file_reload_t *scene_reload;

/* The file's data the scene file's, READY; in place of what it contained when it loads again, what it
 * made changed to the new file (again). */
static wgf_core_priv_load_step_t finish(void *prepared, wgf_handle_t resource)
{
    scene_t *scene_ptr = scene_of(resource);
    wgf_ecs_priv_scene_file_data_t *now, *was;
    if (scene_ptr == NULL) return WGF_CORE_PRIV_LOAD_FAILED;
    /* taken out of what core discards after this: the scene file's now */
    now = (wgf_ecs_priv_scene_file_data_t *)malloc(sizeof(wgf_ecs_priv_scene_file_data_t));
    if (now == NULL) return WGF_CORE_PRIV_LOAD_FAILED;
    memcpy(now, prepared, sizeof(wgf_ecs_priv_scene_file_data_t));
    memset(prepared, 0, sizeof(wgf_ecs_priv_scene_file_data_t));
    was = scene_ptr->data;
    scene_ptr->data = now;
    if (was != NULL) {
        /* only with scene file reload is its loader one that reloads */
        if (scene_reload != NULL) scene_reload->again(resource, was, now);
        wgf_ecs_priv_scene_file_data_free(was);
    }
    wgf_core_priv_resource_loaded(resource, NULL);
    return WGF_CORE_PRIV_LOAD_DONE;
}

static void discard(void *prepared)
{
    wgf_ecs_priv_scene_file_data_free((wgf_ecs_priv_scene_file_data_t *)prepared);
}

static void failed(wgf_handle_t resource)
{
    wgf_core_priv_resource_failed(resource);
}

/* The scene file's loader; the second, which states that it loads again, once wgf_scene_file_enable_reload is
 * called: until then a scene's file saved is the application started again. */
static const wgf_core_priv_loader_t loader = {"scene", prepare, finish, discard, failed, NULL, false, NULL};
static const wgf_core_priv_loader_t reloading_loader = {"scene", prepare, finish, discard, failed, NULL, true, NULL};

static const wgf_core_priv_loader_t *loader_of(const char *path)
{
    (void)path;
    return scene_reload != NULL ? &reloading_loader : &loader;
}

static void free_scene(wgf_handle_t scene_file, void *record)
{
    scene_t *scene_ptr = (scene_t *)record;
    int i;
    if (scene_reload != NULL) scene_reload->forget(scene_file); /* what it made is no longer its */
    for (i = 0; scene_ptr->prefabs != NULL && scene_ptr->data != NULL && i < scene_ptr->data->count; i++) {
        if (scene_ptr->prefabs[i] != 0) wgf_core_priv_handle_pool_free(&prefab_pool, scene_ptr->prefabs[i]);
    }
    free(scene_ptr->prefabs);
    scene_ptr->prefabs = NULL;
    wgf_ecs_priv_scene_file_data_free(scene_ptr->data);
    scene_ptr->data = NULL;
}

static wgf_core_priv_resource_kind_t resource_kind = {.create = "wgf_scene_file_create", .free = free_scene};

static void stop_scene_files(void);

wgf_scene_file_t wgf_ecs_priv_scene_file_create(const char *path)
{
    if (!wgf_ecs_priv_start()) return 0; /* the ecs's stop frees scene files too */
    wgf_ecs_priv_set_scene_file_stop(stop_scene_files);
    if (!pool_ready) {
        pool_ready = wgf_core_priv_handle_pool_init(&scene_pool, WGF_CORE_PRIV_HANDLE_KIND_SCENE_FILE,
                                                    (void **)&scene_files,
                                                    sizeof(scene_t), 8, 4096);
        if (!pool_ready) return 0;
        wgf_core_priv_resource_register(&scene_pool, &resource_kind);
    }
    resource_kind.loader = loader_of;
    return wgf_asset_priv_resource_create(WGF_CORE_PRIV_HANDLE_KIND_SCENE_FILE, path);
}

static const wgf_ecs_priv_scene_file_data_t *ready(wgf_scene_file_t scene_file)
{
    const scene_t *scene_ptr = scene_of(scene_file);
    return scene_ptr != NULL && scene_ptr->resource.status == WGF_RESOURCE_STATUS_READY ? scene_ptr->data : NULL;
}

/* ---- blocks under a glTF file still loading ---------------------------------------- */

/* A file's root whose file was loading as its scene file made it: the blocks inside block `thing`
 * are made under it once its tree is (the file part's hook, wgf_gfx_priv_model_built), the
 * scene file retained until then. */
typedef struct deferred_t {
    wgf_scene_file_t scene_file;
    int thing, depth;
    wgf_actor_t root;
} deferred_t;

static deferred_t *deferred;
static int deferred_count, deferred_capacity;

static void resolve_tree(wgf_actor_t actor);

static bool waits(wgf_actor_t actor)
{
    int i;
    for (i = 0; i < deferred_count; i++) {
        if (deferred[i].root == actor) return true;
    }
    return false;
}

/* Let go of the waits whose roots went before their files loaded. */
static void forget_gone(void)
{
    int i = 0;
    while (i < deferred_count) {
        if (wgf_handle_is_alive(deferred[i].root)) {
            i++;
            continue;
        }
        wgf_core_priv_resource_release(deferred[i].scene_file);
        deferred[i] = deferred[--deferred_count];
    }
}

/* The ecs's hook: `root`'s file loaded (its tree made) or FAILED; what waited for it made, or
 * dropped with a warning. A block made now may wait for another file, growing the list. */
static void file_built(wgf_actor_t root)
{
    int i = 0;
    while (i < deferred_count) {
        deferred_t wait;
        const wgf_ecs_priv_scene_file_data_t *data;
        const wgf_scene_file_t before = making;
        const wgf_gfx_priv_actor_t *root_ptr;
        if (deferred[i].root != root) {
            i++;
            continue;
        }
        wait = deferred[i];
        deferred[i] = deferred[--deferred_count];
        data = ready(wait.scene_file);
        root_ptr = wgf_gfx_priv_actor_of(root);
        if (data != NULL && root_ptr != NULL &&
            wgf_resource_get_status(root_ptr->as.model.mesh) == WGF_RESOURCE_STATUS_READY) {
            making = wait.scene_file;
            make_children(data, wait.thing, root, wait.depth);
            making = before;
            if (!waits(root)) resolve_tree(root);
        } else if (data != NULL) {
            wgf_log_warn("wgf_scene_file: %s: what the scene file places under it isn't created: its file failed",
                         data->things[wait.thing].path[0] != '\0' ? data->things[wait.thing].path : "a model");
        }
        wgf_core_priv_resource_release(wait.scene_file);
        i = 0; /* creating may have changed the list */
    }
    forget_gone();
}

static bool defer(int thing, wgf_actor_t root, int depth)
{
    if (making == 0) return false;
    forget_gone();
    if (deferred_count == deferred_capacity) {
        const int capacity = deferred_capacity > 0 ? deferred_capacity * 2 : 8;
        deferred_t *grown = (deferred_t *)realloc(deferred, sizeof(deferred_t) * (size_t)capacity);
        if (grown == NULL) return false; /* made now, beside the file's nodes */
        deferred = grown;
        deferred_capacity = capacity;
    }
    wgf_core_priv_resource_retain(making);
    deferred[deferred_count].scene_file = making;
    deferred[deferred_count].thing = thing;
    deferred[deferred_count].depth = depth;
    deferred[deferred_count].root = root;
    deferred_count++;
    wgf_gfx_priv_add_model_built_hook(file_built); /* room for it: the ecs's and physics' are all */
    return true;
}

/* The references in the behaviors of `actor` and everything under it found, as it and all
 * made with it are there: the actors a scene file just made, so another tree isn't walked. A file's
 * root that waits for its file is left until its tree is made, so it can refer into it. */
static void resolve_tree(wgf_actor_t actor)
{
    int i;
    if (waits(actor)) return;
    wgf_ecs_priv_behaviors_resolve(actor);
    for (i = 0; i < wgf_actor_get_child_count(actor); i++) resolve_tree(wgf_actor_get_child(actor, i));
}

/* ---- loading again in place ------------------------------------------------------ */

/* `actor`, created from block `thing` of the scene file being created, retained by scene file reload to change in
 * place when the file loads again (the hook make and overlay call); nothing where reload isn't
 * enabled. */
static void remember(int thing, wgf_actor_t actor, bool node)
{
    if (scene_reload != NULL && making != 0 && actor != 0) scene_reload->remember(making, thing, actor, node);
}

/* The parent a spawn of the scene file being created places its top actors under, retained alike. */
static void remember_parent(wgf_actor_t parent)
{
    if (scene_reload != NULL && making != 0) scene_reload->remember_parent(making, parent);
}

/* ---- what the scene file's reload reaches (wgf_ecs_scene_file_priv.h) ---------------------------- */

int wgf_ecs_priv_scene_file_role(int kind)
{
    return kind >= 0 && kind < KIND_COUNT ? kinds[kind].role : -1;
}

int wgf_ecs_priv_scene_file_what(int kind)
{
    return kind >= 0 && kind < KIND_COUNT ? kinds[kind].what : -1;
}

int wgf_ecs_priv_scene_file_find_path(const wgf_ecs_priv_scene_file_data_t *data, const char *path, bool prefab)
{
    return find_path(data, path, prefab);
}

int wgf_ecs_priv_scene_file_kind_of(const wgf_ecs_priv_scene_file_data_t *data, int thing)
{
    return kind_of(data, thing);
}

void wgf_ecs_priv_scene_file_apply(wgf_actor_t actor, int kind, const setting_t *setting, int behavior)
{
    after_t after = {0}; /* a voice's play isn't played again */
    apply_setting(actor, kind, setting, &scratch, &after, behavior);
    apply_surface(actor, &after);
}

void wgf_ecs_priv_scene_file_apply_sound(wgf_actor_t actor, const line_t *line)
{
    apply_sound(actor, line, &scratch);
}

int wgf_ecs_priv_scene_file_made_as(const wgf_ecs_priv_scene_file_data_t *data, int thing)
{
    const int kind = kind_of(data, thing);
    if (is_missing(data, thing)) return -1;
    if (kind < 0 || what_of(kind) != KIND + WGF_ACTOR_KIND_LIGHT) return kind * 4;
    return kind * 4 + 1 + light_type(data, thing, 0);
}

/* The scene's own block on `scene`: its name and its lines. */
static void apply_scene(const wgf_ecs_priv_scene_file_data_t *data, int thing, wgf_actor_t scene)
{
    after_t after = {0};
    int behavior = 0;
    if (data->things[thing].name[0] != '\0') wgf_actor_set_name(scene, data->things[thing].name);
    remember(thing, scene, true); /* as a file's node is: changed in place, never removed */
    apply_thing(data, &data->things[thing], scene, &after, &behavior, 0);
    if (after.play) wgf_voice_play(wgf_actor_get_voice(scene));
}

/* A layer's block made, a root, and added to `scene`; 0, the layer destroyed, where it can't be. */
static wgf_actor_t make_layer(const wgf_ecs_priv_scene_file_data_t *data, int thing, wgf_actor_t scene)
{
    const wgf_actor_t layer = scene_side != NULL ? make(data, thing, 0, 0) : 0;
    if (layer == 0) return 0;
    if (scene_side->add_layer(scene, layer)) return layer;
    wgf_log_warn("wgf_scene_file: %s isn't added: its scene isn't one, or has its 8 layers", data->things[thing].path);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
    return 0;
}

wgf_actor_t wgf_ecs_priv_scene_file_make(const wgf_ecs_priv_scene_file_data_t *data, int thing, wgf_actor_t parent,
                                         int depth)
{
    const int kind = kind_of(data, thing);
    if (kind >= 0 && kinds[kind].role == ROLE_SCENE) {
        if (scene_side == NULL || parent == 0) return 0;
        apply_scene(data, thing, parent);
        return parent;
    }
    if (kind >= 0 && is_layer(kind)) return make_layer(data, thing, parent);
    if (data->things[thing].parent >= 0 && parent != 0) return make_under(data, thing, parent, depth);
    return make(data, thing, parent, depth);
}

wgf_actor_t wgf_ecs_priv_scene_file_owner(wgf_actor_t actor)
{
    const wgf_actor_kind_t kind = wgf_actor_get_kind(actor);
    if ((kind == WGF_ACTOR_KIND_LAYER2D || kind == WGF_ACTOR_KIND_LAYER3D) && scene_side != NULL) {
        return scene_side->owner_of(actor);
    }
    return wgf_actor_get_parent(actor);
}

void wgf_ecs_priv_scene_file_settle(const wgf_ecs_priv_scene_file_data_t *data, int thing, wgf_actor_t actor)
{
    settle(data, thing, actor);
}

void wgf_ecs_priv_scene_file_order(wgf_actor_t scene, const wgf_actor_t *layers, int count)
{
    if (scene_side != NULL && count > 1) scene_side->order(scene, layers, count);
}

void wgf_ecs_priv_scene_file_set_scene(const wgf_ecs_priv_scene_file_scene_t *side)
{
    scene_side = side;
}

bool wgf_ecs_priv_scene_file_build(wgf_scene_file_t scene_file, wgf_actor_t scene)
{
    const wgf_ecs_priv_scene_file_data_t *data = ready(scene_file);
    wgf_actor_t *made_actors;
    int i, top = 0;
    if (data == NULL || scene_side == NULL) return false;
    if (!WGF_ECS_PRIV_SCENE_FILE_WHOLE(data)) {
        wgf_log_error("wgf_scene_create_from_file: %s doesn't describe a scene: it doesn't have a layer (a top actor "
                      "with a layer2d or layer3d line) or a scene line",
                      wgf_resource_get_path(scene_file));
        return false;
    }
    made_actors = (wgf_actor_t *)malloc(sizeof(wgf_actor_t) * (size_t)(data->count > 0 ? data->count : 1));
    if (made_actors == NULL) {
        wgf_log_error("wgf_scene_file: out of memory making a scene");
        return false;
    }
    making = scene_file;
    remember_parent(scene);
    for (i = 0; i < data->count; i++) {
        data = ready(scene_file); /* creating actors doesn't free the scene file, but look again */
        if (data->things[i].prefab || data->things[i].parent >= 0) continue;
        if (i == data->scene) {
            apply_scene(data, i, scene);
        } else {
            const wgf_actor_t layer = make_layer(data, i, scene);
            if (layer != 0) made_actors[top++] = layer;
        }
    }
    making = 0;
    for (i = 0; i < top; i++) resolve_tree(made_actors[i]); /* all made, so each can refer to any */
    free(made_actors);
    return true;
}

void wgf_ecs_priv_scene_file_resolve(wgf_actor_t actor)
{
    resolve_tree(actor);
}

wgf_scene_file_t wgf_ecs_priv_scene_file_set_making(wgf_scene_file_t scene_file)
{
    const wgf_scene_file_t before = making;
    making = scene_file;
    return before;
}

void wgf_ecs_priv_scene_file_set_reload(const wgf_ecs_priv_scene_file_reload_t *reload)
{
    scene_reload = reload;
    wgf_ecs_priv_set_scene_file_stop(stop_scene_files);
}

/* `scene`'s file loaded again: its prefabs' handles following them by their names (one gone
 * from the file let go of), and what waits for a glTF file its block by its path, or
 * dropped. */
void wgf_ecs_priv_scene_file_follow(wgf_scene_file_t scene_file, const wgf_ecs_priv_scene_file_data_t *was,
                               const wgf_ecs_priv_scene_file_data_t *now)
{
    scene_t *scene_ptr = scene_of(scene_file);
    wgf_prefab_t *prefabs;
    int i, j;
    prefabs = (wgf_prefab_t *)calloc((size_t)(now->count > 0 ? now->count : 1), sizeof(wgf_prefab_t));
    for (i = 0; scene_ptr->prefabs != NULL && i < was->count; i++) {
        uint16_t index;
        const wgf_prefab_t prefab = scene_ptr->prefabs[i];
        if (prefab == 0 || !wgf_core_priv_handle_pool_resolve(&prefab_pool, prefab, &index)) continue;
        j = find_path(now, was->things[i].path, true);
        if (j >= 0 && prefabs != NULL) {
            prefab_records[index].thing = j;
            prefabs[j] = prefab;
        } else {
            wgf_core_priv_handle_pool_free(&prefab_pool, prefab);
        }
    }
    free(scene_ptr->prefabs);
    scene_ptr->prefabs = prefabs;
    for (i = 0; i < deferred_count;) {
        if (deferred[i].scene_file != scene_file) {
            i++;
            continue;
        }
        j = find_path(now, was->things[deferred[i].thing].path, was->things[deferred[i].thing].prefab);
        if (j >= 0) {
            deferred[i++].thing = j;
            continue;
        }
        wgf_core_priv_resource_release(deferred[i].scene_file);
        deferred[i] = deferred[--deferred_count];
    }
}

bool wgf_scene_file_is_reload_enabled(void)
{
    return scene_reload != NULL;
}


int wgf_scene_file_spawn(wgf_scene_file_t scene_file, wgf_actor_t parent)
{
    const wgf_ecs_priv_scene_file_data_t *data = ready(scene_file);
    wgf_actor_t *made_actors;
    int i, top = 0;
    if (data == NULL || (parent != 0 && wgf_actor_get_kind(parent) == WGF_ACTOR_KIND_NONE)) return 0;
    if (WGF_ECS_PRIV_SCENE_FILE_WHOLE(data)) {
        wgf_log_error("wgf_scene_file_spawn: %s describes a scene (it has a layer or a scene line), which "
                      "wgf_scene_create_from_file makes: its layers aren't placed under a parent",
                      wgf_resource_get_path(scene_file));
        return 0;
    }
    made_actors = (wgf_actor_t *)malloc(sizeof(wgf_actor_t) * (size_t)(data->count > 0 ? data->count : 1));
    if (made_actors == NULL) {
        wgf_log_error("wgf_scene_file: out of memory spawning");
        return 0;
    }
    making = scene_file;
    remember_parent(parent);
    for (i = 0; i < data->count; i++) {
        data = ready(scene_file); /* creating actors doesn't free the scene file, but look again */
        if (!data->things[i].prefab && data->things[i].parent < 0) {
            const wgf_actor_t actor = make(data, i, parent, 0);
            if (actor != 0) made_actors[top++] = actor;
        }
    }
    making = 0;
    for (i = 0; i < top; i++) resolve_tree(made_actors[i]); /* all made, so each can refer to any */
    free(made_actors);
    return top;
}

wgf_prefab_t wgf_scene_file_find_prefab(wgf_scene_file_t scene_file, const char *name)
{
    const wgf_ecs_priv_scene_file_data_t *data = ready(scene_file);
    scene_t *scene_ptr = scene_of(scene_file);
    const int thing = data != NULL && name != NULL ? find_prefab(data, name) : -1;
    uint16_t index;
    if (thing < 0) return 0;
    if (scene_ptr->prefabs == NULL) {
        scene_ptr->prefabs = (wgf_prefab_t *)calloc((size_t)data->count, sizeof(wgf_prefab_t));
        if (scene_ptr->prefabs == NULL) return 0;
    }
    if (scene_ptr->prefabs[thing] != 0) return scene_ptr->prefabs[thing];
    if (!prefabs_ready) {
        prefabs_ready = wgf_core_priv_handle_pool_init(&prefab_pool, WGF_CORE_PRIV_HANDLE_KIND_PREFAB,
                                                       (void **)&prefab_records, sizeof(prefab_t), 16, 65535);
        if (!prefabs_ready) return 0;
    }
    scene_ptr->prefabs[thing] = wgf_core_priv_handle_pool_alloc(&prefab_pool);
    if (scene_ptr->prefabs[thing] == 0 ||
        !wgf_core_priv_handle_pool_resolve(&prefab_pool, scene_ptr->prefabs[thing], &index)) {
        wgf_log_error("wgf_scene_file_find_prefab: no room for another prefab");
        return 0;
    }
    prefab_records[index].scene_file = scene_file;
    prefab_records[index].thing = thing;
    return scene_ptr->prefabs[thing];
}

wgf_actor_t wgf_prefab_spawn(wgf_prefab_t prefab, wgf_actor_t parent)
{
    const wgf_ecs_priv_scene_file_data_t *data;
    const prefab_t *prefab_ptr;
    wgf_actor_t actor;
    uint16_t index;
    if (!prefabs_ready || !wgf_core_priv_handle_pool_resolve(&prefab_pool, prefab, &index)) return 0;
    prefab_ptr = &prefab_records[index];
    data = ready(prefab_ptr->scene_file);
    if (data == NULL || prefab_ptr->thing < 0 || prefab_ptr->thing >= data->count ||
        (parent != 0 && wgf_actor_get_kind(parent) == WGF_ACTOR_KIND_NONE)) {
        return 0;
    }
    making = prefab_ptr->scene_file;
    actor = make(data, prefab_ptr->thing, parent, 0);
    making = 0;
    resolve_tree(actor);
    return actor;
}

wgf_actor_t wgf_prefab_spawn_at(wgf_prefab_t prefab, wgf_actor_t parent, float x, float y, float z, float angle)
{
    wgf_actor_t actor;
    placement.set = true;
    placement.x = x;
    placement.y = y;
    placement.z = z;
    placement.angle = angle;
    actor = wgf_prefab_spawn(prefab, parent);
    placement.set = false;
    return actor;
}

int wgf_scene_file_get_actor_count(wgf_scene_file_t scene_file)
{
    const wgf_ecs_priv_scene_file_data_t *data = ready(scene_file);
    return data != NULL ? data->actors : 0;
}

int wgf_scene_file_get_prefab_count(wgf_scene_file_t scene_file)
{
    const wgf_ecs_priv_scene_file_data_t *data = ready(scene_file);
    return data != NULL ? data->prefabs : 0;
}

const char *wgf_scene_file_get_prefab_name(wgf_scene_file_t scene_file, int index)
{
    const wgf_ecs_priv_scene_file_data_t *data = ready(scene_file);
    int i, n = 0;
    if (data == NULL || index < 0) return "";
    for (i = 0; i < data->count; i++) {
        const thing_t *thing = &data->things[i];
        if (thing->prefab && !thing->outside && thing->parent < 0 && n++ == index) return thing->name;
    }
    return "";
}

bool wgf_scene_file_has_prefab(wgf_scene_file_t scene_file, const char *name)
{
    const wgf_ecs_priv_scene_file_data_t *data = ready(scene_file);
    return data != NULL && name != NULL && find_prefab(data, name) >= 0;
}

/* Every scene file freed, with the ecs's stop (wgf_ecs_priv_set_scene_file_stop). */
static void stop_scene_files(void)
{
    int i;
    for (i = 0; i < deferred_count; i++) wgf_core_priv_resource_release(deferred[i].scene_file);
    free(deferred);
    deferred = NULL;
    deferred_count = deferred_capacity = 0;
    if (scene_reload != NULL) scene_reload->shutdown();
    if (!pool_ready) return;
    wgf_core_priv_resource_unregister(&scene_pool);
    wgf_core_priv_handle_pool_destroy(&scene_pool);
    pool_ready = false;
    if (prefabs_ready) wgf_core_priv_handle_pool_destroy(&prefab_pool);
    prefabs_ready = false;
}

/* ---- the application's creates: each its private function's result, its reference the
 * resource owner's where one is set (wgf_resource.h; WGF_API_CREATE) ---- */

wgf_scene_file_t wgf_scene_file_create(const char *path)
{
    return wgf_core_priv_resource_own(wgf_ecs_priv_scene_file_create(path));
}

/* ---- what a scene file names ------------------------------------------------------- */

/* The files a scene file's lines name, for the asset part to make local with it (core's lister):
 * a sprite's and an emitter's texture, a text's font, a model's glTF file (with what that names,
 * by its own lister), a scene file that a `from` line names (likewise), a voice's sound unless it
 * is streamed, and a 3D layer's environment and background. Each by its path from the root, as the
 * line writes it, and none required: the scene file loads without it, and what is missing draws or
 * sounds as a missing file does. */
static void list_scene_files(const unsigned char *bytes, int size, wgf_core_priv_load_add_fn add, void *context)
{
    static const char *const named[] = {"texture", "font", "path", "sound", "environment", "background"};
    wgf_ecs_priv_scene_file_data_t *data = wgf_ecs_priv_scene_file_parse((const char *)bytes, (size_t)size, NULL);
    int i, j, k, n;
    if (data == NULL) return;
    for (i = 0; i < data->file_count; i++) add(data->files[i], NULL, false, context);
    for (i = 0; i < data->count; i++) {
        for (j = 0; j < data->things[i].count; j++) {
            const line_t *line = &data->things[i].lines[j];
            bool streamed = false;
            if (kinds[line->kind].role == ROLE_BEHAVIOR) continue; /* its parameters are the game's */
            for (k = 0; k < line->count; k++) {
                const setting_t *s = &line->settings[k];
                streamed = streamed || (strcmp(s->key, "streamed") == 0 && strcmp(s->value, "true") == 0);
            }
            for (k = 0; k < line->count; k++) {
                const setting_t *s = &line->settings[k];
                for (n = 0; n < (int)(sizeof(named) / sizeof(named[0])); n++) {
                    if (strcmp(s->key, named[n]) != 0 || s->value[0] == '\0') continue;
                    if (strcmp(s->key, "sound") == 0 && streamed) continue; /* fetched as it plays */
                    add(s->value, NULL, false, context);
                }
            }
        }
    }
    wgf_ecs_priv_scene_file_data_free(data);
}

WGF_CORE_PRIV_ON_LINK(register_scene_file_lister)
{
    wgf_core_priv_load_set_lister_rooted(".scene", list_scene_files);
}
