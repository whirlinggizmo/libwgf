/* A layer's decals at SIMPLE (libwgf/gfx/src/decal/wgf_gfx_decal3d_simple.c): the pieces of surface cut out for
 * them, drawn over the surface once it is lit. A stain multiplies what is there, so that it is lit and shadowed as
 * the surface is, by one lookup a pixel and no light: blended as twice what is drawn times what is there, half is
 * no change. A second program adds a decal's own light. Every piece in the frame is one draw of each.
 *
 * simple_params  view_proj
 */
@include wgf_gfx_display.glsl

@vs vs_decal_simple
layout(binding=0) uniform simple_params {
    mat4 view_proj;
};
in vec3 position;
in vec4 inside; /* xyz where it is in the decal's box, -0.5 to 0.5, w its picture's layer */
in vec4 color;  /* a stain's: the tint, sRGB; a light's: linear. w how much it covers */
out vec4 v_inside;
out vec4 v_color;
void main() {
    gl_Position = view_proj * vec4(position, 1.0);
    v_inside = inside;
    v_color = color;
}
@end

@block decal_picture
layout(binding=0) uniform texture2DArray picture_tex;
layout(binding=0) uniform sampler picture_smp;
in vec4 v_inside;
in vec4 v_color;
out vec4 frag_color;

/* The picture's color here, sRGB, and how much it covers, fading as FULL's does near the box's top and bottom. */
vec4 pictured() {
    vec4 picture = texture(sampler2DArray(picture_tex, picture_smp), vec3(v_inside.xz + 0.5, v_inside.w + 0.25));
    float cover = picture.a * v_color.a * (1.0 - smoothstep(0.4, 0.5, abs(v_inside.y)));
    return vec4(picture.rgb / max(picture.a, 1e-4), cover);
}
@end

@fs fs_decal_stain
@include_block decal_picture
const float SURFACE = 0.55; /* the surface it is on, as bright as stone or wood: it isn't known here */
void main() {
    vec4 picture = pictured();
    vec3 change = min(picture.rgb * v_color.rgb / SURFACE, vec3(2.0));
    frag_color = vec4(0.5 * mix(vec3(1.0), change, picture.a), 1.0);
}
@end

@fs fs_decal_light
@include_block display
@include_block decal_picture
void main() {
    vec4 picture = pictured();
    frag_color = vec4(linear_to_srgb(srgb_to_linear(picture.rgb) * v_color.rgb * picture.a), 1.0);
}
@end

@program decal_stain vs_decal_simple fs_decal_stain
@program decal_light vs_decal_simple fs_decal_light
