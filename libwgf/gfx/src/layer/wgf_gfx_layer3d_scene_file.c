#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "wgf_core_format_priv.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"

/* A light's and a 3D layer's scene file lines (BUILDING.md, "Scene files": light, layer3d): a
 * light created, their keys applied, and their lines written, reached by the scene file through
 * the hooks the first 3D layer's create sets (wgf_gfx_actor_priv.h), so an application loading
 * scene files doesn't link 3D until it creates a 3D layer. The rules are the public calls'
 * (wgf_light.h, wgf_layer3d.h): a value they would refuse doesn't change anything. */

static const char *const types[] = {"directional", "point", "spot"};
static const char *const filters[] = {"hard", "soft", "softer"};

static wgf_actor_t create_light(int type)
{
    return wgf_light_create((wgf_light_type_t)type);
}

static void apply_light(wgf_actor_t light, const char *key, const double *n, wgf_color_t color, bool truth)
{
    const float a = (float)n[0], b = (float)n[1];
    if (strcmp(key, "color") == 0) wgf_light_set_color(light, color);
    else if (strcmp(key, "intensity") == 0) wgf_light_set_intensity(light, a);
    else if (strcmp(key, "range") == 0) wgf_light_set_range(light, a);
    else if (strcmp(key, "cone") == 0) wgf_light_set_spot_cone(light, a, b);
    else if (strcmp(key, "shadows") == 0) wgf_light_set_shadow_casting(light, truth);
    else if (strcmp(key, "shadow_distance") == 0) wgf_light_set_shadow_distance(light, a);
    else if (strcmp(key, "shadow_map_size") == 0) wgf_light_set_shadow_map_size(light, (int)n[0]);
    else if (strcmp(key, "shadow_strength") == 0) wgf_light_set_shadow_strength(light, a);
    else if (strcmp(key, "shadow_filter") == 0) {
        wgf_light_set_shadow_filter(light, (wgf_light_shadow_filter_t)(int)n[0]);
    }
    else if (strcmp(key, "shadow_color") == 0) wgf_light_set_shadow_color(light, color);
    else if (strcmp(key, "shadow_bias") == 0) wgf_light_set_shadow_bias(light, a, b);
    /* type: what it was created as */
}

static void apply_layer(wgf_actor_t layer, const char *key, const double *n, wgf_color_t color, bool truth,
                        wgf_actor_t ref)
{
    const float a = (float)n[0];
    if (strcmp(key, "camera") == 0) wgf_layer3d_set_camera(layer, ref);
    else if (strcmp(key, "ambient") == 0) {
        wgf_layer3d_set_ambient(layer, color, wgf_layer3d_get_ambient_intensity(layer));
    } else if (strcmp(key, "ambient_intensity") == 0) {
        wgf_layer3d_set_ambient(layer, wgf_layer3d_get_ambient_color(layer), a);
    } else if (strcmp(key, "tonemap") == 0) {
        wgf_layer3d_set_tonemap(layer, (wgf_layer3d_tonemap_t)(int)n[0], wgf_layer3d_get_exposure(layer));
    } else if (strcmp(key, "exposure") == 0) wgf_layer3d_set_tonemap(layer, wgf_layer3d_get_tonemap(layer), a);
    else if (strcmp(key, "culling") == 0) wgf_layer3d_set_culling(layer, truth);
}

static void apply(wgf_actor_t actor, const char *key, const double *n, wgf_color_t color, bool truth, wgf_actor_t ref)
{
    if (wgf_actor_get_kind(actor) == WGF_ACTOR_KIND_LIGHT) apply_light(actor, key, n, color, truth);
    else if (wgf_actor_get_kind(actor) == WGF_ACTOR_KIND_LAYER3D) apply_layer(actor, key, n, color, truth, ref);
}

/* A light's line, as a scene file writes it, without its indent or end; borrowed until the next. */
static const char *line(wgf_actor_t light)
{
    static char text[512];
    if (wgf_actor_get_kind(light) != WGF_ACTOR_KIND_LIGHT) return "";
    wgf_core_priv_format(text, sizeof(text),
                         "light type=%s color=#%08X intensity=%.9g range=%.9g cone=%.9g,%.9g shadows=%s "
                         "shadow_distance=%.9g shadow_map_size=%d shadow_strength=%.9g shadow_filter=%s "
                         "shadow_color=#%08X shadow_bias=%.9g,%.9g",
                         types[wgf_light_get_type(light)], (unsigned)wgf_light_get_color(light),
                         (double)wgf_light_get_intensity(light), (double)wgf_light_get_range(light),
                         (double)wgf_light_get_spot_inner_angle(light), (double)wgf_light_get_spot_outer_angle(light),
                         wgf_light_is_shadow_casting(light) ? "true" : "false",
                         (double)wgf_light_get_shadow_distance(light), wgf_light_get_shadow_map_size(light),
                         (double)wgf_light_get_shadow_strength(light), filters[wgf_light_get_shadow_filter(light)],
                         (unsigned)wgf_light_get_shadow_color(light),
                         (double)wgf_light_get_shadow_bias_constant(light),
                         (double)wgf_light_get_shadow_bias_slope(light));
    return text;
}

static const wgf_gfx_priv_scene3d_t hooks = {create_light, apply, line};

void wgf_gfx_priv_scene3d_install(void)
{
    wgf_gfx_priv_set_scene3d(&hooks);
}
