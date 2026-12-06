/* The shadow maps' depth pass (libwgf/gfx/src/stage/wgf_gfx_shadow.c): the casters as a light
 * sees them. libwgt's wgt_gfx_depth.glsl (wgrender's), trimmed as the model shader is:
 * where each caster stands is its record in the frame's instance texture
 * (wgf_gfx_instance.glsl), the one the shading pass reads, so a run of casters that agree
 * on mesh and material is one draw here too; a skinned caster posed by the frame's joint
 * texture, as the model shader poses it. Written once in sokol-shdc's annotated
 * GLSL; tools/gen_shaders.py generates wgf_gfx_depth.glsl.h, committed.
 *
 * Only depth is written: the pass doesn't have a color attachment, so the fragment shader doesn't have
 * anything to say unless the material is alpha-tested, where a cut-out texel must not
 * cast (a leaf casts its shape, not its quad). That one is its own program (the _test
 * ones): a shader that can discard turns off a phone's GPU's early depth test, even where
 * it never does, and the others don't pass texture coordinates.
 *
 * vs_depth_params  light_view_proj, and instance_base (x: the draw's first record)
 * fs_depth_params  cutoff.x: the alpha cutoff (the _test programs)
 */

@include wgf_gfx_instance.glsl

@block depth_params
layout(binding=0) uniform vs_depth_params {
    mat4 light_view_proj;
    vec4 instance_base;
};
@end

@vs vs_depth
@include_block instance_data
@include_block depth_params
in vec3 position;
void main() {
    int record = int(instance_base.x) + gl_InstanceIndex;
    gl_Position = light_view_proj * (instance_model(record) * vec4(position, 1.0));
}
@end

@vs vs_depth_test
@include_block instance_data
@include_block depth_params
in vec3 position;
in vec2 texcoord0;
out vec2 v_uv0;
void main() {
    int record = int(instance_base.x) + gl_InstanceIndex;
    gl_Position = light_view_proj * (instance_model(record) * vec4(position, 1.0));
    v_uv0 = texcoord0;
}
@end

/* A skinned caster, posed by its joints as the model shader poses it. */
@vs vs_depth_skinned
@include_block instance_data
@include_block joint_data
@include_block depth_params
in vec3 position;
in vec4 joints;
in vec4 weights;
void main() {
    int record = int(instance_base.x) + gl_InstanceIndex;
    mat4 skin = skin_matrix(int(instance_extra(record).x), joints, weights);
    gl_Position = light_view_proj * (instance_model(record) * (skin * vec4(position, 1.0)));
}
@end

@vs vs_depth_skinned_test
@include_block instance_data
@include_block joint_data
@include_block depth_params
in vec3 position;
in vec2 texcoord0;
in vec4 joints;
in vec4 weights;
out vec2 v_uv0;
void main() {
    int record = int(instance_base.x) + gl_InstanceIndex;
    mat4 skin = skin_matrix(int(instance_extra(record).x), joints, weights);
    gl_Position = light_view_proj * (instance_model(record) * (skin * vec4(position, 1.0)));
    v_uv0 = texcoord0;
}
@end

@fs fs_depth
void main() {
}
@end

@fs fs_depth_test
layout(binding=1) uniform fs_depth_params {
    vec4 cutoff;
};
layout(binding=0) uniform texture2D base_color_tex;
layout(binding=0) uniform sampler base_color_smp;
in vec2 v_uv0;
void main() {
    if (texture(sampler2D(base_color_tex, base_color_smp), v_uv0).a < cutoff.x) {
        discard;
    }
}
@end

@program depth vs_depth fs_depth
@program depth_test vs_depth_test fs_depth_test
@program depth_skinned vs_depth_skinned fs_depth
@program depth_skinned_test vs_depth_skinned_test fs_depth_test
