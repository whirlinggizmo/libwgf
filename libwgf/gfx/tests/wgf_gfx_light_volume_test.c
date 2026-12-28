#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "layer/wgf_gfx_layer3d_draw_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "layer/wgf_gfx_layer3d_shader_priv.h"
#include "layer/wgf_gfx_light_volume_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_camera3d.h"
#include "wgf_core_priv.h"
#include "wgf_decal3d.h"
#include "wgf_gfx_enable_priv.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_light_volume.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_platform_priv.h"
#include "wgf_resource.h"

/* Light volumes on sokol's dummy backend (a headless build): what a bake puts in the cells, in the open, behind a
 * wall, and in it; what is created and refused; and which lights light a model in a volume and beside it. Pixels:
 * wgf_gfx_light_volume_window_test. */

static int failures;

static void check(int ok, const char *what, int line)
{
    if (ok) return;
    printf("FAIL: line %d: %s\n", line, what);
    failures++;
}
#define CHECK(c) check((c) ? 1 : 0, #c, __LINE__)

#define CELLS 16 /* a side, of 1 meter */

static float color[4 * CELLS * CELLS * CELLS], way[4 * CELLS * CELLS * CELLS];

static const float *cell(const float *of, int x, int y, int z)
{
    return &of[4 * ((z * CELLS + y) * CELLS + x)];
}

/* A cell's red. */
static float red(int x, int y, int z)
{
    return cell(color, x, y, z)[0];
}

/* A quad's two triangles, seen from its front, the side `along` cross `across` points to. */
static void quad(wgf_gfx_priv_light_blocker_t *out, wgf_vec3_t corner, wgf_vec3_t along, wgf_vec3_t across)
{
    memset(out, 0, 2 * sizeof(*out));
    out[0].corner = corner;
    out[0].along = along;
    out[0].across = across;
    out[1].corner = wgf_vec3_add(corner, wgf_vec3_add(along, across));
    out[1].along = wgf_vec3_scale(along, -1);
    out[1].across = wgf_vec3_scale(across, -1);
}

static void test_bake(void)
{
    wgf_gfx_priv_layer3d_light_t lights[2];
    wgf_gfx_priv_light_blocker_t walls[4];
    wgf_gfx_priv_light_bake_t bake;
    const float *c, *w;
    float expected;
    memset(lights, 0, sizeof(lights));
    lights[0].type = WGF_LIGHT_TYPE_POINT;
    lights[0].radiance = wgf_vec3_make(8, 4, 2);
    lights[0].position = wgf_vec3_make(4.5f, 8.5f, 8.5f);
    memset(&bake, 0, sizeof(bake));
    bake.lights = lights;
    bake.light_count = 1;
    bake.size = wgf_vec3_make(CELLS, CELLS, CELLS);
    bake.cells[0] = bake.cells[1] = bake.cells[2] = CELLS;
    CHECK(wgf_gfx_priv_light_volume_bake(&bake, color, way));
    c = cell(color, 12, 8, 8); /* 8 meters off: as the inverse square, over 4 pi */
    w = cell(way, 12, 8, 8);
    expected = 8.0f / 64.0f / (4.0f * 3.14159265f);
    CHECK(fabsf(c[0] - expected) < 0.05f * expected && fabsf(c[1] - 0.5f * expected) < 0.05f * expected);
    CHECK(w[0] < 0 && fabsf(w[1]) < 0.01f * -w[0] && fabsf(w[2]) < 0.01f * -w[0]); /* it comes from -x */
    CHECK(fabsf(-w[0] / (0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]) - 1) < 0.01f); /* all of it from one side */

    lights[1] = lights[0]; /* two about a cell, of the same strength: all around it */
    lights[1].position.x = 12.5f;
    bake.light_count = 2;
    CHECK(wgf_gfx_priv_light_volume_bake(&bake, color, way));
    w = cell(way, 8, 8, 8);
    CHECK(fabsf(w[0]) < 1e-4f && red(8, 8, 8) > 0.05f);
    lights[0].range = lights[1].range = 3; /* past their range: nothing */
    CHECK(wgf_gfx_priv_light_volume_bake(&bake, color, way) && red(8, 8, 8) == 0);
    lights[0].range = 0;

    /* a wall from x 7 to 9, its faces outward: light on its near side, none behind, and in it what is beside it */
    quad(&walls[0], wgf_vec3_make(7, -1, -1), wgf_vec3_make(0, 0, 18), wgf_vec3_make(0, 18, 0));
    quad(&walls[2], wgf_vec3_make(9, -1, -1), wgf_vec3_make(0, 18, 0), wgf_vec3_make(0, 0, 18));
    bake.light_count = 1;
    bake.blockers = walls;
    bake.blocker_count = 4;
    CHECK(wgf_gfx_priv_light_volume_bake(&bake, color, way));
    CHECK(red(5, 8, 8) > 0.1f && red(6, 8, 8) > 0.05f);
    CHECK(red(10, 8, 8) == 0 && red(15, 3, 2) == 0);
    CHECK(fabsf(red(7, 8, 8) - red(6, 8, 8)) < 1e-6f); /* in it: its face's, not darkened */
    CHECK(red(8, 8, 8) == 0);

    lights[0].type = WGF_LIGHT_TYPE_DIRECTIONAL; /* a sun shining along x: the wall's shadow has no end */
    lights[0].direction = wgf_vec3_make(1, 0, 0);
    CHECK(wgf_gfx_priv_light_volume_bake(&bake, color, way));
    CHECK(fabsf(red(1, 2, 3) - 8 * 0.0795775f) < 1e-4f && red(14, 2, 3) == 0);
    lights[0].type = WGF_LIGHT_TYPE_SPOT;
    lights[0].direction = wgf_vec3_make(-1, 0, 0);
    lights[0].cos_inner = 0.95f;
    lights[0].cos_outer = 0.9f;
    CHECK(wgf_gfx_priv_light_volume_bake(&bake, color, way));
    CHECK(red(1, 8, 8) > 0.02f && red(6, 8, 8) == 0 && red(4, 12, 8) == 0);
}

/* The tree of boxes against every triangle tried by itself. */
static void test_tree(void)
{
    enum { COUNT = 400 };
    static wgf_gfx_priv_light_blocker_t some[COUNT], again[COUNT];
    static float by_one[512], by_all[4 * 512], ways[4 * 512];
    wgf_gfx_priv_layer3d_light_t light;
    wgf_gfx_priv_light_bake_t bake;
    unsigned int seed = 7;
    int i, k;
#define ANY(most) (seed = seed * 1103515245u + 12345u, (float)(seed >> 16 & 0x7FFF) / 32767.0f * (most))
    for (i = 0; i < COUNT; i++) {
        some[i].corner.x = ANY(8);
        some[i].corner.y = ANY(8);
        some[i].corner.z = ANY(8);
        some[i].along.x = ANY(1.5f) - 0.7f;
        some[i].along.y = ANY(1.5f) - 0.7f;
        some[i].along.z = ANY(1.5f) - 0.7f;
        some[i].across.x = ANY(1.5f) - 0.7f;
        some[i].across.y = ANY(1.5f) - 0.7f;
        some[i].across.z = ANY(1.5f) - 0.7f;
        some[i].both = true;
    }
#undef ANY
    memset(&light, 0, sizeof(light));
    light.type = WGF_LIGHT_TYPE_POINT;
    light.radiance = wgf_vec3_make(1, 1, 1);
    light.position = wgf_vec3_make(4.1f, 4.2f, 3.9f);
    memset(&bake, 0, sizeof(bake));
    bake.lights = &light;
    bake.light_count = 1;
    bake.size = wgf_vec3_make(8, 8, 8);
    bake.cells[0] = bake.cells[1] = bake.cells[2] = 8;
    memcpy(again, some, sizeof(some));
    bake.blockers = again;
    bake.blocker_count = COUNT;
    CHECK(wgf_gfx_priv_light_volume_bake(&bake, by_all, ways));
    /* a place is lit unless any of them stops it */
    {
        int same = 0, lit = 0;
        for (i = 0; i < 512; i++) {
            const int x = i % 8, y = i / 8 % 8, z = i / 64;
            float sum = 0;
            for (k = 0; k < 8; k++) {
                const wgf_vec3_t at = wgf_vec3_make((float)x + (k & 1 ? 0.75f : 0.25f),
                                                    (float)y + (k & 2 ? 0.75f : 0.25f),
                                                    (float)z + (k & 4 ? 0.75f : 0.25f));
                const wgf_vec3_t to = wgf_vec3_sub(light.position, at);
                const float d2 = wgf_vec3_dot(to, to);
                bool stopped = false;
                int t;
                for (t = 0; t < COUNT && !stopped; t++) {
                    const wgf_vec3_t p = wgf_vec3_cross(to, some[t].across), s = wgf_vec3_sub(at, some[t].corner);
                    const float det = wgf_vec3_dot(some[t].along, p), u = wgf_vec3_dot(s, p) / det;
                    const wgf_vec3_t q = wgf_vec3_cross(s, some[t].along);
                    const float v = wgf_vec3_dot(to, q) / det, d = wgf_vec3_dot(some[t].across, q) / det;
                    stopped = u >= 0 && v >= 0 && u + v <= 1 && d > 0 && d < 1;
                }
                if (!stopped) sum += 1.0f / (d2 > 0.01f ? d2 : 0.01f);
            }
            by_one[i] = sum / 8 * 0.0795775f;
            lit += by_one[i] > 0;
            same += fabsf(by_one[i] - by_all[4 * i]) <= 0.02f * by_one[i] + 1e-6f;
        }
        CHECK(lit > 60 && lit < 500);
        CHECK(same >= 509); /* a ray that ends at the light, or starts at a triangle, may differ */
    }
}

static int lights_of(wgf_actor_t layer)
{
    int count;
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    CHECK(wgf_gfx_priv_layer3d_get_item_count() == 1);
    count = wgf_gfx_priv_layer3d_get_item_lights(0);
    wgf_gfx_priv_end_frame();
    return count;
}

static void test_layer(void)
{
    const wgf_actor_t layer = wgf_layer3d_create(), camera = wgf_camera3d_create();
    const wgf_mesh_t mesh = wgf_mesh_create_cube(1, 1, 1);
    const wgf_actor_t model = wgf_model_create(mesh);
    wgf_actor_t lights[6], volume, other;
    int i;
    CHECK(wgf_gfx_priv_light_volumes == NULL);
    CHECK(wgf_light_volume_create(0, 1, 1, 0.5f) == 0 && wgf_light_volume_create(1, NAN, 1, 0.5f) == 0);
    CHECK(wgf_light_volume_create(1, 1, 1, 0) == 0 && wgf_light_volume_create(300, 1, 1, 1) == 0);
    CHECK(wgf_gfx_priv_light_volumes == NULL);
    volume = wgf_light_volume_create(8, 4, 8, 0.5f);
    CHECK(volume != 0 && wgf_gfx_priv_light_volumes != NULL);
    CHECK(wgf_actor_get_kind(volume) == WGF_ACTOR_KIND_LIGHT_VOLUME);
    CHECK(!wgf_light_volume_bake(volume) && !wgf_light_volume_bake(model)); /* not on a layer; not a volume */
    wgf_actor_set_parent(volume, layer);
    CHECK(wgf_light_volume_bake(volume)); /* without a light: nothing, and that is fine */
    wgf_actor_set_position(camera, 0, 0, 30);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    wgf_actor_set_parent(model, layer);
    for (i = 0; i < 6; i++) {
        lights[i] = wgf_light_create(WGF_LIGHT_TYPE_POINT);
        wgf_actor_set_position(lights[i], (float)i - 2.5f, 1, 2);
        wgf_actor_set_parent(lights[i], layer);
        CHECK(!wgf_light_is_baked(lights[i]) && wgf_light_set_baked(lights[i], i < 5) &&
              wgf_light_is_baked(lights[i]) == (i < 5));
    }
    CHECK(!wgf_light_set_baked(model, true) && !wgf_light_is_baked(model));
    wgf_light_set_light_mask(lights[4], ~2); /* one that leaves a layer out stays live */
    CHECK(lights_of(layer) == 6);
    CHECK(wgf_light_volume_bake(volume));
    CHECK(lights_of(layer) == 2);
    CHECK(wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_NONE) == 0); /* it was drawn: they are there */
    wgf_light_set_baked(lights[5], true); /* neither changes anything until the next bake */
    wgf_light_set_baked(lights[0], false);
    CHECK(lights_of(layer) == 2);
    wgf_actor_set_position(model, 9, 0, 0); /* outside: by all of them, live */
    CHECK(lights_of(layer) == 6);
    CHECK(wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_NONE) == 0);
    wgf_actor_set_position(model, 0, 0, 0);
    CHECK(wgf_light_volume_bake(volume) && lights_of(layer) == 2);
    other = wgf_light_volume_create(8, 4, 8, 1); /* another beside it, baked with the rest */
    wgf_actor_set_position(other, 8, 0, 0);
    wgf_actor_set_parent(other, layer);
    CHECK(wgf_light_volume_bake(other));
    wgf_actor_set_position(model, 7, 0, 0);
    CHECK(lights_of(layer) == 2);
    wgf_actor_destroy(other, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_set_position(model, 0, 0, 0);
    CHECK(lights_of(layer) == 2);
    wgf_actor_destroy(volume, WGF_ACTOR_DESTROY_CHILDREN); /* its lights light by themselves again */
    CHECK(lights_of(layer) == 6);
    wgf_resource_release(mesh);
    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
}

/* A shader's text with a volume's light in it, and one that has none. */
static void test_patch(void)
{
    static const char custom[] = "in vec3 wgf_world_pos;highp vec3 wgf_lit(highp vec3 a,highp float b,highp float c,"
                                 "highp vec3 d){if(b>0.){return a;}return d;}void main(){wgf_lit(x,1.,1.,y);}";
    static const char model[] = "in vec3 v_world_pos;void main(){highp vec3 _2=normalize(v_normal)*(gl_FrontFacing?1.:"
                                "(-1.));highp vec3 color=(fs_scene[1].xyz*(_8+_7))*1.;}";
    const wgf_actor_t volume = wgf_light_volume_create(1, 1, 1, 1), decal = wgf_decal3d_create(0);
    char *text = wgf_gfx_priv_light_volumes->patch(custom);
    CHECK(text != NULL && strstr(text, "wgf_lit_live(highp vec3 a") != NULL);
    CHECK(text != NULL && strstr(text, "return d;}highp vec3 wgf_lit(") != NULL);
    CHECK(text != NULL && strstr(text, "main(){wgf_lit(x") != NULL);
    free(text);
    text = wgf_gfx_priv_light_volumes->patch(model);
    CHECK(text != NULL && strstr(text, "color=((fs_scene[1].xyz+wgf_baked(v_world_pos,_2))*(_8+_7))*1.;") != NULL);
    free(text);
    CHECK(wgf_gfx_priv_light_volumes->patch("void main(){gl=1.;}") == NULL);
    { /* every one that the layer has, with shadows, an environment, and decals linked */
        int unpatched = 0;
        const int patched = wgf_gfx_priv_layer3d_patch_all(&unpatched);
        CHECK(unpatched == 0);
#if defined(__EMSCRIPTEN__)
        (void)patched; /* the dummy backend's texts are OpenGL's, which a page's build doesn't have */
#else
        CHECK(patched == 2 * 3 * 24); /* with decals and without, by each form of the lights */
#endif
    }
    wgf_actor_destroy(decal, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(volume, WGF_ACTOR_DESTROY_CHILDREN);
}

int main(void)
{
    wgf_core_priv_init();
    wgf_platform_priv_set_size(640, 480);
    CHECK(wgf_gfx_priv_start());
    wgf_gfx_priv_enable_shadows();
    wgf_gfx_priv_enable_decals();
    wgf_gfx_priv_layer3d_set_environment_texts(wgf_gfx_priv_environment_shader_text);
    test_bake();
    test_tree();
    test_layer();
    test_patch();
    wgf_gfx_priv_stop();
    CHECK(wgf_gfx_priv_light_volumes == NULL);
    wgf_core_priv_shutdown();
    return failures == 0 ? 0 : 1;
}
