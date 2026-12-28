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
#include "wgf_decal3d.h"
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

/* A light volume in a window (tools/run_in_xvfb.py, OpenGL on a virtual display), its pixels read back: a floor and a
 * ball lit by lamps, live and then baked, are alike, by every kind of shader a model has: with maps, a decal, the
 * alpha test, a mix of lights, another light's shadow, an environment's absence, fog, a custom one; a wall stops the
 * light; and what is outside the volume isn't changed. */

#define WIDTH 320
#define HEIGHT 240

static int failures, frames;
static wgf_actor_t layer, camera, floor_model, ball, wall, lamps[3], sun, far_ball, volume, decal;
static wgf_material_t plain, mapped, cut, custom;
static wgf_shader_t shader;
static unsigned char live[WIDTH * HEIGHT * 4], pixels[WIDTH * HEIGHT * 4];

static void expect(int ok, const char *what)
{
    if (ok) return;
    printf("FAIL: %s\n", what);
    failures++;
}

static void draw(unsigned char *out)
{
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    wgf_gfx_priv_end_frame();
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

static void bake(bool baked)
{
    int i;
    for (i = 0; i < 3; i++) wgf_light_set_baked(lamps[i], baked);
    expect(wgf_light_volume_bake(volume), "a bake");
}

/* Live, then baked: how far apart they are, all told, and in one channel at most. */
static void compare(const char *what, int mean_most, int most)
{
    long sum = 0;
    int i, worst = 0, lit = 0, counted = 0;
    bake(false);
    draw(live);
    bake(true);
    draw(pixels);
    for (i = 0; i < WIDTH * HEIGHT * 4; i++) {
        const int d = abs(live[i] - pixels[i]);
        if (i % 4 == 3) continue;
        sum += d;
        counted++;
        lit += live[i] > 40;
        worst = d > worst ? d : worst;
    }
    printf("%s: %.2f a channel, %d at most, %d lit\n", what, (double)sum / counted, worst, lit);
    if (sum > (long)mean_most * counted || worst > most || lit < 20000) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static void use(wgf_material_t material)
{
    wgf_model_set_material(floor_model, 0, material);
    wgf_model_set_material(ball, 0, material);
}

static void test_alike(void)
{
    use(plain);
    compare("no maps", 3, 90);
    use(mapped);
    compare("maps", 3, 90);
    use(cut);
    compare("alpha test", 3, 90);
    use(custom);
    compare("a custom shader", 3, 90);
    wgf_layer3d_set_exponential_fog(layer, WGF_COLOR_BLUE, 0.05f);
    wgf_layer3d_set_exponential_fog_enabled(layer, true);
    compare("a custom shader in fog", 3, 90);
    use(plain);
    compare("in fog", 3, 90);
    wgf_layer3d_set_exponential_fog_enabled(layer, false);
    wgf_actor_set_visible(decal, true);
    compare("a decal", 3, 90);
    use(mapped);
    compare("a decal on maps", 3, 90);
    use(plain);
    wgf_actor_set_visible(decal, false);
    wgf_actor_set_visible(sun, true);
    compare("a sun beside them", 3, 90);
    wgf_light_set_shadow_casting(sun, true);
    compare("a sun that casts", 3, 90);
    use(mapped);
    compare("a sun that casts, on maps", 3, 90);
    use(custom);
    compare("a sun that casts, by a custom shader", 3, 90);
    use(plain);
    wgf_light_set_specular(sun, 0.5f);
    compare("a sun of half its highlight", 3, 90);
    wgf_actor_set_visible(sun, false);
}

/* Behind a wall it is dark, which a live lamp without shadows doesn't know. */
static void test_wall(void)
{
    const unsigned char *behind, *before;
    wgf_actor_set_visible(wall, true);
    wgf_actor_set_visible(lamps[1], false);
    wgf_actor_set_visible(lamps[2], false);
    wgf_light_set_intensity(lamps[0], 20);
    bake(false);
    draw(live);
    expect(at(live, 2.5f, 0, 1)[0] > 50, "live, the light goes through a wall");
    bake(true);
    draw(pixels);
    behind = at(pixels, 2.5f, 0, 1);
    before = at(pixels, -1.5f, 0, 1);
    printf("behind the wall %d, before it %d\n", behind[0], before[0]);
    expect(behind[0] < 12 && before[0] > 50, "baked, the wall stops it");
    wgf_model_set_shadow_casting(wall, false);
    expect(wgf_light_volume_bake(volume), "again");
    draw(pixels);
    expect(at(pixels, 2.5f, 0, 1)[0] > 50, "a wall that doesn't cast doesn't stop it");
    wgf_model_set_shadow_casting(wall, true);
    wgf_actor_set_visible(wall, false);
    wgf_light_set_intensity(lamps[0], 5);
    wgf_actor_set_visible(lamps[1], true);
    wgf_actor_set_visible(lamps[2], true);
}

/* What was baked stays, whatever becomes of the light; and what is outside is lit live. */
static void test_stays(void)
{
    static const float beside[3] = {-6.2f, 0.4f, -1};
    const unsigned char *a, *b;
    bake(false);
    draw(live);
    bake(true);
    draw(pixels);
    a = at(live, beside[0], beside[1], beside[2]);
    b = at(pixels, beside[0], beside[1], beside[2]);
    expect(a[0] > 20 && abs(a[0] - b[0]) <= 1 && abs(a[1] - b[1]) <= 1, "outside the volume: as it was");
    memcpy(live, pixels, sizeof(live));
    wgf_light_set_intensity(lamps[0], 0);
    wgf_actor_set_visible(far_ball, false);
    draw(pixels);
    a = at(live, -1.5f, 0, 1);
    b = at(pixels, -1.5f, 0, 1);
    expect(a[0] > 50 && abs(a[0] - b[0]) <= 1, "a baked lamp turned off still lights it");
    expect(wgf_light_volume_bake(volume), "baked again");
    draw(pixels);
    expect(at(pixels, -1.5f, 0, 1)[0] < a[0] - 20, "without it now");
    wgf_actor_destroy(volume, WGF_ACTOR_DESTROY_CHILDREN);
    draw(pixels);
    expect(at(pixels, 1.5f, 0, 0)[2] > 40, "the volume destroyed: the others light it live");
}

static void on_frame(void *user)
{
    (void)user;
    if (++frames < 2 || wgf_resource_get_status(shader) == WGF_RESOURCE_STATUS_PENDING) {
        if (wgf_time_get_seconds() < 60.0) return;
        expect(0, "the shader loads");
    }
    test_alike();
    test_wall();
    test_stays();
    exit(failures == 0 ? 0 : 1);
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
    static const wgf_color_t colors[3] = {0xFFB060FFu, 0x60FF80FFu, 0x7080FFFFu};
    static const float places[3][3] = {{-1.5f, 1.6f, 1}, {1.7f, 1.5f, -1.5f}, {2.2f, 1.7f, 1.6f}};
    const wgf_texture_t white = wgf_texture_create_blank(4, 4), flat = wgf_texture_create_blank(4, 4);
    unsigned char texels[4 * 4 * 4];
    int i;
    (void)user;
    memset(texels, 255, sizeof(texels));
    wgf_texture_write(white, texels, sizeof(texels));
    for (i = 0; i < 4 * 4 * 4; i++) texels[i] = i % 4 < 2 ? 128 : 255;
    wgf_texture_write(flat, texels, sizeof(texels));
    wgf_asset_set_host(WGF_TEST_FILES);
    shader = wgf_shader_create("shaders/lit.wgfshader");
    custom = wgf_material_create_custom(shader);
    wgf_material_set_vec3(custom, "albedo", 1, 1, 1);
    wgf_material_set_float(custom, "metallic", 0);
    wgf_material_set_float(custom, "roughness", 1);
    wgf_material_set_texture(custom, "normal_tex", flat);
    layer = wgf_layer3d_create();
    wgf_layer3d_set_tonemap(layer, WGF_LAYER3D_TONEMAP_NONE, 0);
    wgf_layer3d_set_ambient(layer, WGF_COLOR_BLACK, 0);
    camera = wgf_camera3d_create();
    wgf_actor_set_position(camera, 0, 6, 6);
    wgf_actor_look_at(camera, 0, 0, 0, 0, 1, 0);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    for (i = 0; i < 3; i++) { /* without a highlight, which a baked light doesn't have */
        lamps[i] = wgf_light_create(WGF_LIGHT_TYPE_POINT);
        wgf_light_set_color(lamps[i], colors[i]);
        wgf_light_set_intensity(lamps[i], 5);
        wgf_light_set_range(lamps[i], 9);
        wgf_light_set_specular(lamps[i], 0);
        wgf_actor_set_position(lamps[i], places[i][0], places[i][1], places[i][2]);
        wgf_actor_set_parent(lamps[i], layer);
    }
    sun = wgf_light_create(WGF_LIGHT_TYPE_DIRECTIONAL);
    wgf_light_set_intensity(sun, 0.4f);
    wgf_actor_look_at(sun, 0.3f, -1, -0.5f, 0, 1, 0);
    wgf_actor_set_parent(sun, layer);
    wgf_actor_set_visible(sun, false);
    plain = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_float(plain, "metallic", 0);
    mapped = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_float(mapped, "metallic", 0);
    wgf_material_set_texture(mapped, "occlusion_texture", white);
    cut = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    wgf_material_set_float(cut, "metallic", 0);
    wgf_material_set_alpha_mode(cut, WGF_ALPHA_MODE_MASK, 0.5f);
    floor_model = add_model(wgf_mesh_create_plane(8, 8, 1), 0, 0, 0);
    ball = add_model(wgf_mesh_create_sphere(0.7f, 24, 32), 0, 0.7f, 0);
    wgf_model_set_shadow_casting(ball, false); /* live, the lamps shine through it */
    wall = add_model(wgf_mesh_create_cube(0.6f, 6, 12), 0.6f, 0, 0);
    wgf_actor_set_visible(wall, false);
    far_ball = add_model(wgf_mesh_create_sphere(0.8f, 24, 32), -6.5f, 0, -1);
    decal = wgf_decal3d_create(white);
    wgf_decal3d_set_size(decal, 2, 1, 2);
    wgf_decal3d_set_tint(decal, 0xC04040FFu);
    wgf_actor_set_position(decal, -1.5f, 0, 1);
    wgf_actor_set_parent(decal, layer);
    wgf_actor_set_visible(decal, false);
    volume = wgf_light_volume_create(9, 5, 9, 0.25f);
    wgf_actor_set_position(volume, 0, 2.4f, 0);
    wgf_actor_set_parent(volume, layer);
    wgf_resource_release(white);
    wgf_resource_release(flat);
}

int main(void)
{
    wgf_app_enable_shadows();
    wgf_app_enable_decals();
    wgf_window_set_size(WIDTH, HEIGHT);
    wgf_window_set_flags(WGF_WINDOW_FLAG_LOW_DPI);
    wgf_render_set_clear_color(WGF_COLOR_BLACK);
    wgf_app_run(on_init, NULL, on_frame, NULL, NULL);
    return 0;
}
