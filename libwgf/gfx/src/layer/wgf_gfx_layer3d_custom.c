#include <math.h>
#include <string.h>

#include "material/wgf_gfx_material_priv.h"
#include "material/wgf_gfx_shader_priv.h"
#include "mesh/wgf_gfx_mesh_priv.h"
#include "layer/wgf_gfx_layer3d_draw_priv.h"
#include "layer/wgf_gfx_light_cells_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "texture/wgf_gfx_texture_priv.h"
#include "wgf_math_draw_trig_priv.h"

/* A layer's items drawn by a custom material's shader (wgf_shader.h), libwgt's scene's
 * draw_custom (wgrender's): its model program (a skinned part: its skinned one) with
 * libwgf's vertex shader, which reads the placements from the frame's instance records as
 * the built-in shading does, and the
 * blocks wgf.glsl declares -- the camera and time, the frame's lights, environment, and
 * shadows as the built-in shading receives them, and the material's parameters -- with its
 * textures and libwgf's bound by the slots its program has them at. The custom material's
 * hooks reach it, so an application without one doesn't link any of it. */

/* The vertex block (wgf_object in wgf.glsl), std140. */
typedef struct object_block_t {
    float view_proj[16];
    float time_base[4]; /* x seconds, y the draw's first record */
} object_block_t;

/* The fragment block a surface shader reads (wgf_frame in wgf.glsl), std140. */
typedef struct frame_block_t {
    float camera_time[4];   /* xyz the camera, w seconds */
    float ambient_count[4]; /* rgb ambient, w how many lights */
    float output[4];        /* x alpha cutoff, y tone mapping, z exposure scale, w 1 opaque */
    float light_pos_range[WGF_GFX_PRIV_MAX_DRAW_LIGHTS][4];
    float light_dir_type[WGF_GFX_PRIV_MAX_DRAW_LIGHTS][4];
    float light_radiance[WGF_GFX_PRIV_MAX_DRAW_LIGHTS][4];
    float light_spot[WGF_GFX_PRIV_MAX_DRAW_LIGHTS][4];
    float env[4];
    float sh[9][4];
    float shadow_mat[WGF_GFX_PRIV_MAX_DRAW_LIGHTS][16];
    float shadow_params[WGF_GFX_PRIV_MAX_DRAW_LIGHTS][4];
    float shadow_tint[WGF_GFX_PRIV_MAX_DRAW_LIGHTS][4];
    float shadow_extra[WGF_GFX_PRIV_MAX_DRAW_LIGHTS][4];
    float shadow_map[4];
} frame_block_t;

/* wgf.glsl's locations of a mesh's attributes: the mesh's attributes in order, a skinned
   program's joints and weights after them */
static const int static_locations[WGF_GFX_PRIV_MESH_ATTR_COUNT] = {0, 1, 2, 3, 4, 5, -1, -1};
static const int skinned_locations[WGF_GFX_PRIV_MESH_ATTR_COUNT] = {0, 1, 2, 3, 4, 5, 6, 7};

/* The pipeline for `shader` drawing see-through or not, double sided or not, its winding
 * turned or not, skinned or not: the built-in shading's (wgf_gfx_layer3d.c's pipeline), made
 * the first time it's required. A skinned part's joints and weights are at wgf.glsl's
 * locations 6 and 7. */
static sg_pipeline pipeline_of(wgf_gfx_priv_shader_t *shader, bool blended, bool double_sided, bool mirrored,
                               bool skinned)
{
    const int key = (blended ? 1 : 0) | (double_sided ? 2 : 0) | (mirrored ? 4 : 0) | (skinned ? 8 : 0);
    sg_pipeline_desc desc;
    if (shader->pipelines[key].id != SG_INVALID_ID) return shader->pipelines[key];
    memset(&desc, 0, sizeof(desc));
    desc.shader =
        shader->programs[skinned ? WGF_GFX_PRIV_SHADER_PROGRAM_MODEL_SKINNED : WGF_GFX_PRIV_SHADER_PROGRAM_MODEL]
            .shader;
    wgf_gfx_priv_mesh_layout(&desc.layout, skinned ? skinned_locations : static_locations);
    desc.index_type = SG_INDEXTYPE_UINT32;
    desc.cull_mode = double_sided ? SG_CULLMODE_NONE : SG_CULLMODE_BACK;
    desc.face_winding = mirrored ? SG_FACEWINDING_CW : SG_FACEWINDING_CCW;
    desc.depth.compare = SG_COMPAREFUNC_LESS_EQUAL;
    desc.depth.write_enabled = !blended;
    desc.colors[0].write_mask = SG_COLORMASK_RGBA;
    if (blended) {
        desc.colors[0].blend.enabled = true;
        desc.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
        desc.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        desc.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
        desc.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    }
    desc.label = "wgf-custom-model";
    shader->pipelines[key] = sg_make_pipeline(&desc);
    return shader->pipelines[key];
}

/* The fragment block for `item` in `draw`, lit as the built-in shading lights it. */
static void fill_frame(const wgf_gfx_priv_layer3d_frame_t *frame, const wgf_gfx_priv_layer3d_draw_t *draw,
                       const wgf_gfx_priv_layer3d_item_t *item, const wgf_gfx_priv_material_t *material,
                       const wgf_gfx_priv_shadow_binding_t *shadow, const wgf_gfx_priv_env_lighting_t *env,
                       frame_block_t *out)
{
    int i, shadows = 0;
    memset(out, 0, sizeof(*out));
    out->camera_time[0] = draw->camera_position.x;
    out->camera_time[1] = draw->camera_position.y;
    out->camera_time[2] = draw->camera_position.z;
    out->camera_time[3] = (float)wgf_gfx_priv_render_get_frame_seconds();
    memcpy(out->ambient_count, draw->ambient, sizeof(draw->ambient));
    out->ambient_count[3] = item->cells > 0 && draw->cells > 0
                                ? wgf_gfx_priv_light_cells_code(item->cells, item->receiving)
                                : (float)item->light_count;
    out->output[0] = item->material_sprite                          ? item->cutoff /* a sprite's own alpha mode */
                     : material->alpha_mode == WGF_ALPHA_MODE_MASK ? material->alpha_cutoff
                                                                   : 0.0f;
    out->output[1] = (float)draw->tonemap;
    out->output[2] = exp2f(draw->exposure);
    out->output[3] = item->blended ? 0.0f : 1.0f;
    for (i = 0; i < item->light_count; i++) {
        const wgf_gfx_priv_layer3d_light_t *l = &frame->lights[draw->first_light + item->lights[i]];
        out->light_pos_range[i][0] = l->position.x;
        out->light_pos_range[i][1] = l->position.y;
        out->light_pos_range[i][2] = l->position.z;
        out->light_pos_range[i][3] = l->range;
        out->light_dir_type[i][0] = l->direction.x;
        out->light_dir_type[i][1] = l->direction.y;
        out->light_dir_type[i][2] = l->direction.z;
        out->light_dir_type[i][3] = (float)l->type;
        out->light_radiance[i][0] = l->radiance.x;
        out->light_radiance[i][1] = l->radiance.y;
        out->light_radiance[i][2] = l->radiance.z;
        out->light_spot[i][0] = l->cos_inner;
        out->light_spot[i][1] = l->cos_outer;
        out->light_spot[i][3] = l->specular;
        out->light_spot[i][2] = -1.0f;
        if (shadow->valid && l->shadow_slot >= 0 && l->shadow_slot < shadow->count && (item->shadowed >> i & 1) != 0) {
            wgf_gfx_priv_shadow_slot_write(&shadow->slots[l->shadow_slot], out->shadow_mat[shadows],
                                           out->shadow_params[shadows], out->shadow_tint[shadows],
                                           out->shadow_extra[shadows]);
            out->light_spot[i][2] = (float)shadows++;
        }
    }
    if (env != NULL) {
        out->env[0] = draw->environment_intensity;
        out->env[1] = env->max_lod;
        out->env[2] = draw_cos(draw->environment_rotation);
        out->env[3] = draw_sin(draw->environment_rotation);
        for (i = 0; i < 9; i++) memcpy(out->sh[i], env->sh.c[i], sizeof(env->sh.c[i]));
    }
    out->shadow_map[0] = shadow->flipped ? 1.0f : 0.0f;
    out->shadow_map[1] = shadow->texel;
}

/* `view` and `sampler` at `program`'s slots for libwgf's texture `which`, where it has one. */
static void bind_library(const wgf_gfx_priv_shader_program_t *program, wgf_gfx_priv_shader_view_t which, sg_view view,
                         sg_sampler sampler, sg_bindings *bindings)
{
    if (program->library_view[which] >= 0) bindings->views[program->library_view[which]] = view;
    if (program->library_sampler[which] >= 0) bindings->samplers[program->library_sampler[which]] = sampler;
}

void wgf_gfx_priv_layer3d_draw_custom(wgf_gfx_priv_layer3d_frame_t *frame, const wgf_gfx_priv_layer3d_draw_t *draw,
                                      int first, int count, const wgf_gfx_priv_shadow_binding_t *shadow,
                                      const wgf_gfx_priv_env_lighting_t *env)
{
    const wgf_gfx_priv_layer3d_item_t *item = &frame->items[first];
    const wgf_gfx_priv_material_t *material = wgf_gfx_priv_material_get(item->material);
    const wgf_gfx_priv_material_texture_t *textures[WGF_GFX_PRIV_SHADER_MAX_TEXTURES];
    const unsigned char *params;
    const wgf_gfx_priv_shader_t *bound = wgf_gfx_priv_material_custom_bind(item->material, &params, textures);
    wgf_gfx_priv_shader_t *shader = (wgf_gfx_priv_shader_t *)bound; /* its pipelines are made here */
    const wgf_gfx_priv_shader_program_t *program;
    const sg_shader_desc *desc; /* its shader's, or its twin's */
    wgf_gfx_priv_mesh_primitive_t primitive;
    sg_bindings bindings;
    sg_pipeline pipeline;
    int t, laid = 0; /* the decals laid on it */

    if (shader == NULL || shader->screen || material == NULL) return; /* still loading, failed, or an effect's */
    if (!wgf_gfx_priv_mesh_get_primitive(item->mesh, item->primitive, &primitive)) return;
    if (item->skinned && item->blended) wgf_gfx_priv_mesh_use_file_order(item->mesh, item->primitive, &primitive);
    if (item->skinned && (!frame->joints_written || primitive.skin.id == SG_INVALID_ID)) return; /* no room */
    program = &shader->programs[item->skinned ? WGF_GFX_PRIV_SHADER_PROGRAM_MODEL_SKINNED
                                              : WGF_GFX_PRIV_SHADER_PROGRAM_MODEL];
    pipeline = pipeline_of(shader, item->blended, material->double_sided || item->material_sprite,
                           item->mirrored != draw->flipped, item->skinned);
    memset(&bindings, 0, sizeof(bindings));
    wgf_gfx_priv_mesh_bind(&bindings, &primitive, item->skinned ? skinned_locations : static_locations);
    for (t = 0; t < shader->texture_count; t++) {
        sg_view view;
        sg_sampler sampler = frame->sampler;
        wgf_gfx_priv_material_custom_texture_binding(shader, t, textures[t], frame->white_view, frame->white_cube_view,
                                                     &view, &sampler);
        if (program->view_slot[t] >= 0) bindings.views[program->view_slot[t]] = view;
        if (program->sampler_slot[t] >= 0) bindings.samplers[program->sampler_slot[t]] = sampler;
    }
    bind_library(program, WGF_GFX_PRIV_SHADER_VIEW_SHADOW, shadow->valid ? shadow->map : frame->no_shadow_view,
                 shadow->valid ? shadow->sampler : frame->no_shadow_sampler, &bindings);
    /* the BRDF table shares the environment's sampler (wgf.glsl), so it is bound first */
    bind_library(program, WGF_GFX_PRIV_SHADER_VIEW_BRDF, env != NULL ? env->brdf : frame->white_view,
                 env != NULL ? env->brdf_sampler : frame->sampler, &bindings);
    bind_library(program, WGF_GFX_PRIV_SHADER_VIEW_ENVIRONMENT, env != NULL ? env->cube : frame->no_environment_view,
                 env != NULL ? env->cube_sampler : frame->sampler, &bindings);
    bind_library(program, WGF_GFX_PRIV_SHADER_VIEW_INSTANCE, frame->instance_view, frame->instance_sampler, &bindings);
    if (item->skinned) {
        bind_library(program, WGF_GFX_PRIV_SHADER_VIEW_JOINT, frame->joint_view, frame->instance_sampler, &bindings);
    }
    if (program->has_block[WGF_GFX_PRIV_SHADER_BLOCK_DECALS]) {
        sg_view pictures = frame->no_decal_view;
        sg_sampler sampler = frame->sampler;
        laid = wgf_gfx_priv_decal_bind(&pictures, &sampler) ? item->decal_count : 0;
        bind_library(program, WGF_GFX_PRIV_SHADER_VIEW_DECAL, pictures, sampler, &bindings);
    }
    /* its pipeline; a twin's that is being built: not drawn until it is there, as any model's */
    desc = program->desc;
    if (item->cells > 0 && draw->cells > 0) {
        bool reads;
        if (!wgf_gfx_priv_light_cells->twin(&pipeline, &desc, !draw->screen, &reads)) return;
        if (reads) wgf_gfx_priv_light_cells->bind(draw->cells, &bindings);
    }
    if (item->volume > 0) {
        if (!wgf_gfx_priv_light_volumes->apply(pipeline, desc, item->volume, &bindings,
                                               draw->fogged ? &draw->fog : NULL, !draw->screen)) {
            return;
        }
    } else if (!draw->fogged) {
        sg_apply_pipeline(pipeline);
    } else if (!wgf_gfx_priv_fog->apply(pipeline, desc, &draw->fog, WGF_GFX_PRIV_FOG_TO_COLOR,
                                        !draw->screen)) {
        return;
    }
    sg_apply_bindings(&bindings);

    if (program->has_block[WGF_GFX_PRIV_SHADER_BLOCK_DECALS]) {
        static const float none[48][4] = {{0}};
        if (laid > 0) wgf_gfx_priv_decal_apply(item->decals, laid, WGF_GFX_PRIV_SHADER_BLOCK_DECALS);
        else sg_apply_uniforms(WGF_GFX_PRIV_SHADER_BLOCK_DECALS, &SG_RANGE(none));
    }
    if (program->has_block[WGF_GFX_PRIV_SHADER_BLOCK_OBJECT]) {
        object_block_t object;
        memcpy(object.view_proj, draw->clip_proj.m, sizeof(object.view_proj));
        object.time_base[0] = (float)wgf_gfx_priv_render_get_frame_seconds();
        object.time_base[1] = (float)item->record; /* its run's records follow it */
        object.time_base[2] = object.time_base[3] = 0.0f;
        sg_apply_uniforms(WGF_GFX_PRIV_SHADER_BLOCK_OBJECT, &SG_RANGE(object));
    }
    if (program->has_block[WGF_GFX_PRIV_SHADER_BLOCK_FRAME]) {
        frame_block_t block;
        fill_frame(frame, draw, item, material, shadow, env, &block);
        sg_apply_uniforms(WGF_GFX_PRIV_SHADER_BLOCK_FRAME, &SG_RANGE(block));
    }
    if (program->has_block[WGF_GFX_PRIV_SHADER_BLOCK_FS_PARAMS]) {
        const sg_range range = {params, (size_t)shader->block_size[WGF_GFX_PRIV_SHADER_BLOCK_FS_PARAMS]};
        sg_apply_uniforms(WGF_GFX_PRIV_SHADER_BLOCK_FS_PARAMS, &range);
    }
    if (program->has_block[WGF_GFX_PRIV_SHADER_BLOCK_VS_PARAMS]) {
        const sg_range range = {params + shader->block_size[WGF_GFX_PRIV_SHADER_BLOCK_FS_PARAMS],
                                (size_t)shader->block_size[WGF_GFX_PRIV_SHADER_BLOCK_VS_PARAMS]};
        sg_apply_uniforms(WGF_GFX_PRIV_SHADER_BLOCK_VS_PARAMS, &range);
    }
    sg_draw(0, primitive.index_count, count);
    frame->draw_calls++;
}
