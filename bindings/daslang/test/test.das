options gen2

// The daslang binding's test (tools/check_binding.py, step daslang): each way a type crosses,
// through calls that need no window. main() prints the verdict and gives true on PASS.

require wgf

var failures : int

def check(ok : bool; what : string) {
    if (!ok) {
        print("daslang binding test: FAIL {what}\n")
        failures++
    }
}

[export]
def main() : bool {
    // an enum value and a stock color, both constants: an enum crosses as int, a color as uint
    check(wgf_color_get(WGF_COLOR_STOCK_RED) == WGF_COLOR_RED, "the stock red is WGF_COLOR_RED")
    check(wgf_color_get_red(wgf_color_make(12, 34, 56, 255)) == 12, "a color's red")

    // a vector given by value: float2
    let cs = wgf_trig_cos_sin(0.0)
    check(cs.x == 1.0 && cs.y == 0.0, "cos and sin of 0 are (1, 0)")

    // an array the call reads (const float *), passed by address: x and y in turn, 8 floats
    var square = fixed_array(0.0, 0.0, 2.0, 0.0, 2.0, 2.0, 0.0, 2.0)
    check(wgf_collide2d_point_in_polygon(1.0, 1.0, unsafe(addr(square[0])), 8), "a point inside a square")
    check(!wgf_collide2d_point_in_polygon(3.0, 1.0, unsafe(addr(square[0])), 8), "a point outside it")

    // an out-parameter (float *): the call writes it
    var hit = fixed_array(0.0, 0.0, 0.0, 0.0)
    check(wgf_collide2d_rect_rect(0.0, 0.0, 2.0, 2.0, 1.0, 0.0, 2.0, 2.0, unsafe(addr(hit[0])), 4),
          "two overlapping rectangles")

    // a handle: uint, 0 for none
    let random = wgf_random_create(42)
    check(random != 0u, "a generator is made")
    check(wgf_random_get_generator_seed(random) == 42, "its seed is the one it was made with")
    wgf_random_destroy(random)

    if (failures == 0) {
        print("daslang binding test: PASS\n")
    }
    return failures == 0
}
