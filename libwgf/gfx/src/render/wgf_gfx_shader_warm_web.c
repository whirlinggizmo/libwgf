#include "render/wgf_gfx_shader_warm_priv.h"

#include <emscripten/em_js.h>
#include <stdlib.h>
#include "wgf_platform_priv.h"

/* Whether the two sources' program has ended its linking, started by the first call. A browser
 * that compiles on its own threads reports it (KHR_parallel_shader_compile); in another the
 * linking is done where the GPU's commands are, so a fence after it has passed once it is
 * done. A program refused, or one that 300 frames didn't end, is reported as ended: sokol's own
 * compiling then reports why. */
EM_JS(int, wgf_gfx_js_shader_warm, (const char *of_vertex, const char *of_fragment, const char *vertex,
                                   const char *fragment), {
    var gl = GLctx;
    if (!gl || gl.isContextLost()) return 1;
    var all = Module.wgfWarmShaders || (Module.wgfWarmShaders = new Map());
    var key = of_vertex + ' ' + of_fragment; /* the layer's own texts' places: the texts compiled are made each call */
    var warm = all.get(key);
    if (!warm || warm.gl !== gl) {
        var compiled = function(type, source) {
            var shader = gl.createShader(type);
            gl.shaderSource(shader, UTF8ToString(source));
            gl.compileShader(shader);
            return shader;
        };
        var program = gl.createProgram();
        var parts = [ compiled(gl.VERTEX_SHADER, vertex), compiled(gl.FRAGMENT_SHADER, fragment) ];
        parts.forEach(function(part) { gl.attachShader(program, part); });
        gl.linkProgram(program);
        parts.forEach(function(part) { gl.deleteShader(part); });
        warm = { gl: gl, program: program, polls: 0, parallel: gl.getExtension('KHR_parallel_shader_compile') };
        warm.fence = warm.parallel ? null : gl.fenceSync(gl.SYNC_GPU_COMMANDS_COMPLETE, 0);
        gl.flush();
        all.set(key, warm);
        return 0;
    }
    var ended = warm.parallel ? gl.getProgramParameter(warm.program, 0x91B1 /* COMPLETION_STATUS_KHR */)
                              : !warm.fence || gl.getSyncParameter(warm.fence, gl.SYNC_STATUS) === gl.SIGNALED;
    if (!ended && ++warm.polls < 300) return 0;
    /* the program is left until a second later: the cache may contain it only while it lives */
    all.delete(key);
    if (warm.fence) gl.deleteSync(warm.fence);
    setTimeout(function() { gl.deleteProgram(warm.program); }, 1000);
    return 1;
})

static bool none;

void wgf_gfx_priv_shader_warm_none(void)
{
    none = true;
}

bool wgf_gfx_priv_shader_is_warmed(void)
{
    return !none;
}

/* The texts are warmed as sokol_gfx will compile them: the platform changes a large uniform block's declaration. */
bool wgf_gfx_priv_shader_warm(const char *vertex, const char *fragment)
{
    char *vertex_text, *fragment_text;
    bool ended;
    if (none) return true;
    vertex_text = wgf_platform_priv_shader_text(vertex);
    fragment_text = wgf_platform_priv_shader_text(fragment);
    ended = wgf_gfx_js_shader_warm(vertex, fragment, vertex_text != NULL ? vertex_text : vertex,
                                   fragment_text != NULL ? fragment_text : fragment) != 0;
    free(vertex_text);
    free(fragment_text);
    return ended;
}
