#pragma once
// What the daslang host keeps across a script reload: the values a script stores through the
// wgf_runtime module (runtime_store_* / runtime_load_*), and whether init is a reload's.

#include <map>
#include <string>

namespace wgf_runtime {

struct State {
    bool reloading = false;  // true while the new script's init runs after a reload
    std::map<std::string, int> ints;
    std::map<std::string, float> floats;
    std::map<std::string, std::string> strings;
};

inline State & state() {
    static State the_state;
    return the_state;
}

} // namespace wgf_runtime
