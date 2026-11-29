// The daslang release host: the app's scripts as a standalone daslang context, generated C++
// built by `<app>_aotgen --tool <daslang>/utils/aot/main.das -ctx scripts/main.das <dir>`
// (bindings/daslang/host/wgf_daslang.cmake).
// Nothing is compiled at run time: no .das files, no daslang tree and no compiler in the
// binary, and so no hot reload (an edit needs a rebuild).
//
// The script contract is the dev host's (host/main.cpp): configure() before the window
// opens, then init / tick / frame / shutdown from libwgf's callbacks. The generated class
// has a method for each one the script defines; the optional ones are found at compile time.

#include "main.das.h"   // generated: das::ctx_main::Standalone

extern "C" {
#include "wgf_app.h"
}

#include <cstdio>
#include <memory>
#include <type_traits>
#include <utility>

namespace {

using Script = das::ctx_main::Standalone;

#define WGF_DASLANG_HAS(method)                                                                   \
    template <typename T, typename = void> struct has_##method : std::false_type {};          \
    template <typename T>                                                                      \
    struct has_##method<T, std::void_t<decltype(std::declval<T &>().method())>> : std::true_type {};
WGF_DASLANG_HAS(configure)
WGF_DASLANG_HAS(init)
WGF_DASLANG_HAS(tick)
WGF_DASLANG_HAS(frame)
WGF_DASLANG_HAS(shutdown)
#undef WGF_DASLANG_HAS

static_assert(has_frame<Script>::value, "scripts/main.das needs an [export] def frame()");

std::unique_ptr<Script> g_ctx;
bool g_broken = false;   // a script exception stops the calls, as in the dev host

template <typename F>
void call(F && fn, const char * what) {
    if (!g_ctx || g_broken) return;
    fn(*g_ctx);
    if (auto ex = g_ctx->getException()) {
        printf("daslang host: exception in %s(): %s\n", what, ex);
        fflush(stdout);
        g_broken = true;
    }
}

void on_init(void *) {
    if constexpr (has_init<Script>::value) call([](auto & c) { c.init(); }, "init");
}
void on_tick(void *) {
    if constexpr (has_tick<Script>::value) call([](auto & c) { c.tick(); }, "tick");
}
void on_frame(void *) {
    call([](auto & c) { c.frame(); }, "frame");
}
void on_shutdown(void *) {
    if constexpr (has_shutdown<Script>::value) call([](auto & c) { c.shutdown(); }, "shutdown");
}

} // namespace

int main() {
    g_ctx = std::make_unique<Script>();   // runs the script's global initializers
    if (auto ex = g_ctx->getException()) {
        printf("daslang host: script initialization failed: %s\n", ex);
        return 1;
    }
    if constexpr (has_configure<Script>::value) call([](auto & c) { c.configure(); }, "configure");
    wgf_app_run(on_init, has_tick<Script>::value ? on_tick : nullptr, on_frame,
                has_shutdown<Script>::value ? on_shutdown : nullptr, nullptr);
#ifndef __EMSCRIPTEN__
    g_ctx.reset();
#endif
    // on the web wgf_app_run returned at once and the browser runs the frames: the
    // context lives on (libwgf holds the runtime alive)
    return 0;
}
