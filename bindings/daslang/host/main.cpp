// The daslang host (the dev one): libwgf owns the main loop (wgf_app_run), daslang runs the
// app. bindings/daslang/host/wgf_daslang.cmake builds it for an app (wgf_daslang_app).
//
// The four libwgf callbacks call the script's [export] functions:
//   configure()  before the window opens (optional) - title, size, flags
//   init()       once the window is up; again after every reload, with is_reload() true
//   tick()       at libwgf's fixed rate (optional)
//   frame()      every frame, between gfx begin/end
//   shutdown()   when the app quits (optional)
//   before_reload()  on the old script, just before it is replaced (optional)
//
// Hot reload: twice a second (between frames) the host checks the mtime of every .das
// under the script's folder. On a change it compiles the script into a fresh context;
// if that works the old context is dropped and the new one takes over, otherwise the
// old one keeps running and the errors are printed. libwgf's own state (window,
// resources, worlds) lives in C behind handles and is untouched by a reload; script
// globals are not, so carry values across with live_store_* / live_load_*.

#include "daScript/daScript.h"

extern "C" {
#include "wgf_app.h"
#include "wgf_loop.h"
}

#include "runtime_state.h"

// --aot / --tool (build-time generators): natively, and in the web build's node generator
// (WGF_DASLANG_NODE_TOOLS), which makes the web's C++ with the wasm32 layouts it runs with
#if !defined(__EMSCRIPTEN__) || defined(WGF_DASLANG_NODE_TOOLS)
#define WGF_DASLANG_TOOLS 1
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#define WGF_DASLANG_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define WGF_DASLANG_EXPORT
#endif

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>

using namespace das;
namespace fs = std::filesystem;

DECLARE_MODULE(Module_Wgf);
DECLARE_MODULE(Module_WgfRuntime);

namespace {

struct Script {
    ProgramPtr program;
    std::unique_ptr<Context> ctx;
    SimFunction * configure = nullptr;
    SimFunction * init = nullptr;
    SimFunction * tick = nullptr;
    SimFunction * frame = nullptr;
    SimFunction * shutdown = nullptr;
    SimFunction * before_reload = nullptr;
    bool broken = false;        // threw; stop calling it until the next good reload
};

std::string g_script_path;
std::unique_ptr<Script> g_script;
fs::file_time_type g_stamp;
double g_next_check = 0.0;

void print_errors(const ProgramPtr & program, TextPrinter & tout) {
    for (auto & err : program->errors) {
        tout << reportError(err.at, err.what, err.extra, err.fixme, err.cerr);
    }
}

// The policies scripts are compiled with. With AOT built in (WGF_DASLANG_AOT), simulate links
// each function to its generated C++ by semantic hash; a function edited since the C++ was
// generated (and every caller of it) misses, and runs interpreted instead, which is what
// keeps hot reload working. Settings that feed the hash must match the generator's
// (aot_generate below): tune_frozen does.
CodeOfPolicies script_policies() {
    CodeOfPolicies p;
    p.tune_frozen = true;
#ifdef WGF_DASLANG_AOT
    p.aot = true;
    p.fail_on_no_aot = false;
#endif
    return p;
}

// counts the script's functions that run as AOT C++ (SimFunction::aot), for the log
void report_aot(Context & ctx, const char * when) {
#ifdef WGF_DASLANG_AOT
    int total = 0, native = 0;
    for (int i = 0; i != ctx.getTotalFunctions(); ++i) {
        if (auto fn = ctx.getFunction(i)) {
            ++total;
            if (fn->aot) ++native;
        }
    }
    printf("daslang host: %s: %d of %d functions AOT\n", when, native, total);
    fflush(stdout);
#else
    (void)ctx; (void)when;
#endif
}

std::unique_ptr<Script> compile_script() {
    TextPrinter tout;
    ModuleGroup group;
    auto access = make_smart<FsFileAccess>();
    auto s = std::make_unique<Script>();
    s->program = compileDaScript(g_script_path, access, tout, group, script_policies());
    if (s->program->failed()) {
        tout << "daslang host: compile failed: " << g_script_path << "\n";
        print_errors(s->program, tout);
        return nullptr;
    }
    s->ctx = std::make_unique<Context>(s->program->getContextStackSize());
    if (!simulateProgram(s->program, *s->ctx, tout)) {
        tout << "daslang host: simulate failed: " << g_script_path << "\n";
        print_errors(s->program, tout);
        return nullptr;
    }
    s->configure = s->ctx->findFunction("configure");
    s->init = s->ctx->findFunction("init");
    s->tick = s->ctx->findFunction("tick");
    s->frame = s->ctx->findFunction("frame");
    s->shutdown = s->ctx->findFunction("shutdown");
    s->before_reload = s->ctx->findFunction("before_reload");
    if (!s->frame) {
        tout << "daslang host: " << g_script_path << " has no [export] def frame()\n";
        return nullptr;
    }
    report_aot(*s->ctx, "compiled");
    return s;
}

void call(Script * s, SimFunction * fn, const char * what) {
    if (!s || !fn || s->broken) return;
    s->ctx->evalWithCatch(fn, nullptr);
    if (auto ex = s->ctx->getException()) {
        printf("daslang host: exception in %s(): %s\n", what, ex);
        fflush(stdout);
        s->broken = true;
    }
}

// newest mtime of any .das under the script's folder
fs::file_time_type scripts_stamp() {
    auto newest = fs::file_time_type::min();   // libstdc++'s file clock epoch is 2174: today is negative
    std::error_code ec;
    fs::path dir = fs::path(g_script_path).parent_path();
    const fs::recursive_directory_iterator end;
    for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec) && it->path().extension() == ".das") {
            auto t = it->last_write_time(ec);
            if (!ec && t > newest) newest = t;
        }
    }
    return newest;
}

bool g_reload_requested = false;

void maybe_reload() {
    if (!g_reload_requested) {
#ifdef __EMSCRIPTEN__
        return;         // the page asks (wgf_daslang_request_reload) after writing new scripts
#else
        double now = wgf_loop_get_time();
        if (now < g_next_check) return;
        g_next_check = now + 0.5;
        auto stamp = scripts_stamp();
        if (stamp == g_stamp) return;
        g_stamp = stamp;
#endif
    }
    g_reload_requested = false;
    auto t0 = std::chrono::steady_clock::now();
    auto fresh = compile_script();
    if (!fresh) {
        printf("daslang host: reload failed, keeping the running script\n");
        fflush(stdout);
        return;
    }
    call(g_script.get(), g_script ? g_script->before_reload : nullptr, "before_reload");
    g_script = std::move(fresh);
    wgf_runtime::state().reloading = true;
    call(g_script.get(), g_script->init, "init");
    wgf_runtime::state().reloading = false;
    auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    printf("daslang host: reloaded in %.0f ms\n", ms);
    fflush(stdout);
}

void on_init(void *) { call(g_script.get(), g_script->init, "init"); }
void on_tick(void *) { call(g_script.get(), g_script->tick, "tick"); }
void on_frame(void *) {
#if !defined(__EMSCRIPTEN__) || defined(WGF_DASLANG_WEB_HOT)
    maybe_reload();     // on the web, host/web_hot.js writes changed scripts into /scripts
#endif
    call(g_script.get(), g_script->frame, "frame");
}

void teardown() {
    g_script.reset();
    Module::Shutdown();
}

void on_shutdown(void *) {
    call(g_script.get(), g_script->shutdown, "shutdown");
#ifdef __EMSCRIPTEN__
    teardown();         // on the web main has long returned; this is the last callback
#endif
}

} // namespace

#ifdef WGF_DASLANG_TOOLS
// <host> --aot [--lib] <in.das> <out.cpp>: writes the C++ for a script, as `daslang -aot`
// does (utils/daslang/main.cpp, aot_compile), but in this binary, where the wgf module
// exists. --lib is for a module a script requires (daslang's -aotlib): its functions,
// rather than a program's.
int aot_generate(const char * in, const char * out, bool lib) {
    TextPrinter tout;
    auto access = make_smart<FsFileAccess>();
    ModuleGroup group;
    CodeOfPolicies gen;
    gen.version_2_syntax = true;
    gen.aot_module = true;
    gen.tune_frozen = true;
    auto program = compileDaScript(getDasRoot() + "/daslib/aot_cpp.das", access, tout, group, gen);
    if (!program || program->failed()) {
        tout << "daslang host: can't compile daslib/aot_cpp.das\n";
        if (program) print_errors(program, tout);
        return 1;
    }
    Context ctx(program->getContextStackSize());
    if (!simulateProgram(program, ctx, tout)) {
        print_errors(program, tout);
        return 1;
    }
    bool unique = false;
    auto aot = ctx.findFunction("aot", unique);
    if (!aot) {
        tout << "daslang host: daslib/aot_cpp.das has no aot()\n";
        return 1;
    }
    CodeOfPolicies cop = script_policies();  // what the script is compiled with at run time...
    cop.aot = false;                         // ...except that this compile makes the C++
    cop.aot_module = true;
    cop.aot_lib = lib;
    cop.fail_on_lack_of_aot_export = true;
    string input = fs::absolute(in).string(); // spelled as the host spells it at run time
    vec4f args[4];
    args[0] = cast<char *>::from((char *)input.c_str());
    args[1] = cast<bool>::from(false);        // paranoid validation
    args[2] = cast<bool>::from(false);        // cross platform: this box's sizes
    args[3] = cast<CodeOfPolicies *>::from(&cop);
    vec4f ret = ctx.evalWithCatch(aot, args);
    if (auto ex = ctx.getException()) {
        tout << "daslang host: aot exception: " << ex << " at " << ctx.exceptionAt.describe() << "\n";
        return 1;
    }
    const char * cpp = cast<char *>::to(ret);
    if (!cpp || !cpp[0]) {
        tout << "daslang host: aot produced nothing for " << input << "\n";
        return 1;
    }
    std::error_code ec;
    fs::create_directories(fs::path(out).parent_path(), ec);
    FILE * f = fopen(out, "wb");
    if (!f || fwrite(cpp, 1, strlen(cpp), f) != strlen(cpp)) {
        tout << "daslang host: can't write " << out << "\n";
        if (f) fclose(f);
        return 1;
    }
    fclose(f);
    return 0;
}
#endif

#ifdef WGF_DASLANG_TOOLS
// <host> --tool <script.das> [args...]: runs a daslang tool script's main() in this
// binary, where the wgf module exists, with its command line visible to it. The build runs
// daslang's own AOT driver this way (utils/aot/main.das -ctx, for the standalone build).
int run_tool(const char * script) {
    TextPrinter tout;
    auto access = make_smart<FsFileAccess>();
    ModuleGroup group;
    auto program = compileDaScript(script, access, tout, group);
    if (!program || program->failed()) {
        tout << "daslang host: can't compile " << script << "\n";
        if (program) print_errors(program, tout);
        return 1;
    }
    Context ctx(program->getContextStackSize());
    if (!simulateProgram(program, ctx, tout)) {
        print_errors(program, tout);
        return 1;
    }
    auto fn = ctx.findFunction("main");
    if (!fn) {
        tout << "daslang host: " << script << " has no main()\n";
        return 1;
    }
    vec4f ret = ctx.evalWithCatch(fn, nullptr);
    if (auto ex = ctx.getException()) {
        tout << "daslang host: exception in " << script << ": " << ex << "\n";
        return 1;
    }
    const bool gives_int = fn->debugInfo && fn->debugInfo->result && fn->debugInfo->result->type == Type::tInt;
    return gives_int ? cast<int32_t>::to(ret) : 0;
}
#endif

// Called from the page (host/web_hot.js) once changed scripts are in /scripts: the next
// frame recompiles. Natively it works too, though the file watch makes it unnecessary.
extern "C" WGF_DASLANG_EXPORT void wgf_daslang_request_reload() {
    g_reload_requested = true;
}

int main(int argc, char * argv[]) {
#ifdef WGF_DASLANG_TOOLS
    if (argc > 2 && strcmp(argv[1], "--tool") == 0) {
        setDasRoot(WGF_DASLANG_DIR);
        setCommandLineArguments(argc, argv);
        NEED_ALL_DEFAULT_MODULES;
        NEED_MODULE(Module_Wgf);
        NEED_MODULE(Module_WgfRuntime);
        Module::Initialize();
        int rc = run_tool(argv[2]);
        Module::Shutdown();
        return rc;
    }
    if (argc > 1 && strcmp(argv[1], "--aot") == 0) {
        bool lib = argc > 2 && strcmp(argv[2], "--lib") == 0;
        if (argc != (lib ? 5 : 4)) {
            fprintf(stderr, "usage: %s --aot [--lib] <in.das> <out.cpp>\n", argv[0]);
            return 2;
        }
        setDasRoot(WGF_DASLANG_DIR);
        NEED_ALL_DEFAULT_MODULES;
        NEED_MODULE(Module_Wgf);
        NEED_MODULE(Module_WgfRuntime);
        Module::Initialize();
        int rc = aot_generate(argv[lib ? 3 : 2], argv[lib ? 4 : 3], lib);
        Module::Shutdown();
        return rc;
    }
#endif
#ifdef __EMSCRIPTEN__
    // the scripts are embedded at /scripts (--embed-file); there is no daslib on the web
    // filesystem, so a script may only require builtin modules (and wgf)
    g_script_path = argc > 1 ? argv[1] : "/scripts/main.das";
    setDasRoot("/");
#else
    g_script_path = argc > 1 ? argv[1] : WGF_DASLANG_SCRIPT;  // the app's main.das (CMake)
    g_script_path = fs::absolute(g_script_path).string();
    setDasRoot(WGF_DASLANG_DIR);
#endif
    NEED_ALL_DEFAULT_MODULES;
    NEED_MODULE(Module_Wgf);
    NEED_MODULE(Module_WgfRuntime);
    Module::Initialize();

    g_stamp = scripts_stamp();
    g_script = compile_script();
    if (!g_script) {
        Module::Shutdown();
        return 1;
    }
    call(g_script.get(), g_script->configure, "configure");
    wgf_app_run(on_init, on_tick, on_frame, on_shutdown, nullptr);
#ifdef __EMSCRIPTEN__
    // wgf_app_run returned at once: the browser runs the frames, and libwgf holds the
    // runtime alive (emscripten_runtime_keepalive_push), so the script must outlive main
    return 0;
#else
    teardown();
    return 0;
#endif
}
