#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <GL/gl.h>

#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_draw.h"
#include "wgf_emitter3d.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_shader.h"
#include "wgf_sprite.h"
#include "wgf_text.h"
#include "wgf_texture.h"
#include "wgf_time.h"
#include "wgf_window.h"

/* A 3D layer's fog in a window (tools/run_in_xvfb.py, OpenGL on a virtual display), its pixels read back. Small
 * things about a scene, near and far, high and low, and off to the sides, are each as faded as the fog between
 * them and the camera states, which is added up here step by step: by each kind of fog and all of them, in
 * perspective and without, in a render target, at a 3D scale, and in a picture with bloom; a model with a built-in
 * material, unlit and lit, one with a custom shader, a sprite, a particle, one that adds light, and a text. */

#define WIDTH 400
#define HEIGHT 300
#define THINGS 9

static int failures, frames;
static wgf_actor_t layer, camera, things[THINGS], sprites[THINGS], particles, text, sun;
static bool adding; /* what is drawn adds light: it fades to nothing */
static wgf_material_t unlit, custom, lit;
static wgf_shader_t shader;
static wgf_mesh_t cube;
static unsigned char pixels[WIDTH * HEIGHT * 4], clear_of_fog[WIDTH * HEIGHT * 4];
static const wgf_color_t surface = 0xE0A040FFu, gray = 0x808890FFu, green = 0x406048FFu, blue = 0x90A0D0FFu;
static const float eye[3] = {1.0f, 4.0f, 9.0f};
static const float places[THINGS][3] = {{0, 0, 0},  {-4, 0.3f, 1}, {4, 2, -2},   {0, 5, -10}, {-9, -1, -14},
                                        {12, 1, -20}, {1, 3.5f, 4}, {-1.5f, 1.2f, 3}, {5, -2, -30}};

static void expect(int ok, const char *what)
{
    if (ok) return;
    printf("FAIL: %s\n", what);
    failures++;
}

static void draw(void)
{
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    wgf_gfx_priv_end_frame();
    glReadPixels(0, 0, WIDTH, HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

/* What `color` is at `at` from the camera: each kind's fog on the way added up. */
static void faded(const unsigned char color[3], const float from[3], const float at[3], int out[3])
{
    const float dx = at[0] - from[0], dy = at[1] - from[1], dz = at[2] - from[2];
    const float distance = sqrtf(dx * dx + dy * dy + dz * dz);
    const wgf_color_t colors[3] = {wgf_layer3d_get_linear_fog_color(layer),
                                   wgf_layer3d_get_exponential_fog_color(layer),
                                   wgf_layer3d_get_floor_fog_color(layer)};
    float hidden[3] = {0, 0, 0};
    int k, c;
    if (wgf_layer3d_is_linear_fog_enabled(layer)) {
        const float start = wgf_layer3d_get_linear_fog_start(layer), end = wgf_layer3d_get_linear_fog_end(layer);
        hidden[0] = fminf(fmaxf((distance - start) / (end - start), 0.0f), 1.0f);
    }
    if (wgf_layer3d_is_exponential_fog_enabled(layer)) {
        hidden[1] = 1.0f - powf(2.718281828f, -distance * wgf_layer3d_get_exponential_fog_density(layer));
    }
    if (wgf_layer3d_is_floor_fog_enabled(layer)) {
        const float height = wgf_layer3d_get_floor_fog_height(layer);
        const float falloff = wgf_layer3d_get_floor_fog_falloff(layer);
        double thick = 0;
        for (k = 0; k < 4000; k++) {
            const float y = from[1] + dy * ((float)k + 0.5f) / 4000.0f - height;
            thick += y <= 0.0f ? 1.0 : falloff > 0.0f ? exp(-y / falloff) : 0.0;
        }
        hidden[2] = 1.0f - expf(-(float)(thick / 4000.0) * distance * wgf_layer3d_get_floor_fog_density(layer));
    }
    for (c = 0; c < 3; c++) { /* the floor's first, then the exponential, then the linear */
        float shown = (float)color[c];
        for (k = 2; k >= 0; k--) {
            const float fog = adding ? 0.0f : (float)(colors[k] >> (24 - 8 * c) & 0xFF);
            shown += (fog - shown) * hidden[k];
        }
        out[c] = (int)(shown + 0.5f);
    }
}

/* Where a place shows, in pixels from the bottom left, the target's of `width` by `height`. */
static bool on_screen(const float at[3], int *x, int *y)
{
    const wgf_vec3_t point = wgf_camera3d_world_to_screen(camera, at[0], at[1], at[2]);
    *x = (int)point.x;
    *y = HEIGHT - 1 - (int)point.y;
    return *x >= 0 && *y >= 0 && *x < WIDTH && *y < HEIGHT;
}

/* Every thing's pixel against what it is without fog, faded: `slack` a channel. */
static void compare(const char *what, int slack)
{
    int i, c, seen = 0, changed = 0;
    for (i = 0; i < THINGS; i++) {
        int x, y, wanted[3];
        const unsigned char *plain, *got;
        if (!on_screen(places[i], &x, &y)) continue;
        plain = &clear_of_fog[(y * WIDTH + x) * 4];
        got = &pixels[(y * WIDTH + x) * 4];
        if (plain[0] + plain[1] + plain[2] == 0) continue; /* behind another */
        seen++;
        faded(plain, eye, places[i], wanted);
        for (c = 0; c < 3; c++) {
            changed += abs(plain[c] - got[c]) > 8;
            if (abs(wanted[c] - got[c]) <= slack) continue;
            printf("FAIL: %s: thing %d, channel %d: %d, not %d (%d without fog)\n", what, i, c, got[c], wanted[c],
                   plain[c]);
            failures++;
        }
    }
    if (seen < 6 || changed < 5) {
        printf("FAIL: %s: %d things seen, %d channels changed\n", what, seen, changed);
        failures++;
    }
}

static void none(void)
{
    wgf_layer3d_set_linear_fog_enabled(layer, false);
    wgf_layer3d_set_exponential_fog_enabled(layer, false);
    wgf_layer3d_set_floor_fog_enabled(layer, false);
}

/* As the layer is, by each kind of fog and by all of them. */
static void by_each(const char *how, int slack)
{
    char what[96];
    int kind;
    for (kind = 1; kind <= 4; kind++) {
        static const char *const names[] = {"", "linear", "exponential", "floor", "all three"};
        none();
        draw();
        memcpy(clear_of_fog, pixels, sizeof(pixels));
        wgf_layer3d_set_linear_fog_enabled(layer, kind == 1 || kind == 4);
        wgf_layer3d_set_exponential_fog_enabled(layer, kind == 2 || kind == 4);
        wgf_layer3d_set_floor_fog_enabled(layer, kind == 3 || kind == 4);
        draw();
        snprintf(what, sizeof(what), "%s, %s", how, names[kind]);
        compare(what, slack);
    }
    none();
    draw();
    expect(memcmp(clear_of_fog, pixels, sizeof(pixels)) == 0, "disabled again: as it was");
}

static void show(bool models, bool flat)
{
    int i;
    for (i = 0; i < THINGS; i++) {
        wgf_actor_set_visible(things[i], models);
        wgf_actor_set_visible(sprites[i], flat);
    }
}

static void use(wgf_material_t material)
{
    int i;
    for (i = 0; i < THINGS; i++) wgf_model_set_material(things[i], 0, material);
}

static void test_models(void)
{
    show(true, false);
    use(unlit);
    by_each("unlit", 3);
    use(lit);
    by_each("lit", 3);
    use(custom);
    by_each("a custom shader", 3);
    use(unlit);
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_ACES, 1);
    by_each("tone mapped", 3);
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 0);
    wgf_layer3d_set_saturation(layer, 1.0001f); /* through a picture of its own */
    by_each("in a picture", 3);
    wgf_layer3d_set_saturation(layer, 1);
    wgf_render_set_3d_scale(2);
    by_each("at a 3D scale", 6);
    wgf_render_set_3d_scale(1);
    wgf_layer3d_set_floor_fog(layer, green, 0.15f, 0.5f, 0);
    by_each("a flat top", 4);
    wgf_layer3d_set_floor_fog(layer, green, 0.15f, 5, 1.5f);
    by_each("the camera in the mist", 3);
    wgf_layer3d_set_floor_fog(layer, green, 0.12f, 0, 1.5f);
    show(false, true);
    by_each("sprites", 3);
    show(false, false);
    wgf_actor_set_visible(particles, true);
    by_each("particles", 3);
    wgf_emitter3d_set_alpha_mode(particles, WGF_ALPHA_MODE_ADD, 0);
    adding = true;
    by_each("particles that add light", 3);
    adding = false;
    wgf_actor_set_visible(particles, false);
}

/* A text is faded whole, by where it is: its solid pixels. */
static void test_text(void)
{
    static const float at[3] = {-2, 1, -3};
    const unsigned char color[3] = {0xE0, 0xA0, 0x40};
    int wanted[3], i, c, solid = 0;
    wgf_actor_set_visible(text, true);
    wgf_layer3d_set_linear_fog_enabled(layer, true);
    wgf_layer3d_set_floor_fog_enabled(layer, true);
    draw();
    faded(color, eye, at, wanted);
    for (i = 0; i < WIDTH * HEIGHT; i++) {
        bool same = true;
        for (c = 0; c < 3; c++) same = same && abs(pixels[4 * i + c] - wanted[c]) <= 2;
        solid += same;
    }
    expect(solid > 40, "a text, faded by where it is");
    expect(wgf_text_get_color(text) == surface, "its color as it was");
    none();
    wgf_actor_set_visible(text, false);
    show(true, false);
}

/* Without perspective: the distance is still the way from the camera's middle to the thing. */
static void test_orthographic(void)
{
    wgf_camera3d_set_orthographic(camera, true);
    wgf_camera3d_set_ortho_height(camera, 14);
    by_each("orthographic", 4);
    wgf_camera3d_set_orthographic(camera, false);
}

/* A render target, drawn upside down on GL, shown a pixel a pixel. */
static void test_target(void)
{
    const wgf_texture_t target = wgf_texture_create_target(WIDTH, HEIGHT);
    int pass;
    for (pass = 0; pass < 2; pass++) {
        wgf_layer3d_set_linear_fog_enabled(layer, pass == 1);
        wgf_layer3d_set_floor_fog_enabled(layer, pass == 1);
        if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();
        wgf_gfx_priv_begin_frame();
        wgf_render_begin_target(target);
        wgf_layer3d_draw(layer);
        wgf_render_end_target();
        wgf_draw_texture(target, 0, 0, WIDTH, HEIGHT, WGF_COLOR_WHITE);
        wgf_gfx_priv_end_frame();
        glReadPixels(0, 0, WIDTH, HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        if (pass == 0) memcpy(clear_of_fog, pixels, sizeof(pixels));
    }
    compare("in a render target", 3);
    none();
    wgf_resource_release(target);
}

static void on_frame(void *user)
{
    (void)user;
    if (++frames < 2 || wgf_resource_get_status(shader) == WGF_RESOURCE_STATUS_PENDING) {
        if (wgf_time_get_seconds() < 60.0) return;
        expect(0, "the shader loads");
    }
    wgf_layer3d_set_linear_fog(layer, gray, 6, 30);
    wgf_layer3d_set_exponential_fog(layer, blue, 0.05f);
    wgf_layer3d_set_floor_fog(layer, green, 0.12f, 0, 1.5f);
    test_models();
    test_text();
    test_orthographic();
    test_target();
    exit(failures == 0 ? 0 : 1);
}

static void on_init(void *user)
{
    const wgf_texture_t white = wgf_texture_create_blank(4, 4);
    unsigned char texels[4 * 4 * 4];
    int i;
    (void)user;
    memset(texels, 255, sizeof(texels));
    wgf_texture_write(white, texels, sizeof(texels));
    wgf_asset_set_host(WGF_TEST_FILES);
    shader = wgf_shader_create("shaders/flat.wgfshader");
    custom = wgf_material_create_custom(shader);
    wgf_material_set_vec4(custom, "color", 0.8f, 0.4f, 0.1f, 1);
    layer = wgf_layer3d_create();
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 0);
    wgf_layer3d_set_ambient(layer, WGF_COLOR_WHITE, 0.4f);
    camera = wgf_camera3d_create();
    wgf_actor_set_position(camera, eye[0], eye[1], eye[2]);
    wgf_actor_look_at(camera, 0, 0.5f, 0, 0, 1, 0);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    wgf_actor_look_at(sun, 0.3f, -1, -1, 0, 1, 0);
    wgf_actor_set_parent(sun, layer);
    unlit = wgf_material_create(WGF_MATERIAL_SHADING_UNLIT);
    wgf_material_set_color(unlit, "base_color", surface);
    lit = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_color(lit, "base_color", surface);
    wgf_material_set_float(lit, "metallic", 0);
    cube = wgf_mesh_create_sphere(0.12f, 8, 12);
    particles = wgf_emitter3d_create();
    wgf_emitter3d_set_texture(particles, white);
    wgf_emitter3d_set_rate(particles, 0);
    wgf_emitter3d_set_life(particles, 1000, 1000);
    wgf_emitter3d_set_velocity(particles, 0, 0, 0, 0, 0);
    wgf_emitter3d_set_size(particles, 0.4f, 0.4f, 0);
    wgf_emitter3d_set_color(particles, surface, surface);
    wgf_emitter3d_set_alpha_mode(particles, WGF_ALPHA_MODE_BLEND, 0);
    wgf_actor_set_parent(particles, layer);
    wgf_actor_set_visible(particles, false);
    text = wgf_text_create(0);
    wgf_text_set_string(text, "HMH");
    wgf_text_set_font_size(text, 3);
    wgf_text_set_color(text, surface);
    wgf_actor_set_position(text, -2, 1, -3);
    wgf_actor_set_parent(text, layer);
    wgf_actor_set_visible(text, false);
    for (i = 0; i < THINGS; i++) {
        /* as large on the screen near and far */
        const float dx = places[i][0] - eye[0], dy = places[i][1] - eye[1], dz = places[i][2] - eye[2];
        const float size = sqrtf(dx * dx + dy * dy + dz * dz) / 8.0f;
        things[i] = wgf_model_create(cube);
        wgf_actor_set_position(things[i], places[i][0], places[i][1], places[i][2]);
        wgf_actor_set_scale(things[i], size, size, size);
        wgf_actor_set_parent(things[i], layer);
        sprites[i] = wgf_sprite_create(white);
        wgf_sprite_set_size(sprites[i], 0.3f * size, 0.3f * size);
        wgf_sprite_set_tint(sprites[i], surface);
        wgf_actor_set_position(sprites[i], places[i][0], places[i][1], places[i][2]);
        wgf_actor_set_parent(sprites[i], layer);
        wgf_emitter3d_burst_at(particles, 1, places[i][0], places[i][1], places[i][2]);
    }
    wgf_resource_release(white);
}

int main(void)
{
    wgf_app_enable_emitters();
    wgf_window_set_size(WIDTH, HEIGHT);
    wgf_window_set_flags(WGF_WINDOW_FLAG_LOW_DPI);
    wgf_render_set_clear_color(WGF_COLOR_BLACK);
    wgf_app_run(on_init, NULL, on_frame, NULL, NULL);
    return 0;
}
