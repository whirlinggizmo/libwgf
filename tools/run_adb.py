#!/usr/bin/env python3
"""Run an Android executable on a device over adb: the android-arm64-* presets' tests run
through it (it is their CMAKE_CROSSCOMPILING_EMULATOR).

    tools/run_adb.py executable [args...]

The executable is pushed to /data/local/tmp/libwgf/bin/ and run there, from that directory,
with HOME and XDG_DATA_HOME a directory of its own under /data/local/tmp/libwgf/data/, emptied
first. The files tests read from the source tree (examples/assets, each layer's tests/) are
pushed beside it to /data/local/tmp/libwgf/source/ first, only what changed, where the test
build names them (cmake/android.cmake). Which device: $ANDROID_SERIAL if set, else the only
one adb lists. Which adb: $ADB, else adb on PATH, else the one in $ANDROID_HOME's
platform-tools. Exits with the executable's exit code, or 77 (a skip) when there isn't an adb
or a device. Standard library only.
"""
import argparse
import os
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEVICE = '/data/local/tmp/libwgf'
SKIP = 77


def find_adb():
    """adb: $ADB, then PATH, then $ANDROID_HOME (or $ANDROID_SDK_ROOT)'s platform-tools; None without one."""
    if os.environ.get('ADB'):
        return os.environ['ADB']
    found = shutil.which('adb')
    if found:
        return found
    for name in ('ANDROID_HOME', 'ANDROID_SDK_ROOT'):
        sdk = os.environ.get(name)
        if sdk:
            adb = Path(sdk) / 'platform-tools' / ('adb.exe' if os.name == 'nt' else 'adb')
            if adb.is_file():
                return str(adb)
    return None


def device_ready(adb):
    """True when adb sees one device ready (or $ANDROID_SERIAL's)."""
    done = subprocess.run([adb, 'devices'], capture_output=True, text=True)
    ready = [line.split()[0] for line in done.stdout.splitlines()[1:] if line.strip().endswith('\tdevice')]
    serial = os.environ.get('ANDROID_SERIAL')
    return serial in ready if serial else len(ready) == 1


def sources():
    """The source tree's directories a test reads: the examples' files and each layer's tests/."""
    yield 'examples/assets'
    for tests in sorted((ROOT / 'libwgf').glob('*/tests')):
        yield tests.relative_to(ROOT).as_posix()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('executable', help='the Android executable to run')
    parser.add_argument('args', nargs=argparse.REMAINDER, help="the executable's own arguments, passed as they are")
    opts = parser.parse_args()
    adb = find_adb()
    if not adb:
        print('run_adb: SKIPPING the run on a device (no adb: set ADB, or ANDROID_HOME, or put adb on PATH)')
        return SKIP
    if not device_ready(adb):
        print('run_adb: SKIPPING the run on a device (adb lists no device ready, or more than one without '
              'ANDROID_SERIAL)')
        return SKIP
    for source in sources():
        parent = f'{DEVICE}/source/{Path(source).parent.as_posix()}'
        subprocess.run([adb, 'shell', 'mkdir', '-p', parent], check=True, capture_output=True)
        subprocess.run([adb, 'push', '--sync', str(ROOT / source), parent], check=True, capture_output=True)
    name = Path(opts.executable).name
    data = f'{DEVICE}/data/{name}'
    subprocess.run([adb, 'shell', f'mkdir -p {DEVICE}/bin && rm -rf {data} && mkdir -p {data}'], check=True,
                   capture_output=True)
    subprocess.run([adb, 'push', opts.executable, f'{DEVICE}/bin/{name}'], check=True, capture_output=True)
    command = (f'cd {DEVICE}/bin && HOME={data} XDG_DATA_HOME={data} ./{shlex.quote(name)} '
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
