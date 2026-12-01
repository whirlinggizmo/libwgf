#!/usr/bin/env python3
"""Set up the pinned sokol-shdc, the shader compiler gfx's shaders are generated with and
custom shaders packed with (wgf-pack-shader), and print its path.

    tools/setup_shdc.py [--for SYSTEM]

It is downloaded once into the per-user cache and checked against its SHA-256
(tools/shdc.py states from where, and how the pin moves); run again, it checks the cached copy
and prints. Progress goes to stderr. Building libwgf doesn't require any of this: the generated
shaders are committed. --for names another system's (linux-x64, windows-x64, macos-arm64;
this machine's by default), as staging a variant for it places beside its wgf-pack-shader in
bin/<os>-<cpu>/ (tools/stage_variant.py, which copies it from the cache and never fetches).
Standard library only.
"""
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import shdc  # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--for', dest='system', choices=sorted(shdc.BINARIES),
                        help="the system whose sokol-shdc (default: this machine's)")
    tool = shdc.fetch(parser.parse_args().system)
    if tool is None:
        return 1
    print(tool)
    return 0


if __name__ == '__main__':
    sys.exit(main())
