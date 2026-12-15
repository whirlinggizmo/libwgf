#!/usr/bin/env python3
"""Run an Android executable on a device over adb: the android-arm64-* presets' tests run
through it (it is their CMAKE_CROSSCOMPILING_EMULATOR).

    tools/run_adb.py executable [args...]
    tools/run_adb.py --apk FILE --id ID

The executable is pushed to /data/local/tmp/libwgf/bin/ and run there, from that directory,
with HOME and XDG_DATA_HOME a directory of its own under /data/local/tmp/libwgf/data/, emptied
first, with the pinned MsQuic beside it where the per-user cache has it (tools/setup_msquic.py),
which the WebTransport test loads, and each WGF_TEST_* variable set here (WGF_TEST_ECHO_URL: the
WebTransport test's echo server on another machine, as Android doesn't have a listener). The files tests read from the source tree (examples/assets, each layer's tests/) are
pushed beside it to /data/local/tmp/libwgf/source/ first, only what changed, where the test
build names them (cmake/wgf_library.cmake's WGF_TEST_SOURCE_DIR). Which device: $ANDROID_SERIAL
if set, else the only one adb lists. Which adb: $ADB, else adb on PATH, else the SDK's
(tools/android.py). Exits with the executable's exit code, or 77 (a skip) when there isn't an
adb or a device. --apk runs an APK instead, a test that is an APK's library (cmake/wgf_library.cmake's
wgf_test ACTIVITY), as it requires the Java VM an activity has: installed, logcat cleared, started
by its activity, what it prints (logcat's stdout) and libwgf logs (libwgf) shown, and its exit code
the one the activity logs as main returns ("main returned N"); stopped after, or after 150 seconds,
a failure. Standard library only.
"""
import argparse
import os
import shlex
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import msquic  # noqa: E402
from android import device_ready, find_adb  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
DEVICE = '/data/local/tmp/libwgf'
SKIP = 77


def sources():
    """The source tree's directories a test reads: the examples' files and each layer's tests/."""
    yield 'examples/assets'
    for tests in sorted((ROOT / 'libwgf').glob('*/tests')):
        yield tests.relative_to(ROOT).as_posix()


RETURNED = "the application's main returned "  # wgf_platform_system_android.c's, as main returns


def run_apk(adb, apk, package):
    """An APK's test, started by its activity: its exit code, from the log as its main returns."""
    subprocess.run([adb, 'install', '-r', apk], check=True, capture_output=True)
    subprocess.run([adb, 'logcat', '-c'], check=True, capture_output=True)
    subprocess.run([adb, 'shell', 'am', 'start', '-W', '-n', f'{package}/android.app.NativeActivity'], check=True,
                   capture_output=True)
    lines, code, end = [], None, time.monotonic() + 150
    while code is None and time.monotonic() < end:
        time.sleep(0.5)
        shown = subprocess.run([adb, 'logcat', '-d', '-v', 'raw', '-s', 'stdout:*', 'libwgf:*'], capture_output=True,
                               text=True, errors='replace').stdout
        lines = [line for line in shown.splitlines() if line and not line.startswith('--------- beginning of')]
        for line in lines:
            if RETURNED in line:
                code = int(line.split(RETURNED, 1)[1].split()[0])
    subprocess.run([adb, 'shell', 'am', 'force-stop', package], capture_output=True)
    print('\n'.join(lines))
    if code is None:
        print(f'run_adb: {package} didn\'t return from main in 150 seconds', file=sys.stderr)
        return 1
    return code


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('executable', nargs='?', help='the Android executable to run')
    parser.add_argument('args', nargs=argparse.REMAINDER, help="the executable's own arguments, passed as they are")
    parser.add_argument('--apk', help='an APK whose activity runs a test (with --id)')
    parser.add_argument('--id', help="the APK's id")
    opts = parser.parse_args()
    if (opts.apk is None) == (opts.executable is None) or (opts.apk is None) != (opts.id is None):
        parser.error('an executable, or --apk with --id')
    adb = find_adb()
    if not adb:
        print('run_adb: SKIPPING the run on a device (no adb: set ADB, or ANDROID_HOME, or put adb on PATH)')
        return SKIP
    if not device_ready(adb):
        print('run_adb: SKIPPING the run on a device (adb lists no device ready, or more than one without '
              'ANDROID_SERIAL)')
        return SKIP
    if opts.apk:
        return run_apk(adb, opts.apk, opts.id)
    for source in sources():
        parent = f'{DEVICE}/source/{Path(source).parent.as_posix()}'
        subprocess.run([adb, 'shell', 'mkdir', '-p', parent], check=True, capture_output=True)
        subprocess.run([adb, 'push', '--sync', str(ROOT / source), parent], check=True, capture_output=True)
    name = Path(opts.executable).name
    data = f'{DEVICE}/data/{name}'
    subprocess.run([adb, 'shell', f'mkdir -p {DEVICE}/bin && rm -rf {data} && mkdir -p {data}'], check=True,
                   capture_output=True)
    subprocess.run([adb, 'push', opts.executable, f'{DEVICE}/bin/{name}'], check=True, capture_output=True)
    library = msquic.cached('android-arm64')  # for the WebTransport test; without it, that test skips
    if library is not None:
        subprocess.run([adb, 'push', '--sync', str(library), f'{DEVICE}/bin/libmsquic.so'], check=True,
                       capture_output=True)
    passed = ''.join(f'{key}={shlex.quote(value)} ' for key, value in sorted(os.environ.items())
                     if key.startswith('WGF_TEST_'))  # a test's own settings, as WGF_TEST_ECHO_URL
    command = (f'cd {DEVICE}/bin && HOME={data} XDG_DATA_HOME={data} LD_LIBRARY_PATH={DEVICE}/bin {passed}'
               f'./{shlex.quote(name)} '
               + ' '.join(shlex.quote(a) for a in opts.args) + '; echo "run_adb: exit $?"')
    done = subprocess.run([adb, 'shell', command], capture_output=True, text=True)
    lines = done.stdout.splitlines()
    code = 1
    if lines and lines[-1].startswith('run_adb: exit '):
        code = int(lines.pop().split()[-1])
    else:
        print(f'run_adb: adb shell gave no exit code (adb exited {done.returncode})', file=sys.stderr)
    if lines:
        print('\n'.join(lines))
    sys.stderr.write(done.stderr)
    return code


if __name__ == '__main__':
    sys.exit(main())
