/* A surface lit by the lights that its pixel's cell lists (wgf_gfx_light_cells.c, which writes the table, and has its
 * layout). Put into a lit fragment shader's text, the layer's or a custom one's, in place of the functions that read a
 * model's own lights: so it is GLSL 4.10 and GLSL ES 3.00 alike, without sokol-shdc's annotations, and what differs is
 * defined before it:
 *   CELL_TILES_X, CELL_TILES_Y, CELL_SLICES    the cells
 *   CELL_LIGHTS, CELL_CASTERS, CELL_FIRST      the rows that the lights, the casting lights, and the cells begin at
 *   CELL_SHADOWS                               0 none, 1 a sun's alone, 2 point lights' and spots', 3 any
 *   CELL_MAP                                   the shadow maps, where there are any
 *   CELL_MANY                                  defined: up to 16 lights a pixel, of its own as its test costs the rest
 * tools/gen_shaders.py generates wgf_gfx_light_cells.glsl.h.
 *
 * How it is ordered was decided by an integrated GPU's timer (HISTORY.md, "Lights read by the pixel"): a light's place
 * is read and tested alone, with squares, before the rest of it; the casting lights are after the others, in a loop of
 * their own; and a loop ends by a break on one test, as a condition of two crashed an Intel driver's compiler. */
precision highp float;
precision highp int;
uniform highp usampler2D wgf_cells;
#ifdef CELL_MANY
#define CELL_MOST 16
#else
#define CELL_MOST 8
#endif

uvec4 wgf_cells_words(int column, int row) { return texelFetch(wgf_cells, ivec2(column, row), 0); }
vec4 wgf_cells_floats(int column, int row) { return uintBitsToFloat(wgf_cells_words(column, row)); }

/* The pixel's cell in the lists that `set` names: how many lights, 5 bits, how many of the first 8 are suns or
 * spots, which are first, how many casting lights, and how many of the other 8 are suns or spots, 4 bits each; 8
 * lights, a byte each; and the casting lights' slots, 4 bits each. */
uvec4 wgf_cells_here(int set) {
    vec4 view = wgf_cells_floats(0, 0), deep = wgf_cells_floats(1, 0);
    ivec2 tile = clamp(ivec2((gl_FragCoord.xy - view.xy) * view.zw), ivec2(0),
                       ivec2(CELL_TILES_X - 1, CELL_TILES_Y - 1));
    float depth = deep.z > 0.5 ? gl_FragCoord.z : -log2(gl_FragCoord.w);
    int slice = clamp(int(floor(depth * deep.x + deep.y)), 0, CELL_SLICES - 1);
    int cell = (((set & 63) * CELL_SLICES + slice) * CELL_TILES_Y + tile.y) * CELL_TILES_X + tile.x;
    return wgf_cells_words(cell & 127, CELL_FIRST + (cell >> 7));
}

/* How a light dims: by the inverse of the distance squared, faded to nothing at its range. `share` is the distance
 * squared over the range squared, 0 without a range. */
float wgf_cells_falloff(float d2, float share) {
    float w = max(1.0 - share * share, 0.0);
    return w * w / max(d2, 0.01);
}

float wgf_cells_cone(float across, float inner, float outer) {
    return inner - outer > 1e-6 ? smoothstep(outer, inner, across) : step(outer, across);
}

/* A light's whole reflection: its diffuse part and its highlight, of which `shows` is seen. */
vec3 wgf_cells_reflected(vec3 l, float n_l, vec3 n, vec3 v, float n_v, float a2, vec3 f0, vec3 c_diff, float shows) {
    vec3 h = normalize(l + v);
    float n_h = clamp(dot(n, h), 0.0, 1.0), away = 1.0 - clamp(dot(v, h), 0.0, 1.0), away2 = away * away;
    vec3 fresnel = f0 + (1.0 - f0) * (away2 * away2 * away);
    float d = n_h * n_h * (a2 - 1.0) + 1.0;
    float sides = n_l * sqrt(n_v * n_v * (1.0 - a2) + a2) + n_v * sqrt(n_l * n_l * (1.0 - a2) + a2);
    return (1.0 - fresnel) * c_diff * 0.31830987 + fresnel * (shows * a2 * 0.15915494 / (d * d * max(sides, 1e-6)));
}

#if CELL_SHADOWS != 0
/* The samples state their gradients, as they are in a branch that a pixel decides. */
float wgf_cells_tap(vec2 at, float layer, float depth) {
    return textureGrad(CELL_MAP, vec4(at, layer, depth), vec2(0.0), vec2(0.0));
}

/* How much of the casting light whose texels are from `x` in `row` reaches the surface: the built-in shading's
 * sun_factor, local_factor, and shadow_factor (wgf_gfx_model_blocks.glsl, whose comments say why), with the light's
 * numbers from the table. */
float wgf_cells_shadow(int x, int row, vec3 pos, vec3 n, float n_l) {
    float slant = 1.0 - clamp(n_l, 0.0, 1.0);
    vec4 params = wgf_cells_floats(x + 8, row), extra = wgf_cells_floats(x + 9, row);
    vec4 map = wgf_cells_floats(x + 10, row), at = wgf_cells_floats(x + 7, row);
    int which = int(params.x + 0.5), filtered = which & 3; /* its layer times 4, and its filter */
    float layer = float(which >> 2), edge = 1.0, depth;
    vec2 uv;
#if CELL_SHADOWS != 1
    bool point = extra.w > 1.5;
#endif
#if CELL_SHADOWS == 3
    if (extra.w > 0.5) {
#endif
#if CELL_SHADOWS != 1
        vec3 off = n * (params.y * (1.0 + 2.0 * slant)), view, along;
        vec2 corner = vec2(0.0);
        float side = 1.0, reach = 0.5;
        if (point) { /* the view of the axis it is farthest along, three across and two up */
            view = pos + at.xyz;
            along = abs(view);
            view += off * (max(along.x, max(along.y, along.z)) / extra.z);
            along = abs(view);
            if (along.x >= max(along.y, along.z)) {
                view = view.zyx;
                corner = vec2(view.z < 0.0 ? 1.0 : 0.0, 0.0);
            } else if (along.y >= along.z) {
                view = view.xzy;
                corner = view.z < 0.0 ? vec2(0.0, 1.0) : vec2(2.0, 0.0);
            } else {
                corner = vec2(view.z < 0.0 ? 2.0 : 1.0, 1.0);
            }
            side = map.x;
            reach = 0.5 - 2.0 * map.z / side;
        } else {
            vec4 c0 = wgf_cells_floats(x + 4, row), c1 = wgf_cells_floats(x + 5, row);
            vec4 c2 = wgf_cells_floats(x + 6, row);
            at += c0 * pos.x + c1 * pos.y + c2 * pos.z;
            off *= at.w / extra.z;
            at += c0 * off.x + c1 * off.y + c2 * off.z;
            view = at.xyw;
        }
        float z = max(abs(view.z), extra.y);
        vec2 in_view = view.xy * (reach / z);
        uv = (corner + in_view + 0.5) * side;
        float slack = max(z - (params.z + params.w * slant) * params.y * (z / extra.z), extra.y);
        depth = (extra.z - extra.y * extra.z / slack) / (extra.z - extra.y);
        if (!point) {
            vec2 to_edge = 1.0 - 2.0 * abs(in_view);
            edge = clamp(min(to_edge.x, to_edge.y) * 10.0, 0.0, 1.0) * step(0.0, view.z) * step(z, extra.z);
        }
#endif
#if CELL_SHADOWS == 3
    } else
#endif
#if CELL_SHADOWS != 2
    {
        vec3 from = pos + n * (params.y * (1.0 + 2.0 * slant));
        at += wgf_cells_floats(x + 4, row) * from.x + wgf_cells_floats(x + 5, row) * from.y +
              wgf_cells_floats(x + 6, row) * from.z;
        vec2 to_edge = 1.0 - abs(at.xy);
        uv = at.xy * 0.5 + 0.5;
        depth = at.z * 0.5 + 0.5 - (params.z + params.w * slant) * map.x;
        edge = clamp(min(to_edge.x, to_edge.y) * 10.0, 0.0, 1.0) * step(depth, 1.0);
    }
#endif
    uv.y = map.y > 0.5 ? 1.0 - uv.y : uv.y; /* where the map's first row is its top, not its bottom */
    depth = clamp(depth, 0.0, 1.0);
    float lit = 0.0;
#if CELL_SHADOWS != 2
    if (filtered == 0) {
        lit = wgf_cells_tap(uv, layer, depth);
    } else
#endif
#if CELL_SHADOWS == 3
    if (filtered == 2 && !point) { /* softer: 9, a texel apart */
        for (int i = 0; i < 9; i++) {
            lit += wgf_cells_tap(uv + vec2(float(i % 3 - 1), float(i / 3 - 1)) * map.z, layer, depth);
        }
        lit /= 9.0;
    } else
#endif
    {
        float spread = 0.5 * map.z * float(filtered);
        lit = 0.25 * (wgf_cells_tap(uv + vec2(-spread, -spread), layer, depth) +
                      wgf_cells_tap(uv + vec2(spread, -spread), layer, depth) +
                      wgf_cells_tap(uv + vec2(-spread, spread), layer, depth) +
                      wgf_cells_tap(uv + vec2(spread, spread), layer, depth));
    }
    return mix(1.0, lit, edge * extra.x);
}
#endif

/* The light of the casting light in `slot` on the surface, past what is in its way where the surface `receives`. */
vec3 wgf_cells_cast(int slot, bool receives, vec3 pos, vec3 n, vec3 v, float n_v, float a2, vec3 f0, vec3 c_diff) {
    int x = (slot & 7) * 16, row = CELL_CASTERS + (slot >> 3);
    vec4 place = wgf_cells_floats(x, row);
    vec3 to = place.w < 0.0 ? place.xyz : place.xyz - pos;
    float d2 = dot(to, to), share = d2 * place.w, facing = dot(n, to);
    if (share >= 1.0) return vec3(0.0);
    if (facing <= 0.0) return vec3(0.0);
    vec4 way = wgf_cells_floats(x + 1, row), shines = wgf_cells_floats(x + 2, row), tint = wgf_cells_floats(x + 3, row);
    float nearness = inversesqrt(max(d2, 1e-12)), n_l = facing * nearness;
    vec3 l = to * nearness;
    float falloff = place.w < 0.0 ? 1.0 : wgf_cells_falloff(d2, share);
    if (way.w < 1.5) {
        falloff *= wgf_cells_cone(-dot(l, way.xyz), way.w, tint.w);
        if (falloff <= 0.0) return vec3(0.0);
    }
    vec3 arriving = shines.rgb * (falloff * n_l);
    vec3 color = shines.w > 0.0 ? arriving * wgf_cells_reflected(l, n_l, n, v, n_v, a2, f0, c_diff, shines.w)
                                : arriving * c_diff * 0.31830987;
#if CELL_SHADOWS != 0
    if (receives) { /* the tint stands in for the light that a shadow retains */
        float reaches = wgf_cells_shadow(x, row, pos, n, n_l);
        color = color * reaches + tint.rgb * (1.0 - reaches) * c_diff;
    }
#endif
    return color;
}

/* The light of the cell's lights on the surface at `pos`. `set` is which lists are its own, and 64 more where it
 * doesn't receive shadows. */
vec3 wgf_cells_lit(int set, vec3 pos, vec3 n, vec3 v, float n_v, float a2, vec3 f0, vec3 c_diff) {
    vec3 color = vec3(0.0);
    uvec4 cell = wgf_cells_here(set);
    int count = int(cell.x & 31u), special = int((cell.x >> 5) & 15u), casters = int((cell.x >> 9) & 15u);
    uvec2 run = cell.yz;
    for (int i = 0; i < CELL_MOST; i++) {
        if (i >= count) break;
#ifdef CELL_MANY
        if (i == 8) { /* the cell's others, after all of the set's cells */
            run = wgf_cells_here(set + 1).yz;
            special = 8 + int((cell.x >> 13) & 15u);
        }
#endif
        int light = int(run.x & 255u), x = (light & 31) * 4, row = CELL_LIGHTS + (light >> 5);
        run = uvec2(run.x >> 8 | run.y << 24, run.y >> 8);
        vec4 place = wgf_cells_floats(x, row);
        vec3 to = place.w < 0.0 ? place.xyz : place.xyz - pos;
        float d2 = dot(to, to), share = d2 * place.w, facing = dot(n, to);
        if (share >= 1.0) continue;
        if (facing <= 0.0) continue;
        vec4 shines = wgf_cells_floats(x + 2, row);
        float nearness = inversesqrt(max(d2, 1e-12)), n_l = facing * nearness;
        float falloff = place.w < 0.0 ? 1.0 : wgf_cells_falloff(d2, share);
        vec3 l = to * nearness;
        if (i < special) { /* a sun, or a spot */
            vec4 way = wgf_cells_floats(x + 1, row);
            if (way.w < 1.5) falloff *= wgf_cells_cone(-dot(l, way.xyz), way.w, wgf_cells_floats(x + 3, row).w);
        }
        vec3 arriving = shines.rgb * (falloff * n_l);
        if (shines.w > 0.0) color += arriving * wgf_cells_reflected(l, n_l, n, v, n_v, a2, f0, c_diff, shines.w);
        else color += arriving * c_diff * 0.31830987;
    }
    if (casters == 0) return color;
    bool receives = set < 64 && wgf_cells_floats(1, 0).w > 0.5;
    for (int i = 0; i < 8; i++) {
        if (i >= casters) break;
        color += wgf_cells_cast(int((cell.w >> (i * 4)) & 15u), receives, pos, n, v, n_v, a2, f0, c_diff);
    }
    return color;
}
#ifdef CELL_CUSTOM

/* wgf.glsl's functions, the lights now the cell's: the casting ones first, then the rest. A light's texels are at .x
 * in row .y, and .z is whether it casts. */
int wgf_cells_set() { return int(wgf_frame[1].w + 0.5); }

ivec3 wgf_cells_light(int i) {
    uvec4 cell = wgf_cells_here(wgf_cells_set());
    int casters = int((cell.x >> 9) & 15u), k = i - casters;
    if (k < 0) {
        int slot = int((cell.w >> (i * 4)) & 15u);
        return ivec3((slot & 7) * 16, CELL_CASTERS + (slot >> 3), 1);
    }
    int light = int(((k < 4 ? cell.y : cell.z) >> ((k & 3) * 8)) & 255u);
    return ivec3((light & 31) * 4, CELL_LIGHTS + (light >> 5), 0);
}

int wgf_light_count() {
    uint counts = wgf_cells_here(wgf_cells_set()).x;
    return min(int((counts & 31u) + ((counts >> 9) & 15u)), 8); /* as per model */
}

vec3 wgf_light(int i, vec3 pos, out vec3 to_light) {
    ivec3 at = wgf_cells_light(i);
    vec4 place = wgf_cells_floats(at.x, at.y), way = wgf_cells_floats(at.x + 1, at.y);
    vec3 radiance = wgf_cells_floats(at.x + 2, at.y).rgb;
    vec3 to = place.w < 0.0 ? place.xyz : place.xyz - pos;
    float d2 = dot(to, to);
    to_light = d2 > 1e-12 ? to * inversesqrt(d2) : vec3(0.0, 1.0, 0.0);
    if (place.w < 0.0) return radiance;
    float falloff = wgf_cells_falloff(d2, d2 * place.w);
    if (way.w < 1.5) {
        falloff *= wgf_cells_cone(-dot(to_light, way.xyz), way.w, wgf_cells_floats(at.x + 3, at.y).w);
    }
    return radiance * falloff;
}

float wgf_light_specular(int i) {
    ivec3 at = wgf_cells_light(i);
    return wgf_cells_floats(at.x + 2, at.y).w;
}

float wgf_shadow(int i, vec3 pos, vec3 n) {
#if CELL_SHADOWS != 0
    ivec3 at = wgf_cells_light(i);
    if (at.z == 1 && wgf_cells_set() < 64 && wgf_cells_floats(1, 0).w > 0.5) {
        vec4 place = wgf_cells_floats(at.x, at.y);
        vec3 normal = normalize(n), to = place.w < 0.0 ? place.xyz : place.xyz - pos;
        return wgf_cells_shadow(at.x, at.y, pos, normal, dot(normal, normalize(to)));
    }
#endif
    return 1.0;
}
#endif
