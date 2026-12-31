#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

/* where it runs, in its JSON line: a page or a native application */
#ifdef __EMSCRIPTEN__
#define TARGET "page"
#else
#define TARGET "native"
#endif

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_camera3d.h"
#include "wgf_light.h"
#include "wgf_log.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_layer3d.h"
#include "wgf_time.h"
#include "wgf_window.h"

/* The animated robots: raylib's models_animation, many at once, as helix measures it (../helix's
 * tools/speed/README.md, "robots"), so libwgf's rows read beside helix-raylib's, raylib C's,
 * three.js's, and Godot's. 1280 x 720, robot.glb (Quaternius's, raylib's example model;
 * examples/assets/CREDITS.md), `count` robots in a grid of ceil(sqrt(count)) columns 4 apart,
 * the camera at (0, 0.9w, 0.9w) looking at (0, 1.5, 0) with a 45 degree field of view (w the
 * columns times 4), each posed at frame (frame + 1 + i * 5) % frameCount of the file's first
 * animation, its frames taken at 60 a second as raylib samples a glTF's, drawn unlit. Skinned
 * on the GPU (wgf_model.h).
 *
 * Options, from the page's query (natively --count=N and so on): count=N (default 50), and
 * culling=0 to draw every robot without the layer's frustum culling (wgf_layer3d_set_culling),
 * as a renderer that doesn't cull draws them: here every robot is in view, so culling only
 * costs. It draws 120 frames to warm up once the file is READY, then times 600 frame to
 * frame, prints helix's JSON line (mean_ms, median_ms, p95_ms), and logs "robots: done".
 *
 * The robots alone would tune the renderer to them: rigid parts, drawn unlit. So it has a second
 * case, a lit crowd, which is not helix's: model=woman draws Quaternius's woman (smoothly
 * skinned, organic; examples/assets/CREDITS.md) running instead; lit=1 keeps the file's own
 * materials (PBR) under a sun and a dim ambient, on a floor; shadows=1 has the sun cast, the
 * floor and the models receiving. With shadows: shadow_filter=0, 1, or 2 its edge filter
 * (wgf_light_shadow_filter_t; default 1, libwgf's), shadow_map=N its map's size (default 2048),
 * and receive=0 the models casting without receiving, which leaves the depth pass alone. Its
 * JSON line names the case ("case":"woman lit shadows") and the filter. */

#define WIDTH 1280
#define HEIGHT 720
#define WARMUP 120
#define TIMED 600
#define FPS 60.0f

static struct {
    wgf_actor_t layer, camera, *robots;
    int count, frame_count, frame, ndeltas;
    bool culling, woman, lit, shadows;
    int filter, map_size;
    bool receive;
    bool started, done;
    double last, deltas[WARMUP + TIMED];
} r;

static double now_ms(void)
{
#ifdef __EMSCRIPTEN__
    return emscripten_get_now();
#else
    return wgf_time_get_seconds() * 1000.0; /* monotonic; timespec_get isn't on Android before API 29 */
#endif
}

static int compare(const void *x, const void *y)
{
    const double a = *(const double *)x, c = *(const double *)y;
    return a < c ? -1 : a > c ? 1 : 0;
}

/* Every material of the models at and under `actor` drawn unlit, as raylib's example draws. */
static void unlit(wgf_actor_t actor, int depth)
{
    int i, n;
    if (depth > 64) return;
    if (wgf_actor_get_kind(actor) == WGF_ACTOR_KIND_MODEL) {
        const wgf_mesh_t mesh = wgf_model_get_mesh(actor);
        for (i = 0; i < wgf_mesh_get_material_count(mesh); i++) {
            wgf_material_set_shading(wgf_mesh_get_material(mesh, i), WGF_MATERIAL_SHADING_UNLIT);
        }
    }
    n = wgf_actor_get_child_count(actor);
    for (i = 0; i < n; i++) unlit(wgf_actor_get_child(actor, i), depth + 1);
}

static void init(void *user)
{
    const int columns = (int)ceilf(sqrtf((float)r.count));
    const float w = (float)columns * 4.0f;
    wgf_mesh_t mesh;
    int i;
    (void)user;
    wgf_asset_set_host("../assets"); /* the examples' files: one level above every application */
    wgf_render_set_clear_color(r.lit ? 0x8C9AAEFFu : 0xF5F5F5FFu);
    r.layer = wgf_layer3d_create();
    r.camera = wgf_camera3d_create();
    wgf_camera3d_set_fov(r.camera, 45.0f * 3.14159265f / 180.0f);
    wgf_actor_set_position(r.camera, 0.0f, 0.9f * w, 0.9f * w);
    wgf_actor_look_at(r.camera, 0.0f, 1.5f, 0.0f, 0.0f, 1.0f, 0.0f);
    wgf_actor_set_parent(r.camera, r.layer);
    wgf_layer3d_set_camera(r.layer, r.camera);
    if (r.lit) {
        const wgf_actor_t sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
        const wgf_mesh_t plane = wgf_mesh_create_plane(w + 8.0f, w + 8.0f, 0);
        const wgf_material_t ground = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
        wgf_actor_t floor;
        wgf_light_set_intensity(sun, 3.0f);
        wgf_light_set_shadow_casting(sun, r.shadows);
        wgf_light_set_shadow_filter(sun, (wgf_light_shadow_filter_t)r.filter);
        wgf_light_set_shadow_map_size(sun, r.map_size);
        wgf_light_set_shadow_distance(sun, 2.0f * w);
        wgf_actor_look_at(sun, -0.5f, -1.0f, -0.4f, 0.0f, 1.0f, 0.0f);
        wgf_actor_set_parent(sun, r.layer);
        wgf_layer3d_set_ambient(r.layer, 0xA0B4DCFFu, 0.35f);
        wgf_material_set_vec4(ground, "base_color", 0.45f, 0.47f, 0.5f, 1.0f);
        wgf_material_set_float(ground, "roughness", 0.9f);
        floor = wgf_model_create(plane);
        wgf_model_set_material(floor, -1, ground);
        wgf_model_set_shadow_receiving(floor, r.receive);
        wgf_actor_set_parent(floor, r.layer);
        wgf_resource_release(plane);
        wgf_resource_release(ground);
    } else {
        wgf_layer3d_set_ambient(r.layer, 0xFFFFFFFFu, 1.0f);
    }
    wgf_layer3d_set_culling(r.layer, r.culling);
    mesh = wgf_mesh_create(r.woman ? "models/woman_casual/woman_casual.glb" : "models/robot.glb");
    r.robots = (wgf_actor_t *)calloc((size_t)r.count, sizeof(wgf_actor_t));
    for (i = 0; r.robots != NULL && i < r.count; i++) {
        r.robots[i] = wgf_model_create(mesh);
        wgf_actor_set_position(r.robots[i], ((float)(i % columns) - (float)(columns - 1) * 0.5f) * 4.0f, 0.0f,
                               ((float)(i / columns) - (float)(columns - 1) * 0.5f) * 4.0f);
        wgf_actor_set_parent(r.robots[i], r.layer);
        wgf_model_set_shadow_receiving(r.robots[i], r.receive);
    }
    wgf_resource_release(mesh);
}

static void finish(void)
{
    r.done = true;
    wgf_log_message(WGF_LOG_LEVEL_INFO, "robots: done");
    if (wgf_app_can_quit()) wgf_app_quit();
}

static void frame(void *user)
{
    const double now = now_ms();
    int i;
    (void)user;
    if (r.done || r.robots == NULL) return;
    if (!r.started) {
        if (wgf_model_get_animation_count(r.robots[0]) == 0) return; /* the file still loading */
        const int clip = r.woman ? wgf_model_find_animation(r.robots[0], "Run") : 0;
        r.frame_count = (int)ceilf(wgf_model_get_animation_duration(r.robots[0], clip < 0 ? 0 : clip) * FPS);
        if (r.frame_count < 1) r.frame_count = 1;
        for (i = 0; i < r.count; i++) {
            wgf_model_play_animation(r.robots[i], clip < 0 ? 0 : clip, 0.0f, true);
            wgf_model_pause_animation(r.robots[i]); /* posed by frame, below, as raylib's */
        }
        if (!r.lit) unlit(r.robots[0], 0);
        r.started = true;
        r.last = now;
    } else if (r.ndeltas < WARMUP + TIMED) {
        r.deltas[r.ndeltas++] = now - r.last;
    }
    r.last = now;
    for (i = 0; i < r.count; i++) {
        wgf_model_set_animation_time(r.robots[i], (float)((r.frame + 1 + i * 5) % r.frame_count) / FPS);
    }
    r.frame++;
    wgf_layer3d_draw(r.layer);
    if (r.ndeltas == WARMUP + TIMED) {
        static double sorted[TIMED];
        double sum = 0, mean;
        memcpy(sorted, r.deltas + WARMUP, sizeof(sorted));
        for (i = 0; i < TIMED; i++) sum += sorted[i];
        qsort(sorted, TIMED, sizeof(double), compare);
        mean = sum / TIMED;
        printf("{\"contender\":\"libwgf\",\"target\":\"" TARGET "\",\"mode\":\"count\",\"case\":\"%s%s%s\","
               "\"shadow_filter\":%d,\"count\":%d,\"mean_ms\":%.6f,\"median_ms\":%.6f,\"p95_ms\":%.6f,\"fps\":%.3f}\n",
               r.woman ? "woman" : "robot", r.lit ? " lit" : "", r.shadows ? " shadows" : "", r.filter, r.count,
               mean, sorted[TIMED / 2], sorted[TIMED * 95 / 100], 1000.0 / mean);
        fflush(stdout);
        finish();
    }
}

int main(void)
{
    r.count = wgf_app_get_option_int("count", 50);
    r.culling = wgf_app_get_option_int("culling", 1) != 0;
    r.woman = strcmp(wgf_app_get_option("model"), "woman") == 0;
    r.shadows = wgf_app_get_option_int("shadows", 0) != 0;
    r.lit = r.shadows || wgf_app_get_option_int("lit", 0) != 0;
    r.filter = wgf_app_get_option_int("shadow_filter", WGF_LIGHT_SHADOW_FILTER_SOFT);
    r.map_size = wgf_app_get_option_int("shadow_map", 2048);
    r.receive = wgf_app_get_option_int("receive", 1) != 0;
    if (r.count < 1) r.count = 1;
    wgf_window_set_title("libwgf robots");
    wgf_window_set_size(WIDTH, HEIGHT);
    wgf_window_set_flags(WGF_WINDOW_FLAG_VSYNC_OFF);
    wgf_window_set_max_dpi_scale(1);
    wgf_app_enable_gltf();
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
