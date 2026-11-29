"""The daslang binding: libwgf's C API as a daslang module, `require wgf`, written by
tools/gen_binding.py into bindings/daslang/ from the headers' model (tools/headers.py).
Standard library only.

A daslang host compiles bindings/daslang/module_wgf.cpp into itself, beside libwgf's
library, and pulls it in with NEED_MODULE(Module_Wgf) (bindings/daslang/README.md). The
module declares:
  - each exported call, under its C name, bound with addExtern. Its types cross as the
    header spells them where daslang has the same type: numbers, bool, strings
    (`const char *`), pointers to numbers or handles (an array or an out-parameter: a
    script passes `addr(...)`, which is unsafe);
  - each kind of handle (wgf_actor_t, ...), wgf_handle_t, and wgf_color_t as uint, 0 for none;
  - each enum as int: its values as constants under their C names (WGF_KEY_SPACE), and
    a call that takes or gives one through a small wrapper that casts;
  - wgf_vec2_t, wgf_vec3_t and wgf_vec4_t, which calls give by value, as float2, float3 and
    float4, through a wrapper;
  - each #define of a number, and each stock color (WGF_COLOR_RED), as a constant.
A call it can't express (a callback, an untyped pointer) is in SKIPPED, with why. A type
it doesn't know stops it, named.

bindings/daslang/wgf_aot.h defines the wrappers, inline, and includes the public headers: AOT
C++ that daslang generates from a script includes it (the module's aotRequire), and calls each
call by its C name or the wrapper's. module_wgf.cpp names every call, so a program that links
it links all of libwgf; a standalone context, which doesn't register the module, needs only
wgf_aot.h, and so links only the calls the script makes. The module sets daslang's registryFreeAtRuntime when the
daslang it is built against has the flag: it binds no handled types, so a standalone context
needs no module registry for it.
"""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'bindings' / 'daslang'
WIDTH = 120  # tools/check_lines.py: at most 120 columns

# Exported calls the module doesn't bind, and why.
SKIPPED = {
    'wgf_app_run': 'the host runs the loop: it calls wgf_app_run with C callbacks that call the script',
}

# C spellings daslang takes as they are (a new one stops the generator, named)
NUMBERS = {
    'void': 'void', 'bool': 'bool', '_Bool': 'bool', 'float': 'float', 'double': 'double',
    'int': 'int32_t', 'unsigned int': 'uint32_t', 'int32_t': 'int32_t', 'uint32_t': 'uint32_t',
    'int64_t': 'int64_t', 'uint64_t': 'uint64_t', 'int8_t': 'int8_t', 'uint8_t': 'uint8_t',
    'int16_t': 'int16_t', 'uint16_t': 'uint16_t', 'unsigned char': 'uint8_t', 'char': 'char',
}
# what a call gives by value that daslang holds as a vector: (daslang's C++ type, fields)
VECTORS = {
    'wgf_vec2_t': ('das::float2', 'xy'),
    'wgf_vec3_t': ('das::float3', 'xyz'),
    'wgf_vec4_t': ('das::float4', 'xyzw'),
}
# names daslang reserves, which a parameter can't take
KEYWORDS = {
    'array', 'as', 'assume', 'bitfield', 'block', 'bool', 'break', 'capture', 'cast', 'class', 'const',
    'continue', 'def', 'delete', 'double', 'elif', 'else', 'enum', 'expect', 'explicit', 'false', 'finally',
    'float', 'for', 'function', 'generator', 'if', 'implicit', 'in', 'inscope', 'int', 'is', 'iterator',
    'label', 'lambda', 'let', 'module', 'new', 'null', 'operator', 'options', 'override', 'pass', 'private',
    'public', 'range', 'recover', 'reinterpret', 'require', 'return', 'sealed', 'shared', 'static',
    'string', 'struct', 'table', 'template', 'true', 'try', 'tuple', 'type', 'typedecl', 'typeinfo',
    'uint', 'unsafe', 'upcast', 'var', 'variant', 'void', 'while', 'with', 'yield',
}
WRAPPERS = 'wgf_das'  # the namespace of the wrappers (wgf_aot.h)


class DasError(Exception):
    pass


class Types:
    """How each C spelling crosses: as itself, or through a wrapper's cast."""

    def __init__(self, api):
        self.api = api
        self.uints = {'wgf_handle_t'}  # every typedef that ends at a 32-bit unsigned: handles, colors
        for name, (target, _) in api.typedefs.items():
            if target == 'wgf_handle_t' or target in ('uint32_t', 'unsigned int'):
                self.uints.add(name)

    def base(self, spelling):
        """(const, the type without const and stars, stars)"""
        text = spelling.strip()
        const = text.startswith('const ')
        if const:
            text = text[len('const '):]
        stars = text.count('*')
        return const, text.replace('*', '').strip(), stars

    def check(self, spelling, where):
        """A spelling the binding knows, or DasError naming it."""
        const, base, stars = self.base(spelling)
        if base in self.uints or base in NUMBERS or base in self.api.enums:
            if base == 'void' and stars:
                raise DasError(f'{where}: an untyped pointer (`{spelling}`): skip the call with a reason')
            return
        if base in VECTORS and not stars:
            return
        raise DasError(f'{where}: no daslang type for C type `{spelling}`')

    def is_enum(self, spelling):
        const, base, stars = self.base(spelling)
        return base in self.api.enums and not stars

    def is_vector(self, spelling):
        const, base, stars = self.base(spelling)
        return base in VECTORS and not stars

    def wrapped_param(self, spelling):
        """The wrapper's parameter type: int for an enum, else the header's spelling."""
        return 'int32_t' if self.is_enum(spelling) else spelling.strip()

    def wrapped_return(self, spelling):
        if self.is_enum(spelling):
            return 'int32_t'
        if self.is_vector(spelling):
            return VECTORS[self.base(spelling)[1]][0]
        return spelling.strip()


def param_name(name):
    return name + '_' if name in KEYWORDS else name


def wrap(head, items, tail, indent):
    """`head` + items joined by ', ' + `tail`, one item a line past WIDTH columns."""
    line = indent + head + ', '.join(items) + tail
    if len(line) <= WIDTH or not items:
        return line + '\n'
    inner = indent + '    '
    return indent + head + '\n' + ',\n'.join(inner + item for item in items) + tail + '\n'


def needs_wrapper(fn, types):
    return types.is_enum(fn.returns) or types.is_vector(fn.returns) or any(types.is_enum(p.type) for p in fn.params)


def wrapper_text(fn, types):
    """The wrapper, inline in wgf_aot.h. It takes the C call's name in its own namespace, so
    it calls the C one as `::name`."""
    params = [f'{types.wrapped_param(p.type)} {param_name(p.name)}' for p in fn.params]
    args = [f'({p.type.strip()}){param_name(p.name)}' if types.is_enum(p.type) else param_name(p.name)
            for p in fn.params]
    returns = types.wrapped_return(fn.returns)
    if types.is_vector(fn.returns):
        fields = VECTORS[types.base(fn.returns)[1]][1]
        body = (wrap(f'const {fn.returns.strip()} v = ::{fn.name}(', args, ');', '    ') +
                f'    return {returns}({", ".join("v." + c for c in fields)});\n')
    elif types.is_enum(fn.returns):
        body = wrap(f'return (int32_t)::{fn.name}(', args, ');', '    ')
    elif fn.returns.strip() == 'void':
        body = wrap(f'::{fn.name}(', args, ');', '    ')
    else:
        body = wrap(f'return ::{fn.name}(', args, ');', '    ')
    return wrap(f'inline {returns} {fn.name}(', params, ') {', '') + body + '}\n'


def side_effects(fn, types):
    """A call that writes through a pointer it is given changes what the script passed."""
    if any('*' in p.type and not p.type.strip().startswith('const ') for p in fn.params):
        return 'SideEffects::modifyArgumentAndExternal'
    return 'SideEffects::modifyExternal'


def stock_colors(api):
    """WGF_COLOR_RED and the like: the stock colors' #defines, as `wgf_color_get(...)`."""
    for name, (value, header) in api.defines.items():
        value = value.strip()
        if value.startswith('wgf_color_get(') and value.endswith(')'):
            yield name, value


def numbers(api):
    for name, (value, header) in api.defines.items():
        if value.strip().isdigit():
            yield name, value.strip()


def write(api, mark):
    """{path: text} for bindings/daslang/."""
    types = Types(api)
    calls = []
    for fn in api.functions.values():
        if not fn.exported or fn.static or fn.name in SKIPPED:
            continue
        if fn.variadic:
            raise DasError(f'{fn.name}: a variadic call: skip it with a reason')
        types.check(fn.returns, fn.name)
        for p in fn.params:
            types.check(p.type, f'{fn.name}({p.name})')
        calls.append(fn)
    missing = sorted(set(SKIPPED) - {f.name for f in api.functions.values() if f.exported})
    if missing:
        raise DasError(f'SKIPPED names calls the headers don\'t export: {", ".join(missing)}')
    includes = ''.join(f'#include "{Path(h).name}"\n' for h in api.headers)

    aot = [f'// {mark}\n',
           '//\n',
           '// What daslang\'s AOT C++ needs to call the wgf module (tools/dasbinding.py says how it is\n',
           '// made): libwgf\'s headers, and the wrappers of the calls whose types daslang holds\n',
           '// otherwise (an enum as int, a vector given by value as float2/3/4), inline: a program\n',
           '// links only the libwgf calls it makes.\n',
           '#pragma once\n\n',
           '#include "daScript/misc/platform.h"\n',
           '#include "daScript/simulate/simulate.h"\n\n',
           'extern "C" {\n', includes, '}\n\n',
           f'namespace {WRAPPERS} {{\n']
    aot.append('\n'.join(wrapper_text(fn, types) for fn in calls if needs_wrapper(fn, types)))
    aot.append(f'\n}} // namespace {WRAPPERS}\n')

    cpp = [f'// {mark}\n',
           '//\n',
           '// libwgf\'s C API as the daslang module `wgf` (tools/dasbinding.py says how each type\n',
           '// crosses). A host compiles this file and pulls it in with NEED_MODULE(Module_Wgf).\n\n',
           '#include "daScript/daScript.h"\n\n',
           '#include "wgf_aot.h"\n\n',
           'using namespace das;\n\n',
           'namespace {\n\n',
           '// registryFreeAtRuntime, where the daslang this is built against has it: the module binds\n',
           '// no handled types, so a standalone context needs no module registry for it\n',
           'template <typename M>\n',
           'auto set_registry_free(M & m, int) -> decltype(m.registryFreeAtRuntime = true, void()) {\n',
           '    m.registryFreeAtRuntime = true;\n',
           '}\n',
           'template <typename M>\n',
           'void set_registry_free(M &, long) {}\n\n',
           '} // namespace\n\n',
           'class Module_Wgf : public Module {\n',
           'public:\n',
           '    ModuleAotType aotRequire(TextWriter & tw) const override {\n',
           '        tw << "#include \\"wgf_aot.h\\"\\n";\n',
           '        return ModuleAotType::cpp;\n',
           '    }\n\n',
           '    Module_Wgf() : Module("wgf") {\n',
           '        ModuleLibrary lib(this);\n',
           '        lib.addBuiltInModule();\n',
           '        set_registry_free(*this, 0);\n',
           '        constants();\n']
    by_header = {}
    for fn in calls:
        by_header.setdefault(fn.header, []).append(fn)
    parts = []
    for header in api.headers:
        if by_header.get(header):
            parts.append(Path(header).stem)
            cpp.append(f'        bind_{Path(header).stem}(lib);\n')
    cpp.append('    }\n\nprivate:\n')
    # constants: enum values, numeric #defines, stock colors
    cpp.append('    void constants() {\n')
    for name, enum in api.enums.items():
        cpp.append(f'        // {name}\n')
        for value in enum.values:
            cpp.append(f'        addConstant(*this, "{value}", int32_t({value}));\n')
    for name, value in numbers(api):
        cpp.append(f'        addConstant(*this, "{name}", int32_t({name}));\n')
    for name, value in stock_colors(api):
        cpp.append(f'        addConstant(*this, "{name}", uint32_t({name}));\n')
    cpp.append('    }\n')
    for header in api.headers:
        fns = by_header.get(header)
        if not fns:
            continue
        cpp.append(f'\n    // {Path(header).name}\n')
        cpp.append(f'    void bind_{Path(header).stem}(ModuleLibrary & lib) {{\n')
        for fn in fns:
            wrapped = needs_wrapper(fn, types)
            cpp_name = f'{WRAPPERS}::{fn.name}' if wrapped else fn.name
            head = (f'        addExtern<DAS_BIND_FUN({cpp_name})>(*this, lib, "{fn.name}", '
                    f'{side_effects(fn, types)}, "{cpp_name}")')
            if len(head) > WIDTH:  # one argument a line
                head = (f'        addExtern<DAS_BIND_FUN({cpp_name})>(\n'
                        f'            *this, lib, "{fn.name}",\n'
                        f'            {side_effects(fn, types)},\n'
                        f'            "{cpp_name}")')
            if fn.params:
                names = [f'"{param_name(p.name)}"' for p in fn.params]
                cpp.append(head + '\n' + wrap('->args({', names, '});', '            '))
            else:
                cpp.append(head + ';\n')
        cpp.append('    }\n')
    cpp.append('};\n\nREGISTER_MODULE(Module_Wgf);\n')

    readme = [f'<!-- {mark} -->\n',
              '# libwgf for daslang\n\n',
              'libwgf\'s C API as a daslang module: a script writes `require wgf` and calls libwgf by its C names.\n',
              'Written by `tools/gen_binding.py` (`tools/dasbinding.py`) from the headers; don\'t edit it.\n\n',
              '## An app\n\n',
              'An app is its scripts, `main.das` among them, and a `CMakeLists.txt` that includes the host:\n\n',
              '```cmake\ncmake_minimum_required(VERSION 3.16)\nproject(my_app CXX)\n',
              'include(<libwgf>/bindings/daslang/host/wgf_daslang.cmake)\n',
              'wgf_daslang_app(my_app SCRIPTS scripts)\n```\n\n',
              'It builds against a daslang tree (`DASLANG_DIR`) and a staged libwgf (`WGF_OUT`, by default\n',
              'this checkout\'s `out/<platform>/release`). `examples/daslang/hello/` is one. The daslang\n',
              'tree is built from the `patched` branch of github.com/robknopf/daScript: upstream, with a\n',
              'standalone context registering modules only where it needs them, and the web\'s size-built\n',
              'runtimes.\n\n',
              '- **Natively** (`cmake -B build -DDASLANG_DIR=...`): `my_app`, the dev host, compiles the\n',
              '  scripts at start and reloads them as they change, with each one\'s AOT C++ compiled in;\n',
              '  `my_app_release` is the scripts as a standalone context, with no compiler and no `.das` files.\n',
              '- **For the web** (`emcmake cmake -B build-web ...`): `build-web/web/` is the dev page, which\n',
              '  fetches its scripts from `tools/serve_daslang.py` (run from the app\'s folder) and reloads them\n',
              '  as they change; `build-web/web-release/` is the standalone context, linked with daslang\'s\n',
              '  runtime alone, built for size in bitcode and link-time optimized with libwgf (daslang\'s\n',
              '  web build makes it: its target `libDaScript_runtime_small_lto`).\n\n',
              '`main.das` exports what the host calls (`[export] def`): `configure()` before the window opens,\n',
              '`init()` once it has (again after each reload), `tick()` at the fixed rate, `frame()` every\n',
              'frame (the one it must have), `shutdown()` at the end, and `before_reload()` on the old\n',
              'script before a reload replaces it.\n\n',
              '`require wgf_runtime` gives a script what the host adds: `is_reload()`, and\n',
              '`runtime_store_int/float/string(key, value)` and `runtime_load_*(key, default)`, values the\n',
              'host keeps across a reload. The host is `host/`; libwgf owns the loop, so the host calls\n',
              '`wgf_app_run` with C callbacks that call the script, and the module doesn\'t bind it.\n\n',
              '## A host of your own\n\n',
              'A daslang host compiles `module_wgf.cpp` into itself, with this folder and a staged variant\'s\n',
              '`include/` on its include path, links libwgf, and pulls the module in before\n',
              '`Module::Initialize()`:\n\n',
              '```cpp\nNEED_ALL_DEFAULT_MODULES;\nNEED_MODULE(Module_Wgf);\nModule::Initialize();\n```\n\n',
              '## How the types cross\n\n',
              '- **Handles** (`wgf_actor_t`, ...), `wgf_handle_t` and `wgf_color_t`: `uint`, 0 for none.\n',
              '- **Enums:** `int`. Each value is a constant under its C name: `wgf_keyboard_is_pressed(WGF_KEY_SPACE)`.\n',
              '- **`wgf_vec2_t`, `wgf_vec3_t`, `wgf_vec4_t`** given by value: `float2`, `float3`, `float4`.\n',
              '- **Strings:** `string`. A string a call gives is libwgf\'s: copy it to keep it past the next call.\n',
              '- **Pointers** (arrays, out-parameters): `float?`, `int?`, `uint?`, `uint8?`; a script passes\n',
              '  `addr(...)`, which is unsafe.\n',
              '- **Constants:** each enum value, numeric `#define`, and stock color (`WGF_COLOR_RED`).\n\n',
              '## AOT and standalone contexts\n\n',
              '`wgf_aot.h` is what daslang\'s generated C++ includes to call the module (its `aotRequire`),\n',
              'with the wrappers inline. `module_wgf.cpp` names every call, so a program that links it links\n',
              'all of libwgf; a standalone context needs only `wgf_aot.h`, and links only the calls it makes.\n',
              'The module binds no handled types; on a daslang with the `registryFreeAtRuntime` module flag\n',
              'it sets it, so a standalone context registers no modules for it.\n\n',
              '## Not bound\n\n']
    readme += [f'- `{name}`: {why}.\n' for name, why in sorted(SKIPPED.items())]
    readme.append(f'\n{len(calls)} calls bound.\n')
    return {
        OUT / 'module_wgf.cpp': ''.join(cpp),
        OUT / 'wgf_aot.h': ''.join(aot),
        OUT / 'README.md': ''.join(readme),
    }


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the other tools import: there is nothing to run.').parse_args()
    raise SystemExit('dasbinding.py: a module the other tools import: there is nothing to run')
