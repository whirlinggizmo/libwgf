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
/* On the web, what sokol_gfx calls for a draw's vertices, its samplers, and its shaders' uniforms (below). */
#define WGF_WEB_GL
#include <GLES3/gl3.h>
static void web_divisor(GLuint index, GLuint divisor);
static void web_sampler(GLuint unit, GLuint sampler);
static void web_pointer(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *at);
static void web_integer_pointer(GLuint index, GLint size, GLenum type, GLsizei stride, const void *at);
static void web_enable_attribute(GLuint index);
static void web_disable_attribute(GLuint index);
static void web_bind_vertex_array(GLuint array);
static void web_bind_buffer(GLenum target, GLuint buffer);
static void web_buffer_data(GLenum target, GLsizeiptr size, const void *data, GLenum usage);
static void web_buffer_sub_data(GLenum target, GLintptr at, GLsizeiptr size, const void *data);
static void web_delete_buffers(GLsizei count, const GLuint *buffers);
static void web_draw_arrays(GLenum mode, GLint first, GLsizei count);
static void web_draw_arrays_instanced(GLenum mode, GLint first, GLsizei count, GLsizei instances);
static void web_draw_elements(GLenum mode, GLsizei count, GLenum type, const void *at);
static void web_draw_elements_instanced(GLenum mode, GLsizei count, GLenum type, const void *at, GLsizei instances);
static void web_shader_source(GLuint shader, GLsizei count, const GLchar *const *source, const GLint *length);
static GLint web_uniform_location(GLuint program, const GLchar *name);
#define glVertexAttribDivisor web_divisor
#define glBindSampler web_sampler
#define glVertexAttribPointer web_pointer
#define glVertexAttribIPointer web_integer_pointer
#define glEnableVertexAttribArray web_enable_attribute
#define glDisableVertexAttribArray web_disable_attribute
#define glBindVertexArray web_bind_vertex_array
#define glBindBuffer web_bind_buffer
#define glBufferData web_buffer_data
#define glBufferSubData web_buffer_sub_data
#define glDeleteBuffers web_delete_buffers
#define glDrawArrays web_draw_arrays
#define glDrawArraysInstanced web_draw_arrays_instanced
#define glDrawElements web_draw_elements
#define glDrawElementsInstanced web_draw_elements_instanced
#define glShaderSource web_shader_source
#define glGetUniformLocation web_uniform_location
#include "sokol_gfx.h"
#undef glVertexAttribDivisor
#undef glBindSampler
#undef glVertexAttribPointer
#undef glVertexAttribIPointer
#undef glEnableVertexAttribArray
#undef glDisableVertexAttribArray
#undef glBindVertexArray
#undef glBindBuffer
#undef glBufferData
#undef glBufferSubData
#undef glDeleteBuffers
#undef glDrawArrays
#undef glDrawArraysInstanced
#undef glDrawElements
#undef glDrawElementsInstanced
#undef glShaderSource
#undef glGetUniformLocation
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

#if defined(WGF_WEB_GL)
/* What each attribute's divisor and each unit's sampler are: plus 1, 0 where it isn't known. */
static GLuint divisors[SG_MAX_VERTEX_ATTRIBUTES], samplers[_SG_GL_MAX_TEX_SMP_BINDINGS];

/* Most textures are drawn with one sampler: in the ARPG, half of these calls changed nothing. */
static void web_sampler(GLuint unit, GLuint sampler)
{
    if (unit < _SG_GL_MAX_TEX_SMP_BINDINGS && samplers[unit] == sampler + 1) return;
    glBindSampler(unit, sampler);
    if (unit < _SG_GL_MAX_TEX_SMP_BINDINGS) samplers[unit] = sampler + 1;
}

static void forget_bindings(void)
{
    memset(divisors, 0, sizeof(divisors));
    memset(samplers, 0, sizeof(samplers));
}
#else
static void forget_bindings(void)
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
 * compiler would see its one value in this file, and link it all the same. On the web it has two parts
 * more: a draw's vertices, and a shader's large blocks. */
typedef struct wgf_platform_priv_sent_t {
    void (*apply)(int ub_slot, const sg_range *data);
    void (*forget)(void);
    void (*free)(void);
#if defined(WGF_WEB_GL)
    void (*vertices_changed)(void);
    void (*vertices_ready)(bool indexed);
    void (*vertices_reset)(void);
    void (*buffer_ready)(GLenum target);
    void (*buffer_deleted)(GLuint buffer);
    void (*shader_source)(GLuint shader, const GLchar *source);
    GLint (*block_location)(GLuint program, const GLchar *name);
#endif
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
    forget_bindings();
    if (wgf_platform_priv_sent != NULL) wgf_platform_priv_sent->free(); /* a shader's id may be another's after */
}

#if defined(WGF_WEB_GL)
/* sokol_gfx's calls, as they are until the first 3D layer; from then on, a draw's vertices are read from its cache of
 * them as it draws, and set here. */
static void web_divisor(GLuint index, GLuint divisor)
{
    if (wgf_platform_priv_sent != NULL) return;
    if (index < SG_MAX_VERTEX_ATTRIBUTES && divisors[index] == divisor + 1) return;
    glVertexAttribDivisor(index, divisor);
    if (index < SG_MAX_VERTEX_ATTRIBUTES) divisors[index] = divisor + 1;
}

static void web_pointer(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *at)
{
    if (wgf_platform_priv_sent != NULL) wgf_platform_priv_sent->vertices_changed();
    else glVertexAttribPointer(index, size, type, normalized, stride, at);
}

static void web_integer_pointer(GLuint index, GLint size, GLenum type, GLsizei stride, const void *at)
{
    if (wgf_platform_priv_sent != NULL) wgf_platform_priv_sent->vertices_changed();
    else glVertexAttribIPointer(index, size, type, stride, at);
}

static void web_enable_attribute(GLuint index)
{
    if (wgf_platform_priv_sent != NULL) wgf_platform_priv_sent->vertices_changed();
    else glEnableVertexAttribArray(index);
}

static void web_disable_attribute(GLuint index)
{
    if (wgf_platform_priv_sent != NULL) wgf_platform_priv_sent->vertices_changed();
    else glDisableVertexAttribArray(index);
}

static void web_bind_vertex_array(GLuint array)
{
    glBindVertexArray(array);
    if (wgf_platform_priv_sent != NULL) wgf_platform_priv_sent->vertices_reset(); /* sokol_gfx's only one */
}

static void web_bind_buffer(GLenum target, GLuint buffer)
{
    if (wgf_platform_priv_sent == NULL || (target != GL_ARRAY_BUFFER && target != GL_ELEMENT_ARRAY_BUFFER)) {
        glBindBuffer(target, buffer);
    } else if (target == GL_ELEMENT_ARRAY_BUFFER) {
        wgf_platform_priv_sent->vertices_changed();
    }
}

static void web_buffer_data(GLenum target, GLsizeiptr size, const void *data, GLenum usage)
{
    if (wgf_platform_priv_sent != NULL) wgf_platform_priv_sent->buffer_ready(target);
    glBufferData(target, size, data, usage);
}

static void web_buffer_sub_data(GLenum target, GLintptr at, GLsizeiptr size, const void *data)
{
    if (wgf_platform_priv_sent != NULL) wgf_platform_priv_sent->buffer_ready(target);
    glBufferSubData(target, at, size, data);
}

static void web_delete_buffers(GLsizei count, const GLuint *buffers)
{
    GLsizei i;
    for (i = 0; wgf_platform_priv_sent != NULL && i < count; i++) wgf_platform_priv_sent->buffer_deleted(buffers[i]);
    glDeleteBuffers(count, buffers);
}

static void web_draw_arrays(GLenum mode, GLint first, GLsizei count)
{
    if (wgf_platform_priv_sent != NULL) wgf_platform_priv_sent->vertices_ready(false);
    glDrawArrays(mode, first, count);
}

static void web_draw_arrays_instanced(GLenum mode, GLint first, GLsizei count, GLsizei instances)
{
    if (wgf_platform_priv_sent != NULL) wgf_platform_priv_sent->vertices_ready(false);
    glDrawArraysInstanced(mode, first, count, instances);
}

static void web_draw_elements(GLenum mode, GLsizei count, GLenum type, const void *at)
{
    if (wgf_platform_priv_sent != NULL) wgf_platform_priv_sent->vertices_ready(true);
    glDrawElements(mode, count, type, at);
}

static void web_draw_elements_instanced(GLenum mode, GLsizei count, GLenum type, const void *at, GLsizei instances)
{
    if (wgf_platform_priv_sent != NULL) wgf_platform_priv_sent->vertices_ready(true);
    glDrawElementsInstanced(mode, count, type, at, instances);
}

static void web_shader_source(GLuint shader, GLsizei count, const GLchar *const *source, const GLint *length)
{
    if (wgf_platform_priv_sent != NULL && count == 1) wgf_platform_priv_sent->shader_source(shader, source[0]);
    else glShaderSource(shader, count, source, length);
}

static GLint web_uniform_location(GLuint program, const GLchar *name)
{
    const GLint at = glGetUniformLocation(program, name);
    return at == -1 && wgf_platform_priv_sent != NULL ? wgf_platform_priv_sent->block_location(program, name) : at;
}
#endif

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

#if defined(WGF_WEB_GL)
/* ---- a draw's vertices, on the web ----
 *
 * A draw of another mesh than the last sets every attribute's pointer again: in the ARPG's M5, two of every five
 * of a frame's 18,000 calls, each in the browser's command queue. A vertex array retains them, and one call binds it.
 * What is read for each instance is at another place in its buffer at each draw, as a shadow's record numbers are, so
 * setups that differ by that alone share an array, and it is set again there. A setup is given an array the second time
 * it is drawn, as one from a changing place may never be again; until then it is set in sokol_gfx's own. The one drawn
 * longest ago of a row gives its array up to a new setup, of which only what differs is set. */
#define SETUP_ROWS 512 /* a power of 2 */
#define SETUP_COLUMNS 4
#define SETUPS_SEEN 4096 /* a power of 2 */
#define HASH_START 2166136261u
#define UNKNOWN 0xFFFFFFFFu /* a buffer's name, where what is bound isn't known, or was deleted */

typedef struct attribute_t { /* all 0 where it isn't enabled */
    GLuint buffer;
    int offset;
    GLenum type;
    uint32_t format; /* 1 (enabled), 1 more where it is of integers, its normalized, size, stride, and divisor */
} attribute_t;

typedef struct setup_t {
    GLuint indices;
    attribute_t attributes[SG_MAX_VERTEX_ATTRIBUTES];
} setup_t;

typedef struct setup_array_t {
    GLuint array;
    uint32_t hash, drawn;
    setup_t has;
} setup_array_t;

typedef struct vertices_t {
    setup_array_t own; /* sokol_gfx's, of whatever isn't in the table */
    setup_array_t *table[SETUP_ROWS][SETUP_COLUMNS]; /* each made as it is first required */
    uint32_t seen[SETUPS_SEEN]; /* hashes */
} vertices_t;

static vertices_t *vertices;
static setup_array_t *bound_array;
static GLuint array_buffer = UNKNOWN; /* bound to GL_ARRAY_BUFFER */
static uint32_t setups_drawn;
static bool vertices_dirty = true, was_indexed;

static void vertices_changed(void)
{
    vertices_dirty = true;
}

static void bind_array(setup_array_t *of)
{
    if (bound_array == of) return;
    glBindVertexArray(of == &vertices->own ? _sg.gl.vao : of->array);
    bound_array = of;
}

static void bind_array_buffer(GLuint buffer)
{
    if (array_buffer == buffer) return;
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    array_buffer = buffer;
}

/* What sokol_gfx would have set, by its cache. */
static void read_setup(setup_t *setup, bool indexed)
{
    int i;
    memset(setup, 0, sizeof(*setup));
    if (indexed) setup->indices = _sg.gl.cache.index_buffer;
    for (i = 0; i < _sg.limits.max_vertex_attrs; i++) {
        const _sg_gl_cache_attr_t *from = &_sg.gl.cache.attrs[i];
        if (from->gl_attr.vb_index < 0 || from->gl_vbuf == 0) continue; /* 0: its buffer was deleted */
        setup->attributes[i].buffer = from->gl_vbuf;
        setup->attributes[i].offset = from->gl_attr.offset;
        setup->attributes[i].type = from->gl_attr.type;
        setup->attributes[i].format = 1u | (from->gl_attr.base_type != SG_SHADERATTRBASETYPE_FLOAT ? 2u : 0u) |
                                      (from->gl_attr.normalized ? 4u : 0u) | ((uint32_t)from->gl_attr.size << 4) |
                                      ((uint32_t)from->gl_attr.stride << 8) |
                                      ((uint32_t)(uint8_t)from->gl_attr.divisor << 16);
    }
}

/* The array, bound, made to have the setup: what it has already isn't set again. */
static void write_setup(setup_array_t *to, const setup_t *setup)
{
    GLuint i;
    for (i = 0; i < SG_MAX_VERTEX_ATTRIBUTES; i++) {
        const attribute_t *want = &setup->attributes[i], *had = &to->has.attributes[i];
        const void *at = (const void *)(intptr_t)want->offset;
        const GLint size = (GLint)((want->format >> 4) & 15u);
        const GLsizei stride = (GLsizei)((want->format >> 8) & 255u);
        if (memcmp(want, had, sizeof(*want)) == 0) continue;
        if (want->format == 0) {
            glDisableVertexAttribArray(i);
            continue;
        }
        bind_array_buffer(want->buffer);
        if ((want->format & 2u) != 0) glVertexAttribIPointer(i, size, want->type, stride, at);
        else glVertexAttribPointer(i, size, want->type, (want->format & 4u) != 0, stride, at);
        if (had->format == 0 || (had->format >> 16) != (want->format >> 16)) {
            glVertexAttribDivisor(i, want->format >> 16);
        }
        if (had->format == 0) glEnableVertexAttribArray(i);
    }
    if (setup->indices != to->has.indices) glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, setup->indices);
    to->has = *setup;
}

static setup_array_t *make_array(void)
{
    setup_array_t *made = (setup_array_t *)calloc(1, sizeof(setup_array_t));
    if (made != NULL) glGenVertexArrays(1, &made->array);
    return made;
}

/* Whether they differ by the places of their instances' data at most. */
static bool is_alike(const setup_t *a, const setup_t *b)
{
    int i;
    if (a->indices != b->indices) return false;
    for (i = 0; i < SG_MAX_VERTEX_ATTRIBUTES; i++) {
        const attribute_t *x = &a->attributes[i], *y = &b->attributes[i];
        if (x->buffer != y->buffer || x->type != y->type || x->format != y->format) return false;
        if (x->offset != y->offset && (x->format >> 16) == 0) return false;
    }
    return true;
}

static uint32_t hash_words(uint32_t hash, const void *data, size_t size)
{
    const uint32_t *words = (const uint32_t *)data;
    size_t i;
    for (i = 0; i < size / 4; i++) {
        hash = (hash ^ words[i]) * 16777619u;
        hash ^= hash >> 15;
    }
    return hash;
}

static uint32_t hash_setup(const setup_t *setup)
{
    uint32_t hash = HASH_START ^ setup->indices;
    int i;
    for (i = 0; i < SG_MAX_VERTEX_ATTRIBUTES; i++) {
        attribute_t at = setup->attributes[i];
        if (at.format == 0) continue;
        if ((at.format >> 16) != 0) at.offset = 0;
        hash = hash_words(hash ^ (uint32_t)i, &at, sizeof(at));
    }
    return hash;
}

static void vertices_ready(bool indexed)
{
    setup_t setup;
    setup_array_t **row, *to = &vertices->own;
    uint32_t hash;
    int i;
    if (!vertices_dirty && indexed == was_indexed) return;
    vertices_dirty = false;
    was_indexed = indexed;
    read_setup(&setup, indexed);
    hash = hash_setup(&setup);
    setups_drawn++;
    row = vertices->table[hash & (SETUP_ROWS - 1)];
    for (i = 0; i < SETUP_COLUMNS && row[i] != NULL; i++) { /* filled in turn */
        if (row[i]->hash == hash && is_alike(&row[i]->has, &setup)) {
            row[i]->drawn = setups_drawn;
            bind_array(row[i]);
            write_setup(row[i], &setup);
            return;
        }
    }
    if (vertices->seen[hash & (SETUPS_SEEN - 1)] == hash) {
        if (i < SETUP_COLUMNS) row[i] = make_array();
        if (i == SETUP_COLUMNS || row[i] == NULL) {
            const int count = i;
            for (i = 0; i < count; i++) {
                if (to == &vertices->own || setups_drawn - row[i]->drawn > setups_drawn - to->drawn) to = row[i];
            }
        } else {
            to = row[i];
        }
        to->hash = hash;
        to->drawn = setups_drawn;
    }
    vertices->seen[hash & (SETUPS_SEEN - 1)] = hash;
    bind_array(to);
    write_setup(to, &setup);
}

/* sokol_gfx's array was bound, and all its attributes are to be disabled. */
static void vertices_reset(void)
{
    GLuint i;
    bound_array = &vertices->own;
    memset(&vertices->own, 0, sizeof(vertices->own));
    for (i = 0; i < SG_MAX_VERTEX_ATTRIBUTES; i++) glDisableVertexAttribArray(i);
    vertices->own.has.indices = UNKNOWN;
    array_buffer = UNKNOWN;
    vertices_dirty = true;
}

/* A buffer's bytes are written through what it is bound to, and an array retains its buffer of indices. */
static void buffer_ready(GLenum target)
{
    if (target == GL_ARRAY_BUFFER) {
        bind_array_buffer(_sg.gl.cache.vertex_buffer);
    } else if (target == GL_ELEMENT_ARRAY_BUFFER) {
        bind_array(&vertices->own);
        glBindBuffer(target, _sg.gl.cache.index_buffer);
        vertices->own.has.indices = _sg.gl.cache.index_buffer;
        vertices_dirty = true;
    }
}

static bool has_buffer(const setup_t *setup, GLuint buffer)
{
    int i;
    for (i = 0; i < SG_MAX_VERTEX_ATTRIBUTES; i++) {
        if (setup->attributes[i].format != 0 && setup->attributes[i].buffer == buffer) return true;
    }
    return setup->indices == buffer;
}

/* An array would retain the memory of a buffer deleted, so those that have it are deleted first. */
static void buffer_deleted(GLuint buffer)
{
    int i, k;
    if (buffer == 0) return;
    vertices_dirty = true;
    if (array_buffer == buffer) array_buffer = UNKNOWN;
    for (i = 0; i < SETUP_ROWS; i++) {
        setup_array_t **row = vertices->table[i];
        int kept = 0;
        for (k = 0; k < SETUP_COLUMNS && row[k] != NULL; k++) {
            setup_array_t *of = row[k];
            row[k] = NULL;
            if (!has_buffer(&of->has, buffer)) {
                row[kept++] = of;
                continue;
            }
            if (bound_array == of) bind_array(&vertices->own);
            glDeleteVertexArrays(1, &of->array);
            free(of);
        }
    }
    if (!has_buffer(&vertices->own.has, buffer)) return;
    bind_array(&vertices->own);
    for (i = 0; i < SG_MAX_VERTEX_ATTRIBUTES; i++) {
        attribute_t *at = &vertices->own.has.attributes[i];
        if (at->format == 0 || at->buffer != buffer) continue;
        glDisableVertexAttribArray((GLuint)i);
        memset(at, 0, sizeof(*at));
    }
    if (vertices->own.has.indices == buffer) vertices->own.has.indices = UNKNOWN;
}

/* From what sokol_gfx has set so far, where it is set up. */
static void start_vertices(void)
{
    bound_array = &vertices->own;
    vertices_dirty = true;
    if (!_sg.valid) return;
    read_setup(&vertices->own.has, true);
    array_buffer = _sg.gl.cache.vertex_buffer;
}

/* ---- a shader's large blocks, on the web ----
 *
 * What glUniform4fv is given is copied into the browser's command queue, and a buffer's bytes aren't. sokol-shdc writes
 * a block as one array of vectors, whose layout in a uniform buffer is the same, so its declaration alone is exchanged
 * as the shader is compiled, and its values stay at fixed places, where a weak GPU reads them fastest. Each different
 * block of a frame is written once, to a buffer of its own, and bound for the draws that share it: a phone's driver
 * copies a buffer that draws are waiting on as it is written again (a Pixel 9 fell from 60 frames a second to 10 with
 * a frame's blocks side by side in one). A shader made before the first 3D layer has its blocks sent, as a small one
 * is. */
#define BUFFERED_VECTORS 32 /* a block of as many vectors or more is in a buffer */
#define BUFFERED (-2)       /* a buffered block's location: this less its binding */
#define FRAMES 3            /* the frames a buffer isn't written again for, as the GPU may still read it */
#define PLACES 4096         /* a power of 2 */
#define PROBES 16

typedef struct block_t {
    GLuint buffer;
    int room, size;
    unsigned char *bytes; /* what it has */
} block_t;

typedef struct blocks_t {
    block_t *of[FRAMES]; /* a frame's, in the order they were written */
    int counts[FRAMES], used, turn;
    uint32_t frame;
    int bound[SG_MAX_UNIFORMBLOCK_BINDSLOTS]; /* which of the frame's, plus 1 */
    struct { uint32_t frame, hash; int block; } places[PLACES];
} blocks_t;

static blocks_t *blocks;

/* The vectors of the array a source declares at `from`, or 0, with its name's place and its declaration's end. */
static int read_block(const char *from, const char **type, const char **name, int *name_length, const char **end)
{
    int vectors = 0;
    if (strncmp(from, "uniform ", 8) != 0) return 0;
    *type = from += 8;
    if (strncmp(from, "highp ", 6) == 0) from += 6;
    if (strncmp(from, "vec4 ", 5) != 0) return 0;
    *name = from += 5;
    while (*from != 0 && *from != '[' && *from != ';') from++;
    *name_length = (int)(from - *name);
    if (*from != '[') return 0;
    for (from++; *from >= '0' && *from <= '9'; from++) vectors = vectors * 10 + (*from - '0');
    if (from[0] != ']' || from[1] != ';') return 0;
    *end = from + 2;
    return vectors;
}

static char *append(char *to, const char *text, size_t length)
{
    memcpy(to, text, length);
    return to + length;
}

/* A shader's text as it is compiled: for a large block, `uniform vec4 NAME[n];` becomes
 * `layout(std140) uniform NAME_block{vec4 NAME[n];};`. NULL without the memory. */
static char *block_text(const char *source)
{
    static const char before[] = "layout(std140) uniform ", between[] = "_block{", after[] = "};";
    const char *from, *type, *name, *end;
    char *made, *to;
    size_t room = strlen(source) + 1;
    int length;
    for (from = source; (from = strstr(from, "uniform ")) != NULL; from++) {
        if (read_block(from, &type, &name, &length, &end) >= BUFFERED_VECTORS) {
            room += sizeof(before) + sizeof(between) + sizeof(after) + (size_t)length;
        }
    }
    to = made = (char *)malloc(room);
    if (made == NULL) return NULL;
    while ((from = strstr(source, "uniform ")) != NULL) {
        to = append(to, source, (size_t)(from - source));
        if (read_block(from, &type, &name, &length, &end) >= BUFFERED_VECTORS) {
            to = append(to, before, sizeof(before) - 1);
            to = append(to, name, (size_t)length);
            to = append(to, between, sizeof(between) - 1);
            to = append(to, type, (size_t)(end - type));
            to = append(to, after, sizeof(after) - 1);
            source = end;
        } else {
            to = append(to, from, 8);
            source = from + 8;
        }
    }
    append(to, source, strlen(source) + 1);
    return made;
}

static void shader_source(GLuint shader, const GLchar *source)
{
    char *made = block_text(source);
    const GLchar *text = made != NULL ? made : source;
    glShaderSource(shader, 1, &text, NULL);
    free(made);
}

/* A block's binding is its index in its program, which has eight at most. */
static GLint block_location(GLuint program, const GLchar *name)
{
    char block[80];
    const size_t length = strlen(name);
    GLuint index;
    if (length + sizeof("_block") > sizeof(block)) return -1;
    append(append(block, name, length), "_block", sizeof("_block"));
    index = glGetUniformBlockIndex(program, block);
    if (index >= SG_MAX_UNIFORMBLOCK_BINDSLOTS) return -1;
    glUniformBlockBinding(program, index, index);
    return BUFFERED - (GLint)index;
}

/* The frame's next buffer, bound, with the block written to it; -1 without memory. */
static int write_block(int binding, const sg_range *data)
{
    const int turn = blocks->turn, size = (int)data->size;
    block_t *to;
    if (blocks->used == blocks->counts[turn]) {
        const int more = 64;
        to = (block_t *)realloc(blocks->of[turn], (size_t)(blocks->used + more) * sizeof(block_t));
        if (to == NULL) return -1;
        memset(to + blocks->used, 0, (size_t)more * sizeof(block_t));
        blocks->of[turn] = to;
        blocks->counts[turn] += more;
    }
    to = &blocks->of[turn][blocks->used];
    if (to->room < size) {
        unsigned char *bytes = (unsigned char *)realloc(to->bytes, (size_t)size);
        if (bytes == NULL) return -1;
        to->bytes = bytes;
    }
    if (to->buffer == 0) glGenBuffers(1, &to->buffer);
    glBindBufferBase(GL_UNIFORM_BUFFER, (GLuint)binding, to->buffer); /* which binds it to be written too */
    if (to->room < size) {
        glBufferData(GL_UNIFORM_BUFFER, size, data->ptr, GL_DYNAMIC_DRAW);
        to->room = size;
    } else {
        glBufferSubData(GL_UNIFORM_BUFFER, 0, size, data->ptr);
    }
    memcpy(to->bytes, data->ptr, data->size);
    to->size = size;
    return blocks->used++;
}

static bool is_block(int block, const sg_range *data)
{
    const block_t *of = &blocks->of[blocks->turn][block];
    return of->size == (int)data->size && memcmp(of->bytes, data->ptr, data->size) == 0;
}

static void apply_block(int binding, const sg_range *data)
{
    uint32_t hash;
    int i, slot = 0, block = -1;
    if (blocks == NULL) blocks = (blocks_t *)calloc(1, sizeof(blocks_t));
    if (blocks == NULL) return;
    if (blocks->frame != _sg.frame_index + 1) { /* plus 1, so that a new table's 0 isn't one */
        blocks->frame = _sg.frame_index + 1;
        blocks->turn = (blocks->turn + 1) % FRAMES;
        blocks->used = 0;
        memset(blocks->bound, 0, sizeof(blocks->bound));
    }
    if (blocks->bound[binding] != 0 && is_block(blocks->bound[binding] - 1, data)) return;
    hash = hash_words(HASH_START, data->ptr, data->size);
    for (i = 0; i < PROBES; i++) {
        slot = (int)((hash + (uint32_t)i) & (PLACES - 1));
        if (blocks->places[slot].frame != blocks->frame) break;
        if (blocks->places[slot].hash == hash && is_block(blocks->places[slot].block, data)) {
            block = blocks->places[slot].block;
            break;
        }
    }
    if (block < 0) {
        block = write_block(binding, data);
        if (block < 0) return;
        if (i < PROBES) { /* written again where there isn't a place to note it */
            blocks->places[slot].frame = blocks->frame;
            blocks->places[slot].hash = hash;
            blocks->places[slot].block = block;
        }
    } else {
        glBindBufferBase(GL_UNIFORM_BUFFER, (GLuint)binding, blocks->of[blocks->turn][block].buffer);
    }
    blocks->bound[binding] = block + 1;
}

/* Both parts' memory, and their GL objects where the context still has them. */
static void free_web(bool context)
{
    int i, k;
    for (i = 0; i < SETUP_ROWS; i++) {
        for (k = 0; k < SETUP_COLUMNS && vertices->table[i][k] != NULL; k++) {
            if (context) glDeleteVertexArrays(1, &vertices->table[i][k]->array);
            free(vertices->table[i][k]);
        }
    }
    memset(vertices, 0, sizeof(*vertices));
    array_buffer = UNKNOWN;
    for (i = 0; blocks != NULL && i < FRAMES; i++) {
        for (k = 0; k < blocks->counts[i]; k++) {
            if (context && blocks->of[i][k].buffer != 0) glDeleteBuffers(1, &blocks->of[i][k].buffer);
            free(blocks->of[i][k].bytes);
        }
        free(blocks->of[i]);
    }
    free(blocks);
    blocks = NULL;
}
#endif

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
#if defined(WGF_WEB_GL)
    if (shader->gl.uniform_blocks[ub_slot].uniforms[0].gl_loc <= BUFFERED) {
#if defined(SOKOL_DEBUG)
        _sg.validate.applied_bindings_and_uniforms |= bit;
#endif
        apply_block(BUFFERED - shader->gl.uniform_blocks[ub_slot].uniforms[0].gl_loc, data);
        return;
    }
#endif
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

#if defined(WGF_WEB_GL)
static void forget_all(void)
{
    forget_sent();
    free_web(false);
    start_vertices();
}

static void free_all(void)
{
    free_sent();
    free_web(true);
    start_vertices();
}
#endif

void wgf_platform_priv_keep_uniforms(void)
{
#if defined(WGF_WEB_GL)
    static const wgf_platform_priv_sent_t hooks = {apply_differing,  forget_all,     free_all,
                                                   vertices_changed, vertices_ready, vertices_reset,
                                                   buffer_ready,     buffer_deleted, shader_source,
                                                   block_location};
    if (wgf_platform_priv_sent != NULL) return;
    vertices = (vertices_t *)calloc(1, sizeof(vertices_t));
    if (vertices == NULL) return;
    start_vertices();
#else
    static const wgf_platform_priv_sent_t hooks = {apply_differing, forget_sent, free_sent};
#endif
    wgf_platform_priv_sent = &hooks;
}
#else
void wgf_platform_priv_keep_uniforms(void)
{
}
#endif

char *wgf_platform_priv_shader_text(const char *source)
{
#if defined(WGF_WEB_GL)
    return wgf_platform_priv_sent != NULL ? block_text(source) : NULL;
#else
    (void)source;
    return NULL;
#endif
}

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
    forget_bindings();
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
