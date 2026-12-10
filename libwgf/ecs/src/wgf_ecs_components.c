#include <math.h>
#include <string.h>

#include "wgf_bounds.h"
#include "wgf_collider.h"
#include "wgf_presentation.h"
#include "wgf_ecs_priv.h"
#include "wgf_lifetime.h"
#include "wgf_motion.h"

/* The systems' components' calls, on actors: motion, bounds, lifetime, collider (their headers). */

static wgf_ecs_priv_motion_t *motion_of(wgf_actor_t actor)
{
    return wgf_ecs_priv_started() ? (wgf_ecs_priv_motion_t *)wgf_ecs_priv_get(actor, wgf_ecs_priv_ids()->motion)
                                        : NULL;
}

static wgf_ecs_priv_bounds_t *bounds_of(wgf_actor_t actor)
{
    return wgf_ecs_priv_started() ? (wgf_ecs_priv_bounds_t *)wgf_ecs_priv_get(actor, wgf_ecs_priv_ids()->bounds)
                                        : NULL;
}

static wgf_ecs_priv_lifetime_t *lifetime_of(wgf_actor_t actor)
{
    return wgf_ecs_priv_started()
               ? (wgf_ecs_priv_lifetime_t *)wgf_ecs_priv_get(actor, wgf_ecs_priv_ids()->lifetime)
               : NULL;
}

static wgf_ecs_priv_collider_t *collider_of(wgf_actor_t actor)
{
    return wgf_ecs_priv_started()
               ? (wgf_ecs_priv_collider_t *)wgf_ecs_priv_get(actor, wgf_ecs_priv_ids()->collider)
               : NULL;
}

static bool finite3(float x, float y, float z)
{
    return isfinite(x) && isfinite(y) && isfinite(z);
}

/* ---- motion ------------------------------------------------------------------------ */

bool wgf_motion_set_velocity(wgf_actor_t actor, float x, float y, float z)
{
    wgf_ecs_priv_motion_t *m = motion_of(actor);
    if (m == NULL || !finite3(x, y, z)) return false;
    m->velocity[0] = x;
    m->velocity[1] = y;
    m->velocity[2] = z;
    return true;
}

wgf_vec3_t wgf_motion_get_velocity(wgf_actor_t actor)
{
    const wgf_ecs_priv_motion_t *m = motion_of(actor);
    return m != NULL ? wgf_vec3_make(m->velocity[0], m->velocity[1], m->velocity[2]) : wgf_vec3_make(0, 0, 0);
}

bool wgf_motion_set_spin(wgf_actor_t actor, float x, float y, float z)
{
    wgf_ecs_priv_motion_t *m = motion_of(actor);
    if (m == NULL || !finite3(x, y, z)) return false;
    m->spin[0] = x;
    m->spin[1] = y;
    m->spin[2] = z;
    return true;
}

wgf_vec3_t wgf_motion_get_spin(wgf_actor_t actor)
{
    const wgf_ecs_priv_motion_t *m = motion_of(actor);
    return m != NULL ? wgf_vec3_make(m->spin[0], m->spin[1], m->spin[2]) : wgf_vec3_make(0, 0, 0);
}

bool wgf_motion_set_damping(wgf_actor_t actor, float damping)
{
    wgf_ecs_priv_motion_t *m = motion_of(actor);
    if (m == NULL || isnan(damping)) return false;
    m->damping = damping < 0.0f ? 0.0f : (damping > 1.0f ? 1.0f : damping);
    return true;
}

float wgf_motion_get_damping(wgf_actor_t actor)
{
    const wgf_ecs_priv_motion_t *m = motion_of(actor);
    return m != NULL ? m->damping : 0.0f;
}

bool wgf_motion_set_max_speed(wgf_actor_t actor, float speed)
{
    wgf_ecs_priv_motion_t *m = motion_of(actor);
    if (m == NULL || isnan(speed)) return false;
    m->max_speed = speed > 0.0f ? speed : 0.0f;
    return true;
}

float wgf_motion_get_max_speed(wgf_actor_t actor)
{
    const wgf_ecs_priv_motion_t *m = motion_of(actor);
    return m != NULL ? m->max_speed : 0.0f;
}

/* ---- bounds ------------------------------------------------------------------------ */

bool wgf_bounds_set_rect(wgf_actor_t actor, float x, float y, float width, float height)
{
    wgf_ecs_priv_bounds_t *b = bounds_of(actor);
    if (b == NULL || !finite3(x, y, width) || !isfinite(height) || width < 0.0f || height < 0.0f) return false;
    b->rect[0] = x;
    b->rect[1] = y;
    b->rect[2] = width;
    b->rect[3] = height;
    b->visible = false; /* a rectangle of its own, in place of the visible area */
    return true;
}

wgf_vec4_t wgf_bounds_get_rect(wgf_actor_t actor)
{
    const wgf_ecs_priv_bounds_t *b = bounds_of(actor);
    if (b != NULL && b->visible) return wgf_presentation_get_visible();
    return b != NULL ? wgf_vec4_make(b->rect[0], b->rect[1], b->rect[2], b->rect[3]) : wgf_vec4_make(0, 0, 0, 0);
}

bool wgf_bounds_set_visible_area(wgf_actor_t actor, bool visible)
{
    wgf_ecs_priv_bounds_t *b = bounds_of(actor);
    if (b == NULL) return false;
    b->visible = visible;
    return true;
}

bool wgf_bounds_is_visible_area(wgf_actor_t actor)
{
    const wgf_ecs_priv_bounds_t *b = bounds_of(actor);
    return b != NULL && b->visible;
}

bool wgf_bounds_set_mode(wgf_actor_t actor, wgf_bounds_mode_t mode)
{
    wgf_ecs_priv_bounds_t *b = bounds_of(actor);
    if (b == NULL || (int)mode < WGF_BOUNDS_MODE_WRAP || mode > WGF_BOUNDS_MODE_BOUNCE) return false;
    b->mode = mode;
    return true;
}

wgf_bounds_mode_t wgf_bounds_get_mode(wgf_actor_t actor)
{
    const wgf_ecs_priv_bounds_t *b = bounds_of(actor);
    return b != NULL ? (wgf_bounds_mode_t)b->mode : WGF_BOUNDS_MODE_WRAP;
}

bool wgf_bounds_set_margin(wgf_actor_t actor, float margin)
{
    wgf_ecs_priv_bounds_t *b = bounds_of(actor);
    if (b == NULL || isnan(margin)) return false;
    b->margin = margin > 0.0f ? margin : 0.0f;
    return true;
}

float wgf_bounds_get_margin(wgf_actor_t actor)
{
    const wgf_ecs_priv_bounds_t *b = bounds_of(actor);
    return b != NULL ? b->margin : 0.0f;
}

/* ---- lifetime ---------------------------------------------------------------------- */

bool wgf_lifetime_set_seconds(wgf_actor_t actor, float seconds)
{
    wgf_ecs_priv_lifetime_t *l = lifetime_of(actor);
    if (l == NULL || !isfinite(seconds) || seconds < 0.0f) return false;
    l->seconds = seconds;
    return true;
}

float wgf_lifetime_get_seconds(wgf_actor_t actor)
{
    const wgf_ecs_priv_lifetime_t *l = lifetime_of(actor);
    return l != NULL ? l->seconds : 0.0f;
}

/* ---- collider ---------------------------------------------------------------------- */

bool wgf_collider_set_radius(wgf_actor_t actor, float radius)
{
    wgf_ecs_priv_collider_t *c = collider_of(actor);
    if (c == NULL || !isfinite(radius) || radius < 0.0f) return false;
    c->shape = WGF_COLLIDER_SHAPE_CIRCLE;
    c->radius = radius;
    return true;
}

float wgf_collider_get_radius(wgf_actor_t actor)
{
    const wgf_ecs_priv_collider_t *c = collider_of(actor);
    return c != NULL && c->shape == WGF_COLLIDER_SHAPE_CIRCLE ? c->radius : 0.0f;
}

bool wgf_collider_set_rectangle(wgf_actor_t actor, float width, float height)
{
    wgf_ecs_priv_collider_t *c = collider_of(actor);
    if (c == NULL || !isfinite(width) || !isfinite(height) || width < 0.0f || height < 0.0f) return false;
    c->shape = WGF_COLLIDER_SHAPE_RECTANGLE;
    c->width = width;
    c->height = height;
    return true;
}

wgf_vec2_t wgf_collider_get_size(wgf_actor_t actor)
{
    const wgf_ecs_priv_collider_t *c = collider_of(actor);
    return c != NULL && c->shape == WGF_COLLIDER_SHAPE_RECTANGLE ? wgf_vec2_make(c->width, c->height)
                                                                 : wgf_vec2_make(0.0f, 0.0f);
}

bool wgf_collider_set_box(wgf_actor_t actor, float width, float height, float depth)
{
    wgf_ecs_priv_collider_t *c = collider_of(actor);
    if (c == NULL || !isfinite(width) || !isfinite(height) || !isfinite(depth) || width < 0.0f || height < 0.0f ||
        depth < 0.0f) {
        return false;
    }
    wgf_ecs_priv_enable_boxes(); /* a box brings its meetings in */
    c->shape = WGF_COLLIDER_SHAPE_BOX;
    c->width = width;
    c->height = height;
    c->depth = depth;
    return true;
}

wgf_vec3_t wgf_collider_get_box(wgf_actor_t actor)
{
    const wgf_ecs_priv_collider_t *c = collider_of(actor);
    return c != NULL && c->shape == WGF_COLLIDER_SHAPE_BOX ? wgf_vec3_make(c->width, c->height, c->depth)
                                                           : wgf_vec3_make(0.0f, 0.0f, 0.0f);
}

/* `count` floats of `points` finite. */
static bool finite_points(const float *points, int count)
{
    int i;
    for (i = 0; i < count; i++) {
        if (!isfinite(points[i])) return false;
    }
    return true;
}

bool wgf_collider_set_polygon(wgf_actor_t actor, const float *points, int count)
{
    wgf_ecs_priv_collider_t *c = collider_of(actor);
    if (c == NULL || points == NULL || count < 6 || count > WGF_COLLIDER_POLYGON_MAX * 2 || count % 2 != 0 ||
        !finite_points(points, count)) {
        return false;
    }
    c->shape = WGF_COLLIDER_SHAPE_POLYGON;
    memcpy(c->points, points, sizeof(float) * (size_t)count);
    c->point_count = count / 2;
    return true;
}

bool wgf_collider_set_segment(wgf_actor_t actor, float x0, float y0, float x1, float y1)
{
    wgf_ecs_priv_collider_t *c = collider_of(actor);
    const float points[4] = {x0, y0, x1, y1};
    if (c == NULL || !finite_points(points, 4)) return false;
    c->shape = WGF_COLLIDER_SHAPE_SEGMENT;
    memcpy(c->points, points, sizeof(points));
    c->point_count = 2;
    return true;
}

wgf_collider_shape_t wgf_collider_get_shape(wgf_actor_t actor)
{
    const wgf_ecs_priv_collider_t *c = collider_of(actor);
    return c != NULL ? (wgf_collider_shape_t)c->shape : WGF_COLLIDER_SHAPE_CIRCLE;
}

int wgf_collider_get_points(wgf_actor_t actor, float *out, int count)
{
    const wgf_ecs_priv_collider_t *c = collider_of(actor);
    int n;
    if (c == NULL || out == NULL || count <= 0 ||
        (c->shape != WGF_COLLIDER_SHAPE_POLYGON && c->shape != WGF_COLLIDER_SHAPE_SEGMENT)) {
        return 0;
    }
    n = c->point_count * 2 < count ? c->point_count * 2 : count;
    memcpy(out, c->points, sizeof(float) * (size_t)n);
    return n;
}

bool wgf_collider_set_offset(wgf_actor_t actor, float x, float y)
{
    wgf_ecs_priv_collider_t *c = collider_of(actor);
    if (c == NULL || !isfinite(x) || !isfinite(y)) return false;
    c->offset_x = x;
    c->offset_y = y;
    return true;
}

wgf_vec2_t wgf_collider_get_offset(wgf_actor_t actor)
{
    const wgf_ecs_priv_collider_t *c = collider_of(actor);
    return c != NULL ? wgf_vec2_make(c->offset_x, c->offset_y) : wgf_vec2_make(0.0f, 0.0f);
}

bool wgf_collider_set_collision_layer(wgf_actor_t actor, int layer)
{
    wgf_ecs_priv_collider_t *c = collider_of(actor);
    if (c == NULL) return false;
    c->layer = layer;
    return true;
}

int wgf_collider_get_collision_layer(wgf_actor_t actor)
{
    const wgf_ecs_priv_collider_t *c = collider_of(actor);
    return c != NULL ? c->layer : 0;
}

bool wgf_collider_set_collision_mask(wgf_actor_t actor, int mask)
{
    wgf_ecs_priv_collider_t *c = collider_of(actor);
    if (c == NULL) return false;
    c->mask = mask;
    return true;
}

int wgf_collider_get_collision_mask(wgf_actor_t actor)
{
    const wgf_ecs_priv_collider_t *c = collider_of(actor);
    return c != NULL ? c->mask : 0;
}

bool wgf_actor_set_collidable(wgf_actor_t actor, bool collidable)
{
    wgf_ecs_priv_collider_t *c = collider_of(actor);
    if (c == NULL) return false;
    c->enabled = collidable;
    return true;
}

bool wgf_actor_is_collidable(wgf_actor_t actor)
{
    const wgf_ecs_priv_collider_t *c = collider_of(actor);
    return c != NULL && c->enabled;
}
