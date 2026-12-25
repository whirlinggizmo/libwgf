/* A model's outline (libwgf/gfx/src/layer/wgf_gfx_outline.c): the model drawn again in one flat color, its
 * shape as it is, or grown by a line's width around it. Placed by its record, and a skinned part posed by its
 * joints, as the model shader does both (wgf_gfx_instance.glsl). An alpha-tested part (_test) is cut out as it
 * is drawn. tools/gen_shaders.py generates wgf_gfx_outline.glsl.h, committed.
 *
 * vs_outline_params  view_proj; shape (x: the draw's first record; y: how much nearer the camera than it is a
 *                    point is tested, in the world's units; z: how far it is grown, in pixels); view (xy: the
 *                    viewport's size in pixels)
 * fs_outline_params  color (sRGB, its alpha as it is); cut (x: the alpha cutoff, y: the material's own alpha)
 */

@include wgf_gfx_instance.glsl

@block outline_place
layout(binding=0) uniform vs_outline_params {
    mat4 view_proj;
    vec4 shape;
    vec4 view;
};

vec4 placed(int record, vec3 position, vec3 normal) {
    vec4 clip = view_proj * (instance_model(record) * vec4(position, 1.0));
    vec4 way = view_proj * vec4(instance_normal(record) * normal, 0.0);
    /* what is hidden, or in plain view, by less than shape.y isn't told apart from its opposite: feet on a
     * floor, a hand on a wall. The matrix's rows of depth and w: along the view; w's is 0 where the camera is
     * orthographic. A perspective's depth is far_part + near_part / distance */
    vec3 depth = vec3(view_proj[0].z, view_proj[1].z, view_proj[2].z);
    vec3 ahead = vec3(view_proj[0].w, view_proj[1].w, view_proj[2].w);
    if (dot(ahead, ahead) < 0.5) {
        clip.z -= shape.y * length(depth);
    } else if (clip.w > 0.0) {
        float far_part = dot(depth, ahead);
        float near_part = clip.z - far_part * clip.w;
        clip.z = max((far_part + near_part / max(clip.w - shape.y, 0.01)) * clip.w, -0.999 * clip.w);
    }
    if (shape.z > 0.0) { /* out along its normal as it is seen, by the line's width whatever its distance */
        vec2 out_way = (way.xy * clip.w - clip.xy * way.w) * view.xy;
        clip.xy += out_way / max(length(out_way), 1e-6) * (2.0 * shape.z * clip.w) / view.xy;
    }
    return clip;
}
@end

@vs vs_outline
@include_block instance_data
@include_block outline_place
in vec3 position;
in vec3 normal;
void main() {
    gl_Position = placed(int(shape.x) + gl_InstanceIndex, position, normal);
}
@end

@vs vs_outline_test
@include_block instance_data
@include_block outline_place
in vec3 position;
in vec3 normal;
in vec2 texcoord0;
out vec2 v_uv0;
void main() {
    gl_Position = placed(int(shape.x) + gl_InstanceIndex, position, normal);
    v_uv0 = texcoord0;
}
@end

@vs vs_outline_skinned
@include_block instance_data
@include_block joint_data
@include_block outline_place
in vec3 position;
in vec3 normal;
in vec4 joints;
in vec4 weights;
void main() {
    int record = int(shape.x) + gl_InstanceIndex;
    mat4 skin = skin_matrix(int(instance_extra(record).x), joints, weights);
    gl_Position = placed(record, (skin * vec4(position, 1.0)).xyz, skin_normal(skin) * normal);
}
@end

@vs vs_outline_skinned_test
@include_block instance_data
@include_block joint_data
@include_block outline_place
in vec3 position;
in vec3 normal;
in vec2 texcoord0;
in vec4 joints;
in vec4 weights;
out vec2 v_uv0;
void main() {
    int record = int(shape.x) + gl_InstanceIndex;
    mat4 skin = skin_matrix(int(instance_extra(record).x), joints, weights);
    gl_Position = placed(record, (skin * vec4(position, 1.0)).xyz, skin_normal(skin) * normal);
    v_uv0 = texcoord0;
}
@end

/* A triangle over the viewport: the marks taken off. */
@vs vs_outline_clear
void main() {
    gl_Position = vec4(gl_VertexIndex == 1 ? 3.0 : -1.0, gl_VertexIndex == 2 ? 3.0 : -1.0, 0.0, 1.0);
}
@end

@fs fs_outline
layout(binding=1) uniform fs_outline_params {
    vec4 color;
    vec4 cut;
};
out vec4 frag_color;
void main() {
    frag_color = color;
}
@end

@fs fs_outline_test
layout(binding=1) uniform fs_outline_params {
    vec4 color;
    vec4 cut;
};
layout(binding=0) uniform texture2D base_color_tex;
layout(binding=0) uniform sampler base_color_smp;
in vec2 v_uv0;
out vec4 frag_color;
void main() {
    if (texture(sampler2D(base_color_tex, base_color_smp), v_uv0).a * cut.y < cut.x) {
        discard;
    }
    frag_color = color;
}
@end

@fs fs_outline_clear
out vec4 frag_color;
void main() {
    frag_color = vec4(0.0);
}
@end

@program outline vs_outline fs_outline
@program outline_test vs_outline_test fs_outline_test
@program outline_skinned vs_outline_skinned fs_outline
@program outline_skinned_test vs_outline_skinned_test fs_outline_test
@program outline_clear vs_outline_clear fs_outline_clear
