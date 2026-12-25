/* A layer's models (libwgf/gfx/src/layer/wgf_gfx_layer.c): glTF metallic-roughness materials,
 * lit by up to 8 lights, tone mapped. libwgt's wgt_gfx_model.glsl and wgt_gfx_pbr.glsl
 * (wgrender's). The vertex shaders: a static part's (vs), a GPU-skinned one's (vs_skinned, its
 * joints from the frame's joint texture, wgf_gfx_instance.glsl), and a skinned one's rigid
 * vertices without its blend (vs_skinned_rigid). The fragment shaders: an unlit material's
 * (fs_unlit), and a lit one's (fs_lit) with only the parts a draw uses, each of shadows,
 * environment, and maps (normal, metallic-roughness, occlusion, emissive textures, a tint mask), named in that
 * order; each with the alpha test (_test) or without; and without it, one with a sun's shadows alone
 * (sun), and one with point and spot lights'
 * alone (local). A lit shader with everything in it costs a phone's GPU as much when the parts are skipped
 * at run time.
 * Each part's placement, its normals' matrix, and its tint are its record in the frame's
 * instance texture (wgf_gfx_instance.glsl), so a run of parts alike in everything else
 * is one draw; with shadows (step 8) and an environment's light (step 9). Written once in sokol-shdc's annotated
 * GLSL; tools/gen_shaders.py generates wgf_gfx_model.glsl.h, committed, for GL 4.1 and
 * WebGL2 (GLSL 300 es).
 *
 * Color space: the framebuffer stores sRGB values. Color textures are decoded from sRGB,
 * factors and light radiance are linear, lighting happens in linear space, and the
 * result is tone mapped and encoded back to sRGB. Vertex colors (linear rgba; white for
 * generated meshes) multiply the base color.
 *
 * vs_params: view_proj, and instance_base (x: the draw's first record); a skinned part's
 *   record's extra.x is its skin's first joint matrix
 * fs_params, the material's (the model's tint is its record's, times the vertex color):
 *   u_base_color      linear rgba
 *   u_emissive        rgb linear emissive, w normal scale
 *   u_pbr             x metallic, y roughness, z occlusion strength, w the tint mask's channel
 *                     and 1 (0: no mask)
 *   u_material        x alpha cutoff (0: no alpha test), y number of lights (0..8),
 *                     z 1 = it receives shadows, w how many of the lights, its first, have a highlight
 *   u_uv_row0[i], u_uv_row1[i]  texture slot i (base color, metallic-roughness, normal,
 *                     occlusion, emissive, tint mask): xyz the rows of its 2x3 texture transform,
 *                     u_uv_row0[i].w its texture coordinate set (0 or 1), and u_uv_row1[0].w 1 for a part
 *                     that isn't see-through, whose alpha is then opaque_alpha's, not its texture's
 * fs_scene, the layer's: u_camera_pos (xyz), u_ambient (rgb, linear, times intensity),
 *   u_tonemap (x mode: 0 none, 1 Khronos PBR Neutral, 2 ACES; y exposure scale, 2^EV),
 *   its environment's light: u_env (x intensity, 0 none; y the prefiltered cube's last mip;
 *   z/w the cosine and sine of its rotation about +y) and u_sh[9] (its irradiance over pi,
 *   9 spherical-harmonic coefficients, xyz each), with env_tex (its GGX-prefiltered cube, a
 *   mip a roughness step) and brdf_tex (the split-sum table: A, B by n.v and roughness)
 * fs_shadows, a shadowed model's alone: a slot for each of its lights that shadows it (up to 8), its map a layer
 *   of one depth array:
 *   u_shadow_mat[s]     world -> that light's clip space (GL's -1..1 depth);
 *                       a point light's: world -> from the light
 *   u_shadow_params[s]  x its layer of the map times 4, plus its light's wgf_light_shadow_filter_t (0 hard,
 *                       1 soft, 2 softer), y a texel in world units, z/w bias constant, slope (texels)
 *   u_shadow_tint[s]    rgb what a shadow leaves behind (linear), w bias texels -> depth units;
 *                       a point light's: a view's share of the map
 *   u_shadow_extra[s]   x strength; a perspective (spot) map: y/z its near and far, w 1; a point light's
 *                       six views: w 2
 *   u_shadow_map        x 1 = the map's first row is its top, y 1 / its size
 * fs_lights, the model's lights:
 *   u_light_pos_range[i]  xyz position, w range (0 = unlimited)
 *   u_light_dir_type[i]   xyz direction the light travels, w type (0 directional, 1 point, 2 spot)
 *   u_light_radiance[i]   rgb color * intensity (linear)
 *   u_light_spot[i]       x cos(inner), y cos(outer), z its shadow slot (-1: none), w how much of its
 *                         highlight shows
 * The BRDF follows the glTF 2.0 specification, appendix B (Lambert diffuse, GGX / Smith
 * height-correlated specular, Schlick Fresnel).
 */

@include wgf_gfx_display.glsl
@include wgf_gfx_instance.glsl

@vs vs
@include_block instance_data
layout(binding=0) uniform vs_params {
    mat4 view_proj;
    vec4 instance_base; /* x: the draw's first record */
};
in vec3 position;
in vec3 normal;
in vec2 texcoord0;
in vec2 texcoord1;
in vec4 tangent;
in vec4 color0;
out vec3 v_normal;
out vec4 v_tangent;
out vec2 v_uv0;
out vec2 v_uv1;
out vec4 v_color;
out vec3 v_world_pos;
out float v_value;
out vec3 v_mask_tint;
void main() {
    int record = int(instance_base.x) + gl_InstanceIndex;
    mat4 model = instance_model(record);
    vec4 n0 = instance_texel(record, 3), n1 = instance_texel(record, 4), n2 = instance_texel(record, 5);
    vec4 extra = instance_extra(record);
    vec4 world = model * vec4(position, 1.0);
    gl_Position = view_proj * world;
    v_normal = mat3(vec3(n0.x, n1.x, n2.x), vec3(n0.y, n1.y, n2.y), vec3(n0.z, n1.z, n2.z)) * normal;
    v_tangent = vec4(mat3(model) * tangent.xyz, tangent.w * instance_handedness(extra));
    /* the record's part of the textures: the whole (1, 1, 0, 0) but for a sprite's region */
    v_uv0 = texcoord0 * vec2(n0.w, n1.w) + extra.zw;
    v_uv1 = texcoord1 * vec2(n0.w, n1.w) + extra.zw;
    v_color = color0 * instance_tint(record); /* the placement's tint, already linear */
    v_world_pos = world.xyz;
    v_value = n2.w; /* the placement's instance value */
    v_mask_tint = instance_mask_tint(extra);
}
@end

/* A skinned part (glTF's skins): its vertex posed by its joints, then placed by its record,
 * which is its file's root's placement. Joints are rigid (and uniformly scaled), so mat3 of
 * the skin keeps normals perpendicular. */
@vs vs_skinned
@include_block instance_data
@include_block joint_data
layout(binding=0) uniform vs_params {
    mat4 view_proj;
    vec4 instance_base; /* x: the draw's first record */
};
in vec3 position;
in vec3 normal;
in vec2 texcoord0;
in vec2 texcoord1;
in vec4 tangent;
in vec4 color0;
in vec4 joints;
in vec4 weights;
out vec3 v_normal;
out vec4 v_tangent;
out vec2 v_uv0;
out vec2 v_uv1;
out vec4 v_color;
out vec3 v_world_pos;
out float v_value;
out vec3 v_mask_tint;
void main() {
    int record = int(instance_base.x) + gl_InstanceIndex;
    mat4 model = instance_model(record);
    mat4 skin = skin_matrix(int(instance_extra(record).x), joints, weights);
    vec4 world = model * (skin * vec4(position, 1.0));
    gl_Position = view_proj * world;
    v_normal = instance_normal(record) * (skin_normal(skin) * normal);
    v_tangent = vec4(mat3(model) * (mat3(skin) * tangent.xyz), tangent.w * instance_handedness(instance_extra(record)));
    v_uv0 = texcoord0;
    v_uv1 = texcoord1;
    v_color = color0 * instance_tint(record);
    v_world_pos = world.xyz;
    v_value = instance_value(record);
    v_mask_tint = instance_mask_tint(instance_extra(record));
}
@end

/* A skinned part's rigid vertices, each following one joint (its first, every other weight 0):
 * the triangles of only such vertices, drawn first (wgf_gfx_mesh.c sorts a skinned primitive's
 * triangles so as it uploads them), skip the blend. A GPU runs a group of vertices through
 * the same steps, so one vertex of four joints made every vertex beside it fetch and blend four
 * (the robots on a phone, 50 of them: 21.7 to 19.8 ms a frame; 400: about 107 to 96.8). The
 * same result as vs_skinned's for such a vertex. */
@vs vs_skinned_rigid
@include_block instance_data
@include_block joint_data
layout(binding=0) uniform vs_params {
    mat4 view_proj;
    vec4 instance_base; /* x: the draw's first record */
};
in vec3 position;
in vec3 normal;
in vec2 texcoord0;
in vec2 texcoord1;
in vec4 tangent;
in vec4 color0;
in vec4 joints;
in vec4 weights;
out vec3 v_normal;
out vec4 v_tangent;
out vec2 v_uv0;
out vec2 v_uv1;
out vec4 v_color;
out vec3 v_world_pos;
out float v_value;
out vec3 v_mask_tint;
void main() {
    int record = int(instance_base.x) + gl_InstanceIndex;
    mat4 model = instance_model(record);
    mat4 skin = weights.x * joint_at(int(instance_extra(record).x) + joint_number(joints.x)); /* its one joint */
    vec4 world = model * (skin * vec4(position, 1.0));
    gl_Position = view_proj * world;
    v_normal = instance_normal(record) * (skin_normal(skin) * normal);
    v_tangent = vec4(mat3(model) * (mat3(skin) * tangent.xyz), tangent.w * instance_handedness(instance_extra(record)));
    v_uv0 = texcoord0;
    v_uv1 = texcoord1;
    v_color = color0 * instance_tint(record);
    v_world_pos = world.xyz;
    v_value = instance_value(record);
    v_mask_tint = instance_mask_tint(instance_extra(record));
}
@end

/* The fragment shader, in two programs: with the alpha test (a material's alpha cutoff above 0,
 * glTF's MASK), and without, for every other material. A shader that can discard a pixel keeps
 * mobile GPUs from rejecting hidden pixels before shading them (early depth): the robots took 19%
 * less time a frame on a phone without it. */
/* A light's reach of the pixel: which way it is (l), how much of it arrives (falloff), and how far the surface
 * faces it (n_dot_l); a light that doesn't reach it is passed by. The lit loops' first part, both. */
@block light_reach
        vec3 light_dir;
        float falloff = 1.0;
        int type = int(u_light_dir_type[i].w + 0.5);
        if (type == 0) {
            light_dir = normalize(u_light_dir_type[i].xyz);
        } else {
            vec3 to_frag = v_world_pos - u_light_pos_range[i].xyz;
            float d = length(to_frag);
            light_dir = d > 1e-6 ? to_frag / d : vec3(0.0, -1.0, 0.0);
            falloff = attenuation(d, u_light_pos_range[i].w);
            if (type == 2) {
                falloff *= spot_factor(dot(light_dir, normalize(u_light_dir_type[i].xyz)),
                                       u_light_spot[i].x, u_light_spot[i].y);
            }
        }
        vec3 l = -light_dir;
        float n_dot_l = dot(n, l);
        if (n_dot_l <= 0.0 || falloff <= 0.0) {
            continue;
        }
@end

/* A light with a map shadowed by it; the rest light the layer as before. The lit loops' second part. */
@block light_shadow
        /* a light with a map is shadowed by it; the rest light the layer as before */
#ifdef WGF_SUN
        if (u_light_spot[i].z >= 0.0) {
            float lit_here = sun_factor(v_world_pos, n, n_dot_l);
            color += u_shadow_tint[0].rgb * (1.0 - lit_here) * c_diff; /* as below */
            falloff *= lit_here;
        }
#elif defined(WGF_SHADOWS)
        int slot = int(u_light_spot[i].z);
        if (slot >= 0) {
#ifdef WGF_LOCAL
            float lit_here = local_factor(slot, v_world_pos, n, n_dot_l);
#else
            float lit_here = u_shadow_extra[slot].w > 1.5 ? local_factor(slot, v_world_pos, n, n_dot_l)
                                                          : shadow_factor(slot, v_world_pos, n, n_dot_l);
#endif
            /* the tint stands in for light a shadow "keeps", deepest where it's darkest */
            color += u_shadow_tint[slot].rgb * (1.0 - lit_here) * c_diff;
            falloff *= lit_here;
        }
#endif
@end

/* The loop over a part's first `count` lights, each with its highlight: main's own, or lights_full's. */
@block lights_full_loop
    for (int i = 0; i < 8; i++) {
        if (i >= count) {
            break;
        }
@include_block light_reach
        vec3 h = normalize(l + v);
        float n_dot_h = clamp(dot(n, h), 0.0, 1.0);
        float v_dot_h = clamp(dot(v, h), 0.0, 1.0);

        vec3 fresnel = f0 + (1.0 - f0) * pow(1.0 - v_dot_h, 5.0);
        float dd = n_dot_h * n_dot_h * (alpha_sq - 1.0) + 1.0;
        float distribution = alpha_sq / (PI * dd * dd);
        float gv = n_dot_l * sqrt(n_dot_v * n_dot_v * (1.0 - alpha_sq) + alpha_sq);
        float gl = n_dot_v * sqrt(n_dot_l * n_dot_l * (1.0 - alpha_sq) + alpha_sq);
        float visibility = 0.5 / max(gv + gl, 1e-6);

        vec3 diffuse = (1.0 - fresnel) * c_diff / PI;
        vec3 specular = fresnel * distribution * visibility;
#ifdef WGF_LIGHTS_MIXED
        specular *= u_light_spot[i].w; /* how much of it shows: where every light's is all of it, not read */
#endif
@include_block light_shadow
        color += u_light_radiance[i].rgb * falloff * n_dot_l * (diffuse + specular);
    }
@end

@block model_fs
const float PI = 3.14159265359;
layout(binding=1) uniform fs_params {
    vec4 u_base_color;
    vec4 u_emissive;
    vec4 u_pbr;
    vec4 u_material;
    vec4 u_uv_row0[6];
    vec4 u_uv_row1[6];
};
layout(binding=2) uniform fs_scene {
    vec4 u_camera_pos;
    vec4 u_ambient;
    vec4 u_tonemap;
    vec4 u_env;
    vec4 u_sh[9];
};
#ifdef WGF_SHADOWS
layout(binding=4) uniform fs_shadows {
    mat4 u_shadow_mat[8];
    vec4 u_shadow_params[8];
    vec4 u_shadow_tint[8];
    vec4 u_shadow_extra[8];
    vec4 u_shadow_map;
};
#endif
layout(binding=3) uniform fs_lights {
    vec4 u_light_pos_range[8];
    vec4 u_light_dir_type[8];
    vec4 u_light_radiance[8];
    vec4 u_light_spot[8];
};
layout(binding=0) uniform texture2D base_color_tex;
layout(binding=0) uniform sampler base_color_smp;
#ifdef WGF_MAPS
layout(binding=1) uniform texture2D metallic_roughness_tex;
layout(binding=2) uniform texture2D normal_tex;
layout(binding=3) uniform texture2D occlusion_tex;
layout(binding=4) uniform texture2D emissive_tex;
layout(binding=1) uniform sampler metallic_roughness_smp;
layout(binding=2) uniform sampler normal_smp;
layout(binding=3) uniform sampler occlusion_smp;
layout(binding=4) uniform sampler emissive_smp;
layout(binding=10) uniform texture2D tint_mask_tex;
layout(binding=10) uniform sampler tint_mask_smp;
#endif
#ifdef WGF_ENVIRONMENT
layout(binding=5) uniform textureCube env_tex;
layout(binding=6) uniform texture2D brdf_tex;
layout(binding=5) uniform sampler env_smp;
layout(binding=6) uniform sampler brdf_smp;
#endif
#ifdef WGF_SHADOWS
layout(binding=8) uniform texture2DArray shadow_tex;
layout(binding=8) uniform sampler shadow_smp;
#endif
@image_sample_type shadow_tex depth
@sampler_type shadow_smp comparison
in vec3 v_normal;
in vec4 v_tangent;
in vec2 v_uv0;
in vec2 v_uv1;
in vec4 v_color;
in vec3 v_world_pos;
in float v_value;
in vec3 v_mask_tint;
out vec4 frag_color;

@include_block display

#ifdef WGF_ENVIRONMENT
/* An environment's irradiance over pi at a direction (in its frame). */
vec3 eval_sh(vec3 n) {
    return u_sh[0].xyz * 0.282095
         + u_sh[1].xyz * (0.488603 * n.y)
         + u_sh[2].xyz * (0.488603 * n.z)
         + u_sh[3].xyz * (0.488603 * n.x)
         + u_sh[4].xyz * (1.092548 * n.x * n.y)
         + u_sh[5].xyz * (1.092548 * n.y * n.z)
         + u_sh[6].xyz * (0.315392 * (3.0 * n.z * n.z - 1.0))
         + u_sh[7].xyz * (1.092548 * n.x * n.z)
         + u_sh[8].xyz * (0.546274 * (n.x * n.x - n.y * n.y));
}
#endif

/* Texture coordinates for texture slot i: its coordinate set, then its transform. */
vec2 tex_uv(int i) {
    vec3 uv = vec3(u_uv_row0[i].w < 0.5 ? v_uv0 : v_uv1, 1.0);
    return vec2(dot(u_uv_row0[i].xyz, uv), dot(u_uv_row1[i].xyz, uv));
}

float attenuation(float d, float range) {
    float inv_sq = 1.0 / max(d * d, 0.01);
    if (range <= 0.0) {
        return inv_sq;
    }
    float r = d / range;
    float w = clamp(1.0 - r * r * r * r, 0.0, 1.0);
    return w * w * inv_sq;
}

float spot_factor(float cos_angle, float cos_inner, float cos_outer) {
    if (cos_inner - cos_outer <= 1e-6) {
        return cos_angle >= cos_outer ? 1.0 : 0.0;
    }
    return smoothstep(cos_outer, cos_inner, cos_angle);
}

#if defined(WGF_SHADOWS) && !defined(WGF_SUN)
/* As shadow_factor below, for a point light, or a spot at its hard or soft filter: a perspective map's math,
 * and 4 samples written out, as far apart as the light's filter spreads them. On an integrated GPU, in
 * shadow_factor's loop with a sun's math beside its own, 4 torches in a hall took 14.5 ms of a 39 ms
 * frame, and 3.5 so.
 * A point light's map has six views, three across and two up (wgf_gfx_priv_shadow_fit_point): the point is
 * in that of the axis it is farthest along, that distance its depth. A view doesn't have an edge to fade
 * at: past it is the next one. Texels grow with the distance, and so do the step along the normal and the
 * slack in depth. */
float local_factor(int slot, vec3 world_pos, vec3 n, float n_dot_l) {
    if (u_material.z < 0.5) {
        return 1.0; /* this surface doesn't receive */
    }
    float slant = 1.0 - clamp(n_dot_l, 0.0, 1.0);
    vec4 params = u_shadow_params[slot];
    vec4 extra = u_shadow_extra[slot];
    float texel = u_shadow_map.y;
    int which = int(params.x + 0.5); /* its layer times 4, and its filter */
    bool point = extra.w > 1.5;
    vec4 at = u_shadow_mat[slot] * vec4(world_pos, 1.0); /* a point light's: from the light */
    vec3 along = abs(at.xyz);
    float far_part = (point ? max(along.x, max(along.y, along.z)) : at.w) / extra.z;
    at += u_shadow_mat[slot] * vec4(n * (params.y * (1.0 + 2.0 * slant) * far_part), 0.0);
    vec3 view = at.xyw; /* across the view, up it, and along it */
    vec2 corner = vec2(0.0);
    float side = 1.0, reach = 0.5;
    if (point) {
        along = abs(at.xyz);
        bool x = along.x >= max(along.y, along.z);
        bool y = !x && along.y >= along.z;
        view = x ? at.zyx : y ? at.xzy : at.xyz;
        corner = x ? vec2(0.0, 0.0) : y ? vec2(2.0, 0.0) : vec2(1.0, 1.0);
        if (view.z < 0.0) {
            corner = x ? vec2(1.0, 0.0) : y ? vec2(0.0, 1.0) : vec2(2.0, 1.0);
        }
        side = u_shadow_tint[slot].w; /* a view's share of the map */
        reach = 0.5 - 2.0 * texel / side; /* a view is a little wider than its right angle: two texels each side */
    }
    float z = max(abs(view.z), extra.y);
    vec2 in_view = view.xy * (reach / z);
    vec2 uv = (corner + in_view + 0.5) * side;
    uv.y = u_shadow_map.x > 0.5 ? 1.0 - uv.y : uv.y;
    float slack = max(z - (params.z + params.w * slant) * params.y * (z / extra.z), extra.y);
    float depth = clamp((extra.z - extra.y * extra.z / slack) / (extra.z - extra.y), 0.0, 1.0);
    vec2 to_edge = 1.0 - 2.0 * abs(in_view);
    float edge = point ? 1.0 : clamp(min(to_edge.x, to_edge.y) / 0.1, 0.0, 1.0) * step(0.0, at.w) * step(z, extra.z);
    float spread = 0.5 * texel * float(which % 4);
    vec4 tap = vec4(uv, float(which / 4), depth), across = vec4(spread, 0.0, 0.0, 0.0), down = across.yxzw;
    float lit = 0.25 * (texture(sampler2DArrayShadow(shadow_tex, shadow_smp), tap - across - down) +
                        texture(sampler2DArrayShadow(shadow_tex, shadow_smp), tap + across - down) +
                        texture(sampler2DArrayShadow(shadow_tex, shadow_smp), tap - across + down) +
                        texture(sampler2DArrayShadow(shadow_tex, shadow_smp), tap + across + down));
    return mix(1.0, lit, edge * extra.x);
}
#endif

#ifdef WGF_SUN
/* As shadow_factor below, for the one casting light a layer usually has, a sun, at its hard or soft filter:
 * slot 0 of the arrays, an orthographic map's math, and its samples written out. On an integrated GPU,
 * shadow_factor's reads of whichever slot, a spot's math, and the loop took 9 ms of a 29 ms frame. */
float sun_factor(vec3 world_pos, vec3 n, float n_dot_l) {
    if (u_material.z < 0.5) {
        return 1.0; /* this surface doesn't receive */
    }
    vec4 params = u_shadow_params[0];
    int which = int(params.x + 0.5); /* its layer times 4, and its filter */
    float slant = 1.0 - clamp(n_dot_l, 0.0, 1.0);
    vec3 at = world_pos + n * (params.y * (1.0 + 2.0 * slant));
    vec3 ndc = (u_shadow_mat[0] * vec4(at, 1.0)).xyz;
    vec2 to_edge = 1.0 - abs(ndc.xy);
    vec3 uvz = ndc * 0.5 + 0.5;
    if (u_shadow_map.x > 0.5) {
        uvz.y = 1.0 - uvz.y; /* where the map's first row is its top, not its bottom */
    }
    float depth = uvz.z - (params.z + params.w * slant) * u_shadow_tint[0].w;
    float edge = clamp(min(to_edge.x, to_edge.y) / 0.1, 0.0, 1.0) * step(depth, 1.0);
    vec4 tap = vec4(uvz.xy, float(which / 4), clamp(depth, 0.0, 1.0));
    float lit;
    if (which % 4 == 0) {
        lit = texture(sampler2DArrayShadow(shadow_tex, shadow_smp), tap);
    } else {
        vec4 across = vec4(0.5 * u_shadow_map.y, 0.0, 0.0, 0.0), down = across.yxzw;
        lit = 0.25 * (texture(sampler2DArrayShadow(shadow_tex, shadow_smp), tap - across - down) +
                      texture(sampler2DArrayShadow(shadow_tex, shadow_smp), tap + across - down) +
                      texture(sampler2DArrayShadow(shadow_tex, shadow_smp), tap - across + down) +
                      texture(sampler2DArrayShadow(shadow_tex, shadow_smp), tap + across + down));
    }
    return mix(1.0, lit, edge * u_shadow_extra[0].x);
}
#elif defined(WGF_SHADOWS) && !defined(WGF_LOCAL)
/* The shadow filters' samples, in texels: hard's (1), soft's (4), softer's (9). */
const vec2 SHADOW_TAPS[14] = vec2[14](vec2(0.0, 0.0),
    vec2(-0.5, -0.5), vec2(0.5, -0.5), vec2(-0.5, 0.5), vec2(0.5, 0.5),
    vec2(-1.0, -1.0), vec2(0.0, -1.0), vec2(1.0, -1.0), vec2(-1.0, 0.0), vec2(0.0, 0.0),
    vec2(1.0, 0.0), vec2(-1.0, 1.0), vec2(0.0, 1.0), vec2(1.0, 1.0));

/* How much of the casting light in shadow slot `slot` reaches this point: 1 in the open, 0
 * in shadow, and in between across a shadow's edge (the light's filter, below). Lit when
 * this surface doesn't receive, or the point is outside what the light's map covers.
 * libwgt's (wgrender's), whole. */
float shadow_factor(int slot, vec3 world_pos, vec3 n, float n_dot_l) {
    if (u_material.z < 0.5) {
        return 1.0; /* this surface doesn't receive */
    }
    /* Look the map up a texel or so along the normal rather than pushing the depth far
     * back: that stops a surface striping itself without lifting its shadow off its
     * feet, which a big depth bias does. */
    float slant = 1.0 - clamp(n_dot_l, 0.0, 1.0);
    vec4 clip = u_shadow_mat[slot] * vec4(world_pos + n * (u_shadow_params[slot].y * (1.0 + 2.0 * slant)), 1.0);
    vec3 ndc = clip.xyz / max(abs(clip.w), 1e-6) * sign(clip.w);
    vec2 uv = ndc.xy * 0.5 + 0.5;
    if (u_shadow_map.x > 0.5) {
        uv.y = 1.0 - uv.y; /* where the map's first row is its top, not its bottom */
    }
    /* A little depth slack on top, in texels (what acne is made of). An orthographic
     * (directional) map's depth is linear, so the slack converts to depth units once. A
     * perspective (spot) map's isn't: converted once, the slack is far too much near the
     * far end and lifts a thin caster's shadow off its foot, so there it is taken in world
     * units at this fragment's own distance, where a texel covers texel_world * z / far,
     * and converted back. Both are worked out and one picked arithmetically: a branch
     * around these reads is what Adreno's compiler can't bound; and the clamps maintain an
     * orthographic slot's planes, which are 0, finite, since mix() with a weight of 0
     * still carries a NaN through. */
    float texels = u_shadow_params[slot].z + u_shadow_params[slot].w * slant;
    vec4 extra = u_shadow_extra[slot];
    float ortho_depth = ndc.z * 0.5 + 0.5 - texels * u_shadow_tint[slot].w;
    float near_z = max(extra.y, 1e-4);
    float far_z = max(extra.z, near_z + 1e-3);
    float z = 2.0 * near_z * far_z / max(far_z + near_z - ndc.z * (far_z - near_z), 1e-6);
    float z_slack = max(z - texels * u_shadow_params[slot].y * (z / far_z), near_z);
    float spot_depth = (far_z + near_z - 2.0 * near_z * far_z / z_slack) / (far_z - near_z) * 0.5 + 0.5;
    float depth = mix(ortho_depth, spot_depth, step(0.5, extra.w));

    /* Inside the map at all? Past its sides or its far end, everything is lit, and it
     * fades out over the last tenth so a shadow running off the edge dissolves instead of
     * being cut through. A weight rather than an early return: the comparison below must
     * run for every pixel of the draw, as filtering requires neighbouring pixels. */
    vec2 to_edge = 1.0 - abs(ndc.xy);
    float inside = step(0.0, min(to_edge.x, to_edge.y)) * step(depth, 1.0) * step(0.0, clip.w);
    float edge = clamp(min(to_edge.x, to_edge.y) / 0.1, 0.0, 1.0) * inside;

    float texel = u_shadow_map.y;
    int which = int(u_shadow_params[slot].x + 0.5); /* its layer times 4, and its filter */
    vec2 at = clamp(uv, vec2(texel), vec2(1.0 - texel));
    /* the light's filter: 1 sample, 4 (a 2 x 2 grid, half a texel out), or 9 (a 3 x 3 grid, a
       texel apart), each sample the GPU's blend of the map's four nearest texels; one loop over
       a run of SHADOW_TAPS, as three branches cost a phone's GPU a millisecond more */
    int kernel = which % 4;
    int first = kernel == 0 ? 0 : kernel == 1 ? 1 : 5;
    int count = kernel == 0 ? 1 : kernel == 1 ? 4 : 9;
    vec4 tap = vec4(at, float(which / 4), clamp(depth, 0.0, 1.0));
    float lit = 0.0;
    for (int i = 0; i < count; i++) {
        vec4 at_tap = tap + vec4(SHADOW_TAPS[first + i] * texel, 0.0, 0.0);
        lit += texture(sampler2DArrayShadow(shadow_tex, shadow_smp), at_tap);
    }
    lit /= float(count);
    /* strength specifies how much of the light a shadow takes away */
    return mix(1.0, lit, edge * u_shadow_extra[slot].x);
}
#endif

#if defined(WGF_LIGHTS_PLAIN) || defined(WGF_LIGHTS_MIXED)
/* The light of the part's first `count` lights, each with its highlight (wgf_light_set_specular). */
vec3 lights_full(int count, vec3 n, vec3 v, float n_dot_v, float alpha_sq, vec3 f0, vec3 c_diff) {
    vec3 color = vec3(0.0);
@include_block lights_full_loop
    return color;
}

/* The light of the part's lights from `first` up to `count`, without a highlight: a diffuse term alone. */
vec3 lights_plain(int first, int count, vec3 n, vec3 c_diff) {
    vec3 color = vec3(0.0);
    for (int i = first; i < 8; i++) {
        if (i >= count) {
            break;
        }
@include_block light_reach
@include_block light_shadow
        color += u_light_radiance[i].rgb * (falloff * n_dot_l / PI) * c_diff;
    }
    return color;
}

/* The part's lights where some of them, or all, don't have a highlight (wgf_light_set_specular): those with
 * one first (u_material.w of them), in the loop main has for a part whose lights all have one, then the
 * rest. As written here for some, or for one that shows a part of its own; for none, WGF_LIGHTS_PLAIN. Which is the draw's to say, not a pixel's: on
 * an integrated GPU a second loop in every shader, told at run time where to start, cost a hall's every
 * pixel 0.85 ms a frame, these functions in place of main's own loop 0.6, and a highlight scaled by its
 * light's share another 0.6, where the highlight is 3.5 of its 22. So a part whose lights all have one is drawn as it was, and the layer joins this form's text for
 * another (fragment_source). */
vec3 lit_by(vec3 n, vec3 v, float n_dot_v, float alpha_sq, vec3 f0, vec3 c_diff) {
#if defined(WGF_LIGHTS_PLAIN)
    return lights_plain(0, int(u_material.y), n, c_diff);
#else
    int highlights = int(u_material.w);
    return lights_full(highlights, n, v, n_dot_v, alpha_sq, f0, c_diff) +
           lights_plain(highlights, int(u_material.y), n, c_diff);
#endif
}
#endif

void main() {
    vec4 base_sample = texture(sampler2D(base_color_tex, base_color_smp), tex_uv(0));
    vec4 base = vec4(srgb_to_linear(base_sample.rgb), base_sample.a) * u_base_color * v_color;
#ifdef WGF_ALPHA_TEST
    if (base.a < u_material.x) {
        discard;
    }
#endif
#ifdef WGF_MAPS
    if (u_pbr.w > 0.5) { /* the model's mask tint, by how much of it the mask gives here */
        vec4 which = vec4(equal(ivec4(int(u_pbr.w + 0.5)), ivec4(1, 2, 3, 4)));
        float amount = dot(texture(sampler2D(tint_mask_tex, tint_mask_smp), tex_uv(5)), which);
        base.rgb *= mix(vec3(1.0), v_mask_tint, amount);
    }
#endif
    /* shading frame; back faces of double-sided surfaces face the viewer */
    vec3 n = normalize(v_normal);
    vec3 t = v_tangent.xyz - n * dot(n, v_tangent.xyz);
    float face = gl_FrontFacing ? 1.0 : -1.0;
#ifdef WGF_MAPS
    if (dot(t, t) > 1e-8) {
        t = normalize(t);
        vec3 b = cross(n, t) * v_tangent.w;
        vec3 tn = texture(sampler2D(normal_tex, normal_smp), tex_uv(2)).xyz * 2.0 - 1.0;
        tn.xy *= u_emissive.w;
        n = normalize(mat3(t, b, n) * tn);
    }
    vec3 mr = texture(sampler2D(metallic_roughness_tex, metallic_roughness_smp), tex_uv(1)).rgb;
    float ao = 1.0 + u_pbr.z * (texture(sampler2D(occlusion_tex, occlusion_smp), tex_uv(3)).r - 1.0);
    vec3 emissive = srgb_to_linear(texture(sampler2D(emissive_tex, emissive_smp), tex_uv(4)).rgb);
#else
    /* no maps: what their white (and flat normal) placeholders read */
    vec3 mr = vec3(1.0);
    float ao = 1.0;
    vec3 emissive = vec3(1.0);
#endif
    n *= face;

    float metallic = clamp(u_pbr.x * mr.b, 0.0, 1.0);
    float roughness = clamp(u_pbr.y * mr.g, 0.03, 1.0);
    float alpha = roughness * roughness;
    float alpha_sq = alpha * alpha;
    vec3 f0 = mix(vec3(0.04), base.rgb, metallic);
    vec3 c_diff = base.rgb * (1.0 - metallic);

    vec3 v = normalize(u_camera_pos.xyz - v_world_pos);
    float n_dot_v = clamp(abs(dot(n, v)), 1e-4, 1.0);

    vec3 color = u_ambient.rgb * (c_diff + f0) * ao;

#if defined(WGF_LIGHTS_PLAIN) || defined(WGF_LIGHTS_MIXED)
    color += lit_by(n, v, n_dot_v, alpha_sq, f0, c_diff);
#else
    int count = int(u_material.y);
@include_block lights_full_loop
#endif

#ifdef WGF_ENVIRONMENT
    if (u_env.x > 0.0) {
        /* split-sum image-based lighting, libwgt's: diffuse from the irradiance, specular
         * from the prefiltered cube's mip for this roughness and the BRDF table */
        float lod_roughness = sqrt(clamp(alpha, 0.0, 1.0)); /* the perceptual roughness the mips are made by */
        vec3 irradiance = max(eval_sh(env_dir(n, u_env)), vec3(0.0));
        vec3 r = env_dir(reflect(-v, n), u_env);
        vec3 prefiltered = textureLod(samplerCube(env_tex, env_smp), r, lod_roughness * u_env.y).rgb;
        vec2 ab = texture(sampler2D(brdf_tex, brdf_smp), vec2(n_dot_v, lod_roughness)).rg;
        color += (irradiance * c_diff + prefiltered * (f0 * ab.x + ab.y)) * ao * u_env.x;
    }
#endif

    color += u_emissive.rgb * emissive;
    /* the placement's instance value (wgf_model_set_instance_value) flashes it toward white */
    frag_color = vec4(mix(to_display(color, u_tonemap), vec3(1.0), clamp(v_value, 0.0, 1.0)),
                      mix(base.a, opaque_alpha(color, u_tonemap), u_uv_row1[0].w));
}
@end

/* An unlit material's fragment shader: its base color, tone mapped, and nothing else. Its own
 * program, not the lit shader's early return: a GPU sets a shader's registers by all of it, so
 * the lights', shadows', and environment's code made an unlit pixel cost as a lit one's (the
 * robots, unlit, 50 of them on a phone: 19.8 to 12.1 ms a frame). It declares only what it reads,
 * at the lit shader's bindings, and every input the vertex shaders write. */
@block model_fs_unlit
layout(binding=1) uniform fs_params {
    vec4 u_base_color;
    vec4 u_emissive;
    vec4 u_pbr;
    vec4 u_material;
    vec4 u_uv_row0[6];
    vec4 u_uv_row1[6];
};
layout(binding=2) uniform fs_scene {
    vec4 u_camera_pos;
    vec4 u_ambient;
    vec4 u_tonemap;
    vec4 u_env;
    vec4 u_sh[9];
};
layout(binding=0) uniform texture2D base_color_tex;
layout(binding=0) uniform sampler base_color_smp;
layout(binding=10) uniform texture2D tint_mask_tex;
layout(binding=10) uniform sampler tint_mask_smp;
in vec3 v_normal;
in vec4 v_tangent;
in vec2 v_uv0;
in vec2 v_uv1;
in vec4 v_color;
in vec3 v_world_pos;
in float v_value;
in vec3 v_mask_tint;
out vec4 frag_color;

@include_block display

void main() {
    vec3 uv = vec3(u_uv_row0[0].w < 0.5 ? v_uv0 : v_uv1, 1.0);
    vec4 base_sample = texture(sampler2D(base_color_tex, base_color_smp),
                               vec2(dot(u_uv_row0[0].xyz, uv), dot(u_uv_row1[0].xyz, uv)));
    vec4 base = vec4(srgb_to_linear(base_sample.rgb), base_sample.a) * u_base_color * v_color;
#ifdef WGF_ALPHA_TEST
    if (base.a < u_material.x) {
        discard;
    }
#endif
    if (u_pbr.w > 0.5) { /* the model's mask tint, by how much of it the mask gives here */
        vec3 mask_uv = vec3(u_uv_row0[5].w < 0.5 ? v_uv0 : v_uv1, 1.0);
        vec4 which = vec4(equal(ivec4(int(u_pbr.w + 0.5)), ivec4(1, 2, 3, 4)));
        float amount = dot(texture(sampler2D(tint_mask_tex, tint_mask_smp),
                                   vec2(dot(u_uv_row0[5].xyz, mask_uv), dot(u_uv_row1[5].xyz, mask_uv))), which);
        base.rgb *= mix(vec3(1.0), v_mask_tint, amount);
    }
    /* the placement's instance value flashes it toward white */
    frag_color = vec4(mix(to_display(base.rgb, u_tonemap), vec3(1.0), clamp(v_value, 0.0, 1.0)),
                      mix(base.a, opaque_alpha(base.rgb, u_tonemap), u_uv_row1[0].w));
}
@end

@fs fs_unlit_test
#define WGF_ALPHA_TEST
@include_block model_fs_unlit
@end

@fs fs_unlit
@include_block model_fs_unlit
@end

@fs fs_lit_test
#define WGF_ALPHA_TEST
@include_block model_fs
@end

@fs fs_lit
@include_block model_fs
@end

@fs fs_lit_shadows_test
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
@include_block model_fs
@end

@fs fs_lit_shadows
#define WGF_SHADOWS
@include_block model_fs
@end

@fs fs_lit_env_test
#define WGF_ALPHA_TEST
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_env
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_shadows_env_test
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_shadows_env
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_maps_test
#define WGF_ALPHA_TEST
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_maps
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_shadows_maps_test
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_shadows_maps
#define WGF_SHADOWS
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_env_maps_test
#define WGF_ALPHA_TEST
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_env_maps
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_shadows_env_maps_test
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_shadows_env_maps
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_sun
#define WGF_SHADOWS
#define WGF_SUN
@include_block model_fs
@end

@fs fs_lit_sun_maps
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_sun_env
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_sun_env_maps
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_local
#define WGF_SHADOWS
#define WGF_LOCAL
@include_block model_fs
@end

@fs fs_lit_local_maps
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_local_env
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_local_env_maps
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

/* The programs: one with everything a vertex shader's draw may bind, for each vertex shader, which the
 * layer makes every variant from, putting in the variant's fragment shader and leaving out the
 * bindings it doesn't declare; and one for each fragment shader, so its text is generated. */
/* Each lit shader again for a part whose lights don't all have a highlight (lit_by): as compiled, for some of
 * them; for none, the layer swaps in lit_by as fs_donor_plain has it, which isn't a shader a draw uses. */
@fs fs_lit_test_some
#define WGF_ALPHA_TEST
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_some
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_test_some
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_some
#define WGF_SHADOWS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_env_test_some
#define WGF_ALPHA_TEST
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_env_some
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_env_test_some
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_env_some
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_maps_test_some
#define WGF_ALPHA_TEST
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_maps_some
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_maps_test_some
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_maps_some
#define WGF_SHADOWS
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_env_maps_test_some
#define WGF_ALPHA_TEST
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_env_maps_some
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_env_maps_test_some
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_env_maps_some
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_sun_some
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_sun_maps_some
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_sun_env_some
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_sun_env_maps_some
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_local_some
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_local_maps_some
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_local_env_some
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_local_env_maps_some
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_donor_plain
#define WGF_LIGHTS_PLAIN
@include_block model_fs
@end

@program model vs fs_lit_shadows_env_maps_test
@program model_skinned vs_skinned fs_lit_shadows_env_maps_test
@program model_rigid vs_skinned_rigid fs_lit_shadows_env_maps_test
@program model_unlit_test vs fs_unlit_test
@program model_unlit vs fs_unlit
@program model_lit_test vs fs_lit_test
@program model_lit vs fs_lit
@program model_lit_shadows_test vs fs_lit_shadows_test
@program model_lit_shadows vs fs_lit_shadows
@program model_lit_env_test vs fs_lit_env_test
@program model_lit_env vs fs_lit_env
@program model_lit_shadows_env_test vs fs_lit_shadows_env_test
@program model_lit_shadows_env vs fs_lit_shadows_env
@program model_lit_maps_test vs fs_lit_maps_test
@program model_lit_maps vs fs_lit_maps
@program model_lit_shadows_maps_test vs fs_lit_shadows_maps_test
@program model_lit_shadows_maps vs fs_lit_shadows_maps
@program model_lit_env_maps_test vs fs_lit_env_maps_test
@program model_lit_env_maps vs fs_lit_env_maps
@program model_lit_shadows_env_maps_test vs fs_lit_shadows_env_maps_test
@program model_lit_shadows_env_maps vs fs_lit_shadows_env_maps
@program model_lit_sun vs fs_lit_sun
@program model_lit_sun_maps vs fs_lit_sun_maps
@program model_lit_sun_env vs fs_lit_sun_env
@program model_lit_sun_env_maps vs fs_lit_sun_env_maps
@program model_lit_local vs fs_lit_local
@program model_lit_local_maps vs fs_lit_local_maps
@program model_lit_local_env vs fs_lit_local_env
@program model_lit_local_env_maps vs fs_lit_local_env_maps
@program lit_test_some vs fs_lit_test_some
@program lit_some vs fs_lit_some
@program lit_shadows_test_some vs fs_lit_shadows_test_some
@program lit_shadows_some vs fs_lit_shadows_some
@program lit_env_test_some vs fs_lit_env_test_some
@program lit_env_some vs fs_lit_env_some
@program lit_shadows_env_test_some vs fs_lit_shadows_env_test_some
@program lit_shadows_env_some vs fs_lit_shadows_env_some
@program lit_maps_test_some vs fs_lit_maps_test_some
@program lit_maps_some vs fs_lit_maps_some
@program lit_shadows_maps_test_some vs fs_lit_shadows_maps_test_some
@program lit_shadows_maps_some vs fs_lit_shadows_maps_some
@program lit_env_maps_test_some vs fs_lit_env_maps_test_some
@program lit_env_maps_some vs fs_lit_env_maps_some
@program lit_shadows_env_maps_test_some vs fs_lit_shadows_env_maps_test_some
@program lit_shadows_env_maps_some vs fs_lit_shadows_env_maps_some
@program lit_sun_some vs fs_lit_sun_some
@program lit_sun_maps_some vs fs_lit_sun_maps_some
@program lit_sun_env_some vs fs_lit_sun_env_some
@program lit_sun_env_maps_some vs fs_lit_sun_env_maps_some
@program lit_local_some vs fs_lit_local_some
@program lit_local_maps_some vs fs_lit_local_maps_some
@program lit_local_env_some vs fs_lit_local_env_some
@program lit_local_env_maps_some vs fs_lit_local_env_maps_some
@program donor_plain vs fs_donor_plain
