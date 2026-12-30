#!/usr/bin/env python3
"""Stage a built variant into dist/, the tree a release of libwgf is (BUILDING.md, "What
staging makes"), fresh.

    tools/stage_variant.py PRESET

Reads PRESET's build directory from CMakePresets.json and runs `cmake --install` into
dist/. Every variant is staged into the one tree: what is the same for all of them (include/,
js/, shaders/, cmake/, web/, tools/, docs/, and libwgf-api.json, VERSION, COMMIT, and the licenses
at its top) is emptied first and written again, so a header that was renamed or removed doesn't
linger there; of what differs by variant, only this one's, lib/<platform>/<variant>/. Other
variants' libraries, and the applications built against them (build/applications/), are retained. Build
the preset first.

A native variant also stages the tools for its system in bin/<os>-<cpu>/: wgf-pack-shader,
which CMake builds and installs, and beside it the pinned sokol-shdc it runs, copied from
the per-user cache (tools/setup_shdc.py --for <os>-<cpu> places it there; staging never fetches
it, and reports so where it isn't there). A web variant also stages, in its lib/wasm32/<variant>/,
the full web host linked from its archive (wgf-host.js and .wasm, every call exported), which
the JS binding in js/ runs on. An application's export trims its own. An Android variant also
stages, in its lib/android-arm64/<variant>/, the pinned MsQuic (libmsquic.so) an APK is packed
with, copied from the per-user cache (tools/setup_msquic.py places it there; never fetched here); a
native variant, likewise, its system's (libmsquic.so, msquic.dll), which wgf_app copies beside an
application that makes a WebTransport session (cmake/wgf_ship.cmake). docs/ is written here,
not installed by CMake: the guides to libwgf's file formats and its Blender add-on (tools/llms.py's
formats, each cut whole from docs/BUILDING.md), for a game in any language and a binding outside
libwgf; and so is the add-on, tools/libwgf_export.zip (tools/pack_blender.py). Standard library only.
"""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import jsbinding  # noqa: E402
import llms  # noqa: E402
import msquic  # noqa: E402
import shdc  # noqa: E402
import variants  # noqa: E402
import webhost  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
# what every variant stages alike, emptied and written again by each
SHARED = ('include', 'js', 'shaders', 'cmake', 'web', 'tools', 'docs',
          'LICENSE', 'THIRD_PARTY_NOTICES.md', 'VERSION', 'COMMIT', 'libwgf-api.json')


def commit():
    """The commit the tree is staged from, with "-modified" where it has changes not committed (new
    files git doesn't ignore among them); None outside a git checkout (a tree copied without its
    history, as tools/run_remote_windows.py's)."""
    head = subprocess.run(['git', 'rev-parse', 'HEAD'], cwd=ROOT, capture_output=True, text=True)
    if head.returncode != 0:
        return None
    changes = subprocess.run(['git', 'status', '--porcelain'], cwd=ROOT, capture_output=True, text=True)
    return head.stdout.strip() + ('-modified' if changes.stdout.strip() else '')


def remove(path):
    if path.is_dir() and not path.is_symlink():
        shutil.rmtree(path)
    elif path.exists() or path.is_symlink():
        path.unlink()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('preset', help='a configure preset in CMakePresets.json, built already')
    name = parser.parse_args().preset
    if name not in variants.names():
        sys.exit(f'stage_variant: no preset "{name}" in CMakePresets.json')
    build = variants.field(name, 'binaryDir')
    if build is None:
        sys.exit(f'stage_variant: preset "{name}" doesn\'t have a binaryDir')
    build, home = Path(build).resolve(), variants.home()
    if not (build / 'CMakeCache.txt').exists():
        sys.exit(f'stage_variant: {build} isn\'t built; run cmake --preset {name} and build it first')

    lib = variants.lib(name)
    staged = commit()
    for entry in (*SHARED, lib.relative_to(home)):
        if entry == 'COMMIT' and staged is None:
            continue  # outside a checkout the commit isn't known: the one staged here is retained
        remove(home / entry)
    config = variants.configuration(name)  # Visual Studio's builds several configurations: specify which
    result = subprocess.run(['cmake', '--install', str(build), '--prefix', str(home),
                             *(['--config', config] if config else [])])
    if result.returncode != 0:
        return result.returncode
    archive = lib / ('wgf.lib' if '-msvc-' in name else 'libwgf.a')
    if not archive.exists():  # cmake/wgf_variant.cmake and tools/variants.py name variants alike
        print(f'stage_variant: no {archive.relative_to(home).as_posix()} after the install: '
              'cmake/wgf_variant.cmake named this variant otherwise')
        return 1
    # The archive is dated at the staging, not at its build. The build's time is retained by cmake
    # --install, so an application linked between the build and the staging wasn't relinked: the
    # staged archive was seen by its build tool as older than the application.
    os.utime(archive)
    if staged is not None:
        (home / 'COMMIT').write_text(staged + '\n', encoding='utf-8')
    # the guides to the file formats, cut from the docs as they are at this commit
    (home / 'docs').mkdir(exist_ok=True)
    for file, text in llms.formats((ROOT / 'VERSION').read_text(encoding='utf-8').strip()).items():
        (home / 'docs' / file).write_text(text, encoding='utf-8')
    packed = subprocess.run([sys.executable, str(ROOT / 'tools' / 'pack_blender.py'),
                             str(home / 'tools' / 'libwgf_export.zip')])
    if packed.returncode != 0:
        return packed.returncode
    if variants.is_web(name):
        try:
            webhost.build(name, out=lib, stage=False)
        except RuntimeError as e:
            print(f'stage_variant: {e}')
            return 1
        for binding in ('wgf.js', f'{jsbinding.TYPED}.js'):  # the whole binding, which js/ has
            (lib / binding).unlink()
    elif name.startswith('android-'):  # MsQuic, which a WebTransport session loads and an APK is packed with
        library = msquic.cached('android-arm64')
        if library is None:
            print('stage_variant: no MsQuic for Android in the cache, so an APK is packed without it and a '
                  'WebTransport session there is CLOSED: tools/setup_msquic.py fetches it')
        else:
            shutil.copy2(library, lib / 'libmsquic.so')
    elif variants.tools(name) is not None:  # a platform tools run on (not Android)
        tools = variants.tools(name)
        library = msquic.cached(tools.name)  # MsQuic, which wgf_app copies beside an application that needs it
        if library is None:
            print(f'stage_variant: no MsQuic for {tools.name} in the cache, so an application isn\'t shipped with it '
                  f'and a WebTransport session is CLOSED where the system doesn\'t have it: '
                  f'tools/setup_msquic.py --for {tools.name} fetches it')
        else:
            shutil.copy2(library, lib / library.name)
        # beside wgf-echo, the test server: Linux's; on Windows OpenSSL's, which reads its PEM certificate
        server = msquic.cached(tools.name + '-openssl' if tools.name.startswith('windows') else tools.name)
        if server is None:
            print(f'stage_variant: no MsQuic for wgf-echo on {tools.name} in the cache, so it serves WebSocket '
                  f'alone: tools/setup_msquic.py --for {tools.name}-openssl fetches it')
        else:
            shutil.copy2(server, tools / server.name)
        compiler = shdc.cached(tools.name)
        if compiler is None:
            print(f'stage_variant: no sokol-shdc for {tools.name} in the cache, so there isn\'t one beside '
                  f'wgf-pack-shader: tools/setup_shdc.py --for {tools.name} fetches it')
        else:
            shutil.copy2(compiler, tools / compiler.name)
    print(f'stage_variant: {name} staged in {home.relative_to(ROOT)} ({lib.relative_to(home).as_posix()})')
    return 0


if __name__ == '__main__':
    sys.exit(main())
