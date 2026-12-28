#include "wgf_trail3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "layer/wgf_gfx_fog_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "sokol_gfx.h"
#include "trail/wgf_gfx_trail_priv.h"
#include "wgf_core_format_priv.h"
#include "wgf_core_handle_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_gfx_enable_priv.h"
#include "wgf_log.h"
#include "wgf_mat4.h"

/* the shader's sources and reflection for the build's backend; a headless build's dummy
   backend accepts the GL one, which it only checks the layout of */
#if defined(SOKOL_DUMMY_BACKEND) && !defined(SOKOL_GLCORE)
#define SOKOL_GLCORE
#endif
#include "shaders/wgf_gfx_trail.glsl.h"

/* 3D trails (wgf_trail3d.h): a part of their own, installed by the first one after
 * wgf_app_enable_trails. Its frame's update advances each trail's clock. As a 3D layer's draw meets a
 * trail (through the hook that emitters are drawn by), its edge is read where it is drawn, once a
 * frame, and its ribbon's triangles are written for the frame: between two samples of the edge, a
 * curve through them and those on either side, by when each was. All ribbons are in one buffer. Each is
 * drawn once a pixel, however it folds as it is seen: a blade that turns about its own hilt leaves parts
 * that cross, whose triangles would overlap in slivers, each a bright line where the ribbon is added. A
 * bit of the stencil (the screen's and every target's have one) marks the pixels drawn, and the same
 * triangles drawn again, without a color, take the marks off for the next. */

#define PIECES_A_SECOND 240.0f /* a ribbon is cut so finely between two samples: a frame at 60 has four */
#define PIECES_MOST 16
#define SAMPLES_MOST 4096      /* the oldest go, past it */
#define MARK 0x80              /* the stencil's bit; a document's clip masks count from 1 (ui/) */

/* Where the edge was. */
typedef struct sample_t {
    wgf_vec3_t end[2];
    float time;  /* by the trail's clock */
    bool joined; /* to the one before */
} sample_t;

typedef struct wgf_gfx_priv_trail_t {
    wgf_vec3_t edge[2]; /* in its own space */
    wgf_color_t start, end;
    wgf_alpha_mode_t mode;
    float life;
    float clock;   /* seconds; counted from 0 again once it has no samples */
    bool emitting;
    bool advanced; /* the clock moved since the last sample: a frame's first draw takes one */
    bool unbroken; /* the last sample was taken in the frame before: the next is joined to it */
    sample_t *samples; /* the oldest first */
    int count, capacity;
} wgf_gfx_priv_trail_t;

typedef wgf_gfx_priv_trail_vertex_t vertex_t;

typedef struct ribbon_t {
    float view_proj[16];
    int first, count;
    bool additive;
} ribbon_t;

static struct {
    bool ready;
    sg_shader shader;
    sg_pipeline pipelines[2], unmark; /* BLEND, ADD; and what takes the marks off */
    sg_buffer buffer;
    int buffer_capacity;
    vertex_t *vertices; /* the frame's, for all trails */
    int vertex_count, vertex_capacity;
    ribbon_t *ribbons;
    int ribbon_count, ribbon_capacity;
    wgf_actor_t *trails; /* every trail actor, to update */
    int trail_count, trail_capacity;
} tx;

static bool reserve(void **items, int *capacity, int count, size_t size, int initial)
{
    int more = *capacity > 0 ? *capacity : initial;
    void *grown;
    if (count <= *capacity) return true;
    while (more < count) more *= 2;
    grown = realloc(*items, size * (size_t)more);
    if (grown == NULL) {
        wgf_log_error("wgf_gfx_trail: out of memory");
        return false;
    }
    *items = grown;
    *capacity = more;
    return true;
}

static wgf_gfx_priv_trail_t *trail_at(wgf_actor_t actor, const char *caller)
{
    const wgf_gfx_priv_actor_t *actor_ptr = wgf_gfx_priv_actor_of_at(actor, caller);
    return actor_ptr != NULL && actor_ptr->type == WGF_ACTOR_KIND_TRAIL3D ? actor_ptr->as.trail : NULL;
}
#define TRAIL(actor) trail_at((actor), WGF_CORE_PRIV_CALLER)

/* ------------------------------------------------------------ the ribbon ---- */

static void update(float dt)
{
    int i, gone;
    for (i = 0; i < tx.trail_count; i++) {
        wgf_gfx_priv_trail_t *t = TRAIL(tx.trails[i]);
        if (t == NULL || (!t->emitting && t->count == 0) || wgf_gfx_priv_actor_is_stopped_in_tree(tx.trails[i])) {
            continue; /* nothing to do, or disabled or paused: it holds as it is, on its clock */
        }
        if (dt <= 0.0f) continue;
        if (t->advanced) t->unbroken = false; /* it wasn't drawn in the frame before */
        t->clock += dt;
        t->advanced = true;
        /* those past its life, but the last two of them: the ribbon's oldest end is past the last, and its
           curve there is by the one before, so it doesn't change shape as they go */
        for (gone = 0; gone + 2 < t->count && t->clock - t->samples[gone + 2].time >= t->life; gone++) {}
        if (t->count > 0 && t->clock - t->samples[t->count - 1].time >= t->life) gone = t->count;
        if (gone > 0) {
            t->count -= gone;
            memmove(t->samples, t->samples + gone, sizeof(sample_t) * (size_t)t->count);
        }
        if (t->count == 0) t->clock = 0.0f, t->unbroken = false;
        else t->samples[0].joined = false;
    }
}

/* The edge where it is drawn now, a sample more. */
static void take_sample(wgf_gfx_priv_trail_t *t, const wgf_mat4_t *world)
{
    sample_t *s;
    if (!t->emitting || !t->advanced) return;
    t->advanced = false;
    if (t->count == SAMPLES_MOST) memmove(t->samples, t->samples + 1, sizeof(sample_t) * (size_t)--t->count);
    if (!reserve((void **)&t->samples, &t->capacity, t->count + 1, sizeof(sample_t), 16)) return;
    s = &t->samples[t->count];
    s->end[0] = wgf_mat4_transform_point(*world, t->edge[0]);
    s->end[1] = wgf_mat4_transform_point(*world, t->edge[1]);
    s->time = t->clock;
    s->joined = t->unbroken && t->count > 0;
    t->count++;
    t->unbroken = true;
}

/* How fast one end of the edge went at sample `i`, by the curve through it and those it is joined to on
 * either side; at an end of the ribbon, by the parabola the first or last three are on. */
static wgf_vec3_t speed_at(const wgf_gfx_priv_trail_t *t, int i, int end)
{
    const sample_t *s = t->samples;
    const bool before = i > 0 && s[i].joined, after = i + 1 < t->count && s[i + 1].joined;
    int a = before ? i - 1 : i, b = after ? i + 1 : i, c;
    float da, db;
    wgf_vec3_t va, vb;
    if (!before && !after) return wgf_vec3_make(0, 0, 0);
    if (before && after) {
        da = s[i].time - s[a].time, db = s[b].time - s[i].time;
        va = wgf_vec3_scale(wgf_vec3_sub(s[i].end[end], s[a].end[end]), 1.0f / da);
        vb = wgf_vec3_scale(wgf_vec3_sub(s[b].end[end], s[i].end[end]), 1.0f / db);
        return wgf_vec3_scale(wgf_vec3_add(wgf_vec3_scale(va, db), wgf_vec3_scale(vb, da)), 1.0f / (da + db));
    }
    va = wgf_vec3_scale(wgf_vec3_sub(s[b].end[end], s[a].end[end]), 1.0f / (s[b].time - s[a].time));
    c = before ? a : b; /* its one neighbour, whose own speed is by its two where it has them */
    if (before ? (c > 0 && s[c].joined) : (c + 1 < t->count && s[c + 1].joined)) {
        return wgf_vec3_sub(wgf_vec3_scale(va, 2.0f), speed_at(t, c, end));
    }
    return va;
}

/* One end of the edge between samples `i` and `i + 1`, `u` of the way there (Hermite's cubic). */
static wgf_vec3_t between(const wgf_gfx_priv_trail_t *t, int i, int end, wgf_vec3_t from, wgf_vec3_t to, float u)
{
    const sample_t *a = &t->samples[i], *b = &t->samples[i + 1];
    const float dt = b->time - a->time, u2 = u * u, u3 = u2 * u;
    wgf_vec3_t at = wgf_vec3_scale(a->end[end], 2.0f * u3 - 3.0f * u2 + 1.0f);
    at = wgf_vec3_add(at, wgf_vec3_scale(b->end[end], 3.0f * u2 - 2.0f * u3));
    at = wgf_vec3_add(at, wgf_vec3_scale(from, (u3 - 2.0f * u2 + u) * dt));
    return wgf_vec3_add(at, wgf_vec3_scale(to, (u3 - u2) * dt));
}

/* The color of a part `age` old, 0..1 of its life. */
static void color_at(const wgf_gfx_priv_trail_t *t, float age, uint8_t out[4])
{
    const int from[4] = {wgf_color_get_red(t->start), wgf_color_get_green(t->start), wgf_color_get_blue(t->start),
                         wgf_color_get_alpha(t->start)};
    const int to[4] = {wgf_color_get_red(t->end), wgf_color_get_green(t->end), wgf_color_get_blue(t->end),
                       wgf_color_get_alpha(t->end)};
    int k;
    age = fminf(fmaxf(age, 0.0f), 1.0f);
    for (k = 0; k < 4; k++) out[k] = (uint8_t)((float)from[k] + (float)(to[k] - from[k]) * age + 0.5f);
}

static void put(vertex_t *v, wgf_vec3_t at, const uint8_t color[4])
{
    v->x = at.x, v->y = at.y, v->z = at.z;
    memcpy(v->color, color, sizeof(v->color));
}

/* The ribbon's triangles into the frame's vertices, the newest first, as the first at a pixel is what is
 * drawn there: how many. */
static int write_ribbon(const wgf_gfx_priv_trail_t *t)
{
    const int first = tx.vertex_count;
    int i, k, end;
    for (i = t->count - 2; i >= 0; i--) {
        const sample_t *a = &t->samples[i], *b = &t->samples[i + 1];
        const float dt = b->time - a->time, oldest = t->clock - t->life;
        wgf_vec3_t from[2], to[2], last[2], next[2];
        uint8_t last_color[4], next_color[4];
        float begin;
        int pieces;
        if (!b->joined || dt <= 0.0f || b->time <= oldest) continue;
        begin = a->time < oldest ? (oldest - a->time) / dt : 0.0f; /* the oldest piece, cut where its life ends */
        pieces = (int)ceilf(dt * PIECES_A_SECOND - 0.01f); /* the clock's rounding aside */
        pieces = pieces < 1 ? 1 : pieces > PIECES_MOST ? PIECES_MOST : pieces;
        if (!reserve((void **)&tx.vertices, &tx.vertex_capacity, tx.vertex_count + 6 * pieces, sizeof(vertex_t),
                     1024)) {
            break;
        }
        for (end = 0; end < 2; end++) {
            from[end] = speed_at(t, i, end);
            to[end] = speed_at(t, i + 1, end);
            last[end] = b->end[end];
        }
        color_at(t, (t->clock - b->time) / t->life, last_color);
        for (k = pieces - 1; k >= 0; k--) {
            const float u = begin + (1.0f - begin) * (float)k / (float)pieces;
            vertex_t *v = &tx.vertices[tx.vertex_count];
            for (end = 0; end < 2; end++) next[end] = between(t, i, end, from[end], to[end], u);
            color_at(t, (t->clock - a->time - u * dt) / t->life, next_color);
            put(&v[0], last[0], last_color), put(&v[1], last[1], last_color), put(&v[2], next[1], next_color);
            put(&v[3], last[0], last_color), put(&v[4], next[1], next_color), put(&v[5], next[0], next_color);
            tx.vertex_count += 6;
            memcpy(last, next, sizeof(last));
            memcpy(last_color, next_color, sizeof(last_color));
        }
    }
    return tx.vertex_count - first;
}

/* --------------------------------------------------------------- drawing ---- */

static void ensure_gpu(void)
{
    const sg_backend backend = sg_query_backend();
    sg_pipeline_desc desc;
    if (tx.ready) return;
    tx.shader = sg_make_shader(trail_shader_desc(backend == SG_BACKEND_DUMMY ? SG_BACKEND_GLCORE : backend));
    memset(&desc, 0, sizeof(desc));
    desc.shader = tx.shader;
    desc.layout.attrs[ATTR_trail_position].format = SG_VERTEXFORMAT_FLOAT3;
    desc.layout.attrs[ATTR_trail_tint].format = SG_VERTEXFORMAT_UBYTE4N;
    desc.depth.compare = SG_COMPAREFUNC_LESS_EQUAL;
    desc.colors[0].blend.enabled = true;
    desc.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
    desc.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    desc.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
    desc.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    desc.stencil.enabled = true;
    desc.stencil.front.compare = SG_COMPAREFUNC_NOT_EQUAL; /* not marked yet */
    desc.stencil.front.fail_op = desc.stencil.front.depth_fail_op = SG_STENCILOP_KEEP;
    desc.stencil.front.pass_op = SG_STENCILOP_REPLACE;
    desc.stencil.back = desc.stencil.front;
    desc.stencil.read_mask = desc.stencil.write_mask = desc.stencil.ref = MARK;
    desc.label = "wgf-trails";
    tx.pipelines[0] = sg_make_pipeline(&desc);
    desc.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE;
    desc.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE;
    tx.pipelines[1] = sg_make_pipeline(&desc);
    desc.colors[0].blend.enabled = false;
    desc.colors[0].write_mask = SG_COLORMASK_NONE;
    desc.stencil.front.compare = SG_COMPAREFUNC_ALWAYS;
    desc.stencil.back = desc.stencil.front;
    desc.stencil.ref = 0;
    tx.unmark = sg_make_pipeline(&desc);
    tx.ready = true;
}

/* A trail met by a 3D layer's draw: its edge read, and its ribbon recorded. -1 for none. */
static int record(wgf_actor_t actor, const wgf_mat4_t *world, const float view_proj[16], wgf_vec3_t axis_x,
                  wgf_vec3_t axis_y, const wgf_gfx_priv_layer3d_light_here_t *light, int *mode)
{
    wgf_gfx_priv_trail_t *t = trail_at(actor, NULL);
    ribbon_t *ribbon;
    int first = tx.vertex_count, count;
    (void)axis_x;
    (void)axis_y;
    (void)light; /* a ribbon is unlit */
    if (t == NULL) return -1;
    take_sample(t, world);
    if (t->count < 2) return -1;
    count = write_ribbon(t);
    if (count == 0 ||
        !reserve((void **)&tx.ribbons, &tx.ribbon_capacity, tx.ribbon_count + 1, sizeof(ribbon_t), 16)) {
        tx.vertex_count = first;
        return -1;
    }
    ensure_gpu();
    ribbon = &tx.ribbons[tx.ribbon_count];
    memcpy(ribbon->view_proj, view_proj, sizeof(ribbon->view_proj));
    ribbon->first = first;
    ribbon->count = count;
    ribbon->additive = t->mode == WGF_ALPHA_MODE_ADD;
    *mode = (int)t->mode;
    return tx.ribbon_count++;
}

static void flush(void)
{
    sg_write_buffer_desc write;
    if (tx.vertex_count == 0) return;
    if (tx.vertex_count > tx.buffer_capacity) {
        sg_buffer_desc desc;
        if (tx.buffer.id != SG_INVALID_ID) sg_destroy_buffer(tx.buffer);
        memset(&desc, 0, sizeof(desc));
        desc.size = sizeof(vertex_t) * (size_t)tx.vertex_capacity;
        desc.usage.vertex_buffer = true;
        desc.usage.write_transient = true;
        desc.label = "wgf-trails";
        tx.buffer = sg_make_buffer(&desc);
        tx.buffer_capacity = tx.vertex_capacity;
    }
    memset(&write, 0, sizeof(write));
    write.src.data.ptr = tx.vertices;
    write.src.data.size = sizeof(vertex_t) * (size_t)tx.vertex_count;
    write.dst.buffer = tx.buffer;
    sg_write_buffer_transient(&write);
}

static void draw(int index)
{
    const ribbon_t *ribbon;
    trail_params_t params;
    sg_bindings bind;
    int i;
    if (index < 0 || index >= tx.ribbon_count || tx.buffer.id == SG_INVALID_ID) return;
    ribbon = &tx.ribbons[index];
    memset(&bind, 0, sizeof(bind));
    bind.vertex_buffers[0] = tx.buffer;
    memcpy(params.view_proj, ribbon->view_proj, sizeof(params.view_proj));
    for (i = 0; i < 2; i++) {
        if (i == 1) sg_apply_pipeline(tx.unmark);
        else wgf_gfx_priv_fog_apply_pipeline(tx.pipelines[ribbon->additive ? 1 : 0], trail_shader_desc,
                                             ribbon->additive ? WGF_GFX_PRIV_FOG_TO_NOTHING
                                                              : WGF_GFX_PRIV_FOG_TO_COLOR);
        sg_apply_bindings(&bind);
        sg_apply_uniforms(UB_trail_params, &SG_RANGE(params));
        sg_draw(ribbon->first, ribbon->count, 1);
    }
}

static void end_frame(void)
{
    tx.ribbon_count = tx.vertex_count = 0;
}

const wgf_gfx_priv_trail_vertex_t *wgf_gfx_priv_trail_get_vertices(int *count)
{
    *count = tx.vertex_count;
    return tx.vertices;
}

/* -------------------------------------------------------------- the part ---- */

static void free_actor(wgf_actor_t actor, wgf_gfx_priv_actor_t *actor_ptr)
{
    int i;
    for (i = 0; i < tx.trail_count; i++) {
        if (tx.trails[i] != actor) continue;
        tx.trails[i] = tx.trails[--tx.trail_count];
        break;
    }
    if (actor_ptr->as.trail != NULL) free(actor_ptr->as.trail->samples);
    free(actor_ptr->as.trail);
    actor_ptr->as.trail = NULL;
}

static void stop(void)
{
    if (tx.ready) { /* sokol_gfx is still up: gfx stops its parts first */
        if (tx.buffer.id != SG_INVALID_ID) sg_destroy_buffer(tx.buffer);
        sg_destroy_pipeline(tx.pipelines[0]);
        sg_destroy_pipeline(tx.pipelines[1]);
        sg_destroy_pipeline(tx.unmark);
        sg_destroy_shader(tx.shader);
    }
    wgf_gfx_priv_set_self_drawn(WGF_ACTOR_KIND_TRAIL3D, NULL);
    free(tx.vertices);
    free(tx.ribbons);
    free(tx.trails); /* the trails themselves go with the actors */
    memset(&tx, 0, sizeof(tx));
}

static const wgf_gfx_priv_self_drawn_t self_drawn = {record, draw};
static const wgf_gfx_priv_actor_kind_t kind = {free_actor, NULL, NULL, NULL, NULL, NULL, NULL};
static wgf_core_priv_part_t part = {.name = "trails",
                                    .layer = WGF_CORE_PRIV_PART_LAYER_GFX,
                                    .order = WGF_CORE_PRIV_PART_TRAILS,
                                    .update = update,
                                    .flush = flush,
                                    .end_frame = end_frame,
                                    .stop = stop};
static bool enabled;

wgf_actor_t wgf_trail3d_create(void)
{
    static bool logged;
    wgf_gfx_priv_trail_t *t;
    wgf_gfx_priv_actor_t *actor_ptr;
    wgf_actor_t actor;
    if (!enabled) {
        if (!logged) wgf_log_error("wgf_trail3d_create: trails aren't enabled (wgf_app_enable_trails)");
        logged = true;
        return 0;
    }
    t = (wgf_gfx_priv_trail_t *)calloc(1, sizeof(*t));
    if (t == NULL || !reserve((void **)&tx.trails, &tx.trail_capacity, tx.trail_count + 1, sizeof(wgf_actor_t), 16)) {
        free(t);
        return 0;
    }
    wgf_core_priv_part_install(&part);
    wgf_gfx_priv_set_self_drawn(WGF_ACTOR_KIND_TRAIL3D, &self_drawn);
    wgf_gfx_priv_actor_set_kind(WGF_ACTOR_KIND_TRAIL3D, &kind);
    actor = wgf_gfx_priv_actor_create(WGF_ACTOR_KIND_TRAIL3D);
    actor_ptr = wgf_gfx_priv_actor_of(actor);
    if (actor_ptr == NULL) {
        free(t);
        return 0;
    }
    t->edge[1] = wgf_vec3_make(0, 1, 0);
    t->life = 0.2f;
    t->start = wgf_color_make(255, 255, 255, 255);
    t->end = wgf_color_make(255, 255, 255, 0);
    t->mode = WGF_ALPHA_MODE_ADD;
    actor_ptr->as.trail = t;
    tx.trails[tx.trail_count++] = actor;
    return actor;
}

/* ------------------------------------------------------ the public calls ---- */

bool wgf_trail3d_set_edge(wgf_actor_t trail, float start_x, float start_y, float start_z, float end_x, float end_y,
                          float end_z)
{
    wgf_gfx_priv_trail_t *t = TRAIL(trail);
    if (t == NULL || !isfinite(start_x) || !isfinite(start_y) || !isfinite(start_z) || !isfinite(end_x) ||
        !isfinite(end_y) || !isfinite(end_z)) {
        return false;
    }
    t->edge[0] = wgf_vec3_make(start_x, start_y, start_z);
    t->edge[1] = wgf_vec3_make(end_x, end_y, end_z);
    return true;
}

wgf_vec3_t wgf_trail3d_get_edge_start(wgf_actor_t trail)
{
    const wgf_gfx_priv_trail_t *t = TRAIL(trail);
    return t != NULL ? t->edge[0] : wgf_vec3_make(0, 0, 0);
}

wgf_vec3_t wgf_trail3d_get_edge_end(wgf_actor_t trail)
{
    const wgf_gfx_priv_trail_t *t = TRAIL(trail);
    return t != NULL ? t->edge[1] : wgf_vec3_make(0, 0, 0);
}

bool wgf_trail3d_set_emitting(wgf_actor_t trail, bool emitting)
{
    wgf_gfx_priv_trail_t *t = TRAIL(trail);
    if (t == NULL) return false;
    if (emitting && !t->emitting) t->unbroken = false;
    t->emitting = emitting;
    return true;
}

bool wgf_trail3d_is_emitting(wgf_actor_t trail)
{
    const wgf_gfx_priv_trail_t *t = TRAIL(trail);
    return t != NULL && t->emitting;
}

bool wgf_trail3d_set_life(wgf_actor_t trail, float seconds)
{
    wgf_gfx_priv_trail_t *t = TRAIL(trail);
    if (t == NULL || !(seconds > 0.0f) || !isfinite(seconds)) return false;
    t->life = seconds;
    return true;
}

float wgf_trail3d_get_life(wgf_actor_t trail)
{
    const wgf_gfx_priv_trail_t *t = TRAIL(trail);
    return t != NULL ? t->life : 0.0f;
}

bool wgf_trail3d_set_color(wgf_actor_t trail, wgf_color_t start, wgf_color_t end)
{
    wgf_gfx_priv_trail_t *t = TRAIL(trail);
    if (t == NULL) return false;
    t->start = start;
    t->end = end;
    return true;
}

wgf_color_t wgf_trail3d_get_start_color(wgf_actor_t trail)
{
    const wgf_gfx_priv_trail_t *t = TRAIL(trail);
    return t != NULL ? t->start : 0;
}

wgf_color_t wgf_trail3d_get_end_color(wgf_actor_t trail)
{
    const wgf_gfx_priv_trail_t *t = TRAIL(trail);
    return t != NULL ? t->end : 0;
}

bool wgf_trail3d_set_alpha_mode(wgf_actor_t trail, wgf_alpha_mode_t mode)
{
    wgf_gfx_priv_trail_t *t = TRAIL(trail);
    if (t == NULL || (mode != WGF_ALPHA_MODE_ADD && mode != WGF_ALPHA_MODE_BLEND)) return false;
    t->mode = mode;
    return true;
}

wgf_alpha_mode_t wgf_trail3d_get_alpha_mode(wgf_actor_t trail)
{
    const wgf_gfx_priv_trail_t *t = TRAIL(trail);
    return t != NULL ? t->mode : WGF_ALPHA_MODE_OPAQUE;
}

bool wgf_trail3d_clear(wgf_actor_t trail)
{
    wgf_gfx_priv_trail_t *t = TRAIL(trail);
    if (t == NULL) return false;
    t->count = 0;
    t->clock = 0.0f;
    t->unbroken = false;
    return true;
}

/* ----------------------------------------------------- a scene file's line ---- */

static void apply(wgf_actor_t trail, const char *key, const double *n, const wgf_color_t *colors, bool truth)
{
    wgf_gfx_priv_trail_t *t = TRAIL(trail);
    if (t == NULL) return;
    if (strcmp(key, "edge_start") == 0) t->edge[0] = wgf_vec3_make((float)n[0], (float)n[1], (float)n[2]);
    else if (strcmp(key, "edge_end") == 0) t->edge[1] = wgf_vec3_make((float)n[0], (float)n[1], (float)n[2]);
    else if (strcmp(key, "emitting") == 0) wgf_trail3d_set_emitting(trail, truth);
    else if (strcmp(key, "life") == 0) wgf_trail3d_set_life(trail, (float)n[0]);
    else if (strcmp(key, "color") == 0) wgf_trail3d_set_color(trail, colors[0], colors[1]);
    else if (strcmp(key, "alpha") == 0) wgf_trail3d_set_alpha_mode(trail, (wgf_alpha_mode_t)(int)n[0]);
}

static const char *line(wgf_actor_t trail)
{
    static char text[256];
    const wgf_gfx_priv_trail_t *t = TRAIL(trail);
    text[0] = '\0';
    if (t != NULL) {
        wgf_core_priv_format(text, sizeof(text),
                             "trail3d edge_start=%.9g,%.9g,%.9g edge_end=%.9g,%.9g,%.9g emitting=%s life=%.9g "
                             "color=#%08X,#%08X alpha=%s",
                             (double)t->edge[0].x, (double)t->edge[0].y, (double)t->edge[0].z, (double)t->edge[1].x,
                             (double)t->edge[1].y, (double)t->edge[1].z, t->emitting ? "true" : "false",
                             (double)t->life, (unsigned)t->start, (unsigned)t->end,
                             t->mode == WGF_ALPHA_MODE_ADD ? "add" : "blend");
    }
    return text;
}

static const wgf_gfx_priv_trail3d_scene_file_t scene_file = {wgf_trail3d_create, apply, line};

void wgf_gfx_priv_enable_trails(void)
{
    enabled = true;
    wgf_gfx_priv_set_trail3d_scene_file(&scene_file);
}
