options gen2

require wgf
require wgf_runtime
require math
require strings


// libwgf's app-hello in daslang. Edit and save while it runs: it reloads.



var typed : string

[export]
def configure() {
    wgf_window_set_title("libwgf hello (daslang)")
    wgf_window_set_size(800, 600)
    wgf_window_set_flags(WGF_WINDOW_FLAG_MSAA)
}

[export]
def init() {
    wgf_render_set_clear_color(WGF_COLOR_RAYWHITE)
    wgf_debug_show_fps(0u, 40.0, 12.0, 16.0, wgf_color_make(0, 255, 0, 255))
    typed = is_reload() ? runtime_load_string("typed", "") : ""
}

[export]
def before_reload() {
    runtime_store_string("typed", typed)
}


[export]
def frame() {
    if (wgf_app_can_quit() && wgf_keyboard_is_pressed(WGF_KEY_ESCAPE)) {
        wgf_app_quit()
    }
    if (wgf_keyboard_is_pressed(WGF_KEY_BACKSPACE) && length(typed) > 0) {
        typed = slice(typed, 0, length(typed) - 1)
    }
    let chars = wgf_input_get_chars()
    if (length(typed) + length(chars) < 64) {
        typed = "{typed}{chars}"     // a new heap string; chars points into libwgf
    }

    let mouse = wgf_mouse_get_position()
    let t = float(wgf_loop_get_time())

    wgf_draw_rectangle(40.0, 40.0, 200.0, 120.0, WGF_COLOR_SKYBLUE)
    wgf_draw_rectangle_lines(40.0, 40.0, 200.0, 120.0, 1.0, WGF_COLOR_DARKBLUE)
    wgf_draw_line(40.0, 200.0, 240.0, 320.0, 1.0, WGF_COLOR_RED)
    wgf_draw_triangle(320.0, 60.0, 280.0, 180.0, 360.0, 180.0, WGF_COLOR_GOLD)
    wgf_draw_circle(440.0, 120.0, 60.0 + 10.0 * sin(t * 2.0), WGF_COLOR_PURPLE)
    wgf_draw_circle_lines(440.0, 120.0, 60.0, 1.0, WGF_COLOR_BLACK)
    wgf_draw_circle(mouse.x, mouse.y, 8.0, WGF_COLOR_MAROON)

    wgf_draw_text(0u, "libwgf + daslang", 40.0, 360.0, 32.0, WGF_COLOR_DARKGRAY)
    wgf_draw_text(0u, length(typed) > 0 ? typed : "type something", 40.0, 410.0, 16.0,
                  length(typed) > 0 ? WGF_COLOR_DARKBLUE : WGF_COLOR_GRAY)
    wgf_draw_text(0u, "press Esc to quit - edit scripts/main.das to reload", 40.0, 440.0, 16.0, WGF_COLOR_GRAY)
}

[export]
def main() {
    print("run this with the daslang host (bindings/daslang/README.md), not daslang\n")
}
