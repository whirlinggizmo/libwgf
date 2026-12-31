/* The sokol implementations, compiled once for the whole library, as wgrender's
 * wgr_sokol_impl.c: gfx and gl (immediate mode drawing), and, with a window,
 * app, app_utils (window size, style, visibility, and focus, from
 * deps/sokol_utils), and glue. The backend is the build's (CMakeLists.txt):
 * OpenGL core natively, WebGL2 or WebGPU on the web, and the dummy backend, with no
 * GPU, in a headless build, which doesn't have a window either. Compiled with warnings off:
 * they aren't libwgf's to fix. fontstash and stb are gfx's (wgf_gfx_*_impl.c), and
 * sokol_time core's (wgf_core_sokol_impl.c). */
#define _POSIX_C_SOURCE 200809L /* clock_gettime, under strict C11 */
#define SOKOL_IMPL
#if defined(__ANDROID__)
/* sokol_app owns the entry on Android, which a shared library exports: the activity's start
 * (wgf_platform_system_android.c's sokol_main calls the application's main) */
#include <android/native_activity.h>
__attribute__((visibility("default"))) void ANativeActivity_onCreate(ANativeActivity *activity, void *saved_state,
                                                                     size_t saved_state_size);
#else
#define SOKOL_NO_ENTRY /* the application has its own main, which calls wgf_app_run */
#endif
/* sokol's Windows GL loader, and one call more it doesn't load: a render target read back */
#define SG_GL_FUNCS_EXT                                                                                                \
    _SG_XMACRO(glReadPixels, void,                                                                                     \
               (GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void *data))
/* On OpenGL ES (the web and Android), a target's depth and stencil in 32 bits a sample, 24 of them depth, where
 * sokol_gfx has 64, 32 of them depth: the depth isn't reversed, so a float's extra digits are near the camera,
 * where they aren't required. 142 MB became 71 for a 2880 by 1620 target of 4 samples. GL's own header first, or it
 * would define the names again. */
#if defined(SOKOL_GLES3)
#include <GLES3/gl3.h>
#undef GL_DEPTH32F_STENCIL8
#define GL_DEPTH32F_STENCIL8 GL_DEPTH24_STENCIL8
#undef GL_FLOAT_32_UNSIGNED_INT_24_8_REV
#define GL_FLOAT_32_UNSIGNED_INT_24_8_REV GL_UNSIGNED_INT_24_8
#endif
/* sokol_gfx's own sg_apply_pipeline by another name here, and libwgf's in its place, which every draw calls,
 * sokol_gl's too: a pass into an image of another format than the screen's requires its pipelines of that
 * format, so what is applied in one may be exchanged (wgf_platform_priv_set_pipeline_exchange). */
#define sg_apply_pipeline sokol_apply_pipeline
/* And its uniforms' and its shutdown the same way: a uniform block its shader has already isn't sent (below). */
#define sg_apply_uniforms sokol_apply_uniforms
#define sg_shutdown sokol_shutdown
#if defined(SOKOL_GLES3) && defined(__EMSCRIPTEN__)
/* On the web, an attribute's divisor too, which sokol_gfx sets with each of its pointers (below). */
#include <GLES3/gl3.h>
static void set_divisor(GLuint index, GLuint divisor);
#define glVertexAttribDivisor set_divisor
#include "sokol_gfx.h"
#undef glVertexAttribDivisor
#else
#include "sokol_gfx.h"
#endif
#undef sg_apply_pipeline
#undef sg_apply_uniforms
#undef sg_shutdown
SOKOL_GFX_API_DECL void sg_apply_pipeline(sg_pipeline pip);
SOKOL_GFX_API_DECL void sg_apply_uniforms(int ub_slot, const sg_range *data);
SOKOL_GFX_API_DECL void sg_shutdown(void);
static sg_pipeline (*exchange)(sg_pipeline pipeline);

void wgf_platform_priv_set_pipeline_exchange(sg_pipeline (*hook)(sg_pipeline pipeline))
{
    exchange = hook;
}

void sg_apply_pipeline(sg_pipeline pip)
{
    sokol_apply_pipeline(exchange != NULL ? exchange(pip) : pip);
}

#if defined(SOKOL_GLES3) && defined(__EMSCRIPTEN__)
#define ATTRIBUTES SG_MAX_VERTEX_ATTRIBUTES

/* What each attribute's divisor is, in sokol_gfx's one vertex array: plus 1, 0 where it isn't known. */
static GLuint divisors[ATTRIBUTES];

/* A draw of another mesh sets every attribute's pointer again, and with it a divisor that is what it was: in the
 * ARPG's hall, a fifth of a frame's calls. */
static void set_divisor(GLuint index, GLuint divisor)
{
    if (index < ATTRIBUTES && divisors[index] == divisor + 1) return;
    glVertexAttribDivisor(index, divisor);
    if (index < ATTRIBUTES) divisors[index] = divisor + 1;
}

static void forget_divisors(void)
{
    memset(divisors, 0, sizeof(divisors));
}
#else
static void forget_divisors(void)
{
}
#endif

/* ---- the uniforms a shader has already -------------------------------------------------
 *
 * GL retains a program's uniforms from one draw to the next, and a frame's draws share most of
 * them (its camera, its shadows, a material's values), so a block equal to the last its shader
 * was sent isn't sent again, and one that differs is sent as far as it does: what changes with
 * each draw is best first in its block. On the web each one is copied into the browser's command
 * queue, and once the queue is full a call waits for the GPU to be done with an earlier frame.
 * What was sent is retained by the shader's slot, for the shader of that id alone. The other
 * backends send every block, as their uniforms don't outlast a draw.
 *
 * It is done from the first 3D layer on (wgf_platform_priv_keep_uniforms): a frame without one sends
 * little, so its application doesn't link this. What it is reached through isn't static, as the
 * compiler would see its one value in this file, and link it all the same. */
typedef struct wgf_platform_priv_sent_t {
    void (*apply)(int ub_slot, const sg_range *data);
    void (*forget)(void);
    void (*free)(void);
} wgf_platform_priv_sent_t;
extern const wgf_platform_priv_sent_t *wgf_platform_priv_sent;
const wgf_platform_priv_sent_t *wgf_platform_priv_sent;

void sg_apply_uniforms(int ub_slot, const sg_range *data)
{
    if (wgf_platform_priv_sent != NULL) wgf_platform_priv_sent->apply(ub_slot, data);
    else sokol_apply_uniforms(ub_slot, data);
}

void sg_shutdown(void)
{
    sokol_shutdown();
    forget_divisors();
    if (wgf_platform_priv_sent != NULL) wgf_platform_priv_sent->free(); /* a shader's id may be another's after */
}

#if defined(_SOKOL_ANY_GL)
#include <stdlib.h>

typedef struct sent_t {
    uint32_t shader; /* whose blocks these are, 0 none */
    unsigned blocks; /* a bit for each block sent */
    int at[SG_MAX_UNIFORMBLOCK_BINDSLOTS]; /* a block's place in `bytes` */
    unsigned char *bytes;
} sent_t;

static sent_t *sent; /* by shader slot, as many as sokol's pool */
static int sent_count;

static void forget_sent(void)
{
    int i;
    for (i = 0; i < sent_count; i++) sent[i].shader = 0;
}

static void free_sent(void)
{
    int i;
    for (i = 0; i < sent_count; i++) free(sent[i].bytes);
    free(sent);
    sent = NULL;
    sent_count = 0;
}

/* The shader's record, made or made again when its slot was another's; NULL without memory. */
static sent_t *sent_of(const _sg_shader_t *shader)
{
    const int slot = (int)(shader->slot.id & _SG_SLOT_MASK);
    sent_t *of;
    int i, size = 0;
    if (sent == NULL) {
        sent = (sent_t *)calloc((size_t)_sg.pools.shader_pool.size, sizeof(sent_t));
        if (sent == NULL) return NULL;
        sent_count = _sg.pools.shader_pool.size;
    }
    of = &sent[slot];
    if (of->shader == shader->slot.id) return of;
    for (i = 0; i < SG_MAX_UNIFORMBLOCK_BINDSLOTS; i++) {
        of->at[i] = size;
        size += (int)shader->cmn.uniform_blocks[i].size;
    }
    free(of->bytes);
    of->bytes = (unsigned char *)malloc((size_t)size);
    of->shader = of->bytes != NULL ? shader->slot.id : 0;
    of->blocks = 0;
    return of->bytes != NULL ? of : NULL;
}

static void apply_differing(int ub_slot, const sg_range *data)
{
    const unsigned bit = 1u << ub_slot;
    const _sg_shader_t *shader;
    sent_t *of;
    if (!_sg.cur_pass.valid || _sg_skipdraw_pip_ub(ub_slot)) { /* it doesn't send any */
        sokol_apply_uniforms(ub_slot, data);
        return;
    }
    shader = _sg_shader_ref_ptr(&_sg_pipeline_ref_ptr(&_sg.cur_pip)->cmn.shader);
    of = data->size == shader->cmn.uniform_blocks[ub_slot].size ? sent_of(shader) : NULL;
    if (of != NULL && (of->blocks & bit) != 0) {
        const _sg_gl_uniform_block_t *block = &shader->gl.uniform_blocks[ub_slot];
        const _sg_gl_uniform_t *whole = &block->uniforms[0];
        unsigned char *had = of->bytes + of->at[ub_slot];
        const unsigned char *now = (const unsigned char *)data->ptr;
        size_t end = data->size;
        while (end >= 16 && memcmp(had + end - 16, now + end - 16, 16) == 0) end -= 16;
        /* sokol-shdc writes a block as one array of vectors, whose first ones can be sent alone */
        if (end == 0 || (block->num_uniforms == 1 && whole->type == SG_UNIFORMTYPE_FLOAT4 && whole->offset == 0)) {
#if defined(SOKOL_DEBUG)
            _sg.validate.applied_bindings_and_uniforms |= bit; /* a draw's validation requires every block applied */
#endif
            if (end == 0 || whole->gl_loc == -1) return;
            glUniform4fv(whole->gl_loc, (GLsizei)(end / 16 < whole->count ? end / 16 : whole->count),
                         (const GLfloat *)data->ptr);
            _sg_stats_inc(gl.num_uniform);
            memcpy(had, now, end);
            return;
        }
    }
    sokol_apply_uniforms(ub_slot, data);
    if (of == NULL || _sg_skipdraw_pip_ub(ub_slot)) return;
    memcpy(of->bytes + of->at[ub_slot], data->ptr, data->size);
    of->blocks |= bit;
}

void wgf_platform_priv_keep_uniforms(void)
{
    static const wgf_platform_priv_sent_t hooks = {apply_differing, forget_sent, free_sent};
    wgf_platform_priv_sent = &hooks;
}
#else
void wgf_platform_priv_keep_uniforms(void)
{
}
#endif

#include "util/sokol_gl.h"
#if !defined(SOKOL_DUMMY_BACKEND)
#if defined(__EMSCRIPTEN__)
/* The page's pixel ratio as sokol_app reads it, as the window opens and as it is resized, by a zoom too: the canvas's
 * pixels, the DPI scale, the pointer, and touches are all by this one, so the application's limit is held here. */
#include <emscripten/html5.h>
#include "wgf_window.h"
static double limited_pixel_ratio(void)
{
    const double ratio = emscripten_get_device_pixel_ratio(), most = (double)wgf_window_get_max_dpi_scale();
    return most > 0.0 && ratio > most ? most : ratio;
}
#define emscripten_get_device_pixel_ratio limited_pixel_ratio
#endif
#include "sokol_app.h"
#include "sokol_app_utils.h"
#include "sokol_glue.h"
#endif

#if defined(__ANDROID__) && !defined(SOKOL_DUMMY_BACKEND)
struct ANativeWindow *wgf_platform_priv_android_window(void)
{
    return _sapp.android.current.window;
}

/* sokol_app doesn't set the swap interval on Android, where the driver's default is 1 (vsync):
 * the application's (no vsync is 0), on the surface sokol made, once each. */
void wgf_platform_priv_android_apply_vsync(void)
{
    static EGLSurface applied = EGL_NO_SURFACE;
    if (_sapp.android.surface == EGL_NO_SURFACE || _sapp.android.surface == applied) return;
    eglSwapInterval(_sapp.android.display, _sapp.desc.disable_vsync ? 0 : _sapp.desc.swap_interval);
    applied = _sapp.android.surface;
}

/* A key's event, raised as sokol_app raises its own (sokol_app reads no key on Android but Back):
 * a key down or up (`code` a sapp_keycode, `modifiers` sokol's, `repeat` an auto-repeat), or a
 * typed character (`code` its Unicode); false while sokol doesn't deliver events yet. */
bool wgf_platform_priv_android_key(int type, int code, unsigned modifiers, bool repeat)
{
    if (!_sapp_events_enabled()) return false;
    _sapp_init_event((sapp_event_type)type);
    if (type == SAPP_EVENTTYPE_CHAR) {
        _sapp.event.char_code = (uint32_t)code;
    } else {
        _sapp.event.key_code = (sapp_keycode)code;
    }
    _sapp.event.key_repeat = repeat;
    _sapp.event.modifiers = modifiers;
    _sapp_call_event(&_sapp.event);
    return true;
}
#endif

#if (defined(SOKOL_GLCORE) || defined(SOKOL_GLES3)) && !defined(SOKOL_DUMMY_BACKEND) && !defined(__EMSCRIPTEN__)
/* The window's framebuffer, bound to be read, resolved into one without samples, which is bound in its place: what a
 * read of samples returns is the driver's choice, and Mesa's returns one of each pixel's, its edges hard. Where the
 * driver refuses, the window's stays bound. */
static void resolve_screen(int width, int height, GLuint *framebuffer, GLuint *buffer)
{
    const GLuint window = (GLuint)sglue_swapchain().gl.framebuffer;
    int i;
    for (i = 0; i < 16 && glGetError() != GL_NO_ERROR; i++) {
    }
    glGenRenderbuffers(1, buffer);
    glBindRenderbuffer(GL_RENDERBUFFER, *buffer);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 0, GL_RGBA8, width, height);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glGenFramebuffers(1, framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, *framebuffer);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, *buffer);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, window);
    glDisable(GL_SCISSOR_TEST); /* set again by sg_reset_state_cache */
    glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, glGetError() == GL_NO_ERROR ? *framebuffer : window);
}
#endif

/* wgf_platform_priv_read_screen, as read_image: the window's own framebuffer bound for the
 * read, its samples resolved, then the one bound before. A browser resolves a canvas's itself. */
bool wgf_platform_priv_read_screen(int width, int height, unsigned char *rgba)
{
#if (defined(SOKOL_GLCORE) || defined(SOKOL_GLES3)) && !defined(SOKOL_DUMMY_BACKEND)
    GLint bound = 0;
#if !defined(__EMSCRIPTEN__)
    GLuint framebuffer = 0, buffer = 0;
#endif
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)sglue_swapchain().gl.framebuffer);
#if !defined(__EMSCRIPTEN__)
    if (sapp_sample_count() > 1) resolve_screen(width, height, &framebuffer, &buffer);
#endif
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)bound);
#if !defined(__EMSCRIPTEN__)
    if (framebuffer != 0) {
        glDeleteFramebuffers(1, &framebuffer);
        glDeleteRenderbuffers(1, &buffer);
    }
#endif
    sg_reset_state_cache();
    return true;
#else
    (void)width, (void)height, (void)rgba;
    return false;
#endif
}

/* wgf_platform_priv_read_image (wgf_platform_priv.h, not included: it would include
 * sokol's headers again, here where they are implemented, and sokol_app's headless): GL's
 * own read, the image's texture on a framebuffer of its own, read, and let go of, the
 * framebuffer bound before it bound again and sokol informed that its state has changed. */
bool wgf_platform_priv_read_image(sg_image image, int width, int height, unsigned char *rgba)
{
#if defined(SOKOL_GLCORE) || defined(SOKOL_GLES3)
    const sg_gl_image_info info = sg_gl_query_image_info(image);
    const GLuint texture = info.tex[info.active_slot];
    GLint bound = 0;
    GLuint framebuffer = 0;
    bool read;
    if (texture == 0 || info.tex_target != GL_TEXTURE_2D) return false;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound);
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    read = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (read) glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)bound);
    glDeleteFramebuffers(1, &framebuffer);
    sg_reset_state_cache();
    return read;
#else
    (void)image, (void)width, (void)height, (void)rgba;
    return false;
#endif
}

/* ---- a lost GPU context (wgf_platform_priv.h, "The GPU's context") ----------------------
 *
 * WebGL2 alone loses its context. sokol_gfx doesn't have anything for it, so its objects are made
 * again here in place, under their ids, by the GL backend's own creates on the slots sokol
 * retains: the ids gfx, sokol_gl, and sokol_fontstash store stay good, and a pipeline (on GL
 * only state, its shader's program found again by name) doesn't require anything. What a create requires
 * that sokol doesn't retain is retained from the creates, on sokol's trace hooks: every shader's
 * description, its strings copied (a custom shader frees its sources once made), and the
 * data an immutable buffer or image was made with when it is small; everything else comes
 * back empty for its owner to fill. Natively (Android's OpenGL ES 3 too), and on the web's other
 * backends, it doesn't retain or do anything. */
#if defined(SOKOL_GLES3) && defined(__EMSCRIPTEN__)
#include <stdlib.h>

void wgf_platform_priv_gpu_reset(void); /* wgf_platform_system_web.c: Emscripten's side */

#define KEPT_MAX 16384 /* bytes: the placeholder checker's 64 by 64 texels, and anything smaller */

typedef struct kept_bytes_t {
    sg_range data; /* an image's levels, one after another as it was made with them, or a buffer's bytes: below */
    unsigned char bytes[];
} kept_bytes_t;

static struct {
    bool on;
    sg_trace_hooks before; /* the hooks installed before (gfx's stats), called first */
    kept_bytes_t **buffers, **images; /* by slot, as big as sokol's pools */
    sg_shader_desc **shaders;
    int buffer_count, image_count, shader_count;
} kept;

static int slot_of(uint32_t id, int count)
{
    const int slot = (int)(id & _SG_SLOT_MASK);
    return slot > 0 && slot < count ? slot : 0;
}

static void forget(void **table, int count, uint32_t id)
{
    const int slot = slot_of(id, count);
    if (table == NULL || slot == 0) return;
    free(table[slot]);
    table[slot] = NULL;
}

/* `data` copied, or NULL when there isn't one or more than KEPT_MAX bytes of it. */
static kept_bytes_t *copy_data(const sg_range *data)
{
    kept_bytes_t *copy;
    if (data->ptr == NULL || data->size == 0 || data->size > KEPT_MAX) return NULL;
    copy = (kept_bytes_t *)calloc(1, sizeof(kept_bytes_t) + data->size);
    if (copy == NULL) return NULL;
    memcpy(copy->bytes, data->ptr, data->size);
    copy->data.ptr = copy->bytes;
    copy->data.size = data->size;
    return copy;
}

static void keep_buffer(const sg_buffer_desc *desc, sg_buffer result, void *user)
{
    const int slot = slot_of(result.id, kept.buffer_count);
    if (kept.before.make_buffer != NULL) kept.before.make_buffer(desc, result, user);
    if (!kept.on || slot == 0) return;
    free(kept.buffers[slot]);
    kept.buffers[slot] = sg_query_buffer_state(result) == SG_RESOURCESTATE_VALID ? copy_data(&desc->data) : NULL;
}

static void keep_image(const sg_image_desc *desc, sg_image result, void *user)
{
    const int slot = slot_of(result.id, kept.image_count);
    if (kept.before.make_image != NULL) kept.before.make_image(desc, result, user);
    if (!kept.on || slot == 0) return;
    free(kept.images[slot]);
    kept.images[slot] = sg_query_image_state(result) == SG_RESOURCESTATE_VALID ? copy_data(&desc->data) : NULL;
}

/* A string's room in a copy, and the copy made there. */
static size_t string_room(const char *s)
{
    return s != NULL ? strlen(s) + 1 : 0;
}

static const char *copy_string(const char *s, char **at)
{
    char *copy;
    if (s == NULL) return NULL;
    copy = *at;
    memcpy(copy, s, strlen(s) + 1);
    *at += strlen(s) + 1;
    return copy;
}

/* What the GL backend's create reads of a shader's description, its strings (sources, and
 * attribute, uniform, and texture names) copied after it; what it doesn't read let go of. */
static void keep_shader(const sg_shader_desc *desc, sg_shader result, void *user)
{
    const int slot = slot_of(result.id, kept.shader_count);
    sg_shader_desc *copy;
    size_t room = sizeof(sg_shader_desc);
    char *at;
    int i, u;
    if (kept.before.make_shader != NULL) kept.before.make_shader(desc, result, user);
    if (!kept.on || slot == 0) return;
    free(kept.shaders[slot]);
    kept.shaders[slot] = NULL;
    if (sg_query_shader_state(result) != SG_RESOURCESTATE_VALID) return;
    room += string_room(desc->vertex_func.source) + string_room(desc->fragment_func.source) +
            string_room(desc->compute_func.source);
    for (i = 0; i < SG_MAX_VERTEX_ATTRIBUTES; i++) room += string_room(desc->attrs[i].glsl_name);
    for (i = 0; i < SG_MAX_UNIFORMBLOCK_BINDSLOTS; i++) {
        for (u = 0; u < SG_MAX_UNIFORMBLOCK_MEMBERS; u++) {
            room += string_room(desc->uniform_blocks[i].glsl_uniforms[u].glsl_name);
        }
    }
    for (i = 0; i < SG_MAX_TEXTURE_SAMPLER_PAIRS; i++) room += string_room(desc->texture_sampler_pairs[i].glsl_name);
    copy = (sg_shader_desc *)malloc(room);
    if (copy == NULL) return;
    *copy = *desc;
    at = (char *)(copy + 1);
    memset(&copy->vertex_func, 0, sizeof(copy->vertex_func));
    memset(&copy->fragment_func, 0, sizeof(copy->fragment_func));
    memset(&copy->compute_func, 0, sizeof(copy->compute_func));
    copy->vertex_func.source = copy_string(desc->vertex_func.source, &at);
    copy->fragment_func.source = copy_string(desc->fragment_func.source, &at);
    copy->compute_func.source = copy_string(desc->compute_func.source, &at);
    for (i = 0; i < SG_MAX_VERTEX_ATTRIBUTES; i++) {
        copy->attrs[i].glsl_name = copy_string(desc->attrs[i].glsl_name, &at);
        copy->attrs[i].hlsl_sem_name = NULL;
    }
    for (i = 0; i < SG_MAX_UNIFORMBLOCK_BINDSLOTS; i++) {
        for (u = 0; u < SG_MAX_UNIFORMBLOCK_MEMBERS; u++) {
            copy->uniform_blocks[i].glsl_uniforms[u].glsl_name =
                copy_string(desc->uniform_blocks[i].glsl_uniforms[u].glsl_name, &at);
        }
    }
    for (i = 0; i < SG_MAX_TEXTURE_SAMPLER_PAIRS; i++) {
        copy->texture_sampler_pairs[i].glsl_name = copy_string(desc->texture_sampler_pairs[i].glsl_name, &at);
    }
    copy->label = NULL;
    kept.shaders[slot] = copy;
}

static void forget_buffer(sg_buffer buffer, void *user)
{
    if (kept.before.destroy_buffer != NULL) kept.before.destroy_buffer(buffer, user);
    forget((void **)kept.buffers, kept.buffer_count, buffer.id);
}

static void forget_image(sg_image image, void *user)
{
    if (kept.before.destroy_image != NULL) kept.before.destroy_image(image, user);
    forget((void **)kept.images, kept.image_count, image.id);
}

static void forget_shader(sg_shader shader, void *user)
{
    if (kept.before.destroy_shader != NULL) kept.before.destroy_shader(shader, user);
    forget((void **)kept.shaders, kept.shader_count, shader.id);
}

static void free_table(void **table, int count)
{
    int i;
    for (i = 0; table != NULL && i < count; i++) free(table[i]);
    free(table);
}

void wgf_platform_priv_gpu_keep(bool keep)
{
    sg_trace_hooks hooks;
    if (keep == kept.on) return;
    if (!keep) {
        kept.on = false;
        free_table((void **)kept.buffers, kept.buffer_count);
        free_table((void **)kept.images, kept.image_count);
        free_table((void **)kept.shaders, kept.shader_count);
        kept.buffers = kept.images = NULL;
        kept.shaders = NULL;
        kept.buffer_count = kept.image_count = kept.shader_count = 0;
        return; /* the hooks stay, not doing anything more, until sokol stops */
    }
    kept.buffer_count = _sg.pools.buffer_pool.size;
    kept.image_count = _sg.pools.image_pool.size;
    kept.shader_count = _sg.pools.shader_pool.size;
    kept.buffers = (kept_bytes_t **)calloc((size_t)kept.buffer_count, sizeof(kept_bytes_t *));
    kept.images = (kept_bytes_t **)calloc((size_t)kept.image_count, sizeof(kept_bytes_t *));
    kept.shaders = (sg_shader_desc **)calloc((size_t)kept.shader_count, sizeof(sg_shader_desc *));
    if (kept.buffers == NULL || kept.images == NULL || kept.shaders == NULL) {
        kept.on = true;
        wgf_platform_priv_gpu_keep(false);
        return;
    }
    memset(&hooks, 0, sizeof(hooks));
    kept.before = sg_install_trace_hooks(&hooks); /* what was there, called on from these */
    hooks = kept.before;
    hooks.make_buffer = keep_buffer;
    hooks.make_image = keep_image;
    hooks.make_shader = keep_shader;
    hooks.destroy_buffer = forget_buffer;
    hooks.destroy_image = forget_image;
    hooks.destroy_shader = forget_shader;
    sg_install_trace_hooks(&hooks);
    kept.on = true;
}

void wgf_platform_priv_gpu_lost(void)
{
    int i;
    for (i = 0; i < 16 && glGetError() != GL_NO_ERROR; i++) {
    } /* the context's lost error, read once, and anything before it */
}

bool wgf_platform_priv_gpu_restore(void)
{
    bool ok = true;
    int i;
    /* its programs are made again, under their shaders' ids, and its vertex array, all as new */
    if (wgf_platform_priv_sent != NULL) wgf_platform_priv_sent->forget();
    forget_divisors();
    wgf_platform_priv_gpu_reset();
    for (i = 0; i < 16 && glGetError() != GL_NO_ERROR; i++) {
    }
    /* sokol's own: its vertex array and framebuffers, and its state as setup leaves it */
    glGenVertexArrays(1, &_sg.gl.vao);
    glBindVertexArray(_sg.gl.vao);
    glGenFramebuffers(1, &_sg.gl.fb);
    glGenFramebuffers(1, &_sg.gl.copy_src_fb);
    glGenFramebuffers(1, &_sg.gl.copy_dst_fb);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    _sg_gl_reset_state_cache();
    for (i = 1; i < _sg.pools.buffer_pool.size; i++) {
        _sg_buffer_t *buf = &_sg.pools.buffers[i];
        const kept_bytes_t *data = i < kept.buffer_count && kept.buffers != NULL ? kept.buffers[i] : NULL;
        sg_buffer_desc desc;
        if (buf->slot.state != SG_RESOURCESTATE_VALID || buf->gl.injected) continue;
        memset(&desc, 0, sizeof(desc));
        if (data != NULL) desc.data = data->data;
        memset(buf->gl.buf, 0, sizeof(buf->gl.buf));
        if (_sg_gl_create_buffer(buf, &desc) != SG_RESOURCESTATE_VALID) ok = false;
    }
    for (i = 1; i < _sg.pools.image_pool.size; i++) {
        _sg_image_t *img = &_sg.pools.images[i];
        const kept_bytes_t *data = i < kept.image_count && kept.images != NULL ? kept.images[i] : NULL;
        sg_image_desc desc;
        if (img->slot.state != SG_RESOURCESTATE_VALID || img->gl.injected) continue;
        memset(&desc, 0, sizeof(desc));
        if (data != NULL) desc.data = data->data;
        memset(img->gl.tex, 0, sizeof(img->gl.tex));
        if (_sg_gl_create_image(img, &desc) != SG_RESOURCESTATE_VALID) ok = false;
    }
    for (i = 1; i < _sg.pools.sampler_pool.size; i++) {
        _sg_sampler_t *smp = &_sg.pools.samplers[i];
        sg_sampler_desc desc;
        sg_sampler id;
        if (smp->slot.state != SG_RESOURCESTATE_VALID || smp->gl.injected) continue;
        id.id = smp->slot.id;
        desc = sg_query_sampler_desc(id);
        smp->gl.smp = 0;
        if (_sg_gl_create_sampler(smp, &desc) != SG_RESOURCESTATE_VALID) ok = false;
    }
    for (i = 1; i < _sg.pools.shader_pool.size; i++) {
        _sg_shader_t *shd = &_sg.pools.shaders[i];
        const sg_shader_desc *desc = i < kept.shader_count && kept.shaders != NULL ? kept.shaders[i] : NULL;
        if (shd->slot.state != SG_RESOURCESTATE_VALID) continue;
        memset(&shd->gl, 0, sizeof(shd->gl));
        if (desc == NULL || _sg_gl_create_shader(shd, desc) != SG_RESOURCESTATE_VALID) ok = false;
    }
    for (i = 1; i < _sg.pools.view_pool.size; i++) {
        _sg_view_t *view = &_sg.pools.views[i];
        sg_view_desc desc;
        if (view->slot.state != SG_RESOURCESTATE_VALID) continue;
        memset(&desc, 0, sizeof(desc));
        memset(&view->gl, 0, sizeof(view->gl));
        if (_sg_gl_create_view(view, &desc) != SG_RESOURCESTATE_VALID) ok = false;
    }
    _sg_gl_reset_state_cache();
    sg_commit(); /* a frame of sokol's: what was written in the last before the loss may be written again */
    return ok;
}
#else
void wgf_platform_priv_gpu_keep(bool keep)
{
    (void)keep;
}

void wgf_platform_priv_gpu_lost(void)
{
}

bool wgf_platform_priv_gpu_restore(void)
{
    return true;
}
#endif
