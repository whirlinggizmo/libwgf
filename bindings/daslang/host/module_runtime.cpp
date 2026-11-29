// The wgf_runtime daslang module: what the daslang host gives a script beside libwgf's own
// calls (the wgf module). A script writes `require wgf_runtime` to keep values across a hot
// reload: it stores them in before_reload, and loads them in init when is_reload() is true.

#include "daScript/daScript.h"

#include "runtime_aot.h"
#include "runtime_state.h"

using namespace das;

// declared in runtime_aot.h: AOT C++ calls them by these names
namespace wgf_runtime {

bool is_reload() {
    return state().reloading;
}

void store_int(const char * key, int32_t value) {
    state().ints[key ? key : ""] = value;
}

int32_t load_int(const char * key, int32_t default_value) {
    auto & m = state().ints;
    auto it = m.find(key ? key : "");
    return it == m.end() ? default_value : it->second;
}

void store_float(const char * key, float value) {
    state().floats[key ? key : ""] = value;
}

float load_float(const char * key, float default_value) {
    auto & m = state().floats;
    auto it = m.find(key ? key : "");
    return it == m.end() ? default_value : it->second;
}

void store_string(const char * key, const char * value) {
    state().strings[key ? key : ""] = value ? value : "";
}

char * load_string(const char * key, const char * default_value, Context * context, LineInfoArg * at) {
    auto & m = state().strings;
    auto it = m.find(key ? key : "");
    const char * s = it == m.end() ? default_value : it->second.c_str();
    return context->allocateString(string(s ? s : ""), at);  // copied into the script's heap
}

} // namespace wgf_runtime

namespace {

// registryFreeAtRuntime, where the daslang this is built against has it: the module binds no
// handled types, so a standalone context needs no module registry for it
template <typename M>
auto set_registry_free(M & m, int) -> decltype(m.registryFreeAtRuntime = true, void()) {
    m.registryFreeAtRuntime = true;
}
template <typename M>
void set_registry_free(M &, long) {}

} // namespace

class Module_WgfRuntime : public Module {
public:
    ModuleAotType aotRequire(TextWriter & tw) const override {
        tw << "#include \"runtime_aot.h\"\n";
        return ModuleAotType::cpp;
    }

    Module_WgfRuntime() : Module("wgf_runtime") {
        ModuleLibrary lib(this);
        lib.addBuiltInModule();
        set_registry_free(*this, 0);
        addExtern<DAS_BIND_FUN(wgf_runtime::is_reload)>(*this, lib, "is_reload",
            SideEffects::accessExternal, "wgf_runtime::is_reload");
        addExtern<DAS_BIND_FUN(wgf_runtime::store_int)>(*this, lib, "runtime_store_int",
            SideEffects::modifyExternal, "wgf_runtime::store_int")->args({"key", "value"});
        addExtern<DAS_BIND_FUN(wgf_runtime::load_int)>(*this, lib, "runtime_load_int",
            SideEffects::accessExternal, "wgf_runtime::load_int")->args({"key", "default_value"});
        addExtern<DAS_BIND_FUN(wgf_runtime::store_float)>(*this, lib, "runtime_store_float",
            SideEffects::modifyExternal, "wgf_runtime::store_float")->args({"key", "value"});
        addExtern<DAS_BIND_FUN(wgf_runtime::load_float)>(*this, lib, "runtime_load_float",
            SideEffects::accessExternal, "wgf_runtime::load_float")->args({"key", "default_value"});
        addExtern<DAS_BIND_FUN(wgf_runtime::store_string)>(*this, lib, "runtime_store_string",
            SideEffects::modifyExternal, "wgf_runtime::store_string")->args({"key", "value"});
        addExtern<DAS_BIND_FUN(wgf_runtime::load_string)>(*this, lib, "runtime_load_string",
            SideEffects::accessExternal, "wgf_runtime::load_string")
            ->args({"key", "default_value", "context", "at"});
    }
};

REGISTER_MODULE(Module_WgfRuntime);
