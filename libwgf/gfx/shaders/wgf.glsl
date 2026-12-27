/* libwgf's custom shaders: what libwgf provides a material's shader (wgf_shader.h), libwgt's
 * wgt.glsl (wgrender's wgr.glsl) with libwgt's names wgf_ for wgt_, trimmed to what libwgf
 * draws: models, skinned ones too (a skinned part is posed by its joints after the vertex
 * hook). A sprite given a custom material is drawn as a model's quad is, by the same
 * programs, over its region of its texture (wgf_sprite.h). wgf-pack-shader places
 * this file in front of yours, adds libwgf's vertex shader, and compiles the result for
 * every backend libwgf runs on into a .wgfshader file (wgf_shader_create).
 *
 * Your file has a fragment shader named `fs`, and may have a vertex hook:
 *
 *     @block vertex                           (optional)
 *     void wgf_vertex(inout vec3 position, inout vec3 normal) { ... }   object space;
 *     @end                                    wgf_time() is available
 *
 *     @fs fs
 *     @include_block wgf_surface
 *     layout(binding=2) uniform params { vec4 tint; float speed; };  your parameters
 *     layout(binding=0) uniform texture2D noise_tex;                  your textures
 *     layout(binding=0) uniform sampler noise_smp;
 *     void main() {
 *         vec4 n = texture(sampler2D(noise_tex, noise_smp), wgf_uv0);
 *         wgf_output(tint.rgb * n.r, 1.0);
 *     }
 *     @end
 *
 * Textures 8 and up, samplers 8 and up, and uniform blocks 0, 1, and 4 are libwgf's.
 * What your vertex block passes to your fragment shader has locations 8 to 11, which are yours: 0 to 7 are
 * libwgf's, and those past 11 may be. In the vertex block, `layout(location=8) out vec3 glow;`, and in the
 * fragment shader, `layout(location=8) in vec3 glow;`.
 * Parameters: the members of uniform block binding 2 in the fragment shader and binding 3
 * in the vertex hook, set by name with wgf_material_set_float / _vec2 / _vec3 / _vec4 /
 * _int / _color (float, vec2, vec3, vec4, int; not arrays or matrices). Names must differ
 * between the two blocks. Colors given as wgf_color_t are converted to linear, as built-in
 * materials' are. Textures: each texture2D (up to 8, in the fragment shader, bindings 0-7)
 * is set by its name with wgf_material_set_texture, and sampled with the sampler it is
 * paired with in texture(sampler2D(...)), which wgf_material_set_texture_sampling sets up.
 * A texture that isn't set, or is still loading, is white. A textureCube among them is a
 * cubemap (wgf_cubemap.h), set by its name with wgf_material_set_cubemap and sampled by a
 * direction in texture(samplerCube(sky_tex, sky_smp), dir): a skybox by the view's direction
 * (wgf_world_pos - wgf_camera_position()), a reflection by reflect(). White unset or loading,
 * a magenta and black checker once it has FAILED; its faces are as stored (an image's sRGB:
 * wgf_srgb_to_linear), filtered by its sampling's filter, clamped at its edges.
 *
 * Fragment inputs (wgf_surface), world space:
 *   wgf_world_pos   vec3   the surface point
 *   wgf_normal      vec3   the interpolated vertex normal (not normalized; facing out of
 *                         the front face)
 *   wgf_tangent     vec4   xyz tangent, w bitangent sign (glTF's)
 *   wgf_uv0, wgf_uv1 vec2  texture coordinate sets 0 and 1
 *   wgf_color       vec4   the vertex color, linear (white where the mesh has none)
 *   wgf_tint        vec4   this placement's tint, linear rgba (wgf_model_set_tint). It
 *                         comes from the placement's record, so models that differ only by
 *                         tint still share one draw
 *   wgf_instance_value float  this placement's own number (wgf_model_set_instance_value; 0
 *                         by default), from its record too: what one model of many shows
 *                         alone. A hit's flash: mix(color, vec3(1.0), wgf_instance_value).
 *                         A dissolve's amount, a damage glow. The built-in shading flashes
 *                         toward white by it; a surface shader reads it and does as it likes
 * and functions:
 *   wgf_lit(albedo, metallic, roughness, normal)   the surface lit as a built-in PBR material
 *                         is: by the layer's lights, their highlights and shadows, its ambient
 *                         light, and its environment (linear rgb, for wgf_output). `albedo` is
 *                         the base color, linear; `normal` a unit vector, wgf_normal_mapped's,
 *                         or a shader's own. So a shader that changes one thing, a hole, a
 *                         dissolve, a color, says that alone and calls this. What glows is
 *                         added to it
 *   wgf_normal_mapped(texel)   the unit normal here, bent by a normal map's `texel`, sampled
 *                         at wgf_uv0, or at it scaled and moved (glTF's maps: green is up the
 *                         texture). vec3(0.5, 0.5, 1.0) for no map. It faces the viewer on a
 *                         back face
 *   wgf_decals(albedo, metallic, roughness, normal, emissive)   lays the decals that reach
 *                         here (wgf_decal3d.h, a layer's at FULL) on the surface: each
 *                         argument is changed in place. Call it before wgf_lit, and add what
 *                         `emissive` is after it to what is lit. Without the call the material
 *                         doesn't have any
 *   wgf_time()             seconds since the program started
 *   wgf_camera_position()  world space
 *   wgf_ambient()          the layer's ambient light, linear rgb
 *   wgf_light_count()      the lights reaching this model (0..8)
 *   wgf_light(i, pos, out to_light)   light i's radiance arriving at world position `pos`
 *                         (linear rgb, attenuated), and the unit direction from `pos`
 *                         toward the light
 *   wgf_light_specular(i)  how much of light i's highlight shows, 0..1 (wgf_light_set_specular):
 *                         times its specular term. The lights with one are the first
 *   wgf_environment_intensity()   the layer's environment lighting strength (0: none;
 *                         the functions below then return black)
 *   wgf_environment_diffuse(n)    light from the environment arriving around normal n
 *                         (irradiance / pi, linear rgb): times the diffuse color
 *   wgf_environment_specular(n, v, roughness)   the environment reflected toward the
 *                         viewer (v: unit vector from the surface to the camera), blurred
 *                         for perceptual roughness 0..1 (linear rgb)
 *   wgf_environment_brdf(n_dot_v, roughness)   split-sum scale (x) and bias (y): specular
 *                         reflection = wgf_environment_specular(...) * (f0 * x + y)
 *   wgf_shadow(i, pos, n)  how much of light i reaches `pos` on a surface facing `n`: 1 in
 *                         the open, 0 in shadow. A light that casts has a map, and
 *                         shadows a model up to its wgf_model_set_max_shadows; the rest, and every light on a model that doesn't
 *                         receive shadows, are 1. Multiply it into that light's share, as
 *                         built-in materials do; it has the light's shadow strength in it,
 *                         and fades out where the light's map ends
 *   Built-in materials use exactly these.
 *   wgf_srgb_to_linear(c), wgf_linear_to_srgb(c)
 *   wgf_output(color, alpha)   write the pixel: `color` is linear rgb. Applies the
 *                         placement's tint, the material's alpha cutoff (MASK), and the
 *                         layer's exposure and tone mapping, then encodes sRGB. Call it
 *                         once, at the end.
 *   wgf_output_untinted(color, alpha)   the same without the tint, for a shader that
 *                         applies wgf_tint itself, where it wants: a hit's flash to white
 *                         on an enemy tinted red is
 *                         wgf_output_untinted(mix(color * wgf_tint.rgb, vec3(1.0),
 *                         wgf_instance_value), alpha * wgf_tint.a)
 * Lighting is linear and, as for built-in materials, the framebuffer stores sRGB. Names
 * starting with wgf_ are libwgf's.
 *
 * SCREEN EFFECTS (wgf_render_add_effect): a fragment shader that includes wgf_screen
 * instead of wgf_surface is a screen effect: it redraws the finished frame, pixel by pixel,
 * and has no surface, lighting or vertex hook. Its material can't be given to a model, and
 * a surface shader's can't be added as an effect.
 *
 *     @fs fs
 *     @include_block wgf_screen
 *     layout(binding=2) uniform params { float strength; };
 *     void main() {
 *         vec2 d = wgf_screen_uv - 0.5;
 *         wgf_output(wgf_screen_color().rgb * (1.0 - dot(d, d) * strength), 1.0);
 *     }
 *     @end
 *
 * Parameters and textures work as above (block binding 2, textures 0-7). Inputs:
 *   wgf_screen_uv     vec2   this pixel, 0..1 from the top-left corner
 *   wgf_screen_color()       the frame here, linear rgba
 *   wgf_screen_color_at(uv)  the frame elsewhere (a blur, chromatic aberration)
 *   wgf_screen_size()  vec2  the frame in pixels, and wgf_screen_texel() = 1 / that
 *   wgf_time(), wgf_srgb_to_linear(c), wgf_linear_to_srgb(c)
 *   wgf_output(color, alpha)  write the pixel (linear rgb, encoded to sRGB). No tint,
 *                         cutoff or tone mapping: an effect draws over the screen. */

@block wgf_color
vec3 wgf_srgb_to_linear(vec3 c) {
    vec3 lo = c / 12.92;
    vec3 hi = pow((max(c, vec3(0.04045)) + 0.055) / 1.055, vec3(2.4));
    return mix(lo, hi, step(vec3(0.04045), c));
}

vec3 wgf_linear_to_srgb(vec3 c) {
    c = clamp(c, vec3(0.0), vec3(1.0));
    vec3 lo = c * 12.92;
    vec3 hi = 1.055 * pow(max(c, vec3(0.0031308)), vec3(1.0 / 2.4)) - 0.055;
    return mix(lo, hi, step(vec3(0.0031308), c));
}
@end

/* ----------------------------------------------------------------- vertex ---- */

@block wgf_vertex_default
void wgf_vertex(inout vec3 position, inout vec3 normal) {
}
@end

/* The model vertex shader's uniforms and inputs, before the hook (which may call
 * wgf_time()). Each placement's matrices and tint are its record in the frame's instance
 * texture, as the built-in shading's are (libwgf/gfx/src/shaders/wgf_gfx_instance.glsl):
 * the draw specifies where its first record is, and gl_InstanceIndex counts from there. */
@block wgf_vs_model_uniforms
layout(binding=0) uniform wgf_object {
    mat4 wgf_view_proj;
    vec4 wgf_object_time; /* x seconds, y this draw's first record */
};
layout(binding=11) uniform texture2D wgf_instance_tex;
layout(binding=10) uniform sampler wgf_data_smp;
@image_sample_type wgf_instance_tex unfilterable_float
@sampler_type wgf_data_smp nonfiltering
/* locations match libwgf's vertex layout (wgf_gfx_mesh) */
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 texcoord0;
layout(location=3) in vec2 texcoord1;
layout(location=4) in vec4 tangent;
layout(location=5) in vec4 color0;
layout(location=0) out vec3 wgf_world_pos;
layout(location=1) out vec3 wgf_normal;
layout(location=2) out vec4 wgf_tangent;
layout(location=3) out vec2 wgf_uv0;
layout(location=4) out vec2 wgf_uv1;
layout(location=5) out vec4 wgf_color;
layout(location=6) out vec4 wgf_tint;
layout(location=7) out float wgf_instance_value;

float wgf_time() { return wgf_object_time.x; }

vec4 wgf_instance_texel(int record, int texel) {
    return texelFetch(sampler2D(wgf_instance_tex, wgf_data_smp), ivec2((record % 128) * 8 + texel, record / 128), 0);
}
@end

@block wgf_vs_model_main
void main() {
    vec3 p = position;
    vec3 n = normal;
    int record = int(wgf_object_time.y) + gl_InstanceIndex;
    vec4 r0 = wgf_instance_texel(record, 0), r1 = wgf_instance_texel(record, 1), r2 = wgf_instance_texel(record, 2);
    mat4 model = mat4(vec4(r0.x, r1.x, r2.x, 0.0), vec4(r0.y, r1.y, r2.y, 0.0),
                      vec4(r0.z, r1.z, r2.z, 0.0), vec4(r0.w, r1.w, r2.w, 1.0));
    vec4 n0 = wgf_instance_texel(record, 3), n1 = wgf_instance_texel(record, 4), n2 = wgf_instance_texel(record, 5);
    mat3 normal_mat = mat3(vec3(n0.x, n1.x, n2.x), vec3(n0.y, n1.y, n2.y), vec3(n0.z, n1.z, n2.z));
    wgf_vertex(p, n);
    vec4 world = model * vec4(p, 1.0);
    gl_Position = wgf_view_proj * world;
    wgf_world_pos = world.xyz;
    wgf_normal = normal_mat * n;
    /* the record's last texel: y the tangents' handedness, -1 where the placement mirrors;
       zw, with texels 3 and 4's w, the part of the textures it shows (a sprite's region) */
    vec4 extra = wgf_instance_texel(record, 7);
    wgf_tangent = vec4(mat3(model) * tangent.xyz, tangent.w * (extra.y < 0.0 ? -1.0 : 1.0));
    wgf_uv0 = texcoord0 * vec2(n0.w, n1.w) + extra.zw;
    wgf_uv1 = texcoord1 * vec2(n0.w, n1.w) + extra.zw;
    wgf_color = color0;
    wgf_tint = wgf_instance_texel(record, 6);
    wgf_instance_value = wgf_instance_texel(record, 5).w;
}
@end

/* A skinned part's (glTF's skins): its vertex, after the hook, posed by its joints (four,
 * weighted) from the frame's joint matrices, then placed by its record, its file root's
 * placement (the built-in shading's, libwgf/gfx/src/shaders/wgf_gfx_model.glsl). Its normal is
 * turned by the skin's cofactor (its inverse transpose times its determinant), so it stays
 * perpendicular under a joint scaled unevenly too. */
@block wgf_vs_model_skinned_main
layout(binding=12) uniform texture2D wgf_joint_tex;
@image_sample_type wgf_joint_tex unfilterable_float
layout(location=6) in vec4 wgf_joints; /* each a fraction of 65535: its number into the skin's */
layout(location=7) in vec4 wgf_weights;

mat4 wgf_joint_at(int index) {
    ivec2 t = ivec2((index % 256) * 3, index / 256);
    vec4 r0 = texelFetch(sampler2D(wgf_joint_tex, wgf_data_smp), t, 0);
    vec4 r1 = texelFetch(sampler2D(wgf_joint_tex, wgf_data_smp), t + ivec2(1, 0), 0);
    vec4 r2 = texelFetch(sampler2D(wgf_joint_tex, wgf_data_smp), t + ivec2(2, 0), 0);
    return mat4(vec4(r0.x, r1.x, r2.x, 0.0), vec4(r0.y, r1.y, r2.y, 0.0),
                vec4(r0.z, r1.z, r2.z, 0.0), vec4(r0.w, r1.w, r2.w, 1.0));
}

void main() {
    vec3 p = position;
    vec3 n = normal;
    int record = int(wgf_object_time.y) + gl_InstanceIndex;
    vec4 r0 = wgf_instance_texel(record, 0), r1 = wgf_instance_texel(record, 1), r2 = wgf_instance_texel(record, 2);
    mat4 model = mat4(vec4(r0.x, r1.x, r2.x, 0.0), vec4(r0.y, r1.y, r2.y, 0.0),
                      vec4(r0.z, r1.z, r2.z, 0.0), vec4(r0.w, r1.w, r2.w, 1.0));
    vec4 n0 = wgf_instance_texel(record, 3), n1 = wgf_instance_texel(record, 4), n2 = wgf_instance_texel(record, 5);
    mat3 normal_mat = mat3(vec3(n0.x, n1.x, n2.x), vec3(n0.y, n1.y, n2.y), vec3(n0.z, n1.z, n2.z));
    vec4 extra = wgf_instance_texel(record, 7); /* x the skin's first joint matrix, y handedness */
    int base = int(extra.x);
    ivec4 j = ivec4(wgf_joints * 65535.0 + 0.5);
    mat4 skin = wgf_weights.x * wgf_joint_at(base + j.x) + wgf_weights.y * wgf_joint_at(base + j.y)
              + wgf_weights.z * wgf_joint_at(base + j.z) + wgf_weights.w * wgf_joint_at(base + j.w);
    wgf_vertex(p, n);
    vec4 world = model * (skin * vec4(p, 1.0));
    gl_Position = wgf_view_proj * world;
    wgf_world_pos = world.xyz;
    vec3 sa = skin[0].xyz, sb = skin[1].xyz, sc = skin[2].xyz, sbc = cross(sb, sc);
    mat3 cofactor = mat3(sbc, cross(sc, sa), cross(sa, sb));
    wgf_normal = normal_mat * ((dot(sa, sbc) < 0.0 ? -cofactor : cofactor) * n);
    wgf_tangent = vec4(mat3(model) * (mat3(skin) * tangent.xyz), tangent.w * (extra.y < 0.0 ? -1.0 : 1.0));
    wgf_uv0 = texcoord0;
    wgf_uv1 = texcoord1;
    wgf_color = color0;
    wgf_tint = wgf_instance_texel(record, 6);
    wgf_instance_value = wgf_instance_texel(record, 5).w;
}
@end

/* Screen effects (wgf_render_add_effect): one triangle covering the frame, drawn over the
 * finished one. No vertex buffer and no vertex hook: the fragment shader is the whole
 * effect. */
@block wgf_vs_screen_main
layout(binding=0) uniform wgf_screen_view {
    vec4 wgf_screen_clip; /* y: -1 where clip space is drawn upside down (into a texture, on GL) */
};
layout(location=0) out vec2 wgf_screen_uv;
void main() {
    /* (0,0), (2,0), (0,2): a triangle whose middle is the frame */
    vec2 c = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    gl_Position = vec4(c.x * 2.0 - 1.0, (c.y * 2.0 - 1.0) * wgf_screen_clip.y, 0.0, 1.0);
    wgf_screen_uv = vec2(c.x, 1.0 - c.y); /* the top-left corner's 0,0 */
}
@end

/* --------------------------------------------------------------- fragment ---- */

@block wgf_screen
@include_block wgf_color
layout(binding=1) uniform wgf_screen_frame {
    vec4 wgf_screen_info; /* xy size in pixels, z seconds */
};
layout(binding=8) uniform texture2D wgf_screen_tex;
layout(binding=8) uniform sampler wgf_screen_smp;
layout(location=0) in vec2 wgf_screen_uv;
out vec4 wgf_frag_color;

float wgf_time() { return wgf_screen_info.z; }
vec2 wgf_screen_size() { return wgf_screen_info.xy; }
vec2 wgf_screen_texel() { return 1.0 / max(wgf_screen_info.xy, vec2(1.0)); }

/* The frame at `uv` (from the top-left corner), linear rgba. libwgf's frame textures are
 * stored top row first on every backend (a texture drawn into on GL is drawn upside down,
 * libwgf/gfx/src/render/wgf_gfx_render.c), so where libwgt flips by a flag, this doesn't. */
vec4 wgf_screen_color_at(vec2 uv) {
    vec4 c = texture(sampler2D(wgf_screen_tex, wgf_screen_smp), uv);
    return vec4(wgf_srgb_to_linear(c.rgb), c.a);
}

vec4 wgf_screen_color() { return wgf_screen_color_at(wgf_screen_uv); }

void wgf_output(vec3 color, float alpha) {
    wgf_frag_color = vec4(wgf_linear_to_srgb(color), alpha);
}
@end

@block wgf_surface
@include_block wgf_color
layout(binding=1) uniform wgf_frame {
    vec4 wgf_camera_time;    /* xyz camera position, w seconds */
    vec4 wgf_ambient_count;  /* rgb ambient (linear), w number of lights */
    vec4 wgf_output_params;  /* x alpha cutoff (0 none), y tone mapping (0 none, 1 neutral, 2 ACES), z exposure scale,
                                w 1: not see-through, its alpha written 1 and how bright it is, for bloom */
    vec4 wgf_light_pos_range[8];  /* xyz position, w range (0 unlimited) */
    vec4 wgf_light_dir_type[8];   /* xyz direction the light travels, w type (0 directional, 1 point, 2 spot) */
    vec4 wgf_light_radiance[8];   /* rgb color x intensity, linear */
    vec4 wgf_light_spot[8];       /* x cos(inner angle), y cos(outer angle), z shadow slot (-1: none), w its highlight */
    vec4 wgf_env;                 /* x intensity (0 none), y the cube's last mip, z/w cos/sin of its rotation */
    vec4 wgf_sh[9];               /* the environment's irradiance / pi, spherical harmonics (xyz) */
    /* shadows: a slot for each of the model's lights that shadows it, its map a layer of one. A light's slot is
     * wgf_light_spot[i].z (-1: none); the rest is per slot */
    mat4 wgf_shadow_mat[8];       /* world -> that light's clip space; a point light's: -> from the light */
    vec4 wgf_shadow_params[8];    /* x its layer times 4 + its filter, y a texel in world units, z/w bias constant, slope */
    vec4 wgf_shadow_tint[8];      /* rgb what a shadow retains (linear), w bias texels -> depth; a point light's: its view's share */
    vec4 wgf_shadow_extra[8];     /* x strength; a perspective (spot) map: y/z its near and far, w 1; a point light's w 2 */
    vec4 wgf_shadow_map;          /* x 1 = the map's first row is its top, y 1/its size */
};
layout(binding=8) uniform textureCube wgf_env_tex;
layout(binding=8) uniform sampler wgf_env_smp; /* the BRDF table shares it: both are linear, clamped */
layout(binding=9) uniform texture2D wgf_brdf_tex;
layout(binding=10) uniform texture2DArray wgf_shadow_tex;
layout(binding=9) uniform sampler wgf_shadow_smp;
layout(binding=4) uniform wgf_decal_frame {
    vec4 wgf_decal_rows[24]; /* the decals laid here: world -> its box, -0.5 to 0.5, three rows each */
    vec4 wgf_decal_tint[8];  /* rgb linear, a how much it covers */
    vec4 wgf_decal_glow[8];  /* rgb its light, w its roughness (-1: the surface's) */
    vec4 wgf_decal_info[8];  /* x its picture's layer, y its normal map's (-1: none), w how many there are */
};
layout(binding=13) uniform texture2DArray wgf_decal_tex;
layout(binding=11) uniform sampler wgf_decal_smp;
@image_sample_type wgf_shadow_tex depth
@sampler_type wgf_shadow_smp comparison
layout(location=0) in vec3 wgf_world_pos;
layout(location=1) in vec3 wgf_normal;
layout(location=2) in vec4 wgf_tangent;
layout(location=3) in vec2 wgf_uv0;
layout(location=4) in vec2 wgf_uv1;
layout(location=5) in vec4 wgf_color;
layout(location=6) in vec4 wgf_tint;
layout(location=7) in float wgf_instance_value;
out vec4 wgf_frag_color;

float wgf_time() { return wgf_camera_time.w; }
vec3 wgf_camera_position() { return wgf_camera_time.xyz; }
vec3 wgf_ambient() { return wgf_ambient_count.rgb; }
int wgf_light_count() { return int(wgf_ambient_count.w + 0.5); }

/* The same falloff as built-in materials (libwgf/gfx/src/shaders/wgf_gfx_model.glsl). */
vec3 wgf_light(int i, vec3 pos, out vec3 to_light) {
    int type = int(wgf_light_dir_type[i].w + 0.5);
    if (type == 0) {
        to_light = -normalize(wgf_light_dir_type[i].xyz);
        return wgf_light_radiance[i].rgb;
    }
    vec3 d = pos - wgf_light_pos_range[i].xyz;
    float dist = length(d);
    vec3 dir = dist > 1e-6 ? d / dist : vec3(0.0, -1.0, 0.0);
    to_light = -dir;
    float falloff = 1.0 / max(dist * dist, 0.01);
    float range = wgf_light_pos_range[i].w;
    if (range > 0.0) {
        float r = dist / range;
        float w = clamp(1.0 - r * r * r * r, 0.0, 1.0);
        falloff *= w * w;
    }
    if (type == 2) {
        float cos_angle = dot(dir, normalize(wgf_light_dir_type[i].xyz));
        float cos_inner = wgf_light_spot[i].x;
        float cos_outer = wgf_light_spot[i].y;
        falloff *= cos_inner - cos_outer <= 1e-6 ? (cos_angle >= cos_outer ? 1.0 : 0.0)
                                                 : smoothstep(cos_outer, cos_inner, cos_angle);
    }
    return wgf_light_radiance[i].rgb * falloff;
}

float wgf_light_specular(int i) { return wgf_light_spot[i].w; }

float wgf_environment_intensity() { return wgf_env.x; }

/* A world direction in the environment's frame (turned by -rotation about +y). */
vec3 wgf_environment_dir(vec3 dir) {
    return vec3(wgf_env.z * dir.x - wgf_env.w * dir.z, dir.y, wgf_env.w * dir.x + wgf_env.z * dir.z);
}

vec3 wgf_environment_diffuse(vec3 n) {
    vec3 d = wgf_environment_dir(n);
    vec3 irradiance = wgf_sh[0].xyz * 0.282095
                    + wgf_sh[1].xyz * (0.488603 * d.y)
                    + wgf_sh[2].xyz * (0.488603 * d.z)
                    + wgf_sh[3].xyz * (0.488603 * d.x)
                    + wgf_sh[4].xyz * (1.092548 * d.x * d.y)
                    + wgf_sh[5].xyz * (1.092548 * d.y * d.z)
                    + wgf_sh[6].xyz * (0.315392 * (3.0 * d.z * d.z - 1.0))
                    + wgf_sh[7].xyz * (1.092548 * d.x * d.z)
                    + wgf_sh[8].xyz * (0.546274 * (d.x * d.x - d.y * d.y));
    return max(irradiance, vec3(0.0)) * wgf_env.x;
}

vec3 wgf_environment_specular(vec3 n, vec3 v, float roughness) {
    vec3 r = wgf_environment_dir(reflect(-v, n));
    return textureLod(samplerCube(wgf_env_tex, wgf_env_smp), r, clamp(roughness, 0.0, 1.0) * wgf_env.y).rgb * wgf_env.x;
}

vec2 wgf_environment_brdf(float n_dot_v, float roughness) {
    return texture(sampler2D(wgf_brdf_tex, wgf_env_smp), vec2(clamp(n_dot_v, 0.0, 1.0), clamp(roughness, 0.0, 1.0))).rg;
}

/* The shadow filters' samples, in texels: hard's (1), soft's (4), softer's (9). */
const vec2 WGF_SHADOW_TAPS[14] = vec2[14](vec2(0.0, 0.0),
    vec2(-0.5, -0.5), vec2(0.5, -0.5), vec2(-0.5, 0.5), vec2(0.5, 0.5),
    vec2(-1.0, -1.0), vec2(0.0, -1.0), vec2(1.0, -1.0), vec2(-1.0, 0.0), vec2(0.0, 0.0),
    vec2(1.0, 0.0), vec2(-1.0, 1.0), vec2(0.0, 1.0), vec2(1.0, 1.0));

/* How much of the point light in shadow slot `slot` reaches `pos` on a surface facing `n`: the built-in
 * shading's local_factor, whole for one (its comments say how). */
float wgf_shadow_point(int slot, vec3 pos, vec3 n, float slant) {
    vec4 params = wgf_shadow_params[slot];
    vec4 extra = wgf_shadow_extra[slot];
    float texel = wgf_shadow_map.y;
    int which = int(params.x + 0.5); /* its layer times 4, and its filter */
    float side = wgf_shadow_tint[slot].w; /* a view's share of the map */
    vec3 from = pos + wgf_shadow_mat[slot][3].xyz; /* from the light */
    vec3 along = abs(from);
    from += n * (params.y * (1.0 + 2.0 * slant) * max(along.x, max(along.y, along.z)) / extra.z);
    along = abs(from);
    bool x = along.x >= max(along.y, along.z);
    bool y = !x && along.y >= along.z;
    vec3 view = x ? from.zyx : y ? from.xzy : from; /* across it, up it, and along its axis */
    vec2 corner = x ? vec2(0.0, 0.0) : y ? vec2(2.0, 0.0) : vec2(1.0, 1.0);
    if (view.z < 0.0) {
        corner = x ? vec2(1.0, 0.0) : y ? vec2(0.0, 1.0) : vec2(2.0, 1.0);
    }
    float z = max(abs(view.z), extra.y);
    /* a view is a little wider than its right angle: two texels each side */
    vec2 uv = (corner + view.xy * ((0.5 - 2.0 * texel / side) / z) + 0.5) * side;
    uv.y = wgf_shadow_map.x > 0.5 ? 1.0 - uv.y : uv.y;
    float slack = max(z - (params.z + params.w * slant) * params.y * (z / extra.z), extra.y);
    float depth = clamp((extra.z - extra.y * extra.z / slack) / (extra.z - extra.y), 0.0, 1.0);
    vec4 tap = vec4(uv, float(which / 4), depth);
    float spread = 0.5 * texel * float(which % 4);
    vec4 across = vec4(spread, 0.0, 0.0, 0.0), down = across.yxzw;
    float lit = 0.25 * (texture(sampler2DArrayShadow(wgf_shadow_tex, wgf_shadow_smp), tap - across - down) +
                        texture(sampler2DArrayShadow(wgf_shadow_tex, wgf_shadow_smp), tap + across - down) +
                        texture(sampler2DArrayShadow(wgf_shadow_tex, wgf_shadow_smp), tap - across + down) +
                        texture(sampler2DArrayShadow(wgf_shadow_tex, wgf_shadow_smp), tap + across + down));
    return mix(1.0, lit, extra.x); /* past the light's reach it doesn't light anything */
}

/* How much of light `i` reaches `pos`: 1 in the open, 0 in shadow, in between across the
 * edge; the built-in shading's shadow_factor, whole (its comments say why each step is as
 * it is). Every light without a map returns 1. */
float wgf_shadow(int i, vec3 pos, vec3 n) {
    int slot = int(wgf_light_spot[i].z);
    if (slot < 0) {
        return 1.0; /* no map: this light casts none, or this model receives none */
    }
    vec3 normal = normalize(n);
    vec3 to_light = wgf_light_dir_type[i].w > 0.5 ? wgf_light_pos_range[i].xyz - pos : -wgf_light_dir_type[i].xyz;
    float slant = 1.0 - clamp(dot(normal, normalize(to_light)), 0.0, 1.0);
    if (wgf_shadow_extra[slot].w > 1.5) {
        return wgf_shadow_point(slot, pos, normal, slant);
    }
    vec4 clip = wgf_shadow_mat[slot] * vec4(pos + normal * (wgf_shadow_params[slot].y * (1.0 + 2.0 * slant)), 1.0);
    vec3 ndc = clip.xyz / max(abs(clip.w), 1e-6) * sign(clip.w);
    vec2 uv = ndc.xy * 0.5 + 0.5;
    if (wgf_shadow_map.x > 0.5) {
        uv.y = 1.0 - uv.y;
    }
    float texels = wgf_shadow_params[slot].z + wgf_shadow_params[slot].w * slant;
    vec4 extra = wgf_shadow_extra[slot];
    float ortho_depth = ndc.z * 0.5 + 0.5 - texels * wgf_shadow_tint[slot].w;
    float near_z = max(extra.y, 1e-4);
    float far_z = max(extra.z, near_z + 1e-3);
    float z = 2.0 * near_z * far_z / max(far_z + near_z - ndc.z * (far_z - near_z), 1e-6);
    float z_slack = max(z - texels * wgf_shadow_params[slot].y * (z / far_z), near_z);
    float spot_depth = (far_z + near_z - 2.0 * near_z * far_z / z_slack) / (far_z - near_z) * 0.5 + 0.5;
    float depth = mix(ortho_depth, spot_depth, step(0.5, extra.w));
    vec2 to_edge = 1.0 - abs(ndc.xy);
    float inside = step(0.0, min(to_edge.x, to_edge.y)) * step(depth, 1.0) * step(0.0, clip.w);
    float edge = clamp(min(to_edge.x, to_edge.y) / 0.1, 0.0, 1.0) * inside;
    float texel = wgf_shadow_map.y;
    int which = int(wgf_shadow_params[slot].x + 0.5); /* its layer times 4, and its filter */
    vec2 at = clamp(uv, vec2(texel), vec2(1.0 - texel));
    /* the light's filter: the built-in shading's (its comments say why it is one loop) */
    int kernel = which % 4;
    int first = kernel == 0 ? 0 : kernel == 1 ? 1 : 5;
    int count = kernel == 0 ? 1 : kernel == 1 ? 4 : 9;
    vec4 tap = vec4(at, float(which / 4), clamp(depth, 0.0, 1.0));
    float lit = 0.0;
    for (int k = 0; k < count; k++) {
        vec4 at_tap = tap + vec4(WGF_SHADOW_TAPS[first + k] * texel, 0.0, 0.0);
        lit += texture(sampler2DArrayShadow(wgf_shadow_tex, wgf_shadow_smp), at_tap);
    }
    lit /= float(count);
    return mix(1.0, lit, edge * wgf_shadow_extra[slot].x);
}

vec3 wgf_normal_mapped(vec3 texel) {
    vec3 n = normalize(wgf_normal);
    vec3 t = wgf_tangent.xyz - n * dot(n, wgf_tangent.xyz);
    if (dot(t, t) > 1e-8) {
        t = normalize(t);
        vec3 b = cross(n, t) * wgf_tangent.w;
        n = normalize(mat3(t, b, n) * (texel * 2.0 - 1.0));
    }
    return n * (gl_FrontFacing ? 1.0 : -1.0);
}

/* The built-in shading's lay_decals (libwgf/gfx/src/shaders/wgf_gfx_model_blocks.glsl, whose comments say why). */
void wgf_decals(inout vec3 albedo, inout float metallic, inout float roughness, inout vec3 normal,
                inout vec3 emissive) {
    vec3 across = dFdx(wgf_world_pos), down = dFdy(wgf_world_pos);
    vec3 flat_normal = normalize(wgf_normal) * (gl_FrontFacing ? 1.0 : -1.0);
    vec4 here = vec4(wgf_world_pos, 1.0);
    vec3 glow = vec3(0.0);
    int count = int(wgf_decal_info[0].w);
    for (int i = 0; i < 8; i++) {
        if (i >= count) {
            break;
        }
        vec4 row_x = wgf_decal_rows[i * 3], row_y = wgf_decal_rows[i * 3 + 1], row_z = wgf_decal_rows[i * 3 + 2];
        vec3 inside = vec3(dot(row_x, here), dot(row_y, here), dot(row_z, here));
        vec3 off = abs(inside);
        if (max(off.x, max(off.y, off.z)) >= 0.5) {
            continue;
        }
        vec2 uv = inside.xz + 0.5;
        vec2 uv_across = vec2(dot(row_x.xyz, across), dot(row_z.xyz, across));
        vec2 uv_down = vec2(dot(row_x.xyz, down), dot(row_z.xyz, down));
        vec4 picture = textureGrad(sampler2DArray(wgf_decal_tex, wgf_decal_smp), vec3(uv, wgf_decal_info[i].x),
                                   uv_across, uv_down);
        float cover = picture.a * wgf_decal_tint[i].a * (1.0 - smoothstep(0.4, 0.5, off.y)) *
                      smoothstep(0.1, 0.45, dot(flat_normal, normalize(row_y.xyz)));
        vec3 color = wgf_srgb_to_linear(picture.rgb / max(picture.a, 1e-4)) * wgf_decal_tint[i].rgb;
        albedo = mix(albedo, color, cover);
        metallic *= 1.0 - cover;
        if (wgf_decal_glow[i].w >= 0.0) {
            roughness = mix(roughness, max(wgf_decal_glow[i].w, 0.03), cover);
        }
        if (wgf_decal_info[i].y >= 0.0) {
            vec3 bump = textureGrad(sampler2DArray(wgf_decal_tex, wgf_decal_smp), vec3(uv, wgf_decal_info[i].y),
                                    uv_across, uv_down).xyz * 2.0 - 1.0;
            normal = normalize(normal + (normalize(row_x.xyz) * bump.x - normalize(row_z.xyz) * bump.y) * cover);
        }
        glow = glow * (1.0 - cover) + color * wgf_decal_glow[i].rgb * cover;
    }
    emissive += glow;
}

/* The built-in shading (libwgf/gfx/src/shaders/wgf_gfx_model_blocks.glsl), whole, for one surface. */
vec3 wgf_lit(vec3 albedo, float metallic, float roughness, vec3 normal) {
    const float PI = 3.14159265359;
    float metal = clamp(metallic, 0.0, 1.0);
    float rough = clamp(roughness, 0.03, 1.0);
    float a2 = rough * rough * rough * rough;
    vec3 f0 = mix(vec3(0.04), albedo, metal);
    vec3 diffuse = albedo * (1.0 - metal);
    vec3 v = normalize(wgf_camera_position() - wgf_world_pos);
    float n_v = clamp(abs(dot(normal, v)), 1e-4, 1.0);
    vec3 color = wgf_ambient() * (diffuse + f0);
    int count = wgf_light_count();
    for (int i = 0; i < 8; i++) {
        if (i >= count) {
            break;
        }
        vec3 l;
        vec3 arriving = wgf_light(i, wgf_world_pos, l);
        float n_l = dot(normal, l);
        if (n_l <= 0.0 || max(arriving.r, max(arriving.g, arriving.b)) <= 0.0) {
            continue;
        }
        float reaches = wgf_shadow(i, wgf_world_pos, normal);
        int slot = int(wgf_light_spot[i].z);
        if (slot >= 0) { /* the tint stands in for light a shadow retains */
            color += wgf_shadow_tint[slot].rgb * (1.0 - reaches) * diffuse;
        }
        arriving *= n_l * reaches;
        float shows = wgf_light_specular(i);
        if (shows <= 0.0) { /* a light without a highlight: the diffuse term alone */
            color += arriving * diffuse / PI;
            continue;
        }
        vec3 h = normalize(l + v);
        float n_h = clamp(dot(normal, h), 0.0, 1.0);
        float v_h = clamp(dot(v, h), 0.0, 1.0);
        vec3 fresnel = f0 + (1.0 - f0) * pow(1.0 - v_h, 5.0);
        float d = n_h * n_h * (a2 - 1.0) + 1.0;
        float visible = 0.5 / max(n_l * sqrt(n_v * n_v * (1.0 - a2) + a2) + n_v * sqrt(n_l * n_l * (1.0 - a2) + a2), 1e-6);
        color += arriving * ((1.0 - fresnel) * diffuse / PI + shows * fresnel * (a2 / (PI * d * d)) * visible);
    }
    if (wgf_environment_intensity() > 0.0) {
        vec2 ab = wgf_environment_brdf(n_v, rough);
        color += wgf_environment_diffuse(normal) * diffuse +
                 wgf_environment_specular(normal, v, rough) * (f0 * ab.x + ab.y);
    }
    return color;
}

vec3 wgf_tonemap_neutral(vec3 color) {
    const float start_compression = 0.8 - 0.04;
    const float desaturation = 0.15;
    float x = min(color.r, min(color.g, color.b));
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
    color -= offset;
    float peak = max(color.r, max(color.g, color.b));
    if (peak < start_compression) {
        return color;
    }
    const float d = 1.0 - start_compression;
    float new_peak = 1.0 - d * d / (peak + d - start_compression);
    color *= new_peak / peak;
    float g = 1.0 - 1.0 / (desaturation * (peak - new_peak) + 1.0);
    return mix(color, vec3(new_peak), g);
}

vec3 wgf_tonemap_aces(vec3 color) {
    color *= 0.6;
    return clamp((color * (2.51 * color + 0.03)) / (color * (2.43 * color + 0.59) + 0.14), 0.0, 1.0);
}

void wgf_output_untinted(vec3 color, float alpha) {
    if (alpha < wgf_output_params.x) {
        discard;
    }
    color *= wgf_output_params.z;
    alpha = mix(alpha, 1.0 + max(color.r, max(color.g, color.b)), wgf_output_params.w);
    int mode = int(wgf_output_params.y + 0.5);
    if (mode == 1) {
        color = wgf_tonemap_neutral(color);
    } else if (mode == 2) {
        color = wgf_tonemap_aces(color);
    }
    wgf_frag_color = vec4(wgf_linear_to_srgb(color), alpha);
}
void wgf_output(vec3 color, float alpha) {
    wgf_output_untinted(color * wgf_tint.rgb, alpha * wgf_tint.a);
}
@end
