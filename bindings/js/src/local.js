// The calls the JS binding works itself rather than crossing into the host (LOCAL in
// tools/jsbinding.py): arithmetic on their arguments alone, which a crossing into wasm
// costs more than, for any application on this binding, worked here to the same
// bits C produces: the colors' (libwgf/gfx/src/color/wgf_gfx_color.c). Each step rounds where C's does: to a 32-bit float after every
// float operation (Math.fround: a double operation on floats, then rounded, is the float
// operation's result), and nowhere else. tools/gen_binding.py places each block where its call
// goes in wgf.js, and a release copy retains a group's helpers only with a call of its group;
// the binding's test (bindings/js/tests/local.mjs) checks every one against the host's C.

// wgf: local color
const LOCAL_STOCK = [
    0x00000000, 0xFFFFFFFF, 0x000000FF, 0xC8C8C8FF, 0x828282FF, 0x505050FF, 0xFFFF00FF, 0xFFCB00FF, 0xFFA100FF,
    0xFF6DC2FF, 0xE62937FF, 0xBE212DFF, 0x00E430FF, 0x009E2FFF, 0x00752CFF, 0x66BFFFFF, 0x0079F1FF, 0x0052ACFF,
    0xC87AFFFF, 0x873CBEFF, 0x701F7EFF, 0xD3B083FF, 0x7F6A4FFF, 0x4C3F2FFF, 0xFF00FFFF, 0xF5F5F5FF,
];

function localComponent(v) {
    v |= 0;
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

// 0..1 to 0..255, clamped and rounded to the nearest step, in C's float arithmetic.
function localComponentFloat(v) {
    const scaled = Math.fround(Math.fround(Math.fround(v) * 255) + 0.5);
    return Math.trunc(scaled < 0 ? 0 : scaled > 255 ? 255 : scaled);
}

// wgf: call wgf_color_get
export function wgf_color_get(stock) {
    return stock >= 0 && stock < LOCAL_STOCK.length ? LOCAL_STOCK[stock | 0] : 0;
}

// wgf: call wgf_color_make
export function wgf_color_make(r, g, b, a) {
    return ((localComponent(r) << 24) | (localComponent(g) << 16) | (localComponent(b) << 8) | localComponent(a)) >>> 0;
}

// wgf: call wgf_color_make_float
export function wgf_color_make_float(r, g, b, a) {
    return ((localComponentFloat(r) << 24) | (localComponentFloat(g) << 16) | (localComponentFloat(b) << 8)
        | localComponentFloat(a)) >>> 0;
}

// wgf: call wgf_color_with_alpha
export function wgf_color_with_alpha(color, a) {
    return ((color & 0xFFFFFF00) | localComponent(a)) >>> 0;
}

// wgf: call wgf_color_get_red
export function wgf_color_get_red(color) {
    return (color >>> 24) & 0xFF;
}

// wgf: call wgf_color_get_green
export function wgf_color_get_green(color) {
    return (color >>> 16) & 0xFF;
}

// wgf: call wgf_color_get_blue
export function wgf_color_get_blue(color) {
    return (color >>> 8) & 0xFF;
}

// wgf: call wgf_color_get_alpha
export function wgf_color_get_alpha(color) {
    return color & 0xFF;
}

// wgf: call wgf_color_lerp
export function wgf_color_lerp(from, to, t) {
    const t32 = Math.fround(t);
    const k = t32 < 0 ? 0 : t32 > 1 ? 1 : t32;
    let out = 0;
    for (let shift = 24; shift >= 0; shift -= 8) {
        const a = (from >>> shift) & 0xFF, b = (to >>> shift) & 0xFF;
        const step = Math.fround(Math.fround(b - a) * k);
        out |= (Math.trunc(Math.fround(Math.fround(a + step) + 0.5)) & 0xFF) << shift;
    }
    return out >>> 0;
}
