#!/usr/bin/env python3
"""Pack an application built for Android (an android-arm64 variant's lib<name>.so) as an APK
signed with a debug key, and optionally install and start it on a device over adb.

    tools/pack_apk.py LIBRARY --out APP.apk [--package ID] [--label TEXT] [--assets DIR]
                      [--orientation any|landscape|portrait] [--install] [--start]

The packing is cmake/wgf_apk.cmake's, run as `cmake -P`: the script a wgf_app build packs its APK
with, staged in dist/cmake/ for an application of one's own. This tool is its front end for a
library built some other way (libwgf's C examples, a binding's build). See that file for the
steps and what it requires (the Android SDK's pinned build-tools and platform, and a JDK).

--package is the application's id (default org.libwgf.<name>), --label its name on the launcher
(default <name>). --install and --start both install it on the device (adb install -r) and
start it. What it logs is in `adb logcat -s libwgf`, what it prints in `-s stdout`. Started by
hand, it takes its arguments and a fixed drawing surface's size from the intent:

    adb shell am start -S -n <package>/android.app.NativeActivity --es args "--count=400" --es size 1280x720

An autopilot is named by the intent's "autopilot" extra (--es autopilot assets/smoke.autopilot), read
from the APK where the path is relative, in an application that enables the runner.

On Android an application's files are in its APK, under libwgf's root ("/apk", where the
desktop's is the executable's directory). --assets DIR places DIR there as assets/, the folder
wgf_app copies an application's ASSETS to and the C examples find as "../assets": each reads
its files as it does on the desktop.

Standard library only; it requires cmake on PATH.
"""
import argparse
import re
import shutil
import subprocess
import sys
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[1] / 'cmake' / 'wgf_apk.cmake'


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('library', type=Path, help="the application's lib<name>.so")
    parser.add_argument('--out', type=Path, required=True, help='the APK to write')
    parser.add_argument('--package', help="the application's id (default org.libwgf.<name>)")
    parser.add_argument('--label', help='its name on the launcher (default <name>)')
    parser.add_argument('--assets', type=Path, help="a directory whose files go in the APK's assets/")
    parser.add_argument('--orientation', choices=('any', 'landscape', 'portrait'), default='any',
                        help='the screen orientations it allows (default any)')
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
               f'-DWGF_APK_ID={package}', f'-DWGF_APK_ORIENTATION={opts.orientation}']
    if opts.label:
        command.append(f'-DWGF_APK_LABEL={opts.label}')
    if opts.assets is not None:
        command.append(f'-DWGF_APK_ASSETS={opts.assets.resolve()}')
    if opts.install or opts.start:
        command.append('-DWGF_APK_START=ON')
    return subprocess.run(command + ['-P', str(SCRIPT)]).returncode


if __name__ == '__main__':
    sys.exit(main())
