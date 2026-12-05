"""What the Android tools share: where the SDK and its tools are, and adb's device.

    from android import sdk, build_tool, find_adb, device_ready
    sdk()                       # the SDK: $ANDROID_HOME, else $ANDROID_SDK_ROOT; None without one
    ndk()                       # the pinned NDK (cmake/android-ndk-version.txt), found as cmake/android.cmake
                                # finds it; None without it
    build_tool('aapt2')         # a build tool of the pinned build-tools; None without it
    find_adb()                  # adb: $ADB, PATH, then the SDK's platform-tools; None without one
    device_ready(adb)           # whether adb sees one device ready (or $ANDROID_SERIAL's)

Standard library only.
"""
import os
import shutil
import subprocess
from pathlib import Path

BUILD_TOOLS = '35.0.0'  # the SDK's build-tools an APK is packed with (aapt2, zipalign, apksigner)
PLATFORM = 'android-35'  # the SDK platform whose android.jar an APK's manifest is linked against
WINDOWS = os.name == 'nt'


def sdk():
    """The Android SDK: $ANDROID_HOME, else $ANDROID_SDK_ROOT; None without either."""
    for name in ('ANDROID_HOME', 'ANDROID_SDK_ROOT'):
        if os.environ.get(name) and Path(os.environ[name]).is_dir():
            return Path(os.environ[name])
    return None


def ndk():
    """The NDK cmake/android.cmake builds with: $ANDROID_NDK_ROOT, else ndk/<the pinned version> in the
    SDK, of the pinned version ($LIBWGF_ANDROID_NDK_VERSION's on purpose); None without it."""
    pinned = (Path(__file__).resolve().parents[1] / 'cmake' / 'android-ndk-version.txt').read_text().split()[0]
    wanted = os.environ.get('LIBWGF_ANDROID_NDK_VERSION') or pinned
    root = sdk()
    path = (Path(os.environ['ANDROID_NDK_ROOT']) if os.environ.get('ANDROID_NDK_ROOT')
            else root / 'ndk' / wanted if root else None)
    properties = path / 'source.properties' if path else None
    if properties is None or not properties.is_file():
        return None
    revision = [line.split('=', 1)[1].strip() for line in properties.read_text().splitlines()
                if line.startswith('Pkg.Revision')]
    return path if revision == [wanted] else None


def build_tool(name):
    """One of the pinned build-tools (apksigner is a script: .bat on Windows); None without it."""
    root = sdk()
    if root is None:
        return None
    for suffix in (('.exe', '.bat') if WINDOWS else ('',)):
        path = root / 'build-tools' / BUILD_TOOLS / (name + suffix)
        if path.is_file():
            return path
    return None


def platform_jar():
    """The pinned platform's android.jar; None without it."""
    root = sdk()
    jar = root / 'platforms' / PLATFORM / 'android.jar' if root else None
    return jar if jar and jar.is_file() else None


def find_adb():
    """adb: $ADB, then PATH, then the SDK's platform-tools; None without one."""
    if os.environ.get('ADB'):
        return os.environ['ADB']
    found = shutil.which('adb')
    if found:
        return found
    root = sdk()
    adb = root / 'platform-tools' / ('adb.exe' if WINDOWS else 'adb') if root else None
    return str(adb) if adb and adb.is_file() else None


def device_ready(adb):
    """True when adb sees one device ready (or $ANDROID_SERIAL's)."""
    done = subprocess.run([adb, 'devices'], capture_output=True, text=True)
    ready = [line.split()[0] for line in done.stdout.splitlines()[1:] if line.strip().endswith('\tdevice')]
    serial = os.environ.get('ANDROID_SERIAL')
    return serial in ready if serial else len(ready) == 1


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the other tools import: there isn\'t anything to run.').parse_args()
    raise SystemExit('android.py: a module the other tools import: there isn\'t anything to run')
