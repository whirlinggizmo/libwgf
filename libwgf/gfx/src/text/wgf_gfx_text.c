#include "wgf_text.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "text/wgf_gfx_font_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "sprite/wgf_gfx_sprite3d_priv.h"
#include "wgf_core_handle_priv.h"
#include "wgf_font.h"
#include "wgf_resource.h"
#include "wgf_core_resource_priv.h"

/* Text actors: a string in a font, laid out and drawn by its layer each frame, as
 * libwgt's are in its canvas. */

static wgf_gfx_priv_actor_t *text_of_at(wgf_actor_t text, const char *caller)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(text, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_TEXT ? actor_ptr : NULL;
}
#define text_of(...) text_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

static bool is_font(wgf_font_t font)
{
    return font == 0 || (WGF_CORE_PRIV_HANDLE_KIND(font) == WGF_CORE_PRIV_HANDLE_KIND_FONT &&
                         wgf_resource_get_status(font) != WGF_RESOURCE_STATUS_NONE);
}

static void text_free(wgf_actor_t actor, wgf_gfx_priv_actor_t *actor_ptr);
static void text_draw(wgf_actor_t actor, const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *placed,
                      const wgf_mat4_t *view);
static bool text_place_3d(const wgf_gfx_priv_actor_t *actor_ptr, wgf_mat4_t world,
                          const wgf_gfx_priv_sprite_view_t *view, wgf_mat4_t *plane, wgf_vec3_t corners[4]);
static void text_draw_3d(const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *plane);
static const wgf_gfx_priv_actor_kind_t kind = {text_free, text_draw, text_place_3d, text_draw_3d, NULL, NULL, NULL};

/* Its size unset: 16 logical pixels on a 2D layer, 1 world unit on a 3D one (libwgt's). */
#define TEXT_LAYER3D_SIZE 1.0f
static float size_of(wgf_actor_t text, const wgf_gfx_priv_actor_t *actor_ptr)
{
    if (actor_ptr->as.text.size > 0.0f) return actor_ptr->as.text.size;
    return wgf_gfx_priv_actor_get_root_type(text) == WGF_ACTOR_KIND_LAYER3D ? TEXT_LAYER3D_SIZE
                                                                            : WGF_GFX_PRIV_FONT_DEFAULT_SIZE;
}

wgf_actor_t wgf_text_create(wgf_font_t font)
{
    wgf_actor_t text;
    wgf_gfx_priv_actor_t *actor_ptr;
    if (!is_font(font)) return 0;
    text = wgf_gfx_priv_actor_create(WGF_ACTOR_KIND_TEXT);
    actor_ptr = wgf_gfx_priv_actor_of(text);
    if (actor_ptr == NULL) return 0;
    wgf_gfx_priv_actor_set_kind(WGF_ACTOR_KIND_TEXT, &kind);
    actor_ptr->as.text.color = 0xFFFFFFFFu;
    actor_ptr->as.text.outline_color = actor_ptr->as.text.shadow_color = 0x000000FFu;
    if (font != 0) wgf_gfx_priv_font_retain(font);
    actor_ptr->as.text.font = font;
    return text;
}

/* A text actor let go of: its font reference and its string. */
static void text_free(wgf_actor_t actor, wgf_gfx_priv_actor_t *actor_ptr)
{
    (void)actor;
    if (actor_ptr->as.text.font != 0) wgf_core_priv_resource_release(actor_ptr->as.text.font);
    actor_ptr->as.text.font = 0;
    free(actor_ptr->as.text.string);
    actor_ptr->as.text.string = NULL;
}

bool wgf_text_set_font(wgf_actor_t text, wgf_font_t font)
{
    wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    if (actor_ptr == NULL || !is_font(font)) return false;
    if (font != 0) wgf_gfx_priv_font_retain(font); /* before the release, in case it is the same */
    if (actor_ptr->as.text.font != 0) wgf_core_priv_resource_release(actor_ptr->as.text.font);
    actor_ptr->as.text.font = font;
    return true;
}

wgf_font_t wgf_text_get_font(wgf_actor_t text)
{
    const wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    return actor_ptr != NULL ? actor_ptr->as.text.font : 0;
}

bool wgf_text_set_string(wgf_actor_t text, const char *string)
{
    wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    char *copy = NULL;
    if (actor_ptr == NULL) return false;
    if (string != NULL && string[0] != '\0') {
        const size_t n = strlen(string);
        copy = (char *)malloc(n + 1);
        if (copy == NULL) return false;
        memcpy(copy, string, n + 1);
    }
    free(actor_ptr->as.text.string);
    actor_ptr->as.text.string = copy;
    return true;
}

const char *wgf_text_get_string(wgf_actor_t text)
{
    const wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    return actor_ptr != NULL && actor_ptr->as.text.string != NULL ? actor_ptr->as.text.string : "";
}

bool wgf_text_set_font_size(wgf_actor_t text, float size)
{
    wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.text.size = size > 0.0f ? size : 0.0f; /* 0: unset */
    return true;
}

float wgf_text_get_font_size(wgf_actor_t text)
{
    const wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    return actor_ptr != NULL ? size_of(text, actor_ptr) : 0.0f;
}

bool wgf_text_set_color(wgf_actor_t text, wgf_color_t color)
{
    wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.text.color = color;
    return true;
}

wgf_color_t wgf_text_get_color(wgf_actor_t text)
{
    const wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    return actor_ptr != NULL ? actor_ptr->as.text.color : 0u;
}

bool wgf_text_set_wrap_width(wgf_actor_t text, float width)
{
    wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    if (actor_ptr == NULL || width < 0.0f) return false;
    actor_ptr->as.text.wrap_width = width;
    return true;
}

float wgf_text_get_wrap_width(wgf_actor_t text)
{
    const wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    return actor_ptr != NULL ? actor_ptr->as.text.wrap_width : 0.0f;
}

bool wgf_text_set_align(wgf_actor_t text, wgf_text_halign_t horizontal, wgf_text_valign_t vertical)
{
    wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    if (actor_ptr == NULL || (int)horizontal < 0 || horizontal > WGF_TEXT_HALIGN_RIGHT || (int)vertical < 0 ||
        vertical > WGF_TEXT_VALIGN_BOTTOM) {
        return false;
    }
    actor_ptr->as.text.halign = horizontal;
    actor_ptr->as.text.valign = vertical;
    return true;
}

wgf_text_halign_t wgf_text_get_halign(wgf_actor_t text)
{
    const wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    return actor_ptr != NULL ? actor_ptr->as.text.halign : WGF_TEXT_HALIGN_LEFT;
}

wgf_text_valign_t wgf_text_get_valign(wgf_actor_t text)
{
    const wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    return actor_ptr != NULL ? actor_ptr->as.text.valign : WGF_TEXT_VALIGN_TOP;
}

typedef void (*draw_block_t)(wgf_handle_t font, const char *text, float size, wgf_color_t color, float wrap_width,
                             wgf_text_halign_t halign, wgf_text_valign_t valign, const float *matrix);

/* The text's block once, moved (x, y) along its own axes. */
static void draw_at(const wgf_gfx_priv_text_t *text, float size, draw_block_t draw, const wgf_mat4_t *placed,
                    wgf_color_t color, float x, float y)
{
    wgf_mat4_t moved = *placed;
    int i;
    for (i = 0; i < 3; i++) moved.m[12 + i] += moved.m[i] * x + moved.m[4 + i] * y;
    draw(text->font, text->string, size, color, text->wrap_width, text->halign, text->valign, moved.m);
}

/* The block moved to each of the directions around (x, y), its outline's width away. */
static void draw_around(const wgf_gfx_priv_text_t *text, float size, draw_block_t draw, const wgf_mat4_t *placed,
                        wgf_color_t color, float x, float y)
{
    /* the directions of a circle's 16 points, every second of them for a narrow outline */
    static const float circle[16][2] = {
        {1.0f, 0.0f},         {0.9239f, 0.3827f},   {0.7071f, 0.7071f},   {0.3827f, 0.9239f},
        {0.0f, 1.0f},         {-0.3827f, 0.9239f},  {-0.7071f, 0.7071f},  {-0.9239f, 0.3827f},
        {-1.0f, 0.0f},        {-0.9239f, -0.3827f}, {-0.7071f, -0.7071f}, {-0.3827f, -0.9239f},
        {0.0f, -1.0f},        {0.3827f, -0.9239f},  {0.7071f, -0.7071f},  {0.9239f, -0.3827f}};
    const float width = text->outline_width;
    const int step = width > size * 0.08f ? 1 : 2;
    int i;
    for (i = 0; i < 16; i += step) {
        draw_at(text, size, draw, placed, color, x + circle[i][0] * width, y + circle[i][1] * width);
    }
}

/* The text as it is drawn, 2D or 3D: its shadow, its outline over it, and its letters over both. */
static void draw_layers(const wgf_gfx_priv_text_t *text, float size, draw_block_t draw, const wgf_mat4_t *placed)
{
    const bool outlined = text->outline_width > 0.0f;
    if (text->shadow_x != 0.0f || text->shadow_y != 0.0f) {
        if (outlined) draw_around(text, size, draw, placed, text->shadow_color, text->shadow_x, text->shadow_y);
        else draw_at(text, size, draw, placed, text->shadow_color, text->shadow_x, text->shadow_y);
    }
    if (outlined) draw_around(text, size, draw, placed, text->outline_color, 0.0f, 0.0f);
    draw(text->font, text->string, size, text->color, text->wrap_width, text->halign, text->valign, placed->m);
}

static void text_draw(wgf_actor_t actor, const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *placed,
                      const wgf_mat4_t *view)
{
    const wgf_gfx_priv_text_t *text = &actor_ptr->as.text;
    (void)view;
    if (text->string == NULL) return;
    wgf_gfx_priv_font_set_spacing(true, text->letter_spacing, text->line_spacing);
    draw_layers(text, size_of(actor, actor_ptr), wgf_gfx_priv_font_draw_block, placed);
    wgf_gfx_priv_font_set_spacing(false, 0.0f, 0.0f);
    wgf_gfx_priv_render_set_2d(); /* fontstash left its own state */
}

bool wgf_text_set_spacing(wgf_actor_t text, float letter, float line)
{
    wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    if (actor_ptr == NULL || !isfinite(letter) || !isfinite(line)) return false;
    actor_ptr->as.text.letter_spacing = letter;
    actor_ptr->as.text.line_spacing = line;
    return true;
}

wgf_vec2_t wgf_text_get_spacing(wgf_actor_t text)
{
    const wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    if (actor_ptr == NULL) return wgf_vec2_make(0.0f, 0.0f);
    return wgf_vec2_make(actor_ptr->as.text.letter_spacing, actor_ptr->as.text.line_spacing);
}

bool wgf_text_set_outline_width(wgf_actor_t text, float width)
{
    wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    if (actor_ptr == NULL || !isfinite(width) || width < 0.0f) return false;
    actor_ptr->as.text.outline_width = width;
    return true;
}

float wgf_text_get_outline_width(wgf_actor_t text)
{
    const wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    return actor_ptr != NULL ? actor_ptr->as.text.outline_width : 0.0f;
}

bool wgf_text_set_outline_color(wgf_actor_t text, wgf_color_t color)
{
    wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.text.outline_color = color;
    return true;
}

wgf_color_t wgf_text_get_outline_color(wgf_actor_t text)
{
    const wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    return actor_ptr != NULL ? actor_ptr->as.text.outline_color : 0u;
}

bool wgf_text_set_shadow_offset(wgf_actor_t text, float x, float y)
{
    wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    if (actor_ptr == NULL || !isfinite(x) || !isfinite(y)) return false;
    actor_ptr->as.text.shadow_x = x;
    actor_ptr->as.text.shadow_y = y;
    return true;
}

wgf_vec2_t wgf_text_get_shadow_offset(wgf_actor_t text)
{
    const wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    if (actor_ptr == NULL) return wgf_vec2_make(0.0f, 0.0f);
    return wgf_vec2_make(actor_ptr->as.text.shadow_x, actor_ptr->as.text.shadow_y);
}

bool wgf_text_set_shadow_color(wgf_actor_t text, wgf_color_t color)
{
    wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.text.shadow_color = color;
    return true;
}

wgf_color_t wgf_text_get_shadow_color(wgf_actor_t text)
{
    const wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    return actor_ptr != NULL ? actor_ptr->as.text.shadow_color : 0u;
}

bool wgf_text_set_facing(wgf_actor_t text, wgf_sprite_facing_t facing)
{
    wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    if (actor_ptr == NULL || (int)facing < WGF_SPRITE_FACING_CAMERA || facing > WGF_SPRITE_FACING_FREE) return false;
    actor_ptr->as.text.facing = (int)facing;
    return true;
}

wgf_sprite_facing_t wgf_text_get_facing(wgf_actor_t text)
{
    const wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    return actor_ptr != NULL ? (wgf_sprite_facing_t)actor_ptr->as.text.facing : WGF_SPRITE_FACING_CAMERA;
}

bool wgf_text_set_depth_offset(wgf_actor_t text, float offset)
{
    wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    if (actor_ptr == NULL || !isfinite(offset)) return false;
    actor_ptr->as.text.depth_offset = offset;
    return true;
}

float wgf_text_get_depth_offset(wgf_actor_t text)
{
    const wgf_gfx_priv_actor_t *actor_ptr = text_of(text);
    return actor_ptr != NULL ? actor_ptr->as.text.depth_offset : 0.0f;
}

/* On a 3D layer, libwgt's (wgrender-c's text3d): the block's plane (x right, y down, world
 * units, about its position by its alignment) along its facing's axes, scaled by its actor,
 * and its corners (top-left, top-right, bottom-right, bottom-left). Drawn by the layer3d,
 * which reaches these through the kind, so a 3D application that doesn't create text doesn't link a font. */
static bool text_place_3d(const wgf_gfx_priv_actor_t *actor_ptr, wgf_mat4_t world,
                          const wgf_gfx_priv_sprite_view_t *view, wgf_mat4_t *plane, wgf_vec3_t corners[4])
{
    const wgf_gfx_priv_text_t *text = &actor_ptr->as.text;
    const wgf_vec3_t scale = wgf_mat4_get_scale(world), position = wgf_mat4_get_translation(world);
    const float size = text->size > 0.0f ? text->size : TEXT_LAYER3D_SIZE;
    wgf_vec3_t right, up;
    float left, top, width, height;
    bool laid_out;
    if (text->string == NULL) return false;
    wgf_gfx_priv_font_set_spacing(true, text->letter_spacing, text->line_spacing);
    laid_out = wgf_gfx_priv_font_block_bounds_3d(text->font, text->string, size, text->wrap_width, text->halign,
                                                 text->valign, &left, &top, &width, &height);
    wgf_gfx_priv_font_set_spacing(false, 0.0f, 0.0f);
    if (!laid_out) return false;
    { /* and its outline and shadow */
        const float around = text->outline_width, x = text->shadow_x, y = text->shadow_y;
        left -= around + (x < 0.0f ? -x : 0.0f);
        top -= around + (y < 0.0f ? -y : 0.0f);
        width += 2.0f * around + fabsf(x);
        height += 2.0f * around + fabsf(y);
    }
    wgf_gfx_priv_facing_axes(text->facing, world, view, &right, &up);
    right = wgf_vec3_scale(right, scale.x);
    up = wgf_vec3_scale(up, -scale.y); /* the block's y runs down */
    *plane = wgf_mat4_identity();
    plane->m[0] = right.x, plane->m[1] = right.y, plane->m[2] = right.z;
    plane->m[4] = up.x, plane->m[5] = up.y, plane->m[6] = up.z;
    plane->m[12] = position.x, plane->m[13] = position.y, plane->m[14] = position.z;
    corners[0] = wgf_mat4_transform_point(*plane, wgf_vec3_make(left, top, 0.0f));
    corners[1] = wgf_mat4_transform_point(*plane, wgf_vec3_make(left + width, top, 0.0f));
    corners[2] = wgf_mat4_transform_point(*plane, wgf_vec3_make(left + width, top + height, 0.0f));
    corners[3] = wgf_mat4_transform_point(*plane, wgf_vec3_make(left, top + height, 0.0f));
    return true;
}

static void text_draw_3d(const wgf_gfx_priv_actor_t *actor_ptr, const wgf_mat4_t *plane)
{
    const wgf_gfx_priv_text_t *text = &actor_ptr->as.text;
    wgf_gfx_priv_font_set_spacing(true, text->letter_spacing, text->line_spacing);
    draw_layers(text, text->size > 0.0f ? text->size : TEXT_LAYER3D_SIZE, wgf_gfx_priv_font_draw_block_3d, plane);
    wgf_gfx_priv_font_set_spacing(false, 0.0f, 0.0f);
}
