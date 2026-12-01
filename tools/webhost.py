"""Linking libwgf's web host: libwgf for the web with no main, exporting its calls, as
tools/build_host.py and tools/stage_variant.py build it, with the JS binding (wgf.js) every
JS program reaches it through beside it. Standard library only."""
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import examples  # noqa: E402
import jsbinding  # noqa: E402
import variants  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
FULL = ROOT / 'hosts' / 'web' / 'exports.json'

# A release host's optimization, and whether Closure minifies its JS (docs/HISTORY.md,
# "The web host's release flags"): measured on Asteroids' trimmed host.
OPTIMIZE = '-O2'
CLOSURE = True
EXTRA = []  # more link flags, for an audit (--profiling-funcs, -Wl,--Map)

# What the JS binding reaches in the module besides the calls: never trimmed.
RUNTIME = jsbinding.RUNTIME


def emcc():
    """Emscripten's emcc, found as the build finds it: through $EMSDK, else on PATH."""
    if os.environ.get('EMSDK'):
        for name in ('emcc', 'emcc.bat'):
            candidate = Path(os.environ['EMSDK']) / 'upstream' / 'emscripten' / name
            if candidate.exists():
                return str(candidate)
    found = shutil.which('emcc') or shutil.which('emcc.bat')
    if not found:
        raise RuntimeError('the web host needs Emscripten: no EMSDK, and no emcc on PATH')
    return found


def build(variant, exports_file=None, out=None, stage=True, constants=True, typed_used=None, behaviors=False):
    """Link the host, the JS binding beside it (bindings/js/wgf.js: whole for the full
    host, else trimmed to the same calls, with its enums when `constants`), and the typed
    layer (wgf-typed.js: whole, or trimmed to the members `typed_used` names); the
    directory they are in. A trimmed binding keeps the Behavior class with `behaviors`."""
    if not variants.is_web(variant):
        raise RuntimeError(f'{variant} is not a web variant')
    if stage:
        examples.prepare(variant)
    staged = variants.lib(variant)
    archive = staged / 'libwgf.a'
    if not archive.exists():
        raise RuntimeError(f'no staged libwgf in {staged}: run tools/stage_variant.py {variant}')
    whole = (jsbinding.BINDING / 'wgf.js').read_text(encoding='utf-8')
    listed = json.loads(Path(exports_file or FULL).read_text(encoding='utf-8'))['exports']
    if exports_file is not None:  # with the host calls the listed calls' binding makes (FRICTION.md, racer part 8)
        listed = jsbinding.host_calls(whole, listed)
    linked = listed if exports_file is None else jsbinding.local_exports(listed)  # the full host keeps every call's C
    exports = sorted(set(linked) | set(jsbinding.LIBRARY) | set(jsbinding.RUN_CALLS))
    out = Path(out) if out else Path(variants.work(variant)) / 'host-out'
    out.mkdir(parents=True, exist_ok=True)
    work = Path(variants.work(variant)) / 'host'
    work.mkdir(parents=True, exist_ok=True)
    (work / 'exports.txt').write_text('\n'.join(exports) + '\n', encoding='utf-8')
    headless = variants.is_headless(variant)
    release = variants.cache_variable(variant, 'CMAKE_BUILD_TYPE') == 'Release'
    # C++'s runtime, linked only for a host with physics in it (Jolt): em++ costs a host
    # without it 2 KB gzip of the runtime's own
    physics = any(e.lstrip('_').startswith(('wgf_physics3d_', 'wgf_body3d_', 'wgf_vehicle_')) for e in exports)
    linker = Path(emcc()).with_name('em++' + Path(emcc()).suffix) if physics else Path(emcc())
    command = [str(linker), str(archive), '-o', str(out / 'wgf-host.js'), '--no-entry',
               '-sMODULARIZE=1', '-sEXPORT_ES6=1', '-sEXPORT_NAME=createWgfHost',
               f'-sEXPORTED_FUNCTIONS=@{(work / "exports.txt").as_posix()}',
               # a headless host's storage is the wasm's own: node's runner copies files in (FS), and names
               # an autopilot file in its environment (ENV), as LIBWGF_AUTOPILOT does natively
               '-sEXPORTED_RUNTIME_METHODS=' + ','.join(RUNTIME + (['FS', 'ENV'] if headless else [])),
               '-sALLOW_TABLE_GROWTH=1', '-sALLOW_MEMORY_GROWTH=1', '-msimd128',  # wasm SIMD, as the library's C
               '-sSTACK_SIZE=524288',  # physics3d's Jolt (libwgf/physics3d/CMakeLists.txt)
               OPTIMIZE if release else '-O0', *(['-flto'] if release else ['-g']), *EXTRA]
    if headless:
        command += ['-sENVIRONMENT=node']
    else:
        command += ['-sMIN_WEBGL_VERSION=2', '-sMAX_WEBGL_VERSION=2', '-sENVIRONMENT=web,worker']
        if release and CLOSURE:
            command += ['--closure=1']  # the examples' release pages' flags (examples/c/wgf_example.cmake)
    done = subprocess.run(command, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                          errors='replace')
    if done.returncode != 0:
        raise RuntimeError('linking the host failed:\n' + '\n'.join(done.stdout.strip().splitlines()[-30:]))
    binding = whole if exports_file is None else jsbinding.trim(whole, listed, constants, behaviors)
    (out / 'wgf.js').write_text(binding, encoding='utf-8', newline='\n')
    typed = (jsbinding.BINDING / f'{jsbinding.TYPED}.js').read_text(encoding='utf-8')
    if exports_file is not None:  # the typed layer beside it, cut to the members a program names, or none
        typed = jsbinding.trim_typed(typed, typed_used or set())
    (out / f'{jsbinding.TYPED}.js').write_text(typed, encoding='utf-8', newline='\n')
    return out


# What a program runs on, as a web variant stages it (tools/stage_variant.py): the full host, in
# its lib/wasm32/<variant>/, and the whole binding, in js/; the declarations beside the binding
# aren't copied into a site.
HOST_FILES = ('wgf-host.js', 'wgf-host.wasm')
BINDING_FILES = ('wgf.js', f'{jsbinding.TYPED}.js')
RUNS_ON = HOST_FILES + BINDING_FILES


def full(variant, out, stage=True):
    """The full host and the whole JS binding, as the web variant stages them, staged first
    with `stage`, copied into `out`. The directory."""
    if not variants.is_web(variant):
        raise RuntimeError(f'{variant} is not a web variant')
    if stage:
        examples.prepare(variant)
    host, js = variants.lib(variant), variants.home() / 'js'
    if not (host / 'wgf-host.wasm').exists():
        raise RuntimeError(f'no web host staged in {host}: run tools/stage_variant.py {variant}')
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    for name in HOST_FILES:
        shutil.copyfile(host / name, out / name)
    for name in BINDING_FILES:
        shutil.copyfile(js / name, out / name)
    return out


JS_EXAMPLES = ROOT / 'examples' / 'js'


def minify(files):
    """Each JS file minified in place, as a release export ships it: its comments and spaces gone,
    its locals renamed, its exports and the members it names kept (Emscripten's own terser, as
    a module, beside emcc; node through $EMSDK_NODE, else on PATH). A program written in JS is
    copied as written, so without this its comments ship."""
    terser = Path(emcc()).resolve().parent / 'node_modules' / 'terser' / 'bin' / 'terser'
    node = os.environ.get('EMSDK_NODE') or shutil.which('node')
    if not terser.exists() or node is None:
        raise RuntimeError(f'minifying JS needs node and Emscripten\'s terser ({terser})')
    for file in files:
        done = subprocess.run([node, str(terser), str(file), '--module', '--compress', '--mangle', '-o', str(file)],
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
        if done.returncode != 0:
            raise RuntimeError(f'minifying {Path(file).name} failed:\n{done.stdout}')


def js_example_config(example):
    """A JS example's example.json, if it has one: its assets and its autopilot, each a
    path from the root (default: none of either)."""
    path = Path(example) / 'example.json'
    config = json.loads(path.read_text(encoding='utf-8')) if path.exists() else {}
    assets = ROOT / config['assets'] if 'assets' in config else None
    autopilot = ROOT / config['autopilot'] if 'autopilot' in config else None
    return assets, autopilot


def build_js_example(example, variant, out, trimmed=False):
    """A JS example (examples/js/<name>/) as a site in `out`: its page and modules, the
    host and the JS binding beside them (with `trimmed`, both cut to the calls and enums
    its modules name, and every JS file minified, as a release export is, and the autopilot's runner, since a
    check flies it), and its assets copied in, when its example.json names any. The directory."""
    example, out = Path(example), Path(out)
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    modules = sorted(example.glob('*.js'))
    for file in [*modules, example / 'index.html']:
        shutil.copyfile(file, out / file.name)
    listing = None
    if trimmed:
        text = ''.join(m.read_text(encoding='utf-8') for m in modules)
        calls, constants = jsbinding.names_in(text)
        typed_used, typed_calls = jsbinding.typed_names_in(
            text, (jsbinding.BINDING / f'{jsbinding.TYPED}.js').read_text(encoding='utf-8'))
        calls |= typed_calls
        behaviors = bool(jsbinding.behavior_calls(text))
        calls |= jsbinding.behavior_calls(text)
        known = set(json.loads(FULL.read_text(encoding='utf-8'))['exports'])
        calls.add('wgf_app_enable_autopilot')  # a check flies it: its host keeps the autopilot's runner
        listing = Path(variants.work(variant)) / 'host' / f'{example.name}-exports.json'
        listing.parent.mkdir(parents=True, exist_ok=True)
        listing.write_text(json.dumps({'exports': sorted({'_' + c for c in calls} & known)}, indent=1) + '\n',
                           encoding='utf-8')
        build(variant, listing, out, constants=constants, typed_used=typed_used, behaviors=behaviors)
        minify([out / m.name for m in modules] + [out / 'wgf.js', out / f'{jsbinding.TYPED}.js'])
    else:
        full(variant, out)
    assets, _ = js_example_config(example)
    if assets is not None:
        shutil.copytree(assets, out / 'assets')
    return out


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the other tools import: there is nothing to run.').parse_args()
    raise SystemExit('webhost.py: a module the other tools import: there is nothing to run')
