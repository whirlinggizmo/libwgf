#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <GLES3/gl3.h>
#include <emscripten.h>
#include <emscripten/html5.h>

#include "render/wgf_gfx_render_priv.h"
#include "render/wgf_gfx_shader_warm_priv.h"
#include "wgf_app.h"
#include "wgf_platform_priv.h"
#include "wgf_web_canvas.h"

/* What a draw is given on the web from the first 3D layer on (wgf_platform_sokol_impl.c), in a browser
 * (tools/run_in_browser.py), every draw read back.
 *   - A shader compiled ahead is compiled from the text that sokol_gfx compiles.
 *   - A shader's large block is in a uniform buffer: each of its vectors is written to a pixel of its own, for blocks
 *     that change and that return, hundreds in a frame, each written once.
 *   - A draw's vertices are in a vertex array: a color from vertices and one from instances, from buffers and places
 *     in them chosen at random, with indices and without, as buffers are written, deleted, and made again. */

#define LARGE 40 /* vectors */
#define SMALL 4
#define WIDTH (LARGE + SMALL + LARGE)
#define BUFFERS 12
#define COLORS 64 /* in each buffer */
#define FRAMES 4
#define ROWS 16 /* draws of vertices, read back together: a read sets sokol_gfx's state again, hiding errors in it */

static const char blocks_vertex[] =
    "#version 300 es\nvoid main() {\n"
    "    gl_Position = vec4(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0, 0.0, 1.0);\n}\n";
static const char blocks_fragment[] =
    "#version 300 es\nprecision highp float;\nuniform vec4 small[4];\nuniform highp vec4 large[40];\n"
    "uniform vec4 other[40];\n"
    "out vec4 color;\nvoid main() {\n    int x = int(gl_FragCoord.x);\n"
    "    color = x < 40 ? large[x] : x < 44 ? small[x - 40] : other[x - 44];\n}\n";
/* The corner is by the vertex's number, which an index buffer has from 0 to 2 or from 3 to 5. */
static const char vertices_vertex[] =
    "#version 300 es\nlayout(location=0) in vec4 of_vertex;\nlayout(location=1) in vec4 of_instance;\n"
    "flat out vec4 a;\nflat out vec4 b;\nvoid main() {\n    int corner = gl_VertexID % 3;\n"
    "    a = of_vertex;\n    b = of_instance;\n"
    "    gl_Position = vec4(corner == 1 ? 3.0 : -1.0, corner == 2 ? 3.0 : -1.0, 0.0, 1.0);\n}\n";
static const char vertices_fragment[] =
    "#version 300 es\nprecision highp float;\nflat in vec4 a;\nflat in vec4 b;\nout vec4 color;\n"
    "void main() {\n    color = gl_FragCoord.x < 1.0 ? a : b;\n}\n";

static float large[LARGE][4], small[SMALL][4], other[LARGE][4], kept[LARGE][4];
static unsigned char colors[BUFFERS][COLORS][4];
static sg_buffer buffers[BUFFERS], indices[2];
static unsigned index_base[2];
static sg_image image;
static sg_view view;
static sg_pipeline blocks, plain, indexed;
static unsigned seed = 1;
static unsigned char expected_row[ROWS][2][4];
static int failures, frames, rows;

/* The page's calls, counted from here on. */
EM_JS(void, count_calls, (void), {
    const calls = Module["wgfTestCalls"] = {};
    for (const name of ["uniform4fv", "bufferSubData", "bufferData", "vertexAttribPointer"]) {
        const call = GLctx[name];
        calls[name] = 0;
        GLctx[name] = function() {
            calls[name]++;
            return call.apply(GLctx, arguments);
        };
    }
})
EM_JS(int, take_calls, (const char *name), {
    const calls = Module["wgfTestCalls"], n = calls[UTF8ToString(name)];
    calls[UTF8ToString(name)] = 0;
    return n;
})

static void expect(int ok, const char *what)
{
    if (ok) return;
    printf("FAIL: %s\n", what);
    failures++;
}

static void expect_calls(const char *name, int least, int most, const char *what)
{
    const int n = take_calls(name);
    if (n >= least && n <= most) return;
    printf("FAIL: %s: %d call(s) of %s, not %d to %d\n", what, n, name, least, most);
    failures++;
}

/* The buffers written since it was last asked: a new one by bufferData, one of an earlier frame by bufferSubData. */
static int take_writes(void)
{
    return take_calls("bufferSubData") + take_calls("bufferData");
}

static unsigned next(unsigned below)
{
    seed = seed * 1103515245u + 12345u;
    return (seed >> 16) % below;
}

/* A vector of a new color, never the one it was. */
static void change(float *vector)
{
    int i;
    for (i = 0; i < 4; i++) vector[i] = (float)(((int)(vector[i] * 255.0f + 0.5f) + 1 + (int)next(200)) % 256) / 255.0f;
}

static void fill_colors(int buffer)
{
    int i, c;
    for (i = 0; i < COLORS; i++) {
        for (c = 0; c < 4; c++) colors[buffer][i][c] = (unsigned char)next(256);
    }
}

static void make_colors(int buffer)
{
    fill_colors(buffer);
    buffers[buffer] = sg_make_buffer(&(sg_buffer_desc){.data = SG_RANGE(colors[buffer])});
}

static void write_indices(int buffer, bool make)
{
    unsigned short data[6];
    int i;
    index_base[buffer] = make ? (unsigned)buffer * 3 : next(2) * 3;
    for (i = 0; i < 6; i++) data[i] = (unsigned short)((index_base[buffer] + (unsigned)i) % 6);
    if (make) {
        indices[buffer] = sg_make_buffer(&(sg_buffer_desc){.usage = {.index_buffer = true, .write_transient = true},
                                                           .size = sizeof(data)});
    }
    sg_write_buffer_transient(&(sg_write_buffer_desc){.src.data = SG_RANGE(data), .dst.buffer = indices[buffer],
                                                      .size = sizeof(data)});
}

static sg_pipeline make_pipeline(sg_shader shader, bool vertices, bool with_indices)
{
    sg_pipeline_desc desc = {.shader = shader, .sample_count = 1, .colors[0].pixel_format = SG_PIXELFORMAT_RGBA8,
                             .depth.pixel_format = SG_PIXELFORMAT_NONE};
    if (vertices) {
        desc.layout.buffers[1].step_func = SG_VERTEXSTEP_PER_INSTANCE;
        desc.layout.attrs[0] = (sg_vertex_attr_state){.buffer_index = 0, .format = SG_VERTEXFORMAT_UBYTE4N};
        desc.layout.attrs[1] = (sg_vertex_attr_state){.buffer_index = 1, .format = SG_VERTEXFORMAT_UBYTE4N};
    }
    if (with_indices) desc.index_type = SG_INDEXTYPE_UINT16;
    return sg_make_pipeline(&desc);
}

/* The texts the page compiles, retained from here on; and whether the second pair's fragment text is the first's, with
 * its large block declared as one. */
EM_JS(void, retain_sources, (void), {
    const sources = Module["wgfTestSources"] = [], call = GLctx.shaderSource;
    GLctx.shaderSource = function(shader, text) {
        sources.push(text);
        return call.apply(GLctx, arguments);
    };
})
EM_JS(int, sources_agree, (void), {
    const sources = Module["wgfTestSources"];
    return sources.length === 4 && sources[1] === sources[3] && sources[1].includes("large_block{") ? 1 : 0;
})

static sg_shader_desc blocks_desc(void)
{
    sg_shader_desc shader = {.vertex_func.source = blocks_vertex, .fragment_func.source = blocks_fragment};
    shader.uniform_blocks[0] = (sg_shader_uniform_block){
        .stage = SG_SHADERSTAGE_FRAGMENT, .size = sizeof(small), .layout = SG_UNIFORMLAYOUT_STD140,
        .glsl_uniforms[0] = {.type = SG_UNIFORMTYPE_FLOAT4, .array_count = SMALL, .glsl_name = "small"}};
    shader.uniform_blocks[3] = (sg_shader_uniform_block){
        .stage = SG_SHADERSTAGE_FRAGMENT, .size = sizeof(large), .layout = SG_UNIFORMLAYOUT_STD140,
        .glsl_uniforms[0] = {.type = SG_UNIFORMTYPE_FLOAT4, .array_count = LARGE, .glsl_name = "large"}};
    shader.uniform_blocks[1] = (sg_shader_uniform_block){
        .stage = SG_SHADERSTAGE_FRAGMENT, .size = sizeof(other), .layout = SG_UNIFORMLAYOUT_STD140,
        .glsl_uniforms[0] = {.type = SG_UNIFORMTYPE_FLOAT4, .array_count = LARGE, .glsl_name = "other"}};
    return shader;
}

static void make(void)
{
    const sg_shader_desc shader = blocks_desc();
    sg_shader made;
    int i;
    blocks = make_pipeline(sg_make_shader(&shader), false, false);
    made = sg_make_shader(&(sg_shader_desc){
        .vertex_func.source = vertices_vertex, .fragment_func.source = vertices_fragment,
        .attrs = {{.base_type = SG_SHADERATTRBASETYPE_FLOAT}, {.base_type = SG_SHADERATTRBASETYPE_FLOAT}}});
    plain = make_pipeline(made, true, false);
    indexed = make_pipeline(made, true, true);
    image = sg_make_image(&(sg_image_desc){.usage.color_attachment = true, .width = WIDTH, .height = ROWS,
                                           .pixel_format = SG_PIXELFORMAT_RGBA8, .sample_count = 1});
    view = sg_make_view(&(sg_view_desc){.color_attachment.image = image});
    for (i = 0; i < BUFFERS; i++) make_colors(i);
    for (i = 0; i < 2; i++) write_indices(i, true);
}

/* One draw with the blocks as they are, and every vector read back. */
static void draw_blocks(const char *what)
{
    static unsigned char rgba[ROWS * WIDTH * 4];
    int i, c;
    sg_begin_pass(&(sg_pass){.attachments.colors[0] = view});
    sg_apply_pipeline(blocks);
    sg_apply_uniforms(0, &SG_RANGE(small));
    sg_apply_uniforms(1, &SG_RANGE(other));
    sg_apply_uniforms(3, &SG_RANGE(large));
    sg_draw(0, 3, 1);
    sg_end_pass();
    expect(wgf_platform_priv_read_image(image, WIDTH, ROWS, rgba), what);
    for (i = 0; i < WIDTH; i++) {
        const float *vector = i < LARGE ? large[i] : i < LARGE + SMALL ? small[i - LARGE] : other[i - LARGE - SMALL];
        for (c = 0; c < 4; c++) {
            const int expected = (int)(vector[c] * 255.0f + 0.5f);
            if (rgba[i * 4 + c] == expected) continue;
            printf("FAIL: %s: vector %d's %d is %d, not %d\n", what, i, c, rgba[i * 4 + c], expected);
            failures++;
            return;
        }
    }
}

/* One draw of colors from two buffers, each at a place in it, to a row of its own: a flat color is a triangle's last
 * vertex's. */
static void draw_vertices(int of_vertex, unsigned vertex_at, int of_instance, unsigned instance_at, int with_indices)
{
    const unsigned last = with_indices >= 0 ? index_base[with_indices] + 2 : 2;
    sg_bindings bindings = {.vertex_buffers = {buffers[of_vertex], buffers[of_instance]},
                            .vertex_buffer_offsets = {(int)vertex_at * 4, (int)instance_at * 4}};
    if (with_indices >= 0) bindings.index_buffer = indices[with_indices];
    memcpy(expected_row[rows][0], colors[of_vertex][vertex_at + last], 4);
    memcpy(expected_row[rows][1], colors[of_instance][instance_at], 4);
    sg_begin_pass(&(sg_pass){.attachments.colors[0] = view, .action.colors[0].load_action = SG_LOADACTION_LOAD});
    sg_apply_viewport(0, rows, WIDTH, 1, false);
    sg_apply_pipeline(with_indices >= 0 ? indexed : plain);
    sg_apply_bindings(&bindings);
    sg_draw(0, 3, 1);
    sg_end_pass();
    rows++;
}

/* The rows drawn, read back. They may be read from the first or from the last. */
static void check_rows(const char *what)
{
    static unsigned char rgba[ROWS][WIDTH][4];
    int i, wrong = 0, wrong_turned = 0;
    expect(wgf_platform_priv_read_image(image, WIDTH, ROWS, rgba[0][0]), what);
    for (i = 0; i < rows; i++) {
        wrong += memcmp(rgba[i], expected_row[i], 8) != 0;
        wrong_turned += memcmp(rgba[ROWS - 1 - i], expected_row[i], 8) != 0;
    }
    if (wrong > 0 && wrong_turned > 0) {
        printf("FAIL: %s: %d of %d draw(s)\n", what, wrong < wrong_turned ? wrong : wrong_turned, rows);
        failures++;
    }
    rows = 0;
}

static void test_blocks(void)
{
    int i, n;
    for (i = 0; i < LARGE; i++) change(other[i]); /* a block where the frame before had what both ended with */
    memcpy(large, other, sizeof(large));
    for (i = 0; i < SMALL; i++) change(small[i]);
    take_calls("uniform4fv");
    take_writes();
    draw_blocks("a frame's first");
    expect(take_writes() == 1, "a new block, in two places, is written once");
    memcpy(kept, large, sizeof(kept));
    draw_blocks("nothing changed");
    expect(take_writes() == 0, "nothing changed, nothing written");
    change(large[LARGE - 1]);
    draw_blocks("the last vector");
    expect(take_writes() == 1, "the last vector changed: written once");
    expect_calls("uniform4fv", 0, 1, "a large block isn't sent");
    memcpy(large, kept, sizeof(kept));
    draw_blocks("a block again");
    expect(take_writes() == 0, "a block again isn't written");
    for (n = 0; n < 500 && failures == 0; n++) {
        change(large[next(LARGE)]);
        if (next(3) == 0) change(small[next(SMALL)]);
        draw_blocks("many in a frame");
    }
    memcpy(large, kept, sizeof(kept));
    take_calls("bufferSubData");
    take_writes();
    draw_blocks("the first again");
    expect(take_writes() == 0, "the first again isn't written");
}

static void test_vertices(void)
{
    int i, n;
    for (i = 0; i < 2; i++) { /* each retained the second time */
        draw_vertices(0, 0, 1, 0, 0);
        draw_vertices(2, 4, 3, 5, -1);
    }
    take_calls("vertexAttribPointer");
    draw_vertices(0, 0, 1, 0, 0);
    expect_calls("vertexAttribPointer", 0, 0, "a setup again");
    draw_vertices(0, 0, 1, 7, 0);
    expect_calls("vertexAttribPointer", 1, 1, "its instances elsewhere");
    /* drawn once each, so in the one array, which has the first's indices as others are written */
    write_indices(1, true);
    draw_vertices(6, 1, 7, 9, 1);
    write_indices(0, true);
    draw_vertices(7, 2, 6, 9, 1);
    check_rows("the setups in turn");
    for (n = 0; n < 4000 && failures == 0; n++) {
        const unsigned what = next(60);
        if (what == 0) {
            const int gone = (int)next(BUFFERS);
            sg_destroy_buffer(buffers[gone]);
            make_colors(gone);
        } else if (what == 1) {
            const int gone = (int)next(2);
            sg_destroy_buffer(indices[gone]);
            write_indices(gone, true);
        }
        draw_vertices((int)next(BUFFERS), next(4), (int)next(BUFFERS), next(COLORS), (int)next(3) - 1);
        if (rows == ROWS) check_rows("any setups");
    }
}

/* A shader compiled ahead (wgf_gfx_priv_shader_warm) is the text sokol_gfx then compiles: another text would be
 * compiled as it is first drawn with, a frame of 60 to 170 ms for each shader from an empty cache. And it is
 * compiled ahead once, however often it is asked for: it is known by the layer's text, not by the text compiled. */
static void test_warm(void)
{
    const sg_shader_desc shader = blocks_desc();
    retain_sources();
    void *held[64];
    int i;
    wgf_gfx_priv_shader_warm(blocks_vertex, blocks_fragment);
    /* asked again, it isn't compiled again, with the texts it was compiled from at other places in memory */
    for (i = 0; i < 64; i++) held[i] = malloc((size_t)(i + 1) * 16);
    wgf_gfx_priv_shader_warm(blocks_vertex, blocks_fragment);
    for (i = 0; i < 64; i++) free(held[i]);
    sg_destroy_shader(sg_make_shader(&shader));
    expect(sources_agree(), "a shader is compiled ahead once, as it is compiled after");
}

static void on_frame(void *user)
{
    (void)user;
    if (wgf_gfx_priv_is_in_frame()) wgf_gfx_priv_end_frame();
    if (frames == 0) {
        make(); /* before what is tested is on: its state is carried over */
        draw_vertices(4, 1, 5, 2, 1);
        wgf_platform_priv_keep_uniforms();
        sg_destroy_buffer(buffers[4]);
        sg_destroy_buffer(buffers[5]);
        rows = 0;
        draw_blocks("without vertices, as those before are deleted");
        make();
        test_warm();
        count_calls();
    } else {
        write_indices(0, false);
    }
    test_blocks();
    test_vertices();
    expect(emscripten_webgl_get_current_context() != 0 && glGetError() == GL_NO_ERROR, "GL doesn't have an error");
    if (failures > 0 || ++frames == FRAMES) emscripten_force_exit(failures == 0 ? 0 : 1);
}

int main(void)
{
    web_canvas_set_size(64, 32);
    wgf_app_run(NULL, NULL, on_frame, NULL, NULL);
    return 0;
}
