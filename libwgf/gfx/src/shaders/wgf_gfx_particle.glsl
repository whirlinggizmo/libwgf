/* Particles (libwgf/gfx/src/emitter/wgf_gfx_emitter.c): libwgt's vs_particle and its
 * fragment stage, from wgt_gfx_sprite.glsl (wgrender's, docs/PLAN-sprites.md, steps 4 and
 * 5), whole. A particle is written once, when it is born; where it is, how big, what color,
 * and how turned all follow from how long ago that was. One instanced draw an emitter, a
 * quad a particle. Written once in sokol-shdc's annotated GLSL; tools/gen_shaders.py generates
 * wgf_gfx_particle.glsl.h, committed.
 *
 * Colors are the framebuffer's: sRGB values, 0..1, as immediate mode's.
 */

@vs vs_particle
layout(binding=0) uniform particle_params {
    mat4 view_proj;
    vec4 axis_x;      /* xyz: the quad's right before spin (3D: the camera's right; 2D: +x on screen) */
    vec4 axis_y;      /* xyz: its up (3D: the camera's up; 2D: up the screen) */
    vec4 gravity_now; /* xyz gravity, w the emitter's time now (seconds) */
    vec4 counts;      /* x size keys, y color keys, z alpha (> 0 the cutoff, < 0 opaque, 0 as it is), w unused */
    vec4 source;      /* the texture region: u0, v0, u1, v1 */
    vec4 dynamics;    /* x drag (per second), y stretch (seconds of motion; 0 none), z 1 aligned to motion,
                         w 1 on a 2D layer */
    vec4 wander_pulse; /* x how far a particle wanders off its path (0 none), y its course's turns a second,
                          z the pulse's beats a second (0 none), w how far a beat takes the alpha down (0..1) */
    vec4 emitter_now; /* xyz where the emitter is now, w 1 when its particles move with it (local space) */
    vec4 frames;      /* flipbook: x columns, y rows, z frames (< 2: none), w per second (0: over life) */
    vec4 size_times[2];  /* up to 8 keys over life (0..1), in order */
    vec4 size_values[2];
    vec4 color_times[2];
    vec4 color_values[8];
};
/* what a lit emitter's particles are lit by (3D): its layer's lights that reach them most */
layout(binding=1) uniform particle_light {
    vec4 lit;             /* x how much of it they have (0 none), y how many lights */
    vec4 ambient;         /* rgb linear, times the exposure */
    vec4 light_place[16]; /* xyz where, w its range (0 unlimited); a sun's w -1, a spot's -2 less its range */
    vec4 light_color[16]; /* rgb its radiance times the exposure and 1 / (2 pi), w a spot's cos(inner) */
    vec4 light_way[16];   /* xyz the way a spot's light travels, w cos(outer) */
};
in vec2 corner;
in vec4 born;   /* xyz where, w when */
in vec4 motion; /* xyz velocity, w life (seconds) */
in vec4 shape;  /* x size scale, y spin (radians / s), z angle at birth, w a random 0..1 */
in vec4 origin; /* xyz where the emitter was at its birth, w its orbit (radians / s) */
in vec4 axis;   /* xyz the axis it orbits (2D: +z), w its pulse's phase 0..1 */
in vec4 tint;   /* its color at birth (the birth color times its palette's), 0..1 */
out vec2 uv;
out vec4 color;
out float alpha_mode;

/* Key i (0..7) of a curve packed 4 keys to a vec4, two vec4s to a curve.

   Both halves are read every time and one is chosen arithmetically. The obvious
   `curve[i / 4]`, and the ternary that replaced it, both break Adreno's GLES compiler
   (a 610 on a 2020 driver, and likely its relatives): shdc flattens the block to one
   `uniform vec4 particle_params[33]`, and the driver wants to clamp a dynamic index
   into it. It manages that only when the index is a constant it can see -- a divided
   index it can't bound, and a *branch* around the read hides the index from it just as
   well. Either way the link fails with `cannot compute gv size for oob` and the emitter
   silently doesn't draw anything. A plain `params[i + 17]` is fine, and so is the dynamic
   component `q[i % 4]`; it is the array index alone that has to be constant and
   unconditional. `mix`/`step` preserves it that way through shdc -- check the generated
   glsl300es stays branch-free if you touch this. (libwgt's note.) */
float curve_key(vec4 lo, vec4 hi, int i) { vec4 q = mix(lo, hi, step(3.5, float(i))); return q[i % 4]; }
float size_time(int i) { return curve_key(size_times[0], size_times[1], i); }
float size_value(int i) { return curve_key(size_values[0], size_values[1], i); }
float color_time(int i) { return curve_key(color_times[0], color_times[1], i); }

/* A curve at t: its first key's value before it, its last's after, and between two keys
   the line between them. */
float size_at(float t) {
    int n = int(counts.x);
    float value = size_value(0);
    float prev_t = size_time(0);
    for (int i = 1; i < 8; i++) {
        if (i >= n || t <= prev_t) break;
        float key_t = size_time(i);
        float key_v = size_value(i);
        value = t >= key_t ? key_v : mix(value, key_v, (t - prev_t) / max(key_t - prev_t, 0.000001));
        prev_t = key_t;
    }
    return value;
}

vec4 color_at(float t) {
    int n = int(counts.y);
    vec4 value = color_values[0];
    float prev_t = color_time(0);
    for (int i = 1; i < 8; i++) {
        if (i >= n || t <= prev_t) break;
        float key_t = color_time(i);
        value = t >= key_t ? color_values[i] : mix(value, color_values[i], (t - prev_t) / max(key_t - prev_t, 0.000001));
        prev_t = key_t;
    }
    return value;
}

/* What the light at a particle `size` across at `at` multiplies its color by, which is sRGB as the light then is:
   the light from every side alike, so half of what a surface facing it has, and at most 1, so a particle beside a
   flame has its own color, not white. Within its size of a light it is as one that far off. */
vec3 light_at(vec3 at, float size) {
    vec3 total = ambient.rgb;
    for (int i = 0; i < 16; i++) {
        if (float(i) >= lit.y) break;
        vec4 place = light_place[i];
        vec4 shine = light_color[i];
        vec4 way = light_way[i];
        float arrives = 1.0;
        if (place.w != -1.0) {
            vec3 off = at - place.xyz;
            float d = length(off);
            float range = place.w < 0.0 ? -place.w - 2.0 : place.w;
            float r = range > 0.0 ? d / range : 0.0;
            float w = clamp(1.0 - r * r * r * r, 0.0, 1.0);
            arrives = w * w / max(d * d, max(size * size, 0.01));
            if (place.w < 0.0) {
                arrives *= smoothstep(way.w, max(shine.w, way.w + 0.0001), dot(off, way.xyz) / max(d, 0.000001));
            }
        }
        total += shine.rgb * arrives;
    }
    return pow(total / max(max(total.r, max(total.g, total.b)), 1.0), vec3(1.0 / 2.2));
}

void main() {
    float age = gravity_now.w - born.w;
    float t = age / motion.w;
    if (age < 0.0 || t >= 1.0) { /* not born yet, or dead: nothing to draw */
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        uv = vec2(0.0);
        color = vec4(0.0);
        alpha_mode = 0.0;
        return;
    }
    /* gravity, and drag: slowing in proportion to speed, towards gravity / drag */
    vec3 pos;
    vec3 vel;
    float drag = dynamics.x;
    if (drag > 0.0001) {
        vec3 terminal = gravity_now.xyz / drag;
        float decay = exp(-drag * age);
        pos = born.xyz + terminal * age + (motion.xyz - terminal) * ((1.0 - decay) / drag);
        vel = terminal + (motion.xyz - terminal) * decay;
    } else {
        pos = born.xyz + motion.xyz * age + 0.5 * gravity_now.xyz * age * age;
        vel = motion.xyz + gravity_now.xyz * age;
    }
    /* its orbit: where it is from where the emitter was at its birth, turned about the axis
       through that point (counterclockwise seen from where the axis points; on a 2D layer
       +z, clockwise on screen), its motion turned with it and the orbit's own added */
    if (origin.w != 0.0) {
        float turn = origin.w * age;
        float oc = cos(turn);
        float os = sin(turn);
        vec3 away = pos - origin.xyz;
        vec3 turned = away * oc + cross(axis.xyz, away) * os + axis.xyz * dot(axis.xyz, away) * (1.0 - oc);
        vel = vel * oc + cross(axis.xyz, vel) * os + axis.xyz * dot(axis.xyz, vel) * (1.0 - oc) +
              origin.w * cross(axis.xyz, turned);
        pos = origin.xyz + turned;
    }
    /* in local space, moved as far as the emitter has moved since its birth */
    if (emitter_now.w > 0.0) {
        pos += emitter_now.xyz - origin.xyz;
    }
    /* a smooth wandering course off its path, starting on it (helix-raylib's), and its
       motion along it; none across a 2D layer's depth */
    if (wander_pulse.x > 0.0) {
        float course = 6.28318530718 * wander_pulse.y * age;
        vec3 first = fract(shape.w * vec3(1.0, 7.31, 13.7)) * 6.28318530718;
        vec3 second = fract(shape.w * vec3(3.17, 5.93, 11.1)) * 6.28318530718;
        vec3 flat_mask = vec3(1.0, 1.0, 1.0 - dynamics.w);
        pos += wander_pulse.x * flat_mask *
               (0.6 * sin(course + first) + 0.4 * sin(2.3 * course + second) - 0.6 * sin(first) - 0.4 * sin(second));
        vel += wander_pulse.x * flat_mask * (6.28318530718 * wander_pulse.y) *
               (0.6 * cos(course + first) + 0.92 * cos(2.3 * course + second));
    }
    float size = size_at(t) * shape.x;
    float along = size;
    vec3 right;
    vec3 up;
    /* stretched: the quad's up follows the velocity across the screen, as long as the
       distance moved in `stretch` seconds (plus its size), trailing behind */
    vec2 screen_vel = vec2(dot(vel, axis_x.xyz), dot(vel, axis_y.xyz));
    float speed = length(screen_vel);
    if (dynamics.y > 0.0 && speed > 0.00001) {
        vec2 d = screen_vel / speed;
        up = axis_x.xyz * d.x + axis_y.xyz * d.y;
        right = axis_x.xyz * d.y - axis_y.xyz * d.x;
        float extra = speed * dynamics.y;
        along = size + extra;
        pos -= up * (extra * 0.5);
    } else {
        /* turned by its spin, positive clockwise on screen: from a random angle, or, aligned,
           from its top along its motion across the screen */
        float angle = shape.y * age;
        vec3 base_x = axis_x.xyz;
        vec3 base_y = axis_y.xyz;
        if (dynamics.z > 0.0) {
            if (speed > 0.00001) {
                vec2 d = screen_vel / speed;
                base_y = axis_x.xyz * d.x + axis_y.xyz * d.y;
                base_x = axis_x.xyz * d.y - axis_y.xyz * d.x;
            }
        } else {
            angle += shape.z;
        }
        float c = cos(angle);
        float s = sin(angle);
        right = base_x * c - base_y * s;
        up = base_x * s + base_y * c;
    }
    gl_Position = view_proj * vec4(pos + right * (corner.x * size) + up * (corner.y * along), 1.0);
    /* the flipbook's frame: played once over the life, or looped from a random frame */
    vec4 cell = source;
    if (frames.z > 1.5) {
        float frame = frames.w > 0.0 ? mod(floor(age * frames.w + fract(shape.w * 7.31) * frames.z), frames.z)
                                     : min(floor(t * frames.z), frames.z - 1.0);
        vec2 step = (source.zw - source.xy) / frames.xy;
        cell.xy = source.xy + step * vec2(mod(frame, frames.x), floor(frame / frames.x));
        cell.zw = cell.xy + step;
    }
    uv = vec2(mix(cell.x, cell.z, corner.x + 0.5), mix(cell.y, cell.w, 0.5 - corner.y));
    color = color_at(t) * tint;
    if (lit.x > 0.0) {
        color.rgb *= mix(vec3(1.0), light_at(pos, size), lit.x);
    }
    /* the pulse: the alpha down by up to its depth, on the particle's own phase */
    if (wander_pulse.z > 0.0) {
        color.a *= 1.0 - wander_pulse.w * (0.5 + 0.5 * sin(6.28318530718 * fract(wander_pulse.z * age + axis.w)));
    }
    alpha_mode = counts.z;
}
@end

@fs fs_particle
layout(binding=0) uniform texture2D particle_tex;
layout(binding=0) uniform sampler particle_smp;
in vec2 uv;
in vec4 color;
in float alpha_mode;
out vec4 frag_color;

void main() {
    frag_color = texture(sampler2D(particle_tex, particle_smp), uv) * color;
    if (alpha_mode > 0.0 && frag_color.a < alpha_mode) {
        discard;
    }
    if (alpha_mode != 0.0) {
        frag_color.a = 1.0;
    }
}
@end

@program particle vs_particle fs_particle
