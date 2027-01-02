/* A custom shader that reads the lights one by one (wgf_light, wgf_shadow), for the tests. */
@fs fs
@include_block wgf_surface
layout(binding=2) uniform params {
    vec3 albedo;
};

void main() {
    vec3 n = normalize(wgf_normal), light = wgf_ambient();
    for (int i = 0; i < 8; i++) {
        if (i >= wgf_light_count()) {
            break;
        }
        vec3 to_light;
        vec3 radiance = wgf_light(i, wgf_world_pos, to_light);
        light += radiance * max(dot(n, to_light), 0.0) * wgf_shadow(i, wgf_world_pos, n) *
                 (0.5 + 0.5 * wgf_light_specular(i));
    }
    wgf_output(albedo * light / 3.14159265, 1.0);
}
@end
