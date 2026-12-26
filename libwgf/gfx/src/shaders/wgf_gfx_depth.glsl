/* The shadow maps' depth pass (libwgf/gfx/src/layer/wgf_gfx_shadow.c): the casters as a light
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
 * it never does, and the others don't pass texture coordinates. A blob's discards too.
 *
 * vs_depth_params  light_view_proj, and instance_base (x: the draw's first record; a blob's, y:
 *                  the map's size, z: how much nearer the light it is cast than it is)
 * fs_depth_params  cutoff.x: the alpha cutoff (the _test programs)
 */

@include wgf_gfx_instance.glsl

@block depth_params
layout(binding=0) uniform vs_depth_params {
    vec4 instance_base; /* first, so that the rest isn't sent with it */
    mat4 light_view_proj;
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

/* A blob (wgf_model_set_shadow_shape): a flattened unit sphere, its strength its tint's alpha. It lies on
 * its ground, where the light's bias would hide it: its depth is that of the same point brought
 * instance_base.z nearer the light, so its shadow is where it is. */
@vs vs_depth_blob
@include_block instance_data
@include_block depth_params
in vec3 position;
out vec3 v_blob; /* across it, its edge at 1; its strength */
flat out vec2 v_ground; /* the texel the world's origin falls in, which a sun's map moves by whole ones */
void main() {
    int record = int(instance_base.x) + gl_InstanceIndex;
    vec4 tint = instance_tint(record);
    vec4 clip = light_view_proj * (instance_model(record) * vec4(position, 1.0));
    /* the matrix's rows of depth and w: along the light's view; w's is 0 where the light is directional */
    vec3 depth = vec3(light_view_proj[0].z, light_view_proj[1].z, light_view_proj[2].z);
    vec3 ahead = vec3(light_view_proj[0].w, light_view_proj[1].w, light_view_proj[2].w);
    float far_part = dot(depth, ahead); /* a perspective's depth: far_part + near_part / distance */
    float near_part = clip.z - far_part * clip.w;
    if (dot(ahead, ahead) < 0.5) {
        clip.z -= instance_base.z * length(depth);
        v_ground = floor((light_view_proj[3].xy * 0.5 + 0.5) * instance_base.y + 0.5);
    } else {
        v_ground = vec2(0.0);
        clip.z = (far_part + near_part / max(clip.w - instance_base.z, 0.01)) * clip.w;
    }
    gl_Position = clip;
    v_blob = vec3(position.xz, tint.w);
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

/* A map records whether a texel is shadowed, not how much, so a blob casts from a share of its
 * texels, its strength in the middle and fading to none at its edge: those whose noise is below it.
 * The light's filter blends them. The noise is even over any few texels, and isn't a pattern that
 * repeats, whose rows would show (interleaved gradient noise, Jimenez's). It is the map's own, so
 * overlapping blobs cast from the same texels, and the strongest is what shows; and under a sun it is
 * counted from the world's origin, so it stays on the ground as the camera moves. */
@fs fs_depth_blob
in vec3 v_blob;
flat in vec2 v_ground;
void main() {
    vec2 texel = mod(floor(gl_FragCoord.xy) - v_ground, 1024.0);
    float noise = fract(52.9829189 * fract(dot(texel, vec2(0.06711056, 0.00583715))));
    if (v_blob.z * (1.0 - smoothstep(0.4, 1.0, length(v_blob.xy))) <= noise) {
        discard;
    }
}
@end

/* A triangle over the viewport at the far end: one view of a map cleared, its other views retained. */
@vs vs_depth_clear
void main() {
    gl_Position = vec4(gl_VertexIndex == 1 ? 3.0 : -1.0, gl_VertexIndex == 2 ? 3.0 : -1.0, 1.0, 1.0);
}
@end

@program depth vs_depth fs_depth
@program depth_clear vs_depth_clear fs_depth
@program depth_blob vs_depth_blob fs_depth_blob
@program depth_test vs_depth_test fs_depth_test
@program depth_skinned vs_depth_skinned fs_depth
@program depth_skinned_test vs_depth_skinned_test fs_depth_test
