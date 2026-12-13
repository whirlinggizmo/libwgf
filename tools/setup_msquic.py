#!/usr/bin/env python3
"""Set up the pinned MsQuic for a system, which a native WebTransport session loads, and print its
path.

    tools/setup_msquic.py [--for SYSTEM]

It is downloaded once into the per-user cache and checked against its SHA-256 (tools/msquic.py
states from where, and how the pin moves); run again, it checks the cached copy and prints.
SYSTEM is android-arm64 (the default), linux-x64, or windows-x64. Staging an android-arm64 variant
copies Android's from the cache into the staged tree, and an APK is packed with it from there
(cmake/wgf_apk.cmake). Progress goes to stderr. Standard library only.
"""
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import msquic  # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--for', dest='system', choices=sorted(msquic.BINARIES), default='android-arm64',
                        help='the system whose MsQuic (default: android-arm64)')
    library = msquic.fetch(parser.parse_args().system)
    if library is None:
        return 1
    print(library)
    return 0


if __name__ == '__main__':
    sys.exit(main())
