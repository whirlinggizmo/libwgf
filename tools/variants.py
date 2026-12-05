"""The variants, as CMakePresets.json defines them: one configure preset each, named
<platform>-<config>[-<feature>]. For the tools that build or stage one, so they don't
spell a preset or a directory themselves.

    from variants import native, web, home, lib, applications, work
    native('debug-headless')      # 'linux-x64-debug-headless' on Linux
    web(debug=False)              # 'wasm32-release'
    web(headless=True)            # 'wasm32-debug-headless'
    home()                        # where every variant is staged: dist/, a checkout's WGF_HOME
    lib('wasm32-debug')           # what differs by variant: dist/lib/wasm32/debug
    applications('wasm32-debug')  # its applications: build/applications/wasm32/debug/site
    work('wasm32-debug')          # its work: the preset's binaryDir

Every variant is staged into one tree, dist/, libwgf's SDK, laid out as a release of libwgf is (BUILDING.md,
"What staging makes"): what is the same for all of them once (include/, js/, shaders/,
cmake/, web/, libwgf-api.json), the library by variant (lib/<platform>/<variant>/), and the
tools for a machine by its system (bin/<os>-<cpu>/). The applications built against a variant
(the examples, the benchmarks) are scratch, in build/applications/, and not part of it.

A preset's fields follow its `inherits` chain, with ${sourceDir} and ${presetName}
filled in; a name these compose is refused unless the presets define it. Standard
library only.
"""
import json
import platform
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def _all():
    return json.loads((ROOT / 'CMakePresets.json').read_text())['configurePresets']


def names():
    """The variants: the presets a person can pick, the ones not hidden."""
    return [p['name'] for p in _all() if not p.get('hidden')]


def _chain(name):
    """The preset and those it inherits, nearest first."""
    by_name = {p['name']: p for p in _all()}
    todo, seen, chain = [name], set(), []
    while todo:
        current = todo.pop(0)
        if current in seen or current not in by_name:
            continue
        seen.add(current)
        chain.append(by_name[current])
        inherits = by_name[current].get('inherits', [])
        todo.extend([inherits] if isinstance(inherits, str) else inherits)
    return chain


def field(name, key):
    """A field, such as binaryDir or installDir; None when the chain's presets don't set it."""
    for preset in _chain(name):
        if key in preset:
            return preset[key].replace('${sourceDir}', str(ROOT)).replace('${presetName}', name)
    return None


def cache_variable(name, variable):
    """A cache variable the preset sets, as text; None when the chain's presets don't."""
    for preset in _chain(name):
        value = preset.get('cacheVariables', {}).get(variable)
        if value is not None:
            return value['value'] if isinstance(value, dict) else str(value)
    return None


# this machine's platform, as the presets name it (MSVC's on Windows)
HOST = {'Linux': 'linux-x64', 'Darwin': 'macos-arm64', 'Windows': 'windows-x64-msvc'}.get(platform.system(), 'linux-x64')
# the platforms a preset's name starts with, the longest first
PLATFORMS = ('windows-x64-mingw', 'windows-x64-msvc', 'android-arm64', 'macos-arm64', 'linux-x64', 'wasm32')
# a platform's tools' folder, bin/<os>-<cpu>/: a system, never its compiler (the web doesn't have one)
TOOLS = {'linux-x64': 'linux-x64', 'macos-arm64': 'macos-arm64', 'windows-x64-mingw': 'windows-x64',
         'windows-x64-msvc': 'windows-x64'}
HOME = ROOT / 'dist'  # where staging places every variant, libwgf's SDK: a checkout's WGF_HOME


def _defined(name):
    if name not in names():
        raise ValueError(f'{name}: no such variant in CMakePresets.json')
    return name


def native(variant='debug'):
    """This machine's preset for a variant: debug, release, debug-headless, debug-tsan..."""
    return _defined(f'{HOST}-{variant}')


def web(debug=True, headless=False):
    """The web preset, debug or release; headless (debug only): no canvas, run under node."""
    return _defined('wasm32-' + ('debug' if debug else 'release') + ('-headless' if headless else ''))


def split(name):
    """A preset's platform and variant: ('wasm32', 'debug-headless')."""
    for platform_name in PLATFORMS:
        if name.startswith(platform_name + '-'):
            return platform_name, name[len(platform_name) + 1:]
    raise ValueError(f'{name}: not <platform>-<variant>')


def home():
    """Where every variant is staged (dist/): the WGF_HOME a checkout's tools pass to what they run."""
    return HOME


def lib(name):
    """What a variant produces that differs by variant, staged: dist/lib/<platform>/<variant>/ (the
    library; on the web the full host too)."""
    return HOME.joinpath('lib', *split(_defined(name)))


def tools(name=None):
    """The tools staged for a variant's system (this machine's, without a name):
    dist/bin/<os>-<cpu>/; None for the web, which doesn't run any."""
    platform_name = split(_defined(name))[0] if name else HOST
    return HOME / 'bin' / TOOLS[platform_name] if platform_name in TOOLS else None


def pack_shader(name=None):
    """The staged wgf-pack-shader for a variant's system (this machine's, without a name), in
    dist/bin/<os>-<cpu>/, beside the sokol-shdc it runs (tools/stage_variant.py)."""
    folder = tools(name)
    return folder / ('wgf-pack-shader.exe' if folder.name.startswith('windows') else 'wgf-pack-shader')


def applications_root(name):
    """Where the applications built against a variant are stored:
    build/applications/<platform>/<variant>/, with their assets beside bin/ or site/."""
    return ROOT.joinpath('build', 'applications', *split(_defined(name)))


def applications(name):
    """Where the applications built against a variant go: build/applications/<platform>/<variant>/bin,
    or for the web its site, build/applications/wasm32/<variant>/site."""
    return applications_root(name) / ('site' if is_web(name) else 'bin')


def work(name):
    """A variant's work, CMake's cache and objects: its binaryDir, build/<preset>/."""
    return Path(field(_defined(name), 'binaryDir'))


def configuration(name):
    """The configuration a variant's build preset builds (Debug), for a generator that
    builds several in one directory (Visual Studio's); None when it doesn't name one."""
    presets = json.loads((ROOT / 'CMakePresets.json').read_text()).get('buildPresets', [])
    return next((b.get('configuration') for b in presets if b.get('configurePreset') == name), None)


def is_web(name):
    return cache_variable(name, 'WGF_WEB') == 'ON'


def is_headless(name):
    return cache_variable(name, 'WGF_HEADLESS') == 'ON'


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the other tools import: there isn\'t anything to run.').parse_args()
    raise SystemExit('variants.py: a module the other tools import: there isn\'t anything to run')
