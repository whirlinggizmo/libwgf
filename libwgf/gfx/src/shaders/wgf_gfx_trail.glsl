/* Trails (libwgf/gfx/src/trail/wgf_gfx_trail.c): a ribbon's triangles, made on the CPU each frame, each
 * vertex with its place in the layer and its color. Written once in sokol-shdc's annotated GLSL;
 * tools/gen_shaders.py generates wgf_gfx_trail.glsl.h, committed.
 *
 * Colors are the framebuffer's: sRGB values, 0..1, as immediate mode's.
 */

@vs vs_trail
layout(binding=0) uniform trail_params {
    mat4 view_proj;
};
in vec3 position;
in vec4 tint;
out vec4 color;
void main() {
    gl_Position = view_proj * vec4(position, 1.0);
    color = tint;
}
@end

@fs fs_trail
in vec4 color;
out vec4 frag_color;
void main() {
    frag_color = color;
}
@end

@program trail vs_trail fs_trail
