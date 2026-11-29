#pragma once
// What daslang's AOT C++ needs to call the wgf_runtime module (module_runtime.cpp): its
// functions' declarations. The module's aotRequire makes every generated file include this.

#include "daScript/misc/platform.h"
#include "daScript/simulate/simulate.h"

namespace wgf_runtime {

bool is_reload();
void store_int(const char * key, int32_t value);
int32_t load_int(const char * key, int32_t default_value);
void store_float(const char * key, float value);
float load_float(const char * key, float default_value);
void store_string(const char * key, const char * value);
char * load_string(const char * key, const char * default_value, das::Context * context, das::LineInfoArg * at);

} // namespace wgf_runtime
