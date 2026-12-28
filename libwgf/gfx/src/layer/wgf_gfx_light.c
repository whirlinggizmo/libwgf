#include "wgf_light.h"

#include <math.h>
#include <stddef.h>

#include "material/wgf_gfx_material_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "wgf_math_draw_trig_priv.h"

/* Lights: actors that light their layer, and what a layer's draw makes of them. The
 * selection, attenuation, and cone are libwgt's (wgrender's wgr_light). */

#define PI 3.14159265358979323846f

static wgf_gfx_priv_actor_t *light_of_at(wgf_actor_t light, const char *caller)
{
    wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(light, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_LIGHT ? actor_ptr : NULL;
}
#define light_of(...) light_of_at(__VA_ARGS__, WGF_CORE_PRIV_CALLER)

wgf_actor_t wgf_light_create(wgf_light_type_t type)
{
    wgf_actor_t light;
    wgf_gfx_priv_actor_t *actor_ptr;
    if ((int)type < WGF_LIGHT_TYPE_DIRECTIONAL || type > WGF_LIGHT_TYPE_SPOT) return 0;
    light = wgf_gfx_priv_actor_create(WGF_ACTOR_KIND_LIGHT);
    actor_ptr = wgf_gfx_priv_actor_of(light);
    if (actor_ptr == NULL) return 0;
    actor_ptr->as.light.type = (int)type;
    actor_ptr->as.light.color = 0xFFFFFFFFu;
    actor_ptr->as.light.intensity = 1.0f;
    actor_ptr->as.light.specular = 1.0f;
    actor_ptr->as.light.mask = -1;
    actor_ptr->as.light.inner_angle = PI / 6.0f; /* wgrender's default cone */
    actor_ptr->as.light.outer_angle = PI / 4.0f;
    actor_ptr->as.light.shadow_distance = 50.0f; /* libwgt's shadow defaults (wgf_light.h) */
    actor_ptr->as.light.shadow_map_size = 2048;
    actor_ptr->as.light.shadow_strength = 1.0f;
    actor_ptr->as.light.shadow_filter = WGF_LIGHT_SHADOW_FILTER_SOFT;
    actor_ptr->as.light.shadow_color = 0x000000FFu;
    actor_ptr->as.light.shadow_bias_constant = 1.0f;
    actor_ptr->as.light.shadow_bias_slope = 4.0f;
    return light;
}

wgf_light_type_t wgf_light_get_type(wgf_actor_t light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    return actor_ptr != NULL ? (wgf_light_type_t)actor_ptr->as.light.type : WGF_LIGHT_TYPE_DIRECTIONAL;
}

bool wgf_light_set_baked(wgf_actor_t light, bool baked)
{
    wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.light.baked = baked;
    return true;
}

bool wgf_light_is_baked(wgf_actor_t light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    return actor_ptr != NULL && actor_ptr->as.light.baked;
}

bool wgf_light_set_color(wgf_actor_t light, wgf_color_t color)
{
    wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.light.color = color;
    return true;
}

wgf_color_t wgf_light_get_color(wgf_actor_t light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    return actor_ptr != NULL ? actor_ptr->as.light.color : 0;
}

bool wgf_light_set_intensity(wgf_actor_t light, float intensity)
{
    wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.light.intensity = intensity > 0.0f ? intensity : 0.0f;
    return true;
}

float wgf_light_get_intensity(wgf_actor_t light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    return actor_ptr != NULL ? actor_ptr->as.light.intensity : 0.0f;
}

bool wgf_light_set_range(wgf_actor_t light, float range)
{
    wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.light.range = range > 0.0f ? range : 0.0f;
    return true;
}

float wgf_light_get_range(wgf_actor_t light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    return actor_ptr != NULL ? actor_ptr->as.light.range : 0.0f;
}

bool wgf_light_set_spot_cone(wgf_actor_t light, float inner, float outer)
{
    wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    if (actor_ptr == NULL) return false;
    outer = outer < 0.0f ? 0.0f : (outer > PI * 0.5f ? PI * 0.5f : outer);
    inner = inner < 0.0f ? 0.0f : (inner > outer ? outer : inner);
    actor_ptr->as.light.inner_angle = inner;
    actor_ptr->as.light.outer_angle = outer;
    return true;
}

wgf_vec2_t wgf_light_get_spot_cone(wgf_actor_t light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    if (actor_ptr == NULL) return wgf_vec2_make(0.0f, 0.0f);
    return wgf_vec2_make(actor_ptr->as.light.inner_angle, actor_ptr->as.light.outer_angle);
}

bool wgf_light_set_specular(wgf_actor_t light, float amount)
{
    wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    if (actor_ptr == NULL || isnan(amount)) return false;
    actor_ptr->as.light.specular = amount < 0.0f ? 0.0f : (amount > 1.0f ? 1.0f : amount);
    return true;
}

float wgf_light_get_specular(wgf_actor_t light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    return actor_ptr != NULL ? actor_ptr->as.light.specular : 0.0f;
}

bool wgf_light_set_priority(wgf_actor_t light, int priority)
{
    wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.light.priority = priority;
    return true;
}

int wgf_light_get_priority(wgf_actor_t light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    return actor_ptr != NULL ? actor_ptr->as.light.priority : 0;
}

bool wgf_light_set_light_mask(wgf_actor_t light, int mask)
{
    wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    if (actor_ptr == NULL) return false;
    actor_ptr->as.light.mask = mask;
    return true;
}

int wgf_light_get_light_mask(wgf_actor_t light)
{
    const wgf_gfx_priv_actor_t *actor_ptr = light_of(light);
    return actor_ptr != NULL ? actor_ptr->as.light.mask : 0;
}

/* -------------------------------------------------------------- shading ---- */

void wgf_gfx_priv_light_resolve(const wgf_gfx_priv_actor_t *light_ptr, wgf_mat4_t world,
                                wgf_gfx_priv_layer3d_light_t *out)
{
    const wgf_color_t color = light_ptr->as.light.color;
    const float intensity = light_ptr->as.light.intensity;
    out->type = light_ptr->as.light.type;
    out->radiance = wgf_vec3_make(wgf_gfx_priv_srgb_to_linear((float)wgf_color_get_red(color) / 255.0f) * intensity,
                                  wgf_gfx_priv_srgb_to_linear((float)wgf_color_get_green(color) / 255.0f) * intensity,
                                  wgf_gfx_priv_srgb_to_linear((float)wgf_color_get_blue(color) / 255.0f) * intensity);
    out->position = wgf_mat4_get_translation(world);
    out->direction = wgf_vec3_normalize(wgf_mat4_transform_direction(world, wgf_vec3_make(0.0f, 0.0f, -1.0f)));
    out->range = light_ptr->as.light.range;
    out->specular = light_ptr->as.light.specular;
    out->priority = light_ptr->as.light.priority;
    out->mask = light_ptr->as.light.mask;
    out->cos_inner = draw_cos(light_ptr->as.light.inner_angle);
    out->cos_outer = draw_cos(light_ptr->as.light.outer_angle);
    out->shadow_casting = light_ptr->as.light.shadow_casting;
    out->shadow_slot = -1;
    out->volumes = 0;
    out->shadow_distance = light_ptr->as.light.shadow_distance;
    out->shadow_map_size = light_ptr->as.light.shadow_map_size;
    out->shadow_strength = light_ptr->as.light.shadow_strength;
    out->shadow_filter = light_ptr->as.light.shadow_filter;
    out->shadow_tint = wgf_vec3_make(
        wgf_gfx_priv_srgb_to_linear((float)wgf_color_get_red(light_ptr->as.light.shadow_color) / 255.0f),
        wgf_gfx_priv_srgb_to_linear((float)wgf_color_get_green(light_ptr->as.light.shadow_color) / 255.0f),
        wgf_gfx_priv_srgb_to_linear((float)wgf_color_get_blue(light_ptr->as.light.shadow_color) / 255.0f));
    out->shadow_bias_constant = light_ptr->as.light.shadow_bias_constant;
    out->shadow_bias_slope = light_ptr->as.light.shadow_bias_slope;
}

static float attenuation(float distance, float range)
{
    const float inverse_square = 1.0f / (distance * distance > 0.01f ? distance * distance : 0.01f);
    float ratio, window;
    if (range <= 0.0f) return inverse_square;
    /* KHR_lights_punctual: a smooth window to nothing at the range */
    ratio = distance / range;
    window = 1.0f - ratio * ratio * ratio * ratio;
    window = window < 0.0f ? 0.0f : (window > 1.0f ? 1.0f : window);
    return window * window * inverse_square;
}

static float spot_factor(float cos_angle, float cos_inner, float cos_outer)
{
    float t;
    if (cos_inner - cos_outer <= 1e-6f) return cos_angle >= cos_outer ? 1.0f : 0.0f;
    t = (cos_angle - cos_outer) / (cos_inner - cos_outer);
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return t * t * (3.0f - 2.0f * t); /* smoothstep */
}

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

float wgf_gfx_priv_light_arriving(const wgf_gfx_priv_layer3d_light_t *light, wgf_vec3_t at, wgf_vec3_t *to,
                                  float *distance)
{
    const wgf_vec3_t way = wgf_vec3_sub(light->position, at);
    float arrives;
    if (light->type == WGF_LIGHT_TYPE_DIRECTIONAL) {
        *to = wgf_vec3_scale(light->direction, -1.0f);
        *distance = 1e6f;
        return 1.0f;
    }
    *distance = wgf_vec3_length(way);
    *to = *distance > 1e-6f ? wgf_vec3_scale(way, 1.0f / *distance) : wgf_vec3_make(0.0f, 1.0f, 0.0f);
    arrives = attenuation(*distance, light->range);
    if (light->type == WGF_LIGHT_TYPE_SPOT) {
        arrives *= spot_factor(-wgf_vec3_dot(*to, light->direction), light->cos_inner, light->cos_outer);
    }
    return arrives;
}

/* What `light` is estimated to contribute to a model in the box [bmin, bmax]; 0: it can't reach it. */
static float score_light(const wgf_gfx_priv_layer3d_light_t *light, wgf_vec3_t bmin, wgf_vec3_t bmax)
{
    float score = 0.2126f * light->radiance.x + 0.7152f * light->radiance.y + 0.0722f * light->radiance.z;
    wgf_vec3_t nearest, center, to_center;
    float distance, center_distance;
    if (score <= 0.0f || light->type == WGF_LIGHT_TYPE_DIRECTIONAL) return score;
    nearest = wgf_vec3_make(clampf(light->position.x, bmin.x, bmax.x), clampf(light->position.y, bmin.y, bmax.y),
                            clampf(light->position.z, bmin.z, bmax.z));
    distance = wgf_vec3_length(wgf_vec3_sub(nearest, light->position));
    if (light->range > 0.0f && distance >= light->range) return 0.0f;
    score *= attenuation(distance, light->range);
    if (light->type == WGF_LIGHT_TYPE_SPOT && distance > 0.0f) {
        /* the cone against the box's bounding sphere: the angle to its center less the angle
         * the sphere spans, so a large box the cone reaches past its center (a floor ahead of
         * a headlight) is still lit */
        const float radius = 0.5f * wgf_vec3_length(wgf_vec3_sub(bmax, bmin));
        center = wgf_vec3_scale(wgf_vec3_add(bmin, bmax), 0.5f);
        to_center = wgf_vec3_sub(center, light->position);
        center_distance = wgf_vec3_length(to_center);
        if (center_distance > radius) {
            /* cos(angle - spread) as cos a cos s + sin a sin s: no inverse trigonometry linked */
            const float cos_a = clampf(wgf_vec3_dot(to_center, light->direction) / center_distance, -1.0f, 1.0f);
            const float sin_s = radius / center_distance, cos_s = sqrtf(1.0f - sin_s * sin_s);
            const float closest = cos_a >= cos_s ? 1.0f : cos_a * cos_s + sqrtf(1.0f - cos_a * cos_a) * sin_s;
            score *= spot_factor(closest, light->cos_inner, light->cos_outer);
        }
    }
    return score;
}

int wgf_gfx_priv_light_select(const wgf_gfx_priv_layer3d_light_t *lights, int count, int layers, int left_out,
                              wgf_vec3_t world_min, wgf_vec3_t world_max, int *out_indices, int max_out)
{
    float scores[WGF_GFX_PRIV_MAX_LAYER_LIGHTS];
    int chosen = 0, i, j;
    if (max_out > WGF_GFX_PRIV_MAX_LAYER_LIGHTS) max_out = WGF_GFX_PRIV_MAX_LAYER_LIGHTS;
    for (i = 0; i < count && i < WGF_GFX_PRIV_MAX_LAYER_LIGHTS; i++) {
        const float score = (lights[i].mask & layers) != 0 && (lights[i].volumes & left_out) == 0
                                ? score_light(&lights[i], world_min, world_max)
                                : 0.0f;
        const int priority = lights[i].priority;
        int at = chosen;
        if (score <= 0.0f) continue;
        /* into a list highest first, by priority and then by score; equal ones preserve the lights' order */
        while (at > 0 && (lights[out_indices[at - 1]].priority < priority ||
                          (lights[out_indices[at - 1]].priority == priority && scores[at - 1] < score))) {
            at--;
        }
        if (at >= max_out) continue;
        if (chosen < max_out) chosen++;
        for (j = chosen - 1; j > at; j--) {
            scores[j] = scores[j - 1];
            out_indices[j] = out_indices[j - 1];
        }
        scores[at] = score;
        out_indices[at] = i;
    }
    return chosen;
}

int wgf_gfx_priv_light_highlights_first(const wgf_gfx_priv_layer3d_light_t *lights, int *indices, int count,
                                        bool *whole)
{
    int without[WGF_GFX_PRIV_MAX_DRAW_LIGHTS], with = 0, rest = 0, i;
    if (count > WGF_GFX_PRIV_MAX_DRAW_LIGHTS) count = WGF_GFX_PRIV_MAX_DRAW_LIGHTS;
    *whole = true;
    for (i = 0; i < count; i++) {
        *whole = *whole && lights[indices[i]].specular == 1.0f;
        if (lights[indices[i]].specular > 0.0f) indices[with++] = indices[i];
        else without[rest++] = indices[i];
    }
    for (i = 0; i < rest; i++) indices[with + i] = without[i];
    return with;
}
