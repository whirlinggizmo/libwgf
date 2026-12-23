/* The frame's per-placement records (wgf_gfx_model.glsl's shading pass and
 * wgf_gfx_depth.glsl's shadow pass read them): libwgt's wgt_gfx_instance.glsl (wgrender's).
 * One record a part of a model, eight texels, 128 records a row of an RGBA32F texture the
 * layer writes before any pass (libwgf/gfx/src/layer/wgf_gfx_layer3d.c); a draw specifies where
 * its first record is and the hardware counts from there, so any number of parts that
 * agree on everything else go up as one draw; and the joint matrices skinned parts are
 * posed by. Included, not a program of its own
 * (tools/gen_shaders.py skips a file with none). */

@block instance_data
layout(binding=9) uniform texture2D instance_tex;
layout(binding=9) uniform sampler instance_smp;
@image_sample_type instance_tex unfilterable_float
@sampler_type instance_smp nonfiltering

vec4 instance_texel(int record, int texel) {
    return texelFetch(sampler2D(instance_tex, instance_smp), ivec2((record % 128) * 8 + texel, record / 128), 0);
}
/* rows 0..2 of the model matrix; its last row is always (0, 0, 0, 1) */
mat4 instance_model(int r) {
    vec4 r0 = instance_texel(r, 0), r1 = instance_texel(r, 1), r2 = instance_texel(r, 2);
    return mat4(vec4(r0.x, r1.x, r2.x, 0.0),
                vec4(r0.y, r1.y, r2.y, 0.0),
                vec4(r0.z, r1.z, r2.z, 0.0),
                vec4(r0.w, r1.w, r2.w, 1.0));
}
/* rows 3..5: its inverse transpose, for normals; texels 3 and 4's w, how its texture
   coordinates scale (1, 1 but for a sprite drawn with a material, which shows a region) */
mat3 instance_normal(int r) {
    vec4 n0 = instance_texel(r, 3), n1 = instance_texel(r, 4), n2 = instance_texel(r, 5);
    return mat3(vec3(n0.x, n1.x, n2.x), vec3(n0.y, n1.y, n2.y), vec3(n0.z, n1.z, n2.z));
}
vec4 instance_tint(int r) { return instance_texel(r, 6); } /* linear, alpha as it is */
/* texel 5's w, free of the normals' matrix: the model's instance value (wgf_model_set_instance_value) */
float instance_value(int r) { return instance_texel(r, 5).w; }
/* x: a skinned part's first joint matrix in the frame's joint texture (below); y: the
   tangents' handedness, -1 where the placement mirrors them, times 1 and the mask tint
   (instance_mask_tint); zw: its texture coordinates'
   offset (0, 0 but for a sprite's region) */
vec4 instance_extra(int r) { return instance_texel(r, 7); }
float instance_handedness(vec4 extra) { return extra.y < 0.0 ? -1.0 : 1.0; }
/* the model's mask tint (wgf_model_set_mask_tint), linear, from the size of extra.y less 1: how far
   each 8-bit sRGB channel is below 255, so white is 0 (24 bits, which a float has exactly) */
vec3 instance_mask_tint(vec4 extra) {
    float bits = abs(extra.y) - 1.0;
    float r = floor(bits / 65536.0);
    float g = floor((bits - r * 65536.0) / 256.0);
    vec3 c = 1.0 - vec3(r, g, bits - r * 65536.0 - g * 256.0) / 255.0;
    return mix(c / 12.92, pow((max(c, vec3(0.04045)) + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}
@end

/* The frame's joint matrices (wgrender-c's joint texture, libwgt's): every skinned model's
 * skin's joints for the frame in one RGBA32F texture, a matrix three texels (its rows 0..2,
 * the last always 0 0 0 1), 256 a row, written once as the frame flushes. A joint matrix
 * takes a skinned vertex into its model's root's space, which the record places. Up to 4
 * joints weight a vertex; their matrices are blended, as glTF's skinning specifies. */
@block joint_data
layout(binding=7) uniform texture2D joint_tex;
layout(binding=7) uniform sampler joint_smp;
@image_sample_type joint_tex unfilterable_float
@sampler_type joint_smp nonfiltering

mat4 joint_at(int index) {
    ivec2 t = ivec2((index % 256) * 3, index / 256);
    vec4 r0 = texelFetch(sampler2D(joint_tex, joint_smp), t, 0);
    vec4 r1 = texelFetch(sampler2D(joint_tex, joint_smp), t + ivec2(1, 0), 0);
    vec4 r2 = texelFetch(sampler2D(joint_tex, joint_smp), t + ivec2(2, 0), 0);
    return mat4(vec4(r0.x, r1.x, r2.x, 0.0),
                vec4(r0.y, r1.y, r2.y, 0.0),
                vec4(r0.z, r1.z, r2.z, 0.0),
                vec4(r0.w, r1.w, r2.w, 1.0));
}
/* A vertex's joint as its buffer gives it, a fraction of 65535 (wgf_gfx_mesh_priv.h): its
   number into the skin's joints. */
int joint_number(float packed) { return int(packed * 65535.0 + 0.5); }
/* the blended joint matrix of a vertex: `base` the skin's first matrix, `joints` its 4 joints
   into the skin's (packed), `weights` theirs (summing to 1). A joint of no weight isn't fetched: most
   vertices follow one or two joints, and each joint is three of the texture's texels, which a
   phone's GPU reads slowly in a vertex shader (the robots, 400 of them on a phone: 16% faster). */
mat4 skin_matrix(int base, vec4 joints, vec4 weights) {
    mat4 m = mat4(0.0);
    if (weights.x != 0.0) m += weights.x * joint_at(base + joint_number(joints.x));
    if (weights.y != 0.0) m += weights.y * joint_at(base + joint_number(joints.y));
    if (weights.z != 0.0) m += weights.z * joint_at(base + joint_number(joints.z));
    if (weights.w != 0.0) m += weights.w * joint_at(base + joint_number(joints.w));
    return m;
}
/* A skin matrix's matrix for normals: its cofactor, which is its inverse transpose times its
   determinant, so a normal stays perpendicular under a joint scaled unevenly (squash and stretch)
   too; its sign kept for a mirroring joint. The normal is made unit later. */
mat3 skin_normal(mat4 skin) {
    vec3 a = skin[0].xyz, b = skin[1].xyz, c = skin[2].xyz;
    vec3 bc = cross(b, c);
    mat3 cofactor = mat3(bc, cross(c, a), cross(a, b));
    return dot(a, bc) < 0.0 ? -cofactor : cofactor;
}
@end
