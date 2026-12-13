#!/usr/bin/env python3
"""Pack an application built for Android (an android-arm64 variant's lib<name>.so) as an APK
signed with a debug key, and optionally install and start it on a device over adb.

    tools/pack_apk.py LIBRARY --out APP.apk [--package ID] [--label TEXT] [--assets DIR]
                      [--orientation any|landscape|portrait] [--http allow|refuse]
                      [--version-code N] [--version-name TEXT]
                      [--keystore FILE --key-alias ALIAS] [--install] [--start]

The packing is cmake/wgf_apk.cmake's, run as `cmake -P`: the script a wgf_app build packs its APK
with, staged in dist/cmake/ for an application of one's own. This tool is its front end for a
library built some other way (libwgf's C examples, a binding's build). See that file for the
steps and what it requires (the Android SDK's pinned build-tools and platform, and a JDK).

--package is the application's id (default org.libwgf.<name>), --label its name on the launcher
(default <name>). --version-code and --version-name are its version (default 1 and 1.0).
--keystore and --key-alias sign it with a release key, whose passwords are read from the environment
(WGF_APK_STORE_PASSWORD, and WGF_APK_KEY_PASSWORD where the key's differs), never from an argument;
without them, a debug key signs it. --install and --start both install it on the device
(adb install -r) and start it. What it logs is in `adb logcat -s libwgf`, what it prints in `-s stdout`. Started by
hand, it takes its arguments and a fixed drawing surface's size from the intent:

    adb shell am start -S -n <package>/android.app.NativeActivity --es args "--count=400" --es size 1280x720

An autopilot is named by the intent's "autopilot" extra (--es autopilot assets/smoke.autopilot), read
from the APK where the path is relative, in an application that enables the runner.

On Android an application's files are in its APK, under libwgf's root ("/apk", where the
desktop's is the executable's directory). --assets DIR places DIR there as assets/, the folder
wgf_app copies an application's ASSETS to and the C examples find as "../assets": each reads
its files as it does on the desktop.

It is staged in dist/tools/, beside the script it runs (dist/cmake/), for a binding's build; run
from a checkout, it runs the checkout's. A library that makes a WebTransport session is packed with
the pinned MsQuic beside it, the one staged with an android-arm64 variant (tools/msquic.py states
where it is from).

Standard library only; it requires cmake on PATH.
"""
import argparse
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / 'cmake' / 'wgf_apk.cmake'


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('library', type=Path, help="the application's lib<name>.so")
    parser.add_argument('--out', type=Path, required=True, help='the APK to write')
    parser.add_argument('--package', help="the application's id (default org.libwgf.<name>)")
    parser.add_argument('--label', help='its name on the launcher (default <name>)')
    parser.add_argument('--assets', type=Path, help="a directory whose files go in the APK's assets/")
    parser.add_argument('--orientation', choices=('any', 'landscape', 'portrait'), default='any',
                        help='the screen orientations it allows (default any)')
    parser.add_argument('--http', choices=('allow', 'refuse'), default='allow',
                        help='whether it downloads from an http URL (default allow; refuse: https alone)')
    parser.add_argument('--version-code', type=int, help='its version code (default 1)')
    parser.add_argument('--version-name', help='its version name (default 1.0)')
    parser.add_argument('--keystore', type=Path, help='a release keystore (passwords: WGF_APK_STORE_PASSWORD, '
                        'WGF_APK_KEY_PASSWORD)')
    parser.add_argument('--key-alias', help="the release key's alias in the keystore")
    parser.add_argument('--install', action='store_true', help='install it on the device over adb, and start it')
    parser.add_argument('--start', action='store_true', help='install it and start it')
    opts = parser.parse_args()
    match = re.fullmatch(r'lib(.+)\.so', opts.library.name)
    if not match or not opts.library.is_file():
        sys.exit(f'pack_apk: {opts.library} isn\'t a lib<name>.so')
    cmake = shutil.which('cmake')
    if cmake is None:
        sys.exit('pack_apk: no cmake on PATH, which runs cmake/wgf_apk.cmake')
    package = opts.package or 'org.libwgf.' + re.sub(r'[^A-Za-z0-9_]', '_', match.group(1))
    command = [cmake, f'-DWGF_APK_LIBRARY={opts.library.resolve()}', f'-DWGF_APK_OUT={opts.out.resolve()}',
               f'-DWGF_APK_ID={package}', f'-DWGF_APK_ORIENTATION={opts.orientation}',
               f'-DWGF_APK_HTTP={opts.http}']
    # MsQuic, packed where the library makes a WebTransport session: a staged tree's script finds its
    # own (lib/ beside cmake/); from a checkout, its dist/'s
    library = next(iter(sorted(ROOT.glob('dist/lib/android-arm64/*/libmsquic.so'))), None)
    if library is not None:
        command.append(f'-DWGF_APK_MSQUIC={library}')
    if opts.label:
        command.append(f'-DWGF_APK_LABEL={opts.label}')
    if opts.assets is not None:
        command.append(f'-DWGF_APK_ASSETS={opts.assets.resolve()}')
    if opts.version_code is not None:
        command.append(f'-DWGF_APK_VERSION_CODE={opts.version_code}')
    if opts.version_name:
        command.append(f'-DWGF_APK_VERSION_NAME={opts.version_name}')
    if (opts.keystore is None) != (opts.key_alias is None):
        sys.exit('pack_apk: --keystore and --key-alias go together')
    if opts.keystore is not None:
        command += [f'-DWGF_APK_KEYSTORE={opts.keystore.resolve()}', f'-DWGF_APK_KEY_ALIAS={opts.key_alias}']
    if opts.install or opts.start:
        command.append('-DWGF_APK_START=ON')
    return subprocess.run(command + ['-P', str(SCRIPT)]).returncode


if __name__ == '__main__':
    sys.exit(main())
