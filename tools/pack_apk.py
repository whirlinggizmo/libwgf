#!/usr/bin/env python3
"""Pack an application built for Android (an android-arm64 variant's lib<name>.so) as an APK
signed with a debug key, and optionally install and start it on a device over adb.

    tools/pack_apk.py LIBRARY --out APP.apk [--package ID] [--label TEXT] [--assets DIR]
                      [--orientation any|landscape|portrait] [--install] [--start]

The APK's activity is Android's own NativeActivity, which loads the library and calls its
ANativeActivity_onCreate (sokol_app's, in libwgf), so there isn't any Java: a manifest, linked
with aapt2 against the pinned SDK platform's android.jar, the library under lib/arm64-v8a/,
and --assets' files, where the application reads them (below). Then zipalign, and apksigner with the debug key, created
once in the per-user cache (tools/usercache.py: android/debug.keystore) with the JDK's keytool.
--package is the application's id (default org.libwgf.<name>), --label its name on the
launcher (default <name>). --install installs it on the device (adb install -r), --start
starts it too. What it logs is in `adb logcat -s libwgf`, what it prints in `-s stdout`.
Started by hand, it takes its arguments and a fixed drawing surface's size from the intent:

    adb shell am start -S -n <package>/android.app.NativeActivity --es args "--count=400" --es size 1280x720

On Android an application's files are in its APK, under libwgf's root ("/apk", where the
desktop's is the executable's directory). --assets DIR places DIR there as assets/, the folder
wgf_app copies an application's ASSETS to and the C examples find as "../assets": each reads
its files as it does on the desktop.

It requires the Android SDK ($ANDROID_HOME) with the build-tools and platform tools/android.py
pins, and a JDK (keytool, and java for apksigner). Standard library only.
"""
import argparse
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path
from xml.sax.saxutils import escape

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import android  # noqa: E402
from usercache import cache_dir  # noqa: E402

ABI = 'arm64-v8a'
MIN_SDK = 26  # Android 8.0, cmake/android.cmake's API level
TARGET_SDK = 35
ORIENTATIONS = {'any': 'unspecified', 'landscape': 'sensorLandscape', 'portrait': 'sensorPortrait'}
KEY_PASSWORD = 'android'  # a debug key's, as Android's own tools make it: not a secret
MANIFEST = """<?xml version="1.0" encoding="utf-8"?>
<manifest xmlns:android="http://schemas.android.com/apk/res/android" package="{package}"
          android:versionCode="1" android:versionName="1.0">
    <uses-sdk android:minSdkVersion="{min_sdk}" android:targetSdkVersion="{target_sdk}"/>
    <uses-feature android:glEsVersion="0x00030000" android:required="true"/>
    <application android:label="{label}" android:hasCode="false" android:extractNativeLibs="true"
                 android:debuggable="true">
        <activity android:name="android.app.NativeActivity" android:exported="true"
                  android:theme="@android:style/Theme.NoTitleBar.Fullscreen"
                  android:screenOrientation="{orientation}"
                  android:configChanges="orientation|screenSize|screenLayout|keyboardHidden|keyboard|navigation">
            <meta-data android:name="android.app.lib_name" android:value="{library}"/>
            <intent-filter>
                <action android:name="android.intent.action.MAIN"/>
                <category android:name="android.intent.category.LAUNCHER"/>
            </intent-filter>
        </activity>
    </application>
</manifest>
"""


def run(command):
    """Run a command, stopping with what it said when it fails."""
    done = subprocess.run([str(c) for c in command], capture_output=True, text=True)
    if done.returncode != 0:
        sys.exit(f'pack_apk: {Path(str(command[0])).name} failed:\n{done.stdout}{done.stderr}')
    return done.stdout


def debug_keystore():
    """The debug key, created once in the per-user cache."""
    store = cache_dir('android') / 'debug.keystore'
    if not store.is_file():
        keytool = shutil.which('keytool')
        if keytool is None:
            sys.exit('pack_apk: no keytool on PATH, to create the debug key (install a JDK)')
        run([keytool, '-genkeypair', '-keystore', store, '-storepass', KEY_PASSWORD, '-keypass', KEY_PASSWORD,
             '-alias', 'androiddebugkey', '-keyalg', 'RSA', '-keysize', '2048', '-validity', '10000',
             '-dname', 'CN=Android Debug,O=Android,C=US'])
        print(f'pack_apk: a debug key created, {store}')
    return store


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('library', type=Path, help="the application's lib<name>.so")
    parser.add_argument('--out', type=Path, required=True, help='the APK to write')
    parser.add_argument('--package', help="the application's id (default org.libwgf.<name>)")
    parser.add_argument('--label', help='its name on the launcher (default <name>)')
    parser.add_argument('--assets', type=Path, help="a directory whose files go in the APK's assets/")
    parser.add_argument('--orientation', choices=sorted(ORIENTATIONS), default='any',
                        help='the screen orientations it allows (default any)')
    parser.add_argument('--install', action='store_true', help='install it on the device over adb')
    parser.add_argument('--start', action='store_true', help='install it and start it')
    opts = parser.parse_args()
    match = re.fullmatch(r'lib(.+)\.so', opts.library.name)
    if not match or not opts.library.is_file():
        sys.exit(f'pack_apk: {opts.library} isn\'t a lib<name>.so')
    if opts.assets is not None and not opts.assets.is_dir():
        sys.exit(f'pack_apk: {opts.assets} isn\'t a directory')
    name = match.group(1)
    package = opts.package or 'org.libwgf.' + re.sub(r'[^A-Za-z0-9_]', '_', name)
    if not re.fullmatch(r'[A-Za-z][A-Za-z0-9_]*(\.[A-Za-z][A-Za-z0-9_]*)+', package):
        sys.exit(f'pack_apk: {package} isn\'t an application id (letters, digits, and _, in two or more parts)')
    tools = {tool: android.build_tool(tool) for tool in ('aapt2', 'zipalign', 'apksigner')}
    jar = android.platform_jar()
    if android.sdk() is None:
        sys.exit('pack_apk: no Android SDK: set ANDROID_HOME')
    if None in tools.values() or jar is None:
        sys.exit(f'pack_apk: the SDK lacks build-tools {android.BUILD_TOOLS} or {android.PLATFORM}: '
                 f'sdkmanager "build-tools;{android.BUILD_TOOLS}" "platforms;{android.PLATFORM}"')
    if shutil.which('java') is None:
        sys.exit('pack_apk: no java on PATH, which apksigner runs on (install a JDK)')
    store = debug_keystore()
    with tempfile.TemporaryDirectory() as work:
        work = Path(work)
        manifest = work / 'AndroidManifest.xml'
        manifest.write_text(MANIFEST.format(package=package, label=escape(opts.label or name, {'"': '&quot;'}),
                                            library=name, orientation=ORIENTATIONS[opts.orientation],
                                            min_sdk=MIN_SDK, target_sdk=TARGET_SDK))
        linked = work / 'linked.apk'
        files = work / 'files'  # the APK's assets/, libwgf's root: --assets as its assets/
        if opts.assets is not None:
            shutil.copytree(opts.assets, files / 'assets', symlinks=False)
        run([tools['aapt2'], 'link', '--manifest', manifest, '-I', jar, '-o', linked,
             *(['-A', files] if opts.assets else [])])
        with zipfile.ZipFile(linked, 'a', zipfile.ZIP_DEFLATED) as apk:
            apk.write(opts.library, f'lib/{ABI}/{opts.library.name}')
        aligned = work / 'aligned.apk'
        run([tools['zipalign'], '-f', '-p', '4', linked, aligned])
        opts.out.parent.mkdir(parents=True, exist_ok=True)
        run([tools['apksigner'], 'sign', '--ks', store, '--ks-pass', f'pass:{KEY_PASSWORD}',
             '--ks-key-alias', 'androiddebugkey', '--key-pass', f'pass:{KEY_PASSWORD}', '--out', opts.out, aligned])
    print(f'pack_apk: {opts.out} ({package}, {opts.out.stat().st_size // 1024} KB)')
    if opts.install or opts.start:
        adb = android.find_adb()
        if adb is None or not android.device_ready(adb):
            sys.exit('pack_apk: no device to install on (adb lists none ready, or more than one without '
                     'ANDROID_SERIAL)')
        run([adb, 'install', '-r', opts.out])
        print(f'pack_apk: installed {package}')
        if opts.start:
            run([adb, 'shell', 'am', 'start', '-S', '-n', f'{package}/android.app.NativeActivity'])
            print(f'pack_apk: started {package}; its log: adb logcat -s libwgf')
    return 0


if __name__ == '__main__':
    sys.exit(main())
