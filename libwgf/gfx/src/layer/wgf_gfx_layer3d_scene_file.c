#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "wgf_core_format_priv.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_log.h"
#include "wgf_resource.h"
#include "wgf_core_resource_priv.h"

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

/* A light's shadows= through the pointer shadows' enable sets, since the call that casts links the
 * shadows, which a 3D layer by itself doesn't: without it the key is skipped, true with one error. */
static void apply_shadows(wgf_actor_t light, bool casting)
{
    static bool logged;
    bool (*const set)(wgf_actor_t, bool) = wgf_gfx_priv_get_light_shadows();
    if (set != NULL) {
        set(light, casting);
    } else if (casting && !logged) {
        wgf_log_error("wgf_scene_file: a light's shadows=true: shadows aren't enabled (wgf_app_enable_shadows): "
                      "skipped, as every light's shadows key is");
        logged = true;
    }
}

static void apply_light(wgf_actor_t light, const char *key, const double *n, wgf_color_t color, bool truth)
{
    const float a = (float)n[0], b = (float)n[1];
    if (strcmp(key, "shadows") == 0) apply_shadows(light, truth);
    else if (strcmp(key, "color") == 0) wgf_light_set_color(light, color);
    else if (strcmp(key, "intensity") == 0) wgf_light_set_intensity(light, a);
    else if (strcmp(key, "range") == 0) wgf_light_set_range(light, a);
    else if (strcmp(key, "specular") == 0) wgf_light_set_specular(light, a);
    else if (strcmp(key, "priority") == 0) wgf_light_set_priority(light, (int)n[0]);
    else if (strcmp(key, "cone") == 0) wgf_light_set_spot_cone(light, a, b);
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

/* The environment at `path` (0 for ""), the caller's reference; 0, logged once, where the
 * application doesn't have environments. */
static wgf_handle_t environment_at(const char *path)
{
    static bool logged;
    wgf_handle_t (*const create)(const char *) = wgf_gfx_priv_get_environment_create();
    if (path[0] == '\0') return 0;
    if (create != NULL) return create(path);
    if (!logged) {
        wgf_log_error("wgf_scene_file: a layer3d's environment=%s: environments aren't enabled "
                      "(wgf_app_enable_environments)",
                      path);
        logged = true;
    }
    return 0;
}

static void apply_layer(wgf_actor_t layer, const char *key, const double *n, wgf_color_t color, bool truth,
                        const char *text, wgf_actor_t ref)
{
    const float a = (float)n[0];
    if (strcmp(key, "environment") == 0 || strcmp(key, "background") == 0) {
        const wgf_handle_t environment = environment_at(text); /* the layer retains its own */
        if (key[0] == 'e') {
            const float intensity = wgf_layer3d_get_environment(layer) != 0
                                        ? wgf_layer3d_get_environment_intensity(layer) : 1.0f;
            wgf_layer3d_set_environment(layer, environment, intensity, wgf_layer3d_get_environment_rotation(layer));
        } else {
            wgf_layer3d_set_background(layer, environment, wgf_layer3d_get_background_blur(layer));
        }
        if (environment != 0) wgf_core_priv_resource_release(environment);
        return;
    }
    if (strcmp(key, "environment_intensity") == 0 || strcmp(key, "environment_rotation") == 0) {
        const bool intensity = key[12] == 'i';
        wgf_layer3d_set_environment(layer, wgf_layer3d_get_environment(layer),
                                    intensity ? a : wgf_layer3d_get_environment_intensity(layer),
                                    intensity ? wgf_layer3d_get_environment_rotation(layer) : a);
        return;
    }
    if (strcmp(key, "background_blur") == 0) {
        wgf_layer3d_set_background(layer, wgf_layer3d_get_background(layer), a);
        return;
    }
    if (strcmp(key, "camera") == 0) wgf_layer3d_set_camera(layer, ref);
    else if (strcmp(key, "ambient") == 0) {
        wgf_layer3d_set_ambient(layer, color, wgf_layer3d_get_ambient_intensity(layer));
    } else if (strcmp(key, "ambient_intensity") == 0) {
        wgf_layer3d_set_ambient(layer, wgf_layer3d_get_ambient_color(layer), a);
    } else if (strcmp(key, "tonemap") == 0) {
        wgf_layer3d_set_tonemap(layer, (wgf_layer3d_tonemap_t)(int)n[0], wgf_layer3d_get_exposure(layer));
    } else if (strcmp(key, "exposure") == 0) wgf_layer3d_set_tonemap(layer, wgf_layer3d_get_tonemap(layer), a);
    else if (strcmp(key, "culling") == 0) wgf_layer3d_set_culling(layer, truth);
    else if (strcmp(key, "depth_cleared") == 0) wgf_layer3d_set_depth_cleared(layer, truth);
}

static void apply(wgf_actor_t actor, const char *key, const double *n, wgf_color_t color, bool truth,
                  const char *text, wgf_actor_t ref)
{
    if (wgf_actor_get_kind(actor) == WGF_ACTOR_KIND_LIGHT) apply_light(actor, key, n, color, truth);
    else if (wgf_actor_get_kind(actor) == WGF_ACTOR_KIND_LAYER3D) apply_layer(actor, key, n, color, truth, text, ref);
}

/* A light's line, as a scene file writes it, without its indent or end; borrowed until the next. */
static const char *line(wgf_actor_t light)
{
    static char text[512];
    wgf_vec2_t cone, bias;
    if (wgf_actor_get_kind(light) != WGF_ACTOR_KIND_LIGHT) return "";
    cone = wgf_light_get_spot_cone(light);
    bias = wgf_light_get_shadow_bias(light);
    wgf_core_priv_format(text, sizeof(text),
                         "light type=%s color=#%08X intensity=%.9g range=%.9g cone=%.9g,%.9g specular=%.9g priority=%d "
                         "shadows=%s shadow_distance=%.9g shadow_map_size=%d shadow_strength=%.9g shadow_filter=%s "
                         "shadow_color=#%08X shadow_bias=%.9g,%.9g",
                         types[wgf_light_get_type(light)], (unsigned)wgf_light_get_color(light),
                         (double)wgf_light_get_intensity(light), (double)wgf_light_get_range(light),
                         (double)cone.x, (double)cone.y, (double)wgf_light_get_specular(light),
                         wgf_light_get_priority(light),
                         wgf_light_is_shadow_casting(light) ? "true" : "false",
                         (double)wgf_light_get_shadow_distance(light), wgf_light_get_shadow_map_size(light),
                         (double)wgf_light_get_shadow_strength(light), filters[wgf_light_get_shadow_filter(light)],
                         (unsigned)wgf_light_get_shadow_color(light), (double)bias.x, (double)bias.y);
    return text;
}

static const wgf_gfx_priv_scene3d_t hooks = {create_light, apply, line};

void wgf_gfx_priv_scene3d_install(void)
{
    wgf_gfx_priv_set_scene3d(&hooks);
}
