/* The built-in shading, by wgf_lit and wgf_normal_mapped: drawn beside a built-in material's, pixel for pixel
 * (wgf_gfx_lit_window_test). */
@fs fs
@include_block wgf_surface
layout(binding=2) uniform params {
    vec3 albedo;
    float metallic;
    float roughness;
};
layout(binding=0) uniform texture2D normal_tex;
layout(binding=0) uniform sampler normal_smp;
void main() {
    vec3 color = albedo, glow = vec3(0.0);
    float metal = metallic, rough = roughness;
    vec3 normal = wgf_normal_mapped(texture(sampler2D(normal_tex, normal_smp), wgf_uv0).rgb);
    wgf_decals(color, metal, rough, normal, glow);
    wgf_output(wgf_lit(color, metal, rough, normal) + glow, 1.0);
}
@end
