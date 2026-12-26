/* A decal's picture copied into its layer of the decals' texture (libwgf/gfx/src/decal/wgf_gfx_decal3d.c), a pass
 * a mip level: a triangle over the pass, each pixel the picture over the part of it that the pixel is. The color
 * is multiplied by its alpha, so that what is clear doesn't color what is beside it as it is filtered; a normal
 * map isn't.
 *
 * fill_params  fill (x: a pixel's share of the picture, y: 1 to multiply by the alpha, z: 1 for plain white) */
@vs vs_decal_fill
out vec2 v_uv;
void main() {
    vec2 at = vec2(gl_VertexIndex == 1 ? 3.0 : -1.0, gl_VertexIndex == 2 ? 3.0 : -1.0);
    v_uv = at * 0.5 + 0.5;
    gl_Position = vec4(at, 0.0, 1.0);
}
@end

@fs fs_decal_fill
layout(binding=0) uniform fill_params {
    vec4 fill;
};
layout(binding=0) uniform texture2D fill_tex;
layout(binding=0) uniform sampler fill_smp;
in vec2 v_uv;
out vec4 frag_color;
void main() {
    vec4 picture = textureGrad(sampler2D(fill_tex, fill_smp), v_uv, vec2(fill.x, 0.0), vec2(0.0, fill.x));
    picture = mix(picture, vec4(1.0), fill.z);
    frag_color = vec4(picture.rgb * mix(1.0, picture.a, fill.y), mix(1.0, picture.a, fill.y));
}
@end

@program decal_fill vs_decal_fill fs_decal_fill
