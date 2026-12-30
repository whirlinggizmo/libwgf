#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_actor.h"
#include "wgf_behavior.h"
#include "wgf_bounds.h"
#include "wgf_camera2d.h"
#include "wgf_camera3d.h"
#include "wgf_arcade3d.h"
#include "wgf_collider.h"
#include "wgf_component.h"
#include "wgf_core_handle_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_world.h"
#include "wgf_ecs_priv.h"
#include "wgf_lifetime.h"
#include "actor/wgf_gfx_actor_priv.h"
#include "wgf_motion.h"
#include "wgf_shape2d.h"
#include "wgf_sprite.h"
#include "wgf_text.h"
#include "wgf_voice.h"
#include "wgf_core_format_priv.h"

/* The simulated actors written as a scene file (wgf_world_dump): each top one, oldest first, and
 * everything under it, every setting each has, in the format wgf_scene_file.h reads, numbers to
 * 9 significant digits so a float reads back as itself. */

#define PATH_BYTES 256

typedef struct out_t {
    char *text;
    size_t length, capacity;
    bool failed;
} out_t;

static char *dumped; /* the last dump, the caller's to read until the next */

static void put(out_t *out, const char *format, ...)
{
    va_list args;
    int n;
    if (out->failed) return;
    for (;;) {
        va_start(args, format);
        n = wgf_core_priv_vformat(out->text + out->length, out->capacity - out->length, format, args);
        va_end(args);
        if (n < 0) {
            out->failed = true;
            return;
        }
        if ((size_t)n < out->capacity - out->length) {
            out->length += (size_t)n;
            return;
        }
        {
            const size_t capacity = out->capacity * 2 + (size_t)n + 1;
            char *grown = (char *)realloc(out->text, capacity);
            if (grown == NULL) {
                out->failed = true;
                return;
            }
            out->text = grown;
            out->capacity = capacity;
        }
    }
}

void wgf_ecs_priv_quote(const char *text, char *out, size_t out_size)
{
    size_t n = 0;
    if (out_size < 3) {
        if (out_size > 0) out[0] = '\0';
        return;
    }
    out[n++] = '"';
    for (; *text != '\0' && n + 3 < out_size; text++) {
        if (*text == '"' || *text == '\\') out[n++] = '\\';
        out[n++] = *text;
    }
    out[n++] = '"';
    out[n] = '\0';
}

/* A resource's path as it was created from ("" for none), which a scene file names it by. */
static const char *path_of(wgf_handle_t resource)
{
    const wgf_core_priv_resource_t *record = resource != 0 ? wgf_core_priv_resource_get(resource) : NULL;
    return record != NULL ? record->path : "";
}

static void put_text(out_t *out, const char *key, const char *text)
{
    char quoted[2 * WGF_ECS_PRIV_VALUE_MAX * 16 + 4];
    wgf_ecs_priv_quote(text, quoted, sizeof(quoted));
    put(out, " %s=%s", key, quoted);
}

static void put_color(out_t *out, const char *key, wgf_color_t color)
{
    put(out, " %s=#%08X", key, (unsigned)color);
}

/* A kind line's end: visible=false where the actor's own output is off, pickable=false where
 * a pick passes through it (wgf_actor.h). */
static void end_kind(out_t *out, wgf_actor_t actor)
{
    if (!wgf_actor_is_pickable(actor)) put(out, " pickable=false");
    put(out, wgf_actor_is_visible(actor) ? "\n" : " visible=false\n");
}

static void dump_shape(out_t *out, wgf_actor_t actor)
{
    const wgf_vec2_t pivot = wgf_shape2d_get_pivot(actor);
    put(out, "    shape2d");
    switch (wgf_shape2d_get_shape(actor)) {
        case WGF_SHAPE2D_KIND_RECTANGLE: {
            const wgf_vec2_t size = wgf_shape2d_get_size(actor);
            put(out, " rectangle=%.9g,%.9g", size.x, size.y);
            break;
        }
        case WGF_SHAPE2D_KIND_CIRCLE: put(out, " circle=%.9g", wgf_shape2d_get_radius(actor)); break;
        case WGF_SHAPE2D_KIND_LINE: {
            const wgf_vec2_t a = wgf_shape2d_get_line_start(actor), b = wgf_shape2d_get_line_end(actor);
            put(out, " line=%.9g,%.9g,%.9g,%.9g", a.x, a.y, b.x, b.y);
            break;
        }
        case WGF_SHAPE2D_KIND_POLYGON: {
            float points[2048];
            const int n = wgf_shape2d_get_points(actor, points, 2048);
            int i;
            put(out, " polygon=");
            for (i = 0; i < n; i++) put(out, i > 0 ? ",%.9g" : "%.9g", points[i]);
            break;
        }
        default: break;
    }
    put(out, " outline=%.9g", wgf_shape2d_get_outline(actor));
    if (wgf_shape2d_get_corner_radius(actor) > 0.0f) put(out, " corner=%.9g", wgf_shape2d_get_corner_radius(actor));
    put_color(out, "color", wgf_shape2d_get_color(actor));
    put(out, " pivot=%.9g,%.9g", pivot.x, pivot.y);
    end_kind(out, actor);
}

/* The scene file format's words for an alpha mode and a facing (wgf_ecs_scene_file.c's), in their enums' order. */
static const char *const alpha_modes[] = {"opaque", "mask", "blend", "add"};
static const char *const facings[] = {"camera", "camera-y", "up", "free"};

static void dump_sprite(out_t *out, wgf_actor_t actor)
{
    const wgf_vec4_t source = wgf_sprite_get_source_rect(actor);
    const wgf_vec2_t pivot = wgf_sprite_get_pivot(actor);
    put(out, "    sprite");
    if (wgf_sprite_get_texture(actor) != 0) put_text(out, "texture", path_of(wgf_sprite_get_texture(actor)));
    put(out, " source_rect=%.9g,%.9g,%.9g,%.9g", source.x, source.y, source.z, source.w);
    {
        const wgf_vec2_t size = wgf_sprite_get_size(actor);
        put(out, " size=%.9g,%.9g", size.x, size.y);
    }
    put(out, " pivot=%.9g,%.9g", pivot.x, pivot.y);
    put_color(out, "tint", wgf_sprite_get_tint(actor));
    if (wgf_sprite_get_alpha_mode(actor) != WGF_ALPHA_MODE_BLEND) {
        put(out, " alpha=%s", alpha_modes[wgf_sprite_get_alpha_mode(actor)]);
    }
    if (wgf_sprite_get_alpha_mode(actor) == WGF_ALPHA_MODE_MASK)
        put(out, " cutoff=%.9g", wgf_sprite_get_alpha_cutoff(actor));
    if (wgf_sprite_get_facing(actor) != WGF_SPRITE_FACING_CAMERA)
        put(out, " facing=%s", facings[wgf_sprite_get_facing(actor)]);
    if (wgf_sprite_get_pick_alpha(actor) > 0.0f) put(out, " pick_alpha=%.9g", wgf_sprite_get_pick_alpha(actor));
    end_kind(out, actor);
}

static void dump_text(out_t *out, wgf_actor_t actor)
{
    static const char *const across[] = {"left", "center", "right"}, *const down[] = {"top", "middle", "bottom"};
    wgf_vec2_t shadow;
    put(out, "    text");
    put_text(out, "string", wgf_text_get_string(actor));
    if (wgf_text_get_font(actor) != 0) put_text(out, "font", path_of(wgf_text_get_font(actor)));
    put(out, " size=%.9g", wgf_text_get_font_size(actor));
    put_color(out, "color", wgf_text_get_color(actor));
    put(out, " wrap=%.9g align=%s,%s", wgf_text_get_wrap_width(actor), across[wgf_text_get_halign(actor)],
        down[wgf_text_get_valign(actor)]);
    if (wgf_text_get_facing(actor) != WGF_SPRITE_FACING_CAMERA)
        put(out, " facing=%s", facings[wgf_text_get_facing(actor)]);
    if (wgf_text_get_outline_width(actor) > 0.0f) {
        put(out, " outline_width=%.9g", wgf_text_get_outline_width(actor));
        put_color(out, "outline_color", wgf_text_get_outline_color(actor));
    }
    shadow = wgf_text_get_shadow_offset(actor);
    if (shadow.x != 0.0f || shadow.y != 0.0f) {
        put(out, " shadow_offset=%.9g,%.9g", shadow.x, shadow.y);
        put_color(out, "shadow_color", wgf_text_get_shadow_color(actor));
    }
    end_kind(out, actor);
}

/* An emitter, 2D or 3D, as the particles part writes its line (set: there is one). */
static void dump_emitter(out_t *out, wgf_actor_t actor)
{
    put(out, "    %s", wgf_gfx_priv_get_emitter_scene_file()->line(actor));
    end_kind(out, actor);
}

/* A model: its glTF file's path, or its mesh as the generated shape it is, with its create
 * call's parameters (a mesh of neither is left out), and its tint. */
static void dump_model(out_t *out, wgf_actor_t actor)
{
    const wgf_gfx_priv_model_hooks_t *hooks = wgf_gfx_priv_get_model_hooks(); /* set: there is a model */
    float params[4], roughness, metallic;
    int count, i;
    const char *shape = hooks->describe(actor, params, &count);
    const char *path = hooks->get_path(actor);
    put(out, "    model");
    if (path != NULL) {
        put_text(out, "path", path);
    } else if (shape != NULL) {
        put(out, " %s=", shape);
        for (i = 0; i < count; i++) put(out, i == 0 ? "%.9g" : ",%.9g", params[i]);
    }
    put_color(out, "tint", hooks->get_tint(actor));
    if (hooks->get_surface(actor, &roughness, &metallic)) {
        put(out, " roughness=%.9g metallic=%.9g", roughness, metallic);
    }
    put(out, " cast_shadows=%s receive_shadows=%s", hooks->get_shadows(actor, true) ? "true" : "false",
        hooks->get_shadows(actor, false) ? "true" : "false");
    end_kind(out, actor);
}

static void dump_voice(out_t *out, wgf_voice_t voice)
{
    const wgf_sound_t sound = wgf_voice_get_sound(voice);
    put(out, "    voice");
    if (sound != 0) {
        put_text(out, "sound", path_of(sound));
        put(out, " streamed=%s",
            WGF_CORE_PRIV_HANDLE_KIND(sound) == WGF_CORE_PRIV_HANDLE_KIND_AUDIO_SOUND_STREAMED ? "true" : "false");
    }
    put(out, " volume=%.9g pitch=%.9g pan=%.9g loop=%s play=%s\n", wgf_voice_get_volume(voice),
        wgf_voice_get_pitch(voice), wgf_voice_get_pan(voice), wgf_voice_is_loop(voice) ? "true" : "false",
        wgf_voice_get_state(voice) == WGF_PLAY_STATE_PLAYING ? "true" : "false");
}

static bool from_file(wgf_actor_t actor)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of(actor);
    return actor_ptr != NULL && actor_ptr->from_file;
}

/* Whether a model's shadows aren't a model's default, casting and receiving. */
static bool shadows_changed(wgf_actor_t model)
{
    const wgf_gfx_priv_model_hooks_t *hooks = wgf_gfx_priv_get_model_hooks();
    return hooks != NULL && wgf_actor_get_kind(model) == WGF_ACTOR_KIND_MODEL &&
           !(hooks->get_shadows(model, true) && hooks->get_shadows(model, false));
}

/* Whether a model is drawn with a material of its own, whose numbers its line then writes. */
static bool surface_changed(wgf_actor_t model)
{
    const wgf_gfx_priv_model_hooks_t *hooks = wgf_gfx_priv_get_model_hooks();
    float roughness, metallic;
    return hooks != NULL && wgf_actor_get_kind(model) == WGF_ACTOR_KIND_MODEL &&
           hooks->get_surface(model, &roughness, &metallic);
}

/* `e`'s lines, a level in from its block's: its kind's (for a glTF file's node, which its
 * file creates, only its shadows, visibility, and pickability where they aren't the default), then its
 * transform, components, and behaviors. */
static void dump_lines(out_t *out, wgf_actor_t e, const char *pad)
{
    const wgf_vec3_t p = wgf_actor_get_position(e), r = wgf_actor_get_rotation(e), s = wgf_actor_get_scale(e);
    int i, b;
    if (from_file(e) && wgf_actor_get_kind(e) == WGF_ACTOR_KIND_MODEL &&
        (shadows_changed(e) || surface_changed(e) || !wgf_actor_is_visible(e) || !wgf_actor_is_pickable(e))) {
        /* a file's node's own kind line: only what the file doesn't provide it */
        const wgf_gfx_priv_model_hooks_t *hooks = wgf_gfx_priv_get_model_hooks();
        float roughness, metallic;
        put(out, "%s    model", pad);
        if (hooks->get_surface(e, &roughness, &metallic)) {
            put(out, " roughness=%.9g metallic=%.9g", roughness, metallic);
        }
        put(out, " cast_shadows=%s receive_shadows=%s", hooks->get_shadows(e, true) ? "true" : "false",
            hooks->get_shadows(e, false) ? "true" : "false");
        end_kind(out, e);
    }
    switch (from_file(e) ? WGF_ACTOR_KIND_NONE : wgf_actor_get_kind(e)) { /* each writes its own line */
        case WGF_ACTOR_KIND_SHAPE2D: put(out, "%s", pad); dump_shape(out, e); break;
        case WGF_ACTOR_KIND_SPRITE: put(out, "%s", pad); dump_sprite(out, e); break;
        case WGF_ACTOR_KIND_TEXT: put(out, "%s", pad); dump_text(out, e); break;
        case WGF_ACTOR_KIND_EMITTER2D: put(out, "%s", pad); dump_emitter(out, e); break;
        case WGF_ACTOR_KIND_EMITTER3D: put(out, "%s", pad); dump_emitter(out, e); break;
        case WGF_ACTOR_KIND_MODEL:
            if (wgf_gfx_priv_get_model_hooks() != NULL) {
                put(out, "%s", pad);
                dump_model(out, e);
            }
            break;
        case WGF_ACTOR_KIND_CAMERA2D: put(out, "%s    camera2d zoom=%.9g\n", pad, wgf_camera2d_get_zoom(e)); break;
        case WGF_ACTOR_KIND_DECAL3D: /* through decals' */
            put(out, "%s    %s", pad, wgf_gfx_priv_get_decal3d_scene_file()->line(e));
            end_kind(out, e);
            break;
        case WGF_ACTOR_KIND_TRAIL3D: /* through trails' pointer (set: there is one) */
            put(out, "%s    %s", pad, wgf_gfx_priv_get_trail3d_scene_file()->line(e));
            end_kind(out, e);
            break;
        case WGF_ACTOR_KIND_CLIP2D: { /* through clips' pointer (set: there is one) */
            const wgf_vec2_t size = wgf_gfx_priv_get_clip2d_scene_file()->get_size(e);
            put(out, "%s    clip2d size=%.9g,%.9g\n", pad, size.x, size.y);
            break;
        }
        case WGF_ACTOR_KIND_CAMERA3D: {
            const wgf_vec2_t clip = wgf_camera3d_get_clip(e);
            put(out, "%s    camera3d fov=%.9g clip=%.9g,%.9g orthographic=%s ortho_height=%.9g\n", pad,
                wgf_camera3d_get_fov(e), clip.x, clip.y, wgf_camera3d_is_orthographic(e) ? "true" : "false",
                wgf_camera3d_get_ortho_height(e));
            break;
        }
        case WGF_ACTOR_KIND_LIGHT:
            if (wgf_gfx_priv_get_scene3d() != NULL) { /* as the 3D side writes its line */
                put(out, "%s    %s%s\n", pad, wgf_gfx_priv_get_scene3d()->line(e),
                    wgf_actor_is_visible(e) ? "" : " visible=false");
            }
            break;
        default: break; /* a plain actor, or a kind scene files don't create: its transform and the rest alone */
    }
    put(out, "%s    transform position=%.9g,%.9g,%.9g rotation=%.9g,%.9g,%.9g scale=%.9g,%.9g,%.9g\n", pad, p.x, p.y,
        p.z, r.x, r.y, r.z, s.x, s.y, s.z);
    if (wgf_actor_has_component(e, WGF_COMPONENT_MOTION)) {
        const wgf_vec3_t v = wgf_motion_get_velocity(e), w = wgf_motion_get_spin(e);
        put(out, "%s    motion velocity=%.9g,%.9g,%.9g spin=%.9g,%.9g,%.9g damping=%.9g max_speed=%.9g\n", pad, v.x,
            v.y, v.z, w.x, w.y, w.z, wgf_motion_get_damping(e), wgf_motion_get_max_speed(e));
    }
    if (wgf_actor_has_component(e, WGF_COMPONENT_BOUNDS)) {
        static const char *const modes[] = {"wrap", "clamp", "destroy", "bounce"};
        const wgf_vec4_t rect = wgf_bounds_get_rect(e);
        if (wgf_bounds_is_visible_area(e)) {
            put(out, "%s    bounds visible_area=true mode=%s margin=%.9g\n", pad, modes[wgf_bounds_get_mode(e)],
                wgf_bounds_get_margin(e));
        } else {
            put(out, "%s    bounds rect=%.9g,%.9g,%.9g,%.9g mode=%s margin=%.9g\n", pad, rect.x, rect.y, rect.z,
                rect.w, modes[wgf_bounds_get_mode(e)], wgf_bounds_get_margin(e));
        }
    }
    if (wgf_actor_has_component(e, WGF_COMPONENT_LIFETIME)) {
        put(out, "%s    lifetime seconds=%.9g\n", pad, wgf_lifetime_get_seconds(e));
    }
    if (wgf_actor_has_component(e, WGF_COMPONENT_COLLIDER)) {
        const wgf_vec2_t offset = wgf_collider_get_offset(e);
        put(out, "%s    collider", pad);
        switch (wgf_collider_get_shape(e)) {
        case WGF_COLLIDER_SHAPE_RECTANGLE: {
            const wgf_vec2_t size = wgf_collider_get_size(e);
            put(out, " rectangle=%.9g,%.9g", size.x, size.y);
            break;
        }
        case WGF_COLLIDER_SHAPE_BOX: {
            const wgf_vec3_t box = wgf_collider_get_box(e);
            put(out, " box=%.9g,%.9g,%.9g", box.x, box.y, box.z);
            break;
        }
        case WGF_COLLIDER_SHAPE_POLYGON:
        case WGF_COLLIDER_SHAPE_SEGMENT: {
            float points[WGF_COLLIDER_POLYGON_MAX * 2];
            const int n = wgf_collider_get_points(e, points, WGF_COLLIDER_POLYGON_MAX * 2);
            int k;
            put(out, wgf_collider_get_shape(e) == WGF_COLLIDER_SHAPE_POLYGON ? " polygon=" : " segment=");
            for (k = 0; k < n; k++) put(out, k > 0 ? ",%.9g" : "%.9g", points[k]);
            break;
        }
        case WGF_COLLIDER_SHAPE_MESH: put(out, " mesh=true"); break;
        default: put(out, " radius=%.9g", wgf_collider_get_radius(e)); break;
        }
        if (offset.x != 0.0f || offset.y != 0.0f) put(out, " offset=%.9g,%.9g", offset.x, offset.y);
        put(out, " collision_layer=%d collision_mask=%d%s\n", wgf_collider_get_collision_layer(e),
            wgf_collider_get_collision_mask(e), wgf_actor_is_collidable(e) ? "" : " collidable=false");
    }
    { /* the arcade bodies' fields, not their calls, which would link their systems */
        const wgf_ecs_priv_arcade2d_t *body2d =
            (const wgf_ecs_priv_arcade2d_t *)wgf_ecs_priv_get(e, wgf_ecs_priv_ids()->arcade2d);
        if (body2d != NULL) {
            put(out, "%s    arcade2d size=%.9g,%.9g velocity=%.9g,%.9g gravity=%.9g max_fall=%.9g solid_mask=%d\n",
                pad, body2d->width, body2d->height, body2d->vx, body2d->vy, body2d->gravity, body2d->max_fall,
                body2d->solid_mask);
        }
    }
    {
        const wgf_ecs_priv_arcade3d_t *body3d =
            (const wgf_ecs_priv_arcade3d_t *)wgf_ecs_priv_get(e, wgf_ecs_priv_ids()->arcade3d);
        if (body3d != NULL && body3d->shape == WGF_ARCADE3D_SHAPE_CAPSULE) {
            put(out,
                "%s    arcade3d capsule=%.9g,%.9g velocity=%.9g,%.9g,%.9g gravity=%.9g max_fall=%.9g solid_mask=%d "
                "step_height=%.9g max_slope=%.9g\n",
                pad, body3d->radius, body3d->height, body3d->vx, body3d->vy, body3d->vz, body3d->gravity,
                body3d->max_fall, body3d->solid_mask, body3d->step_height, body3d->max_slope);
        } else if (body3d != NULL) {
            put(out,
                "%s    arcade3d size=%.9g,%.9g,%.9g velocity=%.9g,%.9g,%.9g gravity=%.9g max_fall=%.9g solid_mask=%d\n",
                pad, body3d->width, body3d->height, body3d->depth, body3d->vx, body3d->vy, body3d->vz,
                body3d->gravity, body3d->max_fall, body3d->solid_mask);
        }
    }
    if (wgf_actor_has_component(e, WGF_COMPONENT_VOICE)) {
        put(out, "%s", pad);
        dump_voice(out, wgf_actor_get_voice(e));
    }
    for (i = WGF_COMPONENT_BODY3D; i <= WGF_COMPONENT_JOINT2D; i++) { /* a part's, as the part writes them */
        const wgf_ecs_priv_part_component_t *part = wgf_ecs_priv_get_part_component((wgf_component_t)i);
        if (part != NULL && wgf_actor_has_component(e, (wgf_component_t)i)) {
            char settings[4096] = ""; /* a scene file's line at most: a 2D chain's points */
            part->describe(e, settings, sizeof(settings));
            put(out, "%s    %s%s\n", pad, wgf_ecs_priv_part_component_name((wgf_component_t)i), settings);
        }
    }
    for (b = 0; b < wgf_actor_get_behavior_count(e); b++) {
        const int id = wgf_actor_get_behavior(e, b);
        put(out, "%s    behavior", pad);
        put_text(out, "name", wgf_actor_get_behavior_name(e, id));
        for (i = 0; i < wgf_behavior_get_param_count(e, id); i++) {
            const char *key = wgf_behavior_get_param_key(e, id, i);
            put_text(out, key, wgf_behavior_get_param(e, id, key));
        }
        put(out, "\n");
    }
}

/* Whether a glTF file's node is written: it, or something under it, has more than its file
 * provides it (components or behaviors, shadows not the default, or an actor the file didn't
 * create). */
static bool node_written(wgf_actor_t node, int depth)
{
    int i;
    if (!from_file(node) || wgf_ecs_priv_record_of(node) != NULL || shadows_changed(node)) return true;
    for (i = 0; depth < 32 && i < wgf_actor_get_child_count(node); i++) {
        if (node_written(wgf_actor_get_child(node, i), depth + 1)) return true;
    }
    return false;
}

/* `e`'s block at `path` ("" for an unnamed top actor with nothing under it), then each
 * actor under it, a block of its own naming `e` as its parent by path: an unnamed one is
 * given the name `_<index>` among its siblings, so its block has a path. A glTF file's node
 * is written only for what it has more than its file (node_written): its file's root's path
 * creates it again, and the scene file's block for it is applied to it then. */
static void dump_actor(out_t *out, wgf_actor_t e, const char *path)
{
    int i;
    if (path[0] != '\0') {
        char quoted[2 * PATH_BYTES + 4];
        wgf_ecs_priv_quote(path, quoted, sizeof(quoted));
        put(out, "actor %s\n", quoted);
    } else {
        put(out, "actor\n");
    }
    dump_lines(out, e, "");
    put(out, "end\n");
    for (i = 0; i < wgf_actor_get_child_count(e); i++) {
        const wgf_actor_t child = wgf_actor_get_child(e, i);
        const wgf_gfx_priv_actor_t *child_ptr = wgf_gfx_priv_actor_of(child);
        char below[PATH_BYTES];
        if (child_ptr != NULL && child_ptr->from_file && !node_written(child, 0)) continue;
        if (wgf_actor_get_name(child)[0] == '\0') {
            wgf_core_priv_format(below, sizeof(below), "_%d", i);
            wgf_actor_set_name(child, below);
        }
        wgf_core_priv_format(below, sizeof(below), "%s/%s", path, wgf_actor_get_name(child));
        dump_actor(out, child, below);
    }
}

/* What `actor` is written with: the glTF file's root above it, whose block creates the file's nodes
 * and names what was put under them; itself where there isn't one. */
static wgf_actor_t anchor_of(wgf_actor_t actor)
{
    wgf_actor_t up = actor, anchor = actor;
    int depth;
    for (depth = 0; up != 0 && depth < 64; depth++) {
        const wgf_gfx_priv_actor_t *up_ptr = wgf_gfx_priv_actor_of(up);
        if (up_ptr != NULL && up_ptr->type == WGF_ACTOR_KIND_MODEL && up_ptr->as.model.file_root) anchor = up;
        up = wgf_actor_get_parent(up);
    }
    return anchor;
}

/* Whether an actor above `actor` has components or behaviors: it is written with that one. */
static bool under_another(wgf_actor_t actor)
{
    wgf_actor_t up = wgf_actor_get_parent(actor);
    while (up != 0) {
        if (wgf_ecs_priv_record_of(up) != NULL) return true;
        up = wgf_actor_get_parent(up);
    }
    return false;
}

const char *wgf_world_dump(void)
{
    out_t out = {NULL, 0, 0, false};
    wgf_actor_t *all, *tops;
    int count = 0, top_count = 0, i, j;
    if (!wgf_ecs_priv_started()) return "";
    out.capacity = 4096;
    out.text = (char *)malloc(out.capacity);
    if (out.text == NULL) return "";
    out.text[0] = '\0';
    put(&out, "wgf-scene 2\n");
    all = wgf_ecs_priv_actors(&count);
    tops = (wgf_actor_t *)malloc(sizeof(wgf_actor_t) * (size_t)(count > 0 ? count : 1));
    for (i = 0; tops != NULL && i < count; i++) {
        char path[PATH_BYTES];
        const wgf_actor_t top = anchor_of(all[i]); /* a file's root, written once for its nodes */
        if (under_another(top) || (top != all[i] && wgf_ecs_priv_record_of(top) != NULL)) continue;
        for (j = 0; j < top_count && tops[j] != top; j++) {
        }
        if (j < top_count) continue;
        tops[top_count++] = top;
        if (wgf_actor_get_name(top)[0] == '\0' && wgf_actor_get_child_count(top) > 0) {
            wgf_core_priv_format(path, sizeof(path), "_%d", i); /* its parts require a path to name it by */
            wgf_actor_set_name(top, path);
        }
        wgf_core_priv_format(path, sizeof(path), "%s", wgf_actor_get_name(top));
        dump_actor(&out, top, path);
    }
    out.failed = out.failed || tops == NULL;
    free(tops);
    free(all);
    if (out.failed) {
        free(out.text);
        return "";
    }
    free(dumped);
    dumped = out.text;
    return dumped;
}

void wgf_ecs_priv_dump_shutdown(void)
{
    free(dumped);
    dumped = NULL;
}
