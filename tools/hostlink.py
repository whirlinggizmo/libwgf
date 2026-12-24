"""Linking libwgf's web host from a staged archive, and minifying JS, as every tool that does
either does it: libwgf's own (tools/webhost.py, for staging, the examples, and a game's export)
and the staged trim step (tools/trim_host.py, for an application compiled to JS from another
language), so a host is linked one way wherever it is linked. It doesn't read a checkout: staged
with trim_host.py in a release's tools/. Standard library only.

    import hostlink
    listed, exports = hostlink.host_exports(whole, listed, trimmed=True)
    hostlink.link(archive, exports, out, work, release=True, headless=False)
    hostlink.minify([out / 'wgf.js'])
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import jsbinding  # noqa: E402

# A release host's optimization, and whether Closure minifies its JS (docs/HISTORY.md,
# "The web host's release flags"): measured on Asteroids' trimmed host.
OPTIMIZE = '-O2'
CLOSURE = True
EXTRA = []  # more link flags, for an audit (--profiling-funcs, -Wl,--Map)


def emcc():
    """Emscripten's emcc, found as the build finds it: through $EMSDK, else on PATH."""
    if os.environ.get('EMSDK'):
        for name in ('emcc', 'emcc.bat'):
            candidate = Path(os.environ['EMSDK']) / 'upstream' / 'emscripten' / name
            if candidate.exists():
                return str(candidate)
    found = shutil.which('emcc') or shutil.which('emcc.bat')
    if not found:
        raise RuntimeError('the web host requires Emscripten: no EMSDK, and no emcc on PATH')
    return found


def emscripten_version(compiler=None):
    """The version an emcc reports ('4.0.10'); None where it doesn't report one."""
    done = subprocess.run([compiler or emcc(), '--version'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          text=True, errors='replace')
    first = done.stdout.splitlines()[0] if done.returncode == 0 and done.stdout else ''
    words = [w for w in first.replace(')', ' ').split() if w[:1].isdigit() and w.count('.') == 2]
    return words[0] if words else None


def host_exports(whole, listed, trimmed):
    """What a host links: (the calls a trimmed binding retains, the host's exports). `whole` is
    wgf.js's text and `listed` the application's calls, with their leading _. A trimmed host adds
    the host calls the listed calls' binding makes (FRICTION.md, racer part 8) and leaves out
    the C of the calls the binding works itself; the full host retains every call's C. Every host
    retains what the binding's run requires."""
    if trimmed:
        listed = jsbinding.host_calls(whole, listed)
    linked = jsbinding.local_exports(listed) if trimmed else listed
    return listed, sorted(set(linked) | set(jsbinding.LIBRARY) | set(jsbinding.RUN_CALLS))


def link(archive, exports, out, work, release, headless):
    """Link the host from `archive` (a staged libwgf.a) into `out` (wgf-host.js and .wasm),
    exporting `exports`; `work` contains the list the linker reads. A RuntimeError, with the
    linker's last lines, where it fails."""
    out, work = Path(out), Path(work)
    out.mkdir(parents=True, exist_ok=True)
    work.mkdir(parents=True, exist_ok=True)
    (work / 'exports.txt').write_text('\n'.join(exports) + '\n', encoding='utf-8')
    # C++'s runtime, linked only for a host with physics (Jolt) or a navmesh (Recast and Detour) in
    # it: em++ costs a host without them 2 KB gzip of the runtime's own
    cpp = any(e.lstrip('_').startswith(('wgf_physics3d_', 'wgf_body3d_', 'wgf_vehicle_', 'wgf_navmesh_',
                                               'wgf_nav_agent_'))
              for e in exports)
    compiler = Path(emcc())
    linker = compiler.with_name('em++' + compiler.suffix) if cpp else compiler
    command = [str(linker), str(archive), '-o', str(out / 'wgf-host.js'), '--no-entry',
               '-sMODULARIZE=1', '-sEXPORT_ES6=1', '-sEXPORT_NAME=createWgfHost',
               f'-sEXPORTED_FUNCTIONS=@{(work / "exports.txt").as_posix()}',
               # a headless host's storage is the wasm's own: node's runner copies files in (FS), and names
               # an autopilot file in its environment (ENV), as LIBWGF_AUTOPILOT does natively
               '-sEXPORTED_RUNTIME_METHODS=' + ','.join(jsbinding.RUNTIME + (['FS', 'ENV'] if headless else [])),
               '-sALLOW_TABLE_GROWTH=1', '-sALLOW_MEMORY_GROWTH=1', '-msimd128',  # wasm SIMD, as the library's C
               '-sSTACK_SIZE=524288',  # physics3d's Jolt (libwgf/physics3d/CMakeLists.txt)
               OPTIMIZE if release else '-O0', *(['-flto'] if release else ['-g']), *EXTRA]
    if headless:
        command += ['-sENVIRONMENT=node']
    else:
        command += ['-sMIN_WEBGL_VERSION=2', '-sMAX_WEBGL_VERSION=2', '-sENVIRONMENT=web,worker']
        if release and CLOSURE:
            command += ['--closure=1']  # the examples' release pages' flags (examples/c/wgf_example.cmake)
    done = subprocess.run(command, cwd=work, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                          errors='replace')
    if done.returncode != 0:
        raise RuntimeError('linking the host failed:\n' + '\n'.join(done.stdout.strip().splitlines()[-30:]))


def minify(files):
    """Each JS file minified in place, as a release export ships it: its comments and spaces gone,
    its locals renamed, its exports and the members it names retained (Emscripten's own terser, as
    a module, beside emcc; node through $EMSDK_NODE, else on PATH). An application written in JS is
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


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the other tools import: there isn\'t anything to run.').parse_args()
    raise SystemExit('hostlink.py: a module the other tools import: there isn\'t anything to run')
