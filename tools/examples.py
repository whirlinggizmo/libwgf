"""The C examples in examples/c/<layer>-<name>/, and the combination scenes in
examples/scenes/scene-<name>/ (examples mixing features, run and measured as the examples
are), built against a staged variant, for the tools that run them.

Each example is its own CMake project, built against dist/ as an application outside libwgf
would be, with WGF_HOME naming it: the variant is built (cmake --build --preset), staged
(tools/stage_variant.py), then each example is configured and built, its work in
build/examples/<example>-<variant>/ and the application in the variant's applications
directory: build/applications/<platform>/<variant>/bin/, or on the web
build/applications/wasm32/<variant>/site/ (the page, its script and wasm, and its bundled files).
Standard library only.
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import variants  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
EXAMPLES = ROOT / 'examples' / 'c'
SCENES = ROOT / 'examples' / 'scenes'


def _sources():
    """Each C example's and scene file's directory, by its name."""
    return {d.name: d for folder in (EXAMPLES, SCENES) if folder.is_dir() for d in folder.iterdir()
            if (d / 'CMakeLists.txt').exists()}


def names():
    """Every C example and scene file, by its directory's name."""
    return sorted(_sources())


def source(name):
    """An example's or scene file's directory."""
    return _sources()[name]


def emscripten_toolchain():
    """Emscripten's CMake toolchain file, found as the top-level CMakeLists.txt finds it:
    through $EMSDK, else the emcc on PATH."""
    if os.environ.get('EMSDK'):
        emscripten = Path(os.environ['EMSDK']) / 'upstream' / 'emscripten'
    else:
        emcc = shutil.which('emcc') or shutil.which('emcc.bat')
        if not emcc:
            raise RuntimeError('a web variant requires Emscripten: no EMSDK, and no emcc on PATH')
        emscripten = Path(emcc).resolve().parent
    toolchain = emscripten / 'cmake' / 'Modules' / 'Platform' / 'Emscripten.cmake'
    if not toolchain.exists():
        raise RuntimeError(f'no Emscripten toolchain at {toolchain}')
    return toolchain


def _run(command, what):
    done = subprocess.run([str(c) for c in command], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          env=environment())
    if done.returncode != 0:
        output = '\n'.join(done.stdout.decode(errors='replace').strip().splitlines()[-20:])
        raise RuntimeError(f'{what} failed:\n{output}')


def environment():
    """This process's environment, with WGF_HOME the checkout's staged libwgf (dist/), as an
    application built against it is configured."""
    return dict(os.environ, WGF_HOME=str(variants.home()))


def pack_shader():
    """The staged wgf-pack-shader for this machine (dist/bin/<os>-<cpu>/), ready to run: this
    machine's debug-headless variant staged first where there isn't one, and the pinned sokol-shdc
    fetched (tools/shdc.py) and placed beside it where it isn't, as the tools that pack a shader
    did before it was C. A RuntimeError, stating why, where either can't be had."""
    import shdc
    packer = variants.pack_shader()
    if not packer.exists():
        prepare(variants.native('debug-headless'))
    compiler = shdc.fetch(packer.parent.name)
    if compiler is None:
        raise RuntimeError('no sokol-shdc to be had (tools/setup_shdc.py reports why)')
    if not (packer.parent / compiler.name).exists():
        shutil.copy2(compiler, packer.parent / compiler.name)
    return packer


def finish(variant):
    """Finish a web variant's site after its examples are built (tools/finish_site.py):
    the versions stamped into the pages, examples.json, and the launcher."""
    if variants.is_web(variant):
        _run([sys.executable, ROOT / 'tools' / 'finish_site.py', '--site', variants.applications(variant)],
             f'finishing the site of {variant}')


def link_assets(assets):
    """examples/assets/ as `assets`, one level above the variant's applications (bin/, site/),
    where each names its host "../assets": a symbolic link, or a copy where this machine
    refuses links (Windows without developer mode), remade when it isn't the link."""
    source = ROOT / 'examples' / 'assets'
    if assets.is_symlink():
        if assets.resolve() == source.resolve():
            return
        assets.unlink()
    elif assets.is_dir():
        shutil.rmtree(assets)  # a copy from before: fresh
    try:
        os.symlink(source, assets, target_is_directory=True)
    except OSError:
        shutil.copytree(source, assets)


def prepare(variant):
    """Build the variant and stage it in dist/, for its examples to build against."""
    if variant not in variants.names():
        raise RuntimeError(f'no variant "{variant}" in CMakePresets.json')
    if not (Path(variants.field(variant, 'binaryDir')) / 'CMakeCache.txt').exists():
        _run(['cmake', '--preset', variant], f'configuring {variant}')
    _run(['cmake', '--build', '--preset', variant], f'building {variant}')
    _run([sys.executable, ROOT / 'tools' / 'stage_variant.py', variant], f'staging {variant}')
    variants.applications_root(variant).mkdir(parents=True, exist_ok=True)
    link_assets(variants.applications_root(variant) / 'assets')
    # applications of examples that are gone (renamed, removed): never run or published again
    applications = variants.applications(variant)
    for path in applications.iterdir() if applications.is_dir() else ():
        if path.is_file() and path.name.split('.')[0] not in names():
            path.unlink()


def prepare_games(steps=('headless', 'page', 'export')):
    """The web variants the wgf tool builds a game against, built and staged in dist/: the
    headless one (wgf run, autopilot, dump under node), the debug page's (wgf build --web,
    autopilot --web, screenshot, serve), and the release one (wgf export). The wgf tool never
    builds or stages libwgf itself, as against a release, so a check that runs it in a
    checkout stages first."""
    chosen = {'headless': variants.web(headless=True), 'page': variants.web(), 'export': variants.web(debug=False)}
    for step in steps:
        prepare(chosen[step])


def build(variant, example, defines=None, into=None):
    """Build one example against the staged variant: the path of what to run (the
    executable, or the web page). `defines` are more -D options for its configure
    (WGF_CHECK_EXPORTS, say). `into`: a directory of its own for the build and the
    application, so a build with other options (a full one, say) leaves the usual ones, and
    their cached options, as they were."""
    return build_at(variant, example, source(example), defines, into)


def build_at(variant, example, source, defines=None, into=None):
    """build(), for an application at `source` (a directory with a CMakeLists.txt that includes
    examples/c/wgf_example.cmake) named `example`. A web application is linked with a map
    beside it (<name>.map), for the size tools."""
    build_dir = Path(into) / 'build' if into else ROOT / 'build' / 'examples' / f'{example}-{variant}'
    applications = Path(into) if into else variants.applications(variant)
    defines = dict(defines or {})
    link_map = build_dir / f'{example}.map'
    if variants.is_web(variant) and 'CMAKE_EXE_LINKER_FLAGS' not in defines:
        defines['CMAKE_EXE_LINKER_FLAGS'] = f'-Wl,--Map={link_map}'
    config = variants.configuration(variant) or variants.cache_variable(variant, 'CMAKE_BUILD_TYPE') or 'Debug'
    msvc = '-msvc-' in variant  # Visual Studio's generator, as the variant's: a configuration per build
    configure = ['cmake', '-S', source, '-B', build_dir, f'-DCMAKE_RUNTIME_OUTPUT_DIRECTORY={applications}',
                 f'-DWGF_HEADLESS={"ON" if variants.is_headless(variant) else "OFF"}',
                 f'-DCMAKE_BUILD_TYPE={config}']
    # a generator of several configurations places each in a folder of its own, unless told; any
    # other leaves a configuration's own unset (a web example's folder of the site is its
    # target's), so one a cache retained from before is dropped
    per_config = f'CMAKE_RUNTIME_OUTPUT_DIRECTORY_{config.upper()}'
    if msvc:
        configure += [f'-D{per_config}={applications}', '-A', 'x64',
                      f'-DCMAKE_MSVC_RUNTIME_LIBRARY={variants.cache_variable(variant, "CMAKE_MSVC_RUNTIME_LIBRARY")}']
    else:
        configure.append(f'-U{per_config}')
        if shutil.which('ninja'):
            configure += ['-G', 'Ninja']
    if variants.is_web(variant):
        configure.append(f'-DCMAKE_TOOLCHAIN_FILE={emscripten_toolchain()}')
    elif variants.field(variant, 'toolchainFile'):  # a cross build: MinGW-w64 on Linux, say
        configure.append(f'-DCMAKE_TOOLCHAIN_FILE={variants.field(variant, "toolchainFile")}')
    configure += [f'-D{name}={value}' for name, value in (defines or {}).items()]
    _run(configure, f'configuring {example}')  # each time: cheap with a cache, and the options always apply
    _run(['cmake', '--build', build_dir, '--config', config], f'building {example}')
    if variants.is_web(variant):
        for stale in (applications / f'{example}.html', applications / f'{example}.js', applications / f'{example}.wasm',
                      applications / f'{example}.data'):
            if stale.exists():
                stale.unlink()  # from before each example had a folder of the site
        return applications / example / 'index.html'
    return applications / (f'{example}.exe' if os.name == 'nt' or variant.startswith('windows-') else example)


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the other tools import: there isn\'t anything to run.').parse_args()
    raise SystemExit('examples.py: a module the other tools import: there isn\'t anything to run')
