#!/usr/bin/env python3
"""Check the network layer as a library of its own (libwgf-net.so), reached through another
language's FFI without libwgf's frame: a WebSocket echo server in Bun, on bun:ffi
(libwgf/net/tests/wgf_net_listener_ffi_test.ts), checked by Bun's own WebSocket client (a request
refused by its token, 403; one admitted; a message echoed; the server's close, 4000 "bye"), then by
libwgf's own client from the same library, advanced by wgf_net_update; and, where the pinned MsQuic
is in tools/msquic.py's cache, a WebTransport listener and libwgf's WebTransport client, the library
copied into a folder of its own with MsQuic beside it, where it loads it from.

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
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import msquic  # noqa: E402
import variants  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
TESTS = ROOT / 'libwgf' / 'net' / 'tests'
SCRIPT = TESTS / 'wgf_net_listener_ffi_test.ts'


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
    name = 'wgf-net.dll' if os.name == 'nt' else 'libwgf-net.so'
    library = variants.work(variants.native('debug-headless')) / 'libwgf' / 'net' / name
    if not library.exists():
        print(f'check_ffi: SKIPPING (not built: {library})')
        return 0
    quic = msquic.cached('windows-x64-openssl' if os.name == 'nt' else 'linux-x64')
    with tempfile.TemporaryDirectory(prefix='check_ffi_') as folder:
        args = [str(library)]
        if quic is not None:  # MsQuic beside the library, as an FFI user ships it
            shutil.copy2(library, folder)
            shutil.copy2(quic, Path(folder) / ('msquic.dll' if os.name == 'nt' else 'libmsquic.so'))
            args = [str(Path(folder) / name), str(TESTS / 'wgf_net_webtransport_test_cert.pem'),
                    str(TESTS / 'wgf_net_webtransport_test_key.pem')]
        else:
            print('check_ffi: NOTE WebTransport not checked (no MsQuic in the cache: tools/setup_msquic.py)')
        done = subprocess.run([bun, 'run', str(SCRIPT), *args], cwd=ROOT, timeout=120)
    print(f'check_ffi: {"PASS" if done.returncode == 0 else "FAIL"}')
    return done.returncode


if __name__ == '__main__':
    sys.exit(main())
