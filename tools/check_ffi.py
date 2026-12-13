#!/usr/bin/env python3
"""Check the network listener as a library of its own (libwgf-net-listener.so), reached through
another language's FFI without libwgf's frame: a WebSocket echo server in Bun, on bun:ffi
(libwgf/net/tests/wgf_net_listener_ffi_test.ts), checked by Bun's own WebSocket client: a request
refused by its token (403), one admitted, a message echoed, the server's close (4000 "bye").

    tools/check_ffi.py

It runs on this machine's debug-headless build, which it doesn't build (cmake --build --preset
<os>-x64-debug-headless does). Bun is $BUN, else bun on PATH, else ~/.bun/bin/bun; without it, or
without the library built, it prints `check_ffi: SKIPPING (<why>)` and exits 0. Standard library only.
"""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import variants  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / 'libwgf' / 'net' / 'tests' / 'wgf_net_listener_ffi_test.ts'


def find_bun():
    """Bun: $BUN, then PATH, then ~/.bun/bin; None without it."""
    named = os.environ.get('BUN')
    if named and Path(named).exists():
        return named
    found = shutil.which('bun')
    if found:
        return found
    home = Path.home() / '.bun' / 'bin' / ('bun.exe' if os.name == 'nt' else 'bun')
    return str(home) if home.exists() else None


def main():
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter).parse_args()
    bun = find_bun()
    if bun is None:
        print('check_ffi: SKIPPING (no Bun: $BUN, PATH, or ~/.bun/bin)')
        return 0
    name = 'wgf-net-listener.dll' if os.name == 'nt' else 'libwgf-net-listener.so'
    library = variants.work(variants.native('debug-headless')) / 'libwgf' / 'net' / name
    if not library.exists():
        print(f'check_ffi: SKIPPING (not built: {library})')
        return 0
    done = subprocess.run([bun, 'run', str(SCRIPT), str(library)], cwd=ROOT, timeout=120)
    print(f'check_ffi: {"PASS" if done.returncode == 0 else "FAIL"}')
    return done.returncode


if __name__ == '__main__':
    sys.exit(main())
