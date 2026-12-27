#include <stdio.h>

#include <GLES3/gl3.h>
#include <emscripten.h>

#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_layer3d.h"
#include "wgf_light.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_render.h"
#include "wgf_resource.h"
#include "wgf_time.h"
#include "wgf_web_canvas.h"

/* Shaders waited for and built ahead, in a browser (tools/run_in_browser.py), which builds them on its own time:
 * a model isn't drawn until its is there, and is counted meanwhile; and once a layer's are built ahead, a light
 * of another kind doesn't have any built. */

static int failures, stage;
static double entered;
static wgf_actor_t layer, model;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

/* The programs the page has asked the browser to link. */
EM_JS(void, count_links, (void), {
    const link = GLctx.linkProgram.bind(GLctx);
    Module.links = 0;
    GLctx.linkProgram = (program) => { Module.links++; link(program); };
})
EM_JS(int, links, (void), { return Module.links; })

static int green(void)
{
    unsigned char rgba[4] = {0, 0, 0, 0};
    glReadPixels(100, 100, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return rgba[1];
}

static void add_light(float specular)
{
    const wgf_actor_t light = wgf_light_create(WGF_LIGHT_TYPE_POINT);
    wgf_light_set_specular(light, specular);
    wgf_light_set_intensity(light, 20.0f);
    wgf_actor_set_position(light, 0, 0, 3);
    wgf_actor_set_parent(light, layer);
}

static void enter(int next)
{
    stage = next;
    entered = wgf_time_get_seconds();
}

static void on_frame(void *user)
{
    static int before, frames;
    const double waited = wgf_time_get_seconds() - entered;
    (void)user;
    if (stage == 0) { /* the first frame: its shader is asked for as it is drawn */
        count_links();
        wgf_layer3d_draw(layer);
        enter(1);
        return;
    }
    wgf_layer3d_draw(layer);
    wgf_gfx_priv_end_frame(); /* submitted now, so that its pixels are read */
    if (waited > 20.0) {
        printf("stage %d, %d waiting, green %d\n", stage, wgf_render_get_waiting_count(), green());
        expect(0, "a stage didn't end in 20 s");
        stage = 9;
    } else if (stage == 1) {
        if (++frames == 1) {
            expect(wgf_render_get_waiting_count() == 1 && green() == 0, "not drawn yet, and counted");
        }
        if (wgf_render_get_waiting_count() == 0 && green() > 100) {
            expect(wgf_layer3d_prepare_shaders(layer, WGF_LAYER3D_CHANGE_HIGHLIGHTS) == 2 &&
                       wgf_render_get_waiting_count() == 2,
                   "the two for lights of another highlight, awaited");
            enter(2);
        }
    } else if (stage == 2 && wgf_render_get_waiting_count() == 0) {
        before = links();
        expect(before >= 6, "each linked ahead, and as sokol's");
        add_light(0.0f); /* a mix, where there was a whole one */
        frames = 0;
        enter(3);
    } else if (stage == 3 && ++frames > 10) {
        expect(links() == before && wgf_render_get_waiting_count() == 0 && green() > 100,
               "a light without a highlight: drawn at once, nothing linked");
        stage = 9;
    }
    if (stage == 9) {
        printf("wgf_gfx_prepare_web_test: %s\n", failures == 0 ? "PASS" : "FAIL");
        emscripten_force_exit(failures == 0 ? 0 : 1);
    }
}

int main(void)
{
    const wgf_actor_t camera = wgf_camera3d_create();
    const wgf_mesh_t quad = wgf_mesh_create_cube(4, 4, 1);
    const wgf_material_t material = wgf_material_create(WGF_MATERIAL_SHADING_PBR);
    web_canvas_set_size(200, 200);
    layer = wgf_layer3d_create();
    wgf_layer3d_set_ambient(layer, WGF_COLOR_WHITE, 1.0f);
    wgf_actor_set_position(camera, 0, 0, 6);
    wgf_actor_set_parent(camera, layer);
    wgf_layer3d_set_camera(layer, camera);
    wgf_material_set_color(material, "base_color", WGF_COLOR_GREEN);
    model = wgf_model_create(quad);
    wgf_model_set_material(model, 0, material);
    wgf_actor_set_parent(model, layer);
    wgf_resource_release(quad);
    wgf_resource_release(material);
    add_light(1.0f);
    wgf_app_run(NULL, NULL, on_frame, NULL, NULL);
    return 0;
}
