/* A 3D layer's look (libwgf/gfx/src/layer/wgf_gfx_layer3d_look.c): its bloom and grading, on its picture. The
 * picture is what is on the screen without them, tone mapped, sRGB, and premultiplied by its alpha, which is past
 * 1 where a part isn't see-through: by how bright the part is, in linear light. Five programs, each a triangle
 * over its pass: the first level of the bloom, a quarter of the picture's size and only what is past the
 * threshold; each level half the one before; each level blended over the one before it, on the way back; the
 * picture with the bloom; and the picture with the bloom and the grading, which costs more. A target is stored top row first and every level alike, so only the last pass, onto
 * the screen, turns it (look_view's y).
 *
 * look_params  texel (xy: one of the source's texels; z: the threshold; w: how much of a level is the next, or
 *              for the first level the layer's tone mapping, as u_tonemap.x)
 * look_final   grade (x: the bloom's strength; y: contrast; z: saturation); tint (rgb: the color filter, linear)
 */
@include wgf_gfx_display.glsl

@vs vs_look
layout(binding=0) uniform look_view {
    vec4 clip; /* y: -1 to turn the picture over */
};
out vec2 v_uv;
void main() {
    vec2 at = vec2(gl_VertexIndex == 1 ? 3.0 : -1.0, gl_VertexIndex == 2 ? 3.0 : -1.0);
    v_uv = vec2(at.x, at.y * clip.y) * 0.5 + 0.5;
    gl_Position = vec4(at, 0.0, 1.0);
}
@end

@block look_source
layout(binding=1) uniform look_params {
    vec4 texel;
};
layout(binding=0) uniform texture2D look_tex;
layout(binding=0) uniform sampler look_smp;
in vec2 v_uv;
out vec4 frag_color;

vec4 at(float x, float y) {
    return textureLod(sampler2D(look_tex, look_smp), v_uv + vec2(x, y) * texel.xy, 0.0);
}

/* Half the size, by 13 samples (Jimenez 2014): a bright point as it moves doesn't flicker. */
vec4 halved() {
    vec4 near_ones = at(-1.0, -1.0) + at(1.0, -1.0) + at(-1.0, 1.0) + at(1.0, 1.0);
    vec4 sides = at(0.0, -2.0) + at(-2.0, 0.0) + at(2.0, 0.0) + at(0.0, 2.0);
    vec4 corners = at(-2.0, -2.0) + at(2.0, -2.0) + at(-2.0, 2.0) + at(2.0, 2.0);
    return near_ones * 0.125 + sides * 0.0625 + corners * 0.03125 + at(0.0, 0.0) * 0.125;
}
@end

@fs fs_look_first
@include_block display
@include_block look_source

/* The color light had before the tone mapping, which bleaches what is bright: from what is shown of it, and how
 * bright its brightest channel was. In proportion alone. */
vec3 unbleached(vec3 shown, float bright) {
    if (texel.w == 1.0 && bright > 0.8) { /* tonemap_neutral, undone */
        float peak = 1.0 - 0.0576 / (max(bright - 0.04, 0.76) - 0.52);
        float bleach = 1.0 - 1.0 / (0.15 * (bright - 0.04 - peak) + 1.0);
        return max(shown - peak * bleach, vec3(0.0));
    }
    if (texel.w == 2.0) { /* tonemap_aces, undone: each channel its own quadratic */
        vec3 y = min(shown, vec3(0.999));
        vec3 a = 2.51 - 2.43 * y, b = 0.59 * y - 0.03;
        return (b + sqrt(b * b + 0.56 * a * y)) / (2.0 * a);
    }
    return shown;
}

void main() {
    /* a quarter of the size: 4 samples, each the GPU's blend of 4 texels, are all 16 */
    vec4 picture = (at(-1.0, -1.0) + at(1.0, -1.0) + at(-1.0, 1.0) + at(1.0, 1.0)) * 0.25;
    vec3 color = srgb_to_linear(max(picture.rgb, vec3(0.0)));
    float shown = max(color.r, max(color.g, color.b));
    /* a part's own brightness, or what was added on it past white: particles, the glow of a spell */
    float bright = max(picture.a - 1.0, shown > 1.0 ? shown : 0.0);
    if (picture.a - 1.0 >= shown) {
        color = unbleached(color, picture.a - 1.0);
        shown = max(color.r, max(color.g, color.b));
    }
    frag_color = vec4(color * (min(max(bright - texel.z, 0.0), 64.0) / max(shown, 1e-3)), 1.0);
}
@end

@fs fs_look_down
@include_block look_source
void main() {
    frag_color = vec4(halved().rgb, 1.0);
}
@end

@fs fs_look_up
@include_block look_source
void main() { /* a tent of nine */
    vec4 sum = at(0.0, 0.0) * 4.0 + (at(-1.0, 0.0) + at(1.0, 0.0) + at(0.0, -1.0) + at(0.0, 1.0)) * 2.0 +
               at(-1.0, -1.0) + at(1.0, -1.0) + at(-1.0, 1.0) + at(1.0, 1.0);
    frag_color = vec4(sum.rgb / 16.0, texel.w);
}
@end

@block look_picture
layout(binding=1) uniform look_final {
    vec4 grade;
    vec4 tint;
};
layout(binding=0) uniform texture2D picture_tex;
layout(binding=0) uniform sampler picture_smp;
layout(binding=1) uniform texture2D bloom_tex;
layout(binding=1) uniform sampler bloom_smp;
in vec2 v_uv;
out vec4 frag_color;

/* The bloom to add, 0..1, as far as there is room for it: what is bright already stays as it is. */
vec3 glow() {
    vec3 light = textureLod(sampler2D(bloom_tex, bloom_smp), v_uv, 0.0).rgb * grade.x;
    return light / (1.0 + light);
}
@end

/* The bloom alone. A square stands for sRGB's curve, both ways: near it, exactly undone where there isn't any
 * glow, and a third of the cost over a whole screen. */
@fs fs_look_glow
@include_block look_picture
void main() {
    vec4 picture = textureLod(sampler2D(picture_tex, picture_smp), v_uv, 0.0);
    vec3 color = min(picture.rgb, vec3(1.0));
    color *= color;
    frag_color = vec4(sqrt(color + (1.0 - color) * glow()), min(picture.a, 1.0));
}
@end

@fs fs_look_final
@include_block display
@include_block look_picture

void main() {
    vec4 picture = textureLod(sampler2D(picture_tex, picture_smp), v_uv, 0.0);
    vec3 color = min(srgb_to_linear(max(picture.rgb, vec3(0.0))), vec3(1.0));
    color += (1.0 - color) * glow();
    color *= tint.rgb;
    float bright = dot(color, vec3(0.2126, 0.7152, 0.0722));
    if (grade.y != 1.0) {
        float graded = 0.18 * pow(max(bright, 1e-5) / 0.18, grade.y);
        color *= graded / max(bright, 1e-5);
        bright = graded;
    }
    color = mix(vec3(bright), color, grade.z);
    frag_color = vec4(linear_to_srgb(color), clamp(picture.a, 0.0, 1.0));
}
@end

@program look_first vs_look fs_look_first
@program look_down vs_look fs_look_down
@program look_up vs_look fs_look_up
@program look_glow vs_look fs_look_glow
@program look_final vs_look fs_look_final
