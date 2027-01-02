#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __EMSCRIPTEN__
#include <GLES3/gl3.h>
#include <emscripten.h>
#include "wgf_web_canvas.h"
#else
#include <GL/gl.h>
#endif

#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_decal3d.h"
#include "wgf_draw.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_light_volume.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_shader.h"
#include "wgf_texture.h"
#include "wgf_time.h"
#include "wgf_window.h"

/* A layer's lights read by the pixel, in a window (tools/run_in_xvfb.py, OpenGL on a virtual display), its pixels read
 * back: where no more than 8 lights reach anything it is as it is per model, by every kind of shader, light, shadow,
 * and camera; where more do, a light doesn't end at a model's border; and a model's own limits and layers hold. */

#define WIDTH 320
#define HEIGHT 240
#define LAMPS 20

static int failures, frames;
static wgf_actor_t layer, camera, halves[2], ball, box, lamps[LAMPS], volume, decal;
static wgf_material_t plain, mapped, cut, custom, bands;
static wgf_shader_t lit_shader, bands_shader;
static wgf_texture_t target;
static unsigned char by_model[WIDTH * HEIGHT * 4], by_pixel[WIDTH * HEIGHT * 4];

static void expect(int ok, const char *what)
{
    if (ok) return;
    printf("FAIL: %s\n", what);
    failures++;
}

static void draw_target(wgf_layer3d_lighting_t lighting, unsigned char *out)
{
    wgf_layer3d_set_lighting(layer, lighting);
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();
    wgf_gfx_priv_begin_frame();
    wgf_render_begin_target(target);
    wgf_layer3d_draw(layer);
    wgf_render_end_target();
    wgf_draw_texture(target, 0, 0, WIDTH, HEIGHT, WGF_COLOR_WHITE);
    wgf_gfx_priv_end_frame();
    expect(glGetError() == GL_NO_ERROR, "no GL error"); /* a page's draw that is refused */
    glReadPixels(0, 0, WIDTH, HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, out);
}

static void draw(wgf_layer3d_lighting_t lighting, unsigned char *out)
{
#ifdef __EMSCRIPTEN__
    draw_target(lighting, out); /* a page's shaders are built at once for a target alone */
    return;
#endif
    expect(wgf_layer3d_set_lighting(layer, lighting), "a lighting is set");
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    wgf_gfx_priv_end_frame();
    expect(glGetError() == GL_NO_ERROR, "no GL error"); /* a page's draw that is refused */
    glReadPixels(0, 0, WIDTH, HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, out);
}

static const unsigned char *at(const unsigned char *of, float x, float y, float z)
{
    const wgf_vec3_t point = wgf_camera3d_world_to_screen(camera, x, y, z);
    int px = (int)point.x, py = HEIGHT - 1 - (int)point.y;
    px = px < 0 ? 0 : (px >= WIDTH ? WIDTH - 1 : px);
    py = py < 0 ? 0 : (py >= HEIGHT ? HEIGHT - 1 : py);
    return &of[(py * WIDTH + px) * 4];
}

/* How many pixels are further apart than `by` in a channel, and how many are lit. */
static int apart(const unsigned char *a, const unsigned char *b, int by, int *lit, int *worst)
{
    int i, k, count = 0;
    *lit = *worst = 0;
    for (i = 0; i < WIDTH * HEIGHT; i++) {
        int most = 0, bright = 0;
        for (k = 0; k < 3; k++) {
            const int d = abs(a[i * 4 + k] - b[i * 4 + k]);
            if (d > most) most = d;
            if (a[i * 4 + k] > bright) bright = a[i * 4 + k];
        }
        count += most > by;
        *lit += bright > 30;
        if (most > *worst) *worst = most;
    }
    return count;
}

/* Lit both ways: no more than `most` pixels further apart than 3 of 255. */
static void alike(const char *what, int most)
{
    int lit, worst, count;
    draw(WGF_LAYER3D_LIGHTING_PER_MODEL, by_model);
    draw(WGF_LAYER3D_LIGHTING_PER_PIXEL, by_pixel);
    count = apart(by_model, by_pixel, 3, &lit, &worst);
    printf("%s: %d pixels apart, %d at most, %d lit\n", what, count, worst, lit);
    if (count <= most && lit > 15000) return;
    printf("FAIL: %s\n", what);
    failures++;
}

static void use(wgf_material_t material)
{
    int i;
    for (i = 0; i < 2; i++) wgf_model_set_material(halves[i], 0, material);
    wgf_model_set_material(ball, 0, material);
}

/* Lamp `i` as it is at first: a point of a third of its highlight or all of it, or none. */
static void reset_lamp(int i)
{
    static const wgf_color_t colors[3] = {0xFFB060FFu, 0x60FF80FFu, 0x7080FFFFu};
    wgf_light_set_color(lamps[i], colors[i % 3]);
    wgf_light_set_intensity(lamps[i], 5);
    wgf_light_set_range(lamps[i], 9);
    wgf_light_set_specular(lamps[i], (float)(i % 3) * 0.5f);
    wgf_light_set_shadow_casting(lamps[i], false);
    wgf_light_set_shadow_filter(lamps[i], WGF_LIGHT_SHADOW_FILTER_SOFT);
    wgf_light_set_light_mask(lamps[i], 1);
    wgf_light_set_priority(lamps[i], 0);
    wgf_actor_set_position(lamps[i], cosf((float)i * 2.1f) * 2.6f, 1.5f + 0.1f * (float)i,
                           sinf((float)i * 2.1f) * 2.2f);
}

static void show_lamps(int count)
{
    int i;
    for (i = 0; i < LAMPS; i++) wgf_actor_set_visible(lamps[i], i < count);
}

/* Lamp `i` another kind of light: a new one in its place. */
static void replace_lamp(int i, wgf_light_type_t type)
{
    wgf_actor_destroy(lamps[i], WGF_ACTOR_DESTROY_CHILDREN);
    lamps[i] = wgf_light_create(type);
    wgf_actor_set_parent(lamps[i], layer);
    reset_lamp(i);
    if (type == WGF_LIGHT_TYPE_DIRECTIONAL) wgf_light_set_intensity(lamps[i], 1);
    if (type == WGF_LIGHT_TYPE_SPOT) {
        wgf_light_set_intensity(lamps[i], 25);
        wgf_light_set_spot_cone(lamps[i], 0.35f, 0.6f);
        wgf_actor_set_position(lamps[i], 2, 4, 1.5f);
    } else if (type == WGF_LIGHT_TYPE_DIRECTIONAL) {
        wgf_actor_set_position(lamps[i], 2, 4, 1.5f);
    }
    if (type != WGF_LIGHT_TYPE_POINT) wgf_actor_look_at(lamps[i], 0, 0, 0, 0, 1, 0);
}

static void test_shaders(void)
{
    static const char *const names[5] = {"plain", "maps", "alpha test", "a custom shader", "one that reads lights"};
    const wgf_material_t materials[5] = {plain, mapped, cut, custom, bands};
    int i, pass;
    char what[96];
    show_lamps(7);
    for (pass = 0; pass < 4; pass++) { /* alone; with a shadow; in fog; with both */
        wgf_light_set_shadow_casting(lamps[2], (pass & 1) != 0);
        wgf_layer3d_set_exponential_fog(layer, WGF_COLOR_BLUE, 0.05f);
        wgf_layer3d_set_exponential_fog_enabled(layer, (pass & 2) != 0);
        for (i = 0; i < 5; i++) {
            use(materials[i]);
            snprintf(what, sizeof(what), "%s%s%s", names[i], (pass & 1) != 0 ? ", a shadow" : "",
                     (pass & 2) != 0 ? ", fog" : "");
            alike(what, 0);
        }
    }
    wgf_layer3d_set_exponential_fog_enabled(layer, false);
    wgf_light_set_shadow_casting(lamps[2], false);
    wgf_actor_set_visible(decal, true);
    use(plain);
    alike("a decal", 0);
    use(mapped);
    alike("a decal on maps", 0);
    wgf_actor_set_visible(decal, false);
    use(plain);
}

static void test_lights(void)
{
    static const char *const filters[3] = {"hard", "soft", "softer"};
    static const char *const kinds[3] = {"a sun", "a point", "a spot"};
    static const wgf_light_type_t types[3] = {WGF_LIGHT_TYPE_DIRECTIONAL, WGF_LIGHT_TYPE_POINT, WGF_LIGHT_TYPE_SPOT};
    char what[96];
    int kind, filter, custom_too;
    show_lamps(4);
    for (kind = 0; kind < 3; kind++) {
        replace_lamp(0, types[kind]);
        snprintf(what, sizeof(what), "%s", kinds[kind]);
        alike(what, 0);
        wgf_light_set_shadow_casting(lamps[0], true);
        for (filter = 0; filter < 3; filter++) {
            wgf_light_set_shadow_filter(lamps[0], (wgf_light_shadow_filter_t)filter);
            for (custom_too = 0; custom_too < 3; custom_too++) {
                use(custom_too == 2 ? bands : custom_too == 1 ? custom : plain);
                snprintf(what, sizeof(what), "%s's %s shadow%s", kinds[kind], filters[filter],
                         custom_too == 2 ? ", read by a shader" : custom_too == 1 ? ", by a custom shader" : "");
                /* a softer spot's bias grows with its distance, as its other filters' do, and per model it doesn't */
                alike(what, kind == 2 ? 80 : 12);
            }
        }
        use(plain);
    }
    replace_lamp(1, WGF_LIGHT_TYPE_DIRECTIONAL);
    wgf_light_set_shadow_casting(lamps[0], true);
    wgf_light_set_shadow_casting(lamps[1], true);
    wgf_light_set_shadow_casting(lamps[2], true);
    alike("a sun, a spot, and a point that cast", 80);
    wgf_light_set_shadow_color(lamps[1], 0x4060A0FFu);
    wgf_light_set_shadow_strength(lamps[1], 0.6f);
    alike("a tinted shadow", 80);
    replace_lamp(0, WGF_LIGHT_TYPE_POINT);
    replace_lamp(1, WGF_LIGHT_TYPE_POINT);
    reset_lamp(2);
    wgf_light_set_range(lamps[0], 0);
    wgf_light_set_range(lamps[3], 1.5f);
    alike("a point without a range, and a short one", 0);
    reset_lamp(0);
    reset_lamp(3);
}

static void test_views(void)
{
    int lit, worst, count;
    show_lamps(7);
    wgf_light_set_shadow_casting(lamps[1], true);
    wgf_actor_set_position(camera, 0.3f, 0.5f, 1.5f); /* among the lamps, the floor under its near side */
    wgf_actor_look_at(camera, -2, 0, -1, 0, 1, 0);
    alike("from among them", 4);
    wgf_actor_set_position(camera, 0, 6, 6);
    wgf_actor_look_at(camera, 0, 0, 0, 0, 1, 0);
    wgf_camera3d_set_orthographic(camera, true);
    wgf_camera3d_set_ortho_height(camera, 7);
    alike("an orthographic camera", 4);
    wgf_camera3d_set_orthographic(camera, false);
    draw_target(WGF_LAYER3D_LIGHTING_PER_MODEL, by_model); /* which is drawn into upside down */
    draw_target(WGF_LAYER3D_LIGHTING_PER_PIXEL, by_pixel);
    count = apart(by_model, by_pixel, 3, &lit, &worst);
    printf("a target: %d pixels apart, %d at most, %d lit\n", count, worst, lit);
    expect(count <= 4 && lit > 10000, "a target");
    wgf_light_set_shadow_casting(lamps[1], false);
}

static void test_volume(void)
{
    int i;
    show_lamps(7);
    for (i = 0; i < 3; i++) wgf_light_set_baked(lamps[i], true);
    wgf_actor_set_visible(volume, true);
    expect(wgf_light_volume_bake(volume), "a bake");
    alike("a light volume", 0);
    use(custom);
    alike("a light volume, by a custom shader", 0);
    wgf_layer3d_set_exponential_fog_enabled(layer, true);
    alike("a light volume, by a custom shader in fog", 0);
    use(plain);
    alike("a light volume in fog", 0);
    wgf_layer3d_set_exponential_fog_enabled(layer, false);
    wgf_actor_destroy(volume, WGF_ACTOR_DESTROY_CHILDREN);
    for (i = 0; i < 3; i++) wgf_light_set_baked(lamps[i], false);
}

/* The most that two pixels across the line where the floor's halves meet are apart. */
static int seam(const unsigned char *of)
{
    int worst = 0, i, k;
    for (i = 0; i < 24; i++) {
        const float z = -3.4f + 6.8f * (float)i / 23.0f;
        const unsigned char *a = at(of, -0.06f, 0, z), *b = at(of, 0.06f, 0, z);
        for (k = 0; k < 3; k++) {
            if (abs(a[k] - b[k]) > worst) worst = abs(a[k] - b[k]);
        }
    }
    return worst;
}

/* 20 lamps on a floor in halves: per model each half has its own 8, and a line between them. */
static void test_many(void)
{
    int i, model, pixel;
    show_lamps(LAMPS);
    wgf_actor_set_visible(ball, false);
    wgf_actor_set_visible(box, false);
    for (i = 0; i < LAMPS; i++) {
        wgf_light_set_range(lamps[i], 1.9f);
        wgf_light_set_intensity(lamps[i], 2);
        wgf_actor_set_position(lamps[i], -3.2f + 1.6f * (float)(i % 5), 0.7f, -2.7f + 1.8f * (float)(i / 5));
    }
    draw(WGF_LAYER3D_LIGHTING_PER_MODEL, by_model);
    draw(WGF_LAYER3D_LIGHTING_PER_PIXEL, by_pixel);
    model = seam(by_model);
    pixel = seam(by_pixel);
    printf("across the halves: %d per model, %d per pixel\n", model, pixel);
    expect(model > 20 && pixel <= 5, "a light doesn't end where the halves meet");
    for (i = 0; i < LAMPS; i++) {
        const float x = -3.2f + 1.6f * (float)(i % 5), z = -2.7f + 1.8f * (float)(i / 5);
        const unsigned char *under = at(by_pixel, x, 0, z);
        if (under[0] + under[1] + under[2] > 150) continue;
        printf("FAIL: lamp %d doesn't light what is under it\n", i);
        failures++;
    }
}

/* 12 lamps that cast, each past a post of its own: every one is shadowed, though a model has room for 8. */
static void test_casters(void)
{
    wgf_actor_t posts[12];
    int i, dark = 0;
    show_lamps(12);
    for (i = 0; i < 12; i++) {
        const float x = -3.0f + 2.0f * (float)(i % 4), z = -2.4f + 2.0f * (float)(i / 4);
        reset_lamp(i);
        wgf_light_set_range(lamps[i], 1.6f);
        wgf_light_set_intensity(lamps[i], 3);
        wgf_light_set_shadow_casting(lamps[i], true);
        wgf_actor_set_position(lamps[i], x, 0.6f, z);
        posts[i] = wgf_model_create(wgf_mesh_create_cube(0.15f, 0.6f, 0.5f));
        wgf_actor_set_position(posts[i], x + 0.4f, 0.3f, z);
        wgf_actor_set_parent(posts[i], layer);
    }
    draw(WGF_LAYER3D_LIGHTING_PER_PIXEL, by_pixel);
    draw(WGF_LAYER3D_LIGHTING_PER_PIXEL, by_pixel);
    for (i = 0; i < 12; i++) {
        const float x = -3.0f + 2.0f * (float)(i % 4), z = -2.4f + 2.0f * (float)(i / 4);
        const unsigned char *lit = at(by_pixel, x - 0.75f, 0, z), *behind = at(by_pixel, x + 0.75f, 0, z);
        const int a = lit[0] + lit[1] + lit[2], b = behind[0] + behind[1] + behind[2];
        dark += a > 60 && b < a / 2; /* the next lamp lights it a little */
        if (a <= 60 || b >= a / 2) printf("  lamp %d: %d before its post, %d behind it\n", i, a, b);
    }
    expect(dark == 12, "12 lamps are each shadowed");
    for (i = 0; i < 2; i++) wgf_model_set_max_shadows(halves[i], 0);
    draw(WGF_LAYER3D_LIGHTING_PER_PIXEL, by_pixel);
    {
        const unsigned char *behind = at(by_pixel, -3.0f + 0.75f, 0, -2.4f);
        expect(behind[0] + behind[1] + behind[2] > 60, "a floor that no light may shadow isn't");
    }
    for (i = 0; i < 2; i++) wgf_model_set_max_shadows(halves[i], 4);
    for (i = 0; i < 12; i++) {
        wgf_actor_destroy(posts[i], WGF_ACTOR_DESTROY_CHILDREN);
        reset_lamp(i);
    }
}

/* A model's limits and its light layers, each half of the floor its own. */
static void test_limits(void)
{
    const unsigned char *left, *right;
    int i;
    show_lamps(3);
    wgf_actor_set_visible(ball, false);
    wgf_actor_set_visible(box, false);
    for (i = 0; i < 3; i++) {
        wgf_light_set_color(lamps[i], i == 0 ? 0xFF0000FFu : i == 1 ? 0x00FF00FFu : 0x0000FFFFu);
        wgf_light_set_specular(lamps[i], 0);
        wgf_light_set_range(lamps[i], 0);
        wgf_light_set_intensity(lamps[i], i == 0 ? 20.0f : 3.0f);
        wgf_actor_set_position(lamps[i], 0, 2, 0);
    }
    wgf_model_set_max_lights(halves[0], 1);
    draw(WGF_LAYER3D_LIGHTING_PER_PIXEL, by_pixel);
    left = at(by_pixel, -1, 0, 0);
    right = at(by_pixel, 1, 0, 0);
    expect(left[0] > 60 && left[1] < 6 && left[2] < 6, "one light: the strongest");
    expect(right[0] > 60 && right[2] > 40, "and the other half by all of them");
    wgf_light_set_priority(lamps[2], 1);
    draw(WGF_LAYER3D_LIGHTING_PER_PIXEL, by_pixel);
    left = at(by_pixel, -1, 0, 0);
    expect(left[0] < 6 && left[2] > 40, "one light: the first by priority");
    wgf_model_set_max_lights(halves[0], 0);
    draw(WGF_LAYER3D_LIGHTING_PER_PIXEL, by_pixel);
    left = at(by_pixel, -1, 0, 0);
    right = at(by_pixel, 1, 0, 0);
    expect(left[0] + left[1] + left[2] < 6 && right[0] > 60, "no lights");
    wgf_model_set_max_lights(halves[0], 8);
    wgf_light_set_light_mask(lamps[0], 2);
    wgf_model_set_light_layer(halves[0], 2);
    draw(WGF_LAYER3D_LIGHTING_PER_PIXEL, by_pixel);
    left = at(by_pixel, -1, 0, 0);
    right = at(by_pixel, 1, 0, 0);
    printf("light layers: %d %d %d, %d %d %d\n", left[0], left[1], left[2], right[0], right[1], right[2]);
    expect(left[0] > 60 && left[2] < 6 && right[0] < 6 && right[2] > 40, "light layers");
}

/* 16 lights on a pixel: 8 red ones, then 7 blue, then a green spot, which are a cell's second 8. */
static void test_sixteen(void)
{
    const unsigned char *left, *right;
    int i;
    show_lamps(16);
    for (i = 0; i < 16; i++) reset_lamp(i);
    replace_lamp(15, WGF_LIGHT_TYPE_SPOT);
    for (i = 0; i < 16; i++) {
        wgf_light_set_color(lamps[i], i < 8 ? 0xFF0000FFu : i < 15 ? 0x0000FFFFu : 0x00FF00FFu);
        wgf_light_set_priority(lamps[i], 16 - i);
        if (i < 15) wgf_actor_set_position(lamps[i], 0, 2, 0);
        if (i < 15) wgf_light_set_intensity(lamps[i], 1);
    }
    for (i = 0; i < 2; i++) {
        wgf_model_set_light_layer(halves[i], 1);
        wgf_model_set_max_lights(halves[i], i == 0 ? 8 : 16);
    }
    draw(WGF_LAYER3D_LIGHTING_PER_PIXEL, by_pixel);
    left = at(by_pixel, -0.3f, 0, 0);
    right = at(by_pixel, 0.3f, 0, 0);
    printf("8 and 16 lights: %d %d %d, %d %d %d\n", left[0], left[1], left[2], right[0], right[1], right[2]);
    expect(left[0] > 60 && left[1] < 6 && left[2] < 6, "8 lights: the first 8");
    expect(right[0] > 60 && right[1] > 40 && right[2] > 40, "16 lights: the others too, the last a spot");
    wgf_model_set_max_lights(halves[1], 15);
    draw(WGF_LAYER3D_LIGHTING_PER_PIXEL, by_pixel);
    right = at(by_pixel, 0.3f, 0, 0);
    expect(right[1] < 6 && right[2] > 40, "15 lights: all but the last");
    for (i = 0; i < 4; i++) wgf_light_set_shadow_casting(lamps[i], true);
    wgf_model_set_max_lights(halves[1], 16);
    draw(WGF_LAYER3D_LIGHTING_PER_PIXEL, by_pixel);
    right = at(by_pixel, 0.3f, 0, 0);
    expect(right[0] > 60 && right[1] > 40 && right[2] > 40, "16 lights, 4 of them casting");
    draw(WGF_LAYER3D_LIGHTING_PER_MODEL, by_model);
    right = at(by_model, 0.3f, 0, 0);
    expect(right[0] > 60 && right[1] < 6 && right[2] < 6, "per model: 8 at most");
    replace_lamp(15, WGF_LIGHT_TYPE_POINT);
    for (i = 0; i < 16; i++) reset_lamp(i);
    wgf_model_set_max_lights(halves[1], 8);
}

#ifdef __EMSCRIPTEN__
/* No shader that reads the cells declares a model's own lights or shadows still: on the web such a block is a uniform
 * buffer, and a draw without one bound is refused, or not, by what an earlier draw left there. */
static void test_blocks(void)
{
    GLuint program;
    int reads = 0, left = 0;
    for (program = 1; program < 1000; program++) {
        if (!glIsProgram(program) || glGetUniformLocation(program, "wgf_cells") < 0) continue;
        reads++;
        left += glGetUniformBlockIndex(program, "fs_lights_block") != GL_INVALID_INDEX ||
                glGetUniformBlockIndex(program, "fs_shadows_block") != GL_INVALID_INDEX;
    }
    printf("%d programs read the cells, %d with a block left\n", reads, left);
    expect(reads > 10 && left == 0, "no block that isn't read");
}
#endif

static void on_frame(void *user)
{
    (void)user;
    if (++frames < 2 || wgf_resource_get_status(lit_shader) == WGF_RESOURCE_STATUS_PENDING ||
        wgf_resource_get_status(bands_shader) == WGF_RESOURCE_STATUS_PENDING) {
        if (wgf_time_get_seconds() < 60.0) return;
        expect(0, "the shaders load");
    }
    test_shaders();
    test_lights();
    test_views();
    test_volume();
    test_many();
    test_casters();
    test_limits();
    test_sixteen();
#ifdef __EMSCRIPTEN__
    test_blocks();
    printf("wgf_gfx_light_cells_web_test: %s\n", failures == 0 ? "PASS" : "FAIL");
    emscripten_force_exit(failures == 0 ? 0 : 1);
#else
    exit(failures == 0 ? 0 : 1);
#endif
}

static wgf_actor_t add_model(wgf_mesh_t mesh, float x, float y, float z)
{
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_actor_set_position(model, x, y, z);
    wgf_actor_set_parent(model, layer);
    wgf_resource_release(mesh);
    return model;
}

static void on_init(void *user)
{
    const wgf_texture_t white = wgf_texture_create_blank(4, 4), flat = wgf_texture_create_blank(4, 4);
    unsigned char texels[4 * 4 * 4];
    int i;
    (void)user;
    memset(texels, 255, sizeof(texels));
    wgf_texture_write(white, texels, sizeof(texels));
    for (i = 0; i < 4 * 4 * 4; i++) texels[i] = i % 4 < 2 ? 128 : 255;
    wgf_texture_write(flat, texels, sizeof(texels));
#ifndef __EMSCRIPTEN__
    wgf_asset_set_host(WGF_TEST_FILES);
#endif
    lit_shader = wgf_shader_create("shaders/lit.wgfshader");
    custom = wgf_material_create_custom(lit_shader);
    wgf_material_set_vec3(custom, "albedo", 1, 1, 1);
    wgf_material_set_float(custom, "metallic", 0);
    wgf_material_set_float(custom, "roughness", 0.4f);
    wgf_material_set_texture(custom, "normal_tex", flat);
    bands_shader = wgf_shader_create("shaders/bands.wgfshader");
    bands = wgf_material_create_custom(bands_shader);
    wgf_material_set_vec3(bands, "albedo", 1, 1, 1);
    target = wgf_texture_create_target(WIDTH, HEIGHT);
    layer = wgf_layer3d_create();
    expect(wgf_layer3d_get_lighting(layer) == WGF_LAYER3D_LIGHTING_PER_MODEL, "per model at first");
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 0);
    wgf_layer3d_set_ambient(layer, WGF_COLOR_BLACK, 0);
    camera = wgf_camera3d_create();
    wgf_actor_set_position(camera, 0, 6, 6);
    wgf_actor_look_at(camera, 0, 0, 0, 0, 1, 0);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    for (i = 0; i < LAMPS; i++) {
        lamps[i] = wgf_light_create(WGF_LIGHT_TYPE_POINT);
        wgf_actor_set_parent(lamps[i], layer);
        reset_lamp(i);
    }
    plain = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_float(plain, "metallic", 0);
    wgf_material_set_float(plain, "roughness", 0.4f);
    mapped = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_float(mapped, "metallic", 0);
    wgf_material_set_float(mapped, "roughness", 0.4f);
    wgf_material_set_texture(mapped, "occlusion_texture", white);
    cut = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_float(cut, "metallic", 0);
    wgf_material_set_alpha_mode(cut, WGF_ALPHA_MODE_MASK, 0.5f);
    halves[0] = add_model(wgf_mesh_create_plane(4, 8, 1), -2, 0, 0);
    halves[1] = add_model(wgf_mesh_create_plane(4, 8, 1), 2, 0, 0);
    ball = add_model(wgf_mesh_create_sphere(0.7f, 24, 32), 0, 0.7f, 0);
    box = add_model(wgf_mesh_create_cube(0.5f, 1, 0.5f), 1.2f, 0.5f, 1.2f);
    decal = wgf_decal3d_create(white);
    wgf_decal3d_set_size(decal, 2, 1, 2);
    wgf_decal3d_set_tint(decal, 0xC04040FFu);
    wgf_actor_set_position(decal, -1.5f, 0, 1);
    wgf_actor_set_parent(decal, layer);
    wgf_actor_set_visible(decal, false);
    volume = wgf_light_volume_create(9, 5, 9, 0.25f);
    wgf_actor_set_position(volume, 0, 2.4f, 0);
    wgf_actor_set_parent(volume, layer);
    wgf_actor_set_visible(volume, false);
    wgf_resource_release(white);
    wgf_resource_release(flat);
}

int main(void)
{
    wgf_app_enable_shadows();
    wgf_app_enable_decals();
#ifdef __EMSCRIPTEN__
    web_canvas_set_size(WIDTH, HEIGHT);
#else
    wgf_window_set_size(WIDTH, HEIGHT);
#endif
    wgf_window_set_max_dpi_scale(1);
    wgf_render_set_clear_color(WGF_COLOR_BLACK);
    wgf_app_run(on_init, NULL, on_frame, NULL, NULL);
    return 0;
}
