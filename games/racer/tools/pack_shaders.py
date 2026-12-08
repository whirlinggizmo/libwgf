#!/usr/bin/env python3
"""Pack the racer's shaders: each shaders/NAME.glsl into assets/shaders/NAME.wgfshader,
with libwgf's wgf-pack-shader (wgf_shader.h; BUILDING.md's "Shaders"), which compiles it
against libwgf's wgf.glsl for every backend. The packed files are committed, as the
assets gen_track.py writes are: building and exporting never run this.

    python3 tools/pack_shaders.py            # pack them all again
    python3 tools/pack_shaders.py --check    # fail if a packed file is stale

libwgf's wgf-pack-shader is the staged one, in bin/<os>-<cpu>/ of the libwgf WGF_HOME names
(an unpacked release, or a checkout's dist/), else of this checkout's dist/, where staging a
native variant places it (tools/stage_variant.py). The same source packs to the same bytes on
every system, so --check holds against a given libwgf.
"""
import argparse
import os
import platform
import subprocess
import sys
import tempfile

GAME = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCES = os.path.join(GAME, 'shaders')
OUT = os.path.join(GAME, 'assets', 'shaders')


def pack_tool():
    home = os.environ.get('WGF_HOME') or os.path.join(GAME, '..', '..', 'dist')
    system = {'Windows': 'windows-x64', 'Darwin': 'macos-arm64'}.get(platform.system(), 'linux-x64')
    path = os.path.join(home, 'bin', system, 'wgf-pack-shader' + ('.exe' if system.startswith('windows') else ''))
    if not os.path.isfile(path):
        sys.exit(f"pack_shaders: no wgf-pack-shader at {path}: set WGF_HOME to a libwgf, or layer a native "
                 "variant of this checkout (tools/stage_variant.py)")
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--check', action='store_true', help='fail if a packed shader is stale')
    args = parser.parse_args()
    tool = pack_tool()
    names = sorted(f[:-5] for f in os.listdir(SOURCES) if f.endswith('.glsl'))
    os.makedirs(OUT, exist_ok=True)
    stale = []
    with tempfile.TemporaryDirectory() as tmp:
        for name in names:
            out = os.path.join(tmp if args.check else OUT, name + '.wgfshader')
            done = subprocess.run([tool, os.path.join(SOURCES, name + '.glsl'), '-o', out],
                                  capture_output=True, text=True)
            if done.returncode != 0:
                sys.exit(done.stdout + done.stderr)
            if args.check:
                kept = os.path.join(OUT, name + '.wgfshader')
                if not os.path.isfile(kept) or open(kept, 'rb').read() != open(out, 'rb').read():
                    stale.append(name)
            else:
                print(done.stdout.strip())
    if stale:
        sys.exit(f"pack_shaders: stale: {', '.join(stale)} (run tools/pack_shaders.py)")
    if args.check:
        print(f'pack_shaders: {len(names)} shader(s) up to date')


if __name__ == '__main__':
    main()
